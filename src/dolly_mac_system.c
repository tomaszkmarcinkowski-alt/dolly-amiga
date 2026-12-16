#include "dolly_mac_system.h"
#include "dolly_mac_catalog_internal.h"
#include <stdlib.h>
#include <string.h>

int dolly_mac_span_read(const MacSpan *v,uint64_t at,void *out,size_t n) {
    if(!fits(at,n,v->bytes))return 0;
    if(!(at%SECTOR) && !(n%SECTOR))
        return dolly_block_read(v->source,v->start+at,out,n).status==DOLLY_BLOCK_OK;
    unsigned char scratch[SECTOR];
    unsigned char *p=out;
    while(n) {
        size_t in=(size_t)(at%SECTOR),part=SECTOR-in;
        if(part>n)part=n;
        if(dolly_block_read(v->source,v->start+at-in,scratch,SECTOR).status!=DOLLY_BLOCK_OK)
            return 0;
        memcpy(p,scratch+in,part);
        p+=part;
        n-=part;
        at+=part;
    }
    return 1;
}
int dolly_mac_inline_fork(const MacSpan *v,MacFork *f,int plus,const unsigned char *extent,uint64_t logical) {
    *f=(MacFork){.logical=logical};
    uint64_t sum=0;
    int ended=0;
    for(unsigned i=0;i<(plus?8u:3u);i++,extent+=plus?8:4) {
        uint32_t first=plus?u32(extent):u16(extent),n=plus?u32(extent+4):u16(extent+2);
        if(!n) {
            if(first)return 0;
            ended=1;
            continue;
        }
        if(ended || !fits(first,n,v->blocks) || (plus && !first))return 0;
        for(unsigned j=0;j<i;j++)
            if(first<f->first[j]+f->length[j] && f->first[j]<first+n)return 0;
        f->first[i]=first;
        f->length[i]=n;
        sum+=n;
        if(sum>v->blocks)return 0;
    }
    return logical && logical<=sum*v->block;
}
int dolly_mac_read_fork(const MacSpan *v,const MacFork *f,uint64_t at,void *out,size_t n) {
    unsigned char *p=out;
    if(!fits(at,n,f->logical))return 0;
    for(unsigned i=0;i<8 && n;i++) {
        uint64_t extent=(uint64_t)f->length[i]*v->block;
        if(at>=extent) {
            at-=extent;
            continue;
        }
        size_t part=extent-at<n?(size_t)(extent-at):n;
        if(!dolly_mac_span_read(v,v->allocation+(uint64_t)f->first[i]*v->block+at,p,part))return 0;
        p+=part;
        n-=part;
        at=0;
    }
    return !n;
}

/* Locate a unique resource without materializing the System file. */
int dolly_mac_locate_resource(const MacSpan *v,const MacFork *f,const char wanted[4],
                           uint16_t id,uint64_t *at,uint32_t *bytes) {
    unsigned char h[16],map[28],type[8],ref[12],num[4];
    if(!dolly_mac_read_fork(v,f,0,h,sizeof(h)))return 0;
    uint32_t data=u32(h),map_at=u32(h+4),data_bytes=u32(h+8),map_bytes=u32(h+12);
    if(data<16 || map_at<16 || map_bytes<30 || !fits(data,data_bytes,f->logical) ||
       !fits(map_at,map_bytes,f->logical) ||
       ((uint64_t)data+data_bytes>map_at && (uint64_t)map_at+map_bytes>data) ||
       !dolly_mac_read_fork(v,f,map_at,map,sizeof(map)))return 0;
    /* Some older writers leave the resource map's copied header zero. */
    static const unsigned char zero[16]={0};
    if(memcmp(h,map,16) && memcmp(zero,map,16))return 0;
    uint64_t types=u16(map+24),names=u16(map+26);
    if(types<28 || names<types+2 || names>map_bytes ||
       !dolly_mac_read_fork(v,f,(uint64_t)map_at+types,num,2))return 0;
    unsigned type_count=(unsigned)u16(num)+1u;
    if(type_count>512u || !fits(types+2,type_count*8u,names))return 0;
    unsigned found=0,seen_type=0;
    for(unsigned i=0;i<type_count;i++) {
        if(!dolly_mac_read_fork(v,f,(uint64_t)map_at+types+2+i*8u,type,8))return 0;
        if(memcmp(type,wanted,4))continue;
        if(seen_type++)return 0;
        unsigned refs=(unsigned)u16(type+4)+1u;
        uint64_t list=types+u16(type+6);
        if(refs>512u || list<types+2+type_count*8u || !fits(list,refs*12u,names))return 0;
        for(unsigned j=0;j<refs;j++) {
            if(!dolly_mac_read_fork(v,f,(uint64_t)map_at+list+j*12u,ref,12))return 0;
            if(u16(ref)!=id)continue;
            if(found++ || (ref[4]&1u))return 0; /* Compressed resources are not raw records. */
            uint32_t off=u32(ref+4)&0xffffffu;
            if(!fits(off,4,data_bytes) || !dolly_mac_read_fork(v,f,(uint64_t)data+off,num,4))
                return 0;
            uint32_t payload=u32(num);
            if(!fits(off+4,payload,data_bytes))return 0;
            *at=(uint64_t)data+off+4;
            *bytes=payload;
        }
    }
    return found==1;
}

