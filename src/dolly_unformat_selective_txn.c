#include "dolly_unformat_selective_txn.h"
#include "dolly_unformat_resume_iff.h"
#include "dolly_unformat_restart_view.h"
#include "dolly_rdb.h"
#include "dolly_sha256.h"
#include <stdlib.h>
#include <string.h>

#define DOS0 UINT32_C(0x444f5300)
#define DOS1 (DOS0 + 1u)
enum { BS=512, DIGEST=32, HEADER=256, RECORD=8+2*BS,
       MAX_PACKET=HEADER+DOLLY_UNFORMAT_FFS_SELECT_MAX_PATCHES*RECORD+DIGEST };
static const unsigned char magic[8]={'D','U','F','1',13,10,26,10};

static uint32_t get32(const unsigned char *p) {
    return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];
}
static uint64_t get64(const unsigned char *p) {
    return (uint64_t)get32(p)<<32|get32(p+4);
}
static void put32(unsigned char *p,uint32_t v) {
    p[0]=(unsigned char)(v>>24);p[1]=(unsigned char)(v>>16);
    p[2]=(unsigned char)(v>>8);p[3]=(unsigned char)v;
}
static void put64(unsigned char *p,uint64_t v) {
    put32(p,(uint32_t)(v>>32));put32(p+4,(uint32_t)v);
}

static int nonzero(const unsigned char *p,unsigned n) {
    unsigned any=0;
    for(unsigned i=0;i<n;++i)any|=p[i];
    return any!=0;
}
static int layout_ok(const DollyVetLayout *l,uint64_t disk) {
    return l && dolly_unformat_selective_staged_type(l->dos_type) && l->block_bytes==BS && l->reserved>=2u &&
           l->start<=disk && l->length<=disk-l->start && !(l->start%BS) &&
           !(l->length%BS) && l->length/BS>l->reserved &&
           l->length/BS-l->reserved<=DOLLY_VET_BITMAP_MAX_PAGES*4064u;
}
static int layout_same(const DollyVetLayout *a,const DollyVetLayout *b) {
    return a->start==b->start && a->length==b->length && a->block_bytes==b->block_bytes &&
           a->reserved==b->reserved && a->dos_type==b->dos_type;
}
static void put_layout(unsigned char *p,const DollyVetLayout *l) {
    put64(p,l->start);put64(p+8,l->length);put32(p+16,l->block_bytes);
    put32(p+20,l->reserved);put32(p+24,l->dos_type);
}
static DollyVetLayout get_layout(const unsigned char *p) {
    return (DollyVetLayout){get64(p),get64(p+8),get32(p+16),get32(p+20),get32(p+24)};
}
static int root_ok(const DollyVetRootChecksumPlan *p,const DollyVetLayout *layout) {
    uint32_t before=0,after=0,entries=0;
    for(unsigned i=0;i<128u;++i) {
        const uint32_t a=get32(p->before+4u*i),b=get32(p->after+4u*i);
        before+=a;after+=b;
        if(i>=6u && i<78u){if(a)return 0;entries|=b;}
        else if(i==117u && layout->dos_type==DOS0+6u) {
            /* The owner walk rederives this count before every write.
             * The journal also rejects an impossible final value. */
            if(b<2u || b>layout->length/BS-layout->reserved)return 0;
        } else if(i!=5u && a!=b)return 0;
    }
    return !before && !after && entries && get32(p->before)==2u &&
           get32(p->before+12)==72u && get32(p->before+312)==UINT32_MAX &&
           !get32(p->before+416) && get32(p->before+508)==1u;
}
static int journal_ok(const DollyUnformatSelectiveJournal *j) {
    if(!j || !j->partition || j->partition>DOLLY_RDB_MAX_PARTITIONS ||
       !layout_ok(&j->target,j->disk_bytes) || !layout_ok(&j->reference,UINT64_MAX) ||
       j->target.start<16u*BS || j->disk_bytes>UINT32_MAX || j->disk_bytes%BS ||
       j->target.dos_type!=j->reference.dos_type ||
       j->target.length!=j->reference.length || j->target.reserved!=j->reference.reserved ||
       !nonzero(j->media_id,DIGEST) || !nonzero(j->disk_sha256,DIGEST) ||
       !nonzero(j->reference_sha256,DIGEST) || !j->selected_count ||
       j->selected_count>DOLLY_UNFORMAT_FFS_SELECT_MAX_FILES ||
       j->plan.files!=j->selected_count ||
       j->plan.directories>DOLLY_UNFORMAT_FFS_SELECT_MAX_ENTRIES-j->selected_count ||
       j->plan.count<2u || j->plan.count>DOLLY_UNFORMAT_FFS_SELECT_MAX_PATCHES)
        return 0;
    for(unsigned i=0;i<DOLLY_UNFORMAT_FFS_SELECT_MAX_FILES;++i) {
        if(i<j->selected_count) {
            if(j->selected[i]<j->target.reserved || j->selected[i]>=j->target.length/BS ||
               (i && j->selected[i-1u]>=j->selected[i]))return 0;
        } else if(j->selected[i])return 0;
    }
    const uint64_t first=j->target.start+(uint64_t)j->target.reserved*BS;
    const uint64_t last=j->target.start+j->target.length-BS;
    for(unsigned i=0;i<j->plan.count;++i) {
        const DollyVetRootChecksumPlan *p=j->plan.patch+i;
        if(p->offset<first || p->offset>last || p->offset%BS ||
           !memcmp(p->before,p->after,BS))return 0;
        for(unsigned k=0;k<i;++k)if(j->plan.patch[k].offset==p->offset)return 0;
    }
    return root_ok(&j->plan.patch[j->plan.count-1u],&j->target);
}
size_t dolly_unformat_selective_journal_size(const DollyUnformatSelectiveJournal *j) {
    return journal_ok(j)?HEADER+j->plan.count*RECORD+DIGEST:0;
}
int dolly_unformat_selective_journal_encode(const DollyUnformatSelectiveJournal *j,void *out,size_t n) {
    if(!out || !n || n!=dolly_unformat_selective_journal_size(j))return 0;
    unsigned char *b=out;
    memcpy(b,magic,8);put32(b+8,(uint32_t)n);put64(b+12,j->disk_bytes);
    put_layout(b+20,&j->target);put_layout(b+48,&j->reference);
    put32(b+76,j->partition);put32(b+80,j->selected_count);
    put32(b+84,j->plan.count);put32(b+88,j->plan.files);put32(b+92,j->plan.directories);
    memcpy(b+96,j->media_id,DIGEST);memcpy(b+128,j->disk_sha256,DIGEST);
    memcpy(b+160,j->reference_sha256,DIGEST);
    for(unsigned i=0;i<DOLLY_UNFORMAT_FFS_SELECT_MAX_FILES;++i)put32(b+192+4u*i,j->selected[i]);
    for(unsigned i=0;i<j->plan.count;++i) {
        unsigned char *r=b+HEADER+i*RECORD;
        put64(r,j->plan.patch[i].offset);
        memcpy(r+8,j->plan.patch[i].before,BS);
        memcpy(r+8+BS,j->plan.patch[i].after,BS);
    }
    dolly_sha256_once(b,n-DIGEST,b+n-DIGEST);
    return 1;
}
int dolly_unformat_selective_journal_decode(const void *bytes,size_t n,DollyUnformatSelectiveJournal *j) {
    if(!j)return 0;
    j->plan.count=0;
    const unsigned char *p=bytes;
    if(!p || n<HEADER+2u*RECORD+DIGEST || n>MAX_PACKET ||
       memcmp(p,magic,8) || n!=get32(p+8))return 0;
    const uint32_t count=get32(p+84);
    if(count>DOLLY_UNFORMAT_FFS_SELECT_MAX_PATCHES || HEADER+count*RECORD+DIGEST!=n)
        return 0;
    unsigned char digest[DIGEST];
    dolly_sha256_once(p,n-DIGEST,digest);
    if(memcmp(digest,p+n-DIGEST,DIGEST))return 0;
    j->disk_bytes=get64(p+12);j->target=get_layout(p+20);j->reference=get_layout(p+48);
    j->partition=get32(p+76);j->selected_count=get32(p+80);
    j->plan.count=count;j->plan.files=get32(p+88);j->plan.directories=get32(p+92);
    memcpy(j->media_id,p+96,DIGEST);memcpy(j->disk_sha256,p+128,DIGEST);
    memcpy(j->reference_sha256,p+160,DIGEST);
    for(unsigned i=0;i<DOLLY_UNFORMAT_FFS_SELECT_MAX_FILES;++i)j->selected[i]=get32(p+192+4u*i);
    for(unsigned i=0;i<count;++i) {
        const unsigned char *r=p+HEADER+i*RECORD;
        j->plan.patch[i].offset=get64(r);
        memcpy(j->plan.patch[i].before,r+8,BS);
        memcpy(j->plan.patch[i].after,r+8+BS,BS);
    }
    if(journal_ok(j))return 1;
    j->plan.count=0;
    return 0;
}

