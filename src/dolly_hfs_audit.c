#include "dolly_hfs_audit.h"
#include "dolly_hfs_classic_name.h"
#include <stdlib.h>
#include <string.h>

enum { SECTOR=512, HFS=0x4244, PLUS=0x482b, HFSX=0x4858 };

typedef struct HfsExtent { uint32_t start,count; } HfsExtent;

typedef struct HfsMdb {
    uint32_t bitmap,first,size,total,free,attributes;
    HfsExtent inline_extents[6];
    uint32_t tree_bytes[2];
} HfsMdb;

static uint16_t u16(const unsigned char *p) {
    return (uint16_t)((uint16_t)p[0]<<8 | p[1]);
}

static uint32_t u32(const unsigned char *p) {
    return (uint32_t)u16(p)<<16 | u16(p+2);
}

static int header_type(const unsigned char *p) {
    unsigned sig=u16(p);
    if(sig==PLUS || sig==HFSX ||
       (sig==HFS && (u16(p+124)==PLUS || u16(p+124)==HFSX)))return -1;
    return sig==HFS;
}

static int read_mdb(const unsigned char *p,uint64_t sectors,HfsMdb *v) {
    if(header_type(p)!=1)return 0;
    *v=(HfsMdb){.bitmap=u16(p+14),.first=u16(p+28),.size=u32(p+20),
        .total=u16(p+18),.free=u16(p+34),.attributes=u16(p+10),
        .tree_bytes={u32(p+130),u32(p+146)}};
    for(unsigned i=0;i<6;++i) {
        const unsigned char *extent=p+(i<3?134:150)+(i%3)*4;
        v->inline_extents[i]=(HfsExtent){u16(extent),u16(extent+2)};
    }
    return v->bitmap>=3 && v->total && v->size && v->size%SECTOR==0 &&
        v->bitmap+(v->total+4095u)/4096u<=v->first &&
        (uint64_t)v->first+(uint64_t)v->total*(v->size/SECTOR)<=sectors-2u;
}

static int inline_extents_valid(const HfsMdb *v) {
    for(unsigned i=0;i<6;++i) {
        const HfsExtent e=v->inline_extents[i];
        if(!(i%3) && (!e.count || !v->tree_bytes[i/3] ||
           v->tree_bytes[i/3]>(uint64_t)v->total*v->size))return 0;
        if(!e.count) {
            if(e.start)return 0;
            continue;
        }
        if(e.start>=v->total || e.count>v->total-e.start ||
           (i%3 && !v->inline_extents[i-1].count))return 0;
        for(unsigned j=0;j<i;++j) {
            const HfsExtent f=v->inline_extents[j];
            if(f.count && e.start<f.start+f.count && f.start<e.start+e.count)return 0;
        }
    }
    return 1;
}

/* Classic HFS allocation bits are MSB first. Callers discard the
 * undeclared low bits in the last byte before counting or comparing. */
static unsigned bitmap_prefix_mask(unsigned bits) {
    return (0xffu<<(8u-bits))&0xffu;
}

static unsigned bitmap_popcount(unsigned byte) {
    static const unsigned char nibble[16]={0,1,1,2,1,2,2,3,1,2,2,3,2,3,3,4};
    return nibble[byte>>4]+nibble[byte&15u];
}

static unsigned bitmap_last_in_byte(unsigned byte) {
    unsigned end=8;
    while(!(byte&1u)) {
        byte>>=1;
        --end;
    }
    return end;
}

/* Given a nonempty interval [lo, hi) within this bitmap sector, check
 * only the pertinent bits in the first and last byte. */
static int bitmap_span_set(const unsigned char sector[SECTOR],
                           uint32_t lo,uint32_t hi) {
    const uint32_t first=lo/8u,last=(hi-1u)/8u;
    const unsigned begin=0xffu>>(lo%8u);
    const unsigned end=bitmap_prefix_mask((hi-1u)%8u+1u);
    if(first==last) {
        const unsigned mask=begin&end;
        return (sector[first]&mask)==mask;
    }
    if((sector[first]&begin)!=begin || (sector[last]&end)!=end)return 0;
    for(uint32_t b=first+1u;b<last;++b)
        if(sector[b]!=0xffu)return 0;
    return 1;
}

DollyHfsAuditStatus dolly_hfs_audit(DollyBlockSource *source,uint64_t start,
                                   uint64_t bytes,DollyHfsAudit *out) {
    unsigned char sector[SECTOR];
    HfsMdb primary={0},alternate={0};
    const uint64_t capacity=dolly_block_size(source);
    if(!out)return DOLLY_HFS_AUDIT_INVALID_SPAN;
    *out=(DollyHfsAudit){0};
    if(!source || start%SECTOR || bytes%SECTOR || bytes<6u*SECTOR ||
       start>capacity || bytes>capacity-start)return DOLLY_HFS_AUDIT_INVALID_SPAN;
    if(dolly_block_read(source,start+2u*SECTOR,sector,SECTOR).status!=DOLLY_BLOCK_OK)
        return DOLLY_HFS_AUDIT_READ_ERROR;
    int type=header_type(sector);
    if(type<0)return DOLLY_HFS_AUDIT_NOT_STANDARD;
    int primary_ok=read_mdb(sector,bytes/SECTOR,&primary);
    if(dolly_block_read(source,start+bytes-2u*SECTOR,sector,SECTOR).status!=DOLLY_BLOCK_OK)
        return DOLLY_HFS_AUDIT_READ_ERROR;
    int alternate_ok=read_mdb(sector,bytes/SECTOR,&alternate);
    if(!type && !alternate_ok)return DOLLY_HFS_AUDIT_NOT_STANDARD;
    if(!primary_ok)out->issues|=DOLLY_HFS_BAD_PRIMARY;
    if(!alternate_ok)out->issues|=DOLLY_HFS_BAD_ALTERNATE;
    if(!primary_ok)return DOLLY_HFS_AUDIT_ISSUES;
    if(alternate_ok && (primary.bitmap!=alternate.bitmap || primary.first!=alternate.first ||
       primary.size!=alternate.size || primary.total!=alternate.total))
        out->issues|=DOLLY_HFS_MDB_LAYOUT_DIFFERS;
    if(!(primary.attributes & 0x0100u))out->issues|=DOLLY_HFS_NOT_CLEANLY_UNMOUNTED;
    int inline_ok=inline_extents_valid(&primary);
    if(!inline_ok)out->issues|=DOLLY_HFS_BAD_INLINE_EXTENTS;
    for(uint32_t base=0;base<primary.total;base+=4096u) {
        uint64_t offset=start+((uint64_t)primary.bitmap+base/4096u)*SECTOR;
        if(dolly_block_read(source,offset,sector,SECTOR).status!=DOLLY_BLOCK_OK)
            return DOLLY_HFS_AUDIT_READ_ERROR;
        uint32_t remaining=primary.total-base;
        if(remaining>4096u)remaining=4096u;
        if(remaining%8u)sector[remaining/8u]&=(unsigned char)bitmap_prefix_mask(remaining%8u);
        uint32_t last=0;
        for(uint32_t b=0;b<(remaining+7u)/8u;++b) {
            unsigned bits=sector[b];
            if(bits) {
                out->allocated_blocks+=bitmap_popcount(bits);
                last=b+1u;
            }
        }
        if(last)
            out->last_allocated_plus_one=base+(last-1u)*8u+
                                         bitmap_last_in_byte(sector[last-1u]);
        if(inline_ok && !(out->issues&DOLLY_HFS_METADATA_MARKED_FREE)) {
            for(unsigned j=0;j<6;++j) {
                const HfsExtent e=primary.inline_extents[j];
                uint32_t lo=e.start>base?e.start:base;
                uint32_t hi=e.start+e.count;
                if(hi>base+remaining)hi=base+remaining;
                if(lo<hi && !bitmap_span_set(sector,lo-base,hi-base)) {
                    out->issues|=DOLLY_HFS_METADATA_MARKED_FREE;
                    break;
                }
            }
        }
    }
    out->allocation_block_bytes=primary.size;
    out->bitmap_sector=primary.bitmap;
    out->allocation_start_sector=primary.first;
    out->recorded_free_blocks=primary.free;
    out->free_blocks=primary.total-out->allocated_blocks;
    out->bitmap_scanned=1;
    if(out->free_blocks!=primary.free)out->issues|=DOLLY_HFS_FREE_COUNT_DIFFERS;
    return out->issues?DOLLY_HFS_AUDIT_ISSUES:DOLLY_HFS_AUDIT_OK;
}

enum { MAX_TREE_DEPTH=8, MAX_TREE_NODES=65536, NODE_DESCRIPTOR=14 };

typedef enum TreeResult {
    TREE_OK, TREE_BAD, TREE_LIMIT, TREE_IO, TREE_CONFLICT
} TreeResult;

enum { HFS_MAX_OVERFLOW_RECORDS=1024, HFS_CATALOG_CNID=4, HFS_BAD_BLOCK_CNID=5,
       HFS_MDB_SPARED_BLOCKS=0x0200, HFS_DATA_FORK=0, HFS_RESOURCE_FORK=255 };

typedef struct HfsOverflow {
    uint32_t file_id;
    uint16_t logical_start;
    unsigned char fork,used;
    unsigned char extents[12];
    uint64_t descriptor;
    uint32_t witness_sector; /* Volume-relative Extents Overflow leaf location. */
} HfsOverflow;

typedef struct HfsOverflowList {
    HfsOverflow *entries;
    uint32_t count,capacity,consumed;
} HfsOverflowList;

static int compare_overflow(const void *left,const void *right) {
    const HfsOverflow *a=left,*b=right;
    if(a->file_id!=b->file_id)return a->file_id<b->file_id?-1:1;
    if(a->fork!=b->fork)return a->fork<b->fork?-1:1;
    if(a->logical_start!=b->logical_start)return a->logical_start<b->logical_start?-1:1;
    return 0;
}

