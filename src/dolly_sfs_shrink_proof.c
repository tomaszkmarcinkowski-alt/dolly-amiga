#include "dolly_sfs_live_census.h"
#include "dolly_relocation_view.h"
#include "dolly_sha256.h"
#include <stdlib.h>
#include <string.h>

enum { SECTOR=512, MAP_BITS=(SECTOR-12)*8, PATCH_MAX=64, EXTENTS_MAX=DOLLY_SFS_CENSUS_EXTENTS };
typedef struct ProofPatch { uint32_t block; unsigned char data[SECTOR]; } ProofPatch;
typedef struct Proof {
    DollyBlockSource *source,*slice,*redirected,*staged,*resized;
    uint64_t start,length;
    unsigned count;
    ProofPatch patch[PATCH_MAX];
} Proof;

static uint32_t be(const unsigned char *p) {
    return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];
}
static void put(unsigned char *p,uint32_t w) {
    for(unsigned i=0;i<4u;++i)p[i]=(unsigned char)(w>>(24u-i*8u));
}
static uint32_t checksum(const unsigned char *p) {
    uint32_t sum=0;
    for(unsigned i=0;i<SECTOR;i+=4u)sum+=be(p+i);
    return sum;
}
static void seal(unsigned char *p,unsigned variant) {
    put(p+4u,0);put(p+4u,0u-checksum(p)-(variant==2u?2u:1u));
}
static DollyBlockReadResult slice_read(void *ctx,uint64_t at,void *data,size_t bytes) {
    Proof *p=ctx;
    return dolly_block_read(p->source,p->start+at,data,bytes);
}
static void leave(void *ctx) { (void)ctx; }

static DollyBlockReadResult patch_read(void *ctx,uint64_t at,void *data,size_t bytes) {
    Proof *p=ctx;
    const DollyBlockReadResult r=dolly_block_read(p->redirected,at,data,bytes);
    if(r.status!=DOLLY_BLOCK_OK)return r;
    for(unsigned i=0;i<p->count;++i) {
        const uint64_t begin=(uint64_t)p->patch[i].block*SECTOR,end=begin+SECTOR;
        const uint64_t lo=at>begin?at:begin,hi=at+bytes<end?at+bytes:end;
        if(lo<hi)memcpy((unsigned char *)data+(size_t)(lo-at),p->patch[i].data+(size_t)(lo-begin),(size_t)(hi-lo));
    }
    return r;
}
static DollyBlockReadResult resized_read(void *ctx,uint64_t at,void *data,size_t bytes) {
    return dolly_block_read(((Proof *)ctx)->resized,at,data,bytes);
}
static void close_proof(void *ctx) {
    Proof *p=ctx;
    dolly_block_close(p->resized);dolly_block_close(p->staged);
    dolly_block_close(p->redirected);dolly_block_close(p->slice);free(p);
}
static unsigned char *patch(Proof *p,uint32_t block,uint32_t kind,unsigned variant) {
    for(unsigned i=0;i<p->count;++i)if(p->patch[i].block==block)
        return be(p->patch[i].data)==kind?p->patch[i].data:NULL;
    if(p->count==PATCH_MAX)return NULL;
    ProofPatch *next=&p->patch[p->count];
    if(dolly_block_read(p->slice,(uint64_t)block*SECTOR,next->data,SECTOR).status!=DOLLY_BLOCK_OK ||
       be(next->data)!=kind || be(next->data+8u)!=block || checksum(next->data)!=0u-(variant==2u?2u:1u))return NULL;
    next->block=block;++p->count;
    return next->data;
}
static int by_first(const void *p,const void *q) {
    const DollySfsCensusExtent *a=p,*b=q;
    return a->first<b->first?-1:a->first>b->first;
}

