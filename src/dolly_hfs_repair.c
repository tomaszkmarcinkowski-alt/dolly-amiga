#include "dolly_hfs_audit.h"
#include "dolly_apple_media.h"
#include "dolly_mac_system.h"
#include <stdlib.h>
#include <string.h>

enum { DOLLY_CLASSIC_MDB_BYTES=162 };
typedef enum DollyHfsMdbPair {
    DOLLY_HFS_MDB_NO_REPAIR,
    DOLLY_HFS_MDB_SIGNATURE,
    DOLLY_HFS_MDB_ERASED,
    DOLLY_HFS_MDB_SIGNATURE_WITH_BLESSING
} DollyHfsMdbPair;

enum { SECTOR=512, FREE_FIELD=34, MDB_BYTES=DOLLY_CLASSIC_MDB_BYTES };

typedef struct HfsRepairView {
    DollyBlockSource *source;
    uint64_t offsets[2];
    unsigned char before[2][SECTOR];
    unsigned char free_bytes[2];
    unsigned char blessing[4];
    uint64_t extra_offset; /* Zero unless one non-MDB repair sector is involved. */
    unsigned char extra_before[SECTOR],extra_after[SECTOR];
    uint64_t thread_header_offset;
    unsigned char *thread_header; /* Both preimage and projection, copy-only. */
    int bless;
    unsigned replace_index,replace_bytes; /* Zero length for counter-only repair. */
} HfsRepairView;

static void close_repair_view(void *context) {
    HfsRepairView *v=context;
    if(v)free(v->thread_header);
    free(v);
}

static uint16_t get16(const unsigned char *p) {
    return (uint16_t)((uint16_t)p[0]<<8 | p[1]);
}

static DollyHfsMdbPair match_mdb_pair(const unsigned char *primary,const unsigned char *alternate) {
    static const unsigned char erased[DOLLY_CLASSIC_MDB_BYTES]={0};
    const uint16_t signature=get16(primary);
    if(signature==0x4244u || signature==0x482bu || signature==0x4858u || signature==0xd2d7u ||
       get16(alternate)!=0x4244u || get16(alternate+124)==0x482bu || get16(alternate+124)==0x4858u)
        return DOLLY_HFS_MDB_NO_REPAIR;
    if(!memcmp(primary,erased,sizeof(erased)))return DOLLY_HFS_MDB_ERASED;
    if(!memcmp(primary+2,alternate+2,DOLLY_CLASSIC_MDB_BYTES-2u))return DOLLY_HFS_MDB_SIGNATURE;
    /* The only permitted surviving disagreement is an explicit Classic
     * blessing in both copies. Never infer a new blessing from the backup. */
    if((get16(primary+92) || get16(primary+94)) &&
       (get16(alternate+92) || get16(alternate+94)) &&
       !memcmp(primary+2,alternate+2,90u) &&
       !memcmp(primary+96,alternate+96,DOLLY_CLASSIC_MDB_BYTES-96u))
        return DOLLY_HFS_MDB_SIGNATURE_WITH_BLESSING;
    return DOLLY_HFS_MDB_NO_REPAIR;
}

int dolly_hfs_mdb_recovery_candidate(DollyBlockSource *source) {
    unsigned char primary[DOLLY_CLASSIC_MDB_BYTES],alternate[DOLLY_CLASSIC_MDB_BYTES];
    const uint64_t bytes=dolly_block_size(source);
    if(bytes<6u*SECTOR || bytes>INT32_MAX ||
       dolly_apple_media_probe(source,0,bytes)!=DOLLY_APPLE_UNKNOWN ||
       dolly_block_read(source,2u*SECTOR,primary,sizeof(primary)).status!=DOLLY_BLOCK_OK ||
       dolly_block_read(source,bytes-2u*SECTOR,alternate,sizeof(alternate)).status!=DOLLY_BLOCK_OK)
        return 0;
    return match_mdb_pair(primary,alternate)!=DOLLY_HFS_MDB_NO_REPAIR;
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
        if(v->extra_offset)continue;
        const unsigned char *patch=v->bless?v->blessing:v->replace_bytes?v->before[1u-i]:v->free_bytes;
        if((v->replace_bytes && i!=v->replace_index) || (v->bless && i))continue;
        uint64_t first=start+(v->bless?92u:v->replace_bytes?0u:FREE_FIELD);
        uint64_t end=first+(v->bless?4u:v->replace_bytes?v->replace_bytes:2u);
        uint64_t from=lo>first?lo:first,to=hi<end?hi:end;
        if(from<to)
            memcpy((unsigned char *)buffer+(size_t)(from-offset),
                   patch+(size_t)(from-first),(size_t)(to-from));
    }
    if(v->extra_offset) {
        const uint64_t start=v->extra_offset;
        const uint64_t lo=offset>start?offset:start;
        const uint64_t hi=offset+bytes<start+SECTOR?offset+bytes:start+SECTOR;
        if(lo<hi) {
            unsigned char *at=(unsigned char *)buffer+(size_t)(lo-offset);
            const size_t within=(size_t)(lo-start),n=(size_t)(hi-lo);
            if(memcmp(at,v->extra_before+within,n))
                return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
            memcpy(at,v->extra_after+within,n);
        }
    }
    if(v->thread_header) {
        const uint64_t start=v->thread_header_offset;
        const uint64_t lo=offset>start?offset:start;
        const uint64_t hi=offset+bytes<start+SECTOR?offset+bytes:start+SECTOR;
        if(lo<hi) {
            unsigned char *at=(unsigned char *)buffer+(size_t)(lo-offset);
            const size_t within=(size_t)(lo-start),n=(size_t)(hi-lo);
            if(memcmp(at,v->thread_header+within,n))
                return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
            memcpy(at,v->thread_header+SECTOR+within,n);
        }
    }
    return r;
}