static TreeResult collect_overflow_record(HfsOverflowList *list,const HfsMdb *mdb,
                                         const unsigned char *key,const unsigned char *data,
                                         unsigned length,uint64_t node_offset,
                                         unsigned descriptor_offset) {
    if(key[0]!=7 || length!=12 || list->count>=list->capacity ||
       (key[1]!=HFS_DATA_FORK && key[1]!=HFS_RESOURCE_FORK))return TREE_BAD;
    uint32_t file=u32(key+2);
    /* The Catalog data fork can be resolved once the Extents Overflow
     * tree is fully readable from its MDB extents. The bad-block file
     * is a separate reserved owner; it never has a Catalog record. */
    if(file<16u && file!=HFS_CATALOG_CNID && file!=HFS_BAD_BLOCK_CNID)
        return file?TREE_LIMIT:TREE_BAD;
    if(file<16u && key[1]!=HFS_DATA_FORK)return TREE_BAD;
    uint16_t logical_start=u16(key+6);
    if((!logical_start && file!=HFS_BAD_BLOCK_CNID) || !u16(data+2))return TREE_BAD;
    unsigned hole=0;
    for(unsigned i=0;i<3u;++i) {
        uint32_t first=u16(data+i*4u),count=u16(data+i*4u+2u);
        if(!count) {
            if(first)return TREE_BAD;
            hole=1;
        }else if(hole || first>=mdb->total || count>mdb->total-first)return TREE_BAD;
    }
    HfsOverflow *entry=&list->entries[list->count++];
    *entry=(HfsOverflow){.file_id=file,.logical_start=logical_start,.fork=key[1],
                         .descriptor=node_offset+descriptor_offset};
    if(file==HFS_CATALOG_CNID && node_offset/SECTOR<=UINT32_MAX)
        entry->witness_sector=(uint32_t)(node_offset/SECTOR);
    for(unsigned i=0;i<12u;++i)entry->extents[i]=data[i];
    return TREE_OK;
}

static HfsOverflow *find_overflow(HfsOverflowList *list,uint32_t file_id,
                                  unsigned char fork,uint32_t logical_start) {
    if(logical_start>65535u)return NULL;
    HfsOverflow key={.file_id=file_id,.logical_start=(uint16_t)logical_start,.fork=fork};
    uint32_t first=0,last=list->count;
    while(first<last) {
        uint32_t i=first+(last-first)/2u;
        int order=compare_overflow(&list->entries[i],&key);
        if(!order)return &list->entries[i];
        if(order<0)first=i+1u;
        else last=i;
    }
    return NULL;
}

typedef struct HfsMdbCatalog {
    const unsigned char *mdb;
    uint32_t roots,root_threads,root_files,root_dirs,root_valence,dirs,max_id,blessed_dirs;
    uint32_t alternate_blessing,alternate_blessed_dirs;
} HfsMdbCatalog;

typedef struct HfsClaims {
    const HfsMdb *mdb;
    DollyHfsAudit *report;
    unsigned char *map;
    HfsOverflowList *overflow;
    HfsMdbCatalog *identity;
    DollyHfsResizeExtentFn resize_visit;
    void *resize_context;
} HfsClaims;

static int claim_blocks(HfsClaims *claims,uint32_t start,uint32_t count) {
    for(uint32_t block=start;block<start+count;++block) {
        unsigned bit=0x80u>>(block%8u);
        if(claims->map[block/8u]&bit) {
            claims->report->issues|=DOLLY_HFS_SHARED_ALLOCATION;
            return 0;
        }
        claims->map[block/8u]|=(unsigned char)bit;
    }
    return 1;
}

/* Bad sectors are not user data. Require the volume's spared-block
 * flag, an unbroken virtual fork starting at zero, plus the on-disk
 * allocation bit for every claimed block. Never read the bad block itself. */
static TreeResult claim_spared_blocks(HfsClaims *claims,DollyBlockSource *source,uint64_t start) {
    const int spared=(claims->mdb->attributes&HFS_MDB_SPARED_BLOCKS)!=0;
    uint32_t logical=0,loaded_sector=UINT32_MAX;
    unsigned char bitmap[SECTOR];
    for(uint32_t i=0;i<claims->overflow->count;++i) {
        HfsOverflow *entry=&claims->overflow->entries[i];
        if(entry->file_id!=HFS_BAD_BLOCK_CNID)continue;
        if(!spared || entry->logical_start!=logical || entry->used)return TREE_CONFLICT;
        for(unsigned j=0;j<3u;++j) {
            const uint32_t block=u16(entry->extents+4u*j),count=u16(entry->extents+4u*j+2u);
            if(!count)break;
            if(count>claims->mdb->total-logical || !claim_blocks(claims,block,count))return TREE_CONFLICT;
            for(uint32_t n=block;n<block+count;++n) {
                const uint32_t sector=claims->mdb->bitmap+n/4096u;
                if(sector!=loaded_sector) {
                    if(dolly_block_read(source,start+(uint64_t)sector*SECTOR,bitmap,SECTOR).status!=DOLLY_BLOCK_OK)
                        return TREE_IO;
                    loaded_sector=sector;
                }
                const uint32_t local=n%4096u;
                if(!(bitmap[local/8u]&(0x80u>>(local%8u))))return TREE_CONFLICT;
            }
            logical+=count;
        }
        entry->used=1;
        ++claims->overflow->consumed;
    }
    return spared!=(logical!=0)?TREE_CONFLICT:TREE_OK;
}

static TreeResult claim_fork(HfsClaims *claims,uint32_t file_id,unsigned char fork,
                             const unsigned char *ext,uint32_t logical,
                             uint32_t physical,uint32_t *reported,uint64_t descriptor,
                             uint64_t redundant_start,uint32_t legacy) {
    if(logical>physical || physical%claims->mdb->size)return TREE_BAD;
    uint32_t blocks=0,target=physical/claims->mdb->size;
    if(target>claims->mdb->total)return TREE_BAD;
    for(;;) {
        unsigned empty_seen=0;
        for(unsigned i=0;i<3;++i) {
            uint32_t first=u16(ext+i*4u),count=u16(ext+i*4u+2u);
            if(!count) {
                if(first)return TREE_BAD;
                empty_seen=1;
            }else {
                if(empty_seen || first>=claims->mdb->total || count>claims->mdb->total-first ||
                   count>target-blocks)return TREE_BAD;
                if(!claim_blocks(claims,first,count))return TREE_CONFLICT;
                if(claims->resize_visit &&
                   !claims->resize_visit(claims->resize_context,first,count,descriptor+i*4u,
                       !blocks && legacy==first ? redundant_start : 0u))return TREE_LIMIT;
                blocks+=count;
            }
        }
        if(blocks==target)break;
        HfsOverflow *extra=find_overflow(claims->overflow,file_id,fork,blocks);
        if(!extra || extra->used || empty_seen) {
            claims->report->issues|=DOLLY_HFS_BAD_OVERFLOW_RECORD;
            return TREE_CONFLICT;
        }
        extra->used=1;
        ++claims->overflow->consumed;
        ext=extra->extents;
        descriptor=extra->descriptor;
    }
    *reported+=blocks;
    return TREE_OK;
}

static int match_volume_name(const HfsMdbCatalog *c,const unsigned char *name,unsigned len) {
    return len && len<28u && len==c->mdb[36] && !memcmp(name,c->mdb+37,len);
}

static int match_mdb_catalog(HfsMdbCatalog *c,const unsigned char *key,
                             const unsigned char *record) {
    const uint32_t parent=u32(key+2);
    if(record[0]==3u && parent==2u) {
        ++c->root_threads;
        return u32(record+10)==1u && match_volume_name(c,record+15,record[14]);
    }
    if(record[0]==3u || record[0]==4u)return 1;
    const uint32_t id=u32(record+(record[0]==1u?6u:20u));
    if(id==2u || parent==1u) {
        ++c->roots;
        if(record[0]==1u)c->root_valence=u16(record+4);
        return id==2u && parent==1u && record[0]==1u && match_volume_name(c,key+7,key[6]);
    }
    if(id<16u || parent<2u)return 0;
    if(id>c->max_id)c->max_id=id;
    if(id==u32(c->mdb+92)) {
        if(record[0]!=1u)return 0;
        ++c->blessed_dirs;
    }
    if(id==c->alternate_blessing) {
        if(record[0]!=1u)return 0;
        ++c->alternate_blessed_dirs;
    }
    if(record[0]==1u) {
        ++c->dirs;
        if(parent==2u)++c->root_dirs;
    } else if(parent==2u)++c->root_files;
    return 1;
}

static TreeResult catalog_claim(HfsClaims *claims,const unsigned char *key,
                                 const unsigned char *record,unsigned length,uint64_t at) {
    if(key[0]<6u || key[6]>31u)return TREE_BAD;
    if(record[0]==3u || record[0]==4u) {
        if(length!=46u || key[6] || key[0]>7u || record[14]>31u)return TREE_BAD;
        return !claims->identity || match_mdb_catalog(claims->identity,key,record)?TREE_OK:TREE_BAD;
    }
    unsigned name_key_bytes=6u+key[6];
    /* Some writers include the even-byte alignment pad in the key length. */
    if(key[0]!=name_key_bytes && key[0]!=(name_key_bytes|1u))return TREE_BAD;
    if(record[0]==1u) {
        if(length!=70u || !key[6])return TREE_BAD;
        return !claims->identity || match_mdb_catalog(claims->identity,key,record)?TREE_OK:TREE_BAD;
    }
    if(record[0]!=2u || length!=102u || !key[6] || u32(record+20)<16u)return TREE_BAD;
    if(claims->identity && !match_mdb_catalog(claims->identity,key,record))return TREE_BAD;
    ++claims->report->catalog_files;
    uint32_t file_id=u32(record+20);
    TreeResult r=claim_fork(claims,file_id,HFS_DATA_FORK,record+74,u32(record+26),u32(record+30),
                            &claims->report->data_blocks,at+74u,at+24u,u16(record+24u));
    if(r!=TREE_OK)return r;
    return claim_fork(claims,file_id,HFS_RESOURCE_FORK,record+86,u32(record+36),u32(record+40),
                      &claims->report->resource_blocks,at+86u,at+34u,u16(record+34u));
}

enum { HFS_GRAPH_MAX_RECORDS=8192 };
typedef struct HfsGraphEntry {
    uint64_t sector_offset;
    uint32_t id,parent;
    uint16_t recorded_children,children,field,slot;
    uint32_t ordinal;
    unsigned char type,len,state,thread_expected;
    unsigned char name[31];
} HfsGraphEntry;

typedef struct HfsCatalogGraph {
    HfsGraphEntry *entries;
    uint32_t count,capacity,bad_id;
    DollyHfsCatalogGraphStatus issue;
} HfsCatalogGraph;