static const char *place(const DollySfsLiveCensus *c,uint32_t limit,
              DollyRelocationMove *moves,size_t *moved) {
    const size_t cap=c->fixed_count+c->extent_count;
    DollyRelocationRun *runs=calloc(cap,sizeof(*runs));
    DollyRelocationRange *holes=calloc(cap+1u,sizeof(*holes));
    if(!runs || !holes) {
        free(runs);free(holes);return "No memory to place SFS extents.";
    }
    unsigned f=0,e=0;
    size_t nr=0,nh=0;
    uint64_t cursor=0;
    while(f<c->fixed_count || e<c->extent_count) {
        DollyRelocationRun r={0};
        if(f<c->fixed_count && (e==c->extent_count || c->fixed[f].first<c->extents[e].first)) {
            const DollySfsCensusRange fixed=c->fixed[f++];
            r.source=(DollyRelocationRange){fixed.first,fixed.blocks};
            /* The old trailing root moves through established resize code,
             * not through the data planner. Keep preceding adjacent blocks. */
            if(r.source.first+r.source.count==c->blocks)--r.source.count;
            if(!r.source.count)continue;
        } else {
            const DollySfsCensusExtent extent=c->extents[e++];
            r.source=(DollyRelocationRange){extent.first,extent.blocks};
            r.policy=DOLLY_RELOCATION_EVACUATE;r.owner=extent.owner;
        }
        runs[nr++]=r;
        const uint64_t high=r.source.first<limit?r.source.first:limit;
        if(cursor<high)holes[nh++]=(DollyRelocationRange){cursor,high-cursor};
        cursor=r.source.first+r.source.count;
    }
    if(cursor<limit)holes[nh++]=(DollyRelocationRange){cursor,limit-cursor};
    const DollyRelocationStatus status=dolly_relocation_plan(c->blocks,limit,runs,nr,holes,nh,
                                                           moves,EXTENTS_MAX,moved);
    free(runs);free(holes);
    return status==DOLLY_RELOCATION_OK?NULL:
           status==DOLLY_RELOCATION_FIXED_OUTSIDE_TARGET?"Fixed SFS metadata does not fit before the new end root.":
           status==DOLLY_RELOCATION_NO_CONTIGUOUS_SPACE?"No contiguous verified SFS hole for a whole extent.":
           status==DOLLY_RELOCATION_NO_SPACE?"Not enough verified SFS free space.":
                                            "No safe SFS relocation placement.";
}

static int change_bitmap(Proof *p,const DollySfsLiveCensus *c,uint32_t first,uint32_t blocks,
                        unsigned variant,int free_bit,const DollyVetHooks *hooks) {
    const uint32_t end=first+blocks;
    while(first<end) {
        if(hooks && hooks->poll && !hooks->poll(hooks->context,DOLLY_VET_BITMAP,0))return 0;
        const uint32_t page=first/MAP_BITS;
        const uint32_t edge=(page+1u)*MAP_BITS;
        const uint32_t stop=end<edge?end:edge;
        unsigned char *map=page<c->bitmap_pages?patch(p,c->bitmap+page,0x42544d50u,variant):NULL;
        if(!map)return 0;
        for(;first<stop;++first) {
            const unsigned pos=first%MAP_BITS,mask=128u>>(pos%8u);
            unsigned char *byte=map+12u+pos/8u;
            if(((*byte&mask)!=0)==free_bit)return 0;
            if(free_bit)*byte|=(unsigned char)mask;
            else *byte&=(unsigned char)~mask;
        }
    }
    return 1;
}

