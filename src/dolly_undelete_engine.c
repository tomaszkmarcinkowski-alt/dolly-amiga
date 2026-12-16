#include "dolly_undelete_engine.h"
#include "dolly_ffs_empty_header.h"
#include "dolly_unformat_ffs_selective.h"
#include <stdlib.h>
#include <string.h>

#define DOS0 UINT32_C(0x444f5300)

typedef struct HistoryAudit {
    const DollyUndeleteAuditServices *api;
    DollyUndeleteAudit audit;
    int historical_dirs_only;
} HistoryAudit;

static int poll(HistoryAudit *v) { return v->api->poll(v->audit.state); }
static DollyVetOutcome status(const HistoryAudit *v) { return v->api->status(v->audit.state); }
static int failed(const HistoryAudit *v) {
    return status(v)==DOLLY_VET_STOPPED || status(v)==DOLLY_VET_INCOMPLETE;
}
static int read_at(HistoryAudit *v,uint64_t off,void *buf,size_t bytes,uint32_t block) {
    return v->api->read(v->audit.state,off,buf,bytes,block);
}
static int read_block(HistoryAudit *v,uint32_t block,void *buf) {
    return read_at(v,v->audit.layout.start+(uint64_t)block*512u,buf,512u,block);
}
static int block_valid(HistoryAudit *v,uint32_t block) {
    return block>=v->audit.layout.reserved && block<v->audit.current.blocks;
}
static int block_free(HistoryAudit *v,uint32_t block,int *is_free) {
    return v->api->block_free(v->audit.state,block,is_free);
}
static void emit(HistoryAudit *v,DollyVetLevel level,uint32_t block,const char *line) {
    v->api->line(v->audit.state,level,block,line);
}

static uint32_t word(const unsigned char *p, uint32_t i) {
    p += 4u*i;
    return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];
}

static int valid_checksum(const unsigned char *p,uint32_t words) {
    uint32_t sum=0;
    for(uint32_t i=0;i<words;++i)sum+=word(p,i);
    return sum==0;
}

static int map_contains(const unsigned char *map,uint32_t block) {
    return (map[block/8u]&(1u<<(block&7u)))!=0u;
}

static int history_name(const HistoryAudit *v,const unsigned char *p,
                        char name[DOLLY_VET_HISTORY_NAME_MAX+1]) {
    const int lnfs=v->audit.current.dos_type>=DOS0+6u;
    const unsigned offset=lnfs?328u:432u;
    const unsigned n=p[offset];
    if(!n || n>(lnfs?DOLLY_VET_HISTORY_NAME_MAX:30u))return 0;
    if(lnfs) {
        const unsigned comment=p[offset+1u+n];
        if(comment>79u || 2u+n+comment>112u || (comment && word(p,110)))return 0;
    }
    for(unsigned i=0;i<n;++i) {
        const unsigned char ch=p[offset+1u+i];
        if(ch<32u || (ch>=127u && ch<160u) || ch==':' || ch=='/')return 0;
        name[i]=(char)ch;
    }
    name[n]=0;
    return 1;
}

/* Follow candidate parent keys only through verified directory
 * headers. Allocated sectors must already have been validated as current
 * metadata; free sectors may contain an old directory. Names are leads,
 * not proof that a directory at a reused sector is the historical one. */
static uint32_t history_mix(uint32_t stamp,uint32_t word_value) {
    return (stamp^word_value)*UINT32_C(16777619);
}

