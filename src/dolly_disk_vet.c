#include "dolly_unformat_ffs.h"
#include "dolly_undelete_engine.h"
#include "dolly_disk_vet.h"
#include "dolly_vet_ffs_internal.h"
#include "dolly_vet_audit_engine.h"
#include "dolly_rdb.h"
#include "dolly_checksum.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RDB_SCAN_LIMIT 16u

typedef struct Vet {
    DollyBlockSource *source;
    const DollyVetHooks *hooks;
    DollyVetReport report;
    DollyVetLayout layout;
    DollyVetStage stage;
    DollyBlockStatus last_read_status;
    uint32_t words, pages_count, cached_page, root;
    unsigned char *buf, *bitmap, *claimed, *current_metadata;
    uint32_t *pages;
    int incomplete, stopped,history_mode,bitmap_plan_mode,sfs_verify_only,validate_ffs;
    unsigned char *bitmap_root_snapshot;
    DollyVetRootChecksumPlan *comment_patch;
    DollyVetCommentDetach *comment_detach;
    uint32_t *bad_cache_owner;
    DollyVetCachePlan *cache_rebuild;
    SfsExportPlan *sfs_export;
    unsigned sfs_export_count;
    DollyVetSfsCatalog *sfs_catalog;
    unsigned partition_number;
    DollyVetSfsBitmapCopyPlan *sfs_bitmap_copy;
    DollyPfsBitmapEvidence *pfs_bitmap;
    DollyPfsIndexSequenceEvidence *pfs_index_sequence;
} Vet;

#include "dolly_vet_reader.inc"
#include "dolly_vet_ffs_shared.inc"

/* Keep source selection, proof validation, and all writes in the core.
 * The plugin returns only observations and plain, host-allocated scratch. */
static void dolly_vet_ffs_audit(Vet *v) {
    DollyVetFfsState state={
        .version=v->validate_ffs?DOLLY_VET_FFS_VALIDATE_VERSION:DOLLY_VET_FFS_REQUEST_VERSION,
        .size=sizeof(state),
        .source=v->source,.hooks=v->hooks,.layout=v->layout,.report=v->report,
        .stage=v->stage,.last_read_status=v->last_read_status,
        .incomplete=v->incomplete,.stopped=v->stopped,
        .history_mode=v->history_mode,.bitmap_plan_mode=v->bitmap_plan_mode,
        .bitmap_root_snapshot=v->bitmap_root_snapshot,.comment_patch=v->comment_patch,
        .comment_detach=v->comment_detach,.bad_cache_owner=v->bad_cache_owner,
        .cache_rebuild=v->cache_rebuild
    };
    const char *why=dolly_vet_ffs_dispatch(&state);
    if(why) {
        v->report.reached_end=0;
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,why);
        return;
    }
    v->report=state.report;v->stage=state.stage;v->last_read_status=state.last_read_status;
    v->incomplete=state.incomplete;v->stopped=state.stopped;
    v->words=state.words;v->pages_count=state.pages_count;v->cached_page=state.cached_page;
    v->root=state.root;v->buf=state.buf;v->bitmap=state.bitmap;v->claimed=state.claimed;
    v->current_metadata=state.current_metadata;v->pages=state.pages;
}

#include "dolly_vet_ffs_bitmap.inc"

static DollyVetOutcome audit_outcome(const Vet *v) {
    return v->stopped?DOLLY_VET_STOPPED:v->incomplete?DOLLY_VET_INCOMPLETE:
           v->report.issues?DOLLY_VET_FINDINGS:DOLLY_VET_CHECKED;
}

static DollyVetReport finish(Vet *v) {
    (void)poll(v);
    v->report.outcome=audit_outcome(v);
    free(v->buf);free(v->bitmap);free(v->claimed);free(v->pages);
    free(v->current_metadata);
    return v->report;
}

DollyVetReport dolly_vet_volume(DollyBlockSource *s,const DollyVetLayout *l,
                               const DollyVetHooks *hooks) {
    Vet v={0};v.source=s;v.hooks=hooks;
    if(s && l){v.layout=*l;dolly_vet_ffs_audit(&v);}
    else emit(&v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"No valid read-only source.");
    return finish(&v);
}

/* Only the supported on-disk SFS variants use the SFS auditor. */
static int sfs_audit_type(uint32_t dos) {
    return dos==UINT32_C(0x53465300) || dos==UINT32_C(0x53465302);
}

static int pfs_audit_type(uint32_t dos) {return dos==UINT32_C(0x50465303);}

static void audit_module(Vet *v,DollyPfsCounterEvidence *counter) {
    const int sfs=sfs_audit_type(v->layout.dos_type);
    DollyVetAuditState state={
        .version=v->pfs_index_sequence?DOLLY_VET_PFS_INDEX_SEQUENCE_REQUEST_VERSION:
            v->pfs_bitmap?DOLLY_VET_PFS_BITMAP_REQUEST_VERSION:
            (sfs && (v->sfs_export || v->sfs_catalog))?
            DOLLY_VET_SFS_EXPORT_REQUEST_VERSION:DOLLY_VET_AUDIT_REQUEST_VERSION,
        .size=sizeof(state),
        .source=v->source,.hooks=v->hooks,.layout=v->layout,.report=v->report,
        .stage=v->stage,.last_read_status=v->last_read_status,.incomplete=v->incomplete,
        .stopped=v->stopped,.sfs_verify_only=v->sfs_verify_only,.sfs_export=sfs?v->sfs_export:NULL,
        .sfs_export_count=sfs?v->sfs_export_count:0u,.sfs_catalog=sfs?v->sfs_catalog:NULL,
        .partition_number=v->partition_number,
        .sfs_bitmap_copy=v->sfs_bitmap_copy,.pfs={.pfs_counter=counter}
    };
    if(v->pfs_bitmap)state.pfs.pfs_bitmap=v->pfs_bitmap;
    if(v->pfs_index_sequence)state.pfs.index_sequence=v->pfs_index_sequence;
    const char *why=dolly_vet_audit_dispatch(&state);
    if(!why) {
        v->report=state.report;
        v->stage=state.stage;
        v->last_read_status=state.last_read_status;
        v->incomplete=state.incomplete;
        v->stopped=state.stopped;
    } else {
        v->report.reached_end=0;
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,why);
    }
}
static void audit_sfs(Vet *v) {audit_module(v,NULL);}
static void audit_pfs(Vet *v) {audit_module(v,NULL);}
static void audit_pfs_with_counter(Vet *v,DollyPfsCounterEvidence *counter) {audit_module(v,counter);}

/* Shared geometry policy for RDB and direct device selections. In
 * particular, SFS permits PreAlloc=1, while PFS/3 requires exactly two
 * reserved blocks and no preallocation. */
static int filesystem_geometry(uint32_t type,uint32_t reserved,uint32_t preallocated,
                               uint32_t origin,uint64_t blocks) {
    if(ofsffs(type))return !preallocated && reserved>=2u && blocks>reserved;
    if(sfs_audit_type(type))return !origin && preallocated<=1u && blocks>=2u;
    if(pfs_audit_type(type))return !origin && !preallocated && reserved==2u && blocks>=4u;
    return 0;
}

static uint32_t filesystem_limit(uint32_t dos_type) {
    return pfs_audit_type(dos_type)?DOLLY_PFS_AUDIT_MAX_BLOCKS:BLOCK_LIMIT;
}

DollyVetReport dolly_vet_device_volume(DollyBlockSource *s,const DollyVetLayout *layout,
                                      uint32_t preallocated,const DollyVetHooks *hooks) {
    Vet v={.source=s,.hooks=hooks};
    const uint64_t size=dolly_block_size(s);
    if(!s || !layout || layout->block_bytes!=512u || layout->start%512u ||
       layout->length%512u || layout->start>size || layout->length>size-layout->start ||
       !filesystem_geometry(layout->dos_type,layout->reserved,preallocated,0,layout->length/512u)) {
        emit(&v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Unsupported direct filesystem geometry or DosType.");
    } else if(layout->length/512u>filesystem_limit(layout->dos_type)) {
        emit(&v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Selected volume exceeds its filesystem audit size limit.");
    } else {
        v.layout=*layout;
        if(sfs_audit_type(layout->dos_type))audit_sfs(&v);
        else if(pfs_audit_type(layout->dos_type))audit_pfs(&v);
        else dolly_vet_ffs_audit(&v);
    }
    return finish(&v);
}


/* Reject ambiguous extents before offering any candidates. The strict parser
 * has already verified that start + length is within the source. */
static int rdb_unambiguous(const DollyRdb *rdb) {
    uint64_t earliest=UINT64_MAX, metadata_end=((uint64_t)rdb->header_block+1u)*512u;
    for(unsigned i=0;i<rdb->partition_count;++i) {
        const DollyPartition *p=&rdb->partitions[i];
        const uint64_t end=p->start_bytes+p->length_bytes;
        const uint64_t descriptor_end=((uint64_t)p->descriptor_block+1u)*512u;
        if(!p->low_cylinder || p->start_bytes<RDB_SCAN_LIMIT*512u)return 0;
        if(p->start_bytes<earliest)earliest=p->start_bytes;
        if(descriptor_end>metadata_end)metadata_end=descriptor_end;
        for(unsigned j=0;j<i;++j) {
            const DollyPartition *q=&rdb->partitions[j];
            if(p->start_bytes<q->start_bytes+q->length_bytes && q->start_bytes<end)return 0;
        }
    }
    return metadata_end<=earliest;
}

static int rdb_pick(Vet *v,uint64_t size,DollyVetPick pick,void *context) {
    DollyRdb *rdb=malloc(sizeof(*rdb));
    DollyBlockSource *counted=NULL;
    DollyVetPartition *choices=NULL;
    unsigned count=0,oversized=0;
    int selected=-1,ok=0;
    char message[100];
    if(!rdb || dolly_block_open_backend(size,counted_read,leave_open,v,&counted)!=DOLLY_BLOCK_OK) {
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Not enough memory for the RDB metadata reader.");
        goto done;
    }
    DollyRdbStatus result=dolly_rdb_scan(counted,0,512u,RDB_SCAN_LIMIT,rdb);
    if(v->stopped)goto done;
    if(result!=DOLLY_RDB_OK) {
        if(result==DOLLY_RDB_OUT_OF_RANGE)
            snprintf(message,sizeof(message),"RDB points beyond the image; check truncation or damaged metadata.");
        else if(result==DOLLY_RDB_READ_ERROR) {
            /* The RDB parser groups source errors and scratch allocation
             * failure. Preserve a concrete source error when it attempted
             * a read; do not infer damaged on-disk metadata from it. */
            if(v->last_read_status==DOLLY_BLOCK_OK)
                snprintf(message,sizeof(message),"Could not initialize the RDB metadata reader.");
            else
                snprintf(message,sizeof(message),"Could not read RDB metadata: %s.",
                         dolly_block_status_name(v->last_read_status));
        } else snprintf(message,sizeof(message),"RDB scan failed: %s.",dolly_rdb_status_name(result));
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,message);
        goto done;
    }
    if(!rdb_unambiguous(rdb)) {
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"RDB has overlapping partitions or overlaps its metadata.");
        goto done;
    }
    if(!rdb->partition_count) {
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"No partitions in the RDB image.");
        goto done;
    }
    if(rdb->partition_count>1u && !pick) {
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Select a partition before auditing this RDB image.");
        goto done;
    }
    choices=calloc(rdb->partition_count,sizeof(*choices));
    if(!choices) {
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Could not allocate the partition choices.");
        goto done;
    }
    for(unsigned i=0;i<rdb->partition_count;++i) {
        const DollyPartition *p=&rdb->partitions[i];
        if(!poll(v))goto done;
        if(p->block_size_longwords!=128u || p->sectors_per_block!=1u)continue;
        if(((v->history_mode || v->validate_ffs) && !ofsffs(p->dos_type)) ||
           !filesystem_geometry(p->dos_type,p->reserved_blocks,p->preallocated_blocks,
                                p->sector_origin,p->length_bytes/512u))continue;
        const uint32_t limit=filesystem_limit(p->dos_type);
        if(p->length_bytes/512u>limit){++oversized;continue;}
        DollyVetPartition *c=&choices[count++];
        c->layout=(DollyVetLayout){p->start_bytes,p->length_bytes,512u,p->reserved_blocks,p->dos_type};
        c->number=i+1u;
        for(unsigned j=0;j<sizeof(c->name)-1u && p->name[j];++j) {
            unsigned char ch=(unsigned char)p->name[j];
            c->name[j]=(ch<32u || ch==127u || (ch>=128u && ch<160u))?'?':p->name[j];
        }
    }
    if(!count) {
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,oversized?
             "No eligible partition: candidate exceeds its filesystem audit size limit.":
             ((v->history_mode || v->validate_ffs)?"No supported OFS/FFS partition in the RDB image.":
              "No supported OFS/FFS, SFS or PFS/3 partition in the RDB source."));
        goto done;
    }
    if(rdb->partition_count==1u && !v->sfs_export)selected=0;
    else {
        if(oversized)
            emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,"Partitions above their filesystem audit size limit are omitted.");
        if(count+oversized<rdb->partition_count)
            emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,"Unsupported RDB partitions are not offered.");
        selected=pick(context,choices,count);
        if(selected==-1){v->stopped=1;goto done;}
    }
    if(selected<0 || (unsigned)selected>=count) {
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"No valid partition selection was returned.");
        goto done;
    }
    if(!poll(v))goto done;
    const DollyVetPartition *p=&choices[selected];
    v->layout=p->layout;v->partition_number=p->number;
    snprintf(message,sizeof(message),"RDB partition #%u %s (%s/%u).",
             p->number,p->name[0]?p->name:"(unnamed)",ofsffs(p->layout.dos_type)?"DOS":pfs_audit_type(p->layout.dos_type)?"PFS":"SFS",(unsigned)(p->layout.dos_type&255u));
    emit(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,message);
    ok=1;
done:
    if(counted)dolly_block_close(counted);
    free(choices);free(rdb);
    return ok;
}