static int plan_bitmap(HfsRepairView *v,uint64_t length,DollyHfsAudit *out) {
    const unsigned char *primary=v->before[0],*alternate=v->before[1];
    const unsigned allowed=DOLLY_HFS_METADATA_MARKED_FREE|DOLLY_HFS_CLAIMED_BLOCK_FREE|
                           DOLLY_HFS_FREE_COUNT_DIFFERS;
    /* This is not a blind rebuild: never clear a bit. Require the two
     * defined MDBs to match and to independently record the expected
     * final allocation count. Reject dirty or software-locked media. */
    if(memcmp(primary,alternate,MDB_BYTES) || (get16(primary+10)&0x8080u))return 0;
    const unsigned total=get16(primary+18);
    unsigned char *owned=calloc((total+7u)/8u,1);
    if(!owned)return 0;
    unsigned char sector[SECTOR],projected[SECTOR];
    int ok=0;
    if(dolly_hfs_audit_claims(v->source,length,out,owned,(total+7u)/8u)!=DOLLY_HFS_AUDIT_ISSUES ||
       !out->ownership_scanned || !out->claimed_free_blocks || (out->issues&~allowed) ||
       out->claimed_free_blocks>out->free_blocks ||
       out->free_blocks-out->claimed_free_blocks!=get16(primary+FREE_FIELD))goto done;
    uint32_t fixed=0;
    for(unsigned base=0;base<total;base+=4096u) {
        const uint64_t off=((uint64_t)out->bitmap_sector+base/4096u)*SECTOR;
        if(dolly_block_read(v->source,off,sector,SECTOR).status!=DOLLY_BLOCK_OK)goto done;
        memcpy(projected,sector,SECTOR);
        unsigned valid=total-base;
        if(valid>4096u)valid=4096u;
        for(unsigned bit=0;bit<valid;++bit) {
            const unsigned mask=0x80u>>(bit%8u);
            const int expected=(owned[(base+bit)/8u]&mask)!=0;
            const int present=(sector[bit/8u]&mask)!=0;
            if(present && !expected)goto done;
            if(expected && !present){projected[bit/8u]|=(unsigned char)mask;++fixed;}
        }
        if(memcmp(sector,projected,SECTOR)) {
            if(v->extra_offset)goto done;
            v->extra_offset=off;
            memcpy(v->extra_before,sector,SECTOR);
            memcpy(v->extra_after,projected,SECTOR);
        }
    }
    ok=v->extra_offset && fixed==out->claimed_free_blocks;
done:
    free(owned);
    return ok;
}

static void put16(unsigned char *p,unsigned n){p[0]=(unsigned char)(n>>8);p[1]=(unsigned char)n;}
static void put32(unsigned char *p,uint32_t n){put16(p,n>>16);put16(p+2u,n&65535u);}
static uint32_t get32(const unsigned char *p){return (uint32_t)get16(p)<<16|get16(p+2u);}

