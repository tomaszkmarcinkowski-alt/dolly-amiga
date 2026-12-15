#include "dolly_hfs_audit.h"
#include "dolly_relocation_view.h"
#include <stdlib.h>
#include <string.h>

enum { SECTOR=512, MAX_RELOCATION_RUNS=4096, MAX_BITMAP_BYTES=8192 };
typedef struct HfsExtentEdit {
    uint64_t offset;
    unsigned char value[2];
} HfsExtentEdit;
typedef struct HfsEvacuate {
    uint32_t first,count;
    uint64_t descriptor,legacy;
} HfsEvacuate;
typedef struct HfsCensus {
    uint32_t cutoff;
    HfsEvacuate *entries;
    size_t count,capacity;
} HfsCensus;

typedef struct HfsResizedView {
    DollyBlockSource *source,*allocation,*relocated;
    uint64_t allocation_at;
    HfsExtentEdit *edits;
    size_t edit_count;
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

static int by_block(const void *left,const void *right) {
    const HfsEvacuate *a=left,*b=right;
    return (a->first>b->first)-(a->first<b->first);
}
static int by_offset(const void *left,const void *right) {
    const HfsExtentEdit *a=left,*b=right;
    return (a->offset>b->offset)-(a->offset<b->offset);
}
static void close_resized(void *opaque) {
    HfsResizedView *v=opaque;
    if(v->relocated)dolly_block_close(v->relocated);
    if(v->allocation)dolly_block_close(v->allocation);
    free(v->edits);
    free(v);
}
static void close_allocation(void *opaque) { (void)opaque; }
static DollyBlockReadResult read_allocation(void *opaque,uint64_t at,void *buffer,size_t bytes) {
    HfsResizedView *v=opaque;
    return dolly_block_read(v->source,v->source_start+v->allocation_at+at,buffer,bytes);
}
static DollyBlockReadResult read_view(void *opaque,uint64_t at,void *buffer,size_t bytes) {
    HfsResizedView *v=opaque;
    size_t copied=0;
    while(copied<bytes && at+copied<v->copy_bytes) {
        uint64_t pos=at+copied, end=v->copy_bytes;
        DollyBlockReadResult r;
        if(v->relocated && pos<v->allocation_at && end>v->allocation_at)end=v->allocation_at;
        size_t copy=bytes-copied;
        if(end-pos<copy)copy=(size_t)(end-pos);
        if(v->relocated && pos>=v->allocation_at)
            r=dolly_block_read(v->relocated,pos-v->allocation_at,(unsigned char *)buffer+copied,copy);
        else
            r=dolly_block_read(v->source,v->source_start+pos,(unsigned char *)buffer+copied,copy);
        copied+=r.bytes_read;
        if(r.status!=DOLLY_BLOCK_OK)return (DollyBlockReadResult){r.status,copied};
    }
    memset((unsigned char *)buffer+copied,0,bytes-copied);
    if(v->bitmap_bytes) {
        patch(buffer,at,bytes,2u*SECTOR,v->mdb,SECTOR);
        patch(buffer,at,bytes,v->bitmap_start,v->bitmap,v->bitmap_bytes);
        patch(buffer,at,bytes,v->alternate,v->mdb,SECTOR);
    }
    size_t first=0,end=v->edit_count;
    while(first<end) {
        size_t middle=first+(end-first)/2u;
        if(v->edits[middle].offset+2u<=at)first=middle+1u;
        else end=middle;
    }
    for(;first<v->edit_count && v->edits[first].offset<at+bytes;++first)
        patch(buffer,at,bytes,v->edits[first].offset,v->edits[first].value,2u);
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

static int collect_extent(void *opaque,uint32_t first,uint32_t count,uint64_t descriptor,uint64_t legacy) {
    HfsCensus *c=opaque;
    if(first+count<=c->cutoff)return 1;
    if(c->count==MAX_RELOCATION_RUNS)return 0;
    if(c->count==c->capacity) {
        size_t next=c->capacity?c->capacity*2u:16u;
        HfsEvacuate *entries=realloc(c->entries,next*sizeof(*entries));
        if(!entries)return 0;
        c->entries=entries;
        c->capacity=next;
    }
    c->entries[c->count++]=(HfsEvacuate){first,count,descriptor,legacy};
    return 1;
}
static int used(const unsigned char *map,uint32_t n) {
    return !!(map[n/8u]&(0x80u>>(n%8u)));
}
static void edit_bit(unsigned char *map,uint32_t n,int set) {
    unsigned char mask=(unsigned char)(0x80u>>(n%8u));
    if(set)map[n/8u]|=mask;
    else map[n/8u]&=(unsigned char)~mask;
}
/* References in relocated Catalog/Overflow nodes have to be patched at
 * their new sector, while the MDB copies share the same rewritten bytes. */
static int stage_reference(HfsResizedView *v,const DollyRelocationMove *moves,size_t moved,
                           uint32_t block_size,uint64_t at,uint32_t destination) {
    if(at>=2u*SECTOR && at+2u<=3u*SECTOR) {
        set16(v->mdb+(size_t)(at-2u*SECTOR),destination);
        return 1;
    }
    if(at<v->allocation_at)return 0;
    uint64_t relative=at-v->allocation_at;
    uint64_t block=dolly_relocation_translate(moves,moved,relative/block_size);
    uint64_t new_offset=v->allocation_at+block*block_size+relative%block_size;
    if(new_offset+2u>v->copy_bytes || relative%block_size+2u>block_size)return 0;
    HfsExtentEdit *e=&v->edits[v->edit_count++];
    e->offset=new_offset;
    set16(e->value,destination);
    return 1;
}

static const char *prepare_relocation(HfsResizedView *v,uint64_t source_bytes,
                                      const DollyHfsResizePlan *p) {
    static const char generic[]="Cannot prove safe HFS allocation relocation.";
    HfsCensus c={.cutoff=p->target_blocks};
    DollyHfsAudit checked;
    unsigned char *map=malloc(MAX_BITMAP_BYTES);
    DollyRelocationRun *runs=malloc(MAX_RELOCATION_RUNS*sizeof(*runs));
    DollyRelocationRange *holes=malloc(MAX_RELOCATION_RUNS*sizeof(*holes));
    DollyRelocationMove *moves=NULL;
    const char *error=generic;
    if(!map || !runs || !holes ||
       dolly_hfs_resize_census(v->source,v->source_start,source_bytes,&checked,map,
           MAX_BITMAP_BYTES,collect_extent,&c)!=DOLLY_HFS_AUDIT_OK || !c.count ||
       checked.allocated_blocks!=p->audit.allocated_blocks ||
       checked.allocation_block_bytes!=p->audit.allocation_block_bytes ||
       checked.bitmap_sector!=p->audit.bitmap_sector ||
       checked.allocation_start_sector!=p->audit.allocation_start_sector ||
       checked.allocated_blocks+checked.free_blocks!=p->original_blocks ||
       memcmp(map,v->bitmap,p->target_blocks/8u) ||
       (p->target_blocks%8u && ((map[p->target_blocks/8u]^v->bitmap[p->target_blocks/8u]) &
         (0xffu<<(8u-p->target_blocks%8u)))))goto cleanup;
    qsort(c.entries,c.count,sizeof(*c.entries),by_block);
    size_t ri=0,hi=0,ei=0;
    for(uint32_t block=0;block<p->original_blocks;) {
        uint32_t first=block;
        uint32_t next=ei<c.count?c.entries[ei].first:p->original_blocks;
        if(block==next) {
            if(ri==MAX_RELOCATION_RUNS)goto cleanup;
            runs[ri++]=(DollyRelocationRun){{block,c.entries[ei].count},
                DOLLY_RELOCATION_EVACUATE,0,ei};
            block+=c.entries[ei++].count;
        } else if(used(map,block)) {
            while(block<next && used(map,block))++block;
            if(block>p->target_blocks) {
                error="The target would cut fixed HFS metadata or reserved blocks.";
                goto cleanup;
            }
            if(ri==MAX_RELOCATION_RUNS)goto cleanup;
            runs[ri++]=(DollyRelocationRun){{first,block-first},DOLLY_RELOCATION_FIXED,0,0};
        } else {
            while(block<next && !used(map,block))++block;
            if(first<p->target_blocks) {
                if(hi==MAX_RELOCATION_RUNS)goto cleanup;
                holes[hi++]=(DollyRelocationRange){first,
                    (block<p->target_blocks?block:p->target_blocks)-first};
            }
        }
    }
    size_t moved=0;
    moves=malloc(c.count*sizeof(*moves));
    if(!moves)goto cleanup;
    if(dolly_relocation_plan(p->original_blocks,p->target_blocks,runs,ri,holes,hi,
                             moves,c.count,&moved)!=DOLLY_RELOCATION_OK || moved!=c.count) {
        error="No verified contiguous target space for the displaced HFS extents.";
        goto cleanup;
    }
    v->edits=malloc(2u*moved*sizeof(*v->edits));
    if(!v->edits)goto cleanup;
    const uint32_t block_size=p->audit.allocation_block_bytes;
    v->allocation_at=(uint64_t)p->audit.allocation_start_sector*SECTOR;
    v->copy_bytes=v->allocation_at+(uint64_t)p->target_blocks*block_size;
    if(get16(v->mdb+16)<p->target_blocks && used(map,get16(v->mdb+16)))
        set16(v->mdb+16,0);
    for(size_t i=0;i<moved;++i) {
        DollyRelocationMove *m=&moves[i];
        if(m->owner>=c.count)goto cleanup;
        const HfsEvacuate *e=&c.entries[m->owner];
        if(m->source!=e->first || m->count!=e->count ||
           !stage_reference(v,moves,moved,block_size,e->descriptor,(uint32_t)m->destination) ||
           (e->legacy && !stage_reference(v,moves,moved,block_size,e->legacy,(uint32_t)m->destination)))
            goto cleanup;
        for(uint64_t n=0;n<m->count;++n) {
            if(m->source+n<p->target_blocks)edit_bit(v->bitmap,(uint32_t)(m->source+n),0);
            edit_bit(v->bitmap,(uint32_t)(m->destination+n),1);
        }
    }
    qsort(v->edits,v->edit_count,sizeof(*v->edits),by_offset);
    for(size_t i=1;i<v->edit_count;++i)
        if(v->edits[i-1].offset+2u>v->edits[i].offset)goto cleanup;
    if(dolly_block_open_backend((uint64_t)p->original_blocks*block_size,read_allocation,
        close_allocation,v,&v->allocation)!=DOLLY_BLOCK_OK ||
       dolly_relocation_view_open(v->allocation,block_size,p->target_blocks,moves,
       moved,&v->relocated)!=DOLLY_BLOCK_OK)goto cleanup;
    error=NULL;
cleanup:
    free(moves);
    free(c.entries);
    free(holes);
    free(runs);
    free(map);
    return error;
}

const char *dolly_hfs_open_resized_view(DollyBlockSource *source,uint64_t start,
                                       uint64_t bytes,uint64_t target_bytes,
                                       DollyHfsResizePlan *p,DollyBlockSource **view) {
    if(!view || !p)return "Invalid HFS resize argument.";
    *view=NULL;
    DollyHfsResizeStatus status=dolly_hfs_preview_resize(source,start,bytes,target_bytes,p);
    const int relocate=status==DOLLY_HFS_RESIZE_NEEDS_RELOCATION;
    if(relocate) {
        uint64_t fixed=(uint64_t)p->audit.allocation_start_sector+2u;
        uint64_t target=target_bytes/SECTOR;
        if(target<=fixed)return "The target has no room for the HFS allocation area.";
        uint64_t blocks=(target-fixed)/(p->audit.allocation_block_bytes/SECTOR);
        if(blocks<p->audit.allocated_blocks || blocks>=p->original_blocks)
            return "The target cannot hold all allocated HFS blocks.";
        p->target_blocks=(uint32_t)blocks;
        p->target_free_blocks=p->target_blocks-p->audit.allocated_blocks;
        p->target_alternate_mdb_sector=target-2u;
    }
    if(status==DOLLY_HFS_RESIZE_BITMAP_LIMIT)return "Requested size exceeds the existing HFS bitmap area.";
    if(status!=DOLLY_HFS_RESIZE_GEOMETRY_FITS && !relocate)return "Invalid target or unverified HFS source; use plan-hfs-resize.";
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
        if(!error && relocate)error=prepare_relocation(v,bytes,p);
        if(error){close_resized(v);return error;}
    }
    if(dolly_block_open_backend(target_bytes,read_view,close_resized,v,view)!=DOLLY_BLOCK_OK) {
        close_resized(v);
        return "Cannot open the staged HFS volume.";
    }
    DollyHfsAudit checked;
    if(dolly_hfs_audit_ownership(*view,0,target_bytes,&checked)!=DOLLY_HFS_AUDIT_OK ||
       !checked.ownership_scanned || checked.allocated_blocks!=p->audit.allocated_blocks ||
       checked.free_blocks!=p->target_free_blocks ||
       checked.catalog_files!=p->audit.catalog_files ||
       checked.data_blocks!=p->audit.data_blocks || checked.resource_blocks!=p->audit.resource_blocks ||
       (!relocate && checked.last_allocated_plus_one!=p->audit.last_allocated_plus_one) ||
       checked.overflow_records_matched!=p->audit.overflow_records_matched) {
        dolly_block_close(*view);
        *view=NULL;
        return "The staged HFS volume failed allocation verification.";
    }
    return NULL;
}
