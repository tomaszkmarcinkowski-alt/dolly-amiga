#include "dolly_unformat_reference_txn.h"
#include "dolly_unformat_resume_iff.h"
#include "dolly_unformat_pfs_patch.h"
#include "dolly_unformat_sfs.h"
#include "dolly_rdb.h"
#include <stdlib.h>
#include <string.h>

#define PFS1 UINT32_C(0x50465301)
#define PFS3 UINT32_C(0x50465303)
#define SFS0 UINT32_C(0x53465300)
#define SFS2 UINT32_C(0x53465302)
enum { BS=512, HDR=160, REC=8+2*BS, DIG=DOLLY_SHA256_BYTES, RDB_SCAN=16,
       PACKET_MAX=HDR+DOLLY_UNFORMAT_REFERENCE_MAX_PATCHES*REC+DIG };
static const unsigned char magic[8]={'D','U','R','1',13,10,26,10};

static uint32_t get32(const unsigned char *p) {
    return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];
}
static uint64_t get64(const unsigned char *p) {return (uint64_t)get32(p)<<32|get32(p+4);}
static void put32(unsigned char *p,uint32_t v) {
    p[0]=(unsigned char)(v>>24);p[1]=(unsigned char)(v>>16);
    p[2]=(unsigned char)(v>>8);p[3]=(unsigned char)v;
}
static void put64(unsigned char *p,uint64_t v) {put32(p,(uint32_t)(v>>32));put32(p+4,(uint32_t)v);}
static int nonzero(const unsigned char *p,unsigned n) {
    unsigned any=0;while(n--)any|=*p++;
    return any!=0;
}
static int same_extent(const DollyVetLayout *a,const DollyVetLayout *b) {
    return a->start==b->start && a->length==b->length && a->block_bytes==b->block_bytes &&
           a->reserved==b->reserved && a->dos_type==b->dos_type;
}
static int pfs(const DollyVetLayout *l) {
    return l->dos_type==PFS3;
}
enum { SFS_LOCAL_FULL=1, SFS_LOCAL_SELECT=2 };
static int sfs_local_journal(const DollyUnformatReferenceJournal *j) {
    /* The legacy reference has zero here. Local markers are recipe
     * discriminators, not additional sectors to modify. */
    if(pfs(&j->layout))return 0;
    if(j->root_end==j->layout.start)return SFS_LOCAL_FULL;
    if(j->root_end==j->layout.start+BS)return SFS_LOCAL_SELECT;
    return 0;
}

static int sfs_local_mode(DollyUnformatResumeEngine engine) {
    return engine==DOLLY_UNFORMAT_RESUME_SFS_LOCAL?SFS_LOCAL_FULL:
           engine==DOLLY_UNFORMAT_RESUME_SFS_SELECT?SFS_LOCAL_SELECT:0;
}

static const unsigned sfs_local_blocks[DOLLY_SFS_LOCAL_PROJECTION_SECTORS]={2,3,4,6,7,8,34};

static int selected_sfs_scope(const DollyUnformatReferenceJournal *j) {
    unsigned common=0,child_hash=0,child_dir=0;
    for(unsigned i=0;i<j->count;++i) {
        const DollyVetRootChecksumPlan *p=&j->patches[i];
        if(p->offset<j->layout.start || (p->offset-j->layout.start)%BS)return 0;
        const uint64_t block=(p->offset-j->layout.start)/BS;
        unsigned k=0;
        while(k<DOLLY_SFS_LOCAL_PROJECTION_SECTORS && sfs_local_blocks[k]!=block)++k;
        if(k<DOLLY_SFS_LOCAL_PROJECTION_SECTORS) {
            common|=1u<<k;
        } else if(block>=9u && block<34u && !memcmp(p->before,p->after,4u)) {
            if(!memcmp(p->after,"HTAB",4u))++child_hash;
            else if(!memcmp(p->after,"OBJC",4u))++child_dir;
            else return 0;
        } else return 0;
    }
    /* ADM, root hash, index and root directory are required. The
     * counter, extent and bitmap do not change for empty files only. */
    const unsigned mandatory=1u|4u|16u|32u, allocation=2u|8u|64u;
    return (common&mandatory)==mandatory && (!(common&allocation) || (common&allocation)==allocation) &&
           child_hash==1u && child_dir==1u;
}

static int valid_disk(uint64_t bytes) {
    return !(bytes%BS) && bytes>=RDB_SCAN*BS && bytes/BS<=DOLLY_PFS_AUDIT_MAX_BLOCKS;
}
static int valid_extent(const DollyVetLayout *l,uint64_t bytes) {
    return (pfs(l) || l->dos_type==SFS0 || l->dos_type==SFS2) && l->block_bytes==BS &&
           l->reserved==2u && !(l->start%BS) && !(l->length%BS) && l->start<=bytes &&
           l->length<=bytes-l->start && l->start>=RDB_SCAN*BS && l->length>=4u*BS;
}

static unsigned priority(const DollyUnformatReferenceJournal *j,uint64_t off) {
    if(pfs(&j->layout)) {
        const uint64_t root=j->layout.start+2u*BS;
        return off==root?2u:off<j->root_end?1u:0u;
    }
    return off==j->layout.start?2u:off==j->area_end-BS?1u:0u;
}

static int journal_ok(const DollyUnformatReferenceJournal *j) {
    if(!j || !valid_disk(j->disk_bytes) || !valid_extent(&j->layout,j->disk_bytes) ||
       !j->partition || j->partition>DOLLY_RDB_MAX_PARTITIONS ||
       !nonzero(j->media_id,DOLLY_UNFORMAT_REFERENCE_ID_BYTES) ||
       !nonzero(j->original_sha256,DIG) || !nonzero(j->reference_sha256,DIG) ||
       !j->count || j->count>DOLLY_UNFORMAT_REFERENCE_MAX_PATCHES ||
       j->area_end%BS || j->area_end>j->layout.start+j->layout.length)return 0;
    uint64_t first=j->layout.start;
    if(pfs(&j->layout)) {
        first+=2u*BS;
        if(j->count>DOLLY_UNFORMAT_PFS_PATCH_MAX || j->root_end%BS ||
           first>=j->root_end || j->root_end>j->area_end ||
           j->area_end==j->layout.start+j->layout.length)return 0;
    } else if(sfs_local_journal(j)) {
        if(j->area_end!=j->layout.start+j->layout.length)return 0;
        if(sfs_local_journal(j)==SFS_LOCAL_SELECT) {
            if(j->count>9u || !selected_sfs_scope(j))return 0;
        } else {
            if(j->count!=DOLLY_SFS_LOCAL_PROJECTION_SECTORS)return 0;
            for(unsigned i=0;i<j->count;++i)
                if(j->patches[i].offset!=first+(uint64_t)sfs_local_blocks[i]*BS)return 0;
        }
    } else if(j->root_end || j->area_end!=j->layout.start+j->layout.length ||
              j->count<2u || j->count>DOLLY_UNFORMAT_SFS_MAX_PATCHES ||
              j->patches[j->count-1u].offset!=first ||
              j->patches[j->count-2u].offset!=j->area_end-BS)return 0;
    for(unsigned i=0;i<j->count;++i) {
        const DollyVetRootChecksumPlan *p=&j->patches[i];
        if(p->offset<first || p->offset>=j->area_end || p->offset%BS ||
           !memcmp(p->before,p->after,BS))return 0;
        if(i) {
            const uint64_t prev=j->patches[i-1u].offset;
            if(priority(j,prev)>priority(j,p->offset) ||
               (priority(j,prev)==priority(j,p->offset) && prev>=p->offset))return 0;
        }
    }
    return 1;
}

size_t dolly_unformat_reference_journal_size(const DollyUnformatReferenceJournal *j) {
    return journal_ok(j)?HDR+j->count*REC+DIG:0u;
}

