#include "dolly_amiga_disk_vet.h"
#include "dolly_amiga_fonts.h"
#include "dolly_amiga_progress.h"
#include "dolly_amiga_diagnostic_file.h"
#include "dolly_disk_vet.h"
#include "dolly_rdb_review.h"
#include "dolly_amiga_destructive.h"
#include "dolly_surface_log.h"
#include <dos/dos.h>
#include <graphics/rastport.h>
#include <graphics/text.h>
#include <intuition/screens.h>
#include <intuition/gadgetclass.h>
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

/* Default rail and arrow dimensions of the GadTools LISTVIEW used by
 * the device picker. The font still determines the visible row count. */
enum { VET_LIST_RAIL_WIDTH=16,VET_LIST_ARROW_HEIGHT=8 };
enum { VET_STOP=601,VET_SAVE,VET_PARTITIONS=606,VET_SCAN,VET_CANCEL,VET_SCROLL,VET_HIDE, LOG_LINES=192,LOG_COLS=116 };
typedef struct VetPaint {
    const char *status;
    uint64_t sectors;
    ULONG seconds,micros,fill;
    unsigned top,count;
    int valid,running,capped;
    char caption[12];
} VetPaint;

typedef enum VetMode { VET_AUDIT, VET_RDB, VET_HISTORY } VetMode;

typedef struct VetWindow {
    struct Window *w,*parent;
    struct Gadget *gadgets,*stop,*save,*scroll;
    unsigned details_id,stop_id;
    DollyDiagnosticViewUpdate update;
    void *update_context;
    LONG saved_x,saved_y,saved_width,saved_height,count_y,count_right;
    unsigned scroll_top,scroll_total,scroll_visible;
    int detached;
    struct DrawInfo *di;
    APTR visual;
    BPTR source_lock;
    LONG x,right,y,log_y,log_bottom,log_right,controls,bar,bar_h,h,visible,pad;
    unsigned count,top,omitted,polls;
    uint64_t bytes,total_sectors;
    VetMode mode;
    unsigned history_logged;
    char history_result[80];
    DollyVetStage stage;
    int running,paused,stop_now,close_now,changed,reached_end;
    const char *path,*result;
    VetPaint paint;
    char log[LOG_LINES][LOG_COLS];
} VetWindow;

static int setup(VetWindow *,struct Screen *);
static int layout(VetWindow *);
static void close_view(VetWindow *);

static const char *const stages[]={"Source","Root","Bitmap","Directory / files","Scanning free blocks"};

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

/* JAM2 replaces glyphs and their backgrounds in the same pass.
 * Clear only the tail, after painting the text, so no frame of blank
 * text is shown before the replacement. */
static void paint_line(struct RastPort *rp,const UWORD *pen,LONG x,LONG y,
                       LONG width,const char *s) {
    if(width<=0)return;
    size_t n=strlen(s);
    LONG used=0;
    while(n && (used=TextLength(rp,(STRPTR)s,(ULONG)n))>width)--n;
    if(n) {
        SetAPen(rp,pen[TEXTPEN]);SetBPen(rp,pen[BACKGROUNDPEN]);SetDrMd(rp,JAM2);
        Move(rp,x,y+rp->TxBaseline);Text(rp,(STRPTR)s,(ULONG)n);
    } else used=0;
    SetDrMd(rp,JAM1);
    if(used<width) {
        SetAPen(rp,pen[BACKGROUNDPEN]);
        RectFill(rp,x+used,y,x+width-1,y+rp->TxHeight-1);
    }
}

static int footer_due(const VetPaint *p,ULONG now_s,ULONG now_us) {
    const ULONG delta=now_s-p->seconds;
    /* At most eight updates per second during a scan. A wall clock
     * adjustment must not stall publication of progress. */
    if(delta==0u)
        return now_us<p->micros || now_us-p->micros>=125000u;
    if(delta==1u)return 1000000u-p->micros+now_us>=125000u;
    return 1;
}