typedef struct BootGuard {
    DollyUnformatResumeIff iff;
    int armed;
} BootGuard;
static const unsigned char abrt[4]={'A','B','R','T'};

typedef struct Live {
    const DollyVetSectorIO *io;
    const DollyUnformatSelectiveJournal *j;
    int normalize;
    const BootGuard *boot;
    unsigned char dirty[BS];
} Live;
typedef struct Progress {
    const DollyVetHooks *outer;
    int stopped;
} Progress;
static int progress(void *context,DollyVetStage stage,uint64_t n) {
    Progress *p=context;
    if(!p->stopped && p->outer && p->outer->poll &&
       !p->outer->poll(p->outer->context,stage,n))p->stopped=1;
    return !p->stopped;
}
static void emit(void *context,DollyVetLevel level,uint32_t block,const char *s) {
    Progress *p=context;
    if(p->outer && p->outer->line)p->outer->line(p->outer->context,level,block,s);
}
static void leave(void *context) {(void)context;}
static int physical_read(const Live *v,uint64_t off,unsigned char p[BS]) {
    return off<=v->j->disk_bytes-BS && v->io->idle(v->io->context) &&
           v->io->read(v->io->context,off,p,BS);
}
static int read_sector(const Live *v,uint64_t off,unsigned char p[BS]) {
    if(!physical_read(v,off,p))return 0;
    if(v->boot && v->boot->armed && off==v->boot->iff.start) {
        const unsigned char *original=v->boot->iff.original_sector;
        if(memcmp(p,abrt,4u) || memcmp(p+4u,original+4u,BS-4u))return 0;
        memcpy(p,original,4u);
    }
    return 1;
}
static unsigned at_sector(const DollyUnformatSelectiveJournal *j,uint64_t offset) {
    for(unsigned i=0;i<j->plan.count;++i)if(j->plan.patch[i].offset==offset)return i;
    return j->plan.count;
}
static int classify(const Live *v,unsigned i,const unsigned char now[BS]) {
    const DollyVetRootChecksumPlan *p=v->j->plan.patch+i;
    if(!memcmp(now,p->before,BS))return 0;
    if(!memcmp(now,p->after,BS))return 1;
    if(i==v->j->plan.count-1u && !memcmp(now,v->dirty,BS))return 2;
    return -1;
}
static DollyBlockReadResult live_read(void *context,uint64_t off,void *dst,size_t n) {
    const Live *v=context;
    unsigned char p[BS],*d=dst;
    size_t done=0;
    while(done<n) {
        const size_t start=(size_t)((off+done)%BS);
        const uint64_t sector=off+done-start;
        size_t k=BS-start;
        if(k>n-done)k=n-done;
        if(!read_sector(v,sector,p))return (DollyBlockReadResult){DOLLY_BLOCK_EIO,done};
        if(v->normalize && sector>=v->j->target.start &&
           sector-v->j->target.start<v->j->target.length) {
            const unsigned i=at_sector(v->j,sector);
            if(i<v->j->plan.count) {
                if(classify(v,i,p)<0)return (DollyBlockReadResult){DOLLY_BLOCK_EIO,done};
                memcpy(p,v->j->plan.patch[i].before,BS);
            }
        }
        memcpy(d+done,p+start,k);done+=k;
    }
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,done};
}

static int interval_overlap(uint64_t a,uint64_t n,uint64_t b,uint64_t k) {
    return a<b+k && b<a+n;
}

/* Deliberately excludes RDBs with relocation, disk-resident handlers,
 * or drive-init chains, so no additional disk metadata can be hidden
 * within a nominally matched target extent. */
