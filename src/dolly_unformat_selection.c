#include "dolly_unformat_selection.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { REVIEW_LIMIT=4096, PATH_LIMIT=1023 };

static unsigned fold(unsigned ch,int international)
{
    if(ch>='a' && ch<='z')return ch-32u;
    if(international && ch>=224u && ch<=254u && ch!=247u)return ch-32u;
    return ch;
}

static int path_valid(const char *p)
{
    if(!p || !*p)return 0;
    unsigned total=0,size=0;
    const char *start=p;
    for(;;++p) {
        const unsigned ch=(unsigned char)*p;
        if(!ch || ch=='/') {
            if(!size || (size==1u && start[0]=='.') ||
               (size==2u && start[0]=='.' && start[1]=='.'))return 0;
            if(!ch)return 1;
            start=p+1;size=0;
        } else {
            if(ch==':' || ch<32u || ch==127u || ch==92u || size==255u)return 0;
            ++size;
        }
        if(++total>PATH_LIMIT)return 0;
    }
}

static int path_order(const DollyUnformatRow *a,const DollyUnformatRow *b,int *overlap)
{
    const unsigned char *p=(const unsigned char *)a->file->path;
    const unsigned char *q=(const unsigned char *)b->file->path;
    while(*p && *q && fold(*p,a->international)==fold(*q,b->international)){++p;++q;}
    if(overlap)*overlap=(!*p && (!*q || *q=='/')) || (!*q && *p=='/');
    return (int)fold(*p,a->international)-(int)fold(*q,b->international);
}

static int date_valid(const DollyUnformatDate *d)
{
    return d->days>=0 && d->minutes<1440u && d->ticks<3000u;
}

static int date_order(const DollyUnformatDate *p,const DollyUnformatDate *q)
{
    const int pd=date_valid(p),qd=date_valid(q);
    if(pd!=qd)return qd-pd;
    if(pd) {
        if(p->days!=q->days)return p->days>q->days?-1:1;
        if(p->minutes!=q->minutes)return p->minutes>q->minutes?-1:1;
        if(p->ticks!=q->ticks)return p->ticks>q->ticks?-1:1;
    }
    return 0;
}

static int sorted(const void *x,const void *y)
{
    const DollyUnformatRow *a=x,*b=y;
    const int path=path_order(a,b,NULL);
    if(path)return path;
    const int d=date_order(&a->file->modified,&b->file->modified);
    if(d)return d;
    const uint32_t ab=a->file->source_block,bb=b->file->source_block;
    if(ab!=bb)return ab<bb?-1:1;
    return (a->input_index>b->input_index)-(a->input_index<b->input_index);
}

int dolly_unformat_review(const DollyUnformatFile *files,size_t count,int international,DollyUnformatRow *rows)
{
    if(count>REVIEW_LIMIT || (count && (!files || !rows)))return 0;
    for(size_t i=0;i<count;++i)
        if(!path_valid(files[i].path) || (unsigned)files[i].eligibility>DOLLY_UNFORMAT_UNVERIFIED)
            return 0;
    if(!count)return 1;
    for(size_t i=0;i<count;++i)rows[i]=(DollyUnformatRow){&files[i],i,0,0,0,!!international};
    qsort(rows,count,sizeof(*rows),sorted);
    for(size_t i=0;i<count;) {
        size_t end=i+1u;
        while(end<count && !path_order(&rows[i],&rows[end],NULL))++end;
        for(size_t at=i;at<end;++at) {
            rows[at].version=(unsigned)(at-i+1u);
            rows[at].versions=(unsigned)(end-i);
        }
        i=end;
    }
    return 1;
}

static DollyUnformatSelectResult choose(DollyUnformatRow *rows,size_t count,
                                        size_t row,int selected,int preview)
{
    if(!rows || row>=count || count>REVIEW_LIMIT)return DOLLY_UNFORMAT_SELECT_REFUSED;
    if(!selected) {
        rows[row].selected=0;
        return DOLLY_UNFORMAT_SELECT_OK;
    }
    if(!rows[row].file || (rows[row].file->eligibility!=DOLLY_UNFORMAT_REBUILD_ELIGIBLE &&
       !(preview && rows[row].file->eligibility==DOLLY_UNFORMAT_EXPORT_ONLY)))
        return DOLLY_UNFORMAT_SELECT_REFUSED;
    for(size_t i=0;i<count;++i)if(i!=row && rows[i].selected) {
        int overlap;
        (void)path_order(&rows[row],&rows[i],&overlap);
        if(overlap)return DOLLY_UNFORMAT_SELECT_COLLISION;
    }
    rows[row].selected=1;
    return DOLLY_UNFORMAT_SELECT_OK;
}

DollyUnformatSelectResult dolly_unformat_choose(DollyUnformatRow *r,size_t n,size_t i,int s)
{
    return choose(r,n,i,s,0);
}