static void history_path(HistoryAudit *v,DollyVetHistoryCandidate *c,int historical_dirs_only) {
    DollyVetHistoryPath *path=&c->path;
    uint32_t b=c->parent;
    while(b!=v->audit.root) {
        if(b==c->header || path->depth==DOLLY_VET_HISTORY_DEPTH_MAX)goto invalid_chain;
        for(unsigned i=0;i<path->depth;++i)if(path->dir[i].block==b)goto invalid_chain;
        int free_now=0;
        if(!block_valid(v,b) || !block_free(v,b,&free_now) ||
           (!free_now && (historical_dirs_only || !map_contains(v->audit.metadata,b))) ||
           !read_block(v,b,v->audit.scratch))break;
        const unsigned char *p=v->audit.scratch;
        if(word(p,0)!=2u || word(p,1)!=b || word(p,127)!=2u ||
           (word(p,126) && !(v->audit.current.dos_type==DOS0+4u || v->audit.current.dos_type==DOS0+5u)) ||
           !valid_checksum(p,128u) || !history_name(v,p,path->dir[path->depth].name))break;
        path->dir[path->depth++].block=b;
        if(historical_dirs_only)for(unsigned w=0;w<128u;++w)
            c->stamp=history_mix(c->stamp,word(p,w));
        b=word(p,125);
    }
    path->unresolved=b!=v->audit.root;
    path->unknown_block=b;
    for(unsigned i=0;i<path->depth/2u;++i) {
        const unsigned j=path->depth-1u-i;
        const DollyVetHistoryDirectory item=path->dir[i];
        path->dir[i]=path->dir[j];path->dir[j]=item;
    }
    goto stamp;
invalid_chain:
    path->depth=0;
    path->unresolved=1;
    path->unknown_block=c->parent;
stamp:
    c->stamp=history_mix(c->stamp,path->unresolved?path->unknown_block:v->audit.root);
    c->stamp=history_mix(c->stamp,path->depth+(path->unresolved?32u:0u));
    for(unsigned i=0;i<path->depth;++i) {
        c->stamp=history_mix(c->stamp,path->dir[i].block);
        for(unsigned j=0;path->dir[i].name[j];++j)
            c->stamp=history_mix(c->stamp,(unsigned char)path->dir[i].name[j]);
    }
}

static uint32_t history_block_stamp(uint32_t stamp,uint32_t block,const unsigned char *p) {
    stamp=history_mix(stamp,block);
    for(uint32_t w=0;w<128u;++w)stamp=history_mix(stamp,word(p,w));
    return stamp;
}



typedef struct HistoryStage {
    const DollyVetUndeleteSink *sink;
    unsigned index;
    int failed;
} HistoryStage;

static void history_stage(HistoryStage *out,const unsigned char *bytes,uint32_t size) {
    if(out && !out->failed && !out->sink->write(out->sink->context,out->index,bytes,size))
        out->failed=1;
}

/* The native GUI uses aggregate counts and the verification stamp, not
 * per-block roles. Keep the public host CLI's detailed report unchanged. */
#ifdef DOLLY_UNDELETE_SUMMARY_ONLY
typedef uint32_t HistoryRef;
static uint32_t ref_block(const HistoryRef *r) { return *r; }
static void ref_set_block(HistoryRef *r,uint32_t block) { *r=block; }
static void ref_set_role(HistoryRef *r,DollyVetHistoryRole role) { (void)r;(void)role; }
#else
typedef DollyVetHistoryReference HistoryRef;
static uint32_t ref_block(const HistoryRef *r) { return r->block; }
static void ref_set_block(HistoryRef *r,uint32_t block) { r->block=block; }
static void ref_set_role(HistoryRef *r,DollyVetHistoryRole role) { r->role=role; }
#endif

typedef struct HistoryWork {
    HistoryRef inline_refs[DOLLY_VET_HISTORY_INLINE_MAX];
    HistoryRef *refs;
    unsigned char *seen;
    uint32_t capacity;
} HistoryWork;

static int history_grow(HistoryWork *w,uint32_t count,uint32_t volume) {
    if(!w->seen) {
        w->seen=malloc((volume+7u)/8u);
        if(!w->seen)return 0;
    }
    memset(w->seen,0,(volume+7u)/8u);
    if(count<=w->capacity)return 1;
    /* Previous candidate pointers expire with the callback. Their contents
     * needn't be copied or kept alive while allocating a larger table. */
    free(w->refs);
    w->refs=malloc(count*sizeof(*w->refs));
    w->capacity=w->refs?count:0;
    if(!w->refs)return 0;
    return 1;
}

static void history_dispose(HistoryWork *w) {
    free(w->refs);free(w->seen);
}

static int history_mark(HistoryWork *w,uint32_t b) {
    unsigned char *byte=&w->seen[b/8u];
    const unsigned char mask=(unsigned char)(1u<<(b&7u));
    if((*byte&mask)!=0)return 0;
    *byte|=mask;
    return 1;
}

/* Return 1 for a candidate, 0 for an uncorroborated block, -1 for I/O/stop.
 * An incomplete FFS chain may be shown as evidence, but is never exported. */