static TreeResult collect_graph_record(HfsCatalogGraph *g,const unsigned char *key,
                                        const unsigned char *record,unsigned length,
                                        uint64_t node_at,unsigned record_at,unsigned slot) {
    if(key[0]<6u) {
        g->issue=DOLLY_HFS_GRAPH_BAD_RECORD;
        return TREE_BAD;
    }
    const unsigned type=record[0];
    const uint32_t key_id=u32(key+2);
    const unsigned key_length=key[0],name_length=key[6];
    if(key_length<6u || name_length>31u || name_length>key_length-6u ||
       key_length-(6u+name_length)>1u || type<1u || type>4u)goto invalid;
    if(g->count>=g->capacity)return TREE_LIMIT;
    HfsGraphEntry *entry=&g->entries[g->count];
    entry->type=(unsigned char)type;
    entry->ordinal=g->count;
    entry->slot=(uint16_t)slot;
    entry->sector_offset=node_at;
    if(type<=2u) {
        if(length!=(type==1u?70u:102u) || !name_length)goto invalid;
        entry->id=u32(record+(type==1u?6u:20u));
        entry->parent=key_id;
        /* Classic HFS: directories always have a thread; files only
         * require one when the file record's thread bit is set. */
        entry->thread_expected=(unsigned char)(type==1u || (record[2]&0x02u));
        if(type==1u) {
            entry->recorded_children=u16(record+4);
            entry->sector_offset=node_at;
            entry->field=(uint16_t)(record_at+4u);
        }
        entry->len=(unsigned char)name_length;
        memcpy(entry->name,key+7,name_length);
    } else {
        if(length!=46u || name_length || !record[14] || record[14]>31u)goto invalid;
        entry->id=key_id;
        entry->parent=u32(record+10);
        entry->len=record[14];
        memcpy(entry->name,record+15,entry->len);
    }
    ++g->count;
    return TREE_OK;
invalid:
    g->bad_id=key_id;
    g->issue=DOLLY_HFS_GRAPH_BAD_RECORD;
    return TREE_BAD;
}
typedef struct TreeScan {
    DollyBlockSource *source;
    const HfsMdb *mdb;
    uint64_t volume,node_at,previous_leaf_at;
    const HfsExtent *extents;
    unsigned extent_count; /* Zero for the normal three MDB extents. */
    uint32_t total, leaf_records, first_leaf, last_leaf;
    uint32_t observed_records, previous_leaf, next_leaf;
    unsigned max_key;
    unsigned char *visited;
    HfsClaims *claims;
    HfsCatalogGraph *graph;
    HfsOverflowList *overflow;
    DollyHfsLeafLink *link;
    int catalog_order,extent_order,extent_key_seen;
    HfsOverflow previous_extent_key;
    DollyHfsIndexPatch *index_patch;
    DollyHfsLeafHeaderPatch *leaf_count, *leaf_anchor, *tree_header;
    uint32_t observed_first_leaf;
    DollyHfsNodeMapPatch *node_map;
    unsigned char node[SECTOR];
} TreeScan;

static TreeResult read_node(TreeScan *t,uint32_t number) {
    if(number>=t->total)return TREE_BAD;
    uint32_t per_block=t->mdb->size/SECTOR;
    uint32_t block=number/per_block;
    for(unsigned i=0;i<(t->extent_count?t->extent_count:3u);++i) {
        HfsExtent e=t->extents[i];
        if(block<e.count) {
            uint64_t sector=t->mdb->first+(uint64_t)(e.start+block)*per_block+number%per_block;
            t->node_at=t->volume+sector*SECTOR;
            return dolly_block_read(t->source,t->node_at,t->node,SECTOR).status
                ==DOLLY_BLOCK_OK?TREE_OK:TREE_IO;
        }
        block-=e.count;
    }
    return TREE_LIMIT;
}

static unsigned record_offset(const unsigned char *node,unsigned record) {
    return u16(node+SECTOR-2u*(record+1u));
}

static int record_table_valid(const unsigned char *node,unsigned records) {
    if(!records || records>(SECTOR-NODE_DESCRIPTOR-2u)/4u ||
       record_offset(node,0)!=NODE_DESCRIPTOR)return 0;
    unsigned prev=NODE_DESCRIPTOR;
    unsigned end=SECTOR-2u*(records+1u);
    for(unsigned i=1;i<=records;++i) {
        unsigned offset=record_offset(node,i);
        if(offset<=prev || offset>end || offset%2u)return 0;
        prev=offset;
    }
    return 1;
}

static int record_leaf_link(TreeScan *t,uint64_t offset,unsigned field,
                            uint32_t observed,uint32_t expected) {
    if(!t->link || t->link->offset || !offset)return 0;
    *t->link=(DollyHfsLeafLink){offset,observed,expected,field};
    return 1;
}

typedef struct HfsSemanticKey {
    uint64_t sector;
    unsigned field,length,available;
    uint32_t node;
    unsigned char bytes[36];
} HfsSemanticKey;

static int semantic_key(const TreeScan *t,unsigned record,HfsSemanticKey *out) {
    const unsigned at=record_offset(t->node,record),end=record_offset(t->node,record+1u);
    const unsigned char *p=t->node+at;
    const unsigned key=p[0];
    if(!key || key>t->max_key || at+((key+2u)&~1u)>=end)return 0;
    out->sector=t->node_at;
    out->field=at+2u;
    out->available=0;
    if(t->max_key==7u) {
        if(key!=7u)return 0;
        out->field=at+1u;
        out->length=7u;
        memcpy(out->bytes,p+1u,7u);
    } else {
        const int fixed=t->index_patch && t->node[8]==0u && t->node[9]==2u &&
                        key==37u && end-at==42u;
        if(key<6u)return 0;
        if(p[6]>31u || p[6]>key-6u) {
            if(!fixed)return 0;
            out->length=0;
        } else out->length=5u+p[6];
        out->available=fixed?sizeof(out->bytes):out->length;
        memcpy(out->bytes,p+2u,out->available);
    }
    return 1;
}

static TreeResult visit_node(TreeScan *t,uint32_t number,unsigned depth,const HfsSemanticKey *separator) {
    if(!number || number>=t->total)return TREE_BAD;
    unsigned bit=1u<<(number%8u);
    if(t->visited[number/8u]&bit)return TREE_BAD;
    t->visited[number/8u]|=(unsigned char)bit;
    TreeResult r=read_node(t,number);
    if(r!=TREE_OK)return r;
    unsigned records=u16(t->node+10);
    if(t->node[8]!=(depth==1?255u:0u) || t->node[9]!=depth ||
       !record_table_valid(t->node,records))return TREE_BAD;
    if(separator) {
        HfsSemanticKey first;
        /* Require exact key equality after removing padding. This is a
         * deliberately stricter repair gate than ordinary topology audit;
         * it does not guess separators or collate unfamiliar scripts. */
        if(!semantic_key(t,0,&first))return TREE_BAD;
        const int different_length=first.length!=separator->length;
        if(different_length && (t->max_key!=37u || separator->available!=36u))return TREE_BAD;
        if(different_length || memcmp(first.bytes,separator->bytes,first.length)) {
            DollyHfsIndexPatch *p=t->index_patch;
            /* The leaf must also be confirmed by header, chain and graph.
             * Leave upper index levels and record sizes untouched. */
            if(!p || p->sector || depth!=1u || !separator->sector)return TREE_BAD;
            p->sector=separator->sector;
            p->logical_sector=separator->node;
            p->field=separator->field;
            p->length=first.length;
            memcpy(p->before,separator->bytes,p->length);
            memcpy(p->after,first.bytes,p->length);
        }
    }
    if(depth==1) {
        uint32_t forward=u32(t->node),back=u32(t->node+4);
        /* Root index traversal determines the order. The header must
         * still name this first leaf. Later forward pointers belong to
         * the previous leaf; cross-check both directions independently. */
        if((!t->leaf_count && records>t->leaf_records-t->observed_records) ||
           (!t->leaf_anchor && !t->previous_leaf && number!=t->first_leaf) ||
           (!t->link && forward>=t->total))return TREE_BAD;
        if(t->previous_leaf && number!=t->next_leaf &&
           !record_leaf_link(t,t->previous_leaf_at,0u,t->next_leaf,number))
            return TREE_BAD;
        if(back!=t->previous_leaf &&
           !record_leaf_link(t,t->node_at,4u,back,t->previous_leaf))
            return TREE_BAD;
        if(!t->previous_leaf)t->observed_first_leaf=number;
        t->previous_leaf=number;
        t->previous_leaf_at=t->node_at;
        t->next_leaf=forward;
        t->observed_records+=records;
    }
    for(unsigned i=0;i<records;++i) {
        /* Recursion reuses one scratch sector; reacquire the parent on return. */
        if(depth!=1 && i) {
            r=read_node(t,number);
            if(r!=TREE_OK)return r;
            if(t->node[8]!=0 || t->node[9]!=depth || u16(t->node+10)!=records ||
               !record_table_valid(t->node,records))return TREE_BAD;
        }
        unsigned start=record_offset(t->node,i),end=record_offset(t->node,i+1u);
        unsigned key=t->node[start],payload=start+((key+2u)&~1u);
        if(!key || key>t->max_key || payload>=end)return TREE_BAD;
        if(depth!=1) {
            if(end-payload!=4u)return TREE_BAD;
            uint32_t child=u32(t->node+payload);
            HfsSemanticKey child_key;
            const int prove=t->link || t->node_map || t->catalog_order || t->extent_order;
            if(prove && !semantic_key(t,i,&child_key))return TREE_BAD;
            child_key.node=number;
            r=visit_node(t,child,depth-1u,prove?&child_key:NULL);
            if(r!=TREE_OK)return r;
        }else if(t->claims) {
            r=catalog_claim(t->claims,t->node+start,t->node+payload,end-payload,t->node_at-t->volume+payload);
            if(r!=TREE_OK) {
                if(r==TREE_BAD)t->claims->report->issues|=DOLLY_HFS_BAD_CATALOG_RECORD;
                return r;
            }
        }else if(t->graph) {
            r=collect_graph_record(t->graph,t->node+start,t->node+payload,end-payload,
                                   t->node_at,payload,i);
            if(r!=TREE_OK)return r;
        }else if(t->extent_order) {
            const unsigned char *p=t->node+start;
            if(key!=7u || end-payload!=12u ||
               (p[1]!=HFS_DATA_FORK && p[1]!=HFS_RESOURCE_FORK))return TREE_BAD;
            const HfsOverflow current={.fork=p[1],.file_id=u32(p+2),.logical_start=u16(p+6)};
            if(!current.file_id || (t->extent_key_seen &&
                 compare_overflow(&t->previous_extent_key,&current)>=0))return TREE_BAD;
            t->previous_extent_key=current;
            t->extent_key_seen=1;
        }else if(t->overflow) {
            r=collect_overflow_record(t->overflow,t->mdb,t->node+start,t->node+payload,end-payload,
                                      t->node_at-t->volume,payload);
            if(r!=TREE_OK)return r;
        }
    }
    return TREE_OK;
}

static int map_used(const TreeScan *t,uint32_t node) {
    return (t->visited[node/8u]&(1u<<(node%8u)))!=0;
}

static int record_tree_header(TreeScan *t,uint64_t at,unsigned field,uint32_t old,uint32_t expected) {
    if(!t->tree_header || t->tree_header->header || !at || old==expected)return 0;
    *t->tree_header=(DollyHfsLeafHeaderPatch){at,old,expected,field};
    return 1;
}