static void paint_log(VetWindow *v,struct RastPort *rp,const UWORD *pen,int full) {
    VetPaint *p=&v->paint;
    if(!full && p->top==v->top && p->count==v->count)return;
    const LONG x=v->x+v->pad,width=v->log_right-v->x-2*v->pad;
    const LONG y=v->log_y+v->pad;
    for(unsigned i=0;i<(unsigned)v->visible;++i) {
        const unsigned row=v->top+i,old_row=p->top+i;
        const char *line=row<v->count?v->log[row]:NULL;
        const char *old=old_row<p->count?v->log[old_row]:NULL;
        if(full ? line!=NULL : line!=old)
            paint_line(rp,pen,x,y+(LONG)i*v->h,width,line?line:"");
    }
    p->top=v->top;p->count=v->count;
}

static unsigned audit_total(const VetWindow *v) {
    return v->mode==VET_HISTORY?5u:4u;
}

static unsigned audit_progress(const VetWindow *v) {
    return (!v->running && !v->stop_now && v->reached_end)?audit_total(v):(unsigned)v->stage;
}

static const char *view_status(const VetWindow *v) {
    if(!v->running || (v->mode==VET_RDB))return v->paused?"Paused":v->result;
    return stages[v->stage];
}

static void draw(VetWindow *v,int refresh) {
    if(!v->w || v->detached || !v->gadgets)return;
    struct RastPort *rp=v->w->RPort;
    const UWORD *pen=v->di->dri_Pens;
    VetPaint *p=&v->paint;
    const int full=refresh || !p->valid;
    const char *status=view_status(v);
    const int status_changed=full || p->running!=v->running || p->status!=status;
    char info[300];
    if(full) {
        SetDrMd(rp,JAM1);
        SetAPen(rp,pen[BACKGROUNDPEN]);
        /* The frame and the space between lines only change on layout
         * or actual damage. Never blank the log during a scan tick. */
        RectFill(rp,v->x,v->y,v->right,v->log_y-1);
        RectFill(rp,v->x,v->log_y,v->log_right,v->log_bottom);
        RectFill(rp,v->x,v->count_y,v->count_right,v->count_y+v->h);
        SetAPen(rp,pen[SHADOWPEN]);
        Move(rp,v->x,v->log_bottom);Draw(rp,v->x,v->log_y);Draw(rp,v->log_right,v->log_y);
        SetAPen(rp,pen[SHINEPEN]);
        Draw(rp,v->log_right,v->log_bottom);Draw(rp,v->x,v->log_bottom);
        snprintf(info,sizeof(info),"Source: %s",v->path);
        paint_line(rp,pen,v->x+2,v->y,v->right-v->x-3,info);
    }
    if(status_changed) {
        snprintf(info,sizeof(info),"%s%s",v->running?"Stage: ":"Result: ",status);
        paint_line(rp,pen,v->x+2,v->y+v->h+1,v->right-v->x-3,info);
        p->running=v->running;p->status=status;
    }
    paint_log(v,rp,pen,full);
    p->valid=1;
    v->changed=0;

    const uint64_t sector_count=v->bytes/512u;
    const int capped=v->omitted!=0;
    if(!status_changed && p->sectors==sector_count && p->capped==capped)return;
    ULONG now_s,now_us;
    CurrentTime(&now_s,&now_us);
    if(!status_changed && v->running && !v->stop_now && !footer_due(p,now_s,now_us))return;
    if(full || p->sectors!=sector_count || p->capped!=capped) {
        char count[21];
        dolly_surface_log_decimal(count,sector_count);
        snprintf(info,sizeof(info),"%s: %s%s",(v->mode==VET_RDB)?"Sectors scanned":"Sectors read",
                 count,capped?"  (log capped)":"");
        paint_line(rp,pen,v->x,v->count_y,v->count_right-v->x+1,info);
        p->sectors=sector_count;p->capped=capped;
    }
    p->seconds=now_s;p->micros=now_us;
    ULONG filled=0;
    char progress[12];
    /* Disk Vet tracks completed audit stages, not the fraction of all
     * sectors. RDB Recovery keeps its sector percentage. */
    const ULONG span=(ULONG)dolly_amiga_progress_span(v->x,v->right);
    const char *caption;
    if((v->mode==VET_RDB)) {
        uint64_t sectors=v->bytes/512u,total=v->total_sectors;
        if(sectors>total)sectors=total;
        /* Both products must fit even for the widest representable image. */
        while(span>100u && total>UINT64_MAX/span){total>>=1;sectors>>=1;}
        filled=total?(ULONG)(sectors*span/total):0;
        snprintf(progress,sizeof(progress),"%lu%%",
                 (unsigned long)(total?sectors*100u/total:0));
        caption=progress;
    } else {
        const unsigned stage=audit_progress(v);
        const unsigned total=audit_total(v);
        filled=span*stage/total;
        snprintf(progress,sizeof(progress),"%u/%u",stage,total);
        caption=progress;
    }
    if(!v->running && !v->stop_now && v->reached_end)filled=span;
    if(v->stop_now)caption="Stop";
    if(full || p->fill!=filled || strcmp(p->caption,caption)!=0) {
        dolly_amiga_draw_progress(rp,v->visual,pen,v->x,v->bar,v->right,v->bar_h,
                                  filled,caption,1);
        p->fill=filled;
        snprintf(p->caption,sizeof(p->caption),"%s",caption);
    }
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
        ASLFR_TitleText,(ULONG)((v->mode==VET_RDB)?"Save RDB Recovery log":"Save Disk Vet log"),
        ASLFR_InitialFile,(ULONG)((v->mode==VET_RDB)?"dolly-rdb-recovery.txt":"dolly-disk-vet.txt"),TAG_DONE);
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
    ok=write_line(fh,(v->mode==VET_RDB)?"Dolly RDB Recovery (read-only draft)":
                  v->mode==VET_HISTORY?"Dolly Disk Vet (read-only file history)":
                  "Dolly Disk Vet (read-only metadata audit)") && write_line(fh,summary);
    snprintf(summary,sizeof(summary),"Result: %s; %s: %s",v->result,
             (v->mode==VET_RDB)?"sectors scanned":"sectors read",count);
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