DollyUnformatSelectResult dolly_unformat_preview_choose(DollyUnformatRow *r,size_t n,size_t i,int s)
{
    return choose(r,n,i,s,1);
}

int dolly_unformat_draft(const DollyUnformatRow *rows,size_t count,
                          DollyUnformatDraftNode emit,void *ctx)
{
    if(!emit || count>REVIEW_LIMIT || (count && !rows))return 0;
    const DollyUnformatRow *prev=NULL;
    for(size_t i=0;i<count;++i) {
        const DollyUnformatRow *r=&rows[i];
        if(!r->selected)continue;
        if(!r->file || !path_valid(r->file->path) ||
           (r->file->eligibility!=DOLLY_UNFORMAT_REBUILD_ELIGIBLE &&
            r->file->eligibility!=DOLLY_UNFORMAT_EXPORT_ONLY))return 0;
        if(prev) {
            /* A descendant can be separated from an ancestor by entries
             * with e.g. a space before '/'. Check all selected ancestors. */
            if(prev->international!=r->international || path_order(prev,r,NULL)>=0)return 0;
            for(size_t j=0;j<i;++j)if(rows[j].selected) {
                int overlap;
                (void)path_order(&rows[j],r,&overlap);
                if(overlap || rows[j].file->source_block==r->file->source_block)return 0;
            }
        }
        prev=r;
    }
    prev=NULL;
    for(size_t i=0;i<count;++i) {
        const DollyUnformatRow *r=&rows[i];
        if(!r->selected)continue;
        const char *path=r->file->path;
        size_t common=0;
        if(prev) {
            const char *old=prev->file->path;
            while(path[common] && old[common] &&
                  fold((unsigned char)path[common],r->international)==
                  fold((unsigned char)old[common],r->international))++common;
        }
        for(const char *p=path;*p;++p)
            if(*p=='/' && (size_t)(p-path)>=common &&
               !emit(ctx,path,(size_t)(p-path),NULL))return 0;
        if(!emit(ctx,path,strlen(path),r->file))return 0;
        prev=r;
    }
    return 1;
}

static uint32_t date_word(const unsigned char *p,unsigned word)
{
    p+=4u*word;
    return (uint32_t)p[0]<<24 | (uint32_t)p[1]<<16 | (uint32_t)p[2]<<8 | p[3];
}

static DollyUnformatDate ffs_date(const unsigned char p[512],uint32_t type,
                                  uint32_t block,uint32_t secondary)
{
    const DollyUnformatDate unknown={-1,0,0};
    if(!p || type<UINT32_C(0x444f5300) || type>UINT32_C(0x444f5307) ||
       date_word(p,0)!=2u || date_word(p,1)!=block || date_word(p,127)!=secondary)
        return unknown;
    uint32_t sum=0;
    for(unsigned i=0;i<128u;++i)sum+=date_word(p,i);
    /* LNFS shares its NaC and DateStamp layout across file/dir entries. */
    const unsigned word=(type&255u)>=6u ? 113u : 105u;
    const uint32_t d=date_word(p,word),m=date_word(p,word+1u),t=date_word(p,word+2u);
    if(sum || d>INT32_MAX || m>=1440u || t>=3000u || !(d|m|t))return unknown;
    return (DollyUnformatDate){(int32_t)d,(uint16_t)m,(uint16_t)t};
}

DollyUnformatDate dolly_unformat_ffs_display_date(const unsigned char p[512],uint32_t type,uint32_t block)
{
    return ffs_date(p,type,block,UINT32_MAX-2u);
}

DollyUnformatDate dolly_unformat_ffs_directory_date(const unsigned char p[512],uint32_t type,uint32_t block)
{
    return ffs_date(p,type,block,2u);
}

typedef struct DraftNameKey {
    DollyUnformatName *node;
    int international;
} DraftNameKey;

static int name_group(const void *x,const void *y)
{
    const DraftNameKey *a=x,*b=y;
    if(a->node->parent!=b->node->parent)return a->node->parent<b->node->parent?-1:1;
    const unsigned char *p=(const unsigned char *)a->node->name;
    const unsigned char *q=(const unsigned char *)b->node->name;
    while(*p && *q && fold(*p,a->international)==fold(*q,a->international)){++p;++q;}
    return (int)fold(*p,a->international)-(int)fold(*q,a->international);
}

static int name_rank(const void *x,const void *y)
{
    const int group=name_group(x,y);
    if(group)return group;
    const DraftNameKey *a=x,*b=y;
    const int d=date_order(&a->node->modified,&b->node->modified);
    if(d)return d;
    const uint32_t ab=a->node->source_block,bb=b->node->source_block;
    return ab==bb?0:ab<bb?-1:1;
}

unsigned dolly_unformat_ffs_name_limit(uint32_t type)
{
    if(type<UINT32_C(0x444f5300) || type>UINT32_C(0x444f5307))return 0;
    return (type&255u)>=6u ? DOLLY_UNFORMAT_NAME_MAX : 30u;
}