static const char *stage(Proof *p,const DollySfsLiveCensus *c,const DollyRelocationMove *moves,
                         size_t moved,unsigned variant,const DollyVetHooks *hooks,
                         DollySfsCensusExtent *projected) {
    if(!moved)return NULL;
    const unsigned stride=variant==2u?16u:14u;
    unsigned char *pages[DOLLY_SFS_CENSUS_LEAVES];
    for(unsigned i=0;i<c->leaf_count;++i) {
        const DollySfsCensusLeaf *leaf=&c->leaves[i];
        pages[i]=patch(p,leaf->block,0x424e4443u,variant);
        if(!pages[i] || pages[i][14]!=1u || pages[i][15]!=stride ||
           (unsigned)pages[i][12]*256u+pages[i][13]!=leaf->count)return "An SFS extent leaf changed.";
    }

    for(unsigned i=0;i<c->extent_count;++i) {
        const DollySfsCensusExtent *e=&c->extents[i];
        unsigned l=0;
        while(l<c->leaf_count && c->leaves[l].block!=e->extent_block)++l;
        if(l==c->leaf_count || e->extent_offset>SECTOR-stride)
            return "Missing SFS extent leaf provenance.";
        const unsigned char *raw=pages[l]+e->extent_offset;
        const uint32_t count=variant==2u?be(raw+12u):(uint32_t)raw[12]*256u+raw[13];
        if(be(raw)!=e->first || be(raw+4u)!=e->next || be(raw+8u)!=e->previous ||
           count!=e->blocks)return "The SFS extent chain changed.";
        projected[i]=*e;
        projected[i].first=(uint32_t)dolly_relocation_translate(moves,moved,e->first);
        if(e->next)projected[i].next=(uint32_t)dolly_relocation_translate(moves,moved,e->next);
        if(e->previous && !(e->previous&UINT32_C(0x80000000)))
            projected[i].previous=(uint32_t)dolly_relocation_translate(moves,moved,e->previous);
        if(e->first==e->head && e->first!=projected[i].first) {
            unsigned char *buf=patch(p,e->object_block,0x4f424a43u,variant);
            if(!buf || e->object_offset>SECTOR-16u ||
               be(buf+e->object_offset+4u)!=e->owner ||
               be(buf+e->object_offset+12u)!=e->head)
                return "The SFS file head changed.";
            put(buf+e->object_offset+12u,projected[i].first);
        }
    }
    qsort(projected,c->extent_count,sizeof(*projected),by_first);
    unsigned leaf_begin[DOLLY_SFS_CENSUS_LEAVES], pos=0;
    for(unsigned l=0;l<c->leaf_count;++l) {
        leaf_begin[l]=pos;
        pos+=c->leaves[l].count;
    }
    for(unsigned i=0;i<c->branched;++i) {
        const DollySfsCensusBranch *branch=&c->branches[i];
        unsigned char *tree=patch(p,branch->block,0x424e4443u,variant);
        if(!tree || tree[14] || tree[15]!=8u ||
           (unsigned)tree[12]*256u+tree[13]!=branch->count)
            return "An SFS BNDC branch changed.";
        for(unsigned j=0;j<branch->count;++j) {
            const DollySfsCensusEdge *edge=&c->edges[branch->edge+j];
            unsigned char *record=tree+16u+j*8u;
            if(be(record)!=edge->pivot || be(record+4u)!=edge->block ||
               edge->leaf>=c->leaf_count)
                return "An SFS BNDC branch pivot or pointer changed.";
            put(record,edge->leaf?projected[leaf_begin[edge->leaf]].first:0u);
        }
    }
    pos=0;
    for(unsigned l=0;l<c->leaf_count;++l) {
        for(unsigned j=0;j<c->leaves[l].count;++j,++pos) {
            unsigned char *raw=pages[l]+16u+j*stride;
            const DollySfsCensusExtent *e=&projected[pos];
            put(raw,e->first);put(raw+4u,e->next);put(raw+8u,e->previous);
            if(variant==2u)put(raw+12u,e->blocks);
            else {raw[12]=(unsigned char)(e->blocks>>8u);raw[13]=(unsigned char)e->blocks;}
        }
    }
    for(size_t i=0;i<moved;++i)
        if(!change_bitmap(p,c,(uint32_t)moves[i].source,(uint32_t)moves[i].count,variant,1,hooks) ||
           !change_bitmap(p,c,(uint32_t)moves[i].destination,(uint32_t)moves[i].count,variant,0,hooks))
            return "SFS bitmap changed, projection was cancelled, or metadata patch budget exhausted.";
    for(unsigned i=0;i<p->count;++i)seal(p->patch[i].data,variant);
    return NULL;
}

/* Re-audit proves validity. Also require this exact proof to survive
 * both overlays; a valid but different owner map is not equivalent. */