static int history_candidate(HistoryAudit *v,uint32_t block,DollyVetHistoryCandidate *c,
                             HistoryWork *work,HistoryStage *target,
                             unsigned char **batch,uint32_t batch_index,uint32_t *hash_next) {
    const unsigned char *prefetched=batch && *batch?*batch+batch_index*512u:NULL;
    const unsigned char *p=prefetched?prefetched:v->audit.scratch;
    if(!prefetched && !read_block(v,block,v->audit.scratch))return -1;
    if(word(p,0)!=2u || word(p,1)!=block || word(p,127)!=UINT32_MAX-2u ||
       !valid_checksum(p,128u))return 0;
    if(prefetched) {
        memcpy(v->audit.scratch,p,512u);
        p=v->audit.scratch;
    }
    const int ofs=(v->audit.current.dos_type&1u)==0;
    const uint32_t payload=ofs?488u:512u, len=word(p,81), parent=word(p,125);
    const uint32_t total=len/payload+(len%payload!=0u), sibling=word(p,124);
    enum { INLINE=DOLLY_VET_HISTORY_INLINE_MAX };
    const uint32_t ext_max=total?(total-1u)/INLINE:0;
    const uint32_t first=word(p,4);
    uint32_t next=word(p,126), n=word(p,2), seen=0, ext_count=0;
    /* Unformat can corroborate an OFS extension chain using the same
     * per-sector owner/sequence/checksum checks as an inline file.
     * Keep the ordinary Undelete scope unchanged. */
    const int empty=!total && v->historical_dirs_only && !target &&
        parent!=v->audit.root && dolly_ffs_empty_data_fields(p);
    if((!total && !empty) || (ofs && !v->historical_dirs_only && (total>INLINE || next)) ||
       n!=(total<INLINE?total:INLINE) ||
       !block_valid(v,parent) || parent==block ||
       (sibling && (!block_valid(v,sibling) || sibling==block)))return 0;
    if(!history_name(v,p,c->name))return 0;
    c->header=block;c->parent=parent;c->size=len;
    if(hash_next)*hash_next=sibling;
    c->stamp=history_mix(word(p,5),block);
    if(!ofs || v->historical_dirs_only)c->stamp=history_block_stamp(v->audit.current.dos_type,block,p);
    if(empty)return 1;
    /* A unique chain plus data cannot exceed the audited volume. This
     * bounds arithmetic and allocations from a bogus size field. */
    if(total+ext_max>=v->audit.current.blocks-v->audit.layout.reserved)goto bad_chain;
    const int longer=total>INLINE;
    if(longer && !history_grow(work,total,v->audit.current.blocks)) {
        /* The header is already in scratch. Discard read-ahead, retry the
         * essential validation allocation, then continue sector by sector. */
        if(batch && *batch) {
            free(*batch);
            *batch=NULL;
        }
        if(!history_grow(work,total,v->audit.current.blocks)) {
            emit(v,DOLLY_VET_LIMIT,block,"Not enough memory to inspect this file's block references.");
            return -1;
        }
    }
    HistoryRef *refs=longer?work->refs:work->inline_refs;
#ifndef DOLLY_UNDELETE_SUMMARY_ONLY
    c->references=refs;
#endif
    for(;;) {
        for(uint32_t i=0;i<n;++i) {
            const uint32_t b=word(p,77u-i);
            if(!block_valid(v,b) || b==block || b==parent)goto bad_chain;
            if(longer && !history_mark(work,b))goto bad_chain;
            if(!longer)for(uint32_t j=0;j<seen;++j)if(ref_block(&refs[j])==b)goto bad_chain;
            ref_set_block(&refs[seen++],b);
        }
        if(!next) {
            if(seen!=total)goto bad_chain;
            break;
        }
        if(!longer || seen>=total || ext_count>=ext_max || !block_valid(v,next) ||
           next==block || next==parent)goto bad_chain;
        int available=0;
        if(!poll(v))return -1;
        if(!history_mark(work,next) || map_contains(v->audit.claimed,next))goto bad_chain;
        if(!block_free(v,next,&available))return -1;
        if(!available)goto bad_chain;
        if(!read_block(v,next,v->audit.scratch))return -1;
        if(word(p,0)!=16u || word(p,1)!=next || word(p,125)!=block ||
           word(p,127)!=UINT32_MAX-2u || !valid_checksum(p,128u))goto bad_chain;
        ++ext_count;
        c->stamp=history_block_stamp(c->stamp,next,p);
        n=word(p,2);next=word(p,126);
        const uint32_t left=total-seen;
        if(n!=(left<INLINE?left:INLINE))goto bad_chain;
    }
    if((ofs || first) && first!=ref_block(&refs[0]))return 0;
    c->data_blocks=total;
    n=total;
    for(uint32_t i=0;i<n;++i) {
        HistoryRef *ref=&refs[i];
        const uint32_t b=ref_block(ref);
        if(!poll(v))return -1;
        if(map_contains(v->audit.metadata,b)) {
            ++c->current_metadata;ref_set_role(ref,DOLLY_VET_HISTORY_METADATA);continue;
        }
        if(map_contains(v->audit.claimed,b)) {
            ++c->current_data;ref_set_role(ref,DOLLY_VET_HISTORY_LIVE_DATA);continue;
        }
        int free_now;
        if(!block_free(v,b,&free_now))return -1;
        if(!free_now) {
            ++c->allocated_unattributed;ref_set_role(ref,DOLLY_VET_HISTORY_ALLOCATED);continue;
        }
        ++c->free_blocks;ref_set_role(ref,DOLLY_VET_HISTORY_FREE);
        const uint32_t used=i+1u<n?payload:len-i*payload;
        if(!read_block(v,b,v->audit.scratch))return -1;
        if(ofs) {
            if(word(p,0)==8u && word(p,1)==block && word(p,2)==i+1u &&
               word(p,3)==used && word(p,4)==(i+1u<n?ref_block(&refs[i+1u]):0u) &&
               valid_checksum(p,128u)) {
                ++c->ofs_verified;ref_set_role(ref,DOLLY_VET_HISTORY_OFS_MATCH);
                c->stamp=v->historical_dirs_only?history_block_stamp(c->stamp,b,p):
                         history_mix(c->stamp,word(p,5));
                history_stage(target,p+24u,used);
            }
        } else {
            /* FFS holds raw payload, without OFS ownership or checksums.
             * The scan stamp detects subsequent changes, not past reuse. */
            ++c->ffs_sampled;
            c->stamp=history_block_stamp(c->stamp,b,p);
            history_stage(target,p,used);
        }
    }
    return 1;
bad_chain:
    /* Preserve only the header lead; don't mark any partial chain as safe.
     * Malformed inline-only headers keep historical behavior. */
    return !ofs && (total>INLINE || ext_count) ? 1 : 0;
}

