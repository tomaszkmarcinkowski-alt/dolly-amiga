#include "dolly_unformat_resume_iff.h"
#include "dolly_unformat_ffs_selective.h"
#include "dolly_sha256.h"
#include <string.h>

/* IFF strict lengths, exact file size and canonical chunk ordering, as for
 * the DOLY image reader. DURF is a separate FORM, not a DOLY disk image. */
enum { BS = DOLLY_UNFORMAT_RESUME_IFF_SECTOR, DIG = DOLLY_SHA256_BYTES,
       HEAD = 32, OVERHEAD = 12 + 5 * 8 + HEAD + 2 * BS + DIG };

static uint32_t get32(const unsigned char *b) {
    return (uint32_t)b[0]<<24 | (uint32_t)b[1]<<16 | (uint32_t)b[2]<<8 | b[3];
}
static uint64_t get64(const unsigned char *b) {
    return (uint64_t)get32(b)<<32 | get32(b+4);
}
static void put32(unsigned char *b, uint32_t n) {
    b[0]=(unsigned char)(n>>24); b[1]=(unsigned char)(n>>16);
    b[2]=(unsigned char)(n>>8); b[3]=(unsigned char)n;
}
static void put64(unsigned char *b, uint64_t n) {
    put32(b,(uint32_t)(n>>32)); put32(b+4,(uint32_t)n);
}
static int valid_view(const DollyUnformatResumeIff *v) {
    if(!v || !v->original_sector || !v->final_sector || !v->payload ||
       v->payload_size<8 || v->payload_size>DOLLY_UNFORMAT_RESUME_IFF_MAX_PAYLOAD ||
       v->length<BS || v->start%BS || v->length%BS || v->length>UINT64_MAX-v->start ||
       get32(v->original_sector)!=v->original_dos_type ||
       get32(v->final_sector)!=v->original_dos_type)return 0;
    if(v->engine==DOLLY_UNFORMAT_RESUME_DUF1)
        return dolly_unformat_selective_staged_type(v->original_dos_type) &&
               !memcmp(v->payload,"DUF1\r\n\032\n",8);
    if(v->engine==DOLLY_UNFORMAT_RESUME_OFS_LOCAL)
        /* Replay rederives this plan; odd DosTypes are empty-file only. */
        return dolly_unformat_selective_staged_type(v->original_dos_type) &&
               !memcmp(v->original_sector,v->final_sector,BS) &&
               !memcmp(v->payload,"DUF1\r\n\032\n",8);
    if(v->engine==DOLLY_UNFORMAT_RESUME_DUR1)
        return (v->original_dos_type==UINT32_C(0x53465300) ||
                v->original_dos_type==UINT32_C(0x53465302) ||
                v->original_dos_type==UINT32_C(0x50465303) ||
                v->original_dos_type==UINT32_C(0x50465301)) &&
               !memcmp(v->payload,"DUR1\r\n\032\n",8);
    if(v->engine==DOLLY_UNFORMAT_RESUME_PFS_LOCAL || v->engine==DOLLY_UNFORMAT_RESUME_PFS_OMIT)
        return (v->original_dos_type==UINT32_C(0x50465301) ||
                v->original_dos_type==UINT32_C(0x50465303)) &&
               !memcmp(v->original_sector,v->final_sector,BS) &&
               (v->engine==DOLLY_UNFORMAT_RESUME_PFS_OMIT?
                  (!memcmp(v->payload,"DUP1\r\n\032\n",8) ||
                   !memcmp(v->payload,"DUP2\r\n\032\n",8)):
                  !memcmp(v->payload,"DUR1\r\n\032\n",8));
    if(v->engine==DOLLY_UNFORMAT_RESUME_SFS_LOCAL || v->engine==DOLLY_UNFORMAT_RESUME_SFS_SELECT)
        return (v->original_dos_type==UINT32_C(0x53465300) ||
                v->original_dos_type==UINT32_C(0x53465302)) &&
               !memcmp(v->original_sector,v->final_sector,BS) &&
               !memcmp(v->payload,v->engine==DOLLY_UNFORMAT_RESUME_SFS_SELECT?
                                  "DUS1\r\n\032\n":"DUR1\r\n\032\n",8);
    return 0;
}
size_t dolly_unformat_resume_iff_size(const DollyUnformatResumeIff *v) {
    return valid_view(v)?OVERHEAD+v->payload_size+(v->payload_size&1u):0;
}
static unsigned char *chunk(unsigned char *p,const char id[4],const void *bytes,size_t n) {
    memcpy(p,id,4); put32(p+4,(uint32_t)n); memcpy(p+8,bytes,n);
    if(n&1u)p[8+n]=0;
    return p+8+n+(n&1u);
}
int dolly_unformat_resume_iff_encode(const DollyUnformatResumeIff *v,void *out,size_t bytes) {
    if(!out || !bytes || bytes!=dolly_unformat_resume_iff_size(v))return 0;
    unsigned char head[HEAD], digest[DIG], *base=out;
    memcpy(base,"FORM",4); put32(base+4,(uint32_t)bytes-8); memcpy(base+8,"DURF",4);
    put32(head,1); put32(head+4,(uint32_t)v->engine);
    put32(head+8,v->original_dos_type); put32(head+12,BS);
    put64(head+16,v->start); put64(head+24,v->length);
    unsigned char *p=chunk(base+12,"HEAD",head,HEAD);
    p=chunk(p,"PRE0",v->original_sector,BS);
    p=chunk(p,"END0",v->final_sector,BS);
    p=chunk(p,"TXN ",v->payload,v->payload_size);
    dolly_sha256_once(base,(size_t)(p-base),digest);
    return chunk(p,"SHA2",digest,DIG)==base+bytes;
}
static const unsigned char *find_chunk(const unsigned char **p,size_t *left,
                const char id[4],uint32_t min,uint32_t max,size_t *size) {
    if(*left<8 || memcmp(*p,id,4))return NULL;
    const uint32_t n=get32(*p+4);
    if(n<min || n>max || (size_t)n+(n&1u)>*left-8)return NULL;
    const unsigned char *data=*p+8;
    if((n&1u) && data[n])return NULL;
    const size_t total=8+(size_t)n+(n&1u);
    *p+=total; *left-=total;
    if(size)*size=n;
    return data;
}
int dolly_unformat_resume_iff_decode(const void *in,size_t bytes,DollyUnformatResumeIff *out) {
    if(!out)return 0;
    *out=(DollyUnformatResumeIff){0};
    const unsigned char *base=in;
    if(!in || bytes<OVERHEAD+8 || bytes>OVERHEAD+DOLLY_UNFORMAT_RESUME_IFF_MAX_PAYLOAD ||
       memcmp(base,"FORM",4) || get32(base+4)!=bytes-8 || memcmp(base+8,"DURF",4))return 0;
    const unsigned char *p=base+12;
    size_t left=bytes-12;
    const unsigned char *h=find_chunk(&p,&left,"HEAD",HEAD,HEAD,NULL);
    if(!h || get32(h)!=1 || get32(h+12)!=BS)return 0;
    const uint32_t engine=get32(h+4);
    if(engine!=DOLLY_UNFORMAT_RESUME_DUF1 && engine!=DOLLY_UNFORMAT_RESUME_DUR1 &&
       engine!=DOLLY_UNFORMAT_RESUME_PFS_LOCAL && engine!=DOLLY_UNFORMAT_RESUME_SFS_LOCAL &&
       engine!=DOLLY_UNFORMAT_RESUME_OFS_LOCAL && engine!=DOLLY_UNFORMAT_RESUME_PFS_OMIT &&
       engine!=DOLLY_UNFORMAT_RESUME_SFS_SELECT)return 0;
    DollyUnformatResumeIff v={.start=get64(h+16),.length=get64(h+24),
        .original_dos_type=get32(h+8),.engine=(DollyUnformatResumeEngine)engine};
    v.original_sector=find_chunk(&p,&left,"PRE0",BS,BS,NULL);
    v.final_sector=find_chunk(&p,&left,"END0",BS,BS,NULL);
    v.payload=find_chunk(&p,&left,"TXN ",8,DOLLY_UNFORMAT_RESUME_IFF_MAX_PAYLOAD,&v.payload_size);
    unsigned char digest[DIG];
    const unsigned char *end=p;
    const unsigned char *saved=find_chunk(&p,&left,"SHA2",DIG,DIG,NULL);
    if(!saved || left || !valid_view(&v))return 0;
    dolly_sha256_once(base,(size_t)(end-base),digest);
    if(memcmp(digest,saved,DIG))return 0;
    *out=v;
    return 1;
}