static int rdb_layout(DollyBlockSource *s,unsigned part,DollyVetLayout *out) {
    unsigned char block[BS];
    DollyRdb *map=malloc(sizeof(*map));
    int ok=0;
    if(!map || !part || dolly_block_size(s)<16u*BS ||
       dolly_rdb_scan(s,0u,BS,16u,map)!=DOLLY_RDB_OK || map->header_block ||
       part>map->partition_count ||
       dolly_block_read(s,0,block,BS).status!=DOLLY_BLOCK_OK ||
       get32(block+4)<38u || get32(block+128)!=0u ||
       get32(block+24)!=UINT32_MAX || get32(block+32)!=UINT32_MAX ||
       get32(block+36)!=UINT32_MAX)goto done;
    const uint32_t rdb_high=get32(block+132);
    const uint64_t metadata_end=((uint64_t)rdb_high+1u)*BS;
    for(unsigned k=1;k<16u;++k) {
        if(dolly_block_read(s,(uint64_t)k*BS,block,BS).status!=DOLLY_BLOCK_OK ||
           !memcmp(block,"RDSK",4))goto done;
    }
    for(unsigned i=0;i<map->partition_count;++i) {
        const DollyPartition *p=map->partitions+i;
        if(!p->low_cylinder || p->start_bytes<16u*BS ||
           p->start_bytes<metadata_end || !p->descriptor_block ||
           p->descriptor_block>rdb_high)goto done;
        for(unsigned k=0;k<i;++k) {
            const DollyPartition *q=map->partitions+k;
            if(interval_overlap(p->start_bytes,p->length_bytes,q->start_bytes,q->length_bytes))
                goto done;
        }
    }
    const DollyPartition *p=map->partitions+part-1u;
    *out=(DollyVetLayout){p->start_bytes,p->length_bytes,BS,p->reserved_blocks,p->dos_type};
    ok=p->dos_type_present && p->block_size_longwords==BS/4u && p->sectors_per_block==1u &&
       !p->sector_origin && !p->preallocated_blocks && layout_ok(out,dolly_block_size(s));
done:
    free(map);
    return ok;
}
static int digest_reader(DollyBlockSource *s,uint64_t start,uint64_t length,
                         Progress *p,unsigned char out[DIGEST]) {
    DollySha256 sha;dolly_sha256_init(&sha);
    unsigned char bytes[BS];
    for(uint64_t n=0;n<length;n+=BS) {
        if(!progress(p,DOLLY_VET_HISTORY,n) ||
           dolly_block_read(s,start+n,bytes,BS).status!=DOLLY_BLOCK_OK)return 0;
        dolly_sha256_update(&sha,bytes,BS);
    }
    dolly_sha256_final(&sha,out);
    return progress(p,DOLLY_VET_HISTORY,length);
}
static int verify_reference(DollyBlockSource *s,const DollyUnformatSelectiveJournal *j,Progress *p) {
    unsigned char d[DIGEST];
    return digest_reader(s,j->reference.start,j->reference.length,p,d) &&
           !memcmp(d,j->reference_sha256,DIGEST);
}
static int readable_io(const DollyVetSectorIO *io,uint64_t bytes,const unsigned char *id) {
    return io && io->idle && io->read && id && nonzero(id,DIGEST) &&
           bytes>=16u*BS && !(bytes%BS) && bytes<=UINT32_MAX && io->idle(io->context);
}
static int setup_io(const DollyVetSectorIO *io,uint64_t bytes,const unsigned char *id) {
    return readable_io(io,bytes,id) && io->flush && io->write &&
           io->flush(io->context) && io->idle(io->context);
}
static void dirty_root(Live *v) {
    const DollyVetRootChecksumPlan *p=&v->j->plan.patch[v->j->plan.count-1u];
    memcpy(v->dirty,p->before,BS);
    put32(v->dirty+312,0);
    put32(v->dirty+20,0);
    uint32_t sum=0;
    for(unsigned i=0;i<128u;++i)sum+=get32(v->dirty+4u*i);
    put32(v->dirty+20,0u-sum);
}

static DollyUnformatFfsResult prepare(const DollyVetSectorIO *io,
    uint64_t bytes,const unsigned char id[32],unsigned part,DollyBlockSource *ref,
    const DollyVetLayout *reference,const DollyUnformatFfsSelectedHeader *wanted,unsigned n,
    const DollyVetHooks *hooks,DollyUnformatSelectiveJournal *out,
    const DollyVetLayout *expected,const char *const *paths,unsigned char *boot) {
    if(!out)return DOLLY_UNFORMAT_FFS_REFUSED;
    out->plan.count=0;
    const int local=!ref && !reference && expected && paths && boot;
    if(!(expected?readable_io(io,bytes,id):setup_io(io,bytes,id)) ||
       (!local && (!ref || !layout_ok(reference,dolly_block_size(ref)))) ||
       !wanted || !n || n>DOLLY_UNFORMAT_FFS_SELECT_MAX_FILES)return DOLLY_UNFORMAT_FFS_REFUSED;
    out->disk_bytes=bytes;out->partition=part;
    if(!local)out->reference=*reference;
    memcpy(out->media_id,id,DIGEST);
    out->selected_count=n;
    memset(out->selected,0,sizeof(out->selected));
    for(unsigned i=0;i<n;++i) {
        unsigned k=i;
        while(k && out->selected[k-1u]>wanted[i].block) {
            out->selected[k]=out->selected[k-1u];--k;
        }
        out->selected[k]=wanted[i].block;
    }
    Live v={.io=io,.j=out};
    DollyBlockSource *disk=NULL;
    Progress progress_state={hooks,0};
    const DollyVetHooks scoped={&progress_state,progress,emit};
    DollyUnformatFfsResult result=DOLLY_UNFORMAT_FFS_REFUSED;
    if(dolly_block_open_backend(bytes,live_read,leave,&v,&disk)!=DOLLY_BLOCK_OK ||
       !rdb_layout(disk,part,&out->target) ||
       (expected && !layout_same(expected,&out->target)) ||
       (boot && (!physical_read(&v,out->target.start,boot) || get32(boot)!=out->target.dos_type)) ||
       !digest_reader(disk,0u,bytes,&progress_state,out->disk_sha256) ||
       (!local && !digest_reader(ref,reference->start,reference->length,&progress_state,out->reference_sha256)))
        goto done;
    if(local) {
        /* Same DUF1 record layout, but reserve the reference fields as
         * a canonical copy of the pre-state binding for the local engine. */
        out->reference=out->target;
        memcpy(out->reference_sha256,out->disk_sha256,DIGEST);
        result=dolly_unformat_ofs_local_review(disk,&out->target,wanted,paths,n,&scoped,&out->plan);
    } else if(paths)result=dolly_unformat_ffs_selective_review(disk,&out->target,ref,reference,wanted,paths,n,
                                                       &scoped,&out->plan);
    else result=dolly_unformat_ffs_selective_plan(disk,&out->target,ref,reference,wanted,n,
                                            &scoped,&out->plan);
    if(result==DOLLY_UNFORMAT_FFS_READY) {
        unsigned char check[DIGEST],again[BS];
        if(!journal_ok(out) || !digest_reader(disk,0u,bytes,&progress_state,check) ||
           memcmp(check,out->disk_sha256,DIGEST) || (!local && !verify_reference(ref,out,&progress_state)) ||
           (boot && (!physical_read(&v,out->target.start,again) || memcmp(boot,again,BS))))
            result=DOLLY_UNFORMAT_FFS_REFUSED;
    }
done:
    dolly_block_close(disk);
    if(progress_state.stopped)result=DOLLY_UNFORMAT_FFS_STOPPED;
    if(result!=DOLLY_UNFORMAT_FFS_READY)out->plan.count=0;
    return result;
}


DollyUnformatFfsResult dolly_unformat_selective_prepare(const DollyVetSectorIO *io,
    uint64_t bytes,const unsigned char id[32],unsigned part,DollyBlockSource *ref,
    const DollyVetLayout *reference,const DollyUnformatFfsSelectedHeader *wanted,unsigned n,
    const DollyVetHooks *hooks,DollyUnformatSelectiveJournal *out) {
    return prepare(io,bytes,id,part,ref,reference,wanted,n,hooks,out,NULL,NULL,NULL);
}

/* Cold recovery only recognizes states reachable under the published
 * protocol. Non-root after images always form a prefix. A valid original
 * root belongs with none of them, a valid recovered root with all. */
