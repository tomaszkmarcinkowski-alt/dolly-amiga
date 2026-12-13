#include "dolly_hfs_audit.h"
#include "dolly_apple_media.h"
#include <stdlib.h>
#include <string.h>

enum { SECTOR=512, FREE_FIELD=34, MDB_BYTES=162 };

typedef struct HfsRepairView {
    DollyBlockSource *source;
    uint64_t offsets[2];
    unsigned char before[2][SECTOR];
    unsigned char free_bytes[2];
    int signature_only;
} HfsRepairView;

static uint16_t get16(const unsigned char *p) {
    return (uint16_t)((uint16_t)p[0]<<8 | p[1]);
}

static DollyBlockReadResult repaired_read(void *context,uint64_t offset,void *buffer,size_t bytes) {
    HfsRepairView *v=context;
    DollyBlockReadResult r=dolly_block_read(v->source,offset,buffer,bytes);
    if(r.status!=DOLLY_BLOCK_OK)return r;
    for(unsigned i=0;i<2;++i) {
        const uint64_t start=v->offsets[i];
        const uint64_t lo=offset>start?offset:start;
        const uint64_t hi=offset+bytes<start+SECTOR?offset+bytes:start+SECTOR;
        if(lo>=hi)continue;
        if(memcmp((unsigned char *)buffer+(size_t)(lo-offset),
                  v->before[i]+(size_t)(lo-start),(size_t)(hi-lo)))
            return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
        for(unsigned j=0;j<2;++j) {
            if(v->signature_only && i)break;
            uint64_t at=start+(v->signature_only?0:FREE_FIELD)+j;
            if(at>=lo && at<hi)
                ((unsigned char *)buffer)[(size_t)(at-offset)]=v->signature_only?
                    v->before[1][j]:v->free_bytes[j];
        }
    }
    return r;
}