int dolly_unformat_reference_journal_encode(const DollyUnformatReferenceJournal *j,
                                            void *packet,size_t bytes) {
    if(!packet || !bytes || bytes!=dolly_unformat_reference_journal_size(j))return 0;
    unsigned char *p=packet;
    memset(p,0,HDR);
    memcpy(p,magic,sizeof(magic));put64(p+8,j->disk_bytes);
    put64(p+16,j->layout.start);put64(p+24,j->layout.length);
    put64(p+32,j->root_end);put64(p+40,j->area_end);
    put32(p+48,j->layout.dos_type);put32(p+52,j->layout.reserved);
    put32(p+56,j->partition);put32(p+60,j->count);
    memcpy(p+64,j->media_id,32u);
    memcpy(p+96,j->original_sha256,DIG);memcpy(p+128,j->reference_sha256,DIG);
    for(unsigned i=0;i<j->count;++i) {
        unsigned char *r=p+HDR+i*REC;
        put64(r,j->patches[i].offset);
        memcpy(r+8,j->patches[i].before,BS);memcpy(r+8+BS,j->patches[i].after,BS);
    }
    dolly_sha256_once(p,bytes-DIG,p+bytes-DIG);
    return 1;
}

int dolly_unformat_reference_journal_decode(const void *packet,size_t bytes,
                                            DollyUnformatReferenceJournal *j) {
    if(!j)return 0;
    memset(j,0,sizeof(*j));
    if(!packet || bytes<HDR+REC+DIG || bytes>PACKET_MAX)return 0;
    const unsigned char *p=packet;
    const uint32_t count=get32(p+60);
    unsigned char digest[DIG];
    if(memcmp(p,magic,sizeof(magic)) || count>DOLLY_UNFORMAT_REFERENCE_MAX_PATCHES ||
       bytes!=HDR+count*REC+DIG)return 0;
    dolly_sha256_once(p,bytes-DIG,digest);
    if(memcmp(digest,p+bytes-DIG,DIG))return 0;
    j->disk_bytes=get64(p+8);
    j->layout=(DollyVetLayout){get64(p+16),get64(p+24),BS,get32(p+52),get32(p+48)};
    j->root_end=get64(p+32);j->area_end=get64(p+40);
    j->partition=get32(p+56);j->count=count;
    memcpy(j->media_id,p+64,32u);
    memcpy(j->original_sha256,p+96,DIG);memcpy(j->reference_sha256,p+128,DIG);
    for(unsigned i=0;i<j->count;++i) {
        const unsigned char *r=p+HDR+i*REC;
        j->patches[i].offset=get64(r);
        memcpy(j->patches[i].before,r+8,BS);memcpy(j->patches[i].after,r+8+BS,BS);
    }
    if(journal_ok(j))return 1;
    memset(j,0,sizeof(*j));
    return 0;
}

typedef struct Progress {const DollyVetHooks *outer;int stopped;} Progress;
static int forward_poll(void *raw,DollyVetStage stage,uint64_t at) {
    Progress *p=raw;
    if(p->outer && p->outer->poll && !p->outer->poll(p->outer->context,stage,at))p->stopped=1;
    return !p->stopped;
}
static int pfs_poll(void *raw,DollyUnformatPfsStage stage,uint64_t at,uint64_t total) {
    (void)stage;(void)total;return forward_poll(raw,DOLLY_VET_HISTORY,at);
}
static int read_at(DollyBlockSource *s,uint64_t at,void *buf,size_t n) {
    const DollyBlockReadResult r=dolly_block_read(s,at,buf,n);
    return r.status==DOLLY_BLOCK_OK && r.bytes_read==n;
}

static int rdb_extent(DollyBlockSource *s,unsigned part,DollyVetLayout *out) {
    const uint64_t size=dolly_block_size(s);
    unsigned char header[BS],b[BS];
    DollyRdb *m=malloc(sizeof(*m));
    int ok=0;
    if(!m || !part || !valid_disk(size) ||
       dolly_rdb_scan(s,0,BS,RDB_SCAN,m)!=DOLLY_RDB_OK || m->header_block || part>m->partition_count ||
       !read_at(s,0,header,BS) || get32(header+4)<38u || get32(header+128) ||
       get32(header+24)!=UINT32_MAX || get32(header+36)!=UINT32_MAX ||
       (header[510]==0x55u && header[511]==0xaau))goto done;
    uint64_t high=(uint64_t)get32(header+132)+1u;
    if(high<RDB_SCAN)high=RDB_SCAN;
    if(high>32768u || high>size/BS)goto done;
    for(unsigned k=1;k<RDB_SCAN;++k)
        if(!read_at(s,(uint64_t)k*BS,b,BS) || !memcmp(b,"RDSK",4))goto done;
    for(unsigned i=0;i<m->partition_count;++i) {
        const DollyPartition *p=&m->partitions[i];
        if(!p->low_cylinder || !p->descriptor_block || p->descriptor_block>=high ||
           p->start_bytes<high*BS || p->start_bytes>size || p->length_bytes>size-p->start_bytes)
            goto done;
        for(unsigned k=0;k<i;++k) {
            const DollyPartition *q=&m->partitions[k];
            if(p->start_bytes<q->start_bytes+q->length_bytes &&
               q->start_bytes<p->start_bytes+p->length_bytes)goto done;
        }
    }
    const DollyPartition *p=&m->partitions[part-1u];
    *out=(DollyVetLayout){p->start_bytes,p->length_bytes,BS,p->reserved_blocks,p->dos_type};
    if(!valid_extent(out,size) || !p->dos_type_present || p->block_size_longwords!=BS/4u ||
       p->sectors_per_block!=1u || p->sector_origin || p->preallocated_blocks)goto done;
    /* One selected filesystem handler at most; rely on the checked
     * FSHD/LSEG chain reader. No unexamined secondary handler chains. */
    const uint32_t fs=get32(header+32);
    if(fs!=UINT32_MAX) {
        DollyRdbHandler handler;
        if(!fs || fs>=high || !read_at(s,(uint64_t)fs*BS,b,BS) ||
           get32(b+16)!=UINT32_MAX || get32(b+32)!=p->dos_type ||
           dolly_rdb_find_handler(s,0,p->dos_type,&handler)!=DOLLY_RDB_OK)goto done;
    }
    ok=1;
done:
    free(m);return ok;
}

static int derive(DollyBlockSource *disk,DollyBlockSource *ref,Progress *progress,
                  DollyUnformatReferenceJournal *j,int local_sfs) {
    DollyVetLayout rl;
    if(!rdb_extent(disk,j->partition,&j->layout) || !rdb_extent(ref,j->partition,&rl) ||
       !same_extent(&j->layout,&rl))return 0;
    if(local_sfs) {
        if(pfs(&j->layout))return 0;
        if(local_sfs==SFS_LOCAL_SELECT) {
            j->root_end=j->layout.start+BS;
            j->area_end=j->layout.start+j->layout.length;
            j->count=0;
            for(unsigned k=2u;k<=34u;++k) {
                unsigned char before[BS],after[BS];
                const uint64_t at=j->layout.start+(uint64_t)k*BS;
                if(at>=j->area_end || !read_at(disk,at,before,BS) || !read_at(ref,at,after,BS))return 0;
                if(!memcmp(before,after,BS))continue;
                if(j->count>=9u)return 0;
                DollyVetRootChecksumPlan *p=&j->patches[j->count++];
                p->offset=at;
                memcpy(p->before,before,BS);memcpy(p->after,after,BS);
            }
            return selected_sfs_scope(j);
        }
        j->root_end=j->layout.start;
        j->area_end=j->layout.start+j->layout.length;
        j->count=DOLLY_SFS_LOCAL_PROJECTION_SECTORS;
        for(unsigned i=0;i<j->count;++i) {
            DollyVetRootChecksumPlan *p=&j->patches[i];
            p->offset=j->layout.start+(uint64_t)sfs_local_blocks[i]*BS;
            if(p->offset>=j->area_end || !read_at(disk,p->offset,p->before,BS) ||
               !read_at(ref,p->offset,p->after,BS) || !memcmp(p->before,p->after,BS))return 0;
        }
        return 1;
    }
    if(pfs(&j->layout)) {
        DollyUnformatPfsPatchPlan *plan=malloc(sizeof(*plan));
        if(!plan)return 0;
        const int ok=dolly_unformat_pfs_patch_plan(disk,ref,j->partition,pfs_poll,progress,plan)==
                     DOLLY_UNFORMAT_PFS_READY;
        if(ok) {
            j->count=plan->count;j->root_end=plan->root_end;
            j->area_end=plan->proof.start+(uint64_t)plan->proof.scope.past_metadata*BS;
            for(unsigned i=0;i<j->count;++i) {
                j->patches[i].offset=plan->patches[i].offset;
                memcpy(j->patches[i].before,plan->patches[i].before,BS);
                memcpy(j->patches[i].after,plan->patches[i].after,BS);
            }
        }
        free(plan);return ok;
    }
    DollyUnformatSfsPlan *plan=malloc(sizeof(*plan));
    if(!plan)return 0;
    const DollyVetHooks h={progress,forward_poll,NULL};
    const int ok=dolly_unformat_sfs_plan(disk,&j->layout,ref,&rl,&h,plan)==DOLLY_UNFORMAT_SFS_READY;
    if(ok) {
        j->count=plan->count;j->root_end=0u;j->area_end=j->layout.start+j->layout.length;
        /* Both roots last: after the interior, trailing then primary. */
        for(unsigned i=1;i<j->count;++i)j->patches[i-1u]=plan->patches[i];
        j->patches[j->count-1u]=plan->patches[0];
    }
    free(plan);return ok;
}