typedef struct DiskState { unsigned prefix;int root; } DiskState;
static int state(const Live *disk,DiskState *s) {
    unsigned char raw[BS];
    s->prefix=0;s->root=-1;
    for(unsigned i=0;i<disk->j->plan.count;++i) {
        if(!read_sector(disk,disk->j->plan.patch[i].offset,raw))return 0;
        const int n=classify(disk,i,raw);
        if(n<0)return 0;
        if(i==disk->j->plan.count-1u)s->root=n;
        else if(n) {if(s->prefix!=i || n!=1)return 0;++s->prefix;}
    }
    return s->root==2 || (s->root==0 && !s->prefix) ||
           (s->root==1 && s->prefix==disk->j->plan.count-1u);
}
static int fully_verified(const Live *disk,DollyBlockSource *normal,Progress *p) {
    unsigned char d[DIGEST];
    return digest_reader(normal,0u,disk->j->disk_bytes,p,d) &&
           !memcmp(d,disk->j->disk_sha256,DIGEST);
}
static int rederive(DollyBlockSource *normal,DollyBlockSource *ref,
                    const DollyUnformatSelectiveJournal *j,Progress *p,int native) {
    DollyUnformatFfsSelectivePlan *plan=malloc(sizeof(*plan));
    unsigned char *headers=malloc(j->selected_count*BS);
    DollyUnformatFfsSelectedHeader wanted[DOLLY_UNFORMAT_FFS_SELECT_MAX_FILES];
    const DollyVetHooks hooks={p,progress,NULL};
    int ok=0;
    if(!headers || !plan)goto done;
    const int local=ref==NULL;
    const DollyVetLayout *source=local?&j->target:&j->reference;
    for(unsigned i=0;i<j->selected_count;++i) {
        unsigned char *h=headers+i*BS;
        if(dolly_block_read(local?normal:ref,source->start+(uint64_t)j->selected[i]*BS,
                           h,BS).status!=DOLLY_BLOCK_OK)goto done;
        wanted[i]=(DollyUnformatFfsSelectedHeader){j->selected[i],h};
    }
    const DollyUnformatFfsResult result=local?
        dolly_unformat_ofs_local_rederive(normal,&j->target,wanted,j->selected_count,&hooks,plan):
        (native?dolly_unformat_ffs_selective_plan_native:dolly_unformat_ffs_selective_plan)(
                normal,&j->target,ref,&j->reference,wanted,j->selected_count,&hooks,plan);
    ok=result==DOLLY_UNFORMAT_FFS_READY && dolly_unformat_ffs_selective_same(&j->plan,plan);
done:
    free(plan);free(headers);
    return ok;
}
static int write_physical(const Live *v,uint64_t off,const unsigned char b[BS],int *attempted,int sync) {
    const DollyVetSectorIO *io=v->io;
    unsigned char check[BS];
    if(!io->idle(io->context))return 0;
    *attempted=1;
    return io->write(io->context,off,b,BS) && (!sync || io->flush(io->context)) &&
           physical_read(v,off,check) && !memcmp(check,b,BS);
}
static int write_checked(const Live *v,uint64_t offset,const unsigned char before[BS],
                         const unsigned char after[BS],int *attempted) {
    unsigned char now[BS];
    return read_sector(v,offset,now) && !memcmp(now,before,BS) &&
           write_physical(v,offset,after,attempted,1);
}

typedef enum {
    TRANSACT, TRANSACT_STAGED, TRANSACT_LOCAL, TRANSACT_LOCAL_RESTART,
    TRANSACT_VOLATILE_APPLY, TRANSACT_VOLATILE_RESTART, TRANSACT_VOLATILE_FINAL,
    INSPECT_ABORTED, INSPECT_ABORTED_FINAL, INSPECT_TERMINAL
} SelectiveAccess;

