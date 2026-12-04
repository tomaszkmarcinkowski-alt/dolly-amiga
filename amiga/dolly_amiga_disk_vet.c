#include "dolly_amiga_disk_vet.h"
#include "dolly_amiga_fonts.h"
#include "dolly_amiga_restore_source.h"
#include "dolly_disk_vet.h"
#include "dolly_rdb_review.h"
#include "dolly_amiga_destructive.h"
#include "dolly_surface_log.h"
#include <dos/dos.h>
#include <graphics/rastport.h>
#include <graphics/text.h>
#include <intuition/screens.h>
#include <libraries/asl.h>
#include <libraries/gadtools.h>
#include <proto/asl.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <clib/alib_protos.h>
#include <proto/gadtools.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern struct Library *AslBase;

enum { VET_STOP=601,VET_SAVE,VET_UP,VET_DOWN,VET_END,VET_PARTITIONS,VET_SCAN,VET_CANCEL, LOG_LINES=192,LOG_COLS=116 };
typedef struct VetWindow {
    struct Window *w;
    struct Gadget *gadgets,*stop,*save;
    struct DrawInfo *di;
    APTR visual;
    BPTR source_lock;
    LONG x,right,y,log_y,log_bottom,log_right,controls,bar,h,visible;
    unsigned count,top,omitted,polls;
    uint64_t bytes,total_sectors;
    int recovery;
    DollyVetStage stage;
    int running,stop_now,close_now,changed,reached_end;
    const char *path,*result;
    char log[LOG_LINES][LOG_COLS];
} VetWindow;

static const char *const stages[]={"Source","Root","Bitmap","Directory / files"};

static unsigned last_top(const VetWindow *v) {
    return v->count>(unsigned)v->visible ? v->count-(unsigned)v->visible : 0u;
}

static void add_line(void *ctx,DollyVetLevel level,uint32_t block,const char *s) {
    VetWindow *v=ctx;
    const char *tag=level==DOLLY_VET_INFO?"INFO":level==DOLLY_VET_ISSUE?"WARN":"LIMIT";
    if(v->count==LOG_LINES) {
        if(v->omitted!=~0u)++v->omitted;
        v->changed=1;
        return;
    }
    const int following=v->top==last_top(v);
    char *dst=v->log[v->count++];
    int prefix=block==DOLLY_VET_NO_BLOCK?snprintf(dst,LOG_COLS,"[%s] ",tag):
                 snprintf(dst,LOG_COLS,"[%s] Block %lu: ",tag,(unsigned long)block);
    if(prefix>=0 && (size_t)prefix<LOG_COLS) {
        size_t text_n=strlen(s),room=LOG_COLS-1u-(size_t)prefix;
        if(text_n>room)text_n=room;
        memcpy(dst+prefix,s,text_n);
        dst[(size_t)prefix+text_n]=0;
    } else dst[0]=0;
    if(following)v->top=last_top(v);
    v->changed=1;
}

static void line_fit(struct RastPort *rp,LONG x,LONG y,LONG width,const char *s) {
    size_t n=strlen(s);
    while(n && TextLength(rp,(STRPTR)s,(ULONG)n)>width)--n;
    if(n){Move(rp,x,y+rp->TxBaseline);Text(rp,(STRPTR)s,(ULONG)n);}
}

