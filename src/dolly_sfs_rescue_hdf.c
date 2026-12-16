#include "dolly_sfs_rescue_hdf.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Narrow formatter: DOS/1, /3, /7; one RDB partition, 512-byte blocks,
 * classic 72-pointer FFS file headers/extensions and inline bitmap pages.
 * Total payload is bounded so no bitmap extension is needed. All metadata
 * is generated from this plan; no bytes of the old filesystem are reused. */
enum { BS=512, POINTERS=72, MAPBITS=(BS-4)*8, HEADS=4, TRACK=32,
       CYL=HEADS*TRACK, RDB_CYL=4, START=RDB_CYL*CYL, MIN_CYL=16,
       MAX_PAYLOAD=8*1024*1024, MAX_ITEMS=DOLLY_VET_SFS_CATALOG_MAX+1u };
#define DOS1 UINT32_C(0x444f5301)

typedef struct RescueFile {
    char name[108];
    uint32_t size,header,groups,data,blocks,next;
    int parent,directory;
} RescueFile;
struct DollySfsRescueHdf {
    RescueFile *files;
    unsigned order[DOLLY_REBUILD_HDF_MAX_FILES];
    uint32_t count,entries,dos_type,cyls,blocks,root,pages,header_end,data_start,data_end;
    unsigned current;
    uint32_t received;
    unsigned char *manifest;
    size_t manifest_bytes;
    size_t pending;
    uint64_t committed;
    int begun,failed,finished;
    int (*write)(void *,uint64_t,const void *,size_t);
    int (*poll)(void *);
    void *context;
    unsigned char buffer[DOLLY_SFS_RESCUE_HDF_BATCH];
};

static uint32_t ceil_div(uint32_t n,uint32_t d) {return n/d+(n%d!=0);}
static uint32_t word(const unsigned char *p,unsigned n) {
    p+=4u*n;
    return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];
}
static void put(unsigned char *p,unsigned n,uint32_t v) {
    p+=4u*n;
    p[0]=(unsigned char)(v>>24);p[1]=(unsigned char)(v>>16);
    p[2]=(unsigned char)(v>>8);p[3]=(unsigned char)v;
}
static void seal(unsigned char *p,unsigned loc,unsigned n) {
    uint32_t sum=0;
    for(unsigned i=0;i<n;++i)sum+=word(p,i);
    put(p,loc,word(p,loc)-sum);
}
static void bstr(unsigned char *p,const char *s) {
    const size_t n=strlen(s);
    *p=(unsigned char)n;
    memcpy(p+1u,s,n);
}
static unsigned fold(const DollySfsRescueHdf *h,unsigned c) {
    if((c>='a'&&c<='z') || ((h->dos_type&255u)>=2u && c>=224u && c<=254u && c!=247u))return c-32u;
    return c;
}
static unsigned hash_name(const DollySfsRescueHdf *h,const char *s) {
    unsigned code=(unsigned)strlen(s);
    for(;*s;++s)code=(code*13u+fold(h,(unsigned char)*s))&0x7ffu;
    return code%POINTERS;
}
static int same_name(const DollySfsRescueHdf *h,const char *a,const char *b) {
    for(;*a && *b;++a,++b)
        if(fold(h,(unsigned char)*a)!=fold(h,(unsigned char)*b))return 0;
    return !*a && !*b;
}
static char *escape_name(char *out,const char *name) {
    static const char hex[]="0123456789ABCDEF";
    *out++='"';
    for(;*name;++name) {
        const unsigned c=(unsigned char)*name;
        if(c>=32u && c<=126u && c!='"' && c!='\\')*out++=(char)c;
        else {*out++='\\';*out++='x';*out++=hex[c>>4];*out++=hex[c&15u];}
    }
    *out++='"';
    return out;
}