static DollyVetSectorResult execute(const DollyVetSectorIO *io,
    uint64_t bytes,const unsigned char id[32],DollyBlockSource *ref,const DollyVetLayout *reference,
    const void *input,size_t length,DollyUnformatSelectiveMode mode,DollyUnformatSelectiveDurable store,
    void *store_context,const DollyVetHooks *hooks,int guarded,int *offer,SelectiveAccess access) {
    const int apply=mode==DOLLY_UNFORMAT_SELECTIVE_APPLY,undo=mode==DOLLY_UNFORMAT_SELECTIVE_UNDO;
    const int local_restart=access==TRANSACT_LOCAL_RESTART;
    const int local=access==TRANSACT_LOCAL || local_restart;
    const int volatile_apply=access==TRANSACT_VOLATILE_APPLY || (local && apply);
    const int restart=local_restart || access==TRANSACT_VOLATILE_RESTART || access==TRANSACT_VOLATILE_FINAL;
    const int must_be_original=apply || local_restart;
    const int final_only=access==TRANSACT_VOLATILE_FINAL || access==INSPECT_ABORTED_FINAL;
    const int fresh=apply || restart;
    const int inspecting=access==INSPECT_ABORTED || access==INSPECT_ABORTED_FINAL || access==INSPECT_TERMINAL;
    if(offer)*offer=0;
    if((volatile_apply && (!guarded || !apply)) ||
       (restart && (!guarded || mode!=DOLLY_UNFORMAT_SELECTIVE_RESUME)) || !store || !input ||
       (local?(!guarded || ref || reference):(!ref || !layout_ok(reference,dolly_block_size(ref)))) ||
       (!apply && !undo && mode!=DOLLY_UNFORMAT_SELECTIVE_RESUME) ||
       (!guarded && !apply && !undo) ||
       (inspecting?(!guarded || apply || !readable_io(io,bytes,id)):
                    !setup_io(io,bytes,id)))return DOLLY_VET_SECTOR_REFUSED;
    const size_t max=guarded?DOLLY_UNFORMAT_RESUME_IFF_MAX_BYTES:MAX_PACKET;
    if(length>max || length<HEADER+2u*RECORD+DIGEST)return DOLLY_VET_SECTOR_REFUSED;
    DollyUnformatSelectiveJournal *j=malloc(sizeof(*j));
    unsigned char *receipt=malloc(length),*approved=malloc(length);
    DollyBlockSource *normal=NULL,*live=NULL;
    DollyVetSectorResult result=DOLLY_VET_SECTOR_REFUSED;
    int attempted=0,armed_verified=0;
    BootGuard boot={0};
    Progress p={hooks,0},committed={NULL,0};
    Live a={.io=io,.j=j,.boot=guarded?&boot:NULL};
    Live b={.io=io,.j=j,.normalize=1,.boot=a.boot};
    DollyVetLayout actual;
    DiskState current;
    if(!j || !receipt || !approved)goto done;
    memcpy(receipt,input,length);memcpy(approved,input,length);
    const void *packet=approved;
    size_t packet_bytes=length;
    if(guarded) {
        if(!dolly_unformat_resume_iff_decode(approved,length,&boot.iff) ||
           boot.iff.engine!=(local?DOLLY_UNFORMAT_RESUME_OFS_LOCAL:DOLLY_UNFORMAT_RESUME_DUF1) ||
           memcmp(boot.iff.original_sector,boot.iff.final_sector,BS))goto done;
        packet=boot.iff.payload;packet_bytes=boot.iff.payload_size;
        boot.armed=!apply && access!=INSPECT_TERMINAL;
    }
    /* Leave the legacy unguarded path scoped to its original format. */
    if(!dolly_unformat_selective_journal_decode(packet,packet_bytes,j) || j->disk_bytes!=bytes ||
       memcmp(j->media_id,id,DIGEST) ||
       (local?(!layout_same(&j->target,&j->reference) ||
                memcmp(j->disk_sha256,j->reference_sha256,DIGEST)):
               !layout_same(&j->reference,reference)) ||
       (!guarded && j->target.dos_type!=DOS1) ||
       (guarded && !inspecting && access!=TRANSACT_STAGED &&
        !dolly_unformat_selective_native_apply_type(j->target.dos_type)) ||
       (restart && !local_restart && !dolly_unformat_selective_type(j->target.dos_type)) ||
       (guarded && (boot.iff.start!=j->target.start || boot.iff.length!=j->target.length ||
                    boot.iff.original_dos_type!=j->target.dos_type)))
        goto done;
    if(!fresh && (!store(store_context,DOLLY_UNFORMAT_SELECTIVE_AUTHENTICATE_STORED,receipt,length) ||
                  memcmp(receipt,approved,length)))goto done;
    dirty_root(&a);memcpy(b.dirty,a.dirty,BS);
    if(dolly_block_open_backend(bytes,live_read,leave,&a,&live)!=DOLLY_BLOCK_OK ||
       dolly_block_open_backend(bytes,live_read,leave,&b,&normal)!=DOLLY_BLOCK_OK ||
       !rdb_layout(live,j->partition,&actual) || !layout_same(&actual,&j->target) ||
       !state(&a,&current) || (must_be_original && (current.root!=0 || current.prefix!=0)) || (final_only ? current.root!=1 : (restart && current.root==1)) ||
       !fully_verified(&a,normal,&p) || (!local && !verify_reference(ref,j,&p)) ||
       !rederive(normal,ref,j,&p,guarded && access!=TRANSACT_STAGED))goto done;
    if(fresh && (!store(store_context,(volatile_apply || restart)?DOLLY_UNFORMAT_SELECTIVE_AUTHORIZE_VOLATILE:
                                     DOLLY_UNFORMAT_SELECTIVE_PERSIST_APPROVED,receipt,length) ||
                 memcmp(receipt,approved,length)))goto done;
    if(!fully_verified(&a,normal,&p) || (!local && !verify_reference(ref,j,&p)) ||
       !state(&a,&current) || (must_be_original && (current.root!=0 || current.prefix!=0)) || (final_only ? current.root!=1 : (restart && current.root==1)) ||
       !progress(&p,DOLLY_VET_HISTORY,bytes))goto done;

    if(guarded) {
        unsigned char bytes0[BS];
        if(!read_sector(&a,j->target.start,bytes0) ||
           memcmp(bytes0,boot.iff.original_sector,BS))goto done;
        if(inspecting) {
            if(access==INSPECT_TERMINAL || access==INSPECT_ABORTED_FINAL) {
                /* Crash after restoring the DosType but before the
                 * controller clears its persistent fence. No writes here. */
                if(current.root!=(undo?0:1))goto done;
                const DollyVetHooks audit_hooks={&p,progress,NULL};
                const DollyVetReport audit=dolly_vet_validate_ffs(live,&j->target,0u,
                    &audit_hooks,NULL,NULL,NULL);
                if(audit.outcome!=DOLLY_VET_CHECKED || !audit.reached_end || audit.issues ||
                   audit.dos_type!=j->target.dos_type || !fully_verified(&a,normal,&p) ||
                   !state(&a,&current) || current.root!=(undo?0:1) ||
                   !read_sector(&a,j->target.start,bytes0) ||
                   memcmp(bytes0,boot.iff.final_sector,BS))goto done;
            }
            result=DOLLY_VET_SECTOR_VERIFIED;
            goto done;
        }
        if(apply) {
            memcpy(bytes0,abrt,4u);
            if(!write_physical(&a,j->target.start,bytes0,&attempted,1))goto done;
            boot.armed=1;
        }
        armed_verified=1;
    }

    /* Legacy DUF1 retains its non-cancellable dirty-root protocol. Only
     * the guarded variant can stop once the boot sector is protected. */
    Progress *writing=guarded?&p:&committed;
    const DollyVetRootChecksumPlan *root=&j->plan.patch[j->plan.count-1u];
    const unsigned count=j->plan.count-1u;
    if(current.root!=(undo?0:1)) {
        if(current.root!=2) {
            const unsigned char *old=current.root==0?root->before:root->after;
            if(!progress(writing,DOLLY_VET_HISTORY,root->offset) ||
               !write_checked(&a,root->offset,old,a.dirty,&attempted))goto done;
        }
        if(undo) {
            for(unsigned i=current.prefix;i>0;--i) {
                const DollyVetRootChecksumPlan *patch=&j->plan.patch[i-1u];
                if(!progress(writing,DOLLY_VET_HISTORY,patch->offset) ||
                   !write_checked(&a,patch->offset,patch->after,patch->before,&attempted))goto done;
            }
        } else {
            for(unsigned i=current.prefix;i<count;++i) {
                const DollyVetRootChecksumPlan *patch=&j->plan.patch[i];
                if(!progress(writing,DOLLY_VET_HISTORY,patch->offset) ||
                   !write_checked(&a,patch->offset,patch->before,patch->after,&attempted))goto done;
            }
        }
        if(!fully_verified(&a,normal,writing) || !state(&a,&current) ||
           current.root!=2 || current.prefix!=(undo?0u:count) ||
           !progress(writing,DOLLY_VET_HISTORY,root->offset) ||
           !write_checked(&a,root->offset,a.dirty,undo?root->before:root->after,&attempted))
            goto done;
    }
    const DollyVetHooks audit_hooks={writing,progress,NULL};
    const DollyVetReport audit=dolly_vet_validate_ffs(live,&j->target,0u,
        guarded?&audit_hooks:NULL,NULL,NULL,NULL);
    if(audit.outcome!=DOLLY_VET_CHECKED || !audit.reached_end || audit.issues ||
       audit.dos_type!=j->target.dos_type || !fully_verified(&a,normal,writing) ||
       !state(&a,&current) || current.root!=(undo?0:1) || !io->idle(io->context))goto done;
    if(guarded) {
        unsigned char bytes0[BS];
        /* Metadata has passed its barriers. A delayed terminal write can
         * leave ABRT, not a mountable partial filesystem. Keep readback
         * but do not require another explicit durability barrier. */
        if((!local && !verify_reference(ref,j,writing)) ||
           !read_sector(&a,j->target.start,bytes0) ||
           memcmp(bytes0,boot.iff.final_sector,BS) ||
           !write_physical(&a,j->target.start,boot.iff.final_sector,&attempted,0))goto done;
    }
    result=DOLLY_VET_SECTOR_VERIFIED;
done:
    if(offer && armed_verified && p.stopped && result!=DOLLY_VET_SECTOR_VERIFIED) {
        unsigned char bytes0[BS];
        *offer=read_sector(&a,j->target.start,bytes0) && state(&a,&current) &&
               fully_verified(&a,normal,&committed) && (local || verify_reference(ref,j,&committed));
    }
    dolly_block_close(normal);dolly_block_close(live);
    free(j);free(receipt);free(approved);
    return attempted && result!=DOLLY_VET_SECTOR_VERIFIED?DOLLY_VET_SECTOR_UNCERTAIN:result;
}

DollyVetSectorResult dolly_unformat_selective_execute(const DollyVetSectorIO *io,
    uint64_t bytes,const unsigned char id[32],DollyBlockSource *ref,const DollyVetLayout *reference,
    const void *packet,size_t length,int undo,DollyUnformatSelectiveDurable store,void *store_context,
    const DollyVetHooks *hooks) {
    if(undo!=0 && undo!=1)return DOLLY_VET_SECTOR_REFUSED;
    return execute(io,bytes,id,ref,reference,packet,length,
                   undo?DOLLY_UNFORMAT_SELECTIVE_UNDO:DOLLY_UNFORMAT_SELECTIVE_APPLY,
                   store,store_context,hooks,0,NULL,TRANSACT);
}