typedef enum View { RAW,NORMAL,PROJECT } View;
typedef struct Guard {
    DollyUnformatResumeIff iff;
    int armed;
} Guard;
typedef struct Live {
    const DollyUnformatReferenceOffline *io;
    const DollyUnformatReferenceJournal *j;
    View view;
    const Guard *guard;
} Live;
static int locked(const Live *v) {
    return v->io->exclusive(v->io->sector.context,v->j->media_id,v->j->disk_bytes) &&
           v->io->sector.idle(v->io->sector.context);
}
static int physical_read(const Live *v,uint64_t at,unsigned char out[BS]) {
    const DollyVetSectorIO *io=&v->io->sector;
    return at<=v->j->disk_bytes-BS && locked(v) && io->read(io->context,at,out,BS);
}
/* Never let a readable DosType escape through the guarded logical view. */
static const unsigned char abrt[4]={'A','B','R','T'};
static int guard_view(const Guard *g,unsigned char b[BS]) {
    if(memcmp(b,abrt,sizeof(abrt)))return 0;
    for(unsigned i=0;i<2;++i) {
        const unsigned char *expected=i?g->iff.final_sector:g->iff.original_sector;
        if(!memcmp(b+4,expected+4,BS-4u)) {
            memcpy(b,expected,4u);
            return 1;
        }
    }
    return 0;
}
static int read_sector(const Live *v,uint64_t at,unsigned char out[BS]) {
    return physical_read(v,at,out) &&
           (!v->guard || !v->guard->armed || at!=v->guard->iff.start || guard_view(v->guard,out));
}
static int write_physical(const Live *v,uint64_t at,const unsigned char b[BS],int *attempted,int sync) {
    const DollyVetSectorIO *io=&v->io->sector;
    unsigned char check[BS];
    if(!locked(v))return 0;
    *attempted=1;
    return io->write(io->context,at,b,BS) && locked(v) && (!sync || io->flush(io->context)) &&
           physical_read(v,at,check) && !memcmp(check,b,BS);
}
static int classify(const DollyVetRootChecksumPlan *p,const unsigned char raw[BS]) {
    if(!memcmp(raw,p->before,BS))return 0;
    if(!memcmp(raw,p->after,BS))return 1;
    return -1;
}
static unsigned at_sector(const DollyUnformatReferenceJournal *j,uint64_t at) {
    unsigned i=0;
    while(i<j->count && j->patches[i].offset!=at)++i;
    return i;
}
static int normalize(const Live *v,uint64_t off,unsigned char b[BS]) {
    if(v->view==RAW)return 1;
    const unsigned i=at_sector(v->j,off);
    if(i==v->j->count)return 1;
    const DollyVetRootChecksumPlan *p=&v->j->patches[i];
    const int state=classify(p,b);
    if(state<0 || (v->view==PROJECT && state!=0))return 0;
    memcpy(b,v->view==PROJECT?p->after:p->before,BS);
    return 1;
}

static DollyBlockReadResult live_read(void *raw,uint64_t at,void *dst,size_t n) {
    const Live *v=raw;
    unsigned char b[BS],*out=dst;
    size_t read=0;
    while(read<n) {
        const size_t within=(size_t)((at+read)%BS);
        const uint64_t off=at+read-within;
        const size_t remaining=n-read;
        if(!within && remaining>=2u*BS && v->io->read_aligned) {
            const size_t batch=(remaining>16384u?16384u:remaining)&~(size_t)(BS-1u);
            if(off>v->j->disk_bytes || batch>v->j->disk_bytes-off || !locked(v) ||
               !v->io->read_aligned(v->io->sector.context,off,out+read,batch))
                return (DollyBlockReadResult){DOLLY_BLOCK_EIO,read};
            for(size_t k=0;k<batch;k+=BS) {
                unsigned char *sector=out+read+k;
                if((v->guard && v->guard->armed && off+k==v->guard->iff.start &&
                    !guard_view(v->guard,sector)) || !normalize(v,off+k,sector))
                    return (DollyBlockReadResult){DOLLY_BLOCK_EIO,read+k};
            }
            read+=batch;
        } else {
            const size_t k=BS-within<remaining?BS-within:remaining;
            if(!read_sector(v,off,b) || !normalize(v,off,b))
                return (DollyBlockReadResult){DOLLY_BLOCK_EIO,read};
            memcpy(out+read,b+within,k);
            read+=k;
        }
    }
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,n};
}
static void leave_open(void *context) {(void)context;}
static int open_view(Live *v,DollyBlockSource **out) {
    return dolly_block_open_backend(v->j->disk_bytes,live_read,leave_open,v,out)==DOLLY_BLOCK_OK;
}
/* Start over restores only a well-attested signature in the read view.
 * PFS3AIO's standard formatted boot area is otherwise zero; the compact
 * local PFS planner also independently requires a PFS/1 root at block 2.
 * For SFS the retained checksum must already validate the RDB signature. */
static int start_over_boot(const Live *raw,DollyBlockSource *disk,unsigned part,
                           Guard *guard,unsigned char boot[BS]) {
    DollyVetLayout layout;
    if(!rdb_extent(disk,part,&layout) || !physical_read(raw,layout.start,boot) ||
       memcmp(boot,abrt,4u))return 0;
    uint32_t type=layout.dos_type;
    if(pfs(&layout)) {
        unsigned char extra[BS];
        if(nonzero(boot+4u,BS-4u) ||
           !physical_read(raw,layout.start+BS,extra) || nonzero(extra,BS) ||
           !physical_read(raw,layout.start+2u*BS,extra) || get32(extra)!=PFS1)return 0;
        type=PFS1;
    }
    put32(boot,type);
    if(!pfs(&layout)) {
        uint32_t checksum=type==SFS2?2u:1u;
        for(unsigned i=0;i<BS;i+=4u)checksum+=get32(boot+i);
        if(checksum || get32(boot+8u))return 0;
    }
    guard->iff.start=layout.start;guard->iff.length=layout.length;
    guard->iff.original_dos_type=type;
    guard->iff.original_sector=guard->iff.final_sector=boot;
    guard->armed=1;
    return 1;
}