void dolly_sfs_rescue_hdf_free(DollySfsRescueHdf *h) {
    if(h) {free(h->files);free(h->manifest);free(h);}
}
static DollySfsRescueHdf *new_plan(unsigned entries,uint32_t dos_type) {
    DollySfsRescueHdf *h=calloc(1,sizeof(*h));
    if(h)h->files=calloc(entries,sizeof(*h->files));
    if(!h || !h->files) {
        dolly_sfs_rescue_hdf_free(h);
        return NULL;
    }
    h->dos_type=dos_type;h->entries=entries;
    return h;
}
static int size_plan(DollySfsRescueHdf *h) {
    uint32_t data_blocks=0,next_header=2;
    for(unsigned i=0;i<h->entries;++i) {
        RescueFile *f=&h->files[i];
        f->blocks=ceil_div(f->size,BS);
        f->groups=f->blocks?ceil_div(f->blocks,POINTERS):1u;
        f->header=next_header;
        next_header+=f->groups;
        data_blocks+=f->blocks;
        for(unsigned j=i;j>0u;--j) {
            const RescueFile *prev=&h->files[j-1u];
            if(f->parent==prev->parent && hash_name(h,f->name)==hash_name(h,prev->name)) {
                f->next=prev->header;break;
            }
        }
    }
    h->header_end=next_header;
    for(h->cyls=MIN_CYL;;++h->cyls) {
        h->blocks=h->cyls*CYL;
        h->root=h->blocks/2u;
        h->pages=ceil_div(h->blocks-2u,MAPBITS);
        h->data_start=h->root+1u+h->pages;
        h->data_end=h->data_start+data_blocks;
        if(h->pages>25u)return 0;
        if(h->header_end<=h->root && h->data_end<h->blocks)break;
    }
    uint32_t at=h->data_start;
    for(unsigned i=0;i<h->entries;++i) {h->files[i].data=at;at+=h->files[i].blocks;}
    return 1;
}

const char *dolly_rebuild_hdf_plan(const DollyRebuildHdfEntry *entries,unsigned count,
                                   uint32_t source_type,DollySfsRescueHdf **out) {
    if(!out)return "Missing rebuild image plan.";
    *out=NULL;
    if(!entries || !count || count>DOLLY_REBUILD_HDF_MAX_ENTRIES ||
       source_type<UINT32_C(0x444f5300) || source_type>UINT32_C(0x444f5307))
        return "Select files from a supported OFS/FFS volume (up to 256 entries).";
    const unsigned src=source_type&255u;
    DollySfsRescueHdf *h=new_plan(count,DOS1+(src>=6u?6u:src>=2u?2u:0u));
    if(!h)return "Not enough memory to plan a rebuild HDF.";
    const unsigned limit=src>=6u?107u:30u;
    const char *why="A selected name or parent cannot be represented in the new HDF.";
    uint32_t payload=0;
    for(unsigned i=0;i<count;++i) {
        const DollyRebuildHdfEntry *e=&entries[i];
        if(!e->name || !*e->name || strlen(e->name)>limit || !strcmp(e->name,".") ||
           !strcmp(e->name,"..") || e->parent< -1 || e->parent>=(int)i ||
           (e->parent>=0 && !h->files[e->parent].directory) ||
           (e->directory && e->size))goto fail;
        for(const unsigned char *n=(const unsigned char *)e->name;*n;++n)
            if(*n<32u || (*n>=127u && *n<160u) || *n=='/' || *n==':')goto fail;
        for(unsigned j=0;j<i;++j)
            if(h->files[j].parent==e->parent && same_name(h,h->files[j].name,e->name))goto fail;
        RescueFile *f=&h->files[i];
        strcpy(f->name,e->name);f->parent=e->parent;f->directory=!!e->directory;f->size=e->size;
        if(!e->directory) {
            if(h->count>=DOLLY_REBUILD_HDF_MAX_FILES || e->size>MAX_PAYLOAD-payload) {
                why="Rebuild to HDF supports up to 128 files and 8 MiB of file data.";goto fail;
            }
            h->order[h->count++]=i;
            payload+=e->size;
        }
    }
    why="The rebuild HDF layout is not supported.";
    if(!h->count || !size_plan(h))goto fail;
    *out=h;
    return NULL;
fail:
    dolly_sfs_rescue_hdf_free(h);
    return why;
}