static int prepare_image(Vet *v,DollyVetPick pick,void *context) {
    unsigned char first[512];
    const uint64_t size=dolly_block_size(v->source);
    if(!v->source) {
        emit(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"No valid read-only source.");
        return 0;
    }
    if(!read_at(v,0,first,sizeof(first),DOLLY_VET_NO_BLOCK))return 0;
    if(ofsffs(word(first,0)))v->layout=(DollyVetLayout){0,size,512u,2u,word(first,0)};
    else if(!rdb_pick(v,size,pick,context))return 0;
    return !v->stopped;
}

DollyVetReport dolly_vet_validate_ffs(DollyBlockSource *s,const DollyVetLayout *direct,
    uint32_t preallocated,const DollyVetHooks *hooks,DollyVetPick pick,void *context,
    DollyVetLayout *selected) {
    Vet v={.source=s,.hooks=hooks,.validate_ffs=1};
    if(selected)memset(selected,0,sizeof(*selected));
    if(!direct) {
        if(!prepare_image(&v,pick,context))return finish(&v);
    } else {
        const uint64_t size=dolly_block_size(s);
        if(!s || preallocated || direct->block_bytes!=512u ||
           direct->reserved<2u || direct->start%512u || direct->length%512u ||
           direct->length/512u<=direct->reserved ||
           direct->start>size || direct->length>size-direct->start ||
           (direct->dos_type && !ofsffs(direct->dos_type))) {
            emit(&v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Validate requires supported OFS/FFS geometry and DosType.");
            return finish(&v);
        }
        v.layout=*direct;
    }
    dolly_vet_ffs_audit(&v);
    if(selected) {
        *selected=v.layout;
        if(!selected->dos_type)selected->dos_type=v.report.dos_type;
    }
    return finish(&v);
}

static DollyVetReport vet_pick_catalog(DollyBlockSource *s,const DollyVetHooks *hooks,
                         DollyVetPick pick,void *context,DollyVetLayout *layout,DollyVetSfsCatalog *catalog) {
    Vet v={.source=s,.hooks=hooks,.sfs_catalog=catalog};
    if(catalog)memset(catalog,0,sizeof(*catalog));
    if(layout)memset(layout,0,sizeof(*layout));
    if(prepare_image(&v,pick,context)) {
        if(layout)*layout=v.layout;
        if(sfs_audit_type(v.layout.dos_type))audit_sfs(&v);
        else if(pfs_audit_type(v.layout.dos_type))audit_pfs(&v);
        else dolly_vet_ffs_audit(&v);
    }
    if(catalog && (v.stopped || v.incomplete))catalog->count=0;
    return finish(&v);
}

DollyVetReport dolly_vet_image_pick_catalog(DollyBlockSource *s,const DollyVetHooks *hooks,
                         DollyVetPick pick,void *context,DollyVetLayout *layout,DollyVetSfsCatalog *catalog) {
    return vet_pick_catalog(s,hooks,pick,context,layout,catalog);
}

DollyVetReport dolly_vet_disk_pick_layout(DollyBlockSource *s,const DollyVetHooks *hooks,
                         DollyVetPick pick,void *context,DollyVetLayout *layout) {
    return vet_pick_catalog(s,hooks,pick,context,layout,NULL);
}

DollyVetReport dolly_vet_image_pick_layout(DollyBlockSource *s,const DollyVetHooks *hooks,
                                    DollyVetPick pick,void *context,DollyVetLayout *layout) {
    return dolly_vet_image_pick_catalog(s,hooks,pick,context,layout,NULL);
}

DollyVetReport dolly_vet_image_pick(DollyBlockSource *s,const DollyVetHooks *hooks,
                                   DollyVetPick pick,void *context) {
    return dolly_vet_image_pick_layout(s,hooks,pick,context,NULL);
}

static int sfs_export_pick(void *context,const DollyVetPartition *choices,unsigned count) {
    const DollyVetSfsExportRequest *request=context;
    for(unsigned i=0;i<count;++i)
        if(choices[i].number==request->partition && sfs_audit_type(choices[i].layout.dos_type))
            return (int)i;
    return (int)count;
}

static int sfs_export_scan(Vet *v,SfsExportPlan *p,unsigned count) {
    v->sfs_export=p;v->sfs_export_count=count;
    v->stage=DOLLY_VET_SOURCE;
    if(!prepare_image(v,sfs_export_pick,(void *)p->request) || !sfs_audit_type(v->layout.dos_type))
        return 0;
    audit_sfs(v);
    for(unsigned i=0;i<count;++i)if(!p[i].runs)return 0;
    return !v->stopped && !v->incomplete;
}

#include "dolly_vet_sfs_header.inc"
#include "dolly_vet_sfs_export_check.inc"

static int sfs_export_same_plan(const SfsExportPlan *a,const SfsExportPlan *b) {
    return a->fingerprint==b->fingerprint && a->size==b->size && a->bitmap==b->bitmap &&
           a->layout.start==b->layout.start && a->layout.length==b->layout.length &&
           a->layout.dos_type==b->layout.dos_type && a->runs==b->runs && a->evidence==b->evidence &&
           !memcmp(a->range,b->range,a->runs*sizeof(a->range[0]));
}

static int sfs_export_read_runs(Vet *v,const SfsExportPlan *p,unsigned char *buf,
                                 int (*stage)(void *,unsigned,const unsigned char *,uint32_t),
                                 void *context,unsigned index,uint32_t *fingerprint) {
    DollyChecksum crc;
    dolly_checksum_init(&crc);
    uint64_t remaining=p->size;
    for(unsigned i=0;i<p->runs;++i) {
        uint32_t first=p->range[i].first,blocks=p->range[i].blocks;
        while(blocks) {
            const uint32_t n=blocks>SFS_SURVEY_BATCH?SFS_SURVEY_BATCH:blocks;
            const uint32_t bytes=n*512u;
            const uint32_t portion=remaining<bytes?(uint32_t)remaining:bytes;
            if(!portion || !read_at(v,p->layout.start+(uint64_t)first*512u,buf,bytes,first) ||
               !poll(v) || dolly_checksum_update(&crc,buf,portion)!=0)return 0;
            if(stage && !stage(context,index,buf,portion))return -1;
            remaining-=portion;
            first+=n;
            blocks-=n;
        }
    }
    *fingerprint=dolly_checksum_final(&crc);
    return remaining==0;
}

static DollyVetSfsExportResult sfs_export_checked(DollyBlockSource *source,const DollyVetHooks *hooks,
    const DollyVetSfsExportRequest *requests,const DollyVetSfsCandidate *const *expected,
    unsigned count,int (*stage)(void *,unsigned,const unsigned char *,uint32_t),void *context) {
    if(!source || !stage || !requests || !count || count>DOLLY_VET_SFS_CATALOG_MAX)
        return DOLLY_VET_SFS_EXPORT_REJECTED;
    for(unsigned i=0;i<count;++i) {
        const DollyVetSfsExportRequest *r=&requests[i];
        if(!r->partition || r->partition!=requests[0].partition || !r->container ||
           !r->name || !*r->name || strlen(r->name)>=512u ||
           (expected && expected[i]->snapshot!=expected[0]->snapshot))
            return DOLLY_VET_SFS_EXPORT_REJECTED;
        for(unsigned j=0;j<i;++j)
            if(r->container==requests[j].container && !strcmp(r->name,requests[j].name))
                return DOLLY_VET_SFS_EXPORT_REJECTED;
    }
    Vet v={.source=source,.hooks=hooks};
    SfsExportPlan *plans=calloc(2u*count,sizeof(*plans));
    unsigned char *buf=malloc(512u*SFS_SURVEY_BATCH);
    uint32_t copied_crc[DOLLY_VET_SFS_CATALOG_MAX];
    DollyVetSfsExportResult result=DOLLY_VET_SFS_EXPORT_REJECTED;
    if(!plans || !buf)goto done;
    SfsExportPlan *a=plans,*b=plans+count;
    for(unsigned i=0;i<count;++i)a[i].request=b[i].request=&requests[i];
    if(!sfs_export_scan(&v,a,count))goto done;
    for(unsigned i=0;i<count;++i)
        if((expected && (expected[i]->snapshot!=a[i].fingerprint || expected[i]->size!=a[i].size ||
                         expected[i]->evidence!=a[i].evidence)) ||
           !sfs_export_allocation_matches(&v,&a[i]))goto done;
    for(unsigned i=0;i<count;++i) {
        const int copied=sfs_export_read_runs(&v,&a[i],buf,stage,context,i,&copied_crc[i]);
        if(copied<0)result=DOLLY_VET_SFS_EXPORT_TARGET_ERROR;
        if(copied<=0)goto done;
    }
    /* Check every plan against the same second survey, then compare each
     * provisional payload with another source read before any publication. */
    if(!sfs_export_scan(&v,b,count))goto done;
    for(unsigned i=0;i<count;++i) {
        uint32_t check_crc;
        if(!sfs_export_same_plan(&a[i],&b[i]) || !sfs_export_allocation_matches(&v,&b[i]) ||
           sfs_export_read_runs(&v,&b[i],buf,NULL,NULL,i,&check_crc)<=0 ||
           copied_crc[i]!=check_crc)goto done;
    }
    if(poll(&v))result=DOLLY_VET_SFS_EXPORT_UNVERIFIED;
done:
    if(v.stopped)result=DOLLY_VET_SFS_EXPORT_INTERRUPTED;
    free(buf);
    free(plans);
    return result;
}

typedef struct SfsSingleStage {
    int (*stage)(void *,const unsigned char *,uint32_t);
    void *context;
} SfsSingleStage;

static int sfs_stage_single(void *ctx,unsigned index,const unsigned char *data,uint32_t bytes) {
    SfsSingleStage *s=ctx;
    (void)index;
    return s->stage(s->context,data,bytes);
}

DollyVetSfsExportResult dolly_vet_sfs_export(DollyBlockSource *source,const DollyVetHooks *hooks,
    const DollyVetSfsExportRequest *request,int (*stage)(void *,const unsigned char *,uint32_t),
    void *context) {
    SfsSingleStage s={stage,context};
    return sfs_export_checked(source,hooks,request,NULL,1u,stage?sfs_stage_single:NULL,&s);
}

DollyVetSfsExportResult dolly_vet_sfs_export_batch(DollyBlockSource *source,const DollyVetHooks *hooks,
    const DollyVetSfsCandidate *const *items,unsigned count,
    int (*stage)(void *,unsigned,const unsigned char *,uint32_t),void *context) {
    DollyVetSfsExportRequest requests[DOLLY_VET_SFS_CATALOG_MAX];
    if(!items || !count || count>DOLLY_VET_SFS_CATALOG_MAX)return DOLLY_VET_SFS_EXPORT_REJECTED;
    for(unsigned i=0;i<count;++i) {
        const DollyVetSfsCandidate *c=items[i];
        if(!c || !memchr(c->name,0,sizeof(c->name)))return DOLLY_VET_SFS_EXPORT_REJECTED;
        requests[i]=(DollyVetSfsExportRequest){c->partition,c->container,c->name};
    }
    return sfs_export_checked(source,hooks,requests,items,count,stage,context);
}

DollyVetSfsExportResult dolly_vet_sfs_export_candidate(DollyBlockSource *source,const DollyVetHooks *hooks,
    const DollyVetSfsCandidate *candidate,int (*stage)(void *,const unsigned char *,uint32_t),
    void *context) {
    SfsSingleStage s={stage,context};
    return dolly_vet_sfs_export_batch(source,hooks,&candidate,1u,stage?sfs_stage_single:NULL,&s);
}

#include "dolly_vet_overlay.inc"

static int clean_overlay(DollyBlockSource *source,const DollyVetLayout *layout,
         const DollyVetHooks *hooks,const DollyVetRootChecksumPlan *patches,unsigned count) {
    DollyVetRepairOverlay overlay={.source=source,.patches=patches,.count=count};
    DollyBlockSource *view=NULL;
    if(dolly_block_open_backend(dolly_block_size(source),repair_overlay_read,leave_open,&overlay,&view)
         !=DOLLY_BLOCK_OK)return 0;
    const DollyVetReport r=dolly_vet_volume(view,layout,hooks);
    dolly_block_close(view);
    return r.outcome==DOLLY_VET_CHECKED && r.reached_end && r.issues==0u;
}

static int same_repair_layout(const DollyVetLayout *a,const DollyVetLayout *b) {
    return a->start==b->start && a->length==b->length && a->dos_type==b->dos_type &&
           a->block_bytes==b->block_bytes && a->reserved==b->reserved;
}

static int pick_repair_layout(void *context,const DollyVetPartition *choices,unsigned count) {
    for(unsigned i=0;i<count;++i)
        if(same_repair_layout(&choices[i].layout,context))return (int)i;
    return -1;
}

void dolly_vet_sfs_bitmap_copy_free(DollyVetSfsBitmapCopyPlan *plan) {
    if(!plan)return;
    free(plan->patches);
    memset(plan,0,sizeof(*plan));
}

int dolly_vet_plan_sfs_bitmap_copy(DollyBlockSource *source,const DollyVetLayout *layout,
    const DollyVetHooks *hooks,DollyVetSfsBitmapCopyPlan *plan) {
    if(!plan)return 0;
    memset(plan,0,sizeof(*plan));
    const uint64_t size=dolly_block_size(source);
    if(!source || !layout || !sfs_audit_type(layout->dos_type) || !layout->start ||
       layout->block_bytes!=512u || !size || size%512u || size>INT32_MAX)return 0;
    Vet v={.source=source,.hooks=hooks,.sfs_bitmap_copy=plan};
    if(!prepare_image(&v,pick_repair_layout,(void *)layout) ||
       !same_repair_layout(&v.layout,layout))return 0;
    audit_sfs(&v);
    if(v.report.reached_end && plan->count && !v.incomplete && poll(&v)) {
        unsigned char raw[512];
        for(unsigned i=0;i<plan->count;++i) {
            const DollyVetRootChecksumPlan *patch=&plan->patches[i];
            if(patch->offset%512u || patch->offset<layout->start ||
               patch->offset-layout->start>=layout->length ||
               !read_at(&v,patch->offset,raw,sizeof(raw),DOLLY_VET_NO_BLOCK) ||
               memcmp(raw,patch->before,sizeof(raw)))goto reject;
        }
        if(poll(&v))return 1;
    }
reject:
    dolly_vet_sfs_bitmap_copy_free(plan);
    return 0;
}

int dolly_vet_plan_pfs_counter_copy(DollyBlockSource *source,const DollyVetLayout *layout,
    const DollyVetHooks *hooks,DollyVetRootChecksumPlan *plan) {
    if(!plan)return 0;
    memset(plan,0,sizeof(*plan));
    const uint64_t size=dolly_block_size(source);
    if(!source || !layout || !pfs_audit_type(layout->dos_type) || !layout->start ||
       layout->block_bytes!=512u || layout->reserved!=2u || size%512u ||
       size>DOLLY_VET_PFS_COPY_MAX_BYTES)return 0;
    Vet before={.source=source,.hooks=hooks};
    DollyPfsCounterEvidence evidence={0};
    const int selected=prepare_image(&before,pick_repair_layout,(void *)layout) &&
        same_repair_layout(&before.layout,layout);
    if(selected)audit_pfs_with_counter(&before,&evidence);
    const DollyVetReport old=finish(&before);
    if(!selected || !old.reached_end || old.outcome!=DOLLY_VET_FINDINGS || old.issues!=1u ||
       word(evidence.root,0)!=UINT32_C(0x50465301))return 0;
    if(evidence.has_stored_geometry) {
        const uint64_t cylinder=(uint64_t)evidence.stored_heads*evidence.stored_track;
        const uint64_t start_sector=layout->start/512u;
        if(!cylinder || start_sector%cylinder ||
           start_sector/cylinder!=evidence.stored_low_cyl)return 0;
    }
    plan->offset=layout->start+1024u;
    memcpy(plan->before,evidence.root,512u);
    memcpy(plan->after,evidence.root,512u);
    set_word(plan->after,17u,evidence.observed);

    DollyVetRepairOverlay overlay={.source=source,.patches=plan,.count=1u};
    DollyBlockSource *view=NULL;
    if(dolly_block_open_backend(size,repair_overlay_read,leave_open,&overlay,&view)==DOLLY_BLOCK_OK) {
        Vet staged={.source=view,.hooks=hooks,.layout=*layout};
        audit_pfs(&staged);
        const DollyVetReport verified=finish(&staged);
        dolly_block_close(view);
        unsigned char root[512];
        if(verified.outcome==DOLLY_VET_CHECKED && verified.reached_end && !verified.issues &&
           dolly_block_read(source,plan->offset,root,512u).status==DOLLY_BLOCK_OK &&
           !memcmp(root,plan->before,512u))return 1;
    }
    memset(plan,0,sizeof(*plan));
    return 0;
}

void dolly_vet_pfs_bitmap_copy_free(DollyVetPfsBitmapCopyPlan *plan) {
    if(!plan)return;
    free(plan->patches);
    memset(plan,0,sizeof(*plan));
}

enum { PFS_BITMAP_PATCH_LIMIT=32 };
typedef struct PfsBitmapCollect {
    DollyVetPfsBitmapCopyPlan *plan;
    const DollyVetLayout *layout;
    uint32_t last_reserved;
} PfsBitmapCollect;

static int collect_pfs_bitmap_patch(void *ctx,uint32_t sector,
    const unsigned char *before,const unsigned char *after) {
    PfsBitmapCollect *c=ctx;
    DollyVetPfsBitmapCopyPlan *plan=c->plan;
    if(sector<2u || sector>c->last_reserved || sector>=c->layout->length/512u ||
       plan->count>=PFS_BITMAP_PATCH_LIMIT || !memcmp(before,after,512u))return 0;
    if(sector==2u) {
        if(memcmp(before,after,68u) || memcmp(before+72u,after+72u,440u))return 0;
    } else {
        for(unsigned j=0;j<512u;++j)if(after[j]&~before[j])return 0;
    }
    const uint64_t offset=c->layout->start+(uint64_t)sector*512u;
    for(unsigned i=0;i<plan->count;++i)if(plan->patches[i].offset==offset)return 0;
    DollyVetRootChecksumPlan *patch=realloc(plan->patches,(plan->count+1u)*sizeof(*patch));
    if(!patch)return 0;
    plan->patches=patch;
    patch+=plan->count++;
    patch->offset=offset;
    memcpy(patch->before,before,512u);memcpy(patch->after,after,512u);
    return 1;
}

int dolly_vet_plan_pfs_bitmap_copy(DollyBlockSource *source,const DollyVetLayout *layout,
    const DollyVetHooks *hooks,DollyVetPfsBitmapCopyPlan *plan) {
    if(!plan)return 0;
    memset(plan,0,sizeof(*plan));
    const uint64_t size=dolly_block_size(source);
    if(!source || !layout || !pfs_audit_type(layout->dos_type) || !layout->start ||
       layout->block_bytes!=512u || layout->reserved!=2u || size%512u ||
       size>DOLLY_VET_PFS_COPY_MAX_BYTES)return 0;
    Vet before={.source=source,.hooks=hooks};
    if(!prepare_image(&before,pick_repair_layout,(void *)layout) ||
       !same_repair_layout(&before.layout,layout))return 0;
    unsigned char raw[512];
    if(!read_at(&before,layout->start+1024u,raw,sizeof(raw),2u) ||
       word(raw,0)!=UINT32_C(0x50465301))return 0;
    PfsBitmapCollect collect={plan,layout,word(raw,13u)};
    DollyPfsBitmapEvidence evidence={.patch=collect_pfs_bitmap_patch,.context=&collect};
    before.pfs_bitmap=&evidence;
    audit_pfs(&before);
    const DollyVetReport old=finish(&before);
    if(!old.reached_end || old.outcome!=DOLLY_VET_FINDINGS || old.issues>2u ||
       !plan->count || !evidence.newly_used)goto reject;

    DollyVetRepairOverlay overlay={.source=source,.patches=plan->patches,.count=plan->count,
                                  .audit_parent=&before};
    DollyBlockSource *view=NULL;
    if(dolly_block_open_backend(size,repair_overlay_read,leave_open,&overlay,&view)!=DOLLY_BLOCK_OK)
        goto reject;
    Vet staged={.source=view,.hooks=hooks,.layout=*layout};
    audit_pfs(&staged);
    const DollyVetReport verified=finish(&staged);
    dolly_block_close(view);
    if(verified.outcome!=DOLLY_VET_CHECKED || !verified.reached_end || verified.issues)goto reject;
    for(unsigned i=0;i<plan->count;++i)
        if(!read_at(&before,plan->patches[i].offset,raw,sizeof(raw),DOLLY_VET_NO_BLOCK) ||
           memcmp(raw,plan->patches[i].before,sizeof(raw)))goto reject;
    if(!poll(&before))goto reject;
    plan->newly_used=evidence.newly_used;
    return 1;
reject:
    dolly_vet_pfs_bitmap_copy_free(plan);
    return 0;
}

int dolly_vet_plan_pfs_index_sequence_copy(DollyBlockSource *source,const DollyVetLayout *layout,
    const DollyVetHooks *hooks,DollyVetRootChecksumPlan *plan) {
    if(!plan)return 0;
    memset(plan,0,sizeof(*plan));
    const uint64_t size=dolly_block_size(source);
    if(!source || !layout || !pfs_audit_type(layout->dos_type) || !layout->start ||
       layout->block_bytes!=512u || layout->reserved!=2u || size%512u ||
       size>DOLLY_VET_PFS_COPY_MAX_BYTES)return 0;
    Vet before={.source=source,.hooks=hooks};
    if(!prepare_image(&before,pick_repair_layout,(void *)layout) ||
       !same_repair_layout(&before.layout,layout))return 0;
    DollyPfsIndexSequenceEvidence *ev=calloc(1,sizeof(*ev));
    if(!ev)return 0;
    int ok=0;
    before.pfs_index_sequence=ev;
    audit_pfs(&before);
    const DollyVetReport old=finish(&before);
    if(!old.reached_end || old.outcome!=DOLLY_VET_FINDINGS || old.issues!=1u ||
       word(ev->root,0)!=UINT32_C(0x50465301) || memcmp(ev->index,"MI",2u) ||
       (ev->width!=512u && ev->width!=1024u) || ev->expected>=104u ||
       word(ev->root,24u+ev->expected)!=ev->sector ||
       word(ev->index,2u)==ev->expected)goto done;
    const uint32_t first=word(ev->root,14u),last=word(ev->root,13u),
                   cluster=word(ev->root,16u)&65535u;
    if(first!=2u || ev->sector<first+cluster || ev->sector>last ||
       ev->width/512u-1u>last-ev->sector || last>=layout->length/512u)
        goto done;

    plan->offset=layout->start+(uint64_t)ev->sector*512u;
    memcpy(plan->before,ev->index,512u);
    memcpy(plan->after,ev->index,512u);
    set_word(plan->after,2u,ev->expected);
    DollyVetRepairOverlay overlay={.source=source,.patches=plan,.count=1u,
                                 .audit_parent=&before};
    DollyBlockSource *view=NULL;
    if(dolly_block_open_backend(size,repair_overlay_read,leave_open,&overlay,&view)!=DOLLY_BLOCK_OK)
        goto done;
    Vet staged={.source=view,.hooks=hooks,.layout=*layout};
    audit_pfs(&staged);
    const DollyVetReport verified=finish(&staged);
    dolly_block_close(view);
    if(verified.outcome!=DOLLY_VET_CHECKED || !verified.reached_end || verified.issues)
        goto done;
    unsigned char live[512];
    if(dolly_block_read(source,layout->start+1024u,live,sizeof(live)).status!=DOLLY_BLOCK_OK ||
       memcmp(ev->root,live,sizeof(live)))goto done;
    for(uint32_t off=0;off<ev->width;off+=512u)
        if(dolly_block_read(source,plan->offset+off,live,sizeof(live)).status!=DOLLY_BLOCK_OK ||
           memcmp(ev->index+off,live,sizeof(live)))goto done;
    ok=poll(&before);
done:
    free(ev);
    if(!ok)memset(plan,0,sizeof(*plan));
    return ok;
}

int dolly_vet_root_sector_offset(DollyBlockSource *source,const DollyVetLayout *layout,
                                 uint64_t *offset) {
    if(!source || !offset)return 0;
    const uint64_t size=dolly_block_size(source);
    if(!layout || layout->block_bytes!=512u || layout->start%512u ||
       layout->length%512u || layout->start>size || layout->length>size-layout->start ||
       layout->reserved<2u || layout->length/512u<=layout->reserved ||
       layout->length/512u>BLOCK_LIMIT)return 0;
    unsigned char boot[12];
    if(dolly_block_read(source,layout->start,boot,sizeof(boot)).status!=DOLLY_BLOCK_OK ||
       !ofsffs(word(boot,0)) || (layout->dos_type && layout->dos_type!=word(boot,0)))return 0;
    const uint32_t blocks=(uint32_t)(layout->length/512u);
    uint32_t root=word(boot,2u);
    if(!root)root=(blocks+layout->reserved-1u)/2u;
    if(root<layout->reserved || root>=blocks)return 0;
    *offset=layout->start+(uint64_t)root*512u;
    return 1;
}

int dolly_vet_repair_root_checksum(DollyBlockSource *source,const DollyVetLayout *layout,
                               const DollyVetHooks *hooks,DollyVetRootChecksumPlan *plan) {
    if(!plan)return 0;
    memset(plan,0,sizeof(*plan));
    if(!dolly_vet_root_sector_offset(source,layout,&plan->offset))return 0;
    if(dolly_block_read(source,plan->offset,plan->before,512u).status!=DOLLY_BLOCK_OK ||
       word(plan->before,0)!=2u || word(plan->before,127u)!=1u ||
       word(plan->before,3u)!=72u || valid_checksum(plan->before,128u))goto reject;
    memcpy(plan->after,plan->before,512u);
    set_sector_checksum(plan->after,5u);
    if(clean_overlay(source,layout,hooks,plan,1u))return 1;
reject:
    memset(plan,0,sizeof(*plan));
    return 0;
}

int dolly_vet_plan_sfs_root_copy(DollyBlockSource *source,const DollyVetLayout *layout,
    const DollyVetHooks *hooks,DollyVetRootChecksumPlan *plan) {
    if(!plan)return 0;
    memset(plan,0,sizeof(*plan));
    const uint64_t size=dolly_block_size(source);
    if(!source || !layout || !sfs_audit_type(layout->dos_type) ||
       layout->block_bytes!=512u || !layout->start || layout->start%512u ||
       layout->length%512u || layout->length<1024u || layout->length/512u>BLOCK_LIMIT ||
       layout->start>size || layout->length>size-layout->start || size>INT32_MAX)return 0;

    Vet v={.source=source,.hooks=hooks,.layout=*layout,.stage=DOLLY_VET_ROOT};
    const uint32_t type=layout->dos_type,last=(uint32_t)(layout->length/512u)-1u;
    const uint32_t bias=type==UINT32_C(0x53465302)?2u:1u;
    unsigned char *roots=malloc(1024u);
    DollyBlockSource *view=NULL;
    int ok=0;
    if(!roots)goto done;
    if(!read_block(&v,0,roots) || !read_block(&v,last,roots+512u))goto done;
    uint32_t sums[2]={bias,bias};
    for(unsigned i=0;i<128u;++i) {
        sums[0]+=word(roots,i);
        sums[1]+=word(roots+512u,i);
    }
    if((sums[0]==0u)==(sums[1]==0u))goto done; /* Require exactly one invalid checksum. */
    const unsigned broken=sums[0]?0u:1u;
    const unsigned char *bad=roots+512u*broken,*peer=roots+512u*(1u-broken);
    /* Match all non-derivable contents to the surviving anchor, allowing
     * independent sequence fields (bytes 14..15). Never rewrite them. */
    if(memcmp(bad+12,peer+12,2u) || memcmp(bad+16,peer+16,16u) ||
       memcmp(bad+56,peer+56,456u))goto done;
    plan->offset=layout->start+(broken?layout->length-512u:0u);
    memcpy(plan->before,bad,512u);
    memcpy(plan->after,bad,512u);
    set_word(plan->after,0,type);
    set_word(plan->after,2,broken?last:0u);
    const uint64_t end=layout->start+layout->length;
    set_word(plan->after,8,(uint32_t)(layout->start>>32));
    set_word(plan->after,9,(uint32_t)layout->start);
    set_word(plan->after,10,(uint32_t)(end>>32));
    set_word(plan->after,11,(uint32_t)end);
    set_word(plan->after,12,last+1u);
    set_word(plan->after,13,512u);
    set_sector_checksum(plan->after,1u);
    set_word(plan->after,1,word(plan->after,1u)-bias);

    DollyVetRepairOverlay overlay={.source=source,.patches=plan,.count=1u};
    if(dolly_block_open_backend(size,repair_overlay_read,leave_open,&overlay,&view)
         !=DOLLY_BLOCK_OK)goto done;
    Vet staged={.source=view,.hooks=hooks,.layout=*layout};
    audit_sfs(&staged);
    DollyVetReport result=finish(&staged);
    if(result.outcome!=DOLLY_VET_CHECKED || !result.reached_end || result.issues)goto done;

    /* Additional independent evidence at the referenced administrative,
     * extent-index and object-index anchors. The staged audit checked
     * that these do not overlap and that the allocation map owns them. */
    const uint32_t ids[]={UINT32_C(0x41444d43),UINT32_C(0x424e4443),UINT32_C(0x4e444320)};
    const unsigned fields[]={25,27,28};
    for(unsigned a=0;a<3u;++a) {
        const uint32_t block=word(peer,fields[a]);
        if(!block || block>=last || !read_block(&v,block,roots+512u*broken))goto done;
        const unsigned char *metadata=roots+512u*broken;
        uint32_t sum=bias;
        for(unsigned j=0;j<128u;++j)sum+=word(metadata,j);
        if(sum || word(metadata,0)!=ids[a] || word(metadata,2)!=block)goto done;
    }
    ok=poll(&v);
done:
    dolly_block_close(view);
    free(roots);
    if(!ok)memset(plan,0,sizeof(*plan));
    return ok;
}

int dolly_vet_plan_sfs_double_checksum_copy(DollyBlockSource *source,const DollyVetLayout *layout,
    const DollyVetHooks *hooks,DollyVetRootChecksumPlan patches[2]) {
    if(!patches)return 0;
    memset(patches,0,2u*sizeof(*patches));
    const uint64_t size=dolly_block_size(source);
    if(!source || !layout || !sfs_audit_type(layout->dos_type) || !layout->start ||
       layout->block_bytes!=512u || !size || size%512u || size>INT32_MAX ||
       layout->length<1024u || layout->length/512u>BLOCK_LIMIT)return 0;
    Vet original={.source=source,.hooks=hooks};
    if(!prepare_image(&original,pick_repair_layout,(void *)layout) ||
       !same_repair_layout(&original.layout,layout))return 0;
    original.stage=DOLLY_VET_ROOT;
    const uint32_t type=layout->dos_type;
    const uint32_t last=(uint32_t)(layout->length/512u)-1u;
    const uint32_t bias=type==UINT32_C(0x53465302)?2u:1u;
    for(unsigned i=0;i<2u;++i) {
        const uint32_t block=i?last:0u;
        DollyVetRootChecksumPlan *p=&patches[i];
        p->offset=layout->start+512u*(uint64_t)block;
        if(!read_block(&original,block,p->before) ||
           word(p->before,0u)!=type || word(p->before,2u)!=block)goto reject;
        memcpy(p->after,p->before,512u);
        set_sector_checksum(p->after,1u);
        set_word(p->after,1u,word(p->after,1u)-bias);
        if(word(p->after,1u)==word(p->before,1u))goto reject;
    }
    const unsigned char *first=patches[0].before,*end=patches[1].before;
    /* Never elect a winner between contradictory roots and never fill
     * unknown fields. The own block and sequence are retained as read. */
    if(memcmp(first+12u,end+12u,2u) || memcmp(first+16u,end+16u,496u))goto reject;

    DollyVetRepairOverlay overlay={.source=source,.patches=patches,.count=2u,
                                  .audit_parent=&original};
    DollyBlockSource *view=NULL;
    if(dolly_block_open_backend(size,repair_overlay_read,leave_open,&overlay,&view)!=DOLLY_BLOCK_OK)
        goto reject;
    /* The corrected pair must fit RDB geometry and pass the normal
     * mounted-tree, journal, admin, extents and allocation audit. Detached
     * signatures or historical files do not provide evidence for repair. */
    Vet staged={.source=view,.hooks=hooks,.layout=*layout,.sfs_verify_only=1};
    audit_sfs(&staged);
    const DollyVetReport result=finish(&staged);
    dolly_block_close(view);
    if(result.outcome!=DOLLY_VET_CHECKED || !result.reached_end || result.issues ||
       original.incomplete || original.stopped)goto reject;

    unsigned char raw[512];
    for(unsigned i=0;i<2u;++i)
        if(!read_at(&original,patches[i].offset,raw,sizeof(raw),i?last:0u) ||
           memcmp(raw,patches[i].before,sizeof(raw)))goto reject;
    if(poll(&original))return 1;
reject:
    memset(patches,0,2u*sizeof(*patches));
    return 0;
}

int dolly_vet_plan_comment_detach(DollyBlockSource *source,const DollyVetLayout *layout,
    const DollyVetHooks *hooks,DollyVetRootChecksumPlan *patch,DollyVetCommentDetach *comment) {
    if(!patch || !comment)return 0;
    memset(patch,0,sizeof(*patch));
    memset(comment,0,sizeof(*comment));
    if(!source || !layout || layout->block_bytes!=512u ||
       (layout->dos_type!=DOS0+6u && layout->dos_type!=DOS0+7u))return 0;
    Vet v={.source=source,.hooks=hooks,.layout=*layout,
           .comment_patch=patch,.comment_detach=comment};
    dolly_vet_ffs_audit(&v);
    DollyVetReport r=finish(&v);
    if(comment->block && r.outcome==DOLLY_VET_CHECKED && r.reached_end && !r.issues) {
        unsigned char live[512];
        /* Don't propose a stale header if it changed during the walk. */
        if(dolly_block_read(source,patch->offset,live,sizeof(live)).status==DOLLY_BLOCK_OK &&
           !memcmp(live,patch->before,sizeof(live))) {
            memcpy(patch->after,patch->before,512u);
            set_word(patch->after,110u,0); /* external comment pointer */
            set_sector_checksum(patch->after,5u);
            if(clean_overlay(source,layout,hooks,patch,1u))return 1;
        }
    }
    memset(patch,0,sizeof(*patch));
    memset(comment,0,sizeof(*comment));
    return 0;
}

void dolly_vet_cache_plan_free(DollyVetCachePlan *p) {
    if(p){free(p->patches);memset(p,0,sizeof(*p));}
}

int dolly_vet_plan_cache_rebuild(DollyBlockSource *source,const DollyVetLayout *layout,
    const DollyVetHooks *hooks,DollyVetCachePlan *p) {
    if(!p || p->patches)return 0;
    memset(p,0,sizeof(*p));
    if(!source || !layout || layout->block_bytes!=512u ||
       (layout->dos_type!=DOS0+4u && layout->dos_type!=DOS0+5u))return 0;
    Vet initial={.source=source,.hooks=hooks,.layout=*layout,.bad_cache_owner=&p->directory};
    dolly_vet_ffs_audit(&initial);
    DollyVetReport old=finish(&initial);
    if(!p->directory || old.outcome!=DOLLY_VET_FINDINGS || old.issues!=1u)goto refuse;
    p->patches=calloc(CACHE_REPAIR_MAX_BLOCKS,sizeof(*p->patches));
    if(!p->patches)goto refuse;
    Vet trial={.source=source,.hooks=hooks,.layout=*layout,.cache_rebuild=p};
    dolly_vet_ffs_audit(&trial);
    DollyVetReport checked=finish(&trial);
    if(!p->count || checked.outcome!=DOLLY_VET_CHECKED || !checked.reached_end || checked.issues)goto refuse;
    if(clean_overlay(source,layout,hooks,p->patches,p->count))return 1;
refuse:
    dolly_vet_cache_plan_free(p);
    return 0;
}

void dolly_vet_bitmap_plan_free(DollyVetBitmapPlan *p) {
    if(p){free(p->patches);memset(p,0,sizeof(*p));}
}

int dolly_vet_bitmap_plan(DollyBlockSource *source,const DollyVetLayout *layout,
                         const DollyVetHooks *hooks,DollyVetBitmapPlan *p) {
    if(!p || !layout || !source || p->patches)return 0;
    memset(p,0,sizeof(*p));
    unsigned char root_snapshot[512];
    Vet v={.source=source,.hooks=hooks,.layout=*layout,.bitmap_plan_mode=1,
           .bitmap_root_snapshot=root_snapshot};
    dolly_vet_ffs_audit(&v);
    int ok=0;
    if(!v.report.reached_end || v.report.issues || v.incomplete || v.stopped)goto done;
    p->patches=calloc(v.pages_count+1u,sizeof(*p->patches));
    if(!p->patches)goto done;
    const uint32_t coverage=127u*32u;
    const int reclaim=v.report.dos_type<=DOS0+1u;
    const int lnfs_ofs=v.report.dos_type==DOS0+6u;
    uint32_t used=0;
    v.stage=DOLLY_VET_BITMAP;
    for(uint32_t page=0;page<v.pages_count;++page) {
        DollyVetRootChecksumPlan *patch=&p->patches[p->count];
        patch->offset=layout->start+(uint64_t)v.pages[page]*512u;
        if(!read_block(&v,v.pages[page],patch->before))goto done;
        if(!valid_checksum(patch->before,128u))p->invalid_bitmap=1;
        memcpy(patch->after,patch->before,512u);
        for(uint32_t i=0;i<coverage;i+=32u) {
            uint32_t field=1u+i/32u, bits=word(patch->before,field);
            uint32_t b=layout->reserved+page*coverage+i;
            if((i&511u)==0u && !poll(&v))goto done;
            /* Preserve tail bits outside the valid volume exactly; the
             * bitmap page can describe more blocks than the volume has. */
            for(unsigned k=0;k<32u && b<v.report.blocks;++k,++b) {
                uint32_t bit=UINT32_C(1)<<k;
                const int claimed=(v.claimed[b/8u]>>(b%8u))&1u;
                if(claimed && (bits&bit)){bits&=~bit;++p->newly_used;}
                else if(reclaim && !claimed && !(bits&bit)){bits|=bit;++p->newly_free;}
                if(lnfs_ofs && !(bits&bit))++used;
            }
            set_word(patch->after,field,bits);
        }
        set_sector_checksum(patch->after,0u);
        if(memcmp(patch->before,patch->after,512u))++p->count;
    }
    DollyVetRootChecksumPlan *root=&p->patches[p->count];
    root->offset=layout->start+(uint64_t)v.root*512u;
    if(!read_block(&v,v.root,root->before) || memcmp(root->before,root_snapshot,512u))goto done;
    const uint32_t flag=word(root->before,78u);
    if(flag!=0u && flag!=UINT32_MAX)goto done;
    if(flag==0u)p->invalid_bitmap=1;
    /* Keep LNFS NumBlocksUsed in sync after a proven bitmap repair.
     * Do not turn a counter mismatch alone into a repair proposal. */
    const int update_used=lnfs_ofs && (p->count || flag==0u) && word(root->before,117u)!=used;
    if(flag==0u || update_used) {
        memcpy(root->after,root->before,512u);
        set_word(root->after,78u,UINT32_MAX);
        if(update_used)set_word(root->after,117u,used);
        set_sector_checksum(root->after,5u);
        ++p->count;
    }
    ok=poll(&v) && clean_overlay(source,layout,hooks,p->patches,p->count);
done:
    (void)finish(&v);
    if(!ok || v.stopped)dolly_vet_bitmap_plan_free(p);
    return ok && !v.stopped;
}

typedef struct VetCopyPoll {
    const DollyVetHooks *outer;
    int stopped;
} VetCopyPoll;

static int ffs_copy_poll(void *context,DollyVetStage stage,uint64_t bytes) {
    VetCopyPoll *p=context;
    if(!p->stopped && p->outer && p->outer->poll &&
       !p->outer->poll(p->outer->context,stage,bytes))p->stopped=1;
    return !p->stopped;
}

DollyVetFfsCopyKind dolly_vet_plan_ffs_copy(DollyBlockSource *source,
    const DollyVetLayout *layout,const DollyVetHooks *hooks,
    DollyVetRootChecksumPlan *single,DollyVetBitmapPlan *bitmap,
    DollyVetCachePlan *cache,DollyVetCommentDetach *comment) {
    if(!source || !layout || (layout->dos_type>>8)!=(DOS0>>8) ||
       layout->block_bytes!=512u || !single || !bitmap || !cache || !comment)
        return DOLLY_VET_FFS_COPY_NONE;
    VetCopyPoll poll_guard={hooks,0};
    const DollyVetHooks check={&poll_guard,ffs_copy_poll,NULL};
    if(dolly_vet_repair_root_checksum(source,layout,&check,single) && !poll_guard.stopped)
        return DOLLY_VET_FFS_COPY_ROOT;
    if(!poll_guard.stopped && dolly_vet_bitmap_plan(source,layout,&check,bitmap) &&
       !poll_guard.stopped && bitmap->count && (bitmap->invalid_bitmap || bitmap->newly_used))
        return DOLLY_VET_FFS_COPY_BITMAP;
    dolly_vet_bitmap_plan_free(bitmap);
    if(!poll_guard.stopped && dolly_vet_plan_cache_rebuild(source,layout,&check,cache) &&
       !poll_guard.stopped)return DOLLY_VET_FFS_COPY_CACHE;
    dolly_vet_cache_plan_free(cache);
    if(!poll_guard.stopped && dolly_vet_plan_comment_detach(source,layout,&check,single,comment) &&
       !poll_guard.stopped)return DOLLY_VET_FFS_COPY_COMMENT;
    return DOLLY_VET_FFS_COPY_NONE;
}

static int valid_sector_plan(const DollyVetRootChecksumPlan *p) {
    return p && p->offset && !(p->offset%512u) &&
        !memcmp(p->before,p->after,20u) &&
        !memcmp(p->before+24u,p->after+24u,488u) &&
        word(p->after,0)==2u && word(p->after,3u)==72u &&
        word(p->after,127u)==1u && !valid_checksum(p->before,128u) &&
        valid_checksum(p->after,128u);
}

static int valid_journal(const DollyVetJournal *j) {
    return j && valid_sector_plan(&j->plan) && j->endpoint[0] &&
        memchr(j->endpoint,0,sizeof(j->endpoint)) && j->layout.block_bytes==512u &&
        !(j->disk_bytes%512u) && !(j->layout.start%512u) &&
        !(j->layout.length%512u) && j->layout.start>=512u &&
        j->layout.start<=j->disk_bytes && j->layout.length<=j->disk_bytes-j->layout.start &&
        j->layout.reserved>=2u && j->layout.reserved<j->layout.length/512u &&
        ofsffs(j->layout.dos_type) && j->plan.offset>=j->layout.start+
            (uint64_t)j->layout.reserved*512u &&
        j->plan.offset<j->layout.start+j->layout.length;
}

static void journal_put(unsigned char *p,unsigned index,uint32_t n) {
    for(unsigned i=0;i<4u;++i)p[4u*index+i]=(unsigned char)(n>>(24u-i*8u));
}

int dolly_vet_journal_encode(const DollyVetJournal *j,void *data,size_t bytes) {
    if(!data || bytes!=DOLLY_VET_JOURNAL_BYTES || !valid_journal(j))return 0;
    unsigned char *p=data;
    memset(p,0,bytes);
    memcpy(p,"DVB2",4u);
    journal_put(p,1,j->disk_bytes);
    journal_put(p,2,j->disk_crc);
    journal_put(p,3,j->map_crc);
    journal_put(p,4,(uint32_t)j->layout.start);
    journal_put(p,5,(uint32_t)j->layout.length);
    journal_put(p,6,j->layout.reserved);
    journal_put(p,7,j->layout.dos_type);
    journal_put(p,8,(uint32_t)j->plan.offset);
    memcpy(p+40u,j->endpoint,strlen(j->endpoint)+1u);
    memcpy(p+512u,j->plan.before,512u);
    memcpy(p+1024u,j->plan.after,512u);
    DollyChecksum crc;
    dolly_checksum_init(&crc);
    if(dolly_checksum_update(&crc,p,bytes))return 0;
    journal_put(p,9,dolly_checksum_final(&crc));
    return 1;
}

int dolly_vet_journal_decode(const void *data,size_t bytes,DollyVetJournal *j) {
    if(!data || !j || bytes!=DOLLY_VET_JOURNAL_BYTES)return 0;
    const unsigned char *p=data;
    if(memcmp(p,"DVB2",4u))return 0;
    DollyChecksum crc;
    const unsigned char zero[4]={0};
    dolly_checksum_init(&crc);
    if(dolly_checksum_update(&crc,p,36u) || dolly_checksum_update(&crc,zero,4u) ||
       dolly_checksum_update(&crc,p+40u,bytes-40u) || dolly_checksum_final(&crc)!=word(p,9))
        return 0;
    memset(j,0,sizeof(*j));
    j->disk_bytes=word(p,1);j->disk_crc=word(p,2);j->map_crc=word(p,3);
    j->layout=(DollyVetLayout){word(p,4),word(p,5),512u,word(p,6),word(p,7)};
    j->plan.offset=word(p,8);
    memcpy(j->endpoint,p+40u,sizeof(j->endpoint));
    memcpy(j->plan.before,p+512u,512u);
    memcpy(j->plan.after,p+1024u,512u);
    return valid_journal(j);
}

/* Compute the original disk CRC with the saved preimage substituted only
 * after verifying the complete live sector matches the expected version. */
int dolly_vet_journal_disk_crc(DollyBlockSource *source,const DollyVetRootChecksumPlan *plan,
     int undo,int (*keep_going)(void *,uint64_t),void *context,uint32_t *hash) {
    const uint64_t size=dolly_block_size(source);
    if(!source || !hash || !valid_sector_plan(plan) || size%512u ||
       plan->offset>=size)return 0;
    const size_t batch=16384u;
    unsigned char *buf=malloc(batch);
    if(!buf)return 0;
    int ok=0;
    DollyChecksum crc;
    dolly_checksum_init(&crc);
    for(uint64_t off=0;off<size;) {
        const size_t n=size-off<batch?(size_t)(size-off):batch;
        if((keep_going && !keep_going(context,off)) ||
           dolly_block_read(source,off,buf,n).status!=DOLLY_BLOCK_OK)goto done;
        if(plan->offset>=off && plan->offset<off+n) {
            unsigned char *sector=buf+(size_t)(plan->offset-off);
            if(memcmp(sector,undo?plan->after:plan->before,512u))goto done;
            if(undo)memcpy(sector,plan->before,512u);
        }
        if(dolly_checksum_update(&crc,buf,n))goto done;
        off+=n;
    }
    if(keep_going && !keep_going(context,size))goto done;
    *hash=dolly_checksum_final(&crc);
    ok=1;
done:
    free(buf);
    return ok;
}

DollyVetSectorResult dolly_vet_root_sector_write(const DollyVetRootChecksumPlan *plan,
                     const DollyVetSectorIO *io,int backup_verified,int undo) {
    unsigned char actual[512];
    if(!backup_verified || !valid_sector_plan(plan) || !io || !io->idle ||
       !io->flush || !io->read || !io->write)return DOLLY_VET_SECTOR_REFUSED;
    const unsigned char *expected=undo?plan->after:plan->before;
    const unsigned char *replacement=undo?plan->before:plan->after;
    for(size_t i=0;i<sizeof(actual);++i)actual[i]=(unsigned char)~expected[i];
    if(!io->idle(io->context) || !io->flush(io->context) ||
       !io->read(io->context,plan->offset,actual,sizeof(actual)) ||
       memcmp(actual,expected,sizeof(actual)) || !io->idle(io->context))
        return DOLLY_VET_SECTOR_REFUSED;
    if(!io->write(io->context,plan->offset,replacement,sizeof(actual)) ||
       !io->idle(io->context) || !io->flush(io->context))
        return DOLLY_VET_SECTOR_UNCERTAIN;
    for(size_t i=0;i<sizeof(actual);++i)actual[i]=(unsigned char)~replacement[i];
    return io->read(io->context,plan->offset,actual,sizeof(actual)) &&
           !memcmp(actual,replacement,sizeof(actual)) && io->idle(io->context)?
           DOLLY_VET_SECTOR_VERIFIED:DOLLY_VET_SECTOR_UNCERTAIN;
}

static void bitmap_root_version(const DollyVetBitmapJournal *j,unsigned char *p,uint32_t flag) {
    memcpy(p,j->root.before,512u);
    set_word(p,78u,flag);
    set_sector_checksum(p,5u);
}

static int bitmap_at(const DollyVetBitmapJournal *j,uint64_t off) {
    return !(off%512u) && off>=j->layout.start+(uint64_t)j->layout.reserved*512u &&
           off<j->layout.start+j->layout.length;
}

static int cache_journal_type(uint32_t type) {
    return type==DOS0+4u || type==DOS0+5u;
}

static int comment_journal_type(uint32_t type) {
    return type==DOS0+6u || type==DOS0+7u;
}

static int valid_metadata_pages(const DollyVetBitmapJournal *j) {
    if(!j->count || word(j->root.before,78u)!=UINT32_MAX)return 0;
    const int cache=j->kind==DOLLY_VET_JOURNAL_CACHE;
    if(cache) {
        if(!cache_journal_type(j->layout.dos_type) || j->count>CACHE_REPAIR_MAX_BLOCKS)return 0;
    } else if(j->kind!=DOLLY_VET_JOURNAL_COMMENT ||
              !comment_journal_type(j->layout.dos_type) || j->count!=1u)return 0;
    for(unsigned i=0;i<j->count;++i) {
        const DollyVetRootChecksumPlan *p=&j->page[i];
        if(!bitmap_at(j,p->offset) || p->offset==j->root.offset ||
           !memcmp(p->before,p->after,512u) || !valid_checksum(p->after,128u))return 0;
        for(unsigned k=0;k<i;++k)if(j->page[k].offset==p->offset)return 0;
        const uint32_t key=(uint32_t)((p->offset-j->layout.start)/512u);
        if(word(p->before,1u)!=key || word(p->after,1u)!=key)return 0;
        if(cache) {
            if(word(p->before,0)!=33u || memcmp(p->before,p->after,12u) ||
               word(p->before,4u)!=word(p->after,4u))return 0;
        } else {
            const uint32_t type=word(p->before,127u);
            if(word(p->before,0)!=2u || (type!=2u && type!=UINT32_MAX-2u) ||
               !valid_checksum(p->before,128u) || !word(p->before,110u) ||
               word(p->after,110u))return 0;
            for(unsigned k=0;k<128u;++k)
                if(k!=5u && k!=110u && word(p->before,k)!=word(p->after,k))return 0;
        }
    }
    return 1;
}

static int special_journal_kind(uint32_t kind) {
    return kind==DOLLY_VET_JOURNAL_SFS_ROOT || kind==DOLLY_VET_JOURNAL_SFS_BITMAP ||
           kind==DOLLY_VET_JOURNAL_PFS_COUNTER || kind==DOLLY_VET_JOURNAL_PFS_BITMAP ||
           kind==DOLLY_VET_JOURNAL_SFS_DOUBLE_CHECKSUM ||
           kind==DOLLY_VET_JOURNAL_PFS_INDEX_SEQUENCE ||
           kind==DOLLY_VET_JOURNAL_FFS_UNFORMAT;
}

static int ofs_bitmap_type(uint32_t type) {
    return type==DOS0+2u || type==DOS0+4u || type==DOS0+6u;
}

/* Filesystem-special journals have no root-dirty state. Extended OFS
 * stores the final root explicitly, but still uses that state on writes. */
static int explicit_journal_root(uint32_t kind) {
    return special_journal_kind(kind) || kind==DOLLY_VET_JOURNAL_OFS_BITMAP;
}

static int valid_special_journal(const DollyVetBitmapJournal *j) {
    const uint64_t start=j->layout.start,end=start+j->layout.length;
    const uint32_t type=j->layout.dos_type;
    if(j->kind==DOLLY_VET_JOURNAL_FFS_UNFORMAT) {
        const DollyVetRootChecksumPlan *r=&j->root;
        if(type<DOS0 || type>DOS0+7u || j->layout.reserved<2u ||
           j->layout.reserved>=j->layout.length/512u || !bitmap_at(j,r->offset) ||
           !memcmp(r->before,r->after,512u) || !valid_checksum(r->before,128u) ||
           !valid_checksum(r->after,128u) || word(r->before,0)!=2u ||
           word(r->after,0)!=2u || word(r->before,127u)!=1u || word(r->after,127u)!=1u ||
           word(r->before,3u)!=72u || word(r->after,3u)!=72u ||
           word(r->before,78u)!=UINT32_MAX || word(r->after,78u)!=UINT32_MAX ||
           word(r->before,104u) || word(r->after,104u) ||
           memcmp(r->before+316u,r->after+316u,100u))return 0;
        unsigned entries=0;
        for(unsigned i=6u;i<78u;++i) {
            if(word(r->before,i))return 0;
            entries|=word(r->after,i)!=0;
        }
        if(!entries)return 0;
        const int cached=type==DOS0+4u || type==DOS0+5u;
        const uint32_t cache=cached?word(r->before,126u):0;
        if(cached && (!cache || cache!=word(r->after,126u)))return 0;
        for(unsigned i=0;i<j->count;++i) {
            const DollyVetRootChecksumPlan *p=&j->page[i];
            if(!bitmap_at(j,p->offset) || p->offset==r->offset ||
               (i && p->offset<=j->page[i-1u].offset) ||
               !memcmp(p->before,p->after,512u) || !valid_checksum(p->before,128u) ||
               !valid_checksum(p->after,128u))return 0;
            unsigned rooted=0;
            const uint32_t n=(uint32_t)((p->offset-start)/512u);
            for(unsigned k=79u;k<104u;++k)rooted|=word(r->before,k)==n;
            if(!rooted) {
                const uint32_t root=(uint32_t)((r->offset-start)/512u);
                if(!cache || cache!=n || word(p->before,0)!=33u || word(p->after,0)!=33u ||
                   word(p->before,1u)!=n || word(p->after,1u)!=n ||
                   word(p->before,2u)!=root || word(p->after,2u)!=root ||
                   word(p->before,3u) || word(p->before,4u))return 0;
            }
        }
        return 1;
    }
    const int pfs_bitmap=j->kind==DOLLY_VET_JOURNAL_PFS_BITMAP;
    const int sfs_pair=j->kind==DOLLY_VET_JOURNAL_SFS_DOUBLE_CHECKSUM;
    const int pfs_index=j->kind==DOLLY_VET_JOURNAL_PFS_INDEX_SEQUENCE;
    if(j->kind==DOLLY_VET_JOURNAL_PFS_COUNTER || pfs_bitmap || pfs_index) {
        if(!pfs_audit_type(type) || j->layout.reserved!=2u || j->layout.length/512u<4u)
            return 0;
        if(j->kind==DOLLY_VET_JOURNAL_PFS_COUNTER &&
           (j->count || j->root.offset!=start+1024u))return 0;
        if(pfs_index && (j->count || j->root.offset<=start+1024u ||
           memcmp(j->root.before,"MI",2u) || word(j->root.after,2u)>=104u ||
           memcmp(j->root.before,j->root.after,8u) ||
           memcmp(j->root.before+12u,j->root.after+12u,500u)))return 0;
        if(pfs_bitmap && j->root.offset==start+1024u && !j->count)return 0;
    } else {
        if(!sfs_audit_type(type) || j->disk_bytes>INT32_MAX ||
           j->layout.length/512u<2u || j->layout.length/512u>BLOCK_LIMIT)return 0;
        if(j->kind==DOLLY_VET_JOURNAL_SFS_ROOT &&
           (j->count || (j->root.offset!=start && j->root.offset!=end-512u)))return 0;
        if(sfs_pair && (j->count!=1u || j->page[0].offset!=end-512u || j->root.offset!=start))return 0;
        if(j->kind==DOLLY_VET_JOURNAL_SFS_BITMAP &&
           j->count>SFS_SIMULATION_MAP_PAGES)return 0;
    }
    for(unsigned i=0;i<=j->count;++i) {
        const DollyVetRootChecksumPlan *p=i==j->count?&j->root:&j->page[i];
        if(p->offset%512u || p->offset<start || p->offset>=end ||
           !memcmp(p->before,p->after,512u))return 0;
        if(sfs_pair) {
            const uint32_t bias=type==UINT32_C(0x53465302)?2u:1u;
            const uint32_t own=i==j->count?0u:(uint32_t)(j->layout.length/512u-1u);
            uint32_t sum=bias;
            for(unsigned k=0;k<128u;++k)sum+=word(p->after,k);
            if(word(p->before,0)!=type || word(p->before,2u)!=own || sum ||
               memcmp(p->before,p->after,4u) || memcmp(p->before+8u,p->after+8u,504u))
                return 0;
        }
        if(pfs_bitmap) {
            /* Structural checks here; verify_repair_plan independently
             * proves exact bitmap addresses, payload bits and root count. */
            if(p->offset<start+1024u)return 0;
            if(p->offset==start+1024u) {
                if(i!=j->count || word(p->before,0)!=UINT32_C(0x50465301) ||
                   memcmp(p->before,p->after,68u) ||
                   memcmp(p->before+72u,p->after+72u,440u))return 0;
            } else {
                for(unsigned b=0;b<512u;++b)
                    if(p->after[b]&~p->before[b])return 0;
            }
        }
        for(unsigned k=0;k<i;++k)
            if(j->page[k].offset==p->offset)return 0;
    }
    return 1;
}

static int valid_bitmap_journal(const DollyVetBitmapJournal *j) {
    if(!j || !j->endpoint[0] || !memchr(j->endpoint,0,sizeof(j->endpoint)) ||
       !j->disk_bytes || j->disk_bytes%512u || j->layout.start%512u ||
       j->layout.length%512u || j->layout.start<512u || j->layout.start>=j->disk_bytes ||
       j->layout.length>j->disk_bytes-j->layout.start || j->layout.block_bytes!=512u ||
       j->count>DOLLY_VET_BITMAP_MAX_PAGES)return 0;
    if(special_journal_kind((uint32_t)j->kind))return valid_special_journal(j);
    if(j->layout.reserved<2u || j->layout.reserved>=j->layout.length/512u ||
       !bitmap_copy_repair_type(j->layout.dos_type) ||
       (j->kind==DOLLY_VET_JOURNAL_BITMAP && !bitmap_repair_type(j->layout.dos_type)) ||
       (j->kind==DOLLY_VET_JOURNAL_OFS_BITMAP && !ofs_bitmap_type(j->layout.dos_type)) ||
       !bitmap_at(j,j->root.offset))return 0;
    const unsigned char *root=j->root.before;
    const uint32_t flag=word(root,78u);
    if((!j->count && flag==UINT32_MAX) || (flag && flag!=UINT32_MAX) ||
       word(root,0)!=2u || word(root,3u)!=72u || word(root,127u)!=1u ||
       !valid_checksum(root,128u))return 0;
    unsigned char final[512];
    bitmap_root_version(j,final,UINT32_MAX);
    if(j->kind==DOLLY_VET_JOURNAL_OFS_BITMAP && j->layout.dos_type==DOS0+6u) {
        const uint32_t used=word(j->root.after,117u);
        if(used>j->layout.length/512u-j->layout.reserved)return 0;
        set_word(final,117u,used);
        set_sector_checksum(final,5u);
    }
    if(memcmp(final,j->root.after,512u))return 0;
    if(j->kind!=DOLLY_VET_JOURNAL_BITMAP && j->kind!=DOLLY_VET_JOURNAL_OFS_BITMAP)
        return valid_metadata_pages(j);
    if(word(root,104u))return 0;
    const uint32_t blocks=(uint32_t)(j->layout.length/512u),coverage=127u*32u;
    const uint32_t pages=(blocks-j->layout.reserved-1u)/coverage+1u;
    if(pages>DOLLY_VET_BITMAP_MAX_PAGES || j->count>pages)return 0;
    for(unsigned i=0;i<j->count;++i) {
        const DollyVetRootChecksumPlan *p=&j->page[i];
        if(!bitmap_at(j,p->offset) || p->offset==j->root.offset ||
           !memcmp(p->before,p->after,512u) || !valid_checksum(p->after,128u))return 0;
        if(j->layout.dos_type>DOS0+1u) {
            /* The forward repair must not introduce free bits. Restore
             * still uses the original page verbatim, including damage. */
            for(unsigned w=1u;w<128u;++w)
                if(word(p->after,w)&~word(p->before,w))return 0;
        }
        for(unsigned k=0;k<i;++k)if(j->page[k].offset==p->offset)return 0;
        unsigned k=0;
        while(k<pages && j->layout.start+(uint64_t)word(root,79u+k)*512u!=p->offset)++k;
        if(k==pages)return 0;
    }
    return 1;
}

int dolly_vet_bitmap_journal_build(DollyBlockSource *s,const DollyVetLayout *layout,
    const DollyVetBitmapPlan *plan,const char *endpoint,uint32_t map_crc,DollyVetBitmapJournal *j) {
    const uint64_t size=dolly_block_size(s);
    uint64_t root;
    if(!s || !layout || !j || !plan || !plan->patches || !plan->count ||
       !bitmap_copy_repair_type(layout->dos_type) || plan->count>DOLLY_VET_BITMAP_MAX_PAGES+1u ||
       size>UINT32_MAX || !endpoint || strlen(endpoint)>=sizeof(j->endpoint) ||
       !dolly_vet_root_sector_offset(s,layout,&root))return 0;
    memset(j,0,sizeof(*j));
    j->disk_bytes=(uint32_t)size;j->layout=*layout;j->map_crc=map_crc;
    strcpy(j->endpoint,endpoint);
    j->root.offset=root;
    if(ofs_bitmap_type(layout->dos_type))j->kind=DOLLY_VET_JOURNAL_OFS_BITMAP;
    if(dolly_block_read(s,root,j->root.before,512u).status!=DOLLY_BLOCK_OK)return 0;
    bitmap_root_version(j,j->root.after,UINT32_MAX);
    int had_root=0;
    for(unsigned i=0;i<plan->count;++i) {
        const DollyVetRootChecksumPlan *p=&plan->patches[i];
        if(p->offset==root) {
            if(had_root++ || memcmp(p->before,j->root.before,512u))return 0;
            if(layout->dos_type==DOS0+6u)memcpy(j->root.after,p->after,512u);
            else if(memcmp(p->after,j->root.after,512u))return 0;
        } else {
            if(j->count>=DOLLY_VET_BITMAP_MAX_PAGES)return 0;
            j->page[j->count++]=*p;
        }
    }
    return had_root==!!memcmp(j->root.before,j->root.after,512u) && valid_bitmap_journal(j);
}

int dolly_vet_metadata_journal_plan(DollyBlockSource *s,const DollyVetLayout *layout,
    const DollyVetHooks *hooks,const char *endpoint,uint32_t map_crc,DollyVetBitmapJournal *j,
    DollyVetCommentDetach *comment) {
    const uint64_t size=dolly_block_size(s);
    uint64_t root;
    if(comment)memset(comment,0,sizeof(*comment));
    if(!s || !layout || !j || !endpoint || strlen(endpoint)>=sizeof(j->endpoint) ||
       (!cache_journal_type(layout->dos_type) && !comment_journal_type(layout->dos_type)) ||
       size>UINT32_MAX || !dolly_vet_root_sector_offset(s,layout,&root))return 0;
    memset(j,0,sizeof(*j));
    j->disk_bytes=(uint32_t)size;j->layout=*layout;j->map_crc=map_crc;
    strcpy(j->endpoint,endpoint);
    j->root.offset=root;
    if(dolly_block_read(s,root,j->root.before,512u).status!=DOLLY_BLOCK_OK ||
       word(j->root.before,78u)!=UINT32_MAX)return 0;
    bitmap_root_version(j,j->root.after,UINT32_MAX);
    if(cache_journal_type(layout->dos_type)) {
        DollyVetCachePlan cache={0};
        if(!dolly_vet_plan_cache_rebuild(s,layout,hooks,&cache))return 0;
        j->count=cache.count;j->kind=DOLLY_VET_JOURNAL_CACHE;
        memcpy(j->page,cache.patches,j->count*sizeof(*j->page));
        dolly_vet_cache_plan_free(&cache);
    } else {
        DollyVetCommentDetach c;
        if(!dolly_vet_plan_comment_detach(s,layout,hooks,&j->page[0],&c))return 0;
        j->count=1;j->kind=DOLLY_VET_JOURNAL_COMMENT;
        if(comment)*comment=c;
    }
    return valid_bitmap_journal(j);
}

int dolly_vet_special_journal_plan(DollyBlockSource *s,const DollyVetLayout *layout,
    const DollyVetHooks *hooks,const char *endpoint,uint32_t map_crc,DollyVetBitmapJournal *j) {
    const uint64_t size=dolly_block_size(s);
    if(!j)return 0;
    memset(j,0,sizeof(*j));
    if(!s || !layout || !endpoint || !*endpoint || strlen(endpoint)>=sizeof(j->endpoint) ||
       size>UINT32_MAX || (size%512u) || layout->block_bytes!=512u ||
       !(sfs_audit_type(layout->dos_type) || pfs_audit_type(layout->dos_type)))return 0;
    VetCopyPoll guard={hooks,0};
    const DollyVetHooks check={&guard,ffs_copy_poll,NULL};
    Vet v={.source=s,.hooks=&check};
    if(!prepare_image(&v,pick_repair_layout,(void *)layout) ||
       !same_repair_layout(&v.layout,layout))return 0;
    j->disk_bytes=(uint32_t)size;j->layout=*layout;j->map_crc=map_crc;
    strcpy(j->endpoint,endpoint);
    if(pfs_audit_type(layout->dos_type)) {
        j->kind=DOLLY_VET_JOURNAL_PFS_COUNTER;
        if(!dolly_vet_plan_pfs_counter_copy(s,layout,&check,&j->root)) {
            DollyVetPfsBitmapCopyPlan plan={0};
            if(guard.stopped)goto reject;
            if(dolly_vet_plan_pfs_bitmap_copy(s,layout,&check,&plan)) {
                j->kind=DOLLY_VET_JOURNAL_PFS_BITMAP;
                j->count=plan.count-1u;
                if(j->count>DOLLY_VET_BITMAP_MAX_PAGES) {
                    dolly_vet_pfs_bitmap_copy_free(&plan);
                    goto reject;
                }
                j->root=plan.patches[j->count];
                memcpy(j->page,plan.patches,j->count*sizeof(*j->page));
                dolly_vet_pfs_bitmap_copy_free(&plan);
            } else {
                if(guard.stopped || !dolly_vet_plan_pfs_index_sequence_copy(s,layout,&check,&j->root))
                    goto reject;
                j->kind=DOLLY_VET_JOURNAL_PFS_INDEX_SEQUENCE;
            }
        }
    } else {
        DollyVetSfsBitmapCopyPlan plan={0};
        if(dolly_vet_plan_sfs_bitmap_copy(s,layout,&check,&plan)) {
            j->kind=DOLLY_VET_JOURNAL_SFS_BITMAP;
            j->count=plan.count-1u;
            if(j->count>DOLLY_VET_BITMAP_MAX_PAGES) {
                dolly_vet_sfs_bitmap_copy_free(&plan);
                goto reject;
            }
            j->root=plan.patches[j->count];
            memcpy(j->page,plan.patches,j->count*sizeof(*j->page));
            dolly_vet_sfs_bitmap_copy_free(&plan);
        } else {
            j->kind=DOLLY_VET_JOURNAL_SFS_ROOT;
            if(guard.stopped)goto reject;
            if(!dolly_vet_plan_sfs_root_copy(s,layout,&check,&j->root)) {
                if(guard.stopped)goto reject;
                DollyVetRootChecksumPlan *pair=malloc(2u*sizeof(*pair));
                const int ok=pair && dolly_vet_plan_sfs_double_checksum_copy(s,layout,&check,pair);
                if(ok) {
                    j->kind=DOLLY_VET_JOURNAL_SFS_DOUBLE_CHECKSUM;
                    j->count=1u;
                    /* Backup first, primary last; rollback reverses this order. */
                    j->page[0]=pair[1];j->root=pair[0];
                }
                free(pair);
                if(!ok)goto reject;
            }
        }
    }
    if(valid_bitmap_journal(j) && poll(&v))return 1;
reject:
    memset(j,0,sizeof(*j));
    return 0;
}

int dolly_unformat_ffs_journal_plan(DollyBlockSource *s,const DollyVetLayout *layout,
    DollyBlockSource *ref,const DollyVetLayout *ref_layout,const DollyVetHooks *hooks,
    const char *endpoint,uint32_t map_crc,DollyVetBitmapJournal *j) {
    if(!j)return 0;
    memset(j,0,sizeof(*j));
    const uint64_t size=dolly_block_size(s);
    if(!s || !layout || !ref || !ref_layout || !endpoint || !*endpoint ||
       strlen(endpoint)>=sizeof(j->endpoint) || size>UINT32_MAX || size%512u ||
       layout->dos_type<DOS0 || layout->dos_type>DOS0+7u)return 0;
    Vet v={.source=s,.hooks=hooks};
    if(!prepare_image(&v,pick_repair_layout,(void *)layout) ||
       !same_repair_layout(&v.layout,layout))return 0;
    DollyUnformatFfsPlan *p=malloc(sizeof(*p));
    if(!p)return 0;
    const int ready=dolly_unformat_ffs_plan(s,layout,ref,ref_layout,hooks,p)==DOLLY_UNFORMAT_FFS_READY;
    if(ready) {
        j->disk_bytes=(uint32_t)size;j->layout=*layout;j->map_crc=map_crc;
        strcpy(j->endpoint,endpoint);
        j->kind=DOLLY_VET_JOURNAL_FFS_UNFORMAT;j->count=p->count-1u;
        j->root=p->patches[j->count];
        memcpy(j->page,p->patches,j->count*sizeof(*j->page));
    }
    free(p);
    if(ready && valid_bitmap_journal(j))return 1;
    memset(j,0,sizeof(*j));
    return 0;
}

size_t dolly_vet_bitmap_journal_size(const DollyVetBitmapJournal *j) {
    return valid_bitmap_journal(j)?
        1024u+1536u*j->count+(explicit_journal_root((uint32_t)j->kind)?512u:0u):0;
}

int dolly_vet_bitmap_journal_encode(const DollyVetBitmapJournal *j,void *data,size_t bytes) {
    if(!data || !bytes || bytes!=dolly_vet_bitmap_journal_size(j))return 0;
    unsigned char *p=data;
    memset(p,0,bytes);
    const int special=explicit_journal_root((uint32_t)j->kind);
    memcpy(p,special?"DVM3":j->kind==DOLLY_VET_JOURNAL_BITMAP?"DVM1":"DVM2",4u);
    if(j->kind!=DOLLY_VET_JOURNAL_BITMAP)journal_put(p,11,(uint32_t)j->kind);
    journal_put(p,1,j->disk_bytes);journal_put(p,2,j->disk_crc);journal_put(p,3,j->map_crc);
    journal_put(p,4,(uint32_t)j->layout.start);journal_put(p,5,(uint32_t)j->layout.length);
    journal_put(p,6,j->layout.reserved);journal_put(p,7,j->layout.dos_type);
    journal_put(p,8,(uint32_t)j->root.offset);journal_put(p,10,j->count);
    memcpy(p+44u+(j->kind!=DOLLY_VET_JOURNAL_BITMAP?4u:0u),j->endpoint,strlen(j->endpoint)+1u);
    memcpy(p+512u,j->root.before,512u);
    if(special)memcpy(p+1024u,j->root.after,512u);
    for(unsigned i=0;i<j->count;++i) {
        unsigned char *row=p+1024u+(special?512u:0u)+1536u*i;
        journal_put(row,0,(uint32_t)j->page[i].offset);
        memcpy(row+512u,j->page[i].before,512u);memcpy(row+1024u,j->page[i].after,512u);
    }
    DollyChecksum crc;
    dolly_checksum_init(&crc);
    if(dolly_checksum_update(&crc,p,bytes))return 0;
    journal_put(p,9,dolly_checksum_final(&crc));
    return 1;
}

int dolly_vet_bitmap_journal_decode(const void *data,size_t bytes,DollyVetBitmapJournal *j) {
    if(!data || !j || bytes<DOLLY_VET_BITMAP_JOURNAL_MIN ||
       bytes>DOLLY_VET_BITMAP_JOURNAL_MAX)return 0;
    const unsigned char *p=data;
    const uint32_t count=word(p,10u),kind=word(p,11u);
    const int legacy=!memcmp(p,"DVM1",4u);
    const int metadata=!memcmp(p,"DVM2",4u);
    const int special=!memcmp(p,"DVM3",4u);
    if((!legacy && !metadata && !special) || (metadata && kind!=DOLLY_VET_JOURNAL_CACHE &&
        kind!=DOLLY_VET_JOURNAL_COMMENT) || (special && !explicit_journal_root(kind)) ||
       count>DOLLY_VET_BITMAP_MAX_PAGES ||
       bytes!=1024u+1536u*count+(special?512u:0u))return 0;
    DollyChecksum crc;
    const unsigned char zero[4]={0};
    dolly_checksum_init(&crc);
    if(dolly_checksum_update(&crc,p,36u) || dolly_checksum_update(&crc,zero,4u) ||
       dolly_checksum_update(&crc,p+40u,bytes-40u) || dolly_checksum_final(&crc)!=word(p,9u))
        return 0;
    memset(j,0,sizeof(*j));
    j->disk_bytes=word(p,1);j->disk_crc=word(p,2);j->map_crc=word(p,3);
    j->layout=(DollyVetLayout){word(p,4),word(p,5),512u,word(p,6),word(p,7)};
    j->root.offset=word(p,8);j->count=count;
    j->kind=legacy?DOLLY_VET_JOURNAL_BITMAP:(DollyVetJournalKind)kind;
    memcpy(j->endpoint,p+44u+(legacy?0u:4u),sizeof(j->endpoint));
    memcpy(j->root.before,p+512u,512u);
    if(special)memcpy(j->root.after,p+1024u,512u);
    else bitmap_root_version(j,j->root.after,UINT32_MAX);
    for(unsigned i=0;i<count;++i) {
        const unsigned char *row=p+1024u+(special?512u:0u)+1536u*i;
        j->page[i].offset=word(row,0);
        memcpy(j->page[i].before,row+512u,512u);memcpy(j->page[i].after,row+1024u,512u);
    }
    return valid_bitmap_journal(j);
}

static int bitmap_normalize(const DollyVetRootChecksumPlan *p,unsigned char *buf,
                       uint64_t off,size_t n,int undo,const unsigned char *alternate) {
    if(p->offset<off || p->offset>=off+n)return 1;
    unsigned char *live=buf+(size_t)(p->offset-off);
    if(!memcmp(live,p->before,512u))return 1;
    if(!undo || (memcmp(live,p->after,512u) && (!alternate || memcmp(live,alternate,512u))))return 0;
    memcpy(live,p->before,512u);
    return 1;
}

int dolly_vet_bitmap_disk_crc(DollyBlockSource *s,const DollyVetBitmapJournal *j,int undo,
                              int (*poll)(void *,uint64_t),void *ctx,uint32_t *hash) {
    uint64_t root;
    if(!hash || !valid_bitmap_journal(j) || dolly_block_size(s)!=j->disk_bytes)return 0;
    const int special=special_journal_kind((uint32_t)j->kind);
    if(!special && (!dolly_vet_root_sector_offset(s,&j->layout,&root) ||
                    root!=j->root.offset))return 0;
    const size_t batch=16384u;
    unsigned char *buf=malloc(batch);
    if(!buf)return 0;
    unsigned char dirty[512];
    if(!special)bitmap_root_version(j,dirty,0);
    int ok=0;
    DollyChecksum crc;
    dolly_checksum_init(&crc);
    for(uint64_t off=0;off<j->disk_bytes;) {
        const size_t n=j->disk_bytes-off<batch?(size_t)(j->disk_bytes-off):batch;
        if((poll && !poll(ctx,off)) || dolly_block_read(s,off,buf,n).status!=DOLLY_BLOCK_OK ||
           !bitmap_normalize(&j->root,buf,off,n,undo,special?NULL:dirty))goto done;
        for(unsigned i=0;i<j->count;++i)
            if(!bitmap_normalize(&j->page[i],buf,off,n,undo,NULL))goto done;
        if(dolly_checksum_update(&crc,buf,n))goto done;
        off+=n;
    }
    if(poll && !poll(ctx,j->disk_bytes))goto done;
    *hash=dolly_checksum_final(&crc);
    ok=1;
done:
    free(buf);
    return ok;
}

static int bitmap_verified_write(const DollyVetSectorIO *io,uint64_t off,
                                    const unsigned char *p) {
    unsigned char actual[512];
    return io->idle(io->context) && io->write(io->context,off,p,512u) &&
           io->idle(io->context) && io->flush(io->context) &&
           io->read(io->context,off,actual,512u) && !memcmp(actual,p,512u) &&
           io->idle(io->context);
}

typedef struct VerifyMetadataContext {
    int (*poll)(void *,uint64_t);
    void *context;
} VerifyMetadataContext;

static int verify_metadata_poll(void *raw,DollyVetStage stage,uint64_t bytes) {
    VerifyMetadataContext *v=raw;
    (void)stage;
    return !v->poll || v->poll(v->context,bytes);
}

static int verify_repair_plan(DollyBlockSource *s,const DollyVetBitmapJournal *j,
                                int (*poll)(void *,uint64_t),void *context) {
    DollyVetRepairOverlay source={.source=s,.patches=j->page,.count=j->count,
                                  .extra=&j->root,.preimage=1};
    DollyBlockSource *before=NULL;
    if(dolly_block_open_backend(j->disk_bytes,repair_overlay_read,leave_open,&source,
       &before)!=DOLLY_BLOCK_OK)return 0;
    DollyVetBitmapJournal *again=malloc(sizeof(*again));
    VerifyMetadataContext vc={poll,context};
    const DollyVetHooks hooks={&vc,verify_metadata_poll,NULL};
    int ok=0;
    if(again) {
        if(j->kind==DOLLY_VET_JOURNAL_BITMAP || j->kind==DOLLY_VET_JOURNAL_OFS_BITMAP) {
            DollyVetBitmapPlan bitmap={0};
            ok=dolly_vet_bitmap_plan(before,&j->layout,&hooks,&bitmap) &&
                dolly_vet_bitmap_journal_build(before,&j->layout,&bitmap,
                                               j->endpoint,j->map_crc,again);
            dolly_vet_bitmap_plan_free(&bitmap);
        } else if(special_journal_kind((uint32_t)j->kind))
            ok=dolly_vet_special_journal_plan(before,&j->layout,&hooks,
                                             j->endpoint,j->map_crc,again);
        else ok=dolly_vet_metadata_journal_plan(before,&j->layout,&hooks,
                                               j->endpoint,j->map_crc,again,NULL);
        ok=ok && again->kind==j->kind && again->count==j->count &&
           again->root.offset==j->root.offset &&
           !memcmp(again->root.before,j->root.before,512u) &&
           !memcmp(again->root.after,j->root.after,512u);
    }
    for(unsigned i=0;ok && i<j->count;++i)
        ok=again->page[i].offset==j->page[i].offset &&
           !memcmp(again->page[i].before,j->page[i].before,512u) &&
           !memcmp(again->page[i].after,j->page[i].after,512u);
    free(again);dolly_block_close(before);
    return ok;
}

/* No on-disk dirty marker exists for these narrow repairs. With the
 * entire unit kept offline, apply exactly the reviewed pages in plan
 * order; roll them back in reverse. Only exact before/after mixtures
 * are recoverable with the journal. Torn or unknown sectors are refused. */
static DollyVetSectorResult special_write(const DollyVetBitmapJournal *j,
                                          const DollyVetSectorIO *io,int undo) {
    unsigned char actual[512];
    int changed=0;
    for(unsigned i=0;i<=j->count;++i) {
        const DollyVetRootChecksumPlan *p=i==j->count?&j->root:&j->page[i];
        if(!io->read(io->context,p->offset,actual,512u) ||
           (memcmp(actual,p->before,512u) && (!undo || memcmp(actual,p->after,512u))))
            return DOLLY_VET_SECTOR_REFUSED;
    }
    for(unsigned i=0;i<=j->count;++i) {
        const unsigned k=undo?j->count-i:i;
        const DollyVetRootChecksumPlan *p=k==j->count?&j->root:&j->page[k];
        const unsigned char *target=undo?p->before:p->after;
        if(!io->read(io->context,p->offset,actual,512u))goto lost;
        if(!memcmp(actual,target,512u)) {
            if(undo)continue;
            goto lost; /* Forward always starts from the exact preimage. */
        }
        if(memcmp(actual,undo?p->after:p->before,512u))goto lost;
        if(!bitmap_verified_write(io,p->offset,target))return DOLLY_VET_SECTOR_UNCERTAIN;
        changed=1;
    }
    for(unsigned i=0;i<=j->count;++i) {
        const DollyVetRootChecksumPlan *p=i==j->count?&j->root:&j->page[i];
        if(!io->read(io->context,p->offset,actual,512u) ||
           memcmp(actual,undo?p->before:p->after,512u))goto lost;
    }
    return io->idle(io->context)?DOLLY_VET_SECTOR_VERIFIED:
           changed?DOLLY_VET_SECTOR_UNCERTAIN:DOLLY_VET_SECTOR_REFUSED;
lost:
    return changed?DOLLY_VET_SECTOR_UNCERTAIN:DOLLY_VET_SECTOR_REFUSED;
}

DollyVetSectorResult dolly_unformat_ffs_disk_write(DollyBlockSource *s,
    DollyBlockSource *ref,const DollyVetLayout *ref_layout,const DollyVetBitmapJournal *j,
    const DollyVetSectorIO *io,int backup_verified,int undo,
    int (*poll)(void *,uint64_t),void *ctx) {
    uint32_t crc;
    if(!j || j->kind!=DOLLY_VET_JOURNAL_FFS_UNFORMAT || !ref || ref==s || !ref_layout ||
       !backup_verified || !io || !io->idle || !io->flush || !io->read || !io->write ||
       !io->idle(io->context) || !io->flush(io->context) ||
       !dolly_vet_bitmap_disk_crc(s,j,undo,poll,ctx,&crc) || crc!=j->disk_crc)
        return DOLLY_VET_SECTOR_REFUSED;
    DollyVetRepairOverlay overlay={.source=s,.patches=j->page,.count=j->count,
                                  .extra=&j->root,.preimage=1};
    DollyBlockSource *before=NULL;
    if(dolly_block_open_backend(j->disk_bytes,repair_overlay_read,leave_open,&overlay,
                               &before)!=DOLLY_BLOCK_OK)return DOLLY_VET_SECTOR_REFUSED;
    DollyVetBitmapJournal *again=malloc(sizeof(*again));
    VerifyMetadataContext vc={poll,ctx};
    const DollyVetHooks hooks={&vc,verify_metadata_poll,NULL};
    int ok=again && dolly_unformat_ffs_journal_plan(before,&j->layout,ref,ref_layout,&hooks,
         j->endpoint,j->map_crc,again) && again->count==j->count &&
         again->root.offset==j->root.offset &&
         !memcmp(again->root.before,j->root.before,512u) &&
         !memcmp(again->root.after,j->root.after,512u);
    for(unsigned i=0;ok && i<j->count;++i)
        ok=again->page[i].offset==j->page[i].offset &&
           !memcmp(again->page[i].before,j->page[i].before,512u) &&
           !memcmp(again->page[i].after,j->page[i].after,512u);
    free(again);dolly_block_close(before);
    if(!ok || !io->idle(io->context) ||
       !dolly_vet_bitmap_disk_crc(s,j,undo,poll,ctx,&crc) || crc!=j->disk_crc ||
       !io->idle(io->context))return DOLLY_VET_SECTOR_REFUSED;
    return special_write(j,io,undo);
}

DollyVetSectorResult dolly_vet_bitmap_disk_write(DollyBlockSource *s,
    const DollyVetBitmapJournal *j,const DollyVetSectorIO *io,int backup_verified,int undo,
    int (*poll)(void *,uint64_t),void *ctx) {
    uint32_t crc;
    if(!j || j->kind==DOLLY_VET_JOURNAL_FFS_UNFORMAT || !backup_verified ||
       !io || !io->idle || !io->flush || !io->read || !io->write ||
       !io->idle(io->context) || !io->flush(io->context) ||
       !dolly_vet_bitmap_disk_crc(s,j,undo,poll,ctx,&crc) || crc!=j->disk_crc ||
       (j->kind!=DOLLY_VET_JOURNAL_BITMAP && !verify_repair_plan(s,j,poll,ctx)) ||
       !io->idle(io->context))return DOLLY_VET_SECTOR_REFUSED;
    if(special_journal_kind((uint32_t)j->kind))return special_write(j,io,undo);
    unsigned char actual[512],dirty[512];
    bitmap_root_version(j,dirty,0);
    const unsigned char *final=undo?j->root.before:j->root.after;
    int changed=0,needs_pages=0;
    if(!io->read(io->context,j->root.offset,actual,512u) ||
       (memcmp(actual,j->root.before,512u) &&
        (!undo || (memcmp(actual,j->root.after,512u) && memcmp(actual,dirty,512u)))))
        return DOLLY_VET_SECTOR_REFUSED;
    int is_dirty=!memcmp(actual,dirty,512u);
    for(unsigned i=0;i<j->count;++i) {
        const DollyVetRootChecksumPlan *p=&j->page[i];
        if(!io->read(io->context,p->offset,actual,512u) ||
           (memcmp(actual,p->before,512u) && (!undo || memcmp(actual,p->after,512u))))
            return DOLLY_VET_SECTOR_REFUSED;
        if(memcmp(actual,undo?p->before:p->after,512u))needs_pages=1;
    }
    if(needs_pages && !is_dirty) {
        if(!bitmap_verified_write(io,j->root.offset,dirty))return DOLLY_VET_SECTOR_UNCERTAIN;
        changed=1;
    }
    for(unsigned i=0;i<j->count && needs_pages;++i) {
        const DollyVetRootChecksumPlan *p=&j->page[i];
        const unsigned char *target=undo?p->before:p->after;
        if(!io->read(io->context,p->offset,actual,512u))goto lost;
        if(!memcmp(actual,target,512u))continue;
        if(memcmp(actual,undo?p->after:p->before,512u))goto lost;
        if(!bitmap_verified_write(io,p->offset,target))return DOLLY_VET_SECTOR_UNCERTAIN;
        changed=1;
    }
    if(!io->read(io->context,j->root.offset,actual,512u))goto lost;
    if(!memcmp(actual,final,512u))
        return io->idle(io->context)?DOLLY_VET_SECTOR_VERIFIED:DOLLY_VET_SECTOR_UNCERTAIN;
    if(memcmp(actual,dirty,512u) && (!undo || memcmp(actual,j->root.after,512u)))goto lost;
    return bitmap_verified_write(io,j->root.offset,final)?
           DOLLY_VET_SECTOR_VERIFIED:DOLLY_VET_SECTOR_UNCERTAIN;
lost:
    return changed?DOLLY_VET_SECTOR_UNCERTAIN:DOLLY_VET_SECTOR_REFUSED;
}

int dolly_vet_repair_can_omit_file(const DollyVetBitmapJournal *j) {
    return valid_bitmap_journal(j) && j->kind!=DOLLY_VET_JOURNAL_FFS_UNFORMAT &&
           (!j->count || (!special_journal_kind((uint32_t)j->kind) &&
                          j->count==1u && !memcmp(j->root.before,j->root.after,512u)));
}

DollyVetSectorResult dolly_vet_repair_session_write(DollyBlockSource *s,
    const DollyVetBitmapJournal *j,const DollyVetSectorIO *io,int undo,
    int (*poll)(void *,uint64_t),void *ctx) {
    uint32_t crc;
    unsigned char actual[512];
    if(!dolly_vet_repair_can_omit_file(j) || !io || !io->idle || !io->flush ||
       !io->read || !io->write || !io->idle(io->context) || !io->flush(io->context) ||
       !dolly_vet_bitmap_disk_crc(s,j,undo,poll,ctx,&crc) || crc!=j->disk_crc ||
       !verify_repair_plan(s,j,poll,ctx) || !io->idle(io->context))return DOLLY_VET_SECTOR_REFUSED;
    if(special_journal_kind((uint32_t)j->kind))return special_write(j,io,undo);
    if(j->count && (!io->read(io->context,j->root.offset,actual,512u) ||
       memcmp(actual,j->root.before,512u)))return DOLLY_VET_SECTOR_REFUSED;
    const DollyVetRootChecksumPlan *p=j->count?j->page:&j->root;
    if(!io->read(io->context,p->offset,actual,512u))return DOLLY_VET_SECTOR_REFUSED;
    const unsigned char *target=undo?p->before:p->after;
    if(!memcmp(actual,target,512u))
        return io->idle(io->context)?DOLLY_VET_SECTOR_VERIFIED:DOLLY_VET_SECTOR_REFUSED;
    if(memcmp(actual,undo?p->after:p->before,512u))return DOLLY_VET_SECTOR_REFUSED;
    return bitmap_verified_write(io,p->offset,target)?
           DOLLY_VET_SECTOR_VERIFIED:DOLLY_VET_SECTOR_UNCERTAIN;
}

DollyVetReport dolly_vet_image(DollyBlockSource *s,const DollyVetHooks *hooks) {
    return dolly_vet_image_pick(s,hooks,NULL,NULL);
}

/* Undelete shares this exact reader/auditor with Disk Vet, without importing
 * the auditor code or the private Vet layout into the segment. */
static void undelete_audit_begin(DollyBlockSource *source,const DollyVetLayout *layout,
    const DollyVetHooks *hooks,DollyVetPick pick,void *context,DollyUndeleteAudit *out) {
    *out=(DollyUndeleteAudit){.current={.outcome=DOLLY_VET_INCOMPLETE}};
    Vet *v=calloc(1,sizeof(*v));
    if(!v) {
        if(hooks && hooks->line)
            hooks->line(hooks->context,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,
                        "Insufficient memory for the read-only audit.");
        return;
    }
    v->source=source;v->hooks=hooks;v->history_mode=1;
    if(layout) {
        v->layout=*layout;
        dolly_vet_ffs_audit(v);
    } else if(prepare_image(v,pick,context))dolly_vet_ffs_audit(v);
    (void)poll(v);
    v->report.outcome=audit_outcome(v);
    *out=(DollyUndeleteAudit){v,v->report,v->layout,v->root,v->current_metadata,v->claimed,v->buf};
    if(v->report.outcome==DOLLY_VET_CHECKED && v->report.reached_end && v->current_metadata)
        v->stage=DOLLY_VET_HISTORY;
}

static int undelete_audit_poll(void *context) { return poll(context); }
static DollyVetOutcome undelete_audit_status(const void *context) { return audit_outcome(context); }

static int undelete_audit_read(void *context,uint64_t offset,void *buf,size_t n,uint32_t block) {
    Vet *v=context;
    /* The only permitted reads after the initial audit are inside the
     * verified filesystem extent, not the surrounding RDB device. */
    if(v->stage!=DOLLY_VET_HISTORY || offset<v->layout.start ||
       offset-v->layout.start>v->layout.length || n>v->layout.length-(offset-v->layout.start)) {
        emit(v,DOLLY_VET_LIMIT,block,"Undelete read exceeds the audited volume.");
        return 0;
    }
    return read_at(v,offset,buf,n,block);
}

static int undelete_audit_block_free(void *context,uint32_t block,int *is_free) {
    Vet *v=context;
    if(v->stage!=DOLLY_VET_HISTORY || block<v->layout.reserved ||
       block>=v->report.blocks)return 0;
    const uint32_t bit=block-v->layout.reserved;
    const uint32_t page=bit/4064u,index=bit%4064u;
    if(!load_page(v,page))return 0;
    *is_free=(word(v->bitmap,1u+index/32u)&(UINT32_C(1)<<(index&31u)))!=0u;
    return 1;
}

static void undelete_audit_line(void *context,DollyVetLevel level,uint32_t block,const char *line) {
    emit(context,level,block,line);
}

static void undelete_audit_finish(void *context,DollyVetReport *out) {
    Vet *v=context;
    *out=finish(v);
    free(v);
}

const DollyUndeleteAuditServices dolly_vet_undelete_audit_services={
    sizeof(DollyUndeleteAuditServices),undelete_audit_begin,undelete_audit_poll,
    undelete_audit_status,undelete_audit_read,undelete_audit_block_free,undelete_audit_line,
    undelete_audit_finish
};

typedef struct UndeleteNode {
    struct UndeleteNode *next,*child;
    DollyVetUndeleteRow row;
} UndeleteNode;

struct DollyVetUndeleteTree {
    UndeleteNode *root;
    const DollyVetUndeleteRow **rows;
    unsigned total,unknown_count,files;
    int sealed;
};

DollyVetUndeleteTree *dolly_vet_undelete_tree_open(void) {
    return calloc(1,sizeof(DollyVetUndeleteTree));
}

static void undelete_free_nodes(UndeleteNode *node) {
    while(node) {
        UndeleteNode *next=node->next;
        undelete_free_nodes(node->child);
        free(node);
        node=next;
    }
}

int dolly_vet_undelete_tree_add(DollyVetUndeleteTree *t,const DollyVetHistoryCandidate *c) {
    if(!t || !c || t->sealed || t->files>=10000u || c->path.depth>DOLLY_VET_HISTORY_DEPTH_MAX)return 0;
    UndeleteNode **link=&t->root,**created=NULL;
    const DollyVetUndeleteRow *parent=NULL;
    const unsigned unknown=c->path.unresolved?1u:0u,n=unknown+c->path.depth;
    const unsigned saved_total=t->total,saved_unknown=t->unknown_count;
    for(unsigned depth=0;depth<=n;++depth) {
        const DollyVetUndeleteKind kind=depth==n?DOLLY_VET_UNDELETE_FILE:
            unknown && !depth?DOLLY_VET_UNDELETE_UNKNOWN:DOLLY_VET_UNDELETE_DIRECTORY;
        const DollyVetHistoryDirectory *dir=kind==DOLLY_VET_UNDELETE_DIRECTORY?
            &c->path.dir[depth-unknown]:NULL;
        const uint32_t block=dir?dir->block:kind==DOLLY_VET_UNDELETE_FILE?c->header:c->path.unknown_block;
        while(*link && ((*link)->row.block!=block || (*link)->row.kind!=kind))link=&(*link)->next;
        if(!*link) {
            UndeleteNode *node=calloc(1,sizeof(*node));
            if(!node)goto fail;
            if(!created)created=link;
            *link=node;++t->total;
            node->row.kind=kind;node->row.depth=depth;node->row.block=block;node->row.parent=parent;
            if(kind==DOLLY_VET_UNDELETE_UNKNOWN) {
                if(t->unknown_count>=10000u)goto fail;
                snprintf(node->row.name,sizeof(node->row.name),"unknowndir-%04u",t->unknown_count++);
            } else {
                const char *name=dir?dir->name:c->name;
                memcpy(node->row.name,name,sizeof(node->row.name)-1u);
                if(kind==DOLLY_VET_UNDELETE_FILE) {
                    node->row.size=c->size;node->row.stamp=c->stamp;
                    node->row.recoverable=dolly_vet_history_exportable(c) ||
                        (c->header && !c->size && !c->data_blocks && c->path.depth && !c->path.unresolved);
                    ++t->files;
                }
            }
        }
        parent=&(*link)->row;link=&(*link)->child;
    }
    return 1;
fail:
    if(created){undelete_free_nodes(*created);*created=NULL;}
    t->total=saved_total;t->unknown_count=saved_unknown;
    return 0;
}

static void undelete_preorder(UndeleteNode *node,const DollyVetUndeleteRow **rows,unsigned *pos) {
    for(;node;node=node->next) {
        node->row.index=*pos;
        rows[(*pos)++]=&node->row;
        undelete_preorder(node->child,rows,pos);
    }
}

int dolly_vet_undelete_tree_seal(DollyVetUndeleteTree *t) {
    if(!t)return 0;
    if(t->sealed)return 1;
    if(t->total) {
        t->rows=calloc(t->total,sizeof(*t->rows));
        if(!t->rows)return 0;
        unsigned pos=0;
        undelete_preorder(t->root,t->rows,&pos);
    }
    t->sealed=1;
    return 1;
}

unsigned dolly_vet_undelete_tree_rows(const DollyVetUndeleteTree *t) {
    return t && t->sealed?t->total:0u;
}

const DollyVetUndeleteRow *dolly_vet_undelete_tree_row(const DollyVetUndeleteTree *t,unsigned i) {
    return i<dolly_vet_undelete_tree_rows(t)?t->rows[i]:NULL;
}

void dolly_vet_undelete_tree_close(DollyVetUndeleteTree *t) {
    if(t){undelete_free_nodes(t->root);free(t->rows);free(t);}
}