static int plan_catalog_thread(HfsRepairView *v,const DollyHfsMissingThread *patch) {
    enum { THREAD_RECORD_BYTES=54, MAX_RECORDS=124 };
    if(!patch->header || !patch->leaf || patch->header==patch->leaf ||
       !patch->length || patch->length>31u || patch->cnid<16u ||
       (patch->type!=3u && patch->type!=4u) || patch->leaf_records==UINT32_MAX ||
       dolly_block_read(v->source,patch->leaf,v->extra_before,SECTOR).status!=DOLLY_BLOCK_OK)return 0;
    const unsigned char *p=v->extra_before;
    const unsigned slots=get16(p+10u);
    if(p[8]!=255u || p[9]!=1u || !slots || slots>=MAX_RECORDS ||
       !patch->slot || patch->slot>slots ||
       (patch->slot==slots && (patch->type!=4u || get32(p))))return 0;
    const unsigned end=SECTOR-2u*(slots+2u),old_end=get16(p+510u-2u*slots);
    if(old_end>end || THREAD_RECORD_BYTES>end-old_end)return 0;
    uint16_t offsets[MAX_RECORDS+1u];
    for(unsigned i=0;i<=slots;++i) {
        offsets[i]=get16(p+510u-2u*i);
        if((offsets[i]&1u) || offsets[i]>old_end ||
           (i?offsets[i]<=offsets[i-1u]:offsets[i]!=14u))return 0;
    }
    const unsigned at=offsets[patch->slot];
    const unsigned before=offsets[patch->slot-1u];
    if(at-before<8u || p[before]<6u || get32(p+before+2u)>=patch->cnid ||
       (patch->slot<slots && (offsets[patch->slot+1u]-at<8 || p[at]<6u ||
        get32(p+at+2u)<patch->cnid || (get32(p+at+2u)==patch->cnid && !p[at+6u]))))return 0;
    v->thread_header=malloc(2u*SECTOR);
    if(!v->thread_header)return 0;
    if(dolly_block_read(v->source,patch->header,v->thread_header,SECTOR).status!=DOLLY_BLOCK_OK ||
       v->thread_header[8]!=1u || v->thread_header[9] ||
       get32(v->thread_header+20u)!=patch->leaf_records)return 0;
    memcpy(v->thread_header+SECTOR,v->thread_header,SECTOR);
    put32(v->thread_header+SECTOR+20u,patch->leaf_records+1u);
    v->thread_header_offset=patch->header;
    v->extra_offset=patch->leaf;
    unsigned char *q=v->extra_after;
    memcpy(q,p,SECTOR);
    /* Standalone Amiga hfs.plugin does not import libnix's memmove
     * helper. Copy backwards explicitly across the overlapping span. */
    volatile unsigned char *move=q;
    for(unsigned j=old_end;j>at;--j)move[j-1u+THREAD_RECORD_BYTES]=move[j-1u];
    memset(q+at,0,THREAD_RECORD_BYTES);
    q[at]=6u;
    put32(q+at+2u,patch->cnid);
    q[at+8u]=patch->type;
    put32(q+at+18u,patch->parent);
    q[at+22u]=patch->length;
    memcpy(q+at+23u,patch->name,patch->length);
    put16(q+10u,slots+1u);
    for(unsigned i=0;i<=slots+1u;++i) {
        const unsigned offset=i<=patch->slot?offsets[i]:offsets[i-1u]+THREAD_RECORD_BYTES;
        put16(q+510u-2u*i,offset);
    }
    return 1;
}