static DollyMacSystem read_version(const MacSpan *v,const MacFork *f,unsigned *region) {
    uint64_t at;
    uint32_t bytes;
    unsigned char num[6];
    if(!dolly_mac_locate_resource(v,f,"vers",1,&at,&bytes) || bytes<8 ||
       !dolly_mac_read_fork(v,f,at,num,sizeof(num)))return (DollyMacSystem){0};
    unsigned major=(num[0]>>4)*10u+(num[0]&15u);
    unsigned minor=num[1]>>4,patch=num[1]&15u,stage=num[2];
    if(!major || (num[0]>>4)>9 || (num[0]&15u)>9 || minor>9 || patch>9 ||
       (stage!=0x20 && stage!=0x40 && stage!=0x60 && stage!=0x80))
        return (DollyMacSystem){0};
    if(region)*region=u16(num+4);
    return (DollyMacSystem){DOLLY_MAC_SYSTEM_VERSION_FOUND,major,minor,patch};
}

int dolly_mac_read_system_boot(const MacSpan *v,const MacFork *f,unsigned char *out) {
    const DollyMacSystem system=read_version(v,f,NULL);
    unsigned char boot[2*SECTOR];
    uint64_t at;
    uint32_t bytes;
    if(system.status!=DOLLY_MAC_SYSTEM_VERSION_FOUND || system.major!=8 ||
       system.minor!=1 || system.patch!=0 ||
       !dolly_mac_locate_resource(v,f,"boot",1,&at,&bytes) || bytes!=sizeof(boot) ||
       !dolly_mac_read_fork(v,f,at,boot,sizeof(boot)))return 0;
    /* The tested 68040 boot blocks branch into the body after the file
     * names. Validate that narrow format, and never execute these bytes. */
    unsigned entry=2u+u16(boot+4);
    if(u16(boot)!=0x4c4bu || u16(boot+2)!=0x6000u ||
       entry<122u || entry>sizeof(boot)-2u || (entry&1u) ||
       boot[10]!=6 || memcmp(boot+11,"System",6) ||
       boot[26]!=6 || memcmp(boot+27,"Finder",6))return 0;
    if(out)memcpy(out,boot,sizeof(boot));
    return 1;
}