static void notify_parent(VetWindow *v,int refresh) {
    if(v->update)v->update(v->update_context,v->w?DOLLY_DIAGNOSTIC_VIEW_VISIBLE:
        DOLLY_DIAGNOSTIC_VIEW_HIDDEN,(v->mode==VET_RDB)?v->bytes/512u:audit_progress(v),
        (v->mode==VET_RDB)?v->total_sectors:audit_total(v),view_status(v),v->running,refresh);
}

static void sync_scroll(VetWindow *v) {
    if(!v->w || v->detached || !v->scroll)return;
    const unsigned visible=(unsigned)v->visible;
    const unsigned total=v->count>visible?v->count:visible;
    if(v->scroll_top==v->top && v->scroll_total==total && v->scroll_visible==visible)return;
    GT_SetGadgetAttrs(v->scroll,v->w,NULL,GTSC_Top,(ULONG)v->top,
                     GTSC_Total,(ULONG)total,GTSC_Visible,(ULONG)visible,TAG_DONE);
    v->scroll_top=v->top;
    v->scroll_total=total;
    v->scroll_visible=visible;
}

static void pump_parent(VetWindow *v) {
    struct IntuiMessage *m;
    int details=0;
    while((m=GT_GetIMsg(v->parent->UserPort))!=NULL) {
        const ULONG cls=m->Class;
        const UWORD id=cls==IDCMP_GADGETUP && m->IAddress?
            ((struct Gadget *)m->IAddress)->GadgetID:0;
        if(cls==IDCMP_REFRESHWINDOW) {
            GT_BeginRefresh(v->parent);
            notify_parent(v,1);
            GT_EndRefresh(v->parent,TRUE);
        }
        GT_ReplyIMsg(m);
        if(id==v->details_id)details=1;
        if(id==v->stop_id && v->running){v->stop_now=1;v->paused=0;}
    }
    if(details && !v->w && !v->close_now) {
        if(setup(v,v->parent->WScreen))draw(v,0);
        else close_view(v); /* Details stays enabled so the user can retry. */
    }
}