static const char *open_mdb_repair(DollyBlockSource *source,int allow_mdb_recovery,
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
        const DollyHfsMdbPair pair=match_mdb_pair(primary,alternate);
        const int missing=pair==DOLLY_HFS_MDB_ERASED;
        const int different_blessing=pair==DOLLY_HFS_MDB_SIGNATURE_WITH_BLESSING;
        const unsigned issue=missing?DOLLY_HFS_ERASED_PRIMARY:
            different_blessing?DOLLY_HFS_SIGNATURE_PRESERVES_BLESSING:DOLLY_HFS_BAD_PRIMARY;
        if(!allow_mdb_recovery || media!=DOLLY_APPLE_UNKNOWN || pair==DOLLY_HFS_MDB_NO_REPAIR) {
            plan->audit_status=DOLLY_HFS_AUDIT_NOT_STANDARD;
            goto fail;
        }
        v->replace_bytes=missing?MDB_BYTES:2u;
        plan->audit_status=DOLLY_HFS_AUDIT_ISSUES;
        plan->audit.issues=issue;
        why="Cannot construct the read-only HFS repair preview.";
        if(dolly_block_open_backend(length,repaired_read,close_repair_view,v,view)!=DOLLY_BLOCK_OK)goto fail;
        why=missing?"Cannot restore the erased HFS MDB: the backup does not match the catalog, extents or bitmap.":
                    "Cannot restore the HFS signature: catalog, extents or bitmap do not verify.";
        DollyHfsAudit after;
        if(dolly_apple_media_probe(*view,0,length)!=DOLLY_APPLE_HFS ||
           ((missing || different_blessing)?dolly_hfs_audit_mdb_candidate(*view,length,&after):
                    dolly_hfs_audit_ownership(*view,0,length,&after))!=DOLLY_HFS_AUDIT_OK ||
           !after.ownership_scanned || after.free_blocks!=plan->previous_alternate) {
            dolly_block_close(*view);
            *view=NULL;
            return why;
        }
        plan->audit=after;
        plan->audit.issues=issue;
        return NULL;
    }
    const DollyHfsMdbPair reverse=match_mdb_pair(alternate,primary);
    if(allow_mdb_recovery && reverse!=DOLLY_HFS_MDB_NO_REPAIR) {
        const int missing=reverse==DOLLY_HFS_MDB_ERASED;
        const unsigned issue=missing?DOLLY_HFS_ERASED_ALTERNATE:DOLLY_HFS_BAD_ALTERNATE_SIGNATURE;
        /* A blank sector alone does not establish a volume boundary.
         * For a complete reconstruction, accept only the unambiguous
         * layout with no padding between allocation and alternate MDB. */
        const uint32_t allocation_block=(uint32_t)get16(primary+20)<<16 | get16(primary+22);
        const uint64_t allocation_end=(uint64_t)get16(primary+28)*SECTOR+
                                      (uint64_t)get16(primary+18)*allocation_block;
        if(missing && allocation_end!=v->offsets[1]) {
            plan->audit_status=DOLLY_HFS_AUDIT_ISSUES;
            plan->audit.issues=DOLLY_HFS_BAD_ALTERNATE;
            why="Cannot locate an erased alternate HFS MDB unambiguously in a padded image.";
            goto fail;
        }
        v->replace_index=1u;
        v->replace_bytes=missing?MDB_BYTES:2u;
        const uint16_t recorded=get16(primary+FREE_FIELD);
        plan->audit_status=DOLLY_HFS_AUDIT_ISSUES;
        plan->audit.issues=issue;
        why="Cannot construct the read-only HFS repair preview.";
        if(dolly_block_open_backend(length,repaired_read,close_repair_view,v,view)!=DOLLY_BLOCK_OK)goto fail;
        DollyHfsAudit after;
        if(dolly_hfs_audit_mdb_candidate(*view,length,&after)!=DOLLY_HFS_AUDIT_OK ||
           !after.ownership_scanned || after.free_blocks!=recorded) {
            dolly_block_close(*view);
            *view=NULL;
            return "Cannot repair the alternate HFS MDB: the primary, catalog, extents or bitmap do not verify.";
        }
        plan->audit=after;
        plan->audit.issues=issue;
        return NULL;
    }
    const DollyHfsAuditStatus status=plan->audit_status=
        dolly_hfs_audit_ownership(source,0,length,&plan->audit);
    if(allow_mdb_recovery && status==DOLLY_HFS_AUDIT_ISSUES &&
       (plan->audit.issues&(DOLLY_HFS_METADATA_MARKED_FREE|DOLLY_HFS_CLAIMED_BLOCK_FREE))) {
        why="Cannot repair the HFS allocation bitmap safely: ownership or MDB counts disagree, or multiple sectors need repair.";
        DollyHfsAudit original,after;
        if(!plan_bitmap(v,length,&original) ||
           dolly_block_open_backend(length,repaired_read,close_repair_view,v,view)!=DOLLY_BLOCK_OK)goto fail;
        if(dolly_hfs_audit_mdb_candidate(*view,length,&after)!=DOLLY_HFS_AUDIT_OK ||
           !after.ownership_scanned || after.free_blocks!=plan->previous_alternate ||
           after.allocated_blocks!=original.allocated_blocks+original.claimed_free_blocks ||
           after.catalog_files!=original.catalog_files || after.data_blocks!=original.data_blocks ||
           after.resource_blocks!=original.resource_blocks ||
           after.overflow_records_matched!=original.overflow_records_matched) {
            dolly_block_close(*view);
            *view=NULL;
            return "The projected HFS bitmap repair failed verification.";
        }
        plan->audit=after;
        plan->audit.issues=DOLLY_HFS_BITMAP_REPAIR;
        plan->audit.claimed_free_blocks=original.claimed_free_blocks;
        return NULL;
    }
    const int bad_tree=status==DOLLY_HFS_AUDIT_ISSUES &&
       (plan->audit.issues&(DOLLY_HFS_BAD_EXTENTS_TREE|DOLLY_HFS_BAD_CATALOG_TREE));
    DollyHfsLeafHeaderPatch structural={0};
    /* Some wrong free-node counts remain plausible until we prove the
     * used-node map; a successful ownership audit alone is not enough. */
    const int derived=allow_mdb_recovery && (bad_tree || status==DOLLY_HFS_AUDIT_OK) &&
        !memcmp(primary,alternate,MDB_BYTES) && !(get16(primary+10)&0x8080u) &&
        dolly_hfs_find_leaf_header_patch(source,length,2,&structural);
    if(allow_mdb_recovery && (bad_tree || derived)) {
        why="Cannot repair this HFS B-tree: no single leaf link or header field could be corroborated.";
        if(memcmp(primary,alternate,MDB_BYTES) || (get16(primary+10)&0x8080u))goto fail;
        DollyHfsLeafHeaderPatch count=structural;
        if(derived || dolly_hfs_find_leaf_header_patch(source,length,0,&count) ||
           dolly_hfs_find_leaf_header_patch(source,length,1,&count)) {
            const unsigned field=count.field;
            if(field!=16u && field!=20u && field!=24u && field!=28u && field!=36u && field!=40u)goto fail;
            why="Cannot construct the verified HFS B-tree header repair.";
            if(dolly_block_read(source,count.header,v->extra_before,SECTOR).status!=DOLLY_BLOCK_OK)
                goto fail;
            for(unsigned i=0;i<4u;++i)
                if(v->extra_before[field+i]!=(unsigned char)(count.observed>>(24u-i*8u)))goto fail;
            v->extra_offset=count.header;
            memcpy(v->extra_after,v->extra_before,SECTOR);
            for(unsigned i=0;i<4u;++i)
                v->extra_after[field+i]=(unsigned char)(count.expected>>(24u-i*8u));
            if(dolly_block_open_backend(length,repaired_read,close_repair_view,v,view)!=DOLLY_BLOCK_OK)
                goto fail;
            DollyHfsAudit after;
            if(!dolly_hfs_verify_node_maps(*view,length) ||
               dolly_hfs_audit_extent_index(*view,0,length)!=DOLLY_HFS_AUDIT_OK ||
               dolly_hfs_audit_catalog_order(*view,0,length,NULL)!=DOLLY_HFS_GRAPH_OK ||
               dolly_hfs_audit_mdb_candidate(*view,length,&after)!=DOLLY_HFS_AUDIT_OK ||
               !after.ownership_scanned || after.free_blocks!=plan->previous_alternate) {
                dolly_block_close(*view);
                *view=NULL;
                return "The projected HFS B-tree header repair failed verification.";
            }
            plan->audit=after;
            plan->audit.issues=field==20u?DOLLY_HFS_LEAF_COUNT_COPY_REPAIR:
                field==24u || field==28u?DOLLY_HFS_LEAF_ANCHOR_COPY_REPAIR:DOLLY_HFS_TREE_HEADER_REPAIR;
            plan->audit_status=DOLLY_HFS_AUDIT_ISSUES;
            plan->repair_sector=(uint32_t)(count.header/SECTOR);
            plan->repair_field=(uint16_t)field;
            return NULL;
        }
        DollyHfsLeafLink patch;
        if(!dolly_hfs_find_leaf_link(source,length,&patch) || (patch.field!=0u && patch.field!=4u) ||
           dolly_block_read(source,patch.offset,v->extra_before,SECTOR).status!=DOLLY_BLOCK_OK)
            goto fail;
        for(unsigned i=0;i<4;++i)
            if(v->extra_before[patch.field+i]!=(unsigned char)(patch.observed>>(24u-i*8u)))goto fail;
        v->extra_offset=patch.offset;
        memcpy(v->extra_after,v->extra_before,SECTOR);
        for(unsigned i=0;i<4;++i)v->extra_after[patch.field+i]=(unsigned char)(patch.expected>>(24u-i*8u));
        if(dolly_block_open_backend(length,repaired_read,close_repair_view,v,view)!=DOLLY_BLOCK_OK)goto fail;
        DollyHfsAudit after;
        if(dolly_hfs_audit_mdb_candidate(*view,length,&after)!=DOLLY_HFS_AUDIT_OK ||
           !after.ownership_scanned || after.free_blocks!=plan->previous_alternate) {
            dolly_block_close(*view);
            *view=NULL;
            return "The projected HFS leaf link repair failed verification.";
        }
        plan->audit=after;
        plan->audit.issues=patch.field?DOLLY_HFS_LEAF_BACKLINK_REPAIR:DOLLY_HFS_LEAF_FORWARD_REPAIR;
        plan->repair_sector=(uint32_t)(patch.offset/SECTOR);
        return NULL;
    }
    if(allow_mdb_recovery && status==DOLLY_HFS_AUDIT_OK &&
       !memcmp(primary,alternate,MDB_BYTES) && !(get16(primary+10)&0x8080u)) {
        DollyHfsNodeMapPatch *patch=malloc(sizeof(*patch));
        if(patch && dolly_hfs_prove_node_maps(source,length,patch) && patch->offset) {
            v->extra_offset=patch->offset;
            memcpy(v->extra_before,patch->before,SECTOR);
            memcpy(v->extra_after,patch->after,SECTOR);
            why="Cannot construct the read-only HFS node map repair.";
            if(dolly_block_open_backend(length,repaired_read,close_repair_view,v,view)!=DOLLY_BLOCK_OK) {
                free(patch);
                goto fail;
            }
            DollyHfsAudit after;
            const int verified=dolly_hfs_prove_node_maps(*view,length,patch) && !patch->offset &&
                dolly_hfs_audit_catalog_graph(*view,0,length,NULL)==DOLLY_HFS_GRAPH_OK &&
                dolly_hfs_audit_mdb_candidate(*view,length,&after)==DOLLY_HFS_AUDIT_OK &&
                after.ownership_scanned && after.free_blocks==plan->previous_alternate;
            free(patch);
            if(!verified) {
                dolly_block_close(*view);
                *view=NULL;
                return "The projected HFS node map repair failed verification.";
            }
            plan->audit=after;
            plan->audit.issues=DOLLY_HFS_NODE_MAP_REPAIR;
            plan->audit_status=DOLLY_HFS_AUDIT_ISSUES;
            plan->repair_sector=(uint32_t)(v->extra_offset/SECTOR);
            return NULL;
        }
        free(patch);
    }
    if(allow_mdb_recovery && status==DOLLY_HFS_AUDIT_OK &&
       !memcmp(primary,alternate,MDB_BYTES) && !(get16(primary+10)&0x8080u)) {
        DollyHfsDirValence patch;
        if(dolly_hfs_find_dir_valence(source,length,&patch)) {
            DollyHfsNodeMapPatch *maps=malloc(sizeof(*maps));
            const int corroborated=maps && dolly_hfs_prove_node_maps(source,length,maps) && !maps->offset;
            free(maps);
            why="Cannot repair the HFS directory item count: the catalog node maps do not corroborate it.";
            if(!corroborated || patch.field<18u || patch.field>SECTOR-2u ||
               dolly_block_read(source,patch.sector_offset,v->extra_before,SECTOR).status!=DOLLY_BLOCK_OK ||
               get16(v->extra_before+patch.field)!=patch.observed)goto fail;
            v->extra_offset=patch.sector_offset;
            memcpy(v->extra_after,v->extra_before,SECTOR);
            v->extra_after[patch.field]=(unsigned char)(patch.expected>>8);
            v->extra_after[patch.field+1u]=(unsigned char)patch.expected;
            why="Cannot construct the read-only HFS directory item count repair.";
            if(dolly_block_open_backend(length,repaired_read,close_repair_view,v,view)!=DOLLY_BLOCK_OK)goto fail;
            DollyHfsAudit after;
            if(dolly_hfs_audit_catalog_graph(*view,0,length,NULL)!=DOLLY_HFS_GRAPH_OK ||
               dolly_hfs_audit_mdb_candidate(*view,length,&after)!=DOLLY_HFS_AUDIT_OK ||
               !after.ownership_scanned || after.free_blocks!=plan->previous_alternate) {
                dolly_block_close(*view);
                *view=NULL;
                return "The projected HFS directory item count repair failed verification.";
            }
            plan->audit=after;
            plan->audit.issues=DOLLY_HFS_DIR_VALENCE_REPAIR;
            plan->audit_status=DOLLY_HFS_AUDIT_ISSUES;
            plan->repair_sector=(uint32_t)(patch.sector_offset/SECTOR);
            plan->repair_field=patch.field;
            return NULL;
        }
    }
    if(allow_mdb_recovery && status==DOLLY_HFS_AUDIT_OK &&
       !memcmp(primary,alternate,MDB_BYTES) && !(get16(primary+10)&0x8080u)) {
        DollyHfsMissingThread patch;
        if(dolly_hfs_find_missing_thread(source,length,&patch)) {
            DollyHfsNodeMapPatch *maps=malloc(sizeof(*maps));
            const int corroborated=maps && dolly_hfs_prove_node_maps(source,length,maps) && !maps->offset;
            free(maps);
            why="Cannot rebuild the HFS catalog thread within the existing verified leaf.";
            if(!corroborated || !plan_catalog_thread(v,&patch) ||
               dolly_block_open_backend(length,repaired_read,close_repair_view,v,view)!=DOLLY_BLOCK_OK)goto fail;
            DollyHfsAudit after;
            if(!dolly_hfs_verify_node_maps(*view,length) ||
               dolly_hfs_audit_extent_index(*view,0,length)!=DOLLY_HFS_AUDIT_OK ||
               dolly_hfs_audit_catalog_order(*view,0,length,NULL)!=DOLLY_HFS_GRAPH_OK ||
               dolly_hfs_audit_mdb_candidate(*view,length,&after)!=DOLLY_HFS_AUDIT_OK ||
               !after.ownership_scanned || after.free_blocks!=plan->previous_alternate) {
                dolly_block_close(*view);
                *view=NULL;
                return "The projected HFS catalog thread repair failed verification.";
            }
            plan->audit=after;
            plan->audit.issues=patch.type==4u?DOLLY_HFS_FILE_THREAD_COPY_REPAIR:DOLLY_HFS_DIR_THREAD_COPY_REPAIR;
            plan->audit_status=DOLLY_HFS_AUDIT_ISSUES;
            plan->repair_sector=(uint32_t)(patch.leaf/SECTOR);
            plan->repair_aux_sector=(uint32_t)(patch.header/SECTOR);
            return NULL;
        }
    }
    if(allow_mdb_recovery && status==DOLLY_HFS_AUDIT_OK &&
       !memcmp(primary,alternate,MDB_BYTES) && !(get16(primary+10)&0x8080u)) {
        DollyHfsIndexPatch patch;
        /* Repair a single key confirmed by its child leaf, never change a
         * child pointer or rewrite a leaf. Verify both trees afterwards. */
        const int extent=dolly_hfs_find_extent_separator(source,length,&patch);
        if(extent || dolly_hfs_find_index_separator(source,length,&patch)) {
            why="Cannot construct the verified HFS B-tree index repair.";
            if((extent?(patch.field<15u || patch.length!=7u):(patch.field<16u || patch.length<5u)) ||
               patch.length>sizeof(patch.before) ||
               patch.field+patch.length>SECTOR ||
               dolly_block_read(source,patch.sector,v->extra_before,SECTOR).status!=DOLLY_BLOCK_OK ||
               memcmp(v->extra_before+patch.field,patch.before,patch.length))goto fail;
            v->extra_offset=patch.sector;
            memcpy(v->extra_after,v->extra_before,SECTOR);
            memcpy(v->extra_after+patch.field,patch.after,patch.length);
            if(dolly_block_open_backend(length,repaired_read,close_repair_view,v,view)!=DOLLY_BLOCK_OK)goto fail;
            DollyHfsAudit after;
            if(!dolly_hfs_verify_node_maps(*view,length) ||
               dolly_hfs_audit_extent_index(*view,0,length)!=DOLLY_HFS_AUDIT_OK ||
               dolly_hfs_audit_catalog_order(*view,0,length,NULL)!=DOLLY_HFS_GRAPH_OK ||
               dolly_hfs_audit_mdb_candidate(*view,length,&after)!=DOLLY_HFS_AUDIT_OK ||
               !after.ownership_scanned || after.free_blocks!=plan->previous_alternate) {
                dolly_block_close(*view);
                *view=NULL;
                return "The projected HFS B-tree index repair failed verification.";
            }
            plan->audit=after;
            plan->audit.issues=extent?DOLLY_HFS_EXTENT_INDEX_COPY_REPAIR:DOLLY_HFS_INDEX_COPY_REPAIR;
            plan->audit_status=DOLLY_HFS_AUDIT_ISSUES;
            plan->repair_sector=(uint32_t)(patch.sector/SECTOR);
            plan->repair_field=(uint16_t)patch.field;
            if(!extent && patch.before[4u]!=patch.after[4u])
                plan->repair_key_length=(unsigned)patch.after[4u]+1u;
            if(!extent && patch.witness_sector) {
                plan->repair_aux_sector=patch.witness_sector;
                plan->repair_logical_sector=patch.logical_sector;
            }
            return NULL;
        }
    }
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
    if(dolly_block_open_backend(length,repaired_read,close_repair_view,v,view)!=DOLLY_BLOCK_OK)goto fail;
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
    close_repair_view(v);
    return why;
}