int dolly_unformat_version_name(char *out,size_t cap,const char *name,
                               unsigned number,unsigned limit)
{
    if(!out || !name || !limit || limit>DOLLY_UNFORMAT_NAME_MAX)return -1;
    char suffix[16];
    const int n=number?snprintf(suffix,sizeof(suffix),"_%03u",number):0;
    const size_t raw=strlen(name);
    if(!raw || n<0 || (size_t)n>=sizeof(suffix) || (unsigned)n>=limit ||
       (!number && raw>limit))return -1;
    size_t len=raw, room=limit-(size_t)n;
    if(len>room)len=room;
    if(cap<=len+(size_t)n)return -1;
    memcpy(out,name,len);
    if(n)memcpy(out+len,suffix,(size_t)n);
    out[len+(size_t)n]=0;
    return (int)(len+(size_t)n);
}

typedef struct DraftNameSlot {
    const char *name;
    size_t parent;
    int owned;
} DraftNameSlot;

static DraftNameSlot *name_slot(DraftNameSlot *table,size_t mask,
                                 size_t parent,const char *name,int intl)
{
    const unsigned char *p=(const unsigned char *)name;
    uint32_t hash=UINT32_C(2166136261)^(uint32_t)parent;
    for(;*p;++p)hash=(hash^fold(*p,intl))*UINT32_C(16777619);
    for(size_t pos=hash&mask;;pos=(pos+1u)&mask) {
        DraftNameSlot *slot=&table[pos];
        if(!slot->name)return slot;
        if(slot->parent==parent) {
            const unsigned char *q=(const unsigned char *)slot->name;
            p=(const unsigned char *)name;
            while(*p && *q && fold(*p,intl)==fold(*q,intl)){++p;++q;}
            if(!*p && !*q)return slot;
        }
    }
}

int dolly_unformat_number_names(DollyUnformatName *nodes,size_t count,int intl,unsigned limit)
{
    enum { NAME_LIMIT=180000 };
    if(count>NAME_LIMIT || (count && !nodes) || !limit || limit>DOLLY_UNFORMAT_NAME_MAX)return 0;
    if(!count)return 1;
    size_t slots=4;
    while(slots<4u*count)slots*=2u;
    DraftNameKey *keys=calloc(count,sizeof(*keys));
    DraftNameSlot *reserved=calloc(slots,sizeof(*reserved));
    int ok=0;
    if(!keys || !reserved)goto done;
    for(size_t i=0;i<count;++i) {
        DollyUnformatName *n=&nodes[i];
        if(!n->name || !*n->name || strlen(n->name)>limit || strchr(n->name,'/') ||
           (unsigned)n->kind>DOLLY_UNFORMAT_NAME_FILE || (n->parent!=SIZE_MAX && n->parent>=i))goto done;
        keys[i]=(DraftNameKey){n,!!intl};
        n->number=0;
        *name_slot(reserved,slots-1u,n->parent,n->name,intl)=(DraftNameSlot){n->name,n->parent,0};
    }
    qsort(keys,count,sizeof(*keys),name_rank);
    for(size_t i=0;i<count;) {
        size_t end=i,dirs=0,files=0;
        do {
            dirs+=keys[end].node->kind==DOLLY_UNFORMAT_NAME_DIRECTORY;
            files+=keys[end].node->kind==DOLLY_UNFORMAT_NAME_FILE;
        } while(++end<count && !name_group(&keys[i],&keys[end]));
        for(unsigned kind=DOLLY_UNFORMAT_NAME_DIRECTORY;kind<=DOLLY_UNFORMAT_NAME_FILE;++kind) {
            if(kind==DOLLY_UNFORMAT_NAME_DIRECTORY?(!dirs || end-i<=1u):files<=1u)continue;
            unsigned next=0;
            for(size_t k=i;k<end;++k)if((unsigned)keys[k].node->kind==kind) {
                DollyUnformatName *n=keys[k].node;
                char alias[DOLLY_UNFORMAT_NAME_MAX+1];
                DraftNameSlot *slot;
                int len;
                do {
                    if(++next>2u*NAME_LIMIT)goto done;
                    len=dolly_unformat_version_name(alias,sizeof(alias),n->name,next,limit);
                    if(len<0)goto done;
                    slot=name_slot(reserved,slots-1u,n->parent,alias,intl);
                    /* Truncation can make different base names collide. */
                } while(slot->name);
                char *owned=malloc((size_t)len+1u);
                if(!owned)goto done;
                memcpy(owned,alias,(size_t)len+1u);
                *slot=(DraftNameSlot){owned,n->parent,1};
                n->number=next;
            }
        }
        i=end;
    }
    ok=1;
done:
    if(reserved)for(size_t i=0;i<slots;++i)if(reserved[i].owned)free((void *)reserved[i].name);
    free(reserved);free(keys);
    return ok;
}