static void pump(VetWindow *v) {
    struct IntuiMessage *m;
    int resize=0;
    while(v->w && (m=GT_GetIMsg(v->w->UserPort))!=NULL) {
        const ULONG cls=m->Class;
        const UWORD id=(cls==IDCMP_GADGETUP || cls==IDCMP_GADGETDOWN) && m->IAddress?
                      ((struct Gadget *)m->IAddress)->GadgetID:
                      cls==IDCMP_MOUSEMOVE && v->scroll && m->IAddress==v->scroll?VET_SCROLL:0;
        const UWORD code=m->Code;
        if(cls==IDCMP_SIZEVERIFY && v->gadgets && !v->detached) {
            RemoveGList(v->w,v->gadgets,-1);
            v->detached=1;
        }
        if(cls==IDCMP_NEWSIZE)resize=1;
        if(cls==IDCMP_REFRESHWINDOW) {
            GT_BeginRefresh(v->w);
            if(!resize)draw(v,1);
            GT_EndRefresh(v->w,TRUE);
        }
        GT_ReplyIMsg(m);
        if(cls==IDCMP_CLOSEWINDOW) {
            if(v->running){close_view(v);break;}
            v->close_now=1;
        } else if(cls==IDCMP_GADGETUP && id==VET_HIDE) {
            close_view(v);
            break;
        } else if(cls==IDCMP_GADGETUP && id==VET_STOP && v->running) {
            if((v->mode==VET_RDB)){v->paused=!v->paused;resize=1;}
            else v->stop_now=1;
        } else if(cls==IDCMP_GADGETUP && id==VET_SAVE && !v->running)save_log(v);
        else if(!resize && id==VET_SCROLL && !v->detached) {
            const unsigned last=last_top(v);
            v->top=code>last?last:code;
            v->scroll_top=v->top;
            v->changed=1;
        }
        if(v->close_now || (v->stop_now && v->running))break;
    }
    if(v->w && resize && !v->close_now) {
        if(!layout(v)) {
            if((v->mode!=VET_RDB)){v->stop_now=1;v->close_now=1;}
            close_view(v);
        } else v->changed=1;
    }
    pump_parent(v);
    sync_scroll(v);
    notify_parent(v,0);
}

static ULONG view_signals(VetWindow *v) {
    ULONG mask=1UL<<v->parent->UserPort->mp_SigBit;
    if(v->w)mask|=1UL<<v->w->UserPort->mp_SigBit;
    return mask;
}

static void wait_if_paused(VetWindow *v) {
    while(v->paused && !v->stop_now) {
        draw(v,0);
        Wait(view_signals(v));
        pump(v);
    }
}

static int tick(void *ctx,DollyVetStage stage,uint64_t bytes) {
    VetWindow *v=ctx;
    const int phase=stage!=v->stage;
    v->stage=stage;v->bytes=bytes;
    if(phase || (++v->polls&31u)==0u || v->polls==1u) {
        pump(v);
        if(!v->stop_now)draw(v,0);
        if(phase)WaitTOF();
    }
    return !v->stop_now;
}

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
    APTR visual=NULL;
    struct NewGadget ng={0};
    struct List rows;
    VetPartitionRow *items=calloc(count,sizeof(*items));
    int result=-2,selected=-1,done=0;
    pump(v);
    if(v->stop_now){result=-1;goto out;}
    if(!items)goto out;
    draw(v,0);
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
    struct Screen *screen=v->parent->WScreen;
    /* The log can be hidden while this modal picker remains open. */
    visual=GetVisualInfo(screen,TAG_DONE);
    if(!visual)goto out;
    w=OpenWindowTags(NULL,WA_PubScreen,(ULONG)screen,
        WA_Title,(ULONG)"Select OFS/FFS partition",WA_Width,520UL,WA_Height,156UL,
        WA_Left,36UL,WA_Top,(ULONG)screen->BarHeight+18UL,
        WA_CloseGadget,TRUE,WA_DragBar,TRUE,WA_SmartRefresh,TRUE,WA_Activate,TRUE,
        WA_IDCMP,LISTVIEWIDCMP|BUTTONIDCMP|IDCMP_CLOSEWINDOW|IDCMP_REFRESHWINDOW,TAG_DONE);
    if(!w)goto out;
    last=CreateContext(&gadgets);
    if(!last)goto out;
    ng.ng_VisualInfo=visual;ng.ng_TextAttr=dolly_amiga_text_attr(0);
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
        Wait((1UL<<w->UserPort->mp_SigBit)|view_signals(v));
        pump(v);
        if(v->stop_now){result=-1;break;}
        if(v->changed)draw(v,0);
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
    if(visual)FreeVisualInfo(visual);
    free(items);
    if(result==-1)v->stop_now=1;
    if(result==-2)add_line(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Cannot open the partition picker.");
    return result;
}