const char *dolly_hfs_open_mdb_repair(DollyBlockSource *source,int allow_mdb_recovery,
                                     DollyHfsFreeCountRepair *plan,DollyBlockSource **view) {
    const char *why=open_mdb_repair(source,allow_mdb_recovery,plan,view);
    /* Legacy ownership verification does not check the routing keys.
     * Do not offer another repair that would leave proven routing damage. */
    if(!why && !(plan->audit.issues&(DOLLY_HFS_INDEX_COPY_REPAIR|DOLLY_HFS_EXTENT_INDEX_COPY_REPAIR|
                                     DOLLY_HFS_LEAF_COUNT_COPY_REPAIR|DOLLY_HFS_LEAF_ANCHOR_COPY_REPAIR)) &&
       dolly_hfs_audit_extent_index(*view,0,dolly_block_size(*view))==DOLLY_HFS_AUDIT_ISSUES) {
        dolly_block_close(*view);
        *view=NULL;
        plan->audit_status=DOLLY_HFS_AUDIT_ISSUES;
        return "The HFS Extents Overflow index would still be damaged. No verified repair is available.";
    }
    return why;
}

static const char *plan_flat_blessing(DollyBlockSource *source,uint32_t folder,DollyHfsBlessPatch *patch) {
    DollyBlockSource *view=NULL;
    DollyHfsAudit audit;
    if(!patch)return "Missing blessing result.";
    *patch=(DollyHfsBlessPatch){0};
    const uint64_t bytes=dolly_block_size(source);
    if(bytes<6u*SECTOR || bytes%SECTOR || !folder)
        return "Select a bounded HFS Standard volume and a System Folder.";
    HfsRepairView *v=calloc(1,sizeof(*v));
    DollyMacSystemFolders *rows=malloc(sizeof(*rows));
    if(!v || !rows){free(v);free(rows);return "Not enough memory to verify the System Folder.";}
    v->source=source;
    v->offsets[0]=2u*SECTOR;v->offsets[1]=bytes-2u*SECTOR;
    const char *why="Could not read the Classic HFS headers.";
    for(unsigned i=0;i<2;++i)
        if(dolly_block_read(source,v->offsets[i],v->before[i],SECTOR).status!=DOLLY_BLOCK_OK)goto fail;
    why=dolly_mac_system_folders(source,0,bytes,rows);
    if(why)goto fail;
    why="The selected System Folder is already blessed.";
    if(rows->current_cnid==folder)goto fail;
    const DollyMacSystemFolder *selected=NULL;
    for(unsigned i=0;i<rows->count;++i)
        if(rows->folders[i].cnid==folder)selected=&rows->folders[i];
    why="Select a verified System Folder with Mac OS 8.1 or earlier.";
    if(!selected || dolly_mac_system_newer_than_81(selected->version))goto fail;
    v->bless=1;
    for(unsigned i=0;i<4;++i)v->blessing[i]=(unsigned char)(folder>>(24u-i*8u));
    why="Cannot construct the read-only System Folder projection.";
    if(dolly_block_open_backend(bytes,repaired_read,close_repair_view,v,&view)!=DOLLY_BLOCK_OK)goto fail;
    DollyMacSystem required=selected->version;
    const DollyMacSystem checked=dolly_mac_system_probe(view,0,bytes,DOLLY_APPLE_HFS);
    why="The projected System Folder or filesystem could not be verified.";
    if(checked.status!=required.status || checked.major!=required.major ||
       checked.minor!=required.minor || checked.patch!=required.patch ||
       dolly_hfs_audit_mdb_candidate(view,bytes,&audit)!=DOLLY_HFS_AUDIT_OK || !audit.ownership_scanned) {
        dolly_block_close(view);
        free(rows);
        return why;
    }
    patch->offset=2u*SECTOR+92u;
    patch->length=4;
    memcpy(patch->before,v->before[0]+92u,patch->length);
    memcpy(patch->after,v->blessing,patch->length);
    dolly_block_close(view);
    free(rows);
    return NULL;
fail:
    free(rows);
    free(v);
    return why;
}