static TreeResult prove_tree_map(TreeScan *t) {
    TreeResult r=read_node(t,0);
    if(r!=TREE_OK)return r;
    /* Classic HFS: descriptor, 106-byte header, 128-byte reserved
     * record, then 256 map bytes. Linked map nodes extend that bitmap. */
    if(u32(t->node+4) || u16(t->node+10)!=3 || t->node[8]!=1 || t->node[9] ||
       !record_table_valid(t->node,3) || record_offset(t->node,1)!=120u ||
       record_offset(t->node,2)!=DOLLY_HFS_NODE_MAP_START ||
       record_offset(t->node,3)!=DOLLY_HFS_NODE_MAP_START+DOLLY_HFS_NODE_MAP_BYTES ||
       (u32(t->node+NODE_DESCRIPTOR+22)!=t->total && !t->tree_header))return TREE_BAD;
    const uint64_t header_at=t->node_at;
    const uint32_t recorded_free=u32(t->node+NODE_DESCRIPTOR+26);
    uint32_t coverage=DOLLY_HFS_NODE_MAP_BYTES*8u;
    enum { MAX_MAP_NODES=1+MAX_TREE_NODES/((DOLLY_HFS_MAP_NODE_PADDED_END-DOLLY_HFS_MAP_NODE_START)*8u) };
    uint32_t chain[MAX_MAP_NODES+1u]={0},next=u32(t->node);
    uint16_t lengths[MAX_MAP_NODES+1u]={DOLLY_HFS_NODE_MAP_BYTES};
    unsigned segments=1;
    t->visited[0]|=1u; /* The header is always allocated. */
    while(coverage<t->total) {
        if(!next || next>=t->total || segments>MAX_MAP_NODES || map_used(t,next))
            return TREE_BAD; /* Cycle, tree-node collision or missing map. */
        r=read_node(t,next);
        if(r!=TREE_OK)return r;
        const unsigned end=record_offset(t->node,1);
        const uint32_t back=u32(t->node+4);
        if(t->node[8]!=2u || t->node[9] || u16(t->node+10)!=1u ||
           record_offset(t->node,0)!=DOLLY_HFS_MAP_NODE_START ||
           (end!=DOLLY_HFS_MAP_NODE_END && end!=DOLLY_HFS_MAP_NODE_PADDED_END) ||
           (back && back!=chain[segments-1u]))return TREE_BAD;
        t->visited[next/8u]|=(unsigned char)(1u<<(next%8u));
        chain[segments]=next;
        lengths[segments]=(uint16_t)(end-DOLLY_HFS_MAP_NODE_START);
        coverage+=(uint32_t)lengths[segments++]*8u;
        next=u32(t->node);
    }
    if(next)return TREE_BAD; /* Extra map nodes are not needed for this tree. */
    uint32_t used=0,base=0;
    for(unsigned i=0;i<segments;++i) {
        r=read_node(t,chain[i]);
        if(r!=TREE_OK)return r;
        if(u32(t->node)!=(i+1u<segments?chain[i+1u]:0u))return TREE_BAD;
        const unsigned from=i?DOLLY_HFS_MAP_NODE_START:DOLLY_HFS_NODE_MAP_START;
        if(i && (t->node[8]!=2u || t->node[9] || u16(t->node+10)!=1u ||
                 record_offset(t->node,0)!=from ||
                 record_offset(t->node,1)!=from+lengths[i] ||
                 (u32(t->node+4) && u32(t->node+4)!=chain[i-1u])))return TREE_BAD;
        if(!i && (t->node[8]!=1u || t->node[9] || u16(t->node+10)!=3u ||
                  record_offset(t->node,2)!=from || record_offset(t->node,3)!=from+lengths[i] ||
                  recorded_free!=u32(t->node+NODE_DESCRIPTOR+26)))return TREE_BAD;
        int captured=0;
        for(uint32_t bit=0;bit<(uint32_t)lengths[i]*8u && base+bit<t->total;++bit) {
            const unsigned mask=0x80u>>(bit%8u),at=from+bit/8u;
            if(map_used(t,base+bit)) {
                ++used;
                if(t->node[at]&mask)continue;
                if(!captured) {
                    if(!t->node_map || t->node_map->offset || !t->node_at)return TREE_BAD;
                    t->node_map->offset=t->node_at;
                    memcpy(t->node_map->before,t->node,SECTOR);
                    memcpy(t->node_map->after,t->node,SECTOR);
                    captured=1;
                }
                t->node_map->after[at]|=(unsigned char)mask;
            } else if(t->node[at]&mask)return TREE_BAD; /* Keep unknown allocated nodes. */
        }
        base+=(uint32_t)lengths[i]*8u;
    }
    return recorded_free==t->total-used ||
        record_tree_header(t,header_at,40u,recorded_free,t->total-used)?TREE_OK:TREE_BAD;
}

static TreeResult audit_tree(TreeScan *t,uint32_t file_bytes,uint32_t *leaf_records) {
    if(file_bytes<SECTOR || file_bytes%SECTOR)return TREE_BAD;
    t->total=file_bytes/SECTOR;
    TreeResult r=read_node(t,0);
    if(r!=TREE_OK)return r;
    if(t->node[8]!=1 || t->node[9] || u16(t->node+10)!=3 ||
       !record_table_valid(t->node,3) || record_offset(t->node,1)!=120u)
        return TREE_BAD;
    const unsigned char *h=t->node+NODE_DESCRIPTOR;
    unsigned depth=u16(h);
    uint32_t root=u32(h+2);
    t->leaf_records=u32(h+6);
    const uint64_t header_at=t->node_at;
    t->first_leaf=u32(h+10);
    t->last_leaf=u32(h+14);
    if(u16(h+18)!=SECTOR || u16(h+20)!=t->max_key ||
       (u32(h+22)!=t->total &&
        !record_tree_header(t,header_at,36u,u32(h+22),t->total)) ||
       (u32(h+26)>=t->total && !t->tree_header) ||
       depth>MAX_TREE_DEPTH)return TREE_BAD;
    if(depth==1u && t->first_leaf && t->first_leaf==t->last_leaf &&
       t->first_leaf<t->total && root!=t->first_leaf &&
       record_tree_header(t,header_at,16u,root,t->first_leaf))root=t->first_leaf;
    if(!depth) {
        if(root || t->leaf_records || t->first_leaf || t->last_leaf)return TREE_BAD;
        if(!t->node_map && !t->tree_header)return TREE_OK;
    } else if(!root || root>=t->total || (!t->leaf_count && !t->leaf_records) ||
              (!t->leaf_anchor && (!t->first_leaf || t->first_leaf>=t->total ||
                                   !t->last_leaf || t->last_leaf>=t->total)))
        return TREE_BAD;
    if(t->total>MAX_TREE_NODES)return TREE_LIMIT;
    t->visited=calloc((t->total+7u)/8u,1);
    if(!t->visited)return TREE_LIMIT;
    r=depth?visit_node(t,root,depth,NULL):TREE_OK;
    if(r==TREE_OK &&
       ((!t->leaf_anchor && t->previous_leaf!=t->last_leaf) ||
        (t->next_leaf && !record_leaf_link(t,t->previous_leaf_at,0u,t->next_leaf,0u))))
        r=TREE_BAD;
    if(r==TREE_OK && t->observed_records!=t->leaf_records) {
        if(!t->leaf_count || t->leaf_count->header || !header_at || !t->observed_records)
            r=TREE_BAD;
        else
            *t->leaf_count=(DollyHfsLeafHeaderPatch){header_at,t->leaf_records,t->observed_records,20u};
    }
    if(r==TREE_OK && t->leaf_anchor) {
        const int head=t->first_leaf!=t->observed_first_leaf;
        const int tail=t->last_leaf!=t->previous_leaf;
        /* The rooted order and both leaf pointers agreed without these fields. */
        if(head || tail) {
            if((head && tail) || t->leaf_anchor->header || !header_at || !t->observed_records)
                r=TREE_BAD;
            else
                *t->leaf_anchor=(DollyHfsLeafHeaderPatch){header_at,
                    head?t->first_leaf:t->last_leaf,
                    head?t->observed_first_leaf:t->previous_leaf,head?24u:28u};
        }
    }
    if(r==TREE_OK && (t->node_map || t->tree_header))r=prove_tree_map(t);
    free(t->visited);
    if(r!=TREE_OK)return r;
    *leaf_records=t->observed_records;
    return TREE_OK;
}

/* Read the directly addressed overflow tree, never guess extents for
 * the tree itself. Key order compares unsigned file ID, fork, then FABN. */
static DollyHfsAuditStatus check_extent_index(DollyBlockSource *source,uint64_t start,
                                               uint64_t bytes,DollyHfsIndexPatch *patch) {
    DollyHfsAudit basic;
    const DollyHfsAuditStatus status=dolly_hfs_audit(source,start,bytes,&basic);
    if(status!=DOLLY_HFS_AUDIT_OK && status!=DOLLY_HFS_AUDIT_ISSUES)return status;
    if(basic.issues&(DOLLY_HFS_BAD_PRIMARY|DOLLY_HFS_BAD_INLINE_EXTENTS|
                     DOLLY_HFS_MDB_LAYOUT_DIFFERS|DOLLY_HFS_NOT_CLEANLY_UNMOUNTED))
        return DOLLY_HFS_AUDIT_INVALID_SPAN;
    unsigned char sector[SECTOR];
    HfsMdb mdb={0};
    if(dolly_block_read(source,start+2u*SECTOR,sector,SECTOR).status!=DOLLY_BLOCK_OK)
        return DOLLY_HFS_AUDIT_READ_ERROR;
    if(!read_mdb(sector,bytes/SECTOR,&mdb) || !inline_extents_valid(&mdb))
        return DOLLY_HFS_AUDIT_INVALID_SPAN;
    const uint64_t inline_blocks=(uint64_t)mdb.inline_extents[0].count+
        mdb.inline_extents[1].count+mdb.inline_extents[2].count;
    if(inline_blocks*mdb.size<mdb.tree_bytes[0])return DOLLY_HFS_AUDIT_INVALID_SPAN;
    TreeScan scan={.source=source,.mdb=&mdb,.volume=start,.extents=mdb.inline_extents,
                   .max_key=7u,.extent_order=1,.index_patch=patch};
    uint32_t records=0;
    const TreeResult r=audit_tree(&scan,mdb.tree_bytes[0],&records);
    return r==TREE_OK?DOLLY_HFS_AUDIT_OK:r==TREE_IO?DOLLY_HFS_AUDIT_READ_ERROR:
           r==TREE_LIMIT?DOLLY_HFS_AUDIT_INVALID_SPAN:DOLLY_HFS_AUDIT_ISSUES;
}