int dolly_mac_walk_leaves(const MacSpan *v,const MacFork *cat,int plus,MacLeafRecordFn visit,void *ctx) {
    unsigned char head[SECTOR];
    int result=0;
    if(!dolly_mac_read_fork(v,cat,0,head,SECTOR) || head[8]!=1 || head[9]!=0 || u16(head+10)!=3)
        return result;
    uint32_t nodebytes=u16(head+32),total=u32(head+36),records=u32(head+20);
    uint32_t leaf=u32(head+24),last=u32(head+28),prev=0;
    unsigned leaves=0;
    if(nodebytes<SECTOR || (!plus && nodebytes!=SECTOR) || (nodebytes&(nodebytes-1u)) ||
       !leaf || leaf>=total || !last || last>=total || !records ||
       (uint64_t)nodebytes*total>cat->logical)return result;
    unsigned char *node=malloc(nodebytes);
    if(!node)return result;
    while(leaf) {
        if(leaf>=total || ++leaves>MAX_LEAVES || nodebytes>*v->budget)goto done;
        *v->budget-=nodebytes;
        if(!dolly_mac_read_fork(v,cat,(uint64_t)leaf*nodebytes,node,nodebytes) || node[8]!=255 ||
           node[9]!=1 || u32(node+4)!=prev)goto done;
        uint32_t count=u16(node+10);
        if(!count || count>records || count>(nodebytes-16)/4)goto done;
        uint32_t limit=nodebytes-2*(count+1);
        unsigned begin=u16(node+nodebytes-2);
        if(begin!=14)goto done;
        for(unsigned i=0;i<count;i++) {
            unsigned end=u16(node+nodebytes-2*(i+2));
            if(end<=begin || end>limit || (end&1u))goto done;
            if(!visit(ctx,node+begin,end-begin))goto done;
            begin=end;
        }
        records-=count;
        if((leaf==last)!=(u32(node)==0))goto done;
        prev=leaf;
        leaf=u32(node);
    }
    result=!records && prev==last;
done:
    free(node);
    return result;
}

typedef struct MacCatVisit {
    int plus;
    MacCatalogRecordFn fn;
    void *context;
} MacCatVisit;

static int decode_catalog_record(void *context,const unsigned char *p,unsigned n) {
    MacCatVisit *v=context;
    int plus=v->plus;
    if(n<(plus?10u:8u))return 0;
    unsigned key=plus?u16(p):p[0],value=plus?key+2u:(key+2u)&~1u;
    if(key<6 || value>n-2)return 0;
    uint32_t parent=u32(p+2);
    unsigned namelen=plus?u16(p+6):p[6];
    if(plus? (namelen>255u || key!=6u+2u*namelen)
           : (namelen>31u || (key!=6u+namelen && key!=((6u+namelen)|1u))))return 0;
    const unsigned char *r=p+value;
    unsigned kind=plus?u16(r):r[0],bytes=n-value;
    if(kind==1) {
        if(bytes!=(plus?88u:70u) || !namelen)return 0;
    }else if(kind==2) {
        if(bytes!=(plus?248u:102u) || !namelen)return 0;
    }else if(kind!=3 && kind!=4)return 0;
    return v->fn(v->context,parent,p+(plus?8u:7u),namelen,kind,r,bytes);
}

int dolly_mac_walk_catalog(const MacSpan *v,const MacFork *cat,int plus,MacCatalogRecordFn visit,void *ctx) {
    MacCatVisit parser={.plus=plus,.fn=visit,.context=ctx};
    return dolly_mac_walk_leaves(v,cat,plus,decode_catalog_record,&parser);
}

typedef struct MacSystemCatalog {
    const MacSpan *span;
    int plus;
    uint32_t folder;
    unsigned folders,systems;
    MacFork system;
} MacSystemCatalog;

static int system_record(void *context,uint32_t parent,const unsigned char *name,
                         unsigned namelen,unsigned kind,const unsigned char *r,unsigned length) {
    MacSystemCatalog *c=context;
    (void)name;
    (void)namelen;
    (void)length;
    if(kind==1 && u32(r+(c->plus?8u:6u))==c->folder && ++c->folders>1)return 0;
    if(kind==2 && parent==c->folder && !memcmp(r+(c->plus?48u:4u),"zsys",4))
        return ++c->systems==1 && dolly_mac_inline_fork(c->span,&c->system,c->plus,r+(c->plus?184u:86u),
                                            c->plus?u64(r+168):u32(r+36));
    return 1;
}

static DollyMacSystem catalog_system(const MacSpan *v,const MacFork *cat,int plus,uint32_t folder,unsigned *region) {
    MacSystemCatalog c={.span=v,.plus=plus,.folder=folder};
    if(dolly_mac_walk_catalog(v,cat,plus,system_record,&c) && c.folders==1 && c.systems==1)
        return read_version(v,&c.system,region);
    return (DollyMacSystem){0};
}

DollyMacSystem dolly_mac_catalog_system(const MacSpan *v,const MacFork *cat,int plus,uint32_t folder) {
    return catalog_system(v,cat,plus,folder,NULL);
}

enum { CLASSIC_DIRECTORY_LIMIT=4096, CLASSIC_PAIR_LIMIT=64 };

