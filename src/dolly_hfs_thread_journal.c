#include "dolly_hfs_thread_journal.h"
#include "dolly_sha256.h"
#include <stdlib.h>
#include <string.h>

enum { SECTOR=DOLLY_HFS_THREAD_SECTOR_BYTES, FULL=DOLLY_HFS_THREAD_JOURNAL_BYTES,
       HEAD_AT=20, PRE_AT=84, POST_AT=1116, DIGEST_AT=2140 };
static uint32_t u32(const unsigned char *p) {
    return (uint32_t)p[0]<<24 | (uint32_t)p[1]<<16 | (uint32_t)p[2]<<8 | p[3];
}
static void put32(unsigned char *p,uint32_t v) {
    p[0]=(unsigned char)(v>>24);p[1]=(unsigned char)(v>>16);
    p[2]=(unsigned char)(v>>8);p[3]=(unsigned char)v;
}
static uint64_t at(const DollyHfsThreadJournal *j,unsigned i) {
    return (uint64_t)(i?j->leaf_sector:j->header_sector)*SECTOR;
}
static int valid(const DollyHfsThreadJournal *j) {
    return j && (j->kind==DOLLY_HFS_FILE_THREAD_COPY_REPAIR ||
                 j->kind==DOLLY_HFS_DIR_THREAD_COPY_REPAIR) &&
        j->bytes>=8u*SECTOR && j->bytes<UINT32_C(0x80000000) && !(j->bytes%SECTOR) &&
        j->header_sector>=4u && j->leaf_sector>=4u && j->header_sector!=j->leaf_sector &&
        at(j,0)<j->bytes-2u*SECTOR && at(j,1)<j->bytes-2u*SECTOR &&
        memcmp(j->before[0],j->after[0],SECTOR) && memcmp(j->before[1],j->after[1],SECTOR);
}

int dolly_hfs_thread_journal_encode(const DollyHfsThreadJournal *j,void *buffer,size_t bytes) {
    unsigned char *p=buffer;
    if(!p || bytes!=FULL || !valid(j))return 0;
    memcpy(p,"FORM",4u);put32(p+4,FULL-8u);
    memcpy(p+8,"HFTXHEAD",8u);put32(p+16,56u);
    put32(p+HEAD_AT,1u);put32(p+24,j->kind);
    put32(p+28,0u);put32(p+32,(uint32_t)j->bytes);
    put32(p+36,j->header_sector);put32(p+40,j->leaf_sector);
    memcpy(p+44,j->volume_hash,32u);
    memcpy(p+PRE_AT-8u,"PREI",4u);put32(p+PRE_AT-4u,2u*SECTOR);
    memcpy(p+PRE_AT,j->before,2u*SECTOR);
    memcpy(p+POST_AT-8u,"POST",4u);put32(p+POST_AT-4u,2u*SECTOR);
    memcpy(p+POST_AT,j->after,2u*SECTOR);
    memcpy(p+DIGEST_AT,"HASH",4u);put32(p+DIGEST_AT+4u,32u);
    dolly_sha256_once(p,DIGEST_AT,p+DIGEST_AT+8u);
    return 1;
}
int dolly_hfs_thread_journal_decode(const void *buffer,size_t bytes,DollyHfsThreadJournal *j) {
    const unsigned char *p=buffer;
    unsigned char hash[32];
    if(!j)return 0;
    memset(j,0,sizeof(*j));
    if(!p || bytes!=FULL || memcmp(p,"FORM",4u) || u32(p+4)!=FULL-8u ||
       memcmp(p+8,"HFTXHEAD",8u) || u32(p+16)!=56u || u32(p+HEAD_AT)!=1u || u32(p+28) ||
       memcmp(p+PRE_AT-8u,"PREI",4u) || u32(p+PRE_AT-4u)!=2u*SECTOR ||
       memcmp(p+POST_AT-8u,"POST",4u) || u32(p+POST_AT-4u)!=2u*SECTOR ||
       memcmp(p+DIGEST_AT,"HASH",4u) || u32(p+DIGEST_AT+4u)!=32u)return 0;
    dolly_sha256_once(p,DIGEST_AT,hash);
    if(memcmp(hash,p+DIGEST_AT+8u,32u))return 0;
    j->kind=u32(p+24);j->bytes=u32(p+32);j->header_sector=u32(p+36);j->leaf_sector=u32(p+40);
    memcpy(j->volume_hash,p+44,32u);
    memcpy(j->before,p+PRE_AT,2u*SECTOR);
    memcpy(j->after,p+POST_AT,2u*SECTOR);
    if(valid(j))return 1;
    memset(j,0,sizeof(*j));
    return 0;
}