typedef struct BlessSpan {
    DollyBlockSource *source;
    uint64_t start;
} BlessSpan;

static DollyBlockReadResult bless_span_read(void *context,uint64_t offset,void *data,size_t bytes) {
    BlessSpan *span=context;
    return dolly_block_read(span->source,span->start+offset,data,bytes);
}

static void bless_span_close(void *context) {(void)context;}

static void bless_store_be32(unsigned char *p,uint32_t v) {
    for(unsigned i=0;i<4u;++i)p[i]=(unsigned char)(v>>(24u-i*8u));
}

static const char *plan_extended_blessing(DollyBlockSource *source,const DollyAppleVolume *volume,
                                         uint32_t folder,DollyHfsBlessPatch *patch) {
    DollyMacSystemFolders *rows=malloc(sizeof(*rows));
    if(!rows)return "Not enough memory to verify the System Folder.";
    const char *why=dolly_mac_system_folders(source,volume->offset,volume->bytes,rows);
    if(!why) {
        unsigned found=0;
        for(unsigned i=0;i<rows->count;++i)
            if(rows->folders[i].cnid==folder &&
               !dolly_mac_system_newer_than_81(rows->folders[i].version))found=1;
        if(!found)why="Select a verified System Folder with Mac OS 8.1 or earlier.";
        else if(rows->current_cnid==folder)why="The selected System Folder is already blessed.";
        else {
            unsigned char header[SECTOR];
            if(dolly_block_read(source,rows->header_offset,header,sizeof(header)).status!=DOLLY_BLOCK_OK ||
               (get16(header)!=0x482bu && get16(header)!=0x4858u))
                why="Cannot read the verified HFS Plus header.";
            else if(get16(header+6)&0x8080u)
                why="The HFS Plus volume header is software-locked.";
            else {
                /* TN1150: use the primary header. Its alternate is only for
                 * repair and is updated when special-file locations change. */
                patch->offset=rows->header_offset+68u;
                patch->length=28u;
                memcpy(patch->before,header+68,patch->length);
                memcpy(patch->after,patch->before,patch->length);
                const uint32_t writes=(uint32_t)get16(header+68)<<16 | get16(header+70);
                bless_store_be32(patch->after,writes+1u);
                bless_store_be32(patch->after+12,folder); /* finderInfo[0] */
                bless_store_be32(patch->after+16,folder); /* finderInfo[1] */
                bless_store_be32(patch->after+24,folder); /* finderInfo[3] */
            }
        }
    }
    free(rows);
    return why;
}

