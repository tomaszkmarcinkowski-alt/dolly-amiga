#include "dolly_unformat_snapshot.h"
#include "dolly_sha256.h"
#include "dolly_vet_ffs_internal.h"
#include <stdlib.h>
#include <string.h>

enum { SECTOR=512, HEAD=80, ENTRY=112, MAX_ENTRIES=8192, MAX_MAPS=25,
       MAX_SIZE=HEAD+32+(MAX_MAPS+1)*(4+SECTOR)+MAX_ENTRIES*ENTRY };
typedef struct Capture {
    DollyBlockSource *source;
    unsigned char *entries;
    uint32_t count,left;
    unsigned payload_skip, findings, capacity, limit;
    const DollyVetHooks *outer;
    int reject_entries;
    DollySha256 content;
} Capture;
typedef struct Overlay {
    DollyBlockSource *source;
    unsigned count;
    unsigned char metadata[];
} Overlay;
static uint32_t get32(const unsigned char *p) {
    return (uint32_t)p[0]<<24 | (uint32_t)p[1]<<16 | (uint32_t)p[2]<<8 | p[3];
}
static void put32(unsigned char *p,uint32_t n) {
    p[0]=(unsigned char)(n>>24);p[1]=(unsigned char)(n>>16);
    p[2]=(unsigned char)(n>>8);p[3]=(unsigned char)n;
}
static int read_block(DollyBlockSource *s,uint32_t id,unsigned char data[SECTOR]) {
    return dolly_block_read(s,(uint64_t)id*SECTOR,data,SECTOR).status==DOLLY_BLOCK_OK;
}
static void end_entry(Capture *c) {
    if(c->count)dolly_sha256_final(&c->content,c->entries+(c->count-1u)*ENTRY+80u);
}
static int entry(void *ctx,uint32_t id,uint32_t parent,uint32_t type,uint32_t comment,int dir) {
    Capture *c=ctx;
    unsigned char sector[SECTOR];
    (void)type;
    if(c->reject_entries || comment || c->count>=c->limit || c->left ||
       !read_block(c->source,id,sector))return 0;
    if(c->count==c->capacity) {
        unsigned cap=c->capacity?c->capacity*2u:16u;
        if(cap>c->limit)cap=c->limit;
        unsigned char *grown=realloc(c->entries,(size_t)cap*ENTRY);
        if(!grown)return 0;
        c->entries=grown;c->capacity=cap;
    }
    end_entry(c);
    unsigned char *p=c->entries+c->count++*ENTRY;
    memset(p,0,ENTRY);
    put32(p,id);put32(p+4,parent);put32(p+8,dir?0u:get32(sector+81u*4u));
    put32(p+12,dir?1u:0u);
    const unsigned n=sector[432];
    if(!n || n>30u)return 0;
    memcpy(p+16,sector+432,n+1u);
    dolly_sha256_once(sector,SECTOR,p+48);
    c->left=get32(p+8);
    dolly_sha256_init(&c->content);
    return 1;
}
static int data(void *ctx,uint32_t file,uint32_t list,uint32_t slot,uint32_t prior,uint32_t id) {
    Capture *c=ctx;
    unsigned char sector[SECTOR],tag[16];
    if(!c->count || get32(c->entries+(c->count-1u)*ENTRY)!=file || !c->left ||
       !read_block(c->source,id,sector))return 0;
    /* Include ordered extent and exact pointer provenance, with the
     * logical payload only (exclude unused slack at end of data). */
    put32(tag,list);put32(tag+4,slot);put32(tag+8,prior);put32(tag+12,id);
    dolly_sha256_update(&c->content,tag,sizeof(tag));
    const unsigned skip=c->payload_skip;
    const unsigned n=c->left<SECTOR-skip?c->left:SECTOR-skip;
    dolly_sha256_update(&c->content,sector+skip,n);
    c->left-=n;
    return 1;
}
static void finding(void *ctx,DollyVetLevel level,uint32_t block,const char *message) {
    Capture *c=ctx;
    (void)block;(void)message;
    if(level!=DOLLY_VET_INFO)c->findings=1;
}
static int poll(void *ctx,DollyVetStage stage,uint64_t read) {
    Capture *c=ctx;
    return !c->outer || !c->outer->poll || c->outer->poll(c->outer->context,stage,read);
}
static int audit(DollyBlockSource *source,Capture *c,DollyVetFfsState *v,
                 unsigned char boot[2*SECTOR]) {
    const uint64_t len=dolly_block_size(source);
    if(len<5u*SECTOR || len%SECTOR || len/SECTOR>MAX_MAPS*4064u ||
       dolly_block_read(source,0,boot,2u*SECTOR).status!=DOLLY_BLOCK_OK ||
       (get32(boot)<DOS0 || get32(boot)>DOS0+3u))return 0;
    v->source=source;v->version=DOLLY_VET_FFS_VALIDATE_VERSION;v->size=sizeof(*v);
    v->layout=(DollyVetLayout){0,len,SECTOR,2u,get32(boot)};
    c->payload_skip=(boot[3]&1u)?0u:24u;
    const DollyVetHooks hooks={c,poll,finding};
    v->hooks=&hooks;
    const DollyFfsDataVisitor callbacks={c,data,NULL,entry,NULL};
    return dolly_vet_ffs_relocation_audit(v,&callbacks) && !c->left && !c->findings &&
           v->pages_count && v->pages_count<=MAX_MAPS;
}
static void clear_audit(DollyVetFfsState *v) {
    free(v->buf);free(v->bitmap);free(v->pages);free(v->claimed);
}
int dolly_unformat_snapshot_make_with_hooks(DollyBlockSource *s,uint64_t created,
                                  unsigned char **bytes,size_t *size,unsigned limit,
                                  const DollyVetHooks *hooks) {
    if(!bytes || !size)return 0;
    *bytes=NULL;*size=0;
    Capture c={.source=s,.limit=limit && limit<MAX_ENTRIES?limit:MAX_ENTRIES,.outer=hooks};
    DollyVetFfsState v={0};
    unsigned char boot[2*SECTOR], *out=NULL;
    int ok=0;
    if(!audit(s,&c,&v,boot) || !c.count)goto done;
    end_entry(&c);
    const unsigned count=1u+v.pages_count;
    const size_t total=HEAD+count*(4u+SECTOR)+(size_t)c.count*ENTRY+32u;
    if(!(out=calloc(1,total)))goto done;
    memcpy(out,"DUMB",4);put32(out+4,1u);put32(out+8,v.report.dos_type);
    put32(out+12,v.report.blocks);put32(out+16,count);put32(out+20,c.count);
    put32(out+24,(uint32_t)(created>>32));put32(out+28,(uint32_t)created);
    dolly_sha256_once(boot,sizeof(boot),out+32);
    for(unsigned i=0;i<count;++i) {
        unsigned char *p=out+HEAD+i*(4u+SECTOR);
        const uint32_t block=i?v.pages[i-1u]:v.root;
        put32(p,block);
        if(!read_block(s,block,p+4))goto done;
    }
    memcpy(out+HEAD+count*(4u+SECTOR),c.entries,(size_t)c.count*ENTRY);
    dolly_sha256_once(out,total-32u,out+total-32u);
    *bytes=out;*size=total;out=NULL;ok=1;
done:
    free(out);free(c.entries);clear_audit(&v);
    return ok;
}
int dolly_unformat_snapshot_make(DollyBlockSource *s,uint64_t created,
                                  unsigned char **bytes,size_t *size) {
    return dolly_unformat_snapshot_make_with_hooks(s,created,bytes,size,0,NULL);
}
static DollyBlockReadResult overlay_read(void *ctx,uint64_t offset,void *buf,size_t len) {
    Overlay *o=ctx;
    DollyBlockReadResult r=dolly_block_read(o->source,offset,buf,len);
    if(r.status!=DOLLY_BLOCK_OK)return r;
    for(unsigned i=0;i<o->count;++i) {
        const unsigned char *p=o->metadata+i*(4u+SECTOR);
        uint64_t start=(uint64_t)get32(p)*SECTOR, end=start+SECTOR;
        if(start>=offset+len || end<=offset)continue;
        const uint64_t a=start>offset?start:offset,b=end<offset+len?end:offset+len;
        memcpy((unsigned char *)buf+(size_t)(a-offset),p+4+(size_t)(a-start),(size_t)(b-a));
    }
    return r;
}
static void overlay_close(void *ctx) { free(ctx); }
int dolly_unformat_snapshot_preview_with_hooks(DollyBlockSource *s,const void *backup,size_t n,
                                     DollyBlockSource **view,uint64_t *created,
                                     unsigned limit,const DollyVetHooks *hooks) {
    if(!view)return 0;
    *view=NULL;
    if(created)*created=0;
    const unsigned char *p=backup;
    if(!p || n<HEAD+32u || n>MAX_SIZE || memcmp(p,"DUMB",4) || get32(p+4)!=1u)return 0;
    const unsigned count=get32(p+16),entries=get32(p+20);
    const uint32_t blocks=get32(p+12);
    if(limit && entries>limit)return 0;
    if(count<2u || count>MAX_MAPS+1u || !entries || entries>MAX_ENTRIES ||
       n!=HEAD+count*(4u+SECTOR)+(size_t)entries*ENTRY+32u ||
       (uint64_t)blocks*SECTOR!=dolly_block_size(s))return 0;
    unsigned char digest[32],boot[2*SECTOR];
    dolly_sha256_once(p,n-32u,digest);
    if(memcmp(digest,p+n-32u,32u))return 0;
    Capture c={.source=s,.reject_entries=1,.outer=hooks};
    DollyVetFfsState v={0};
    int valid=audit(s,&c,&v,boot) && !c.count &&
        v.report.dos_type==get32(p+8) && v.pages_count+1u==count && v.root==get32(p+HEAD);
    if(valid) {
        dolly_sha256_once(boot,sizeof(boot),digest);
        valid=!memcmp(digest,p+32,32u);
        for(unsigned i=1;i<count && valid;++i)
            valid=v.pages[i-1u]==get32(p+HEAD+i*(4u+SECTOR));
    }
    free(c.entries);clear_audit(&v);
    if(!valid)return 0;
    const unsigned bytes=count*(4u+SECTOR);
    Overlay *o=malloc(sizeof(*o)+bytes);
    if(!o)return 0;
    o->source=s;o->count=count;memcpy(o->metadata,p+HEAD,bytes);
    if(dolly_block_open_backend(dolly_block_size(s),overlay_read,overlay_close,o,view)!=DOLLY_BLOCK_OK) {
        free(o);return 0;
    }
    const uint64_t stamp=(uint64_t)get32(p+24)<<32 | get32(p+28);
    unsigned char *rebuilt=NULL;size_t rebuilt_size=0;
    if(!dolly_unformat_snapshot_make_with_hooks(*view,stamp,&rebuilt,&rebuilt_size,limit,hooks) ||
       rebuilt_size!=n || memcmp(rebuilt,p,n)) {
        free(rebuilt);dolly_block_close(*view);*view=NULL;
        return 0;
    }
    free(rebuilt);
    if(created)*created=stamp;
    return 1;
}