static void draw(VetWindow *v) {
    struct RastPort *rp=v->w->RPort;
    const UWORD *pen=v->di->dri_Pens;
    char info[300],count[21],progress[12];
    ULONG filled=0;
    SetDrMd(rp,JAM1);
    SetAPen(rp,pen[BACKGROUNDPEN]);
    /* Do not erase the right-hand scroll buttons or the footer gadgets. */
    RectFill(rp,v->x,v->y,v->right,v->log_y-1);
    RectFill(rp,v->x,v->log_y,v->log_right,v->log_bottom);
    RectFill(rp,v->x,v->controls,v->stop->LeftEdge-4,v->controls+v->h);
    RectFill(rp,v->x,v->bar,v->right,v->bar+v->h+2);
    SetAPen(rp,pen[SHADOWPEN]);
    Move(rp,v->x,v->log_bottom);Draw(rp,v->x,v->log_y);Draw(rp,v->log_right,v->log_y);
    SetAPen(rp,pen[SHINEPEN]);
    Draw(rp,v->log_right,v->log_bottom);Draw(rp,v->x,v->log_bottom);
    SetAPen(rp,pen[TEXTPEN]);
    snprintf(info,sizeof(info),"Source: %s",v->path);
    line_fit(rp,v->x+2,v->y,v->right-v->x-3,info);
    snprintf(info,sizeof(info),"%s%s",v->running?"Stage: ":"Result: ",
             v->running?(v->recovery?v->result:stages[v->stage]):v->result);
    line_fit(rp,v->x+2,v->y+v->h+1,v->right-v->x-3,info);
    for(unsigned i=0;i<(unsigned)v->visible && v->top+i<v->count;++i)
        line_fit(rp,v->x+4,v->log_y+3+(LONG)i*v->h,v->log_right-v->x-8,v->log[v->top+i]);
    dolly_surface_log_decimal(count,v->bytes/512u);
    snprintf(info,sizeof(info),"%s: %s%s",v->recovery?"Sectors scanned":"Sectors read",
             count,v->omitted?"  (log capped)":"");
    line_fit(rp,v->x,v->controls,v->stop->LeftEdge-v->x-5,info);
    /* Label the completed audit stages, not the percentage of disk sectors. */
    const LONG track_right=v->right-TextLength(rp,(STRPTR)"100%",4)-8;
    SetAPen(rp,pen[SHADOWPEN]);
    Move(rp,v->x,v->bar+v->h);Draw(rp,v->x,v->bar);Draw(rp,track_right,v->bar);
    SetAPen(rp,pen[SHINEPEN]);
    Draw(rp,track_right,v->bar+v->h);Draw(rp,v->x,v->bar+v->h);
    if(v->recovery && v->total_sectors)
        filled=(ULONG)((v->bytes/512u)*(uint64_t)(track_right-v->x-2)/v->total_sectors);
    else if(v->stage>DOLLY_VET_SOURCE)
        filled=(ULONG)(track_right-v->x-2)*(ULONG)v->stage/4u;
    if(!v->running && !v->stop_now && v->reached_end)
        filled=(ULONG)(track_right-v->x-2);
    if(filled && v->h>3) {
        SetAPen(rp,pen[FILLPEN]);
        RectFill(rp,v->x+1,v->bar+1,v->x+(LONG)filled,v->bar+v->h-1);
    }
    SetAPen(rp,pen[TEXTPEN]);
    if(v->recovery) {
        const ULONG percent=v->total_sectors?(ULONG)((v->bytes/512u)*100u/v->total_sectors):0;
        snprintf(progress,sizeof(progress),"%lu%%",(unsigned long)percent);
        line_fit(rp,track_right+4,v->bar,v->right-track_right-3,v->stop_now?"Stop":progress);
    } else line_fit(rp,track_right+4,v->bar,v->right-track_right-3,
                   v->stop_now?"Stop":(!v->running && v->reached_end)?"4/4":
                   v->stage==DOLLY_VET_SOURCE?"0/4":v->stage==DOLLY_VET_ROOT?"1/4":
                   v->stage==DOLLY_VET_BITMAP?"2/4":"3/4");
    v->changed=0;
}

static int write_line(BPTR fh,const char *s) {
    LONG n=(LONG)strlen(s);
    return Write(fh,(APTR)s,n)==n && Write(fh,(APTR)"\n",1)==1;
}

static int path_unused(const char *s) {
    BPTR lock=Lock((STRPTR)s,ACCESS_READ);
    if(lock){UnLock(lock);return 0;}
    return IoErr()==ERROR_OBJECT_NOT_FOUND;
}