DollyVetSectorResult dolly_unformat_selective_execute_guarded(const DollyVetSectorIO *io,
    uint64_t bytes,const unsigned char id[32],DollyBlockSource *ref,const DollyVetLayout *reference,
    const void *iff,size_t length,DollyUnformatSelectiveMode mode,DollyUnformatSelectiveDurable store,
    void *store_context,const DollyVetHooks *hooks,int *offer) {
    return execute(io,bytes,id,ref,reference,iff,length,mode,store,store_context,hooks,1,offer,TRANSACT);
}


DollyVetSectorResult dolly_unformat_selective_apply_native(const DollyVetSectorIO *io,
    uint64_t bytes,const unsigned char id[32],DollyBlockSource *ref,const DollyVetLayout *reference,
    const void *iff,size_t length,DollyUnformatSelectiveDurable approve,
    void *context,const DollyVetHooks *hooks,int *offer) {
    return execute(io,bytes,id,ref,reference,iff,length,DOLLY_UNFORMAT_SELECTIVE_APPLY,
                   approve,context,hooks,1,offer,TRANSACT_VOLATILE_APPLY);
}

DollyVetSectorResult dolly_unformat_ofs_local_execute(const DollyVetSectorIO *io,
    uint64_t bytes,const unsigned char id[32],const void *iff,size_t length,
    DollyUnformatSelectiveMode mode,DollyUnformatSelectiveDurable approve,void *context,
    const DollyVetHooks *hooks,int *offer) {
    return execute(io,bytes,id,NULL,NULL,iff,length,mode,approve,context,hooks,1,offer,TRANSACT_LOCAL);
}

DollyVetSectorResult dolly_unformat_ofs_local_restart_native(const DollyVetSectorIO *io,
    uint64_t bytes,const unsigned char id[32],const void *iff,size_t length,
    DollyUnformatSelectiveDurable approve,void *context,const DollyVetHooks *hooks,int *offer) {
    return execute(io,bytes,id,NULL,NULL,iff,length,DOLLY_UNFORMAT_SELECTIVE_RESUME,
                   approve,context,hooks,1,offer,TRANSACT_LOCAL_RESTART);
}

DollyVetSectorResult dolly_unformat_selective_restart_native(const DollyVetSectorIO *io,
    uint64_t bytes,const unsigned char id[32],DollyBlockSource *ref,const DollyVetLayout *reference,
    const void *iff,size_t length,DollyUnformatSelectiveDurable approve,
    void *context,const DollyVetHooks *hooks,int *offer,int final_only) {
    return execute(io,bytes,id,ref,reference,iff,length,DOLLY_UNFORMAT_SELECTIVE_RESUME,
                   approve,context,hooks,1,offer,
                   final_only?TRANSACT_VOLATILE_FINAL:TRANSACT_VOLATILE_RESTART);
}

DollyVetSectorResult dolly_unformat_selective_verify_restore(const DollyVetSectorIO *reader,
    uint64_t bytes,const unsigned char id[32],DollyBlockSource *ref,const DollyVetLayout *reference,
    const void *iff,size_t length,DollyUnformatSelectiveDurable authenticate,void *context,
    const DollyVetHooks *hooks) {
    if(!reader)return DOLLY_VET_SECTOR_REFUSED;
    const DollyVetSectorIO read_only={reader->context,reader->idle,NULL,reader->read,NULL};
    return execute(&read_only,bytes,id,ref,reference,iff,length,DOLLY_UNFORMAT_SELECTIVE_RESUME,
                   authenticate,context,hooks,1,NULL,INSPECT_ABORTED);
}

DollyVetSectorResult dolly_unformat_selective_verify_terminal(const DollyVetSectorIO *reader,
    uint64_t bytes,const unsigned char id[32],DollyBlockSource *ref,const DollyVetLayout *reference,
    const void *iff,size_t length,DollyUnformatSelectiveMode expected,
    DollyUnformatSelectiveDurable authenticate,void *context,const DollyVetHooks *hooks) {
    if(!reader || (expected!=DOLLY_UNFORMAT_SELECTIVE_RESUME && expected!=DOLLY_UNFORMAT_SELECTIVE_UNDO))
        return DOLLY_VET_SECTOR_REFUSED;
    const DollyVetSectorIO read_only={reader->context,reader->idle,NULL,reader->read,NULL};
    return execute(&read_only,bytes,id,ref,reference,iff,length,expected,
                   authenticate,context,hooks,1,NULL,INSPECT_TERMINAL);
}

typedef struct RestoreImageCheck {
    DollyBlockSource *image;
    const void *approved;
    size_t bytes;
} RestoreImageCheck;
static int restore_image_idle(void *context) {return context!=NULL;}
static int restore_image_sector(void *context,uint64_t at,void *out,size_t bytes) {
    const RestoreImageCheck *c=context;
    const DollyBlockReadResult r=dolly_block_read(c->image,at,out,bytes);
    return r.status==DOLLY_BLOCK_OK && r.bytes_read==bytes;
}
static int restore_image_match(void *context,DollyUnformatSelectiveDurability action,
                               const void *packet,size_t bytes) {
    const RestoreImageCheck *c=context;
    return action==DOLLY_UNFORMAT_SELECTIVE_AUTHENTICATE_STORED && bytes==c->bytes &&
           !memcmp(packet,c->approved,bytes);
}

static DollyVetSectorResult restore_image_common(DollyBlockSource *image,const DollyVetSectorIO *stage,
    uint64_t disk_bytes,DollyBlockSource *reference,const void *restore,size_t size,
    const void *approved,size_t approved_size,DollyUnformatSelectiveMode mode,const DollyVetHooks *hooks) {
    DollyUnformatResumeIff trusted;
    if((!image && !stage) || !reference || !restore || !approved || restore==approved ||
       size!=approved_size || size>DOLLY_UNFORMAT_RESUME_IFF_MAX_BYTES ||
       memcmp(restore,approved,size) || !dolly_unformat_resume_iff_decode(approved,size,&trusted) ||
       trusted.engine!=DOLLY_UNFORMAT_RESUME_DUF1)return DOLLY_VET_SECTOR_REFUSED;
    DollyUnformatSelectiveJournal *j=malloc(sizeof(*j));
    if(!j)return DOLLY_VET_SECTOR_REFUSED;
    DollyVetSectorResult result=DOLLY_VET_SECTOR_REFUSED;
    if(dolly_unformat_selective_journal_decode(trusted.payload,trusted.payload_size,j) &&
       !j->reference.start && j->reference.length==dolly_block_size(reference)) {
        RestoreImageCheck ctx={image,approved,approved_size};
        const DollyVetSectorIO reader={&ctx,restore_image_idle,NULL,restore_image_sector,NULL};
        /* This is an image-content match against the independent approval,
         * not physical identity or permission to write through a controller. */
        if(stage)result=execute(stage,disk_bytes,j->media_id,reference,&j->reference,
                   restore,size,mode,restore_image_match,&ctx,hooks,1,NULL,TRANSACT_STAGED);
        else result=dolly_unformat_selective_verify_restore(&reader,disk_bytes,j->media_id,
                   reference,&j->reference,restore,size,restore_image_match,&ctx,hooks);
    }
    free(j);
    return result;
}