static int exact_projection(const DollySfsLiveCensus *before,const DollySfsLiveCensus *after,
                            const DollyRelocationMove *moves,size_t moved) {
    if(after->files!=before->files || after->extent_count!=before->extent_count ||
       after->root_object!=before->root_object || after->extent_tree!=before->extent_tree ||
       after->bitmap!=before->bitmap || after->leaf_count!=before->leaf_count ||
       after->branched!=before->branched || after->edge_count!=before->edge_count)return 0;
    for(unsigned i=0;i<before->branched;++i)
        if(after->branches[i].block!=before->branches[i].block ||
           after->branches[i].edge!=before->branches[i].edge ||
           after->branches[i].count!=before->branches[i].count)return 0;
    for(unsigned i=0;i<before->edge_count;++i)
        if(after->edges[i].block!=before->edges[i].block ||
           after->edges[i].leaf!=before->edges[i].leaf)return 0;
    for(unsigned i=0;i<before->leaf_count;++i)
        if(after->leaves[i].block!=before->leaves[i].block ||
           after->leaves[i].count!=before->leaves[i].count)return 0;
    for(unsigned i=0;i<before->extent_count;++i) {
        const DollySfsCensusExtent *a=&before->extents[i];
        const uint32_t first=(uint32_t)dolly_relocation_translate(moves,moved,a->first);
        const uint32_t next=a->next?(uint32_t)dolly_relocation_translate(moves,moved,a->next):0u;
        uint32_t previous=a->previous;
        if(previous && !(previous&UINT32_C(0x80000000)))
            previous=(uint32_t)dolly_relocation_translate(moves,moved,previous);
        const uint32_t head=(uint32_t)dolly_relocation_translate(moves,moved,a->head);
        unsigned j=0;
        while(j<after->extent_count && after->extents[j].first<first)++j;
        if(j>=after->extent_count)return 0;
        const DollySfsCensusExtent *b=&after->extents[j];
        if(b->first!=first || b->blocks!=a->blocks || b->owner!=a->owner ||
           b->next!=next || b->previous!=previous || b->head!=head ||
           b->object_block!=a->object_block || b->object_offset!=a->object_offset)return 0;
    }
    return 1;
}

/* One allocation of 16 KiB, independent of capacity. The initial QA
 * budget intentionally tops out at the existing 2,097,152-block audit
 * envelope. Full-source hashes include released/free areas as well. */
static const char *source_digest(DollyBlockSource *source,const DollyVetLayout *layout,
                                 const DollyVetHooks *hooks,unsigned char out[32]) {
    const size_t batch=16u*1024u;
    unsigned char *buf=malloc(batch);
    if(!buf)return "No memory to fingerprint the SFS source.";
    DollySha256 sha;
    dolly_sha256_init(&sha);
    const char *why=NULL;
    for(uint64_t at=0;at<layout->length;) {
        if(hooks && hooks->poll && !hooks->poll(hooks->context,DOLLY_VET_SOURCE,at)) {
            why="SFS source fingerprint stopped.";break;
        }
        const size_t n=layout->length-at<batch?(size_t)(layout->length-at):batch;
        if(dolly_block_read(source,layout->start+at,buf,n).status!=DOLLY_BLOCK_OK) {
            why="Could not fingerprint the entire SFS source.";break;
        }
        dolly_sha256_update(&sha,buf,n);
        at+=n;
    }
    if(!why)dolly_sha256_final(&sha,out);
    free(buf);
    return why;
}

static void stamp_field(DollySha256 *sha,uint64_t value) {
    unsigned char field[8];
    put(field,(uint32_t)(value>>32));put(field+4u,(uint32_t)value);
    dolly_sha256_update(sha,field,sizeof(field));
}

static int stamp_sector(DollySha256 *sha,DollyBlockSource *source,uint32_t block) {
    unsigned char data[SECTOR];
    if(dolly_block_read(source,(uint64_t)block*SECTOR,data,SECTOR).status!=DOLLY_BLOCK_OK)return 0;
    stamp_field(sha,block);
    dolly_sha256_update(sha,data,sizeof(data));
    return 1;
}