DollyHfsAuditStatus dolly_hfs_audit_extent_index(DollyBlockSource *source,uint64_t start,uint64_t bytes) {
    return check_extent_index(source,start,bytes,NULL);
}

int dolly_hfs_find_extent_separator(DollyBlockSource *source,uint64_t bytes,DollyHfsIndexPatch *patch) {
    if(!patch)return 0;
    *patch=(DollyHfsIndexPatch){0};
    return check_extent_index(source,0,bytes,patch)==DOLLY_HFS_AUDIT_OK && patch->sector;
}

static TreeResult load_overflow(DollyBlockSource *,uint64_t,const HfsMdb *,
                                uint32_t,HfsOverflowList *);

static int catalog_needs_overflow(const HfsMdb *v) {
    const uint32_t inline_blocks=(uint32_t)v->inline_extents[3].count+
        v->inline_extents[4].count+v->inline_extents[5].count;
    return (uint64_t)inline_blocks*v->size<v->tree_bytes[1];
}

/* Assemble the catalog's logical block sequence from the complete,
 * independent Extents Overflow tree. Returned runs are owned by the
 * caller; NULL means the three MDB extents already cover the fork. */
static TreeResult catalog_extents(const HfsMdb *v,HfsOverflowList *overflow,
                                   HfsExtent **out,unsigned *out_count) {
    *out=NULL;
    *out_count=0;
    if(!catalog_needs_overflow(v))return TREE_OK;
    if(!v->inline_extents[5].count || !overflow->count)return TREE_CONFLICT;
    const unsigned capacity=3u+3u*overflow->count;
    HfsExtent *runs=malloc(capacity*sizeof(*runs));
    if(!runs)return TREE_LIMIT;
    unsigned count=3u,consumed=0;
    uint32_t blocks=0;
    for(unsigned i=0;i<3;++i) {
        runs[i]=v->inline_extents[3u+i];
        blocks+=runs[i].count;
    }
    const uint32_t required=(uint32_t)(((uint64_t)v->tree_bytes[1]+v->size-1u)/v->size);
    TreeResult r=TREE_CONFLICT;
    while(blocks<required) {
        HfsOverflow *extra=find_overflow(overflow,HFS_CATALOG_CNID,HFS_DATA_FORK,blocks);
        if(!extra || extra->used || count+3u>capacity)goto fail;
        unsigned full=1;
        for(unsigned i=0;i<3;++i) {
            const HfsExtent e={u16(extra->extents+i*4u),u16(extra->extents+i*4u+2u)};
            if(!e.count){full=0;break;}
            if(e.count>v->total-blocks)goto fail;
            for(unsigned j=0;j<count+3u;++j) {
                const HfsExtent f=j<3u?v->inline_extents[j]:runs[j-3u];
                if(f.count && e.start<f.start+f.count && f.start<e.start+e.count)goto fail;
            }
            runs[count++]=e;
            blocks+=e.count;
        }
        if(!full && blocks<required)goto fail;
        extra->used=1;
        ++consumed;
    }
    /* Reject unused Catalog records instead of making up ownership
     * after the logical end. */
    for(unsigned i=0;i<overflow->count;++i)
        if(overflow->entries[i].file_id==HFS_CATALOG_CNID && !overflow->entries[i].used)goto fail;
    overflow->consumed+=consumed;
    *out=runs;
    *out_count=count;
    return TREE_OK;
fail:
    free(runs);
    return r;
}

static DollyHfsAuditStatus audit_trees(DollyBlockSource *source,uint64_t start,
                                      uint64_t bytes,DollyHfsAudit *out,int claims_only,
                                      DollyHfsLeafLink *link,DollyHfsNodeMapPatch *node_map) {
    DollyHfsAuditStatus status=dolly_hfs_audit(source,start,bytes,out);
    if(status!=DOLLY_HFS_AUDIT_OK && status!=DOLLY_HFS_AUDIT_ISSUES)return status;
    const unsigned bad_layout=DOLLY_HFS_BAD_PRIMARY | DOLLY_HFS_BAD_INLINE_EXTENTS |
                              DOLLY_HFS_MDB_LAYOUT_DIFFERS;
    if((out->issues&bad_layout) || (!claims_only && (out->issues&DOLLY_HFS_METADATA_MARKED_FREE))) {
        out->issues|=DOLLY_HFS_TREE_CHECK_INCOMPLETE;
        return DOLLY_HFS_AUDIT_ISSUES;
    }
    unsigned char mdb[SECTOR];
    HfsMdb v={0};
    if(dolly_block_read(source,start+2u*SECTOR,mdb,SECTOR).status!=DOLLY_BLOCK_OK)
        return DOLLY_HFS_AUDIT_READ_ERROR;
    if(!read_mdb(mdb,bytes/SECTOR,&v) || !inline_extents_valid(&v))
        return DOLLY_HFS_AUDIT_READ_ERROR;
    for(unsigned i=0;i<2;++i) {
        HfsOverflowList overflow={0};
        HfsExtent *catalog=NULL;
        unsigned extent_count=0;
        TreeResult r=TREE_OK;
        if(i && catalog_needs_overflow(&v)) {
            if(!(out->trees_checked&1u))r=TREE_LIMIT;
            else r=load_overflow(source,start,&v,out->tree_leaf_records[0],&overflow);
            if(r==TREE_OK)r=catalog_extents(&v,&overflow,&catalog,&extent_count);
            if(r==TREE_BAD || r==TREE_CONFLICT)out->issues|=DOLLY_HFS_BAD_OVERFLOW_RECORD;
        }
        TreeScan scan={.source=source,.mdb=&v,.volume=start,
                      .extents=catalog?catalog:v.inline_extents+3u*i,.extent_count=extent_count,
                      .max_key=i?37u:7u,.link=link,.node_map=node_map};
        if(r==TREE_OK)r=audit_tree(&scan,v.tree_bytes[i],&out->tree_leaf_records[i]);
        free(catalog);
        free(overflow.entries);
        if(r==TREE_IO)return DOLLY_HFS_AUDIT_READ_ERROR;
        if(r==TREE_LIMIT)out->issues|=DOLLY_HFS_TREE_CHECK_INCOMPLETE;
        else if(r!=TREE_OK)out->issues|=i?DOLLY_HFS_BAD_CATALOG_TREE:DOLLY_HFS_BAD_EXTENTS_TREE;
        else out->trees_checked|=1u<<i;
    }
    return out->issues?DOLLY_HFS_AUDIT_ISSUES:DOLLY_HFS_AUDIT_OK;
}

DollyHfsAuditStatus dolly_hfs_audit_trees(DollyBlockSource *source,uint64_t start,
                                         uint64_t bytes,DollyHfsAudit *out) {
    return audit_trees(source,start,bytes,out,0,NULL,NULL);
}

int dolly_hfs_find_leaf_link(DollyBlockSource *source,uint64_t bytes,DollyHfsLeafLink *patch) {
    DollyHfsAudit audit;
    if(!patch)return 0;
    *patch=(DollyHfsLeafLink){0};
    return audit_trees(source,0,bytes,&audit,0,patch,NULL)==DOLLY_HFS_AUDIT_OK &&
           audit.trees_checked==3u && patch->offset;
}

int dolly_hfs_prove_node_maps(DollyBlockSource *source,uint64_t bytes,DollyHfsNodeMapPatch *patch) {
    DollyHfsAudit audit;
    if(!patch)return 0;
    *patch=(DollyHfsNodeMapPatch){0};
    if(audit_trees(source,0,bytes,&audit,0,NULL,patch)==DOLLY_HFS_AUDIT_OK &&
       audit.trees_checked==3u)return 1;
    patch->offset=0;
    return 0;
}

int dolly_hfs_verify_node_maps(DollyBlockSource *source,uint64_t bytes) {
    DollyHfsNodeMapPatch *maps=malloc(sizeof(*maps));
    const int ok=maps && dolly_hfs_prove_node_maps(source,bytes,maps) && !maps->offset;
    free(maps);
    return ok;
}

int dolly_hfs_find_leaf_header_patch(DollyBlockSource *source,uint64_t bytes,int anchor,
                                     DollyHfsLeafHeaderPatch *patch) {
    DollyHfsAudit basic;
    unsigned char sector[SECTOR];
    HfsMdb mdb={0};
    if(!patch)return 0;
    *patch=(DollyHfsLeafHeaderPatch){0};
    if(dolly_hfs_audit(source,0,bytes,&basic)!=DOLLY_HFS_AUDIT_OK ||
       dolly_block_read(source,2u*SECTOR,sector,SECTOR).status!=DOLLY_BLOCK_OK ||
       !read_mdb(sector,bytes/SECTOR,&mdb) || !inline_extents_valid(&mdb))return 0;
    DollyHfsLeafHeaderPatch found={0};
    const int fragmented=catalog_needs_overflow(&mdb);
    uint32_t overflow_records=0;
    /* If the Catalog depends on the Extents Overflow tree, prove that
     * tree independently, without a proposed header correction. */
    for(unsigned i=0;i<2;++i) {
        HfsOverflowList overflow={0};
        HfsExtent *catalog=NULL;
        unsigned extent_count=0;
        TreeResult r=TREE_OK;
        if(i && fragmented) {
            r=load_overflow(source,0,&mdb,overflow_records,&overflow);
            if(r==TREE_OK)r=catalog_extents(&mdb,&overflow,&catalog,&extent_count);
        }
        const int allow_candidate=i || !fragmented;
        TreeScan scan={.source=source,.mdb=&mdb,
                       .extents=catalog?catalog:mdb.inline_extents+3u*i,.extent_count=extent_count,
                       .max_key=i?37u:7u,.catalog_order=i!=0u,.extent_order=i==0u,
                       .leaf_count=allow_candidate && anchor==0?&found:NULL,
                       .leaf_anchor=allow_candidate && anchor==1?&found:NULL,
                       .tree_header=allow_candidate && anchor==2?&found:NULL};
        uint32_t records=0;
        if(r==TREE_OK)r=audit_tree(&scan,mdb.tree_bytes[i],&records);
        free(catalog);
        free(overflow.entries);
        if(r!=TREE_OK)return 0;
        if(!i)overflow_records=records;
    }
    *patch=found;
    return found.header!=0;
}

static int graph_by_id(const void *pa,const void *pb) {
    const HfsGraphEntry *a=pa,*b=pb;
    if(a->id!=b->id)return a->id>b->id?1:-1;
    return (int)a->type-(int)b->type;
}

static HfsGraphEntry *graph_find(const HfsCatalogGraph *g,uint32_t id) {
    uint32_t lo=0,hi=g->count;
    while(lo<hi) {
        const uint32_t mid=lo+(hi-lo)/2u;
        if(g->entries[mid].id<id)lo=mid+1u;
        else hi=mid;
    }
    return lo<g->count && g->entries[lo].id==id && g->entries[lo].type<=2u?&g->entries[lo]:NULL;
}