static int setup_io(const DollyUnformatReferenceOffline *a,const DollyUnformatReferenceJournal *j) {
    if(!a || !a->exclusive || !a->sector.idle || !a->sector.flush ||
       !a->sector.read || !a->sector.write)return 0;
    const Live v={a,j,RAW,NULL};
    return locked(&v) && a->sector.flush(a->sector.context) && locked(&v);
}
static int digest_reader(DollyBlockSource *s,uint64_t bytes,Progress *progress,unsigned char out[DIG]) {
    enum { BATCH=16384u };
    DollySha256 sha;dolly_sha256_init(&sha);
    unsigned char *buf=malloc(BATCH);
    if(!buf)return 0;
    int ok=1;
    for(uint64_t at=0;ok && at<bytes;at+=BATCH) {
        const size_t n=bytes-at<BATCH?(size_t)(bytes-at):BATCH;
        ok=forward_poll(progress,DOLLY_VET_HISTORY,at) && read_at(s,at,buf,n);
        if(ok)dolly_sha256_update(&sha,buf,n);
    }
    free(buf);
    if(!ok || !forward_poll(progress,DOLLY_VET_HISTORY,bytes))return 0;
    dolly_sha256_final(&sha,out);
    return 1;
}
static int digest_match(DollyBlockSource *s,uint64_t bytes,Progress *p,const unsigned char expected[DIG]) {
    unsigned char d[DIG];
    return dolly_block_size(s)==bytes && digest_reader(s,bytes,p,d) && !memcmp(d,expected,DIG);
}
typedef struct AuditChoice {unsigned part;} AuditChoice;
static int choose(void *raw,const DollyVetPartition *choices,unsigned count) {
    const AuditChoice *c=raw;
    for(unsigned n=0;n<count;++n)if(choices[n].number==c->part)return (int)n;
    return -2;
}
static int clean(DollyBlockSource *s,const DollyUnformatReferenceJournal *j,Progress *p) {
    const DollyVetHooks h={p,forward_poll,NULL};
    AuditChoice c={j->partition};
    DollyVetLayout extent;
    const DollyVetReport r=dolly_vet_image_pick_layout(s,&h,choose,&c,&extent);
    return r.outcome==DOLLY_VET_CHECKED && r.reached_end && !r.issues && same_extent(&extent,&j->layout);
}
static int prove_shadow(const DollyUnformatReferenceOffline *io,DollyBlockSource *ref,
    const DollyUnformatReferenceJournal *j,Progress *p,const Guard *guard) {
    const size_t capacity=16384u;
    unsigned char *a=malloc(capacity),*b=malloc(capacity);
    DollyBlockSource *shadow=NULL;
    Live v={io,j,PROJECT,guard};
    int ok=a && b && open_view(&v,&shadow) && clean(shadow,j,p);
    for(uint64_t at=0;ok && at<j->disk_bytes;at+=capacity) {
        const size_t n=j->disk_bytes-at<capacity?(size_t)(j->disk_bytes-at):capacity;
        ok=forward_poll(p,DOLLY_VET_HISTORY,at) && read_at(shadow,at,a,n) &&
           read_at(ref,at,b,n) && !memcmp(a,b,n);
    }
    free(a);free(b);dolly_block_close(shadow);
    return ok && forward_poll(p,DOLLY_VET_HISTORY,j->disk_bytes);
}
static int both_digests(DollyBlockSource *normal,DollyBlockSource *ref,
                         const DollyUnformatReferenceJournal *j,Progress *p) {
    return digest_match(normal,j->disk_bytes,p,j->original_sha256) &&
           digest_match(ref,j->disk_bytes,p,j->reference_sha256);
}

DollyUnformatReferenceResult dolly_unformat_reference_prepare(
    const DollyUnformatReferenceOffline *io,uint64_t bytes,const unsigned char id[32],
    unsigned partition,DollyBlockSource *ref,const DollyVetHooks *hooks,
    DollyUnformatReferenceJournal *out) {
    if(!out)return DOLLY_UNFORMAT_REFERENCE_REFUSED;
    memset(out,0,sizeof(*out));
    if(!id || !nonzero(id,32u) || !valid_disk(bytes) || !ref ||
       dolly_block_size(ref)!=bytes || !partition || partition>DOLLY_RDB_MAX_PARTITIONS)
        return DOLLY_UNFORMAT_REFERENCE_REFUSED;
    out->disk_bytes=bytes;out->partition=partition;memcpy(out->media_id,id,32u);
    DollyBlockSource *disk=NULL;
    Progress progress={hooks,0};
    Live live={io,out,RAW,NULL};
    const int ok=setup_io(io,out) && open_view(&live,&disk) &&
           digest_reader(disk,bytes,&progress,out->original_sha256) &&
           digest_reader(ref,bytes,&progress,out->reference_sha256) &&
           derive(disk,ref,&progress,out,0) && journal_ok(out) &&
           prove_shadow(io,ref,out,&progress,NULL) && both_digests(disk,ref,out,&progress) && locked(&live);
    dolly_block_close(disk);
    if(ok)return DOLLY_UNFORMAT_REFERENCE_READY;
    memset(out,0,sizeof(*out));
    return progress.stopped?DOLLY_UNFORMAT_REFERENCE_STOPPED:DOLLY_UNFORMAT_REFERENCE_REFUSED;
}

/* DUP1 is the original single-file encoding. DUP2: magic, BE count,
 * repeated BE node, BE byte length and NUL-terminated path, then DUR1.
 * Replay must regenerate the projection, not infer choices from patches. */
enum { OMIT_HEADER=16, OMIT_PATH=256 };
typedef struct Omission {
    unsigned count;
    DollyPfsUnformatOmission rows[DOLLY_UNFORMAT_SFS_MAX_FILE_LINKS];
    char legacy_path[OMIT_PATH];
} Omission;
static const unsigned char omit_magic[8]={'D','U','P','1',13,10,26,10};
static const unsigned char omit_many_magic[8]={'D','U','P','2',13,10,26,10};

static const unsigned char select_magic[8]={'D','U','S','1',13,10,26,10};

static int parse_omission(const void **packet,size_t *size,Omission *omit,int sfs) {
    const unsigned char *p=*packet;
    size_t left=*size;
    if(left<OMIT_HEADER)return 0;
    if(!sfs && !memcmp(p,omit_magic,sizeof(omit_magic))) {
        const uint32_t n=get32(p+12);
        if(!get32(p+8) || !n || n>=OMIT_PATH || n>left-OMIT_HEADER ||
           memchr(p+OMIT_HEADER,0,n))return 0;
        memcpy(omit->legacy_path,p+OMIT_HEADER,n);
        omit->legacy_path[n]=0;
        omit->count=1u;
        omit->rows[0]=(DollyPfsUnformatOmission){get32(p+8),omit->legacy_path};
        p+=OMIT_HEADER+n;
        left-=OMIT_HEADER+n;
    } else {
        const uint32_t count=get32(p+8);
        if(sfs?(memcmp(p,select_magic,sizeof(select_magic)) ||
                  !count || count>DOLLY_UNFORMAT_SFS_MAX_FILE_LINKS):
               (memcmp(p,omit_many_magic,sizeof(omit_many_magic)) ||
                  count<2u || count>=DOLLY_PFS_UNFORMAT_PREVIEW_MAX))return 0;
        p+=12u;left-=12u;
        uint32_t prev=0;
        for(unsigned i=0;i<count;++i) {
            if(left<8u)return 0;
            const uint32_t node=get32(p),n=get32(p+4u);
            if(node<=prev || n<2u || n>OMIT_PATH || n>left-8u ||
               p[8u+n-1u] || memchr(p+8u,0,n-1u))return 0;
            omit->rows[i]=(DollyPfsUnformatOmission){node,(const char *)(p+8u)};
            prev=node;
            p+=8u+n;left-=8u+n;
        }
        omit->count=count;
    }
    *packet=p;*size=left;
    return 1;
}