/* The two mutable sectors are omitted, not replaced by placeholders.
 * Their exact preimages and postimages are bound separately by the codec
 * and verified by reproduction from the complete original HFS projection. */
static int volume_digest(DollyBlockSource *source,const DollyHfsThreadJournal *j,
                         unsigned char digest[32]) {
    static const char domain[]="Dolly Classic HFS thread v1";
    const uint64_t h=at(j,0),l=at(j,1),first=h<l?h:l,last=h<l?l:h;
    const uint64_t bounds[]={0,first,first+SECTOR,last,last+SECTOR,j->bytes};
    unsigned char data[16];
    unsigned char *block=malloc(4096u);
    if(!block)return 0;
    put32(data,j->kind);put32(data+4,(uint32_t)j->bytes);
    put32(data+8,j->header_sector);put32(data+12,j->leaf_sector);
    DollySha256 ctx;
    dolly_sha256_init(&ctx);
    dolly_sha256_update(&ctx,domain,sizeof(domain)-1u);
    dolly_sha256_update(&ctx,data,sizeof(data));
    for(unsigned i=0;i<6;i+=2) {
        for(uint64_t off=bounds[i];off<bounds[i+1u];) {
            size_t count=bounds[i+1u]-off>4096u?4096u:(size_t)(bounds[i+1u]-off);
            if(dolly_block_read(source,off,block,count).status!=DOLLY_BLOCK_OK) {
                free(block);return 0;
            }
            dolly_sha256_update(&ctx,block,count);
            off+=count;
        }
    }
    free(block);
    dolly_sha256_final(&ctx,digest);
    return 1;
}

static int read_mask(DollyBlockSource *source,const DollyHfsThreadJournal *j,unsigned *mask) {
    unsigned char buffer[SECTOR];
    unsigned bits=0;
    for(unsigned i=0;i<2u;++i) {
        if(dolly_block_read(source,at(j,i),buffer,SECTOR).status!=DOLLY_BLOCK_OK)return 0;
        if(!memcmp(buffer,j->after[i],SECTOR))bits|=1u<<i;
        else if(memcmp(buffer,j->before[i],SECTOR))return 0;
    }
    *mask=bits;
    return 1;
}

static int prepare_patches(DollyBlockSource *source,DollyHfsThreadJournal *j) {
    DollyBlockSource *view=NULL;
    DollyHfsFreeCountRepair plan;
    j->bytes=dolly_block_size(source);
    if(!source || j->bytes>=UINT32_C(0x80000000) ||
       dolly_hfs_open_mdb_repair(source,1,&plan,&view))return 0;
    j->kind=plan.audit.issues;
    j->header_sector=plan.repair_aux_sector;j->leaf_sector=plan.repair_sector;
    int ok=j->kind==DOLLY_HFS_FILE_THREAD_COPY_REPAIR || j->kind==DOLLY_HFS_DIR_THREAD_COPY_REPAIR;
    for(unsigned i=0;i<2u && ok;++i)
        ok=dolly_block_read(source,at(j,i),j->before[i],SECTOR).status==DOLLY_BLOCK_OK &&
           dolly_block_read(view,at(j,i),j->after[i],SECTOR).status==DOLLY_BLOCK_OK;
    dolly_block_close(view);
    return ok && valid(j);
}

const char *dolly_hfs_thread_journal_prepare(DollyBlockSource *source,DollyHfsThreadJournal *j) {
    if(!j)return "Missing HFS thread journal buffer.";
    memset(j,0,sizeof(*j));
    if(prepare_patches(source,j) && volume_digest(source,j,j->volume_hash))return NULL;
    memset(j,0,sizeof(*j));
    return "No verified missing HFS catalog thread.";
}

typedef struct BeforeView {
    DollyBlockSource *source;
    const DollyHfsThreadJournal *j;
} BeforeView;
static void borrowed(void *opaque) {(void)opaque;}
static DollyBlockReadResult before_read(void *opaque,uint64_t offset,void *buffer,size_t bytes) {
    const BeforeView *v=opaque;
    DollyBlockReadResult r=dolly_block_read(v->source,offset,buffer,bytes);
    if(r.status==DOLLY_BLOCK_OK)for(unsigned i=0;i<2u;++i) {
        uint64_t first=at(v->j,i),end=first+SECTOR;
        if(first<offset)first=offset;
        if(end>offset+bytes)end=offset+bytes;
        if(first<end)memcpy((unsigned char *)buffer+(size_t)(first-offset),
                            v->j->before[i]+(size_t)(first-at(v->j,i)),(size_t)(end-first));
    }
    return r;
}

