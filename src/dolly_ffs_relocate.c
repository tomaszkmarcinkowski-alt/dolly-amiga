#include "dolly_ffs_relocate.h"
#include "dolly_relocation_view.h"
#include "dolly_vet_ffs_internal.h"
#include <stdlib.h>
#include <string.h>

typedef struct DataRef { uint32_t file,list,slot,prev,data; } DataRef;
typedef struct ListRef { uint32_t file,previous,block; } ListRef;
typedef struct HeaderRef { uint32_t file,parent; int directory; } HeaderRef;
typedef struct OwnerRef { uint32_t file,block,slot; } OwnerRef;
typedef struct AuxRef { uint32_t block,predecessor,slot; } AuxRef;
typedef struct Patch { uint32_t block; unsigned char data[]; } Patch;
typedef struct Slice { DollyBlockSource *input; uint64_t start; } Slice;
typedef struct Overlay {
    Slice part;
    DollyBlockSource *slice,*projection;
    uint64_t length;
    uint32_t bytes;
    Patch **patches;
    size_t patch_count,patch_cap;
} Overlay;
typedef struct Census {
    uint32_t cutoff,force,root,words;
    int force_owned;
    DataRef *refs;
    size_t count,capacity;
    ListRef *lists;
    size_t list_count,list_capacity;
    HeaderRef *headers;
    OwnerRef *owners;
    AuxRef *aux;
    size_t aux_count,aux_cap;
    size_t header_count,header_capacity,owner_count,owner_capacity;
    uint32_t current_header,directory_count;
    int ofs;
} Census;