int dolly_unformat_reference_iff_journal(const void *iff,size_t bytes,DollyUnformatReferenceJournal *j) {
    DollyUnformatResumeIff env;
    if(!dolly_unformat_resume_iff_decode(iff,bytes,&env))return 0;
    const void *payload=env.payload;
    size_t n=env.payload_size;
    if(env.engine==DOLLY_UNFORMAT_RESUME_PFS_OMIT || env.engine==DOLLY_UNFORMAT_RESUME_SFS_SELECT) {
        Omission omit;
        if(!parse_omission(&payload,&n,&omit,env.engine==DOLLY_UNFORMAT_RESUME_SFS_SELECT))return 0;
    } else if(env.engine!=DOLLY_UNFORMAT_RESUME_PFS_LOCAL &&
              env.engine!=DOLLY_UNFORMAT_RESUME_SFS_LOCAL &&
              env.engine!=DOLLY_UNFORMAT_RESUME_DUR1)return 0;
    return dolly_unformat_reference_journal_decode(payload,n,j);
}

static int build_iff(const DollyUnformatReferenceJournal *j,DollyBlockSource *reference,
                      DollyUnformatResumeEngine engine,const Omission *omit,void **out,size_t *size) {
    if(out)*out=NULL;
    if(size)*size=0;
    if(!out || !size || !journal_ok(j) ||
       sfs_local_journal(j)!=sfs_local_mode(engine))return 0;
    unsigned char boot[BS];
    const unsigned char *original,*final;
    uint32_t type;
    if(sfs_local_journal(j)) {
        if(!reference || dolly_block_size(reference)!=j->disk_bytes ||
           !read_at(reference,j->layout.start,boot,BS) || get32(boot)!=j->layout.dos_type)return 0;
        type=j->layout.dos_type;
        original=final=boot;
    } else if(pfs(&j->layout)) {
        /* PFS3AIO can register PFS/3 while the boot sector says PFS/1.
         * Sector zero is outside the patch footprint and must already
         * be identical to this sector on the independently trusted image. */
        if(!reference || dolly_block_size(reference)!=j->disk_bytes ||
           !read_at(reference,j->layout.start,boot,BS))return 0;
        type=get32(boot);
        if(type!=PFS1 && type!=PFS3)return 0;
        original=final=boot;
    } else {
        const DollyVetRootChecksumPlan *root=&j->patches[j->count-1u];
        type=j->layout.dos_type;
        if(get32(root->before)!=type || get32(root->after)!=type)return 0;
        original=root->before;
        final=root->after;
    }
    const size_t n=dolly_unformat_reference_journal_size(j);
    const int legacy=omit && omit->count==1u && engine!=DOLLY_UNFORMAT_RESUME_SFS_SELECT;
    size_t prefix_bytes=0;
    if(omit) {
        prefix_bytes=legacy?OMIT_HEADER+strlen(omit->rows[0].path):12u;
        if(!legacy)
            for(unsigned i=0;i<omit->count;++i)prefix_bytes+=9u+strlen(omit->rows[i].path);
    }
    unsigned char *payload=malloc(prefix_bytes+n);
    if(!payload)return 0;
    if(legacy) {
        const size_t len=prefix_bytes-OMIT_HEADER;
        memcpy(payload,omit_magic,sizeof(omit_magic));
        put32(payload+8,omit->rows[0].node);
        put32(payload+12,(uint32_t)len);
        memcpy(payload+OMIT_HEADER,omit->rows[0].path,len);
    } else if(omit) {
        memcpy(payload,engine==DOLLY_UNFORMAT_RESUME_SFS_SELECT?select_magic:omit_many_magic,
               sizeof(omit_many_magic));
        put32(payload+8,(uint32_t)omit->count);
        unsigned char *p=payload+12u;
        for(unsigned i=0;i<omit->count;++i) {
            const size_t len=strlen(omit->rows[i].path)+1u;
            put32(p,omit->rows[i].node);put32(p+4,(uint32_t)len);
            memcpy(p+8u,omit->rows[i].path,len);
            p+=8u+len;
        }
    }
    if(!dolly_unformat_reference_journal_encode(j,payload+prefix_bytes,n)) {free(payload);return 0;}
    const DollyUnformatResumeIff env={j->layout.start,j->layout.length,type,
        engine,original,final,payload,prefix_bytes+n};
    const size_t bytes=dolly_unformat_resume_iff_size(&env);
    void *encoded=NULL;
    if(bytes) {
        encoded=malloc(bytes);
        if(encoded && !dolly_unformat_resume_iff_encode(&env,encoded,bytes)) {
            free(encoded);
            encoded=NULL;
        }
    }
    free(payload);
    if(!encoded)return 0;
    *out=encoded;*size=bytes;
    return 1;
}

int dolly_unformat_reference_build_iff(const DollyUnformatReferenceJournal *j,
                                      DollyBlockSource *reference,void **out,size_t *size) {
    return build_iff(j,reference,DOLLY_UNFORMAT_RESUME_DUR1,NULL,out,size);
}

static int local_projection_poll(void *raw,DollyPfsAuditLevel level,uint32_t at,const char *msg) {
    (void)level;(void)msg;
    return forward_poll(raw,DOLLY_VET_HISTORY,at==UINT32_MAX?0u:(uint64_t)at*BS);
}

static int local_projection(DollyBlockSource *disk,unsigned part,Progress *progress,
                            DollyUnformatResumeEngine engine,DollyBlockSource **view,
                            DollyUnformatSfsReview *review,DollyPfsUnformatReview *pfs_review,const Omission *omit) {
    DollyVetLayout layout;
    if(!rdb_extent(disk,part,&layout))return 0;
    if(engine==DOLLY_UNFORMAT_RESUME_PFS_LOCAL)
        return pfs(&layout) && dolly_pfs3_unformat_open_candidate_review(disk,layout.start,layout.length,
                                                  local_projection_poll,progress,view,pfs_review);
    if(engine==DOLLY_UNFORMAT_RESUME_PFS_OMIT)
        return omit && pfs(&layout) &&
               dolly_pfs3_unformat_preview_omit_many(disk,layout.start,layout.length,
                    omit->rows,omit->count,local_projection_poll,progress,view,pfs_review);
    const DollyVetHooks check={progress,forward_poll,NULL};
    if(engine==DOLLY_UNFORMAT_RESUME_SFS_SELECT && omit && !pfs(&layout)) {
        DollyUnformatSfsSelection wanted[DOLLY_UNFORMAT_SFS_MAX_FILE_LINKS];
        for(unsigned i=0;i<omit->count;++i)
            wanted[i]=(DollyUnformatSfsSelection){omit->rows[i].node,omit->rows[i].path};
        return dolly_unformat_sfs_select_projection(disk,&layout,&check,wanted,
                   omit->count,view,review)==DOLLY_UNFORMAT_SFS_READY;
    }
    return engine==DOLLY_UNFORMAT_RESUME_SFS_LOCAL && !pfs(&layout) &&
           dolly_unformat_sfs_open_projection(disk,&layout,&check,view,review)==DOLLY_UNFORMAT_SFS_READY;
}