typedef struct ClassicDirectory {
    uint32_t id,parent;
    unsigned len;
    unsigned char name[DOLLY_MAC_SYSTEM_PATH_CAP];
} ClassicDirectory;

typedef struct ClassicPair {
    uint32_t id;
    unsigned systems,finders;
    DollyMacSystem version;
    int finder_readable;
} ClassicPair;

typedef struct ClassicSearch {
    const MacSpan *span;
    ClassicDirectory *dirs;
    unsigned count,capacity,n_pairs;
    int plus;
    ClassicPair pairs[CLASSIC_PAIR_LIMIT];
} ClassicSearch;

static int inventory_system_record(void *context,uint32_t parent,const unsigned char *name,
                                     unsigned n,unsigned kind,const unsigned char *r,unsigned length) {
    ClassicSearch *c=context;
    (void)length;
    if(kind==1) {
        if(c->count==CLASSIC_DIRECTORY_LIMIT)return 0;
        if(c->count==c->capacity) {
            unsigned next=c->capacity?c->capacity*2u:64u;
            ClassicDirectory *dirs=realloc(c->dirs,next*sizeof(*dirs));
            if(!dirs)return 0;
            c->dirs=dirs;
            c->capacity=next;
        }
        ClassicDirectory *d=&c->dirs[c->count++];
        d->id=u32(r+(c->plus?8u:6u));d->parent=parent;d->len=n;
        if(d->id<2u || (d->id!=2u && d->id<16u))return 0;
        if(!c->plus)memcpy(d->name,name,n);
        else {
            static const char hex[]="0123456789ABCDEF";
            d->len=0;
            for(unsigned j=0;j<n;++j) {
                unsigned ch=u16(name+2u*j);
                if(d->len+5u>=sizeof(d->name)) {d->len=sizeof(d->name);break;}
                if(ch>=32u && ch<127u && ch!=':' && ch!='%')d->name[d->len++]=ch;
                else {
                    d->name[d->len++]='%';
                    for(unsigned k=0;k<4u;++k)d->name[d->len++]=hex[(ch>>(12u-k*4u))&15u];
                }
            }
        }
        return 1;
    }
    if(kind!=2)return 1;
    const unsigned char *type=r+(c->plus?48u:4u);
    int system=!memcmp(type,"zsys",4),finder=!memcmp(type,"FNDR",4);
    if(!system && !finder)return 1;
    unsigned i=0;
    while(i<c->n_pairs && c->pairs[i].id!=parent)++i;
    if(i==c->n_pairs) {
        if(i==CLASSIC_PAIR_LIMIT)return 0;
        c->pairs[i].id=parent;
        ++c->n_pairs;
    }
    ClassicPair *pair=&c->pairs[i];
    MacFork f;
    if(system) {
        if(++pair->systems==1u && dolly_mac_inline_fork(c->span,&f,c->plus,r+(c->plus?184u:86u),c->plus?u64(r+168):u32(r+36)))
            pair->version=read_version(c->span,&f,NULL);
    } else {
        unsigned char edge;
        if(++pair->finders==1u)
            pair->finder_readable=
                (dolly_mac_inline_fork(c->span,&f,c->plus,r+(c->plus?104u:74u),c->plus?u64(r+88):u32(r+26)) ||
                 dolly_mac_inline_fork(c->span,&f,c->plus,r+(c->plus?184u:86u),c->plus?u64(r+168):u32(r+36))) &&
                dolly_mac_read_fork(c->span,&f,0,&edge,1) &&
                dolly_mac_read_fork(c->span,&f,f.logical-1,&edge,1);
    }
    return 1;
}

static int order_dir(const void *left,const void *right) {
    uint32_t a=((const ClassicDirectory *)left)->id,b=((const ClassicDirectory *)right)->id;
    return a<b?-1:a>b;
}

static const ClassicDirectory *find_dir(const ClassicSearch *c,uint32_t id) {
    if(!c->count)return NULL;
    ClassicDirectory k={.id=id};
    return bsearch(&k,c->dirs,c->count,sizeof(k),order_dir);
}