static uint32_t rd(const unsigned char *p,uint32_t a) {
    p+=4u*a;
    return (uint32_t)p[0]<<24 | (uint32_t)p[1]<<16 | (uint32_t)p[2]<<8 | p[3];
}
static void wr(unsigned char *p,uint32_t a,uint32_t v) {
    p+=4u*a;
    p[0]=(unsigned char)(v>>24);p[1]=(unsigned char)(v>>16);
    p[2]=(unsigned char)(v>>8);p[3]=(unsigned char)v;
}
static void checksum(unsigned char *p,uint32_t slot,uint32_t words) {
    uint32_t sum=0;
    wr(p,slot,0);
    for(uint32_t i=0;i<words;++i)sum+=rd(p,i);
    wr(p,slot,0u-sum);
}
static void *reserve(void *array,size_t *cap,size_t count,size_t item) {
    if(count<*cap)return array;
    size_t n=*cap ? *cap*2u:16u;
    if(n<=*cap || n>SIZE_MAX/item)return NULL;
    void *p=realloc(array,n*item);
    if(p)*cap=n;
    return p;
}
static int own(Census *c,uint32_t file,uint32_t block,uint32_t slot) {
    if(c->owner_count>=8192u)return 0;
    OwnerRef *grown=reserve(c->owners,&c->owner_capacity,c->owner_count,sizeof(*grown));
    if(!grown)return 0;
    c->owners=grown;
    c->owners[c->owner_count++]=(OwnerRef){file,block,slot};
    return 1;
}
static int aux_ref(Census *c,uint32_t block,uint32_t predecessor,uint32_t slot) {
    if(block<c->cutoff && block!=c->force)return 1;
    if(block==c->force)c->force_owned=1;
    if(c->aux_count>=4096u)return 0;
    AuxRef *grown=reserve(c->aux,&c->aux_cap,c->aux_count,sizeof(*grown));
    if(!grown)return 0;
    c->aux=grown;
    c->aux[c->aux_count++]=(AuxRef){block,predecessor,slot};
    return 1;
}
static int cache_ref(void *ctx,uint32_t owner,uint32_t predecessor,uint32_t block) {
    Census *c=ctx;
    return aux_ref(c,block,predecessor?predecessor:owner,predecessor?4u:c->words-2u);
}
static int entry_ref(void *ctx,uint32_t file,uint32_t parent,uint32_t dos,uint32_t comment,int directory) {
    Census *c=ctx;
    c->current_header=0;
    if(comment && !aux_ref(c,comment,file,c->words-18u))return 0;
    if(parent!=c->root && (parent>=c->cutoff || parent==c->force) &&
       !own(c,parent,file,c->words-3u))return 0;
    if(file<c->cutoff && file!=c->force)return 1;
    if(c->header_count>=128u)return 0;
    if(comment && !own(c,file,comment,2u))return 0;
    HeaderRef *grown=reserve(c->headers,&c->header_capacity,c->header_count,sizeof(*grown));
    if(!grown)return 0;
    c->headers=grown;
    c->headers[c->header_count++]=(HeaderRef){file,parent,directory};
    if(directory)++c->directory_count;
    else c->current_header=file;
    c->ofs=!(dos&1u);
    if(file==c->force)c->force_owned=1;
    return 1;
}
static int data_ref(void *ctx,uint32_t file,uint32_t list,uint32_t slot,uint32_t prev,uint32_t data) {
    Census *c=ctx;
    if(file==c->current_header && c->ofs && !own(c,file,data,1u))return 0;
    if(data<c->cutoff && data!=c->force)return 1;
    if(data==c->force)c->force_owned=1;
    if((file>=c->cutoff && file!=c->current_header) || c->count+c->list_count>=4096u)return 0;
    DataRef *grown=reserve(c->refs,&c->capacity,c->count,sizeof(*c->refs));
    if(!grown)return 0;
    c->refs=grown;
    c->refs[c->count++]=(DataRef){file,list,slot,prev,data};
    return 1;
}
static int list_ref(void *ctx,uint32_t file,uint32_t previous,uint32_t block) {
    Census *c=ctx;
    if(file==c->current_header && !own(c,file,block,c->words-3u))return 0;
    if(block<c->cutoff && block!=c->force)return 1;
    if(block==c->force)c->force_owned=1;
    if((file>=c->cutoff && file!=c->current_header) || c->count+c->list_count>=4096u)return 0;
    ListRef *grown=reserve(c->lists,&c->list_capacity,c->list_count,sizeof(*c->lists));
    if(!grown)return 0;
    c->lists=grown;
    c->lists[c->list_count++]=(ListRef){file,previous,block};
    return 1;
}
static int no_ref(void *ctx,uint32_t file,uint32_t list,uint32_t slot,uint32_t prev,uint32_t data) {
    (void)ctx;(void)file;(void)list;(void)slot;(void)prev;(void)data;
    return 1;
}
/* Disk Vet reads a four-byte boot signature, but a real device endpoint
 * only accepts aligned sectors. Keep the bounce within the selected slice;
 * every requested partition span is already bounded by BlockSource. */