static DollyUnformatReferenceResult prepare_local(
    const DollyUnformatReferenceOffline *io,uint64_t bytes,const unsigned char id[32],
    unsigned partition,const DollyVetHooks *hooks,DollyUnformatReferenceJournal *out,
    void **packet,size_t *packet_bytes,DollyUnformatResumeEngine engine,
    DollyUnformatSfsReview *review,DollyPfsUnformatReview *pfs_review,const Omission *omit,
    int restart) {
    if(review)memset(review,0,sizeof(*review));
    if(pfs_review)memset(pfs_review,0,sizeof(*pfs_review));
    if(packet)*packet=NULL;
    if(packet_bytes)*packet_bytes=0;
    if(!out)return DOLLY_UNFORMAT_REFERENCE_REFUSED;
    memset(out,0,sizeof(*out));
    if(!id || !nonzero(id,32u) || !valid_disk(bytes) || !partition ||
       partition>DOLLY_RDB_MAX_PARTITIONS || !packet || !packet_bytes)
        return DOLLY_UNFORMAT_REFERENCE_REFUSED;
    out->disk_bytes=bytes;out->partition=partition;memcpy(out->media_id,id,32u);
    DollyBlockSource *disk=NULL,*projection=NULL;
    Progress progress={hooks,0};
    Live live={io,out,RAW,NULL};
    Guard guard={0};
    unsigned char boot[BS];
    int ready=setup_io(io,out) && open_view(&live,&disk);
    if(ready && restart) {
        ready=start_over_boot(&live,disk,partition,&guard,boot);
        if(ready)live.guard=&guard;
    }
    const int ok=ready && digest_reader(disk,bytes,&progress,out->original_sha256) &&
           local_projection(disk,partition,&progress,engine,&projection,review,pfs_review,omit) &&
           digest_reader(projection,bytes,&progress,out->reference_sha256) &&
           derive(disk,projection,&progress,out,sfs_local_mode(engine)) && journal_ok(out) &&
           prove_shadow(io,projection,out,&progress,live.guard) &&
           both_digests(disk,projection,out,&progress) && locked(&live) &&
           build_iff(out,projection,engine,omit,packet,packet_bytes);
    dolly_block_close(projection);dolly_block_close(disk);
    if(ok)return DOLLY_UNFORMAT_REFERENCE_READY;
    if(review)memset(review,0,sizeof(*review));
    if(pfs_review)memset(pfs_review,0,sizeof(*pfs_review));
    memset(out,0,sizeof(*out));
    return progress.stopped?DOLLY_UNFORMAT_REFERENCE_STOPPED:DOLLY_UNFORMAT_REFERENCE_REFUSED;
}

DollyUnformatReferenceResult dolly_unformat_pfs_local_prepare(
    const DollyUnformatReferenceOffline *io,uint64_t bytes,const unsigned char id[32],
    unsigned partition,const DollyVetHooks *hooks,DollyUnformatReferenceJournal *out,
    void **packet,size_t *packet_bytes) {
    return dolly_unformat_pfs_local_prepare_review(io,bytes,id,partition,hooks,out,packet,packet_bytes,NULL);
}
DollyUnformatReferenceResult dolly_unformat_pfs_local_prepare_review(
    const DollyUnformatReferenceOffline *io,uint64_t bytes,const unsigned char id[32],
    unsigned partition,const DollyVetHooks *hooks,DollyUnformatReferenceJournal *out,
    void **packet,size_t *packet_bytes,DollyPfsUnformatReview *review) {
    return prepare_local(io,bytes,id,partition,hooks,out,packet,packet_bytes,
                         DOLLY_UNFORMAT_RESUME_PFS_LOCAL,NULL,review,NULL,0);
}
DollyUnformatReferenceResult dolly_unformat_sfs_local_prepare(
    const DollyUnformatReferenceOffline *io,uint64_t bytes,const unsigned char id[32],
    unsigned partition,const DollyVetHooks *hooks,DollyUnformatReferenceJournal *out,
    void **packet,size_t *packet_bytes,DollyUnformatSfsReview *review) {
    return prepare_local(io,bytes,id,partition,hooks,out,packet,packet_bytes,DOLLY_UNFORMAT_RESUME_SFS_LOCAL,review,NULL,NULL,0);
}

/* The only authorized mid-transaction state is a contiguous prefix of
 * exact postimages followed by exact preimages, in the recorded order.
 * Forward interruption and reverse interruption both leave a prefix. */
static int prefix(const Live *v,unsigned *n) {
    unsigned char b[BS];
    *n=0;
    for(unsigned i=0;i<v->j->count;++i) {
        const DollyVetRootChecksumPlan *p=&v->j->patches[i];
        if(!read_sector(v,p->offset,b))return 0;
        const int c=classify(p,b);
        if(c<0 || (c==1 && *n!=i))return 0;
        if(c==1)++*n;
    }
    return 1;
}
static int rederive(DollyBlockSource *normal,DollyBlockSource *ref,
                    const DollyUnformatReferenceJournal *j,Progress *progress) {
    DollyUnformatReferenceJournal *proof=calloc(1,sizeof(*proof));
    if(!proof)return 0;
    proof->disk_bytes=j->disk_bytes;proof->partition=j->partition;
    int ok=derive(normal,ref,progress,proof,sfs_local_journal(j)) && same_extent(&proof->layout,&j->layout) &&
           proof->count==j->count && proof->root_end==j->root_end && proof->area_end==j->area_end;
    for(unsigned i=0;ok && i<j->count;++i) {
        const DollyVetRootChecksumPlan *a=&j->patches[i],*b=&proof->patches[i];
        ok=a->offset==b->offset && !memcmp(a->before,b->before,BS) && !memcmp(a->after,b->after,BS);
    }
    free(proof);return ok;
}
static int write_checked(const Live *v,unsigned i,int undo,int *attempted) {
    const DollyVetRootChecksumPlan *p=&v->j->patches[i];
    const unsigned char *from=undo?p->after:p->before,*to=undo?p->before:p->after;
    unsigned char b[BS];
    if(!read_sector(v,p->offset,b) || memcmp(b,from,BS))return 0;
    if(v->guard && v->guard->armed && p->offset==v->guard->iff.start) {
        memcpy(b,to,BS);
        memcpy(b,abrt,4u);
        return write_physical(v,p->offset,b,attempted,1);
    }
    return write_physical(v,p->offset,to,attempted,1);
}
static int bound_guard(const DollyUnformatReferenceJournal *j,const Guard *g,DollyBlockSource *ref) {
    const DollyUnformatResumeIff *v=&g->iff;
    unsigned char b[BS];
    if(v->start!=j->layout.start || v->length!=j->layout.length ||
       (v->original_dos_type!=j->layout.dos_type &&
        !(pfs(&j->layout) && v->original_dos_type==PFS1)) ||
       !read_at(ref,v->start,b,BS) || memcmp(b,v->final_sector,BS))return 0;
    const unsigned i=at_sector(j,v->start);
    if(i==j->count)return !memcmp(v->original_sector,v->final_sector,BS);
    return !memcmp(v->original_sector,j->patches[i].before,BS) &&
           !memcmp(v->final_sector,j->patches[i].after,BS);
}

static int sealed_packet(const void *packet,size_t bytes,const unsigned char expected[DIG]) {
    unsigned char digest[DIG];
    const unsigned char *p=packet;
    dolly_sha256_once(p,bytes-DIG,digest);
    return !memcmp(digest,expected,DIG) && !memcmp(digest,p+bytes-DIG,DIG);
}

