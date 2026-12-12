#include "dolly_hfs_audit.h"
#include <stdlib.h>
#include <string.h>

enum { SECTOR=512 };

typedef struct HfsResizedView {
    DollyBlockSource *source;
    uint64_t source_start,copy_bytes,alternate;
    uint32_t bitmap_start,bitmap_bytes;
    unsigned char mdb[SECTOR];
    unsigned char bitmap[]; /* At most 16 sectors, no allocation by volume size. */
} HfsResizedView;

static uint16_t get16(const unsigned char *p) {
    return (uint16_t)((uint16_t)p[0]<<8 | p[1]);
}

static uint32_t get32(const unsigned char *p) {
    return (uint32_t)get16(p)<<16 | get16(p+2);
}

static void set16(unsigned char *p,uint32_t n) {
    p[0]=(unsigned char)(n>>8);
    p[1]=(unsigned char)n;
}

static void patch(unsigned char *buffer,uint64_t at,size_t bytes,uint64_t first,
                  const unsigned char *data,size_t length) {
    uint64_t lo=at>first?at:first,hi=at+bytes<first+length?at+bytes:first+length;
    if(lo<hi)memcpy(buffer+(size_t)(lo-at),data+(size_t)(lo-first),(size_t)(hi-lo));
}

static DollyBlockReadResult read_view(void *opaque,uint64_t at,void *buffer,size_t bytes) {
    HfsResizedView *v=opaque;
    size_t copy=0;
    if(at<v->copy_bytes) {
        uint64_t available=v->copy_bytes-at;
        copy=available<bytes?(size_t)available:bytes;
        DollyBlockReadResult r=dolly_block_read(v->source,v->source_start+at,buffer,copy);
        if(r.status!=DOLLY_BLOCK_OK)return r;
    }
    memset((unsigned char *)buffer+copy,0,bytes-copy);
    if(v->bitmap_bytes) {
        patch(buffer,at,bytes,2u*SECTOR,v->mdb,SECTOR);
        patch(buffer,at,bytes,v->bitmap_start,v->bitmap,v->bitmap_bytes);
        patch(buffer,at,bytes,v->alternate,v->mdb,SECTOR);
    }
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,bytes};
}

static const char *prepare_resize(HfsResizedView *v,const DollyHfsResizePlan *p) {
    uint32_t retained=p->original_blocks<p->target_blocks?p->original_blocks:p->target_blocks;
    uint32_t retained_bytes=(retained+7u)/8u;
    if(dolly_block_read(v->source,v->source_start+2u*SECTOR,v->mdb,SECTOR).status!=DOLLY_BLOCK_OK ||
       get16(v->mdb)!=0x4244u || !(get16(v->mdb+10)&0x0100u) ||
       get16(v->mdb+14)!=p->audit.bitmap_sector || get16(v->mdb+18)!=p->original_blocks ||
       get32(v->mdb+20)!=p->audit.allocation_block_bytes ||
       get16(v->mdb+28)!=p->audit.allocation_start_sector ||
       get16(v->mdb+34)!=p->audit.recorded_free_blocks)
        return "Cannot reread the verified HFS primary MDB.";
    if(dolly_block_read(v->source,v->source_start+v->bitmap_start,
                        v->bitmap,retained_bytes).status!=DOLLY_BLOCK_OK)
        return "Cannot read the retained HFS bitmap.";
    if(retained%8u)v->bitmap[retained_bytes-1u]&=(unsigned char)(0xffu<<(8u-retained%8u));
    set16(v->mdb+18,p->target_blocks);
    set16(v->mdb+34,p->target_free_blocks);
    if(get16(v->mdb+16)>=p->target_blocks)set16(v->mdb+16,0);
    return NULL;
}

const char *dolly_hfs_open_resized_view(DollyBlockSource *source,uint64_t start,
                                       uint64_t bytes,uint64_t target_bytes,
                                       DollyHfsResizePlan *p,DollyBlockSource **view) {
    if(!view || !p)return "Invalid HFS resize argument.";
    *view=NULL;
    DollyHfsResizeStatus status=dolly_hfs_preview_resize(source,start,bytes,target_bytes,p);
    if(status==DOLLY_HFS_RESIZE_NEEDS_RELOCATION)return "Requested size would require moving allocated blocks.";
    if(status==DOLLY_HFS_RESIZE_BITMAP_LIMIT)return "Requested size exceeds the existing HFS bitmap area.";
    if(status!=DOLLY_HFS_RESIZE_GEOMETRY_FITS)return "Invalid target or unverified HFS source; use plan-hfs-resize.";
    uint32_t bitmap_bytes=target_bytes==bytes?0:((p->target_blocks+4095u)/4096u)*SECTOR;
    HfsResizedView *v=calloc(1,sizeof(*v)+bitmap_bytes);
    if(!v)return "Not enough memory to stage the HFS resize.";
    v->source=source;
    v->source_start=start;
    v->bitmap_bytes=bitmap_bytes;
    v->bitmap_start=p->audit.bitmap_sector*SECTOR;
    v->alternate=p->target_alternate_mdb_sector*SECTOR;
    v->copy_bytes=bytes;
    if(bitmap_bytes) {
        v->copy_bytes=(uint64_t)p->audit.allocation_start_sector*SECTOR+
            (uint64_t)p->original_blocks*p->audit.allocation_block_bytes;
        if(v->copy_bytes>v->alternate)v->copy_bytes=v->alternate;
        const char *error=prepare_resize(v,p);
        if(error){free(v);return error;}
    }
    if(dolly_block_open_backend(target_bytes,read_view,free,v,view)!=DOLLY_BLOCK_OK) {
        free(v);
        return "Cannot open the staged HFS volume.";
    }
    DollyHfsAudit checked;
    if(dolly_hfs_audit_ownership(*view,0,target_bytes,&checked)!=DOLLY_HFS_AUDIT_OK ||
       !checked.ownership_scanned || checked.allocated_blocks!=p->audit.allocated_blocks ||
       checked.free_blocks!=p->target_free_blocks ||
       checked.catalog_files!=p->audit.catalog_files ||
       checked.data_blocks!=p->audit.data_blocks || checked.resource_blocks!=p->audit.resource_blocks ||
       checked.last_allocated_plus_one!=p->audit.last_allocated_plus_one ||
       checked.overflow_records_matched!=p->audit.overflow_records_matched) {
        dolly_block_close(*view);
        *view=NULL;
        return "The staged HFS volume failed allocation verification.";
    }
    return NULL;
}