static DollyBlockReadResult slice_read(void *ctx,uint64_t off,void *dst,size_t n) {
    Slice *s=ctx;
    unsigned char *out=dst,sector[512];
    DollyBlockReadResult result={DOLLY_BLOCK_OK,0};
    while(result.bytes_read<n) {
        size_t remain=n-result.bytes_read;
        unsigned within=(unsigned)(off&511u);
        if(!within && remain>=512u) {
            size_t span=remain-(remain%512u);
            DollyBlockReadResult r=dolly_block_read(s->input,s->start+off,out+result.bytes_read,span);
            result.bytes_read+=r.bytes_read;
            if(r.status!=DOLLY_BLOCK_OK) {result.status=r.status;return result;}
            off+=span;
        } else {
            DollyBlockReadResult r=dolly_block_read(s->input,s->start+(off-within),sector,512u);
            if(r.status!=DOLLY_BLOCK_OK) {result.status=r.status;return result;}
            size_t span=512u-within;
            if(span>remain)span=remain;
            memcpy(out+result.bytes_read,sector+within,span);
            result.bytes_read+=span;off+=span;
        }
    }
    return result;
}
static void slice_close(void *ctx) {(void)ctx;}
static int open_slice(Slice *part,DollyBlockSource *source,uint64_t start,
                      uint64_t length,DollyBlockSource **out) {
    uint64_t size=dolly_block_size(source);
    if(start%512u || length%512u || start>size || length>size-start)return 0;
    *part=(Slice){source,start};
    return dolly_block_open_backend(length,slice_read,slice_close,part,out)==DOLLY_BLOCK_OK;
}
static void release_audit(DollyVetFfsState *v) {
    free(v->buf);free(v->bitmap);free(v->pages);free(v->claimed);
    v->buf=NULL;v->bitmap=NULL;v->pages=NULL;v->claimed=NULL;
}
int dolly_ffs_relocation_clean(DollyBlockSource *s,uint64_t start,uint64_t length,
                               uint32_t bytes,uint32_t reserved,uint32_t dos) {
    DollyVetFfsState v={0};
    DollyBlockSource *slice=NULL;
    Slice part;
    if(!open_slice(&part,s,start,length,&slice))return 0;
    v.version=DOLLY_VET_FFS_VALIDATE_VERSION;v.size=sizeof(v);v.source=slice;
    v.layout=(DollyVetLayout){0,length,bytes,reserved,dos};
    const DollyFfsDataVisitor cb={NULL,no_ref,NULL,NULL,NULL};
    int ok=dolly_vet_ffs_relocation_audit(&v,&cb);
    release_audit(&v);
    dolly_block_close(slice);
    return ok;
}
static int by_data(const void *a,const void *b) {
    uint32_t x=((const DataRef *)a)->data,y=((const DataRef *)b)->data;
    return (x>y)-(x<y);
}
static int by_list(const void *a,const void *b) {
    uint32_t x=((const ListRef *)a)->block,y=((const ListRef *)b)->block;
    return (x>y)-(x<y);
}
static int by_header(const void *a,const void *b) {
    uint32_t x=((const HeaderRef *)a)->file,y=((const HeaderRef *)b)->file;
    return (x>y)-(x<y);
}
static int by_aux(const void *a,const void *b) {
    uint32_t x=((const AuxRef *)a)->block,y=((const AuxRef *)b)->block;
    return (x>y)-(x<y);
}
static void overlay_close(void *ctx) {
    Overlay *o=ctx;
    dolly_block_close(o->projection);dolly_block_close(o->slice);
    for(size_t i=0;i<o->patch_count;++i)free(o->patches[i]);
    free(o->patches);free(o);
}
static size_t patch_index(Overlay *o,uint32_t block) {
    size_t a=0,b=o->patch_count;
    while(a<b) {
        size_t mid=a+(b-a)/2u;
        if(o->patches[mid]->block<block)a=mid+1u;else b=mid;
    }
    return a;
}
static unsigned char *patch(Overlay *o,uint32_t block) {
    size_t i=patch_index(o,block);
    if(i<o->patch_count && o->patches[i]->block==block)return o->patches[i]->data;
    if(o->bytes>512u && o->patch_count>=6u*1024u*1024u/o->bytes)return NULL;
    Patch **grown=reserve(o->patches,&o->patch_cap,o->patch_count,sizeof(*o->patches));
    if(!grown)return NULL;
    o->patches=grown;
    Patch *p=malloc(sizeof(*p)+o->bytes);
    if(!p)return NULL;
    if(dolly_block_read(o->projection,(uint64_t)block*o->bytes,
                         p->data,o->bytes).status!=DOLLY_BLOCK_OK) {
        free(p);return NULL;
    }
    for(size_t j=o->patch_count;j>i;--j)o->patches[j]=o->patches[j-1u];
    ++o->patch_count;
    p->block=block;o->patches[i]=p;
    return p->data;
}
static DollyBlockReadResult overlay_read(void *ctx,uint64_t off,void *buf,size_t n) {
    Overlay *o=ctx;
    DollyBlockReadResult r=dolly_block_read(o->projection,off,buf,n);
    if(r.status!=DOLLY_BLOCK_OK || !n)return r;
    for(size_t i=patch_index(o,(uint32_t)(off/o->bytes));i<o->patch_count;++i) {
        uint64_t p=(uint64_t)o->patches[i]->block*o->bytes, end=off+n;
        if(p>=end)break;
        uint64_t a=p<off?off:p,b=p+o->bytes>end?end:p+o->bytes;
        memcpy((unsigned char *)buf+(size_t)(a-off),o->patches[i]->data+(size_t)(a-p),(size_t)(b-a));
    }
    return r;
}
static int bitmap_set(Overlay *o,const DollyVetFfsState *v,uint32_t b,int free_block) {
    uint32_t bit=b-v->layout.reserved;
    const uint32_t coverage=(o->bytes/4u-1u)*32u;
    unsigned char *p=patch(o,v->pages[bit/coverage]);
    bit%=coverage;
    uint32_t slot=1u+bit/32u,mask=UINT32_C(1)<<(bit%32u),bits;
    if(!p)return 0;
    bits=rd(p,slot);
    if((bits&mask)!= (free_block?0u:mask))return 0;
    wr(p,slot,free_block?(bits|mask):(bits&~mask));
    checksum(p,0u,o->bytes/4u);
    return 1;
}
static int write_pointer(Overlay *o,uint32_t block,uint32_t slot,uint32_t before,uint32_t after) {
    unsigned char *p=patch(o,block);
    if(!p || rd(p,slot)!=before)return 0;
    wr(p,slot,after);checksum(p,5u,o->bytes/4u);
    return 1;
}
/* Identify the incoming hash pointer in the already-verified parent and
 * its chain. The complete audit has checked cycles, sharing and parents.
 * Still bound this reread; ambiguity/failure never creates an output. */
