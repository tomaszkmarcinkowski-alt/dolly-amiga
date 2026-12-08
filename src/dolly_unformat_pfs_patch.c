#include "dolly_unformat_pfs_patch.h"
#include "dolly_checksum.h"
#include <stdlib.h>
#include <string.h>

enum { SECTOR=DOLLY_UNFORMAT_PFS_PATCH_BYTES, BATCH=16384 };

typedef struct Check {
    DollyBlockSource *current;
    const DollyUnformatPfsPatchPlan *plan;
    DollyUnformatPfsPoll poll;
    void *context;
    int issue,stopped;
} Check;

static int step(Check *c,uint64_t at) {
    if(c->poll && !c->poll(c->context,DOLLY_UNFORMAT_PFS_VERIFY,at,c->plan->proof.disk_bytes))
        c->stopped=1;
    return !c->stopped;
}

static int read_at(DollyBlockSource *source,uint64_t at,void *buf,size_t n) {
    const DollyBlockReadResult r=dolly_block_read(source,at,buf,n);
    return r.status==DOLLY_BLOCK_OK && r.bytes_read==n;
}

static void leave_open(void *context) {(void)context;}

static int apply_shadow(const DollyUnformatPfsPatchPlan *plan,uint64_t off,unsigned char *buf,size_t n) {
    for(unsigned i=0;i<plan->count;++i) {
        const DollyUnformatPfsPatch *patch=&plan->patches[i];
        if(off>=patch->offset+SECTOR || patch->offset>=off+n)continue;
        const uint64_t first=off>patch->offset?off:patch->offset;
        const uint64_t end=off+n<patch->offset+SECTOR?off+n:patch->offset+SECTOR;
        const size_t within=(size_t)(first-patch->offset),span=(size_t)(end-first);
        unsigned char *dst=buf+(size_t)(first-off);
        if(memcmp(dst,patch->before+within,span))return 0;
        memcpy(dst,patch->after+within,span);
    }
    return 1;
}

static DollyBlockReadResult read_shadow(void *raw,uint64_t off,void *buf,size_t n) {
    Check *c=raw;
    if(!read_at(c->current,off,buf,n) || !apply_shadow(c->plan,off,buf,n))
        return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,n};
}

static int audit_poll(void *raw,DollyPfsAuditLevel level,uint32_t sector,const char *msg) {
    Check *c=raw;
    (void)msg;
    if(level==DOLLY_PFS_AUDIT_ISSUE || level==DOLLY_PFS_AUDIT_LIMIT)c->issue=1;
    return step(c,sector==UINT32_MAX?0u:(uint64_t)sector*SECTOR);
}

static int collect(Check *c,DollyUnformatPfsPatchPlan *plan,DollyBlockSource *reference,
                   uint64_t first,uint64_t end) {
    unsigned char before[SECTOR],after[SECTOR];
    for(uint64_t at=first;at<end;at+=SECTOR) {
        if(!step(c,at) || !read_at(c->current,at,before,SECTOR) ||
           !read_at(reference,at,after,SECTOR))return 0;
        if(!memcmp(before,after,SECTOR))continue;
        if(plan->count>=DOLLY_UNFORMAT_PFS_PATCH_MAX)return 0;
        DollyUnformatPfsPatch *patch=&plan->patches[plan->count++];
        patch->offset=at;
        memcpy(patch->before,before,SECTOR);memcpy(patch->after,after,SECTOR);
    }
    return 1;
}

static int check_shadow(Check *c,DollyBlockSource *reference) {
    const DollyUnformatPfsPlan *p=&c->plan->proof;
    DollyBlockSource *view=NULL;
    if(dolly_block_open_backend(p->disk_bytes,read_shadow,leave_open,c,&view)!=DOLLY_BLOCK_OK)
        return 0;
    const int audited=dolly_pfs3_audit(view,p->start,p->length,audit_poll,c) && !c->issue;
    dolly_block_close(view);
    if(!audited)return 0;

    /* Independent complete comparison, including the bytes the audit
     * need not read. Never overlay a mismatch to a recorded preimage. */
    unsigned char *a=malloc(BATCH),*b=malloc(BATCH);
    DollyChecksum ca,cb;
    dolly_checksum_init(&ca);dolly_checksum_init(&cb);
    int ok=a && b;
    for(uint64_t at=0;ok && at<p->disk_bytes;at+=BATCH) {
        const size_t n=p->disk_bytes-at<BATCH?(size_t)(p->disk_bytes-at):BATCH;
        ok=step(c,at) && read_at(c->current,at,a,n) && read_at(reference,at,b,n) &&
           !dolly_checksum_update(&ca,a,n) && !dolly_checksum_update(&cb,b,n) &&
           apply_shadow(c->plan,at,a,n) && !memcmp(a,b,n);
    }
    free(a);free(b);
    return ok && dolly_checksum_final(&ca)==p->current_crc &&
           dolly_checksum_final(&cb)==p->reference_crc && step(c,p->disk_bytes);
}

DollyUnformatPfsStatus dolly_unformat_pfs_patch_plan(DollyBlockSource *current,
    DollyBlockSource *reference,unsigned partition,DollyUnformatPfsPoll poll,void *context,
    DollyUnformatPfsPatchPlan *out) {
    if(!out)return DOLLY_UNFORMAT_PFS_REFUSED;
    memset(out,0,sizeof(*out));
    DollyUnformatPfsPlan p;
    const DollyUnformatPfsStatus r=dolly_unformat_pfs_probe(current,reference,partition,poll,context,&p);
    if(r!=DOLLY_UNFORMAT_PFS_READY)return r;
    if(p.scope.first_metadata!=2u || !p.scope.changed_metadata ||
       p.scope.changed_metadata>DOLLY_UNFORMAT_PFS_PATCH_MAX)return DOLLY_UNFORMAT_PFS_REFUSED;
    const uint64_t first=p.start+(uint64_t)p.scope.first_metadata*SECTOR,
                   end=p.start+(uint64_t)p.scope.past_metadata*SECTOR;
    unsigned char before[SECTOR],after[SECTOR];
    if(!read_at(current,first,before,SECTOR) || !read_at(reference,first,after,SECTOR))
        return DOLLY_UNFORMAT_PFS_REFUSED;
    const unsigned cluster=(unsigned)before[66]<<8|before[67];
    if(!cluster || cluster!=((unsigned)after[66]<<8|after[67]) ||
       cluster>p.scope.past_metadata-p.scope.first_metadata)
        return DOLLY_UNFORMAT_PFS_REFUSED;
    const uint64_t root_end=first+(uint64_t)cluster*SECTOR;
    out->proof=p;out->root_start=first;out->root_end=root_end;
    Check c={.current=current,.plan=out,.poll=poll,.context=context};
    if(collect(&c,out,reference,root_end,end) &&
       collect(&c,out,reference,first+SECTOR,root_end) &&
       collect(&c,out,reference,first,first+SECTOR) &&
       out->count==p.scope.changed_metadata && check_shadow(&c,reference))
        return DOLLY_UNFORMAT_PFS_READY;
    memset(out,0,sizeof(*out));
    return c.stopped?DOLLY_UNFORMAT_PFS_STOPPED:DOLLY_UNFORMAT_PFS_REFUSED;
}