static unsigned graph_ascii_fold(unsigned c) {
    return c>='A' && c<='Z'?c+('a'-'A'):c;
}

static int graph_by_sibling_name(const void *pa,const void *pb) {
    const HfsGraphEntry *a=pa,*b=pb;
    if((a->type>2u)!=(b->type>2u))return a->type>2u?1:-1;
    if(a->parent!=b->parent)return a->parent>b->parent?1:-1;
    const unsigned limit=a->len<b->len?a->len:b->len;
    for(unsigned i=0;i<limit;++i) {
        const unsigned x=graph_ascii_fold(a->name[i]),y=graph_ascii_fold(b->name[i]);
        if(x!=y)return x>y?1:-1;
    }
    return (int)a->len-(int)b->len;
}

static int graph_unique_ascii_siblings(HfsCatalogGraph *g) {
    for(uint32_t i=0;i<g->count;++i) {
        const HfsGraphEntry *entry=&g->entries[i];
        if(entry->type>2u)continue;
        /* Sufficient-only subset for writing; diagnostic still accepts
         * byte-exact threads in any script. Do not infer Mac CE ordering. */
        for(unsigned j=0;j<entry->len;++j) {
            const unsigned c=graph_ascii_fold(entry->name[j]);
            if(!((c>='a' && c<='z') || (c>='0' && c<='9') || c==' ' ||
                 c=='.' || c=='-' || c=='_'))return 0;
        }
    }
    qsort(g->entries,g->count,sizeof(*g->entries),graph_by_sibling_name);
    for(uint32_t i=1;i<g->count && g->entries[i].type<=2u;++i)
        if(!graph_by_sibling_name(&g->entries[i-1u],&g->entries[i]))return 0;
    return 1;
}

/* Compare on-disk keys in the original root/leaf walk order. Thread
 * records use their own CNID as key parent and an empty key name. */
static uint32_t graph_key_parent(const HfsGraphEntry *e) {
    return e->type>2u?e->id:e->parent;
}

static unsigned graph_key_length(const HfsGraphEntry *e) {
    return e->type>2u?0u:e->len;
}

static int graph_common_name_order(const HfsGraphEntry *a,unsigned m,
                                   const HfsGraphEntry *b,unsigned n,int *order) {
    if(!m || !n) {
        *order=(m>n)-(m<n);
        return 1;
    }
    if(m==n && !memcmp(a->name,b->name,m)) {
        *order=0; /* Exact duplicate bytes do not depend on any script. */
        return 1;
    }
    for(unsigned i=0;i<m;++i)
        if(a->name[i]>=128 || !dolly_classic_name_rank(a->name[i]) ||
                             !dolly_classic_roman_rank(a->name[i]))return 0;
    for(unsigned i=0;i<n;++i)
        if(b->name[i]>=128 || !dolly_classic_name_rank(b->name[i]) ||
                             !dolly_classic_roman_rank(b->name[i]))return 0;
    for(unsigned i=0;i<m && i<n;++i) {
        const unsigned ax=dolly_classic_name_rank(a->name[i]),bx=dolly_classic_name_rank(b->name[i]);
        const unsigned ar=dolly_classic_roman_rank(a->name[i]),br=dolly_classic_roman_rank(b->name[i]);
        const int ce=(ax>bx)-(ax<bx),roman=(ar>br)-(ar<br);
        if(ce!=roman)return 0;
        if(ce){*order=ce;return 1;}
    }
    *order=(m>n)-(m<n);
    return 1;
}

static DollyHfsCatalogGraphStatus verify_catalog_order(const HfsCatalogGraph *g,uint32_t *id) {
    DollyHfsCatalogGraphStatus status=DOLLY_HFS_GRAPH_OK;
    *id=0;
    for(uint32_t i=1;i<g->count;++i) {
        const HfsGraphEntry *a=&g->entries[i-1u],*b=&g->entries[i];
        const uint32_t x=graph_key_parent(a),y=graph_key_parent(b);
        int order=(x>y)-(x<y);
        if(!order && !graph_common_name_order(a,graph_key_length(a),b,graph_key_length(b),&order)) {
            status=DOLLY_HFS_GRAPH_ORDER_INCOMPLETE;
            continue;
        }
        if(order>=0) {
            *id=b->id;
            return DOLLY_HFS_GRAPH_BAD_KEY_ORDER;
        }
    }
    return status;
}

static int graph_thread_slot(const HfsCatalogGraph *g,const HfsGraphEntry *missing,
                             DollyHfsMissingThread *out) {
    const HfsGraphEntry *next=NULL,*previous=NULL;
    for(uint32_t i=0;i<g->count;++i) {
        const HfsGraphEntry *entry=&g->entries[i];
        if(graph_key_parent(entry)>=missing->id && (!next || entry->ordinal<next->ordinal))next=entry;
    }
    if(next?(!next->ordinal || !next->slot):missing->type!=2u)return 0;
    const uint32_t ordinal=next?next->ordinal:g->count;
    for(uint32_t i=0;i<g->count;++i)
        if(g->entries[i].ordinal+1u==ordinal){previous=&g->entries[i];break;}
    if(!previous || graph_key_parent(previous)>=missing->id ||
       (next && (previous->sector_offset!=next->sector_offset || previous->slot+1u!=next->slot ||
                 (graph_key_parent(next)==missing->id && !graph_key_length(next)))))return 0;
    *out=(DollyHfsMissingThread){.leaf=previous->sector_offset,.cnid=missing->id,
        .parent=missing->parent,.leaf_records=g->count,.slot=(uint16_t)(previous->slot+1u),
        .length=missing->len,.type=(unsigned char)(missing->type+2u)};
    memcpy(out->name,missing->name,missing->len);
    return 1;
}

static DollyHfsCatalogGraphStatus verify_catalog_graph(HfsCatalogGraph *g,DollyHfsDirValence *patch,DollyHfsMissingThread *thread_patch) {
    qsort(g->entries,g->count,sizeof(*g->entries),graph_by_id);
    HfsGraphEntry *root=graph_find(g,2u);
    g->bad_id=2u;
    if(!root || root->type!=1u || root->parent!=1u)return DOLLY_HFS_GRAPH_BAD_ROOT;
    root->state=2u;
    const HfsGraphEntry *missing=NULL;
    for(uint32_t i=0;i<g->count;) {
        const HfsGraphEntry *entry=&g->entries[i++];
        const HfsGraphEntry *thread=NULL;
        g->bad_id=entry->id;
        while(i<g->count && g->entries[i].id==entry->id) {
            if(g->entries[i].type<=2u)return DOLLY_HFS_GRAPH_DUPLICATE_ID;
            if(thread)return DOLLY_HFS_GRAPH_BAD_THREAD;
            thread=&g->entries[i++];
        }
        if(entry->type>2u)return DOLLY_HFS_GRAPH_BAD_THREAD;
        if(entry!=root) {
            if(entry->id<16u)return DOLLY_HFS_GRAPH_BAD_RECORD;
            HfsGraphEntry *parent=graph_find(g,entry->parent);
            if(!parent || parent->type!=1u)return DOLLY_HFS_GRAPH_BAD_PARENT;
            ++parent->children; /* Bounded by HFS_GRAPH_MAX_RECORDS. */
        }
        if(entry->thread_expected && !thread) {
            if(!thread_patch || missing || entry==root)return DOLLY_HFS_GRAPH_BAD_THREAD;
            missing=entry;
        }
        if(thread && (!entry->thread_expected || thread->type!=entry->type+2u || thread->parent!=entry->parent ||
                      thread->len!=entry->len || memcmp(thread->name,entry->name,entry->len)))
            return DOLLY_HFS_GRAPH_BAD_THREAD;
    }
    /* Every parent is a directory. Mark each chain once without
     * unbounded call-stack growth, rejecting cycles before marking clean. */
    for(uint32_t i=0;i<g->count;++i) {
        HfsGraphEntry *entry=&g->entries[i];
        if(entry->type>2u || entry->state==2u)continue;
        HfsGraphEntry *node=entry;
        while(!node->state) {
            node->state=1u;
            node=graph_find(g,node->parent);
        }
        if(node->state==1u) {
            g->bad_id=node->id;
            return DOLLY_HFS_GRAPH_CYCLE;
        }
        node=entry;
        while(node->state==1u) {
            node->state=2u;
            node=graph_find(g,node->parent);
        }
    }
    DollyHfsDirValence unique={0};
    for(uint32_t i=0;i<g->count;++i) {
        const HfsGraphEntry *entry=&g->entries[i];
        if(entry->type==1u && entry->recorded_children!=entry->children) {
            g->bad_id=entry->id;
            if(!patch || unique.sector_offset)return DOLLY_HFS_GRAPH_BAD_VALENCE;
            unique=(DollyHfsDirValence){entry->sector_offset,entry->id,entry->field,
                                        entry->recorded_children,entry->children};
        }
    }
    if(patch && unique.sector_offset) {
        if(!graph_unique_ascii_siblings(g))return DOLLY_HFS_GRAPH_BAD_VALENCE;
        *patch=unique;
        return DOLLY_HFS_GRAPH_BAD_VALENCE;
    }
    if(missing) {
        g->bad_id=missing->id;
        (void)graph_thread_slot(g,missing,thread_patch);
        return DOLLY_HFS_GRAPH_BAD_THREAD;
    }
    g->bad_id=0;
    return DOLLY_HFS_GRAPH_OK;
}