static int incoming(Overlay *o,const HeaderRef *c,uint32_t *block,uint32_t *slot) {
    uint32_t seen=0,words=o->bytes/4u;
    /* Read aligned filesystem blocks into one heap buffer on 68k. Reuse
     * scratch for chains; keep the parent's bucket starts separately. */
    unsigned char *buf=malloc(o->bytes);
    if(!buf)return 0;
    unsigned char *parent=malloc(o->bytes);
    if(!parent) {free(buf);return 0;}
    int found=0;
    if(dolly_block_read(o->slice,(uint64_t)c->parent*o->bytes,parent,o->bytes).status!=DOLLY_BLOCK_OK)
        goto done;
    for(uint32_t b=6;b<words-50u;++b) {
        uint32_t from=c->parent,word_slot=b,cur=rd(parent,b);
        while(cur) {
            if(cur==c->file) {*block=from;*slot=word_slot;found=1;goto done;}
            if(++seen>4096u ||
               dolly_block_read(o->slice,(uint64_t)cur*o->bytes,buf,o->bytes).status!=DOLLY_BLOCK_OK)
                goto done;
            from=cur;word_slot=words-4u;cur=rd(buf,word_slot);
        }
    }
done:
    free(parent);free(buf);
    return found;
}
/* Cache records are word-padded, not necessarily longword-aligned.
 * The complete audit has checked every record against the hash chain.
 * Keep using the original cache to locate each moved entry even when
 * other entries in its page have already been patched. */