static int classic_path(const ClassicSearch *c,uint32_t id,char *path) {
    const ClassicDirectory *parts[48];
    unsigned count=0,needed=0;
    do {
        const ClassicDirectory *d=find_dir(c,id);
        if(!d || count==sizeof(parts)/sizeof(*parts) || !d->len || d->len>=sizeof(d->name))return 0;
        for(unsigned i=0;i<d->len;++i)
            if(d->name[i]<32u || d->name[i]==127u || d->name[i]==':')return 0;
        if(needed+d->len+1u>=DOLLY_MAC_SYSTEM_PATH_CAP)return 0;
        needed+=d->len+1u;
        parts[count++]=d;
        if(id==2u) {
            if(d->parent!=1u)return 0;
            break;
        }
        id=d->parent;
    } while(1);
    unsigned used=0;
    while(count) {
        const ClassicDirectory *d=parts[--count];
        memcpy(path+used,d->name,d->len);
        used+=d->len;
        if(count || d->id==2u)path[used++]=':';
    }
    path[used]=0;
    return 1;
}

const char *dolly_mac_system_folders(DollyBlockSource *source,uint64_t start,uint64_t bytes,
                                    DollyMacSystemFolders *out) {
    if(!out)return "Missing System Folder list.";
    memset(out,0,sizeof(*out));
    unsigned char h[SECTOR],alt[SECTOR];
    MacFork catalog;
    uint32_t budget=MAX_TREE_SCAN;
    MacSpan volume={.source=source,.start=start,.bytes=bytes,.budget=&budget};
    DollyAppleMedia media=dolly_apple_media_probe(source,start,bytes);
    if(bytes<6u*SECTOR || !dolly_apple_media_is_volume(media) ||
       !dolly_mac_span_read(&volume,2u*SECTOR,h,sizeof(h)))
        return "Select a verified HFS volume.";
    if(u16(h)==0x4244u && media!=DOLLY_APPLE_HFS) {
        uint32_t block=u32(h+20);
        uint64_t inner=(uint64_t)u16(h+28)*SECTOR+(uint64_t)u16(h+126)*block;
        uint64_t span=(uint64_t)u16(h+128)*block;
        if(!fits(inner,span,volume.bytes) || span<6u*SECTOR)
            return "Invalid embedded HFS Plus extent.";
        volume.start+=inner;volume.bytes=span;
        if(!dolly_mac_span_read(&volume,2u*SECTOR,h,sizeof(h)))
            return "Cannot read embedded HFS Plus header.";
    }
    const int plus=media!=DOLLY_APPLE_HFS;
    const unsigned flags=plus?u32(h+4):u16(h+10);
    if(!(flags&0x100u) || (plus && ((flags&0x2800u) || u32(h+12))))
        return "Select a clean, non-journaled HFS volume.";
    volume.block=plus?u32(h+40):u32(h+20);
    volume.blocks=plus?u32(h+44):u16(h+18);
    volume.allocation=plus?0u:(uint64_t)u16(h+28)*SECTOR;
    uint64_t allocation_bytes=(uint64_t)volume.block*volume.blocks;
    if(!fits(volume.allocation,allocation_bytes,volume.bytes-(plus?0u:2u*SECTOR)) ||
       !dolly_mac_inline_fork(&volume,&catalog,plus,h+(plus?288u:150u),plus?u64(h+272):u32(h+146)))
        return "Cannot read the HFS catalog.";
    if(plus) {
        volume.bytes=allocation_bytes;
        if(volume.bytes<6u*SECTOR ||
           !dolly_mac_span_read(&volume,volume.bytes-2u*SECTOR,alt,sizeof(alt)) ||
           u16(alt)!=u16(h) || u16(alt+2)!=u16(h+2) || u32(alt+12) ||
           (u32(alt+4)&0x2900u)!=(flags&0x2900u) || memcmp(h+40,alt+40,8) ||
           memcmp(h+112,alt+112,400))
            return "Primary and alternate HFS Plus headers disagree on volume layout.";
    }
    ClassicSearch *c=calloc(1,sizeof(*c));
    if(!c)return "Not enough memory to list System Folders.";
    c->span=&volume;c->plus=plus;
    const char *why="Could not verify the HFS catalog within the scan limits.";
    if(!dolly_mac_walk_catalog(&volume,&catalog,plus,inventory_system_record,c) || !c->count)
        goto done;
    qsort(c->dirs,c->count,sizeof(*c->dirs),order_dir);
    for(unsigned i=1;i<c->count;++i)
        if(c->dirs[i].id==c->dirs[i-1].id)goto done;
    const ClassicDirectory *root=find_dir(c,2u);
    if(!root || root->parent!=1u || !root->len || root->len>=sizeof(root->name) ||
       (!plus && (root->len!=h[36] || root->len>27u || memcmp(root->name,h+37,root->len))))goto done;
    out->current_cnid=u32(h+92);
    if(plus && !out->current_cnid && !u32(h+100))out->current_cnid=u32(h+80);
    out->header_offset=volume.start+2u*SECTOR;
    out->media=media;
    if(plus) {
        unsigned name_bytes=root->len<sizeof(out->volume_name)-1u?root->len:sizeof(out->volume_name)-1u;
        memcpy(out->volume_name,root->name,name_bytes);
        if(u32(h+48)<=volume.blocks) {
            out->free_verified=1;
            out->free_bytes=(uint64_t)u32(h+48)*volume.block;
        }
    }
    for(unsigned i=0;i<c->n_pairs;++i) {
        ClassicPair *pair=&c->pairs[i];
        if(pair->systems!=1u || pair->finders!=1u || !pair->finder_readable ||
           pair->version.status!=DOLLY_MAC_SYSTEM_VERSION_FOUND)continue;
        if(out->count==DOLLY_MAC_SYSTEM_FOLDER_LIMIT) {
            why="Too many System Folders to present a complete list.";
            goto done;
        }
        DollyMacSystemFolder *row=&out->folders[out->count];
        if(!classic_path(c,pair->id,row->path)) {
            why="Cannot verify a complete System Folder path.";
            goto done;
        }
        row->cnid=pair->id;
        row->version=pair->version;
        ++out->count;
    }
    why=NULL;
done:
    if(why)memset(out,0,sizeof(*out));
    free(c->dirs);
    free(c);
    return why;
}