static void save_log(VetWindow *v) {
    struct FileRequester *f;
    char path[256],partial[261],summary[310],count[21];
    BPTR dest=0,fh=0;
    int ok=0,wrote=0;
    if(!AslBase || !v->source_lock)return;
    f=(struct FileRequester *)AllocAslRequestTags(ASL_FileRequest,
        ASL_FuncFlags,(ULONG)FILF_SAVE,ASLFR_Window,(ULONG)v->w,
        ASLFR_TitleText,(ULONG)(v->recovery?"Save RDB Recovery log":"Save Disk Vet log"),
        ASLFR_InitialFile,(ULONG)(v->recovery?"dolly-rdb-recovery.txt":"dolly-disk-vet.txt"),TAG_DONE);
    if(!f)return;
    if(!AslRequest(f,NULL))goto out;
    if(!f->fr_File || !*f->fr_File || strpbrk((const char *)f->fr_File,":/"))goto out;
    dest=Lock(f->fr_Drawer && *f->fr_Drawer?f->fr_Drawer:(STRPTR)"",ACCESS_READ);
    if(!dest || SameLock(v->source_lock,dest)!=LOCK_DIFFERENT) {
        add_line(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Choose another volume for the log (e.g. RAM:).");
        goto out;
    }
    if(!NameFromLock(dest,(STRPTR)path,sizeof(path)) ||
       !AddPart((STRPTR)path,f->fr_File,sizeof(path)) || !path_unused(path)) {
        add_line(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Log target exists or its path is invalid.");
        goto out;
    }
    snprintf(partial,sizeof(partial),"%s.part",path);
    if(!path_unused(partial) || !(fh=Open((STRPTR)partial,MODE_NEWFILE)))goto out;
    wrote=1;
    dolly_surface_log_decimal(count,v->bytes/512u);
    snprintf(summary,sizeof(summary),"Source: %s",v->path);
    ok=write_line(fh,v->recovery?"Dolly RDB Recovery (read-only draft)":
                  "Dolly Disk Vet (read-only metadata audit)") && write_line(fh,summary);
    snprintf(summary,sizeof(summary),"Result: %s; %s: %s",v->result,
             v->recovery?"sectors scanned":"sectors read",count);
    ok=ok && write_line(fh,summary);
    for(unsigned i=0;ok && i<v->count;++i)ok=write_line(fh,v->log[i]);
    if(ok && v->omitted) {
        snprintf(summary,sizeof(summary),"Log truncated: %lu additional entries omitted.",(unsigned long)v->omitted);
        ok=write_line(fh,summary);
    }
    if(!Close(fh))ok=0;
    if(ok && path_unused(path))ok=Rename((STRPTR)partial,(STRPTR)path)!=0;
    else ok=0;
    if(!ok && wrote) (void)DeleteFile((STRPTR)partial);
    add_line(v,ok?DOLLY_VET_INFO:DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,
             ok?"Log saved.":"Could not save the log.");
out:
    if(dest)UnLock(dest);
    FreeAslRequest(f);
}

static void pump(VetWindow *v) {
    struct IntuiMessage *m;
    while((m=GT_GetIMsg(v->w->UserPort))!=NULL) {
        const ULONG cls=m->Class;
        const UWORD id=cls==IDCMP_GADGETUP && m->IAddress?
                      ((struct Gadget *)m->IAddress)->GadgetID:0;
        if(cls==IDCMP_REFRESHWINDOW) {
            GT_BeginRefresh(v->w);draw(v);GT_EndRefresh(v->w,TRUE);
        }
        GT_ReplyIMsg(m);
        if(cls==IDCMP_CLOSEWINDOW) {
            if(v->running)v->stop_now=1;
            else v->close_now=1;
        } else if(id==VET_STOP && v->running)v->stop_now=1;
        else if(id==VET_SAVE && !v->running)save_log(v);
        else if(id==VET_UP && v->top){--v->top;v->changed=1;}
        else if(id==VET_DOWN && v->top<last_top(v)){++v->top;v->changed=1;}
        else if(id==VET_END){v->top=last_top(v);v->changed=1;}
        if(v->close_now || (v->stop_now && v->running))break;
    }
}

static int tick(void *ctx,DollyVetStage stage,uint64_t bytes) {
    VetWindow *v=ctx;
    const int phase=stage!=v->stage;
    v->stage=stage;v->bytes=bytes;
    if(phase || (++v->polls&31u)==0u || v->polls==1u) {
        pump(v);
        if(!v->stop_now)draw(v);
        if(phase)WaitTOF();
    }
    return !v->stop_now;
}

static DollyBlockReadResult image_read(void *ctx,uint64_t off,void *buf,size_t n) {
    BPTR f=*(const BPTR *)ctx;
    DollyBlockReadResult r={DOLLY_BLOCK_EIO,0u};
    if(off>INT32_MAX || n>INT32_MAX || Seek(f,(LONG)off,OFFSET_BEGINNING)==-1)return r;
    LONG actual=Read(f,buf,(LONG)n);
    if(actual<0)return r;
    r.bytes_read=(size_t)actual;
    r.status=r.bytes_read==n?DOLLY_BLOCK_OK:DOLLY_BLOCK_ESHORT;
    return r;
}

static void image_close(void *ctx) {(void)ctx;} /* owned by window runner */

static struct Gadget *button(struct Gadget *last,struct NewGadget *ng,
    LONG x,LONG y,LONG width,LONG height,UWORD id,const char *s,int off) {
    ng->ng_LeftEdge=(WORD)x;ng->ng_TopEdge=(WORD)y;ng->ng_Width=(WORD)width;
    ng->ng_Height=(WORD)height;ng->ng_GadgetID=id;ng->ng_GadgetText=(STRPTR)s;
    return CreateGadget(BUTTON_KIND,last,ng,GA_Disabled,(ULONG)off,TAG_DONE);
}

typedef struct VetPartitionRow {
    struct Node node;
    char text[100];
} VetPartitionRow;

static int pick_partition(void *ctx,const DollyVetPartition *choices,unsigned count) {
    VetWindow *v=ctx;
    struct Window *w=NULL;
    struct Gadget *gadgets=NULL,*last,*scan;
    struct NewGadget ng={0};
    struct List rows;
    VetPartitionRow *items=calloc(count,sizeof(*items));
    int result=-2,selected=-1,done=0;
    pump(v);
    if(v->stop_now){result=-1;goto out;}
    if(!items)goto out;
    draw(v);
    NewList(&rows);
    for(unsigned i=0;i<count;++i) {
        char sectors[21];
        dolly_surface_log_decimal(sectors,choices[i].layout.length/512u);
        snprintf(items[i].text,sizeof(items[i].text),"#%u %s  DOS/%u  %s sect.",
                 choices[i].number,choices[i].name[0]?choices[i].name:"(unnamed)",
                 (unsigned)(choices[i].layout.dos_type&255u),sectors);
        items[i].node.ln_Name=items[i].text;
        AddTail(&rows,&items[i].node);
    }
    w=OpenWindowTags(NULL,WA_PubScreen,(ULONG)v->w->WScreen,
        WA_Title,(ULONG)"Select OFS/FFS partition",WA_Width,520UL,WA_Height,156UL,
        WA_Left,36UL,WA_Top,(ULONG)v->w->WScreen->BarHeight+18UL,
        WA_CloseGadget,TRUE,WA_DragBar,TRUE,WA_SmartRefresh,TRUE,WA_Activate,TRUE,
        WA_IDCMP,LISTVIEWIDCMP|BUTTONIDCMP|IDCMP_CLOSEWINDOW|IDCMP_REFRESHWINDOW,TAG_DONE);
    if(!w)goto out;
    last=CreateContext(&gadgets);
    if(!last)goto out;
    ng.ng_VisualInfo=v->visual;ng.ng_TextAttr=dolly_amiga_text_attr(0);
    const LONG left=w->BorderLeft+6,right=w->Width-w->BorderRight-6;
    const LONG top=w->BorderTop+4,footer=w->Height-w->BorderBottom-21;
    ng.ng_LeftEdge=(WORD)left;ng.ng_TopEdge=(WORD)top;
    ng.ng_Width=(WORD)(right-left);ng.ng_Height=(WORD)(footer-top-5);
    ng.ng_GadgetID=VET_PARTITIONS;
    last=CreateGadget(LISTVIEW_KIND,last,&ng,GTLV_Labels,(ULONG)&rows,
        GTLV_ShowSelected,(ULONG)NULL,GTLV_Selected,(ULONG)~0UL,TAG_DONE);
    if(!last)goto out;
    last=button(last,&ng,right-157,footer,76,15,VET_SCAN,"Scan",1);
    if(!last)goto out;
    scan=last;
    last=button(last,&ng,right-75,footer,76,15,VET_CANCEL,"Cancel",0);
    if(!last)goto out;
    AddGList(w,gadgets,(ULONG)-1,-1,NULL);
    RefreshGList(gadgets,w,NULL,-1);
    GT_RefreshWindow(w,NULL);
    while(!done) {
        struct IntuiMessage *m;
        Wait((1UL<<w->UserPort->mp_SigBit)|(1UL<<v->w->UserPort->mp_SigBit));
        pump(v);
        if(v->stop_now){result=-1;break;}
        while(!done && (m=GT_GetIMsg(w->UserPort))!=NULL) {
            const ULONG cls=m->Class;
            const UWORD id=cls==IDCMP_GADGETUP && m->IAddress?
                ((struct Gadget *)m->IAddress)->GadgetID:0;
            const UWORD code=m->Code;
            if(cls==IDCMP_REFRESHWINDOW){GT_BeginRefresh(w);GT_EndRefresh(w,TRUE);}
            GT_ReplyIMsg(m);
            if(cls==IDCMP_CLOSEWINDOW || id==VET_CANCEL){result=-1;done=1;}
            else if(id==VET_PARTITIONS && (unsigned)code<count) {
                selected=(int)code;
                GT_SetGadgetAttrs(scan,w,NULL,GA_Disabled,FALSE,TAG_DONE);
            } else if(id==VET_SCAN && selected>=0){result=selected;done=1;}
        }
    }
out:
    if(w)CloseWindow(w);
    if(gadgets)FreeGadgets(gadgets);
    free(items);
    if(result==-1)v->stop_now=1;
    if(result==-2)add_line(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Cannot open the partition picker.");
    return result;
}

static int setup(VetWindow *v,struct Screen *screen) {
    struct Gadget *last;
    struct NewGadget ng={0};
    v->di=GetScreenDrawInfo(screen);v->visual=GetVisualInfo(screen,TAG_DONE);
    if(!v->di || !v->visual)return 0;
    v->w=OpenWindowTags(NULL,WA_PubScreen,(ULONG)screen,
        WA_Title,(ULONG)(v->recovery?"Dolly - RDB Recovery":"Dolly - Disk Vet"),WA_Width,600UL,WA_Height,220UL,
        WA_Left,8UL,WA_Top,(ULONG)screen->BarHeight+2UL,
        WA_CloseGadget,TRUE,WA_DragBar,TRUE,WA_DepthGadget,TRUE,
        WA_SmartRefresh,TRUE,WA_Activate,TRUE,
        WA_IDCMP,IDCMP_GADGETUP|IDCMP_CLOSEWINDOW|IDCMP_REFRESHWINDOW,TAG_DONE);
    if(!v->w)return 0;
    dolly_amiga_window_font(v->w,1);
    v->h=v->w->RPort->TxHeight;
    if(v->h>15L || v->h<6L) {
        dolly_amiga_window_font(v->w,0);
        v->h=v->w->RPort->TxHeight;
        ng.ng_TextAttr=dolly_amiga_text_attr(0);
    } else ng.ng_TextAttr=dolly_amiga_text_attr(1);
    v->x=v->w->BorderLeft+4;v->right=v->w->Width-v->w->BorderRight-5;
    v->y=v->w->BorderTop+4;v->log_y=v->y+v->h*2+4;
    v->bar=v->w->Height-v->w->BorderBottom-v->h-5;v->controls=v->bar-v->h-9;
    v->log_bottom=v->controls-4;v->log_right=v->right-42;
    v->visible=(v->log_bottom-v->log_y-5)/v->h;
    if(v->visible<3)return 0;
    ng.ng_VisualInfo=v->visual;
    last=CreateContext(&v->gadgets);
    if(!last)return 0;
    LONG width=TextLength(v->w->RPort,(STRPTR)"Save log...",11)+14;
    if(width<76L)width=76L;
    last=button(last,&ng,v->right-2*width-5,v->controls,width,v->h+5,VET_STOP,"Stop",0);
    if(!last)return 0;
    v->stop=last;
    last=button(last,&ng,v->right-width+1,v->controls,width,v->h+5,VET_SAVE,"Save log...",1);
    if(!last)return 0;
    v->save=last;
    last=button(last,&ng,v->log_right+5,v->log_y,37,v->h+5,VET_UP,"Up",0);
    if(!last)return 0;
    last=button(last,&ng,v->log_right+5,v->log_y+v->h+7,37,v->h+5,VET_DOWN,"Down",0);
    if(!last)return 0;
    last=button(last,&ng,v->log_right+5,v->log_bottom-v->h-4,37,v->h+5,VET_END,"End",0);
    if(!last)return 0;
    AddGList(v->w,v->gadgets,(ULONG)-1,-1,NULL);
    RefreshGList(v->gadgets,v->w,NULL,-1);
    GT_RefreshWindow(v->w,NULL);
    return 1;
}

typedef struct RecoveryReview {
    VetWindow *view;
    DollyRdbCandidate *rows;
    unsigned count;
    int overflow;
    char conflict[220];
} RecoveryReview;

static int survey_tick(void *context,uint64_t scanned) {
    RecoveryReview *review=context;
    VetWindow *v=review->view;
    v->bytes=scanned*512u;
    if((++v->polls&31u)==0u || v->polls==1u) {
        pump(v);
        if(!v->stop_now)draw(v);
    }
    return !v->stop_now;
}

static void log_recovery_candidate(void *context,const DollyRdbCandidate *c) {
    RecoveryReview *review=context;
    VetWindow *v=review->view;
    char start[21],minimum[21],maximum[21],parent[21],line[LOG_COLS];
    dolly_surface_log_decimal(start,c->start_lba);
    dolly_surface_log_decimal(minimum,c->start_lba+c->min_blocks-1u);
    dolly_surface_log_decimal(maximum,c->start_lba+c->max_blocks-1u);
    snprintf(line,sizeof(line),"DOS/%u start LBA %s, last LBA %s..%s",
             (unsigned)(c->dos_type&255u),start,minimum,maximum);
    add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
    if(c->relation==DOLLY_CANDIDATE_CONTAINED ||
       c->relation==DOLLY_CANDIDATE_START_INSIDE ||
       c->relation==DOLLY_CANDIDATE_POSSIBLE_OVERLAP) {
        dolly_surface_log_decimal(parent,c->enclosing_lba);
        snprintf(line,sizeof(line),"%s at LBA %s.",
                 c->relation==DOLLY_CANDIDATE_CONTAINED?"Nested in candidate":
                 c->relation==DOLLY_CANDIDATE_START_INSIDE?"Start inside candidate":
                 "Possible overlap with candidate",parent);
        add_line(v,DOLLY_VET_ISSUE,DOLLY_VET_NO_BLOCK,line);
    }
    const DollyRdbPartEvidence *e=&c->part;
    if(e->status==DOLLY_PART_CORROBORATES) {
        snprintf(line,sizeof(line),"Surviving PART LBA %lu: %.31s, %lu sectors.",
                 (unsigned long)e->descriptor_lba,e->device[0]?e->device:"(unnamed)",
                 (unsigned long)e->blocks);
        add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
    }
    if(e->settings_conflict || e->status==DOLLY_PART_CONFLICT) {
        if(e->settings_conflict)snprintf(review->conflict,sizeof(review->conflict),
            "Surviving PART at LBA %lu conflicts with settings at LBA %lu for volume LBA %s.",
            (unsigned long)e->descriptor_lba,(unsigned long)e->conflicting_settings_lba,start);
        else snprintf(review->conflict,sizeof(review->conflict),
            "Surviving PART at LBA %lu conflicts with the geometry or DosType for volume LBA %s.",
            (unsigned long)e->descriptor_lba,start);
        add_line(v,DOLLY_VET_ISSUE,DOLLY_VET_NO_BLOCK,review->conflict);
    }
    if(dolly_rdb_candidate_plan_member(c)) {
        if(review->count<DOLLY_RDB_PLACEMENT_MAX_SECTORS)
            review->rows[review->count++]=*c;
        else review->overflow=1;
    }
}

static int ask_part(void *context,const DollyRdbCandidate *c) {
    VetWindow *v=context;
    const DollyRdbPartEvidence *e=&c->part;
    const DollyRdbPartSettings *s=&e->settings;
    char start[21],end[21],boot[24],baud[24],control[24],body[672];
    dolly_surface_log_decimal(start,c->start_lba);
    dolly_surface_log_decimal(end,c->start_lba+e->blocks-1u);
    if(s->env_last>=19u)snprintf(boot,sizeof(boot),"%lu",(unsigned long)s->boot_blocks);
    else strcpy(boot,"not recorded");
    if(s->env_last>=17u)snprintf(baud,sizeof(baud),"%lu",(unsigned long)s->baud);
    else strcpy(baud,"not recorded");
    if(s->env_last>=18u)snprintf(control,sizeof(control),"$%08lX",(unsigned long)s->control);
    else strcpy(control,"not recorded");
    int n=snprintf(body,sizeof(body),
        "Surviving PART at LBA %lu: %.31s (DOS/%u)\n"
        "Partition LBA %s to %s; cylinders %lu to %lu\n"
        "Geometry: %lu heads x %lu blocks per track\n"
        "Bootable: %s   Automount: %s   BootPri: %ld\n"
        "MaxTransfer: $%08lX   Mask: $%08lX\n"
        "Buffers: %lu   BufMemType: $%08lX   Interleave: %lu\n"
        "Flags: $%08lX   HostID: %lu   DevFlags: $%08lX\n"
        "BootBlocks: %s   Baud: %s   Control: %s\n"
        "%sUse these recorded values in the read-only draft?\n"
        "No disk or image will be changed.",
        (unsigned long)e->descriptor_lba,e->device[0]?e->device:"(unnamed)",
        (unsigned)(c->dos_type&255u),start,end,(unsigned long)e->low_cylinder,
        (unsigned long)e->high_cylinder,(unsigned long)e->heads,(unsigned long)e->blocks_per_track,
        (s->part_flags&1u)?"yes":"no",(s->part_flags&2u)?"no":"yes",(long)s->boot_priority,
        (unsigned long)s->max_transfer,(unsigned long)s->mask,(unsigned long)s->buffers,
        (unsigned long)s->buffer_memory,(unsigned long)s->interleave,(unsigned long)s->part_flags,
        (unsigned long)s->host_id,(unsigned long)s->device_flags,boot,baud,control,
        (s->env_last>19u || (s->part_flags&~UINT32_C(3)))?"Additional fields/flags are not interpreted.\n":"");
    if(n<0 || (size_t)n>=sizeof(body))return 0;
    pump(v);
    if(v->stop_now)return 0;
    draw(v);
    const int choice=dolly_amiga_role_request(v->w,"Dolly - Warning: Surviving PART",body,
                                            "Use in draft","Do not use",NULL);
    pump(v);
    return choice==1 && !v->stop_now;
}

static void run_recovery(VetWindow *v,DollyBlockSource *source,uint64_t size) {
    unsigned char head[12];
    const DollyBlockReadResult first=dolly_block_read(source,0,head,sizeof(head));
    if(first.status!=DOLLY_BLOCK_OK || first.bytes_read!=sizeof(head)) {
        v->result="Cannot read the image header";return;
    }
    if(memcmp(head,"FORM",4)==0 && memcmp(head+8,"DOLY",4)==0) {
        v->result="RDB Recovery needs a plain disk image";return;
    }
    RecoveryReview review={.view=v};
    review.rows=calloc(DOLLY_RDB_PLACEMENT_MAX_SECTORS,sizeof(*review.rows));
    if(!review.rows){v->result="Not enough memory to review PART evidence";return;}
    v->total_sectors=size/512u;
    v->result="Scanning sectors for filesystem metadata";
    const DollyRdbSurveyHooks hooks={&review,survey_tick,log_recovery_candidate};
    const DollyRdbSurveyReport r=dolly_rdb_survey(source,0,v->total_sectors,&hooks);
    v->bytes=r.sectors_scanned*512u;
    v->reached_end=r.relationships_checked;
    pump(v);
    if(r.status==DOLLY_SURVEY_STOPPED || v->stop_now) {
        v->result="Stopped; no recovery draft";
    } else if(r.status!=DOLLY_SURVEY_COMPLETE || !r.relationships_checked) {
        v->result="Incomplete survey; no recovery draft";
    } else if(r.plan.flags || review.overflow) {
        v->result="Unresolved evidence; no recovery draft";
        if(r.part_matches || review.conflict[0]) {
            char notice[360];
            snprintf(notice,sizeof(notice),"%s%sSurviving PART evidence cannot be used in a draft. "
                "The full plan has conflicts or missing evidence. See the scan log.",
                review.conflict,review.conflict[0]?"\n\n":"");
            (void)dolly_amiga_role_request(v->w,"Dolly - Warning: Surviving PART",notice,"OK",NULL,NULL);
        }
    } else {
        v->result="Review surviving PART evidence";
        const DollyRdbReviewResult used=dolly_rdb_review_parts(&r,review.rows,review.count,ask_part,v);
        if(used==DOLLY_RDB_REVIEW_APPROVED) {
            v->result=r.plan.placement.flags?"Draft accepted; placement blocked":
                                             "Recovery draft accepted (read-only)";
            for(unsigned i=0;i<review.count;++i) {
                const DollyRdbPartEvidence *e=&review.rows[i].part;
                char line[LOG_COLS];
                snprintf(line,sizeof(line),"Draft uses PART LBA %lu: %.31s, MaxTransfer $%08lX, Mask $%08lX.",
                         (unsigned long)e->descriptor_lba,e->device,
                         (unsigned long)e->settings.max_transfer,(unsigned long)e->settings.mask);
                add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
            }
            if(r.plan.placement.flags)
                add_line(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Draft has no approved metadata placement.");
            else {
                char line[LOG_COLS];
                for(unsigned i=0;i<r.plan.placement.count;++i) {
                    snprintf(line,sizeof(line),"Proposed %s sector LBA %u (not written).",
                             i?"new PART":"RDSK",r.plan.placement.sector[i]);
                    add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
                }
            }
        } else v->result=used==DOLLY_RDB_REVIEW_DECLINED?"PART not used; no draft":"PART review unavailable";
    }
    free(review.rows);
}

static int disk_metadata_window(struct Window *parent,const char *path,int recovery) {
    if(!parent || !path || !*path)return 0;
    VetWindow *v=calloc(1,sizeof(*v));
    if(!v)return 0;
    struct Screen *screen=parent->WScreen;
    const ULONG parent_mask=parent->IDCMPFlags;
    BPTR f=0;
    v->recovery=recovery;
    int ok=setup(v,screen),masked=0;
    if(!ok)goto done;
    masked=ModifyIDCMP(parent,IDCMP_REFRESHWINDOW)!=0;
    if(!masked){ok=0;goto done;}
    v->path=path;v->running=1;v->result="Not analyzed";
    draw(v);
    v->source_lock=Lock((STRPTR)path,ACCESS_READ);
    if(v->source_lock) {
        BPTR image_lock=DupLock(v->source_lock);
        if(image_lock && !(f=OpenFromLock(image_lock)))UnLock(image_lock);
    }
    DollyBlockSource *source=NULL;
    uint64_t size=0;
    DollyBlockStatus status=f?dolly_amiga_image_file_size(f,&size):DOLLY_BLOCK_EIO;
    if(status==DOLLY_BLOCK_OK)
        status=dolly_block_open_backend(size,image_read,image_close,&f,&source);
    if(status==DOLLY_BLOCK_OK && v->recovery) {
        run_recovery(v,source,size);
        dolly_block_close(source);
    } else if(status==DOLLY_BLOCK_OK) {
        const DollyVetHooks hooks={v,tick,add_line};
        const DollyVetReport r=dolly_vet_image_pick(source,&hooks,pick_partition,v);
        v->bytes=r.bytes_read;
        v->reached_end=r.reached_end && r.outcome!=DOLLY_VET_INCOMPLETE;
        switch(r.outcome) {
        case DOLLY_VET_CHECKED:v->result="No issues in the checks performed";break;
        case DOLLY_VET_FINDINGS:v->result=r.reached_end?"Issues found":"Issues found; checks not completed";break;
        case DOLLY_VET_INCOMPLETE:v->result="Audit incomplete";break;
        case DOLLY_VET_STOPPED:v->result="Stopped; partial log";break;
        }
        dolly_block_close(source);
    } else {
        const char *why=!f?"Cannot open the source image for reading.":
            status==DOLLY_BLOCK_EUNSUPPORTED?"Cannot verify file size with this reader (limit: below 2 GiB).":
            status==DOLLY_BLOCK_ENOMEM?"Not enough memory to open the image reader.":
            "Cannot read the source file information.";
        add_line(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,why);
        v->result=v->recovery?"Recovery survey incomplete":"Audit incomplete";
    }
    if(f)Close(f);
    v->running=0;
    add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,v->result);
    GT_SetGadgetAttrs(v->stop,v->w,NULL,GA_Disabled,TRUE,TAG_DONE);
    GT_SetGadgetAttrs(v->save,v->w,NULL,GA_Disabled,(ULONG)(!AslBase || !v->source_lock),TAG_DONE);
    draw(v);
    while(!v->close_now) {
        WaitPort(v->w->UserPort);
        pump(v);
        if(v->changed && !v->close_now)draw(v);
    }
done:
    if(v->source_lock)UnLock(v->source_lock);
    if(v->w)CloseWindow(v->w);
    if(v->gadgets)FreeGadgets(v->gadgets);
    if(v->visual)FreeVisualInfo(v->visual);
    if(v->di)FreeScreenDrawInfo(screen,v->di);
    if(masked)(void)ModifyIDCMP(parent,parent_mask);
    free(v);
    return ok;
}

int dolly_amiga_disk_vet(struct Window *parent,const char *path) {
    return disk_metadata_window(parent,path,0);
}

int dolly_amiga_rdb_recovery(struct Window *parent,const char *path) {
    return disk_metadata_window(parent,path,1);
}