const char *dolly_hfs_plan_blessing_at(DollyBlockSource *source,uint64_t start,uint64_t bytes,
                                       uint32_t folder,DollyHfsBlessPatch *patch) {
    if(!patch)return "Missing blessing result.";
    *patch=(DollyHfsBlessPatch){0};
    DollyAppleVolume volume;
    DollyAppleMedia media=dolly_apple_single_volume(source,start,bytes,&volume);
    if(media==DOLLY_APPLE_APM)return "Select a single Apple HFS partition.";
    if(!dolly_apple_media_is_volume(media))return "Select a verified HFS volume.";
    if(media!=DOLLY_APPLE_HFS)return plan_extended_blessing(source,&volume,folder,patch);
    BlessSpan span={source,volume.offset};
    DollyBlockSource *bounded=NULL;
    if(dolly_block_open_backend(volume.bytes,bless_span_read,bless_span_close,&span,&bounded)!=DOLLY_BLOCK_OK)
        return "Cannot create a bounded HFS volume view.";
    const char *why=plan_flat_blessing(bounded,folder,patch);
    if(!why)patch->offset+=volume.offset;
    dolly_block_close(bounded);
    return why;
}

const char *dolly_hfs_plan_blessing(DollyBlockSource *source,uint32_t folder,DollyHfsBlessPatch *patch) {
    return dolly_hfs_plan_blessing_at(source,0,dolly_block_size(source),folder,patch);
}