const char *dolly_sfs_rescue_hdf_plan(const DollyVetSfsCandidate *const *items,unsigned count,
                                     DollySfsRescueHdf **out) {
    static const char intro[]=
        "Dolly SFS rescue (UNVERIFIED)\n"
        "Only file bytes were exported. Original paths and metadata were not restored.\n"
        "In quoted names, \\xHH denotes one original byte.\n\n";
    if(!out)return "Missing rescue image plan.";
    *out=NULL;
    if(!items || !count || count>=MAX_ITEMS)return "Select at least one linked SFS file.";
    uint32_t payload=0;
    size_t names=0;
    for(unsigned i=0;i<count;++i) {
        const DollyVetSfsCandidate *c=items[i];
        if(!c || c->evidence!=DOLLY_VET_SFS_LINKED ||
           !c->name[0] || !memchr(c->name,0,sizeof(c->name)) || !c->size ||
           !c->partition || !c->container || c->partition!=items[0]->partition ||
           c->snapshot!=items[0]->snapshot)
            return "Recover to HDF requires linked files from one SFS scan.";
        for(unsigned j=0;j<i;++j)
            if(c->container==items[j]->container && !strcmp(c->name,items[j]->name))
                return "The selected SFS entries are not unique.";
        if(c->size>MAX_PAYLOAD-payload)
            return "Recover to HDF supports at most 8 MiB of selected file bytes.";
        payload+=(uint32_t)c->size;
        names+=4u*strlen(c->name);
    }
    DollySfsRescueHdf *h=new_plan(count+1u,DOS1);
    const size_t manifest_cap=sizeof(intro)+96u*count+names;
    if(h)h->manifest=malloc(manifest_cap);
    if(!h || !h->manifest) {
        dolly_sfs_rescue_hdf_free(h);
        return "Not enough memory to plan a rescue HDF.";
    }
    char *m=(char *)h->manifest;
    memcpy(m,intro,sizeof(intro)-1u);m+=sizeof(intro)-1u;
    for(unsigned i=0;i<count;++i) {
        const DollyVetSfsCandidate *c=items[i];
        RescueFile *f=&h->files[i];
        snprintf(f->name,sizeof(f->name),"item-%02u.unverified",i+1u);
        f->size=(uint32_t)c->size;f->parent=-1;h->order[i]=i;
        const size_t left=manifest_cap-(size_t)(m-(char *)h->manifest);
        const int n=snprintf(m,left,"%s  partition=%u  block=%lu  bytes=%lu  name=",
                             f->name,c->partition,(unsigned long)c->container,(unsigned long)f->size);
        if(n<0 || (size_t)n>=left || left-(size_t)n<4u*strlen(c->name)+3u) {
            dolly_sfs_rescue_hdf_free(h);
            return "The rescue name manifest does not fit.";
        }
        m=escape_name(m+n,c->name);
        *m++='\n';
    }
    h->manifest_bytes=(size_t)(m-(char *)h->manifest);
    strcpy(h->files[count].name,"Recovery-manifest.txt");
    h->files[count].size=(uint32_t)h->manifest_bytes;
    h->files[count].parent=-1;
    h->count=count;
    if(!size_plan(h)) {
        dolly_sfs_rescue_hdf_free(h);
        return "The rescue bitmap exceeds the layout limit.";
    }
    *out=h;
    return NULL;
}
uint64_t dolly_sfs_rescue_hdf_size(const DollySfsRescueHdf *h) {
    return h?(uint64_t)(START+h->blocks)*BS:0;
}