static void close_view(VetWindow *v) {
    if(v->w) {
        v->saved_x=v->w->LeftEdge;v->saved_y=v->w->TopEdge;
        v->saved_width=v->w->Width;v->saved_height=v->w->Height;
        CloseWindow(v->w);
        v->w=NULL;
    }
    if(v->gadgets)FreeGadgets(v->gadgets);
    if(v->visual)FreeVisualInfo(v->visual);
    if(v->di)FreeScreenDrawInfo(v->parent->WScreen,v->di);
    v->gadgets=v->stop=v->save=v->scroll=NULL;
    v->visual=NULL;v->di=NULL;v->detached=0;
}

static int layout(VetWindow *v) {
    struct NewGadget ng={0};
    struct Gadget *last;
    const int following=v->top==last_top(v);
    dolly_amiga_window_font(v->w,1);
    v->h=v->w->RPort->TxHeight;
    if(v->h>15L || v->h<6L) {
        dolly_amiga_window_font(v->w,0);
        v->h=v->w->RPort->TxHeight;
        ng.ng_TextAttr=dolly_amiga_text_attr(0);
    } else ng.ng_TextAttr=dolly_amiga_text_attr(1);
    v->pad=(v->h+1)/2;
    if(v->pad<3)v->pad=3;
    const LONG pad_x=v->di->dri_Resolution.X==v->di->dri_Resolution.Y?2:4;
    v->x=v->w->BorderLeft+pad_x;
    v->right=v->w->Width-v->w->BorderRight-pad_x-1;
    v->y=v->w->BorderTop+v->pad;
    v->log_y=v->y+v->h*2+v->pad;
    v->bar_h=v->h+2*v->pad+2;
    const DollyAmigaProgressFooter footer=dolly_amiga_progress_footer(v->w->RPort,
        v->right,v->w->Height-v->w->BorderBottom-3,v->bar_h,0);
    v->controls=footer.controls_y;v->bar=footer.bar_y;
    v->count_y=v->controls+(footer.controls_h-v->h)/2;
    v->count_right=footer.action_x-v->pad;
    v->log_bottom=v->bar-v->pad-1;
    v->log_right=v->right-VET_LIST_RAIL_WIDTH-1;
    v->visible=(v->log_bottom-v->log_y-2*v->pad)/v->h;
    if(v->visible<2)return 0;

    struct Screen *s=v->w->WScreen;
    const LONG min_height=v->w->Height-(v->log_bottom-v->log_y)+2*v->h+2*v->pad;
    struct RastPort *rp=v->w->RPort;
    LONG digit_width=0;
    for(char d='0';d<='9';++d) {
        const LONG measured=TextLength(rp,&d,1);
        if(measured>digit_width)digit_width=measured;
    }
    const char *label=(v->mode==VET_RDB)?"Sectors scanned: ":"Sectors read: ";
    LONG digits=(v->mode==VET_RDB)?7:9;
    if((v->mode==VET_RDB))
        for(uint64_t n=v->total_sectors;n>=UINT64_C(10000000);n/=10)++digits;
    const LONG counter=TextLength(rp,(STRPTR)label,(ULONG)strlen(label))+digits*digit_width;
    const LONG min_width=v->w->Width-footer.action_x+v->x+counter+v->pad;
    const LONG max_h=(LONG)s->Height-((LONG)s->BarHeight+2);
    if(min_height>max_h || min_width>s->Width ||
       !WindowLimits(v->w,min_width>440?min_width:440,
                     min_height>165?min_height:165,s->Width,max_h))
        return 0;
    if(following || v->top>last_top(v))v->top=last_top(v);
    if(v->gadgets) {
        if(!v->detached)RemoveGList(v->w,v->gadgets,-1);
        FreeGadgets(v->gadgets);
        v->gadgets=NULL;
    }
    v->detached=1;
    v->stop=v->save=v->scroll=NULL;
    ng.ng_VisualInfo=v->visual;
    last=CreateContext(&v->gadgets);
    if(!last)return 0;
    last=button(last,&ng,footer.action_x,v->controls,footer.action_w,footer.controls_h,VET_STOP,(v->mode==VET_RDB)?(v->paused?"Resume":"Pause"):"Stop",!v->running);
    if(!last)return 0;
    v->stop=last;
    last=button(last,&ng,footer.log_x,v->controls,footer.action_w,footer.controls_h,VET_SAVE,"Save log...",
                 v->running || !AslBase || !v->source_lock);
    if(!last)return 0;
    v->save=last;
    last=button(last,&ng,footer.hide_x,v->controls,footer.hide_w,footer.controls_h,VET_HIDE,"Hide",0);
    if(!last)return 0;
    ng.ng_LeftEdge=(WORD)(v->log_right+2);
    ng.ng_TopEdge=(WORD)v->log_y;
    ng.ng_Width=(WORD)(v->right-v->log_right-1);
    ng.ng_Height=(WORD)(v->log_bottom-v->log_y+1);
    ng.ng_GadgetID=VET_SCROLL;
    ng.ng_GadgetText=NULL;
    v->scroll_visible=(unsigned)v->visible;
    v->scroll_total=v->count>v->scroll_visible?v->count:v->scroll_visible;
    v->scroll_top=v->top;
    v->scroll=CreateGadget(SCROLLER_KIND,last,&ng,PGA_Freedom,LORIENT_VERT,
                           GA_Immediate,TRUE,GA_RelVerify,TRUE,GTSC_Arrows,(ULONG)VET_LIST_ARROW_HEIGHT,
                           GTSC_Total,(ULONG)v->scroll_total,GTSC_Top,(ULONG)v->top,
                           GTSC_Visible,(ULONG)v->scroll_visible,TAG_DONE);
    if(!v->scroll)return 0;

    SetDrMd(rp,JAM1);
    SetAPen(rp,v->di->dri_Pens[BACKGROUNDPEN]);
    RectFill(rp,v->w->BorderLeft,v->w->BorderTop,
             v->w->Width-v->w->BorderRight-1,v->w->Height-v->w->BorderBottom-1);
    AddGList(v->w,v->gadgets,(ULONG)-1,-1,NULL);
    v->detached=0;
    v->paint.valid=0;
    RefreshGList(v->gadgets,v->w,NULL,-1);
    GT_RefreshWindow(v->w,NULL);
    return 1;
}