static int cache_pointer(Overlay *o,const HeaderRef *f,uint32_t to,uint32_t cutoff,
                         const DollyRelocationMove *moves,size_t count,unsigned char *b) {
    const uint32_t bytes=o->bytes;
    uint32_t seen=0;
    if(dolly_block_read(o->slice,(uint64_t)f->parent*bytes,b,bytes).status!=DOLLY_BLOCK_OK)return 0;
    for(uint32_t cache=rd(b,bytes/4u-2u);cache;) {
        const uint32_t location=(uint32_t)dolly_relocation_translate(moves,count,cache);
        if(++seen>4096u || location>=cutoff ||
           dolly_block_read(o->slice,(uint64_t)cache*bytes,b,bytes).status!=DOLLY_BLOCK_OK ||
           rd(b,0)!=33u || rd(b,1)!=cache || rd(b,2)!=f->parent ||
           rd(b,3)>(bytes-24u)/26u)return 0;
        uint32_t off=24u;
        for(uint32_t i=0;i<rd(b,3);++i) {
            if(off>bytes-25u || ++seen>4096u)return 0;
            uint32_t len=b[off+23u];
            if(!len || len>30u || 25u+len>bytes-off)return 0;
            uint32_t span=(25u+len+b[off+24u+len]+1u)&~1u;
            if(span>bytes-off)return 0;
            if(rd(b+off,0)==f->file) {
                unsigned char *p=patch(o,location);
                if(!p || rd(p+off,0)!=f->file)return 0;
                wr(p+off,0,to);
                checksum(p,5u,o->bytes/4u);
                return 1;
            }
            off+=span;
        }
        cache=rd(b,4);
    }
    return 0;
}
static int directory_cache_owners(Overlay *o,const HeaderRef *f,uint32_t to,uint32_t cutoff,
                         const DollyRelocationMove *moves,size_t count,unsigned char *b) {
    const uint32_t bytes=o->bytes;
    uint32_t seen=0;
    if(dolly_block_read(o->slice,(uint64_t)f->file*bytes,b,bytes).status!=DOLLY_BLOCK_OK)return 0;
    for(uint32_t cache=rd(b,bytes/4u-2u);cache;) {
        const uint32_t location=(uint32_t)dolly_relocation_translate(moves,count,cache);
        if(++seen>4096u || location>=cutoff ||
           dolly_block_read(o->slice,(uint64_t)cache*bytes,b,bytes).status!=DOLLY_BLOCK_OK ||
           rd(b,0)!=33u || rd(b,1)!=cache || rd(b,2)!=f->file ||
           !write_pointer(o,location,2u,f->file,to))return 0;
        cache=rd(b,4);
    }
    return 1;
}
const char *dolly_ffs_relocate_payload(DollyBlockSource *source,uint64_t start,
                                      const DollyFfsReport *r,DollyBlockSource **out,
                                      uint32_t *moved,uint32_t *moved_lists,uint32_t *moved_headers,
                                      uint32_t *moved_dirs,uint32_t *moved_aux,uint32_t *fingerprint) {
    *out=NULL;*moved=0;*moved_lists=0;*moved_headers=0;*moved_dirs=0;*moved_aux=0;*fingerprint=0;
    const uint64_t systems=(uint64_t)r->shrink_discarded_outside+(unsigned)r->shrink_root_outside+
        r->shrink_required_pages_outside+r->shrink_required_extensions_outside;
    const int root_blocked=r->shrink_root_placement==DOLLY_FFS_ROOT_OCCUPIED;
    if(r->used_outside_target<systems ||
       (r->used_outside_target==systems && !root_blocked))
        return "No OFS/FFS file blocks require relocation.";
    if(!dolly_ffs_writable_block_size(r->block_bytes) || r->dos_type<DOS0 || r->dos_type>DOS0+7u ||
       r->blocks>BLOCK_LIMIT || r->target_blocks>=r->blocks || !r->shrink_bitmap_pages ||
       r->used_outside_target-systems+(unsigned)root_blocked>4096u)
        return "Payload relocation requires supported OFS/FFS geometry and at most 4096 moved blocks.";
    Census c={.cutoff=(uint32_t)r->target_blocks,.root=(uint32_t)r->root_block,.words=r->block_bytes/4u,
              .force=root_blocked?r->shrink_root_block:UINT32_MAX};
    DollyVetFfsState v={0};
    v.version=DOLLY_VET_FFS_VALIDATE_VERSION;v.size=sizeof(v);
    v.layout=(DollyVetLayout){0,r->blocks*r->block_bytes,r->block_bytes,r->reserved_blocks,r->dos_type};
    const DollyFfsDataVisitor visitor={&c,data_ref,list_ref,entry_ref,cache_ref};
    Slice audit_part;
    DollyBlockSource *audit_slice=NULL;
    if(!open_slice(&audit_part,source,start,v.layout.length,&audit_slice))
        return "Cannot open the sector-aligned OFS/FFS source partition.";
    v.source=audit_slice;
    DollyRelocationRange *holes=NULL;
    DollyRelocationRun *runs=NULL;
    DollyRelocationMove *moves=NULL;
    Overlay *o=NULL;
    unsigned char *cache_scratch=NULL;
    size_t hn=0,rn=0,hcap=0,rcap=0,mn=0,ref=0,list=0,header=0,aux=0;
    const char *error="Payload relocation could not prove complete allocation ownership.";
    if(!dolly_vet_ffs_relocation_audit(&v,&visitor) || c.count+c.list_count+c.header_count+c.aux_count!=r->used_outside_target-systems+(unsigned)root_blocked ||
       (root_blocked && !c.force_owned))
        goto done;
    if(c.count>1u)qsort(c.refs,c.count,sizeof(*c.refs),by_data);
    if(c.list_count>1u)qsort(c.lists,c.list_count,sizeof(*c.lists),by_list);
    if(c.header_count>1u)qsort(c.headers,c.header_count,sizeof(*c.headers),by_header);
    if(c.aux_count>1u)qsort(c.aux,c.aux_count,sizeof(*c.aux),by_aux);
    /* All claimed blocks are included; tail filesystem metadata still fits
     * the virtual source and is handled by the ordinary shrink pass. Only
     * adapter-nominated MOVE blocks get target holes, all below cutoff. */
    error="Could not allocate the OFS/FFS payload relocation plan.";
    for(uint32_t b=0;b<v.report.blocks;++b) {
        int allocated=b<v.layout.reserved || (v.claimed[b/8u]&(1u<<(b&7u)));
        int move=ref<c.count && c.refs[ref].data==b;
        if(move)++ref;
        if(list<c.list_count && c.lists[list].block==b) {move=1;++list;}
        if(header<c.header_count && c.headers[header].file==b) {move=1;++header;}
        if(aux<c.aux_count && c.aux[aux].block==b) {move=1;++aux;}
        if(allocated) {
            DollyRelocationPolicy policy=move?DOLLY_RELOCATION_MOVE:DOLLY_RELOCATION_FIXED;
            if(rn && runs[rn-1u].policy==policy &&
               runs[rn-1u].source.first+runs[rn-1u].source.count==b) {
                ++runs[rn-1u].source.count;continue;
            }
            if(rn>=32768u)goto done;
            DollyRelocationRun *grown=reserve(runs,&rcap,rn,sizeof(*runs));
            if(!grown)goto done;
            runs=grown;
            runs[rn++]=(DollyRelocationRun){{b,1u},policy,move,0};
        } else if(b<c.cutoff && b!=r->shrink_root_block) {
            if(hn && holes[hn-1u].first+holes[hn-1u].count==b) {
                ++holes[hn-1u].count;continue;
            }
            if(hn>=32768u)goto done;
            DollyRelocationRange *grown=reserve(holes,&hcap,hn,sizeof(*holes));
            if(!grown)goto done;
            holes=grown;
            holes[hn++]=(DollyRelocationRange){b,1u};
        }
    }
    const size_t total=c.count+c.list_count+c.header_count+c.aux_count;
    moves=malloc(total*sizeof(*moves));if(!moves)goto done;
    error="Not enough proved free space below the OFS/FFS shrink boundary.";
    if(dolly_relocation_plan(r->blocks,r->blocks,runs,rn,holes,hn,moves,total,&mn)!=DOLLY_RELOCATION_OK)
        goto done;
    free(runs);runs=NULL;
    free(holes);holes=NULL;
    /* The bitmap pages are still needed to stage allocation changes, but
     * claim bits and scanner buffers need not coexist with the overlay. */
    dolly_block_close(audit_slice);audit_slice=NULL;
    free(v.claimed);v.claimed=NULL;
    free(v.buf);v.buf=NULL;
    free(v.bitmap);v.bitmap=NULL;
    error="Could not create the read-only OFS/FFS relocation view.";
    o=calloc(1,sizeof(*o));if(!o)goto done;
    o->length=r->blocks*r->block_bytes;o->bytes=r->block_bytes;
    if(!open_slice(&o->part,source,start,o->length,&o->slice) ||
       dolly_relocation_view_open(o->slice,o->bytes,r->blocks,moves,mn,&o->projection)!=DOLLY_BLOCK_OK)
        goto done;
    error="The payload references or allocation changed during relocation planning.";
    uint32_t fp=UINT32_C(2166136261);
    for(size_t i=0;i<c.count;++i) {
        const DataRef *f=&c.refs[i];
        uint32_t to=(uint32_t)dolly_relocation_translate(moves,mn,f->data);
        uint32_t from_prev=(uint32_t)dolly_relocation_translate(moves,mn,f->prev);
        uint32_t list_home=(uint32_t)dolly_relocation_translate(moves,mn,f->list);
        if(to<v.layout.reserved || to>=c.cutoff ||
           !write_pointer(o,list_home,f->slot,f->data,to) ||
           !bitmap_set(o,&v,f->data,1) || !bitmap_set(o,&v,to,0))
            goto done;
        if(!f->prev) {
            uint32_t home=(uint32_t)dolly_relocation_translate(moves,mn,f->file);
            unsigned char *h=patch(o,home);
            if(!h)goto done;
            if(rd(h,4u)==f->data && !write_pointer(o,home,4u,f->data,to))goto done;
        } else if(!(r->dos_type&1u) &&
                  !write_pointer(o,from_prev,4u,f->data,to))goto done;
        fp=(fp^f->file)*UINT32_C(16777619);
        fp=(fp^f->list)*UINT32_C(16777619);
        fp=(fp^f->slot)*UINT32_C(16777619);
        fp=(fp^f->data)*UINT32_C(16777619);
        fp=(fp^to)*UINT32_C(16777619);
    }
    for(size_t i=0;i<c.list_count;++i) {
        const ListRef *f=&c.lists[i];
        uint32_t to=(uint32_t)dolly_relocation_translate(moves,mn,f->block);
        uint32_t predecessor=(uint32_t)dolly_relocation_translate(moves,mn,f->previous);
        if(to<v.layout.reserved || to>=c.cutoff ||
           !write_pointer(o,to,1u,f->block,to) ||
           !write_pointer(o,predecessor,c.words-2u,f->block,to) ||
           !bitmap_set(o,&v,f->block,1) || !bitmap_set(o,&v,to,0))
            goto done;
        fp=(fp^f->file)*UINT32_C(16777619);
        fp=(fp^f->previous)*UINT32_C(16777619);
        fp=(fp^f->block)*UINT32_C(16777619);
        fp=(fp^to)*UINT32_C(16777619);
    }
    const int cached=r->dos_type==DOS0+4u || r->dos_type==DOS0+5u;
    if(cached && c.header_count && !(cache_scratch=malloc(o->bytes)))goto done;
    for(size_t i=0;i<c.header_count;++i) {
        const HeaderRef *f=&c.headers[i];
        uint32_t incoming_block=0,incoming_slot=0;
        uint32_t to=(uint32_t)dolly_relocation_translate(moves,mn,f->file);
        if(to<v.layout.reserved || to>=c.cutoff ||
           !incoming(o,f,&incoming_block,&incoming_slot))
            goto done;
        const uint32_t incoming_home=(uint32_t)dolly_relocation_translate(moves,mn,incoming_block);
        if(!write_pointer(o,incoming_home,incoming_slot,f->file,to) ||
           (cached && (!cache_pointer(o,f,to,c.cutoff,moves,mn,cache_scratch) ||
             (f->directory && !directory_cache_owners(o,f,to,c.cutoff,moves,mn,cache_scratch)))) ||
           !write_pointer(o,to,1u,f->file,to) ||
           !bitmap_set(o,&v,f->file,1) || !bitmap_set(o,&v,to,0))
            goto done;
        fp=(fp^incoming_block)*UINT32_C(16777619);
        fp=(fp^incoming_slot)*UINT32_C(16777619);
        fp=(fp^f->file)*UINT32_C(16777619);
        fp=(fp^to)*UINT32_C(16777619);
    }
    for(size_t i=0;i<c.owner_count;++i) {
        const OwnerRef *owner=&c.owners[i];
        uint32_t location=(uint32_t)dolly_relocation_translate(moves,mn,owner->block);
        uint32_t to=(uint32_t)dolly_relocation_translate(moves,mn,owner->file);
        if(!write_pointer(o,location,owner->slot,owner->file,to))goto done;
    }
    for(size_t i=0;i<c.aux_count;++i) {
        const AuxRef *item=&c.aux[i];
        uint32_t to=(uint32_t)dolly_relocation_translate(moves,mn,item->block);
        uint32_t predecessor=(uint32_t)dolly_relocation_translate(moves,mn,item->predecessor);
        if(to<v.layout.reserved || to>=c.cutoff ||
           !write_pointer(o,predecessor,item->slot,item->block,to) ||
           !write_pointer(o,to,1u,item->block,to) ||
           !bitmap_set(o,&v,item->block,1) || !bitmap_set(o,&v,to,0))
            goto done;
        fp=(fp^item->predecessor)*UINT32_C(16777619);
        fp=(fp^item->slot)*UINT32_C(16777619);
        fp=(fp^item->block)*UINT32_C(16777619);
        fp=(fp^to)*UINT32_C(16777619);
    }
    const uint32_t relocated_aux=(uint32_t)c.aux_count;
    const uint32_t relocated_headers=(uint32_t)c.header_count-c.directory_count;
    const uint32_t relocated_lists=(uint32_t)c.list_count;
    const uint32_t relocated=(uint32_t)c.count;
    free(cache_scratch);cache_scratch=NULL;
    free(moves);moves=NULL;
    free(c.refs);c.refs=NULL;
    free(c.lists);c.lists=NULL;
    free(c.owners);c.owners=NULL;
    free(c.headers);c.headers=NULL;
    free(c.aux);c.aux=NULL;
    release_audit(&v);
    error="Could not open the projected OFS/FFS volume.";
    if(dolly_block_open_backend(o->length,overlay_read,overlay_close,o,out)!=DOLLY_BLOCK_OK)goto done;
    o=NULL;
    error="The projected OFS/FFS volume did not pass complete ownership verification.";
    if(!dolly_ffs_relocation_clean(*out,0,r->blocks*r->block_bytes,r->block_bytes,r->reserved_blocks,r->dos_type)) {
        dolly_block_close(*out);*out=NULL;goto done;
    }
    *moved=relocated;*moved_lists=relocated_lists;*moved_headers=relocated_headers;*moved_dirs=c.directory_count;*moved_aux=relocated_aux;*fingerprint=fp;
    error=NULL;
done:
    free(cache_scratch);
    if(o)overlay_close(o);
    dolly_block_close(audit_slice);
    free(moves);free(runs);free(holes);free(c.refs);free(c.lists);free(c.owners);free(c.headers);free(c.aux);release_audit(&v);
    return error;
}