const char *dolly_hfs_open_mdb_repair(DollyBlockSource *source,int allow_signature,
                                     DollyHfsFreeCountRepair *plan,DollyBlockSource **view) {
    if(!view || !plan)return "Missing HFS repair result.";
    *view=NULL;
    *plan=(DollyHfsFreeCountRepair){.audit_status=DOLLY_HFS_AUDIT_INVALID_SPAN};
    const uint64_t length=dolly_block_size(source);
    if(length<6u*SECTOR || length%SECTOR || length>INT32_MAX)
        return "Select a complete flat HFS Standard image smaller than 2 GiB.";
    HfsRepairView *v=calloc(1,sizeof(*v));
    if(!v)return "Not enough memory to plan HFS repair.";
    v->source=source;
    v->offsets[0]=2u*SECTOR;
    v->offsets[1]=length-2u*SECTOR;
    plan->audit_status=DOLLY_HFS_AUDIT_READ_ERROR;
    const char *why="Could not read both HFS Master Directory Blocks.";
    for(unsigned i=0;i<2;++i)
        if(dolly_block_read(source,v->offsets[i],v->before[i],SECTOR).status!=DOLLY_BLOCK_OK)goto fail;
    const unsigned char *primary=v->before[0],*alternate=v->before[1];
    plan->previous_alternate=get16(alternate+FREE_FIELD);
    const DollyAppleMedia media=dolly_apple_media_probe(source,0,length);
    why="Select a flat HFS Standard image, not a disk with a partition map or HFS Plus.";
    if(media!=DOLLY_APPLE_HFS) {
        if(!allow_signature || media!=DOLLY_APPLE_UNKNOWN ||
           !dolly_apple_hfs_mdb_signature_candidate(source) ||
           get16(primary)==0x4244u || get16(primary)==0x482bu || get16(primary)==0x4858u ||
           get16(alternate)!=0x4244u || get16(alternate+124)==0x482bu ||
           get16(alternate+124)==0x4858u || memcmp(primary+2,alternate+2,MDB_BYTES-2)) {
            plan->audit_status=DOLLY_HFS_AUDIT_NOT_STANDARD;
            goto fail;
        }
        v->signature_only=1;
        plan->audit_status=DOLLY_HFS_AUDIT_ISSUES;
        plan->audit.issues=DOLLY_HFS_BAD_PRIMARY;
        why="Cannot construct the read-only HFS repair preview.";
        if(dolly_block_open_backend(length,repaired_read,free,v,view)!=DOLLY_BLOCK_OK)goto fail;
        why="Cannot restore the HFS signature: catalog, extents or bitmap do not verify.";
        DollyHfsAudit after;
        if(dolly_apple_media_probe(*view,0,length)!=DOLLY_APPLE_HFS ||
           dolly_hfs_audit_ownership(*view,0,length,&after)!=DOLLY_HFS_AUDIT_OK ||
           !after.ownership_scanned || after.free_blocks!=plan->previous_alternate) {
            dolly_block_close(*view);
            *view=NULL;
            return why;
        }
        plan->audit=after;
        plan->audit.issues=DOLLY_HFS_BAD_PRIMARY;
        return NULL;
    }
    const DollyHfsAuditStatus status=plan->audit_status=
        dolly_hfs_audit_ownership(source,0,length,&plan->audit);
    const uint32_t free_blocks=plan->audit.free_blocks;
    if(status==DOLLY_HFS_AUDIT_OK) {
        if(plan->previous_alternate==free_blocks) {
            why="No incorrect HFS free-block count was found.";
            goto fail;
        }
        /* The general ownership audit compares the primary MDB. Report
         * a backup-only discrepancy in this more restrictive repair path. */
        plan->audit_status=DOLLY_HFS_AUDIT_ISSUES;
        plan->audit.issues|=DOLLY_HFS_FREE_COUNT_DIFFERS;
    }
    why="Dolly can only correct an isolated HFS free-block count with verified allocation ownership.";
    if(plan->audit_status!=DOLLY_HFS_AUDIT_ISSUES || !plan->audit.ownership_scanned ||
       plan->audit.issues!=DOLLY_HFS_FREE_COUNT_DIFFERS || free_blocks>UINT16_MAX ||
       get16(primary+FREE_FIELD)!=plan->audit.recorded_free_blocks)
        goto fail;
    /* Do not synchronize old alternate metadata or infer which layout is
     * authoritative. The two defined MDBs may differ only in this field. */
    why="The HFS Master Directory Blocks disagree outside the free-block count.";
    if(memcmp(primary,alternate,FREE_FIELD) ||
       memcmp(primary+FREE_FIELD+2,alternate+FREE_FIELD+2,MDB_BYTES-FREE_FIELD-2))
        goto fail;
    v->free_bytes[0]=(unsigned char)(free_blocks>>8);
    v->free_bytes[1]=(unsigned char)free_blocks;
    why="Cannot construct the read-only HFS repair preview.";
    if(dolly_block_open_backend(length,repaired_read,free,v,view)!=DOLLY_BLOCK_OK)goto fail;
    DollyHfsAudit after;
    unsigned char checked_alternate[2];
    if(dolly_hfs_audit_ownership(*view,0,length,&after)!=DOLLY_HFS_AUDIT_OK ||
       !after.ownership_scanned || after.free_blocks!=free_blocks ||
       after.allocated_blocks!=plan->audit.allocated_blocks ||
       after.catalog_files!=plan->audit.catalog_files ||
       after.data_blocks!=plan->audit.data_blocks ||
       after.resource_blocks!=plan->audit.resource_blocks ||
       after.overflow_records_matched!=plan->audit.overflow_records_matched ||
       dolly_block_read(*view,v->offsets[1]+FREE_FIELD,checked_alternate,sizeof(checked_alternate)).status!=DOLLY_BLOCK_OK ||
       get16(checked_alternate)!=free_blocks) {
        dolly_block_close(*view);
        *view=NULL;
        return "The proposed HFS repair failed its independent allocation check.";
    }
    return NULL;
fail:
    free(v);
    return why;
}