static int same_journal(const DollyHfsThreadJournal *a,const DollyHfsThreadJournal *b) {
    return a->bytes==b->bytes && a->kind==b->kind &&
        a->header_sector==b->header_sector && a->leaf_sector==b->leaf_sector &&
        !memcmp(a->volume_hash,b->volume_hash,32u) &&
        !memcmp(a->before,b->before,2u*SECTOR) && !memcmp(a->after,b->after,2u*SECTOR);
}

const char *dolly_hfs_thread_journal_admit(DollyBlockSource *source,const DollyHfsThreadJournal *j,
                                          unsigned *mask) {
    unsigned bits=0;
    unsigned char digest[32];
    if(mask)*mask=0;
    if(!source || !valid(j) || dolly_block_size(source)!=j->bytes)
        return "Invalid HFS thread journal or mismatched volume size.";
    if(!read_mask(source,j,&bits))
        return "A journaled HFS sector no longer matches either exact saved version.";
    if(!volume_digest(source,j,digest) || memcmp(digest,j->volume_hash,32u))
        return "The rest of the selected HFS volume does not match the journal.";
    BeforeView v={source,j};
    DollyBlockSource *before=NULL;
    DollyHfsThreadJournal *rebuilt=calloc(1,sizeof(*rebuilt));
    if(!rebuilt || dolly_block_open_backend(j->bytes,before_read,borrowed,&v,&before)!=DOLLY_BLOCK_OK) {
        free(rebuilt);
        return "Could not reconstruct the HFS thread journal projections.";
    }
    /* Authenticated format integrity does not replace validating HFS
     * semantics: a self-consistent malicious POST must still be refused. */
    int ok=prepare_patches(before,rebuilt);
    memcpy(rebuilt->volume_hash,digest,32u);
    ok=ok && same_journal(j,rebuilt);
    dolly_block_close(before);
    free(rebuilt);
    if(!ok)return "The HFS thread journal does not reproduce the same verified repair.";
    if(!read_mask(source,j,&bits))
        return "A journaled HFS sector changed during validation.";
    if(mask)*mask=bits;
    return NULL;
}

DollyHfsThreadReplay dolly_hfs_thread_journal_replay(DollyBlockSource *source,
    const DollyHfsThreadJournal *reviewed,const DollyHfsThreadIo *io,int undo,const char **why) {
    const char *error="An isolated HFS volume and durable external journal are required.";
    DollyHfsThreadReplay result=DOLLY_HFS_THREAD_REFUSED;
    unsigned char *saved=NULL;
    DollyHfsThreadJournal *j=NULL;
    unsigned bits=0,wanted=undo?0u:3u;
    if(!valid(reviewed) || !io || !io->lease_alive || !io->load_durable || !io->write_sync ||
       !io->lease_alive(io->context))goto done;
    saved=malloc(FULL);
    j=malloc(sizeof(*j));
    error="Could not reopen and verify the external HFS thread journal.";
    if(!saved || !j || !io->load_durable(io->context,saved,FULL) ||
       !dolly_hfs_thread_journal_decode(saved,FULL,j) || !same_journal(j,reviewed))goto done;
    error=dolly_hfs_thread_journal_admit(source,j,&bits);
    if(error)goto done;
    for(unsigned step=0;step<2u;++step) {
        const unsigned i=undo?step:(1u-step),bit=1u<<i;
        if(!((bits^wanted)&bit))continue;
        unsigned live;
        if(!io->lease_alive(io->context)) {
            error="The HFS write lease was lost. Keep the external journal.";
            result=DOLLY_HFS_THREAD_INTERRUPTED;
            goto done;
        }
        if(!read_mask(source,j,&live) || live!=bits) {
            error="The HFS journaled sectors changed unexpectedly. No further writes were attempted.";
            result=DOLLY_HFS_THREAD_UNVERIFIED;
            goto done;
        }
        if(!io->write_sync(io->context,at(j,i),undo?j->before[i]:j->after[i])) {
            error="HFS replay stopped after an unverified write. Keep the external journal.";
            result=DOLLY_HFS_THREAD_UNVERIFIED;
            goto done;
        }
        bits^=bit;
        if(!read_mask(source,j,&live) || live!=bits) {
            error="The HFS replay readback did not match the expected state. Keep the external journal.";
            result=DOLLY_HFS_THREAD_UNVERIFIED;
            goto done;
        }
    }
    if(!io->lease_alive(io->context)) {
        error="The HFS write lease was lost before final verification. Keep the external journal.";
        result=DOLLY_HFS_THREAD_INTERRUPTED;
        goto done;
    }
    error=dolly_hfs_thread_journal_admit(source,j,&bits);
    if(!error && bits!=wanted)error="HFS replay ended in a different state. Keep the external journal.";
    result=error?DOLLY_HFS_THREAD_UNVERIFIED:DOLLY_HFS_THREAD_DONE;
done:
    free(j);
    free(saved);
    if(why)*why=error;
    return result;
}