static unsigned history_bucket(const HistoryAudit *v,const char *name) {
    unsigned hash=(unsigned)strlen(name);
    for(const unsigned char *p=(const unsigned char *)name;*p;++p) {
        unsigned ch=*p;
        if((ch>='a' && ch<='z') ||
           (v->audit.current.dos_type>=DOS0+2u && ch>=224u && ch<=254u && ch!=247u))
            ch-=32u;
        hash=(hash*13u+ch)&2047u;
    }
    return hash%72u;
}

/* This only offers a candidate for selection. The write planner checks
 * for competing links and verifies both selected entries from disk. */
static int root_empty_entry(HistoryAudit *v,uint32_t b,unsigned bucket,
                            DollyVetHistoryCandidate *c,uint32_t *next) {
    int available=0;
    if(!block_valid(v,b) || !poll(v) || !block_free(v,b,&available) ||
       !available || !read_block(v,b,v->audit.scratch))return 0;
    const unsigned char *p=v->audit.scratch;
    if(word(p,0)!=2u || word(p,1)!=b || word(p,127)!=UINT32_MAX-2u ||
       word(p,125)!=v->audit.root || !valid_checksum(p,128u) ||
       !dolly_ffs_empty_data_fields(p))return 0;
    memset(c,0,sizeof(*c));
    if(!history_name(v,p,c->name) || history_bucket(v,c->name)!=bucket)return 0;
    *next=word(p,124);
    c->header=b;c->parent=v->audit.root;
    c->stamp=history_block_stamp(v->audit.current.dos_type,b,p);
    history_path(v,c,1);
    return 1;
}

static int has_block(const uint32_t *blocks,unsigned n,uint32_t block) {
    for(unsigned i=0;i<n;++i)if(blocks[i]==block)return 1;
    return 0;
}

static unsigned root_empty_suffix(HistoryAudit *v,uint32_t block,unsigned bucket,
    DollyVetHistoryCandidate *c,uint32_t *proof,const uint32_t *shown,unsigned shown_count) {
    unsigned used=0;
    while(block) {
        uint32_t next;
        if(used==DOLLY_UNFORMAT_FFS_SELECT_MAX_FILES-1u || has_block(proof,used,block) ||
           has_block(shown,shown_count,block) || !root_empty_entry(v,block,bucket,c,&next))return 0;
        proof[used++]=block;
        block=next;
    }
    return used;
}