int dolly_unformat_snapshot_preview(DollyBlockSource *s,const void *backup,size_t n,
                                     DollyBlockSource **view,uint64_t *created) {
    return dolly_unformat_snapshot_preview_with_hooks(s,backup,n,view,created,0,NULL);
}

int dolly_unformat_snapshot_exact_copy(DollyBlockSource *projected,DollyBlockSource *staged,
                                      const DollyVetHooks *hooks) {
    enum { CHUNK=4096 };
    const uint64_t size=dolly_block_size(projected);
    if(!size || size!=dolly_block_size(staged))return 0;
    unsigned char *buf=malloc(CHUNK*2u);
    if(!buf)return 0;
    uint64_t at=0;
    while(at<size) {
        const size_t n=size-at>CHUNK?CHUNK:(size_t)(size-at);
        if((hooks && hooks->poll && !hooks->poll(hooks->context,DOLLY_VET_HISTORY,at)) ||
           dolly_block_read(projected,at,buf,n).status!=DOLLY_BLOCK_OK ||
           dolly_block_read(staged,at,buf+CHUNK,n).status!=DOLLY_BLOCK_OK ||
           memcmp(buf,buf+CHUNK,n))break;
        at+=n;
    }
    free(buf);
    return at==size && (!hooks || !hooks->poll ||
                        hooks->poll(hooks->context,DOLLY_VET_HISTORY,size));
}