static DollyHfsCatalogGraphStatus catalog_graph(DollyBlockSource *source,
                      uint64_t start,uint64_t bytes,uint32_t *bad_cnid,
                      DollyHfsDirValence *patch,DollyHfsMissingThread *thread_patch,int check_order,
                      DollyHfsIndexPatch *index_patch) {
    if(bad_cnid)*bad_cnid=0;
    DollyHfsAudit basic;
    const DollyHfsAuditStatus status=dolly_hfs_audit(source,start,bytes,&basic);
    if((status!=DOLLY_HFS_AUDIT_OK && status!=DOLLY_HFS_AUDIT_ISSUES) ||
       (basic.issues&(DOLLY_HFS_BAD_PRIMARY|DOLLY_HFS_BAD_INLINE_EXTENTS|
                      DOLLY_HFS_MDB_LAYOUT_DIFFERS|DOLLY_HFS_NOT_CLEANLY_UNMOUNTED)))
        return DOLLY_HFS_GRAPH_INCOMPLETE;
    unsigned char sector[SECTOR];
    HfsMdb mdb={0};
    if(dolly_block_read(source,start+2u*SECTOR,sector,SECTOR).status!=DOLLY_BLOCK_OK ||
       !read_mdb(sector,bytes/SECTOR,&mdb) || !inline_extents_valid(&mdb))
        return DOLLY_HFS_GRAPH_INCOMPLETE;
    if(mdb.tree_bytes[1]<SECTOR)return DOLLY_HFS_GRAPH_INCOMPLETE;
    HfsExtent *catalog=NULL;
    unsigned extent_count=0;
    HfsOverflow continuation={0};
    if(catalog_needs_overflow(&mdb)) {
        uint32_t records=0;
        TreeScan ext={.source=source,.mdb=&mdb,.volume=start,.extents=mdb.inline_extents,.max_key=7u};
        HfsOverflowList overflow={0};
        TreeResult r=audit_tree(&ext,mdb.tree_bytes[0],&records);
        if(r==TREE_OK)r=load_overflow(source,start,&mdb,records,&overflow);
        if(r==TREE_OK)r=catalog_extents(&mdb,&overflow,&catalog,&extent_count);
        if(r==TREE_OK && index_patch) {
            uint32_t prefix=0;
            for(unsigned k=3u;k<6u;++k)prefix+=mdb.inline_extents[k].count;
            const HfsOverflow *first=find_overflow(&overflow,HFS_CATALOG_CNID,HFS_DATA_FORK,prefix);
            if(first && first->used)continuation=*first;
        }
        free(overflow.entries);
        if(r!=TREE_OK)return DOLLY_HFS_GRAPH_INCOMPLETE;
    }
    TreeScan scan={.source=source,.mdb=&mdb,.volume=start,
                   .extents=catalog?catalog:mdb.inline_extents+3u,.extent_count=extent_count,.max_key=37u};
    scan.total=mdb.tree_bytes[1]/SECTOR;
    if(read_node(&scan,0)!=TREE_OK) {
        free(catalog);
        return DOLLY_HFS_GRAPH_INCOMPLETE;
    }
    const uint64_t header_at=scan.node_at;
    const uint32_t count=u32(scan.node+NODE_DESCRIPTOR+6u);
    if(!count || count>HFS_GRAPH_MAX_RECORDS) {
        free(catalog);
        return DOLLY_HFS_GRAPH_INCOMPLETE;
    }
    HfsCatalogGraph graph={.entries=calloc(count,sizeof(*graph.entries)),.capacity=count,
                          .issue=DOLLY_HFS_GRAPH_INCOMPLETE};
    if(!graph.entries) {
        free(catalog);
        return DOLLY_HFS_GRAPH_INCOMPLETE;
    }
    scan.graph=&graph;
    scan.catalog_order=check_order;
    scan.index_patch=index_patch;
    uint32_t observed=0;
    DollyHfsCatalogGraphStatus result=graph.issue;
    if(audit_tree(&scan,mdb.tree_bytes[1],&observed)==TREE_OK &&
       observed==graph.count && graph.count==count) {
        uint32_t bad_order_id=0;
        const DollyHfsCatalogGraphStatus order=check_order?
            verify_catalog_order(&graph,&bad_order_id):DOLLY_HFS_GRAPH_OK;
        result=verify_catalog_graph(&graph,order==DOLLY_HFS_GRAPH_OK?patch:NULL,
                                    order==DOLLY_HFS_GRAPH_OK?thread_patch:NULL);
        if(thread_patch && thread_patch->leaf)thread_patch->header=header_at;
        if(result==DOLLY_HFS_GRAPH_OK && order!=DOLLY_HFS_GRAPH_OK) {
            result=order;
            graph.bad_id=bad_order_id;
        }
    } else result=graph.issue;
    if(result==DOLLY_HFS_GRAPH_OK && index_patch && index_patch->sector &&
       continuation.witness_sector) {
        const uint32_t stride=mdb.size/SECTOR;
        uint32_t logical=continuation.logical_start;
        for(unsigned k=0;k<3u;++k) {
            const unsigned count=u16(continuation.extents+4u*k+2u);
            const uint32_t first=u16(continuation.extents+4u*k);
            if(index_patch->logical_sector>=logical*stride &&
               index_patch->logical_sector-logical*stride<count*stride &&
               index_patch->sector==start+(mdb.first+(uint64_t)first*stride+
                   index_patch->logical_sector-logical*stride)*SECTOR) {
                index_patch->witness_sector=continuation.witness_sector;
                break;
            }
            logical+=count;
        }
    }
    if(bad_cnid)*bad_cnid=graph.bad_id;
    free(graph.entries);
    free(catalog);
    return result;
}

DollyHfsCatalogGraphStatus dolly_hfs_audit_catalog_graph(DollyBlockSource *source,
                                  uint64_t start,uint64_t bytes,uint32_t *bad_cnid) {
    return catalog_graph(source,start,bytes,bad_cnid,NULL,NULL,0,NULL);
}

DollyHfsCatalogGraphStatus dolly_hfs_audit_catalog_order(DollyBlockSource *source,
                                  uint64_t start,uint64_t bytes,uint32_t *bad_cnid) {
    return catalog_graph(source,start,bytes,bad_cnid,NULL,NULL,1,NULL);
}

int dolly_hfs_find_dir_valence(DollyBlockSource *source,uint64_t bytes,DollyHfsDirValence *patch) {
    if(!patch)return 0;
    *patch=(DollyHfsDirValence){0};
    return catalog_graph(source,0,bytes,NULL,patch,NULL,1,NULL)==DOLLY_HFS_GRAPH_BAD_VALENCE &&
           patch->sector_offset;
}

int dolly_hfs_find_missing_thread(DollyBlockSource *source,uint64_t bytes,DollyHfsMissingThread *patch) {
    if(!patch)return 0;
    *patch=(DollyHfsMissingThread){0};
    return catalog_graph(source,0,bytes,NULL,NULL,patch,1,NULL)==DOLLY_HFS_GRAPH_BAD_THREAD &&
           patch->header && patch->leaf && patch->header!=patch->leaf;
}

int dolly_hfs_find_index_separator(DollyBlockSource *source,uint64_t bytes,DollyHfsIndexPatch *patch) {
    if(!patch)return 0;
    *patch=(DollyHfsIndexPatch){0};
    return catalog_graph(source,0,bytes,NULL,NULL,NULL,1,patch)==DOLLY_HFS_GRAPH_OK &&
           patch->sector;
}

const char *dolly_hfs_catalog_graph_description(DollyHfsCatalogGraphStatus status) {
    switch(status) {
    case DOLLY_HFS_GRAPH_OK:return "HFS catalog relationships verified.";
    case DOLLY_HFS_GRAPH_BAD_RECORD:return "Invalid HFS catalog record or reserved CNID.";
    case DOLLY_HFS_GRAPH_BAD_ROOT:return "Missing or invalid HFS root directory.";
    case DOLLY_HFS_GRAPH_DUPLICATE_ID:return "Duplicate HFS catalog node ID.";
    case DOLLY_HFS_GRAPH_BAD_PARENT:return "HFS catalog parent is missing or is not a directory.";
    case DOLLY_HFS_GRAPH_CYCLE:return "Cycle in the HFS directory hierarchy.";
    case DOLLY_HFS_GRAPH_BAD_VALENCE:return "HFS directory item count disagrees with catalog records.";
    case DOLLY_HFS_GRAPH_BAD_KEY_ORDER:return "HFS catalog keys are duplicated or out of order.";
    case DOLLY_HFS_GRAPH_ORDER_INCOMPLETE:return "HFS catalog key order not fully checked: name collation outside the verified subset.";
    case DOLLY_HFS_GRAPH_BAD_THREAD:return "HFS catalog thread is missing, orphaned, duplicated or inconsistent.";
    default:return "HFS catalog relationships could not be fully checked.";
    }
}

static TreeResult load_overflow(DollyBlockSource *source,uint64_t start,const HfsMdb *mdb,
                                uint32_t records,HfsOverflowList *list) {
    if(!records)return TREE_OK;
    if(records>HFS_MAX_OVERFLOW_RECORDS)return TREE_LIMIT;
    list->entries=calloc(records,sizeof(*list->entries));
    if(!list->entries)return TREE_LIMIT;
    list->capacity=records;
    TreeScan scan={.source=source,.mdb=mdb,.volume=start,.extents=mdb->inline_extents,
                   .max_key=7u,.overflow=list};
    uint32_t checked=0;
    TreeResult r=audit_tree(&scan,mdb->tree_bytes[0],&checked);
    if(r!=TREE_OK)return r;
    if(checked!=records || list->count!=records)return TREE_BAD;
    qsort(list->entries,list->count,sizeof(*list->entries),compare_overflow);
    for(uint32_t i=1;i<list->count;++i)
        if(!compare_overflow(&list->entries[i-1u],&list->entries[i]))return TREE_BAD;
    return TREE_OK;
}