static int plan_stamp(const DollyVetLayout *layout,uint64_t from,uint64_t to,uint64_t target,
    const unsigned char digest[32],const DollyRelocationMove *list,size_t moved,
    const Proof *p,const DollySfsLiveCensus *final,DollySfsShrinkStamp *out) {
    DollySha256 sha;
    dolly_sha256_init(&sha);
    const char domain[]="Dolly SFS shrink proof v1";
    dolly_sha256_update(&sha,domain,sizeof(domain));
    dolly_sha256_update(&sha,digest,32);
    stamp_field(&sha,layout->start);stamp_field(&sha,layout->length);
    stamp_field(&sha,layout->reserved);stamp_field(&sha,layout->dos_type);
    stamp_field(&sha,layout->block_bytes);
    stamp_field(&sha,from);stamp_field(&sha,to);stamp_field(&sha,target);
    stamp_field(&sha,moved);
    for(size_t i=0;i<moved;++i) {
        stamp_field(&sha,list[i].source);stamp_field(&sha,list[i].destination);
        stamp_field(&sha,list[i].count);stamp_field(&sha,list[i].owner);
    }
    stamp_field(&sha,p->count);
    for(unsigned i=0;i<p->count;++i) {
        stamp_field(&sha,p->patch[i].block);
        dolly_sha256_update(&sha,p->patch[i].data,SECTOR);
    }
    /* Established resize staging additionally rewrites these blocks.
     * Hash their actual bytes, not its 32-bit summary fingerprint. */
    if(!stamp_sector(&sha,p->resized,0u) ||
       !stamp_sector(&sha,p->resized,final->blocks-1u) ||
       !stamp_sector(&sha,p->resized,final->root_object))return 0;
    stamp_field(&sha,final->bitmap_pages);
    for(uint32_t n=0;n<final->bitmap_pages;++n)
        if(!stamp_sector(&sha,p->resized,final->bitmap+n))return 0;
    dolly_sha256_final(&sha,out->bytes);
    return 1;
}