static int setup(VetWindow *v,struct Screen *screen) {
    const LONG top=(LONG)screen->BarHeight+2;
    const LONG usable=(LONG)screen->Height-top;
    LONG width=v->saved_width?v->saved_width:600;
    LONG height=v->saved_height?v->saved_height:220;
    LONG left=v->saved_width?v->saved_x:8;
    LONG y=v->saved_height?v->saved_y:top;
    if(width>screen->Width)width=screen->Width;
    if(height>usable)height=usable;
    if(left<0 || left+width>screen->Width)left=screen->Width-width;
    if(y<top || y+height>screen->Height)y=top;
    if(width<440 || height<165)return 0;
    v->di=GetScreenDrawInfo(screen);v->visual=GetVisualInfo(screen,TAG_DONE);
    if(!v->di || !v->visual)return 0;
    const ULONG idcmp=IDCMP_GADGETUP|IDCMP_CLOSEWINDOW|IDCMP_REFRESHWINDOW|
        SCROLLERIDCMP|IDCMP_SIZEVERIFY|IDCMP_NEWSIZE;
    v->w=OpenWindowTags(NULL,WA_PubScreen,(ULONG)screen,
        WA_Title,(ULONG)((v->mode==VET_RDB)?"Dolly - RDB Recovery":
                        v->mode==VET_HISTORY?"Dolly - Disk Vet File History":"Dolly - Disk Vet"),
        WA_Width,(ULONG)width,WA_Height,(ULONG)height,WA_Left,(ULONG)left,WA_Top,(ULONG)y,
        WA_CloseGadget,TRUE,WA_DragBar,TRUE,WA_DepthGadget,TRUE,
        WA_SizeGadget,TRUE,WA_SizeBBottom,TRUE,
        WA_MinWidth,440UL,WA_MinHeight,165UL,
        WA_MaxWidth,(ULONG)screen->Width,WA_MaxHeight,(ULONG)usable,
        WA_SmartRefresh,TRUE,WA_Activate,TRUE,WA_IDCMP,idcmp,TAG_DONE);
    return v->w && layout(v);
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
        wait_if_paused(v);
        if(!v->stop_now)draw(v,0);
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
    wait_if_paused(v);
    if(v->stop_now)return 0;
    draw(v,0);
    const int choice=dolly_amiga_role_request(v->w?v->w:v->parent,"Dolly - Warning: Surviving PART",body,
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
    if(size%512u) {
        add_line(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,
                 "Image ends inside a sector; check truncation.");
        v->result="Incomplete survey; no recovery draft";
        return;
    }
    v->total_sectors=size/512u;
    if(v->total_sectors>=UINT64_C(10000000) && !layout(v)) {
        v->result="Cannot fit the sector counter on this screen";
        return;
    }
    RecoveryReview review={.view=v};
    review.rows=calloc(DOLLY_RDB_PLACEMENT_MAX_SECTORS,sizeof(*review.rows));
    if(!review.rows){v->result="Not enough memory to review PART evidence";return;}
    v->result="Scanning sectors for filesystem metadata";
    const DollyRdbSurveyHooks hooks={&review,survey_tick,log_recovery_candidate};
    const DollyRdbSurveyReport r=dolly_rdb_survey(source,0,v->total_sectors,&hooks);
    v->bytes=r.sectors_scanned*512u;
    v->reached_end=r.relationships_checked;
    pump(v);
    wait_if_paused(v);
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
            (void)dolly_amiga_role_request(v->w?v->w:v->parent,"Dolly - Warning: Surviving PART",notice,"OK",NULL,NULL);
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

static void history_candidate(void *ctx,const DollyVetHistoryCandidate *c) {
    VetWindow *v=ctx;
    char line[LOG_COLS];
    /* Keep candidate rows together and reserve room for the final summary. */
    if(v->count>LOG_LINES-5u)return;
    ++v->history_logged;
    snprintf(line,sizeof(line),"File lead: \"%s\" (%lu bytes)",c->name,(unsigned long)c->size);
    add_line(v,DOLLY_VET_INFO,c->header,line);
    snprintf(line,sizeof(line),"  Current: %lu metadata, %lu live data, %lu other allocated",
             (unsigned long)c->current_metadata,(unsigned long)c->current_data,
             (unsigned long)c->allocated_unattributed);
    add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
    snprintf(line,sizeof(line),"  Free: %lu OFS match, %lu unverified",
             (unsigned long)c->ofs_verified,(unsigned long)(c->free_blocks-c->ofs_verified));
    add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
}

static void run_history(VetWindow *v,DollyBlockSource *source) {
    const DollyVetHooks hooks={v,tick,add_line};
    add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,"Read-only: unlinked file headers, not proof of a quick format.");
    add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,"OFS matches confirm structure only; original contents are not verified.");
    const DollyVetHistoryReport r=dolly_vet_history_image_pick(source,&hooks,pick_partition,v,
                                                             history_candidate,v);
    v->reached_end=r.complete;
    const char *outcome=r.stopped?"Stopped":r.complete?"Complete":"Incomplete";
    snprintf(v->history_result,sizeof(v->history_result),"%s: %lu file leads",outcome,(unsigned long)r.candidates);
    v->result=v->history_result;
    if(r.candidates>v->history_logged) {
        char line[LOG_COLS];
        snprintf(line,sizeof(line),"Details omitted for %lu file leads.",
                 (unsigned long)(r.candidates-v->history_logged));
        add_line(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,line);
    }
}