/* An FFS drawer can anchor an empty sibling without relying on raw
 * data bytes. Require the exact reciprocal link to the direct child
 * from the current selected-path candidate. */
static uint32_t ffs_root_drawer_link(HistoryAudit *v,const DollyVetHistoryCandidate *c,
                                     unsigned *bucket) {
    if(c->size || !c->path.depth || c->path.unresolved)return 0;
    const DollyVetHistoryDirectory *top=c->path.dir;
    const uint32_t child=c->path.depth>1u?top[1].block:c->header;
    const char *child_name=c->path.depth>1u?top[1].name:c->name;
    if(!poll(v) || !read_block(v,top->block,v->audit.scratch))return 0;
    const unsigned char *p=v->audit.scratch;
    if(word(p,0)!=2u || word(p,1)!=top->block || word(p,127)!=2u ||
       word(p,125)!=v->audit.root || !valid_checksum(p,128u) ||
       word(p,6u+history_bucket(v,child_name))!=child)return 0;
    const uint32_t next=word(p,124);
    if(!block_valid(v,next) || next==top->block)return 0;
    *bucket=history_bucket(v,top->name);
    return next;
}

DollyVetHistoryReport dolly_undelete_scan_engine(const DollyUndeleteAuditServices *api,
    DollyBlockSource *s,const DollyVetHooks *hooks,
    DollyVetPick pick,void *pick_context,DollyVetHistoryFound found,void *found_context,
    int historical_dirs_only) {
    enum { DISPLAY_LIMIT=128 };
    HistoryAudit v={.api=api,.historical_dirs_only=historical_dirs_only};
    DollyVetHistoryReport out={0};
    api->begin(s,NULL,hooks,pick,pick_context,&v.audit);
    out.current=v.audit.current;out.layout=v.audit.layout;
    if(!v.audit.state)return out;
    if(out.current.outcome==DOLLY_VET_CHECKED && out.current.reached_end) {
        if(!v.audit.metadata) {
            emit(&v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,
                "History needs enough memory and a DOS/0-7 volume with 512-byte blocks.");
        } else {
            emit(&v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,"Scanning free blocks for unlinked file headers.");
            enum { BATCH_SECTORS=32 };
            HistoryWork work={0};
            uint32_t empty_seen[DISPLAY_LIMIT];
            unsigned empty_count=0;
            unsigned char *batch=malloc(BATCH_SECTORS*512u);
            uint32_t b=v.audit.layout.reserved;
            while(b<v.audit.current.blocks) {
                int free_now;
                if(!poll(&v) || !block_free(&v,b,&free_now))break;
                if(!free_now){++b;continue;}
                uint32_t count=1;
                if(batch) {
                    const uint32_t page_left=4064u-(b-v.audit.layout.reserved)%4064u;
                    while(count<BATCH_SECTORS && count<page_left && count<v.audit.current.blocks-b) {
                        if(!block_free(&v,b+count,&free_now) || !free_now)break;
                        ++count;
                    }
                    if(status(&v)==DOLLY_VET_INCOMPLETE || !read_at(&v,v.audit.layout.start+(uint64_t)b*512u,
                                              batch,count*512u,b))break;
                }
                /* Preserve order, poll between candidates, and keep the
                 * read window separate from the parser's metadata buffer. */
                for(uint32_t i=0;i<count;++i) {
                    if(!poll(&v))break;
                    DollyVetHistoryCandidate c={0};
                    uint32_t hash_next=0;
                    const int match=history_candidate(&v,b,&c,&work,NULL,&batch,i,&hash_next);
                    if(match<0)break;
                    ++b;++out.free_scanned;
                    if(match>0) {
                        /* Nested empties need a surviving drawer. Root empties
                         * are surfaced only via the rooted sibling probe below. */
                        if(!c.size) {
                            history_path(&v,&c,historical_dirs_only);
                            if(failed(&v))break;
                            if(c.path.unresolved || !c.path.depth)continue;
                        }
                        if(++out.candidates>DISPLAY_LIMIT)++out.omitted;
                        else if(found) {
                            if(c.size)history_path(&v,&c,historical_dirs_only);
                            if(status(&v)!=DOLLY_VET_STOPPED)found(found_context,&c);
                            if(failed(&v))break;
                        }
                        if(historical_dirs_only && empty_count<DISPLAY_LIMIT) {
                            unsigned bucket=0;
                            uint32_t tail=0;
                            if(v.audit.current.dos_type&1u)
                                tail=ffs_root_drawer_link(&v,&c,&bucket);
                            else if(hash_next && c.parent==v.audit.root && c.data_blocks &&
                                    c.ofs_verified==c.data_blocks) {
                                tail=hash_next;
                                bucket=history_bucket(&v,c.name);
                            }
                            uint32_t chain[DOLLY_UNFORMAT_FFS_SELECT_MAX_FILES-1u];
                            const unsigned n=root_empty_suffix(&v,tail,bucket,&c,chain,
                                                               empty_seen,empty_count);
                            if(out.candidates>DISPLAY_LIMIT || n>DISPLAY_LIMIT-out.candidates) {
                                out.candidates+=n;
                                out.omitted+=n;
                            } else for(unsigned j=0;j<n;++j) {
                                uint32_t next;
                                if(!root_empty_entry(&v,chain[j],bucket,&c,&next) ||
                                   next!=(j+1u<n?chain[j+1u]:0u))break;
                                empty_seen[empty_count++]=chain[j];
                                ++out.candidates;
                                if(found)found(found_context,&c);
                            }
                            if(failed(&v))break;
                        }
                    }
                }
                if(failed(&v))break;
            }
            free(batch);
            history_dispose(&work);
            out.complete=b==v.audit.current.blocks;
        }
    } else if(out.current.outcome!=DOLLY_VET_STOPPED) {
        emit(&v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,
             "History requires a completed, consistent current filesystem audit.");
    }
    DollyVetReport end;
    api->finish(v.audit.state,&end);
    out.stopped=end.outcome==DOLLY_VET_STOPPED;
    if(out.stopped || end.outcome==DOLLY_VET_INCOMPLETE)out.complete=0;
    return out;
}