static DollyVetSectorResult execute(const DollyUnformatReferenceOffline *io,
    uint64_t bytes,const unsigned char id[32],DollyBlockSource *ref,const void *packet,size_t length,
    DollyUnformatReferenceMode mode,DollyUnformatReferenceDurable store,void *opaque,
    const DollyVetHooks *hooks,const void *iff,size_t iff_bytes,int *offer,int volatile_apply,
    DollyUnformatResumeEngine engine) {
    const int local=engine!=DOLLY_UNFORMAT_RESUME_DUR1;
    const int apply=mode==DOLLY_UNFORMAT_REFERENCE_APPLY;
    const int restart=mode==DOLLY_UNFORMAT_REFERENCE_START_OVER;
    Guard guard={0};
    Omission omit={0};
    unsigned char envelope_digest[DIG];
    if(offer)*offer=0;
    if(iff) {
        if(!dolly_unformat_resume_iff_decode(iff,iff_bytes,&guard.iff) ||
           guard.iff.engine!=engine)return DOLLY_VET_SECTOR_REFUSED;
        dolly_sha256_once(iff,iff_bytes,envelope_digest);
        packet=guard.iff.payload;length=guard.iff.payload_size;
        guard.armed=!apply;
        if((engine==DOLLY_UNFORMAT_RESUME_PFS_OMIT || engine==DOLLY_UNFORMAT_RESUME_SFS_SELECT) &&
           !parse_omission(&packet,&length,&omit,engine==DOLLY_UNFORMAT_RESUME_SFS_SELECT))
            return DOLLY_VET_SECTOR_REFUSED;
    }
    if((volatile_apply && (!iff || !apply)) || (restart && (!local || !iff)) ||
       !store || !packet || !id ||
       (local && (!iff || ref)) || (!local && (!ref || dolly_block_size(ref)!=bytes)) ||
       length<HDR+REC+DIG || length>PACKET_MAX ||
       (!apply && !restart && mode!=DOLLY_UNFORMAT_REFERENCE_RESUME &&
        mode!=DOLLY_UNFORMAT_REFERENCE_UNDO))return DOLLY_VET_SECTOR_REFUSED;
    DollyUnformatReferenceJournal *j=malloc(sizeof(*j));
    if(!j)return DOLLY_VET_SECTOR_REFUSED;
    unsigned char receipt[DIG];
    unsigned n=0,after=0;
    int attempted=0,verified=0,confirmed=0;
    Progress progress={hooks,0};
    DollyBlockSource *normal=NULL,*raw=NULL,*projection=NULL;
    Live original={io,j,NORMAL,iff?&guard:NULL},actual={io,j,RAW,iff?&guard:NULL};
    memcpy(receipt,(const unsigned char *)packet+length-DIG,DIG);
    if(!sealed_packet(packet,length,receipt) || !dolly_unformat_reference_journal_decode(packet,length,j) ||
       j->disk_bytes!=bytes || memcmp(j->media_id,id,32u) ||
       sfs_local_journal(j)!=sfs_local_mode(engine) || !setup_io(io,j) ||
       !open_view(&original,&normal) || !open_view(&actual,&raw) ||
       !prefix(&actual,&n) || ((apply || restart) && n))goto done;
    if(restart) {
        Guard proof={0};
        unsigned char boot[BS];
        if(!start_over_boot(&actual,raw,j->partition,&proof,boot) ||
           proof.iff.start!=guard.iff.start || proof.iff.length!=guard.iff.length ||
           memcmp(boot,guard.iff.original_sector,BS))goto done;
    }
    if(local) {
        if(!local_projection(normal,j->partition,&progress,engine,&projection,NULL,NULL,&omit))goto done;
        ref=projection;
    }
    if((iff && !bound_guard(j,&guard,ref)) ||
       !both_digests(normal,ref,j,&progress) || !rederive(normal,ref,j,&progress))goto done;
    const DollyUnformatReferenceDurability request=(apply || restart)?
        ((volatile_apply || restart)?DOLLY_UNFORMAT_REFERENCE_AUTHORIZE_VOLATILE:
                        DOLLY_UNFORMAT_REFERENCE_PERSIST_APPROVED):
        DOLLY_UNFORMAT_REFERENCE_AUTHENTICATE_STORED;
    if(!sealed_packet(packet,length,receipt) || !store(opaque,request,iff?iff:packet,iff?iff_bytes:length) ||
       !sealed_packet(packet,length,receipt))goto done;
    if(iff) {
        unsigned char digest[DIG];
        dolly_sha256_once(iff,iff_bytes,digest);
        if(memcmp(digest,envelope_digest,DIG))goto done;
    }
    if(!locked(&actual) || !prefix(&actual,&after) || after!=n ||
       !both_digests(normal,ref,j,&progress))goto done;

    if(iff) {
        unsigned char b[BS];
        if(!read_sector(&actual,j->layout.start,b))goto done;
        if(!guard.armed) {
            if(memcmp(b,guard.iff.original_sector,BS) ||
               !forward_poll(&progress,DOLLY_VET_HISTORY,j->layout.start))goto done;
            memcpy(b,abrt,4u);
            if(!write_physical(&actual,j->layout.start,b,&attempted,1))goto done;
            guard.armed=1;
        }
        confirmed=1;
    }

    const int undo=mode==DOLLY_UNFORMAT_REFERENCE_UNDO;
    if(undo) {
        for(unsigned i=n;i>0;--i) {
            if(!forward_poll(&progress,DOLLY_VET_HISTORY,j->patches[i-1u].offset) ||
               !write_checked(&actual,i-1u,1,&attempted))goto done;
        }
    } else {
        for(unsigned i=n;i<j->count;++i) {
            if(!forward_poll(&progress,DOLLY_VET_HISTORY,j->patches[i].offset) ||
               !write_checked(&actual,i,0,&attempted))goto done;
        }
    }
    verified=prefix(&actual,&after) && after==(undo?0u:j->count) &&
             digest_match(raw,bytes,&progress,undo?j->original_sha256:j->reference_sha256) &&
             clean(raw,j,&progress) &&
             digest_match(ref,bytes,&progress,j->reference_sha256) && locked(&actual);
    if(verified && iff) {
        unsigned char b[BS];
        const unsigned char *target=undo?guard.iff.original_sector:guard.iff.final_sector;
        /* Metadata has passed its barriers. A delayed terminal write can
         * leave ABRT, not a mountable partial filesystem. Keep readback
         * but do not require another explicit durability barrier. */
        verified=read_sector(&actual,j->layout.start,b) && !memcmp(b,target,BS) &&
                 write_physical(&actual,j->layout.start,target,&attempted,0);
    }
done:
    if(offer && confirmed && progress.stopped && !verified) {
        unsigned char b[BS];
        *offer=prefix(&actual,&after) && read_sector(&actual,j->layout.start,b);
    }
    dolly_block_close(projection);dolly_block_close(normal);dolly_block_close(raw);free(j);
    return verified?DOLLY_VET_SECTOR_VERIFIED:
           attempted?DOLLY_VET_SECTOR_UNCERTAIN:DOLLY_VET_SECTOR_REFUSED;
}


DollyVetSectorResult dolly_unformat_reference_execute(const DollyUnformatReferenceOffline *io,
    uint64_t bytes,const unsigned char id[32],DollyBlockSource *ref,const void *packet,size_t length,
    DollyUnformatReferenceMode mode,DollyUnformatReferenceDurable store,void *opaque,
    const DollyVetHooks *hooks) {
    return execute(io,bytes,id,ref,packet,length,mode,store,opaque,hooks,NULL,0,NULL,0,DOLLY_UNFORMAT_RESUME_DUR1);
}

DollyVetSectorResult dolly_unformat_reference_execute_guarded(const DollyUnformatReferenceOffline *io,
    uint64_t bytes,const unsigned char id[32],DollyBlockSource *ref,const void *iff,size_t iff_bytes,
    DollyUnformatReferenceMode mode,DollyUnformatReferenceDurable store,void *opaque,
    const DollyVetHooks *hooks,int *offer) {
    if(offer)*offer=0;
    if(!iff)return DOLLY_VET_SECTOR_REFUSED;
    return execute(io,bytes,id,ref,NULL,0,mode,store,opaque,hooks,iff,iff_bytes,offer,0,DOLLY_UNFORMAT_RESUME_DUR1);
}

DollyVetSectorResult dolly_unformat_reference_apply_volatile(
    const DollyUnformatReferenceOffline *io,uint64_t bytes,const unsigned char id[32],
    DollyBlockSource *ref,const void *iff,size_t iff_bytes,DollyUnformatReferenceDurable approve,
    void *opaque,const DollyVetHooks *hooks,int *offer) {
    return execute(io,bytes,id,ref,NULL,0,DOLLY_UNFORMAT_REFERENCE_APPLY,approve,
                   opaque,hooks,iff,iff_bytes,offer,1,DOLLY_UNFORMAT_RESUME_DUR1);
}


DollyVetSectorResult dolly_unformat_pfs_local_execute(
    const DollyUnformatReferenceOffline *io,uint64_t bytes,const unsigned char id[32],
    const void *iff,size_t iff_bytes,DollyUnformatReferenceMode mode,
    DollyUnformatReferenceDurable approve,void *opaque,const DollyVetHooks *hooks,int *offer) {
    return execute(io,bytes,id,NULL,NULL,0,mode,approve,opaque,hooks,iff,iff_bytes,offer,
                   mode==DOLLY_UNFORMAT_REFERENCE_APPLY,DOLLY_UNFORMAT_RESUME_PFS_LOCAL);
}


