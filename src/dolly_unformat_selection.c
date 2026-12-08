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

int dolly_unformat_number_dirs(DollyUnformatName *nodes,size_t count,int intl)
{
    /* The scan admits <=10,000 files of depth <=16 plus unknown parents. */
    enum { NAME_LIMIT=180000, NAME_ROOM=272 };
    if(count>NAME_LIMIT || (count && !nodes))return 0;
    if(!count)return 1;
    DraftNameKey *keys=calloc(count,sizeof(*keys));
    if(!keys)return 0;
    int ok=0;
    for(size_t i=0;i<count;++i) {
        DollyUnformatName *n=&nodes[i];
        if(!n->name || !*n->name || strlen(n->name)>255u || strchr(n->name,'/') ||
           (n->parent!=SIZE_MAX && n->parent>=i))goto done;
        keys[i]=(DraftNameKey){n,!!intl};
        n->number=0;
    }
    qsort(keys,count,sizeof(*keys),name_rank);
    for(size_t i=0;i<count;) {
        size_t end=i+1u,dirs=keys[i].node->directory?1u:0u;
        while(end<count && !name_group(&keys[i],&keys[end]))
            dirs+=keys[end++].node->directory?1u:0u;
        /* Also disambiguate a directory from a file of the same name. */
        if(dirs && end-i>1u) {
            unsigned next=0;
            for(size_t k=i;k<end;++k)if(keys[k].node->directory) {
                DollyUnformatName *n=keys[k].node;
                char alias[NAME_ROOM];
                DollyUnformatName probe={.name=alias,.parent=n->parent};
                const DraftNameKey key={&probe,!!intl};
                /* Reserve all original names, even if not selected. A new
                 * alias with a different base cannot share this suffix. */
                do {
                    if(++next>2u*NAME_LIMIT)goto done;
                    const int len=snprintf(alias,sizeof(alias),"%s [%u]",n->name,next);
                    if(len<0 || (size_t)len>=sizeof(alias))goto done;
                } while(bsearch(&key,keys,count,sizeof(*keys),name_group));
                n->number=next;
            }
        }
        i=end;
    }
    ok=1;
done:
    free(keys);
    return ok;
}