int dolly_unformat_resume_approval_encode(const void *packet,size_t bytes,
                                          char out[DOLLY_UNFORMAT_APPROVAL_BYTES]) {
    DollyUnformatResumeIff parsed;
    if(!out || !dolly_unformat_resume_iff_decode(packet,bytes,&parsed))return 0;
    unsigned char hash[DIG];
    static const char hex[]="0123456789abcdef";
    dolly_sha256_once(packet,bytes,hash);
    for(size_t i=0;i<DIG;++i) {
        out[i*2u]=hex[hash[i]>>4];out[i*2u+1u]=hex[hash[i]&15u];
    }
    out[DOLLY_UNFORMAT_APPROVAL_HEX]='\n';
    return 1;
}

int dolly_unformat_resume_approval_matches(const void *packet,size_t bytes,
                                           const void *record,size_t size) {
    const unsigned char *in=record;
    char expected[DOLLY_UNFORMAT_APPROVAL_BYTES];
    if(!in || (size!=DOLLY_UNFORMAT_APPROVAL_HEX &&
        !(size==DOLLY_UNFORMAT_APPROVAL_BYTES && in[64]=='\n') &&
        !(size==DOLLY_UNFORMAT_APPROVAL_BYTES+1u && in[64]=='\r' && in[65]=='\n')) ||
       !dolly_unformat_resume_approval_encode(packet,bytes,expected))return 0;
    for(size_t i=0;i<DOLLY_UNFORMAT_APPROVAL_HEX;++i) {
        const unsigned char c=in[i];
        if((c>='A' && c<='F'?c+('a'-'A'):c)!=(unsigned char)expected[i])return 0;
    }
    return 1;
}