static int disk_metadata_window(struct Window *parent,const char *path,VetMode mode,
                                unsigned details_id,unsigned stop_id,DollyDiagnosticViewUpdate update,void *context) {
    if(!parent || !path || !*path)return 0;
    VetWindow *v=calloc(1,sizeof(*v));
    if(!v)return 0;
    struct Screen *screen=parent->WScreen;
    const ULONG parent_mask=parent->IDCMPFlags;
    BPTR f=0;
    v->mode=mode;v->parent=parent;
    v->details_id=details_id;v->stop_id=stop_id;v->update=update;v->update_context=context;
    v->path=path;v->running=1;v->result="Not analyzed";
    int ok=setup(v,screen),masked=0;
    if(!ok)goto done;
    masked=ModifyIDCMP(parent,IDCMP_REFRESHWINDOW|IDCMP_GADGETUP)!=0;
    if(!masked){ok=0;goto done;}
    notify_parent(v,0);
    draw(v,0);
    v->source_lock=Lock((STRPTR)path,ACCESS_READ);
    if(v->source_lock) {
        BPTR image_lock=DupLock(v->source_lock);
        if(image_lock && !(f=OpenFromLock(image_lock)))UnLock(image_lock);
    }
    DollyBlockSource *source=NULL;
    uint64_t size=0;
    DollyAmigaDiagnosticFile reader={0};
    DollyBlockStatus status=f?dolly_amiga_diagnostic_open(&reader,f,&source,&size):DOLLY_BLOCK_EIO;
    if(status==DOLLY_BLOCK_OK && (v->mode==VET_RDB)) {
        run_recovery(v,source,size);
        dolly_block_close(source);
    } else if(status==DOLLY_BLOCK_OK && mode==VET_HISTORY) {
        run_history(v,source);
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
            status==DOLLY_BLOCK_EUNSUPPORTED?"File handler cannot verify this image size (64-bit file access unavailable).":
            status==DOLLY_BLOCK_ENOMEM?"Not enough memory to open the image reader.":
            "Cannot read the source file information.";
        add_line(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,why);
        v->result=(v->mode==VET_RDB)?"Recovery survey incomplete":
                  mode==VET_HISTORY?"File history incomplete":"Audit incomplete";
    }
    dolly_amiga_diagnostic_dispose(&reader);
    if(f)Close(f);
    v->running=0;v->paused=0;
    add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,v->result);
    if(v->w && !v->detached) {
        GT_SetGadgetAttrs(v->stop,v->w,NULL,GA_Disabled,TRUE,TAG_DONE);
        GT_SetGadgetAttrs(v->save,v->w,NULL,GA_Disabled,(ULONG)(!AslBase || !v->source_lock),TAG_DONE);
    }
    sync_scroll(v);
    draw(v,0);
    notify_parent(v,0);
    while(!v->close_now) {
        ULONG mask=view_signals(v);
        if(!mask)break;
        Wait(mask);
        pump(v);
        if(v->changed && !v->close_now)draw(v,0);
    }
done:
    if(v->source_lock)UnLock(v->source_lock);
    close_view(v);
    if(masked)(void)ModifyIDCMP(parent,parent_mask);
    if(update && masked)update(context,DOLLY_DIAGNOSTIC_VIEW_CLOSED,0,0,NULL,0,0);
    free(v);
    return ok;
}

int dolly_amiga_disk_vet(struct Window *parent,const char *path,unsigned details_id,unsigned stop_id,
                        DollyDiagnosticViewUpdate update,void *context) {
    return disk_metadata_window(parent,path,VET_AUDIT,details_id,stop_id,update,context);
}

int dolly_amiga_disk_vet_history(struct Window *parent,const char *path,unsigned details_id,unsigned stop_id,
                                DollyDiagnosticViewUpdate update,void *context) {
    return disk_metadata_window(parent,path,VET_HISTORY,details_id,stop_id,update,context);
}

int dolly_amiga_rdb_recovery(struct Window *parent,const char *path,unsigned details_id,unsigned stop_id,
                            DollyDiagnosticViewUpdate update,void *context) {
    return disk_metadata_window(parent,path,VET_RDB,details_id,stop_id,update,context);
}