static void rdb_sector(const DollySfsRescueHdf *h,unsigned char *p,unsigned n) {
    const uint32_t cylinders=h->cyls+RDB_CYL;
    if(n==0u) {
        memcpy(p,"RDSK",4);
        put(p,1,64);put(p,3,7);put(p,4,BS);put(p,5,23);
        put(p,6,UINT32_MAX);put(p,7,1);put(p,8,UINT32_MAX);put(p,9,UINT32_MAX);
        put(p,16,cylinders);put(p,17,TRACK);put(p,18,HEADS);put(p,19,1);
        put(p,20,cylinders);put(p,24,cylinders);put(p,25,cylinders);put(p,26,3);
        put(p,32,0);put(p,33,START-1u);put(p,34,RDB_CYL);put(p,35,cylinders-1u);
        put(p,36,CYL);put(p,38,1);
        memcpy(p+160,"Dolly   ",8);memcpy(p+168,h->manifest?"SFS Rescue      ":"OFS/FFS Rebuild ",16);memcpy(p+184,"1.0 ",4);
    } else {
        memcpy(p,"PART",4);
        put(p,1,64);put(p,3,7);put(p,4,UINT32_MAX);bstr(p+36,h->manifest?"DollyRescue":"DollyRebuild");
        put(p,32,16);put(p,33,128);put(p,35,HEADS);put(p,36,1);put(p,37,TRACK);
        put(p,38,2);put(p,41,RDB_CYL);put(p,42,cylinders-1u);put(p,43,30);
        put(p,45,0x1fe00u);put(p,46,0x7ffffffeu);put(p,48,h->dos_type);
    }
    seal(p,2,64);
}
static void root_sector(const DollySfsRescueHdf *h,unsigned char *p) {
    put(p,0,2);put(p,3,POINTERS);
    for(unsigned i=0;i<h->entries;++i)if(h->files[i].parent<0)
        put(p,6u+hash_name(h,h->files[i].name),h->files[i].header);
    put(p,78,UINT32_MAX);
    for(unsigned i=0;i<h->pages;++i)put(p,79u+i,h->root+1u+i);
    bstr(p+432,h->manifest?"Dolly SFS Rescue":"Dolly OFS/FFS Rebuild");
    if((h->dos_type&255u)>=6u)put(p,124,h->dos_type);
    put(p,127,1);
    seal(p,5,128);
}
static void map_sector(const DollySfsRescueHdf *h,unsigned char *p,unsigned pg) {
    uint32_t block=2u+pg*MAPBITS;
    for(unsigned w=1;w<128u;++w) {
        uint32_t free_bits=0;
        for(unsigned i=0;i<32u;++i,++block)
            if(block<h->blocks && block>=h->header_end &&
               (block<h->root || block>=h->data_end))
                free_bits|=UINT32_C(1)<<i;
        put(p,w,free_bits);
    }
    seal(p,0,128);
}
static void file_sector(const DollySfsRescueHdf *h,const RescueFile *f,unsigned char *p,
                        uint32_t group) {
    const uint32_t parent=f->parent<0?h->root:h->files[f->parent].header;
    const unsigned name_offset=(h->dos_type&255u)>=6u?328u:432u;
    if(f->directory) {
        put(p,0,2);put(p,1,f->header);
        const int index=(int)(f-h->files);
        for(unsigned i=0;i<h->entries;++i)if(h->files[i].parent==index)
            put(p,6u+hash_name(h,h->files[i].name),h->files[i].header);
        bstr(p+name_offset,f->name);
        put(p,124,f->next);put(p,125,parent);put(p,127,2);
        seal(p,5,128);
        return;
    }
    uint32_t first=group*POINTERS,n=f->blocks-first;
    if(n>POINTERS)n=POINTERS;
    put(p,0,group?16u:2u);put(p,1,f->header+group);put(p,2,n);
    for(unsigned i=0;i<n;++i)put(p,77u-i,f->data+first+i);
    if(!group) {
        put(p,4,f->blocks?f->data:0);put(p,81,f->size);bstr(p+name_offset,f->name);
        put(p,124,f->next);put(p,125,parent);
    } else put(p,125,f->header);
    if(group+1u<f->groups)put(p,126,f->header+group+1u);
    put(p,127,UINT32_MAX-2u);
    seal(p,5,128);
}
static void metadata_sector(const DollySfsRescueHdf *h,unsigned char *p,uint32_t block) {
    memset(p,0,BS);
    if(block<2u) {rdb_sector(h,p,block);return;}
    if(block<START)return;
    block-=START;
    if(block==0u) {put(p,0,h->dos_type);put(p,2,h->root);return;}
    if(block==h->root) {root_sector(h,p);return;}
    if(block>h->root && block<h->data_start) {map_sector(h,p,block-h->root-1u);return;}
    if(block<2u || block>=h->header_end)return;
    for(unsigned i=0;i<h->entries;++i) {
        const RescueFile *f=&h->files[i];
        if(block>=f->header && block-f->header<f->groups) {
            file_sector(h,f,p,block-f->header);
            return;
        }
    }
}