static DollyMacSystem probe_volume(MacSpan v,DollyAppleMedia media,unsigned *hint) {
    unsigned char h[SECTOR],alt[SECTOR];
    DollyMacSystem unknown={0};
    if(!dolly_mac_span_read(&v,2u*SECTOR,h,SECTOR))return unknown;
    if(media==DOLLY_APPLE_WRAPPED_HFS_PLUS) {
        if(u16(h)!=0x4244 || u16(h+124)!=0x482b)return unknown;
        uint32_t block=u32(h+20);
        uint64_t off=(uint64_t)u16(h+28)*SECTOR+(uint64_t)u16(h+126)*block;
        uint64_t bytes=(uint64_t)u16(h+128)*block;
        if(!fits(off,bytes,v.bytes) || bytes<6u*SECTOR)return unknown;
        v.start+=off;
        v.bytes=bytes;
        media=DOLLY_APPLE_HFS_PLUS;
        if(!dolly_mac_span_read(&v,2u*SECTOR,h,SECTOR))return unknown;
    }
    int plus=media==DOLLY_APPLE_HFS_PLUS;
    if(!plus && media!=DOLLY_APPLE_HFS)return unknown;
    unsigned flags=plus?u32(h+4):u16(h+10);
    if(!(flags&0x100u) || (plus && ((flags&0x2800u) || u32(h+12))))return unknown;
    v.block=plus?u32(h+40):u32(h+20);
    v.blocks=plus?u32(h+44):u16(h+18);
    v.allocation=plus?0u:(uint64_t)u16(h+28)*SECTOR;
    if(v.block<SECTOR || v.block%SECTOR || !v.blocks || v.bytes<6u*SECTOR ||
       !fits(v.allocation,(uint64_t)v.block*v.blocks,v.bytes-(plus?0u:2u*SECTOR)))
        return unknown;
    if(plus)v.bytes=(uint64_t)v.block*v.blocks;
    if(v.bytes<6u*SECTOR || !dolly_mac_span_read(&v,v.bytes-2u*SECTOR,alt,SECTOR))return unknown;
    uint32_t folder=u32(h+92); /* Classic MDB index 0 or HFS Plus index 3. */
    if(u16(h)!=(plus?0x482b:0x4244) || u16(alt)!=u16(h) || (plus && u32(alt+92) && u32(alt+92)!=folder &&
        (u32(h+68)==u32(alt+68) || memcmp(h+40,alt+40,8) || memcmp(h+112,alt+112,400))))
        return unknown;
    unsigned bitmap_hint=0;
    if(hint && plus && u16(h+2)==4 && u16(alt+2)==4 && !memcmp(h+72,alt+72,8)) {
        uint64_t bits=u64(h+72); /* TN1150: MacRoman 0, MacCentralEurRoman 29. */
        if(bits==1u)bitmap_hint=1;
        if(bits==(UINT32_C(1)<<29))bitmap_hint=2;
    }
    if(hint)*hint=bitmap_hint;
    if(plus && !folder) {
        /* Older Classic systems may only set finderInfo[0]. Accept it only
         * if a unique directory and its typed System file are corroborated. */
        folder=u32(h+80);
        if(u32(alt+80) && u32(alt+80)!=folder)return unknown;
    }
    if(!folder)return (DollyMacSystem){.status=DOLLY_MAC_SYSTEM_NO_BLESSED_FOLDER};
    if(folder!=2 && folder<16)return unknown;
    MacFork catalog;
    if(!dolly_mac_inline_fork(&v,&catalog,plus,h+(plus?288:150),plus?u64(h+272):u32(h+146)))
        return unknown;
    unsigned region=65535u;
    DollyMacSystem result=catalog_system(&v,&catalog,plus,folder,hint?&region:NULL);
    if(hint && result.status==DOLLY_MAC_SYSTEM_VERSION_FOUND) {
        /* Classic vers country codes: US=0, Britain=2, Poland=42. These
         * are suggestions only, and a conflicting bitmap yields no vote. */
        unsigned locale=(region==0u || region==2u)?1u:region==42u?2u:0u;
        if(locale)*hint=bitmap_hint && bitmap_hint!=locale?0u:locale;
    }
    return result;
}