static DollyHfsAuditStatus audit_ownership(DollyBlockSource *source,uint64_t start,
                                           uint64_t bytes,DollyHfsAudit *out,int check_identity,
                                           unsigned char *map,size_t map_capacity,
                                           DollyHfsResizeExtentFn visit,void *context) {
    DollyHfsAuditStatus status=audit_trees(source,start,bytes,out,map!=NULL && !visit,NULL,NULL);
    if(status!=DOLLY_HFS_AUDIT_OK && status!=DOLLY_HFS_AUDIT_ISSUES)return status;
    if(out->trees_checked!=3u ||
       (out->issues & DOLLY_HFS_NOT_CLEANLY_UNMOUNTED)) {
        out->issues|=DOLLY_HFS_OWNERSHIP_INCOMPLETE;
        return DOLLY_HFS_AUDIT_ISSUES;
    }
    unsigned char sector[SECTOR];
    HfsMdb mdb={0};
    if(dolly_block_read(source,start+2u*SECTOR,sector,SECTOR).status!=DOLLY_BLOCK_OK ||
       !read_mdb(sector,bytes/SECTOR,&mdb) || !inline_extents_valid(&mdb))
        return DOLLY_HFS_AUDIT_READ_ERROR;
    uint32_t files=u32(sector+84),alternate_blessing=0;
    if(check_identity) {
        unsigned char alternate[SECTOR];
        /* Native raw device sources only read complete aligned sectors. */
        if(dolly_block_read(source,start+bytes-2u*SECTOR,alternate,sizeof(alternate)).status!=DOLLY_BLOCK_OK)
            return DOLLY_HFS_AUDIT_READ_ERROR;
        alternate_blessing=u32(alternate+92u);
    }
    if(out->allocation_block_bytes!=mdb.size || out->bitmap_sector!=mdb.bitmap ||
       out->allocation_start_sector!=mdb.first ||
       out->allocated_blocks+out->free_blocks!=mdb.total ||
       !(mdb.attributes & 0x0100u))return DOLLY_HFS_AUDIT_READ_ERROR;
    HfsOverflowList overflow={0};
    TreeResult r=load_overflow(source,start,&mdb,out->tree_leaf_records[0],&overflow);
    if(r!=TREE_OK) {
        free(overflow.entries);
        if(r==TREE_IO)return DOLLY_HFS_AUDIT_READ_ERROR;
        if(r==TREE_BAD)out->issues|=DOLLY_HFS_BAD_OVERFLOW_RECORD;
        out->issues|=DOLLY_HFS_OWNERSHIP_INCOMPLETE;
        return DOLLY_HFS_AUDIT_ISSUES;
    }
    HfsExtent *catalog=NULL;
    unsigned extent_count=0;
    r=catalog_extents(&mdb,&overflow,&catalog,&extent_count);
    if(r!=TREE_OK) {
        free(overflow.entries);
        if(r!=TREE_LIMIT)out->issues|=DOLLY_HFS_BAD_OVERFLOW_RECORD;
        out->issues|=DOLLY_HFS_OWNERSHIP_INCOMPLETE;
        return DOLLY_HFS_AUDIT_ISSUES;
    }
    HfsMdbCatalog identity={.mdb=sector,.max_id=15u,.alternate_blessing=alternate_blessing};
    HfsClaims claims={.mdb=&mdb,.report=out,.map=calloc((mdb.total+7u)/8u,1),
                      .overflow=&overflow,.identity=check_identity?&identity:NULL,
                      .resize_visit=visit,.resize_context=context};
    if(!claims.map) {
        free(catalog);
        free(overflow.entries);
        out->issues|=DOLLY_HFS_OWNERSHIP_INCOMPLETE;
        return DOLLY_HFS_AUDIT_ISSUES;
    }
    for(unsigned i=0;i<6;++i) {
        const HfsExtent e=mdb.inline_extents[i];
        if(!claim_blocks(&claims,e.start,e.count) ||
           (visit && e.count && !visit(context,e.start,e.count,
                2u*SECTOR+(i<3u?134u:150u)+(i%3u)*4u,0))) {
            free(claims.map);
            free(catalog);
            free(overflow.entries);
            out->issues|=DOLLY_HFS_OWNERSHIP_INCOMPLETE;
            return DOLLY_HFS_AUDIT_ISSUES;
        }
    }
    for(unsigned i=3;i<extent_count;++i)
        if(!claim_blocks(&claims,catalog[i].start,catalog[i].count)) {
            r=TREE_CONFLICT;
            break;
        }
    if(r==TREE_OK && visit) {
        for(size_t i=0;i<overflow.count && r==TREE_OK;++i) {
            const HfsOverflow *e=&overflow.entries[i];
            if(e->file_id!=HFS_CATALOG_CNID || !e->used)continue;
            for(unsigned j=0;j<3u;++j) {
                uint32_t first=u16(e->extents+j*4u),count=u16(e->extents+j*4u+2u);
                if(count && !visit(context,first,count,e->descriptor+j*4u,0)) {
                    r=TREE_LIMIT;
                    break;
                }
            }
        }
    }
    if(r==TREE_OK) {
        r=claim_spared_blocks(&claims,source,start);
        if(r==TREE_CONFLICT)out->issues|=DOLLY_HFS_BAD_OVERFLOW_RECORD;
    }
    TreeScan scan={.source=source,.mdb=&mdb,.volume=start,
                   .extents=catalog?catalog:mdb.inline_extents+3,.extent_count=extent_count,
                   .max_key=37u,.claims=&claims};
    uint32_t records=0;
    if(r==TREE_OK)r=audit_tree(&scan,mdb.tree_bytes[1],&records);
    free(catalog);
    if(r==TREE_OK && (records!=out->tree_leaf_records[1] || out->catalog_files!=files ||
       (check_identity && (identity.roots!=1u || identity.root_threads!=1u ||
        identity.root_valence!=identity.root_files+identity.root_dirs ||
        identity.root_files!=u16(sector+12) || identity.root_dirs!=u16(sector+82) ||
        identity.dirs!=u32(sector+88) || u32(sector+30)<=identity.max_id ||
        (u32(sector+92) && identity.blessed_dirs!=1u) ||
        (alternate_blessing && identity.alternate_blessed_dirs!=1u))))) {
        out->issues|=DOLLY_HFS_BAD_CATALOG_RECORD;
        r=TREE_BAD;
    }
    if(r==TREE_OK && overflow.consumed!=overflow.count) {
        out->issues|=DOLLY_HFS_BAD_OVERFLOW_RECORD;
        r=TREE_CONFLICT;
    }
    uint32_t counted_allocated=0,last_allocated_plus_one=0;
    if(r==TREE_OK) {
        for(uint32_t base=0;base<mdb.total;base+=4096u) {
            uint64_t offset=start+((uint64_t)mdb.bitmap+base/4096u)*SECTOR;
            if(dolly_block_read(source,offset,sector,SECTOR).status!=DOLLY_BLOCK_OK) {
                r=TREE_IO;
                break;
            }
            uint32_t remaining=mdb.total-base;
            if(remaining>4096u)remaining=4096u;
            const unsigned char *owners=claims.map+base/8u;
            uint32_t last=0;
            for(uint32_t b=0;b<(remaining+7u)/8u;++b) {
                unsigned valid=(b==remaining/8u)?
                    bitmap_prefix_mask(remaining%8u):0xffu;
                unsigned disk=sector[b]&valid,owned=owners[b]&valid;
                unsigned diff=disk^owned;
                if(diff) {
                    out->claimed_free_blocks+=bitmap_popcount(diff&owned);
                    out->unclaimed_blocks+=bitmap_popcount(diff&disk);
                }
                if(disk) {
                    counted_allocated+=bitmap_popcount(disk);
                    last=b+1u;
                }
            }
            if(last) {
                const uint32_t b=last-1u;
                const unsigned valid=(b==remaining/8u)?
                    bitmap_prefix_mask(remaining%8u):0xffu;
                last_allocated_plus_one=base+b*8u+bitmap_last_in_byte(sector[b]&valid);
            }
        }
    }
    if(r==TREE_OK && map && map_capacity<(mdb.total+7u)/8u)r=TREE_LIMIT;
    if(r==TREE_OK && map)memcpy(map,claims.map,(mdb.total+7u)/8u);
    free(claims.map);
    free(overflow.entries);
    if(r==TREE_IO || (r==TREE_OK &&
       (counted_allocated!=out->allocated_blocks ||
        last_allocated_plus_one!=out->last_allocated_plus_one)))
        return DOLLY_HFS_AUDIT_READ_ERROR;
    if(r!=TREE_OK)out->issues|=DOLLY_HFS_OWNERSHIP_INCOMPLETE;
    else {
        out->ownership_scanned=1;
        out->overflow_records_matched=overflow.consumed;
        if(out->claimed_free_blocks)out->issues|=DOLLY_HFS_CLAIMED_BLOCK_FREE;
        if(out->unclaimed_blocks)out->issues|=DOLLY_HFS_UNCLAIMED_ALLOCATION;
    }
    return out->issues?DOLLY_HFS_AUDIT_ISSUES:DOLLY_HFS_AUDIT_OK;
}


DollyHfsAuditStatus dolly_hfs_audit_ownership(DollyBlockSource *source,uint64_t start,
                                             uint64_t bytes,DollyHfsAudit *out) {
    return audit_ownership(source,start,bytes,out,0,NULL,0,NULL,NULL);
}

DollyHfsAuditStatus dolly_hfs_audit_mdb_candidate(DollyBlockSource *source,uint64_t bytes,
                                                DollyHfsAudit *out) {
    return audit_ownership(source,0,bytes,out,1,NULL,0,NULL,NULL);
}

DollyHfsAuditStatus dolly_hfs_audit_claims(DollyBlockSource *source,uint64_t bytes,
                                          DollyHfsAudit *out,unsigned char *map,size_t capacity) {
    return audit_ownership(source,0,bytes,out,1,map,capacity,NULL,NULL);
}

DollyHfsAuditStatus dolly_hfs_resize_census(DollyBlockSource *source,uint64_t start,uint64_t bytes,
    DollyHfsAudit *out,unsigned char *map,size_t map_capacity,DollyHfsResizeExtentFn visit,void *context) {
    return audit_ownership(source,start,bytes,out,0,map,map_capacity,visit,context);
}

DollyHfsResizeStatus dolly_hfs_preview_resize(DollyBlockSource *source,uint64_t start,
                                              uint64_t bytes,uint64_t target_bytes,
                                              DollyHfsResizePlan *out) {
    if(!out)return DOLLY_HFS_RESIZE_TARGET_INVALID;
    *out=(DollyHfsResizePlan){0};
    if(target_bytes<6u*SECTOR || target_bytes%SECTOR)return DOLLY_HFS_RESIZE_TARGET_INVALID;
    out->audit_status=dolly_hfs_audit_ownership(source,start,bytes,&out->audit);
    if(out->audit_status!=DOLLY_HFS_AUDIT_OK || !out->audit.ownership_scanned ||
       !out->audit.last_allocated_plus_one)return DOLLY_HFS_RESIZE_SOURCE_UNVERIFIED;

    uint32_t block_sectors=out->audit.allocation_block_bytes/SECTOR;
    uint32_t old_blocks=out->audit.allocated_blocks+out->audit.free_blocks;
    uint64_t fixed=(uint64_t)out->audit.allocation_start_sector+2u;
    uint32_t gap=out->audit.allocation_start_sector-out->audit.bitmap_sector;
    uint32_t bitmap_capacity=gap>=16u?65535u:gap*4096u;
    out->original_blocks=old_blocks;
    out->minimum_sectors=fixed+(uint64_t)out->audit.last_allocated_plus_one*block_sectors;
    /* A final partial allocation block can be padding, but the alternate
     * MDB and reserved final sector remain at the end of the guest volume. */
    out->maximum_sectors=fixed+(uint64_t)bitmap_capacity*block_sectors+block_sectors-1u;
    uint64_t source_sectors=bytes/SECTOR,target=target_bytes/SECTOR;
    if(out->maximum_sectors<source_sectors)out->maximum_sectors=source_sectors;
    if(target<out->minimum_sectors)return DOLLY_HFS_RESIZE_NEEDS_RELOCATION;
    uint64_t blocks=(target-fixed)/block_sectors;
    if(target_bytes<=bytes && blocks>old_blocks)blocks=old_blocks;
    if(blocks>bitmap_capacity)return DOLLY_HFS_RESIZE_BITMAP_LIMIT;

    out->target_blocks=(uint32_t)blocks;
    out->target_free_blocks=out->target_blocks-out->audit.allocated_blocks;
    out->target_alternate_mdb_sector=target-2u;
    return DOLLY_HFS_RESIZE_GEOMETRY_FITS;
}