DollyVetSectorResult dolly_unformat_sfs_local_execute(
    const DollyUnformatReferenceOffline *io,uint64_t bytes,const unsigned char id[32],
    const void *iff,size_t iff_bytes,DollyUnformatReferenceMode mode,
    DollyUnformatReferenceDurable approve,void *opaque,const DollyVetHooks *hooks,int *offer) {
    return execute(io,bytes,id,NULL,NULL,0,mode,approve,opaque,hooks,iff,iff_bytes,offer,
                   mode==DOLLY_UNFORMAT_REFERENCE_APPLY,DOLLY_UNFORMAT_RESUME_SFS_LOCAL);
}


static int pfs_omissions(const DollyPfsUnformatOmission *items,unsigned count,Omission *omit) {
    if(!items || !count || count>=DOLLY_PFS_UNFORMAT_PREVIEW_MAX)return 0;
    for(unsigned k=0;k<count;++k) {
        size_t n=0;
        const char *path=items[k].path;
        if(path)while(n<OMIT_PATH && path[n])++n;
        if(!items[k].node || !n || n==OMIT_PATH)return 0;
        unsigned i=k;
        while(i && omit->rows[i-1u].node>items[k].node) {
            omit->rows[i]=omit->rows[i-1u];
            --i;
        }
        if(i && omit->rows[i-1u].node==items[k].node)return 0;
        omit->rows[i]=items[k];
    }
    omit->count=count;
    return 1;
}

DollyUnformatReferenceResult dolly_unformat_pfs_omit_many_prepare(
    const DollyUnformatReferenceOffline *io,uint64_t bytes,const unsigned char id[32],
    unsigned partition,const DollyPfsUnformatOmission *items,unsigned count,const DollyVetHooks *hooks,
    DollyUnformatReferenceJournal *out,void **packet,size_t *packet_bytes,
    DollyPfsUnformatReview *retained) {
    Omission omit={0};
    if(!pfs_omissions(items,count,&omit))goto invalid;
    return prepare_local(io,bytes,id,partition,hooks,out,packet,packet_bytes,
                         DOLLY_UNFORMAT_RESUME_PFS_OMIT,NULL,retained,&omit,0);
invalid:
    if(out)memset(out,0,sizeof(*out));
    if(packet)*packet=NULL;
    if(packet_bytes)*packet_bytes=0;
    if(retained)memset(retained,0,sizeof(*retained));
    return DOLLY_UNFORMAT_REFERENCE_REFUSED;
}

DollyUnformatReferenceResult dolly_unformat_pfs_omit_prepare(
    const DollyUnformatReferenceOffline *io,uint64_t bytes,const unsigned char id[32],
    unsigned partition,uint32_t node,const char *path,const DollyVetHooks *hooks,
    DollyUnformatReferenceJournal *out,void **packet,size_t *packet_bytes,
    DollyPfsUnformatReview *retained) {
    const DollyPfsUnformatOmission item={node,path};
    return dolly_unformat_pfs_omit_many_prepare(io,bytes,id,partition,&item,1u,hooks,
                                                out,packet,packet_bytes,retained);
}

DollyVetSectorResult dolly_unformat_pfs_omit_execute(
    const DollyUnformatReferenceOffline *io,uint64_t bytes,const unsigned char id[32],
    const void *iff,size_t iff_bytes,DollyUnformatReferenceMode mode,
    DollyUnformatReferenceDurable approve,void *opaque,const DollyVetHooks *hooks,int *offer) {
    return execute(io,bytes,id,NULL,NULL,0,mode,approve,opaque,hooks,iff,iff_bytes,offer,
                   mode==DOLLY_UNFORMAT_REFERENCE_APPLY,DOLLY_UNFORMAT_RESUME_PFS_OMIT);
}


static int sfs_selection(const DollyUnformatSfsSelection *items,unsigned count,Omission *set) {
    if(!items || !count || count>DOLLY_UNFORMAT_SFS_MAX_FILE_LINKS)return 0;
    for(unsigned k=0;k<count;++k) {
        const char *name=items[k].name;
        size_t n=0;
        if(name)while(n<OMIT_PATH && name[n])++n;
        if(!items[k].object || !n || n==OMIT_PATH)return 0;
        unsigned i=k;
        while(i && set->rows[i-1u].node>items[k].object) {
            set->rows[i]=set->rows[i-1u];
            --i;
        }
        if(i && set->rows[i-1u].node==items[k].object)return 0;
        set->rows[i]=(DollyPfsUnformatOmission){items[k].object,name};
    }
    set->count=count;
    return 1;
}

DollyUnformatReferenceResult dolly_unformat_sfs_select_prepare(
    const DollyUnformatReferenceOffline *io,uint64_t bytes,const unsigned char id[32],
    unsigned partition,const DollyUnformatSfsSelection *items,unsigned count,const DollyVetHooks *hooks,
    DollyUnformatReferenceJournal *out,void **packet,size_t *packet_bytes,DollyUnformatSfsReview *review) {
    Omission set={0};
    if(!sfs_selection(items,count,&set))goto invalid;
    return prepare_local(io,bytes,id,partition,hooks,out,packet,packet_bytes,
                         DOLLY_UNFORMAT_RESUME_SFS_SELECT,review,NULL,&set,0);
invalid:
    if(out)memset(out,0,sizeof(*out));
    if(packet)*packet=NULL;
    if(packet_bytes)*packet_bytes=0;
    if(review)memset(review,0,sizeof(*review));
    return DOLLY_UNFORMAT_REFERENCE_REFUSED;
}

DollyVetSectorResult dolly_unformat_sfs_select_execute(
    const DollyUnformatReferenceOffline *io,uint64_t bytes,const unsigned char id[32],
    const void *iff,size_t iff_bytes,DollyUnformatReferenceMode mode,
    DollyUnformatReferenceDurable approve,void *opaque,const DollyVetHooks *hooks,int *offer) {
    return execute(io,bytes,id,NULL,NULL,0,mode,approve,opaque,hooks,iff,iff_bytes,offer,
                   mode==DOLLY_UNFORMAT_REFERENCE_APPLY,DOLLY_UNFORMAT_RESUME_SFS_SELECT);
}


DollyUnformatReferenceResult dolly_unformat_local_restart_prepare(
    const DollyUnformatReferenceOffline *io,uint64_t bytes,const unsigned char id[32],
    unsigned partition,const DollyVetHooks *hooks,DollyUnformatReferenceJournal *out,
    void **packet,size_t *packet_bytes,DollyUnformatSfsReview *sfs,DollyPfsUnformatReview *pfs_review,
    const DollyUnformatLocalRestartChoice *choice) {
    if((sfs!=NULL)==(pfs_review!=NULL))goto invalid;
    Omission list={0};
    if(choice && !(sfs?(!choice->omit && sfs_selection(choice->keep,choice->count,&list)):
                      (!choice->keep && pfs_omissions(choice->omit,choice->count,&list))))goto invalid;
    const DollyUnformatResumeEngine engine=sfs?
        (choice?DOLLY_UNFORMAT_RESUME_SFS_SELECT:DOLLY_UNFORMAT_RESUME_SFS_LOCAL):
        (choice?DOLLY_UNFORMAT_RESUME_PFS_OMIT:DOLLY_UNFORMAT_RESUME_PFS_LOCAL);
    return prepare_local(io,bytes,id,partition,hooks,out,packet,packet_bytes,
                         engine,sfs,pfs_review,choice?&list:NULL,1);
invalid:
    if(out)memset(out,0,sizeof(*out));
    if(packet)*packet=NULL;
    if(packet_bytes)*packet_bytes=0;
    if(sfs)memset(sfs,0,sizeof(*sfs));
    if(pfs_review)memset(pfs_review,0,sizeof(*pfs_review));
    return DOLLY_UNFORMAT_REFERENCE_REFUSED;
}