static int flush(DollySfsRescueHdf *h) {
    if(h->pending && ((h->poll && !h->poll(h->context)) ||
       !h->write(h->context,h->committed,h->buffer,h->pending)))h->failed=1;
    if(h->failed)return 0;
    h->committed+=h->pending;
    h->pending=0;
    return 1;
}
static int append(DollySfsRescueHdf *h,const unsigned char *data,size_t bytes) {
    while(bytes) {
        const size_t space=sizeof(h->buffer)-h->pending;
        const size_t n=bytes<space?bytes:space;
        if(data) {memcpy(h->buffer+h->pending,data,n);data+=n;}
        else memset(h->buffer+h->pending,0,n);
        h->pending+=n;bytes-=n;
        if(h->pending==sizeof(h->buffer) && !flush(h))return 0;
    }
    return 1;
}
int dolly_sfs_rescue_hdf_begin(DollySfsRescueHdf *h,
    int (*write)(void *,uint64_t,const void *,size_t),int (*poll)(void *),void *context) {
    if(!h || h->begun || !write)return 0;
    h->begun=1;h->write=write;h->poll=poll;h->context=context;
    unsigned char p[BS];
    for(uint32_t i=0;i<START+h->data_start;++i) {
        metadata_sector(h,p,i);
        if(!append(h,p,BS))return 0;
    }
    return 1;
}
int dolly_sfs_rescue_hdf_stage(void *context,unsigned index,const unsigned char *data,uint32_t n) {
    DollySfsRescueHdf *h=context;
    if(!h || !h->begun || h->failed || h->finished)return 0;
    if((!data && n) || index!=h->current || index>=h->count) {h->failed=1;return 0;}
    const RescueFile *f=&h->files[h->order[index]];
    if(n>f->size-h->received || (!n && f->size)) {h->failed=1;return 0;}
    if(!append(h,data,n))return 0;
    h->received+=n;
    if(h->received==f->size) {
        if(!append(h,NULL,f->blocks*BS-f->size))return 0;
        ++h->current;h->received=0;
    }
    return 1;
}
int dolly_sfs_rescue_hdf_finish(DollySfsRescueHdf *h) {
    if(!h || !h->begun || h->failed || h->finished)return 0;
    if(h->current!=h->count) {h->failed=1;return 0;}
    if(h->manifest) {
        const RescueFile *m=&h->files[h->count];
        if(!append(h,h->manifest,h->manifest_bytes) || !append(h,NULL,m->blocks*BS-m->size))return 0;
    }
    if(!append(h,NULL,(h->blocks-h->data_end)*BS) || !flush(h))return 0;
    h->finished=1;
    return h->committed==dolly_sfs_rescue_hdf_size(h);
}