DollyVetReport dolly_undelete_read_engine(const DollyUndeleteAuditServices *api,
    DollyBlockSource *s,const DollyVetLayout *layout,
    const DollyVetHooks *hooks,const DollyVetUndeleteRequest *requests,unsigned count,
    const DollyVetUndeleteSink *sink,int historical_dirs_only) {
    DollyVetReport result={.outcome=DOLLY_VET_INCOMPLETE};
    if(!s || !layout || !requests || !sink || !sink->write || !sink->finish || !count || count>128u) {
        if(hooks && hooks->line)
            hooks->line(hooks->context,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"No valid recovery selection.");
        if(hooks && hooks->poll && !hooks->poll(hooks->context,DOLLY_VET_SOURCE,0))
            result.outcome=DOLLY_VET_STOPPED;
        return result;
    }
    HistoryAudit v={.api=api,.historical_dirs_only=historical_dirs_only};
    api->begin(s,layout,hooks,NULL,NULL,&v.audit);
    if(!v.audit.state)return v.audit.current;
    if(v.audit.current.outcome!=DOLLY_VET_CHECKED || !v.audit.current.reached_end)goto finish;
    if(!v.audit.metadata) {
        emit(&v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Recovery requires DOS/0-7 and 512-byte blocks.");
        goto finish;
    }
    HistoryWork work={0};
    for(unsigned i=0;i<count && poll(&v);++i) {
        const uint32_t b=requests[i].header;
        DollyVetHistoryCandidate c={0};
        HistoryStage target={.sink=sink,.index=i};
        int free_now=0,match=0;
        if(block_valid(&v,b)) {
            if(!block_free(&v,b,&free_now))break;
            if(free_now)match=history_candidate(&v,b,&c,&work,&target,NULL,0,NULL);
        }
        if(match>0 && dolly_vet_history_exportable(&c))history_path(&v,&c,historical_dirs_only);
        if(match<0 || !poll(&v) || status(&v)==DOLLY_VET_INCOMPLETE) {
            sink->finish(sink->context,i,DOLLY_VET_UNDELETE_INTERRUPTED);
            break;
        }
        DollyVetUndeleteResult result=DOLLY_VET_UNDELETE_REJECTED;
        if(match>0 && dolly_vet_history_exportable(&c) && c.stamp==requests[i].stamp)
            result=target.failed?DOLLY_VET_UNDELETE_TARGET_ERROR:DOLLY_VET_UNDELETE_VERIFIED;
        sink->finish(sink->context,i,result);
    }
    history_dispose(&work);
finish:
    api->finish(v.audit.state,&result);
    return result;
}