static unsigned key(DollyMacSystem v) {
    return v.major*100u+v.minor*10u+v.patch;
}

DollyMacSystem dolly_mac_system_probe(DollyBlockSource *source,uint64_t start,uint64_t bytes,
                                      DollyAppleMedia media) {
    DollyMacSystem best={0};
    if(!source || start%SECTOR || bytes%SECTOR || bytes<6u*SECTOR ||
       !fits(start,bytes,dolly_block_size(source)))return best;
    uint32_t budget=MAX_TREE_SCAN;
    MacSpan volume={.source=source,.start=start,.bytes=bytes,.budget=&budget};
    if(media!=DOLLY_APPLE_APM)return probe_volume(volume,media,NULL);
    DollyAppleMap *map=malloc(sizeof(*map));
    if(!map)return best;
    if(dolly_apple_media_inspect(source,start,bytes,map)==DOLLY_APPLE_APM && map->count) {
        int all_empty=1;
        for(unsigned i=0;i<map->count;i++) {
            const DollyAppleVolume *part=&map->volumes[i];
            if(!fits(part->offset,part->bytes,bytes)) {
                all_empty=0;
                continue;
            }
            volume.start=start+part->offset;
            volume.bytes=part->bytes;
            DollyMacSystem current=probe_volume(volume,part->media,NULL);
            if(current.status!=DOLLY_MAC_SYSTEM_NO_BLESSED_FOLDER)all_empty=0;
            if(current.status==DOLLY_MAC_SYSTEM_VERSION_FOUND && key(current)>key(best))best=current;
        }
        if(all_empty)best.status=DOLLY_MAC_SYSTEM_NO_BLESSED_FOLDER;
    }
    free(map);
    return best;
}

unsigned dolly_mac_hfs_plus_script_hint(DollyBlockSource *source,uint64_t start,uint64_t bytes) {
    if(!source || start%SECTOR || bytes%SECTOR || bytes<6u*SECTOR ||
       !fits(start,bytes,dolly_block_size(source)))return 0;
    uint32_t budget=MAX_TREE_SCAN;
    MacSpan volume={.source=source,.start=start,.bytes=bytes,.budget=&budget};
    unsigned hint=0;
    (void)probe_volume(volume,DOLLY_APPLE_HFS_PLUS,&hint);
    return hint;
}