int dolly_unformat_selective_receipt_matches_partition(const void *packet,size_t bytes,
    unsigned partition,uint64_t start,uint64_t length) {
    DollyUnformatResumeIff env;
    if(!partition || !length || !dolly_unformat_resume_iff_decode(packet,bytes,&env) ||
       (env.engine!=DOLLY_UNFORMAT_RESUME_DUF1 && env.engine!=DOLLY_UNFORMAT_RESUME_OFS_LOCAL) ||
       env.start!=start || env.length!=length)
        return 0;
    DollyUnformatSelectiveJournal *j=malloc(sizeof(*j));
    if(!j)return 0;
    const int ok=dolly_unformat_selective_journal_decode(env.payload,env.payload_size,j) &&
        j->target.dos_type==env.original_dos_type && j->partition==partition &&
        j->target.start==start && j->target.length==length;
    free(j);
    return ok;
}

DollyVetSectorResult dolly_unformat_selective_inspect_image(DollyBlockSource *image,
    DollyBlockSource *reference,const void *restore,size_t size,const void *approved,
    size_t approved_size,const DollyVetHooks *hooks) {
    return restore_image_common(image,NULL,dolly_block_size(image),reference,restore,size,
                         approved,approved_size,DOLLY_UNFORMAT_SELECTIVE_RESUME,hooks);
}

DollyVetSectorResult dolly_unformat_selective_restore_staged_image(const DollyVetSectorIO *stage,
    uint64_t bytes,DollyBlockSource *reference,const void *restore,size_t size,const void *approved,
    size_t approved_size,DollyUnformatSelectiveMode mode,const DollyVetHooks *hooks) {
    if(mode!=DOLLY_UNFORMAT_SELECTIVE_RESUME && mode!=DOLLY_UNFORMAT_SELECTIVE_UNDO)
        return DOLLY_VET_SECTOR_REFUSED;
    return restore_image_common(NULL,stage,bytes,reference,restore,size,approved,approved_size,mode,hooks);
}

static DollyUnformatFfsResult review_image(DollyBlockSource *image,
    const unsigned char id[32],unsigned part,const DollyVetLayout *expected,DollyBlockSource *ref,
    const DollyUnformatFfsSelectedHeader *selected,const char *const *paths,unsigned n,
    const DollyVetHooks *hooks,void **out,size_t *out_size,int local) {
    if(out)*out=NULL;
    if(out_size)*out_size=0;
    if(!image || (!local && !ref) || !expected || !paths || !out || !out_size)return DOLLY_UNFORMAT_FFS_REFUSED;
    RestoreImageCheck ctx={.image=image};
    const DollyVetSectorIO reader={&ctx,restore_image_idle,NULL,restore_image_sector,NULL};
    const DollyVetLayout reference={0,local?0:dolly_block_size(ref),BS,expected->reserved,expected->dos_type};
    DollyUnformatSelectiveJournal *j=malloc(sizeof(*j));
    if(!j)return DOLLY_UNFORMAT_FFS_REFUSED;
    unsigned char boot[BS];
    DollyUnformatFfsResult result=prepare(&reader,dolly_block_size(image),id,part,ref,
                                         local?NULL:&reference,selected,n,hooks,j,expected,paths,boot);
    unsigned char *payload=NULL;
    if(result==DOLLY_UNFORMAT_FFS_READY) {
        result=DOLLY_UNFORMAT_FFS_REFUSED;
        const size_t len=dolly_unformat_selective_journal_size(j);
        payload=len?malloc(len):NULL;
        if(payload && dolly_unformat_selective_journal_encode(j,payload,len)) {
            const DollyUnformatResumeIff iff={j->target.start,j->target.length,j->target.dos_type,
                local?DOLLY_UNFORMAT_RESUME_OFS_LOCAL:DOLLY_UNFORMAT_RESUME_DUF1,boot,boot,payload,len};
            const size_t size=dolly_unformat_resume_iff_size(&iff);
            void *packet=size?malloc(size):NULL;
            if(packet && dolly_unformat_resume_iff_encode(&iff,packet,size)) {
                *out=packet;*out_size=size;result=DOLLY_UNFORMAT_FFS_READY;
            } else free(packet);
        }
    }
    free(payload);free(j);
    return result;
}

DollyUnformatFfsResult dolly_unformat_selective_review_image(DollyBlockSource *image,
    const unsigned char id[32],unsigned part,const DollyVetLayout *expected,DollyBlockSource *ref,
    const DollyUnformatFfsSelectedHeader *selected,const char *const *paths,unsigned n,
    const DollyVetHooks *hooks,void **out,size_t *out_size) {
    return review_image(image,id,part,expected,ref,selected,paths,n,hooks,out,out_size,0);
}

DollyUnformatFfsResult dolly_unformat_ofs_local_review_image(DollyBlockSource *image,
    const unsigned char id[32],unsigned part,const DollyVetLayout *expected,
    const DollyUnformatFfsSelectedHeader *selected,const char *const *paths,unsigned n,
    const DollyVetHooks *hooks,void **out,size_t *out_size) {
    return review_image(image,id,part,expected,NULL,selected,paths,n,hooks,out,out_size,1);
}

DollyUnformatFfsResult dolly_unformat_ofs_local_review_restart(DollyBlockSource *raw,
    const unsigned char id[32],unsigned part,const DollyVetLayout *expected,
    const DollyUnformatFfsSelectedHeader *selected,const char *const *paths,unsigned n,
    const DollyVetHooks *hooks,void **out,size_t *out_size) {
    if(out)*out=NULL;
    if(out_size)*out_size=0;
    if(!layout_ok(expected,dolly_block_size(raw)))return DOLLY_UNFORMAT_FFS_REFUSED;
    DollyUnformatRestartView view={.raw=raw,.start=expected->start,.dos_type=expected->dos_type};
    DollyBlockSource *scoped=NULL;
    if(dolly_unformat_restart_open(&view,leave,&scoped)!=DOLLY_BLOCK_OK)
        return DOLLY_UNFORMAT_FFS_REFUSED;
    /* Substitute only the four-byte signature. No hypothetical root,
     * bitmap, header or cache sector is accepted by the local planner. */
    const DollyUnformatFfsResult result=review_image(scoped,id,part,expected,NULL,
        selected,paths,n,hooks,out,out_size,1);
    dolly_block_close(scoped);
    return result;
}

/* Build one fresh proposal, not a reconstruction of past approval.
 * Any substituted sector must be exactly recognized by the resulting
 * transaction against the raw disk, including sequence and full digest. */