static const char *open_census_shrink(DollyBlockSource *source,const DollyVetLayout *layout,
    uint64_t source_geometry,uint64_t destination_geometry,uint64_t target_bytes,
    const DollyVetHooks *hooks,DollySfsShrinkStamp *proposed,const DollySfsShrinkStamp *expected,
    DollyBlockSource **out,DollySfsResizeReport *report,unsigned *moves) {
    if(!out || !report || !moves)return "Invalid SFS projection result.";
    *out=NULL;*moves=0;memset(report,0,sizeof(*report));
    if(!source || !layout || layout->block_bytes!=SECTOR || target_bytes%SECTOR ||
       target_bytes<SECTOR*8u || target_bytes>=layout->length || layout->length%SECTOR ||
       layout->length/SECTOR>2097152u || layout->start>dolly_block_size(source) ||
       layout->length>dolly_block_size(source)-layout->start)
        return "Invalid SFS smaller-target geometry.";
    Proof *p=NULL;
    DollySfsLiveCensus census={0},checked={0};
    DollyRelocationMove *list=NULL;
    size_t moved=0;
    unsigned char initial[32],final[32];
    const char *error=source_digest(source,layout,hooks,initial);
    if(error)goto done;
    error=dolly_sfs_live_census(source,layout,source_geometry,hooks,&census);
    if(error)goto done;
    if(census.extent_count>EXTENTS_MAX) {error="Too many SFS extents for the bounded tree.";goto done;}
    const uint32_t limit=(uint32_t)(target_bytes/SECTOR)-1u;
    /* Keep all original bitmap pages out of the data planner; even a
     * source bitmap page removed by resize cannot become an initial hole. */
    list=calloc(census.extent_count?census.extent_count:1u,sizeof(*list));
    if(!list) {error="No memory for the SFS relocation moves.";goto done;}
    error=place(&census,limit,list,&moved);
    if(error)goto done;
    error="No memory to open the SFS staging view.";
    p=calloc(1,sizeof(*p));
    if(!p)goto done;
    p->source=source;p->start=layout->start;p->length=layout->length;
    if(dolly_block_open_backend(p->length,slice_read,leave,p,&p->slice)!=DOLLY_BLOCK_OK ||
       dolly_relocation_view_open(p->slice,SECTOR,census.blocks,list,moved,&p->redirected)!=DOLLY_BLOCK_OK)
        goto done;
    if(moved) {
        DollySfsCensusExtent *projected=calloc(census.extent_count,sizeof(*projected));
        if(!projected) {error="No memory to rebuild SFS extent nodes.";goto done;}
        error=stage(p,&census,list,moved,layout->dos_type&255u,hooks,projected);
        free(projected);
        if(error)goto done;
    }
    error="No memory to open the projected SFS source.";
    if(dolly_block_open_backend(p->length,patch_read,leave,p,&p->staged)!=DOLLY_BLOCK_OK)goto done;
    DollyVetLayout projected=*layout;projected.start=0;
    error=dolly_sfs_live_census(p->staged,&projected,source_geometry,hooks,&checked);
    if(error)goto done;
    if(checked.blocks!=census.blocks || !exact_projection(&census,&checked,list,moved)) {
        error="SFS projected allocation or ownership changed.";goto done;
    }
    dolly_sfs_live_census_free(&checked);
    DollySfsResizeReport r={0};
    error=dolly_sfs_open_resized_source(p->staged,0,layout->length,source_geometry,
             destination_geometry,target_bytes,layout->dos_type,SECTOR,&p->resized,&r,NULL);
    if(error)goto done;
    projected.length=target_bytes;
    error=dolly_sfs_live_census(p->resized,&projected,destination_geometry,hooks,&checked);
    if(error)goto done;
    if(!exact_projection(&census,&checked,list,moved)) {
        error="SFS smaller view changed the census.";goto done;
    }
    error=source_digest(source,layout,hooks,final);
    if(error)goto done;
    if(memcmp(initial,final,sizeof(initial))) {
        error="The SFS source changed while making the plan.";goto done;
    }
    DollySfsShrinkStamp stamp;
    if(!plan_stamp(layout,source_geometry,destination_geometry,target_bytes,
                   initial,list,moved,p,&checked,&stamp)) {
        error="Could not fingerprint the exact staged SFS metadata.";goto done;
    }
    if(expected && memcmp(expected->bytes,stamp.bytes,sizeof(stamp.bytes))) {
        error="The SFS shrink plan changed after review.";goto done;
    }
    error="No memory to retain the smaller SFS view.";
    if(dolly_block_open_backend(target_bytes,resized_read,close_proof,p,out)!=DOLLY_BLOCK_OK)goto done;
    p=NULL;*moves=(unsigned)moved;*report=r;error=NULL;
    if(proposed)*proposed=stamp;
done:
    if(p)close_proof(p);
    free(list);
    dolly_sfs_live_census_free(&checked);dolly_sfs_live_census_free(&census);
    return error;
}

const char *dolly_sfs_plan_census_shrink(DollyBlockSource *source,const DollyVetLayout *layout,
    uint64_t from,uint64_t to,uint64_t bytes,const DollyVetHooks *hooks,DollySfsShrinkStamp *stamp,
    DollySfsResizeReport *report,unsigned *moves) {
    if(!stamp)return "Missing SFS shrink plan stamp.";
    memset(stamp,0,sizeof(*stamp));
    DollyBlockSource *view=NULL;
    const char *problem=open_census_shrink(source,layout,from,to,bytes,hooks,stamp,NULL,&view,report,moves);
    dolly_block_close(view);
    return problem;
}

const char *dolly_sfs_stage_census_shrink(DollyBlockSource *source,const DollyVetLayout *layout,
    uint64_t from,uint64_t to,uint64_t bytes,const DollyVetHooks *hooks,const DollySfsShrinkStamp *stamp,
    DollyBlockSource **view,DollySfsResizeReport *report,unsigned *moves) {
    if(!stamp) {
        if(view)*view=NULL;
        if(report)memset(report,0,sizeof(*report));
        if(moves)*moves=0;
        return "Missing reviewed SFS shrink plan.";
    }
    return open_census_shrink(source,layout,from,to,bytes,hooks,NULL,stamp,view,report,moves);
}