static DollyUnformatFfsResult review_restart(DollyBlockSource *raw,
    const unsigned char id[32],unsigned part,const DollyVetLayout *expected,DollyBlockSource *ref,
    const DollyUnformatFfsSelectedHeader *selected,const char *const *paths,unsigned n,
    const DollyVetHooks *hooks,void **out,size_t *out_size,int final_only,int staged_cache) {
    if(!out || !out_size)return DOLLY_UNFORMAT_FFS_REFUSED;
    *out=NULL;*out_size=0;
    const uint64_t bytes=dolly_block_size(raw);
    if(!layout_ok(expected,bytes) ||
       (staged_cache ? !dolly_unformat_selective_cached(expected->dos_type) :
                       !dolly_unformat_selective_type(expected->dos_type)) ||
       !ref || dolly_block_size(ref)!=expected->length ||
       !selected || !n || n>DOLLY_UNFORMAT_FFS_SELECT_MAX_FILES)return DOLLY_UNFORMAT_FFS_REFUSED;

    enum { LIMIT=1+DOLLY_VET_BITMAP_MAX_PAGES+DOLLY_UNFORMAT_FFS_SELECT_MAX_ENTRIES };
    Progress p={hooks,0};
    const DollyVetHooks check={&p,progress,emit};
    DollyVetRootChecksumPlan *patch=malloc(LIMIT*sizeof(*patch));
    DollyBlockSource *view=NULL;
    DollyUnformatRestartView candidate={.raw=raw,.start=expected->start,
        .dos_type=expected->dos_type};
    DollyUnformatFfsResult result=DOLLY_UNFORMAT_FFS_REFUSED;
    if(!patch || dolly_unformat_restart_open(&candidate,leave,&view)!=DOLLY_BLOCK_OK)goto done;
    const DollyUnformatRestartRoot root_state=dolly_unformat_restart_root(view,expected,patch);
    if((root_state==DOLLY_RESTART_FINAL_ROOT)!=!!final_only)goto done;
    /* Never fabricate a cache before-image. The normal planner checks the
     * original directory cache pages against the reference and the empty
     * root cache against the quick-format rules. The overlay below only
     * reconstructs the root, bitmaps and selected entry headers. */
    if(root_state) {
        if(!dolly_unformat_restart_empty_maps(view,expected,patch,&candidate.patch_count))goto done;
        const uint32_t root=(uint32_t)((patch[0].offset-expected->start)/BS);
        unsigned seen=0;
        uint32_t nodes[DOLLY_UNFORMAT_FFS_SELECT_MAX_ENTRIES];
        const uint32_t blocks=(uint32_t)(expected->length/BS);
        for(unsigned i=0;i<n;++i) {
            uint32_t block=selected[i].block;
            for(unsigned depth=0;block!=root;++depth) {
                if(depth>=DOLLY_UNFORMAT_FFS_SELECT_MAX_ENTRIES ||
                   block<expected->reserved || block>=blocks)goto done;
                unsigned k=0;
                while(k<seen && nodes[k]!=block)++k;
                if(k<seen)break;
                if(seen>=DOLLY_UNFORMAT_FFS_SELECT_MAX_ENTRIES || candidate.patch_count>=LIMIT)
                    goto done;
                nodes[seen++]=block;
                DollyVetRootChecksumPlan *q=patch+candidate.patch_count;
                q->offset=expected->start+(uint64_t)block*BS;
                for(unsigned j=0;j<candidate.patch_count;++j)if(patch[j].offset==q->offset)goto done;
                if(!progress(&p,DOLLY_VET_HISTORY,(uint64_t)block*BS) ||
                   dolly_block_read(raw,q->offset,q->before,BS).status!=DOLLY_BLOCK_OK ||
                   dolly_block_read(ref,(uint64_t)block*BS,q->after,BS).status!=DOLLY_BLOCK_OK ||
                   get32(q->after)!=2u || get32(q->after+4)!=block ||
                   get32(q->after+508)!=(depth?2u:UINT32_MAX-2u))goto done;
                block=get32(q->after+500u);
                if(memcmp(q->before,q->after,BS))++candidate.patch_count;
            }
        }
        candidate.patch=patch;
    }
    result=dolly_unformat_selective_review_image(view,id,part,expected,ref,selected,paths,n,
                                                &check,out,out_size);
    if(result==DOLLY_UNFORMAT_FFS_READY) {
        RestoreImageCheck proof={raw,*out,*out_size};
        const DollyVetSectorIO reader={&proof,restore_image_idle,NULL,restore_image_sector,NULL};
        const DollyVetLayout reference={0,expected->length,BS,expected->reserved,expected->dos_type};
        if(execute(&reader,bytes,id,ref,&reference,*out,*out_size,DOLLY_UNFORMAT_SELECTIVE_RESUME,
                restore_image_match,&proof,&check,1,NULL,
                final_only?INSPECT_ABORTED_FINAL:INSPECT_ABORTED)!=DOLLY_VET_SECTOR_VERIFIED) {
            free(*out);*out=NULL;*out_size=0;
            result=DOLLY_UNFORMAT_FFS_REFUSED;
        }
    }
done:
    dolly_block_close(view);free(patch);
    return p.stopped?DOLLY_UNFORMAT_FFS_STOPPED:result;
}

DollyUnformatFfsResult dolly_unformat_selective_review_restart(DollyBlockSource *raw,
    const unsigned char id[32],unsigned part,const DollyVetLayout *expected,DollyBlockSource *ref,
    const DollyUnformatFfsSelectedHeader *selected,const char *const *paths,unsigned n,
    const DollyVetHooks *hooks,void **out,size_t *out_size,int final_only) {
    return review_restart(raw,id,part,expected,ref,selected,paths,n,hooks,out,out_size,final_only,0);
}

DollyUnformatFfsResult dolly_unformat_selective_review_cached_stage_restart(DollyBlockSource *raw,
    const unsigned char id[32],unsigned part,const DollyVetLayout *expected,DollyBlockSource *ref,
    const DollyUnformatFfsSelectedHeader *selected,const char *const *paths,unsigned n,
    const DollyVetHooks *hooks,void **out,size_t *out_size) {
    return review_restart(raw,id,part,expected,ref,selected,paths,n,hooks,out,out_size,0,1);
}

DollyVetSectorResult dolly_unformat_selective_apply_staged_image(const DollyVetSectorIO *stage,
    uint64_t bytes,const unsigned char id[32],DollyBlockSource *reference,
    const DollyVetLayout *expected,const void *packet,size_t size,DollyUnformatSelectiveDurable persist,
    void *context,const DollyVetHooks *hooks,int *offer) {
    if(offer)*offer=0;
    if(!stage || !id || !reference || !expected || !persist || !packet)return DOLLY_VET_SECTOR_REFUSED;
    DollyUnformatResumeIff iff;
    if(!dolly_unformat_resume_iff_decode(packet,size,&iff) ||
       iff.engine!=DOLLY_UNFORMAT_RESUME_DUF1)return DOLLY_VET_SECTOR_REFUSED;
    DollyUnformatSelectiveJournal *j=malloc(sizeof(*j));
    if(!j)return DOLLY_VET_SECTOR_REFUSED;
    const DollyVetLayout flat={0,dolly_block_size(reference),BS,expected->reserved,expected->dos_type};
    const int ok=dolly_unformat_selective_journal_decode(iff.payload,iff.payload_size,j) &&
                 layout_same(&j->reference,&flat) && layout_same(&j->target,expected);
    free(j);
    if(!ok)return DOLLY_VET_SECTOR_REFUSED;
    return execute(stage,bytes,id,reference,&flat,packet,size,
               DOLLY_UNFORMAT_SELECTIVE_APPLY,persist,context,hooks,1,offer,TRANSACT_STAGED);
}
