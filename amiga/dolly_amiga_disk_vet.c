#include "dolly_amiga_frame.h"
#include "dolly_amiga_disk_vet.h"
#include "dolly_amiga_fonts.h"
#include "dolly_amiga_progress.h"
#include "dolly_amiga_diagnostic_file.h"
#include "dolly_disk_vet.h"
#include "dolly_rdb_review.h"
#include "dolly_rdb_rebuild.h"
#include "dolly_checksum.h"
#include "dolly_amiga_endpoint_picker.h"
#include "dolly_amiga_destructive.h"
#include "dolly_amiga_requester.h"
#include "dolly_amiga_dialog_style.h"
#include "dolly_surface_log.h"
#include <dos/dos.h>
#include <dos/dosextens.h>
#include <graphics/rastport.h>
#include <graphics/gfxmacros.h>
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
enum { VET_STOP=601,VET_SAVE,VET_PARTITIONS=606,VET_SCAN,VET_CANCEL,VET_SCROLL,VET_HIDE,VET_FOUND,VET_UNDELETE,VET_SELECTED,VET_ABORT, LOG_LINES=192,LOG_COLS=116 };
typedef struct VetPaint {
    const char *status;
    uint64_t sectors;
    ULONG seconds,micros,fill;
    unsigned top,count;
    int valid,running,capped;
    char caption[12];
} VetPaint;

typedef enum VetMode { VET_AUDIT, VET_RDB, VET_HISTORY } VetMode;

typedef struct VetPickRow {
    struct Node node;
    const DollyVetUndeleteRow *item;
    unsigned picked;
} VetPickRow;

typedef struct VetWindow {
    struct Window *w,*parent;
    struct Gadget *gadgets,*stop,*save,*scroll,*recover,*pick_list[2];
    unsigned details_id,stop_id;
    DollyDiagnosticViewUpdate update;
    void *update_context;
    LONG saved_x,saved_y,saved_width,saved_height,count_y,count_right;
    unsigned scroll_top,scroll_total,scroll_visible;
    int detached;
    struct DrawInfo *di;
    APTR visual;
    BPTR source_lock,target_lock,recovery_file;
    DollyScannedRdbDisk *recovery_disk;
    DollyBlockSource *recovery_disk_reader;
    LONG x,right,y,log_y,log_bottom,log_right,controls,bar,bar_h,h,log_row,visible,pad;
    unsigned count,top,omitted,polls;
    uint64_t bytes,total_sectors;
    VetMode mode;
    unsigned history_logged,tree_missing;
    DollyVetUndeleteTree *tree;
    int tree_visible,export_requested,export_mode;
    VetPickRow *files,*last_clicked;
    unsigned file_count,last_list;
    ULONG click_seconds,click_micros;
    struct List pick_rows[2];
    uint64_t selected_bytes;
    unsigned selected,processed,recovered;
    DollyVetLayout history_layout;
    char target_path[256],recovery_name[256];
    char history_result[80];
    DollyVetStage stage;
    DollyRdbRebuild draft;
    uint32_t recovery_fingerprint;
    int rdb_action;
    int running,paused,stop_now,close_now,changed,reached_end;
    const char *path,*result;
    VetPaint paint;
    char log[LOG_LINES][LOG_COLS];
} VetWindow;

static int setup(VetWindow *,struct Screen *);
static LONG footer_counter_width(const VetWindow *v,struct RastPort *rp,int selecting) {
    LONG digit_width=0;
    for(char d='0';d<='9';++d) {
        const LONG measured=TextLength(rp,&d,1);
        if(measured>digit_width)digit_width=measured;
    }
    const char *label=selecting?"Selected files: 128 (999.9 MiB)":v->export_mode?"Files: ":
                      (v->mode==VET_RDB)?"Sectors scanned: ":"Sectors read: ";
    LONG digits=selecting?0:v->export_mode?7:(v->mode==VET_RDB)?7:9;
    if((v->mode==VET_RDB))
        for(uint64_t n=v->total_sectors;n>=UINT64_C(10000000);n/=10)++digits;
    return TextLength(rp,(STRPTR)label,(ULONG)strlen(label))+digits*digit_width;
}

static int layout(VetWindow *);
static void close_view(VetWindow *);
static void run_undelete_export(VetWindow *);
static void run_rdb_action(VetWindow *);

static const char *const stages[]={"Source","Root","Bitmap","Directory / files","Scanning free blocks"};

static unsigned tree_lines(const VetWindow *v) {
    return v->tree_visible?dolly_vet_undelete_tree_rows(v->tree)+2u:0u;
}

static unsigned view_count(const VetWindow *v) {
    return tree_lines(v)+v->count;
}

static const char *view_line(const VetWindow *v,unsigned row,char buf[LOG_COLS]) {
    const unsigned lines=tree_lines(v);
    if(row>=lines)return v->log[row-lines];
    if(!row)return "Undelete results (inferred paths; nothing written)";
    if(row==lines-1u)return "--- Scan log ---";
    const DollyVetUndeleteRow *r=dolly_vet_undelete_tree_row(v->tree,row-1u);
    if(r->kind==DOLLY_VET_UNDELETE_FILE) {
        snprintf(buf,LOG_COLS,"%*s%s (%lu bytes; block %lu)",(int)(2u*r->depth),"",
                 r->name,(unsigned long)r->size,(unsigned long)r->block);
    }
    else
        snprintf(buf,LOG_COLS,"%*s%s/%s",(int)(2u*r->depth),"",r->name,
                 r->kind==DOLLY_VET_UNDELETE_UNKNOWN?" [unknown]":"");
    return buf;
}

static unsigned last_top(const VetWindow *v) {
    const unsigned count=view_count(v);
    return count>(unsigned)v->visible ? count-(unsigned)v->visible : 0u;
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
    const unsigned count=view_count(v);
    if(!full && p->top==v->top && p->count==count)return;
    const LONG x=v->x+v->pad,width=v->log_right-v->x-2*v->pad;
    const LONG y=v->log_y+v->pad;
    dolly_amiga_window_font(v->w,1);
    for(unsigned i=0;i<(unsigned)v->visible;++i) {
        const unsigned row=v->top+i,old_row=p->top+i;
        const int present=row<count,was_present=old_row<p->count;
        if(full ? present : present!=was_present || (present && row!=old_row)) {
            char buf[LOG_COLS];
            paint_line(rp,pen,x,y+(LONG)i*v->log_row,width,present?view_line(v,row,buf):"");
        }
    }
    dolly_amiga_window_font(v->w,0);
    p->top=v->top;p->count=count;
}

static unsigned audit_total(const VetWindow *v) {
    return v->mode==VET_HISTORY?5u:4u;
}

static unsigned audit_progress(const VetWindow *v) {
    return (!v->running && !v->stop_now && v->reached_end)?audit_total(v):(unsigned)v->stage;
}

static const char *view_status(const VetWindow *v) {
    if(!v->running || (v->mode==VET_RDB))return v->paused?"Paused":v->result;
    if(v->export_mode)return v->stage==DOLLY_VET_HISTORY?"Recovering files":"Rechecking source";
    return stages[v->stage];
}

static int selecting_files(const VetWindow *v) {
    return v->files && !v->running && !v->export_mode;
}

static void selected_label(char *buf,size_t cap,unsigned n,uint64_t bytes) {
    const uint64_t unit=bytes>=UINT64_C(1073741824)?UINT64_C(1073741824):
                        bytes>=UINT64_C(1048576)?UINT64_C(1048576):1000u;
    const char *name=unit==1000u?"kB":unit==UINT64_C(1048576)?"MiB":"GiB";
    const uint64_t tenths=(bytes/unit)*10u+((bytes%unit)*10u+unit/2u)/unit;
    char whole[21];
    dolly_surface_log_decimal(whole,tenths/10u);
    snprintf(buf,cap,"Selected files: %u (%s.%u %s)",n,whole,(unsigned)(tenths%10u),name);
}

static void draw_selection(VetWindow *v,int full) {
    VetPaint *p=&v->paint;
    struct RastPort *rp=v->w->RPort;
    const UWORD *pen=v->di->dri_Pens;
    char line[270];
    if(full) {
        snprintf(line,sizeof(line),"Source: %s",v->path);
        paint_line(rp,pen,v->x+2,v->y,v->right-v->x-3,line);
        paint_line(rp,pen,v->x+2,v->y+v->h+1,v->right-v->x-3,
                   "Double-click to move files. [-] Not recoverable.");
        dolly_amiga_draw_progress(rp,v->visual,pen,v->x,v->bar,v->right,v->bar_h,0,"0%",1,1);
    }
    if(full || p->sectors!=v->selected) {
        selected_label(line,sizeof(line),v->selected,v->selected_bytes);
        paint_line(rp,pen,v->x,v->count_y,v->count_right-v->x+1,line);
        p->sectors=v->selected;
    }
    p->valid=1;v->changed=0;
}

static void draw(VetWindow *v,int refresh) {
    if(!v->w || v->detached || !v->gadgets)return;
    struct RastPort *rp=v->w->RPort;
    const UWORD *pen=v->di->dri_Pens;
    VetPaint *p=&v->paint;
    const int full=refresh || !p->valid;
    if(selecting_files(v)){draw_selection(v,full);return;}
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

    const uint64_t sector_count=v->export_mode?v->processed:v->bytes/512u;
    const int capped=v->omitted!=0;
    if(!status_changed && p->sectors==sector_count && p->capped==capped)return;
    ULONG now_s,now_us;
    CurrentTime(&now_s,&now_us);
    if(!status_changed && v->running && !v->stop_now && !footer_due(p,now_s,now_us))return;
    if(full || p->sectors!=sector_count || p->capped!=capped) {
        char count[21];
        dolly_surface_log_decimal(count,sector_count);
        if(v->export_mode)snprintf(info,sizeof(info),"Files: %u/%u",v->processed,v->selected);
        else snprintf(info,sizeof(info),"%s: %s%s",(v->mode==VET_RDB)?"Sectors scanned":"Sectors read",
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
    if(v->export_mode) {
        filled=v->selected?span*v->processed/v->selected:0u;
        snprintf(progress,sizeof(progress),"%u%%",v->selected?v->processed*100u/v->selected:0u);
        caption=progress;
    } else if((v->mode==VET_RDB)) {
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
                                  filled,caption,1,0);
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
        ASLFR_TitleText,(ULONG)((v->mode==VET_RDB)?"Save RDB Recovery log":
                        v->mode==VET_HISTORY?"Save Undelete log":"Save Disk Vet log"),
        ASLFR_InitialFile,(ULONG)((v->mode==VET_RDB)?"dolly-rdb-recovery.txt":
                          v->mode==VET_HISTORY?"dolly-undelete.txt":"dolly-disk-vet.txt"),TAG_DONE);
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
                  v->mode==VET_HISTORY?"Dolly Undelete (read-only)":
                  "Dolly Disk Vet (read-only metadata audit)") && write_line(fh,summary);
    snprintf(summary,sizeof(summary),"Result: %s; %s: %s",v->result,
             (v->mode==VET_RDB)?"sectors scanned":"sectors read",count);
    ok=ok && write_line(fh,summary);
    for(unsigned i=0;ok && i<view_count(v);++i) {
        char buf[LOG_COLS];
        ok=write_line(fh,view_line(v,i,buf));
    }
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
        DOLLY_DIAGNOSTIC_VIEW_HIDDEN,v->export_mode?v->processed:selecting_files(v)?0u:(v->mode==VET_RDB)?v->bytes/512u:audit_progress(v),
        v->export_mode?v->selected:(v->mode==VET_RDB)?v->total_sectors:audit_total(v),view_status(v),v->running,refresh);
}

static void sync_scroll(VetWindow *v) {
    if(!v->w || v->detached || !v->scroll)return;
    const unsigned visible=(unsigned)v->visible;
    const unsigned count=view_count(v),total=count>visible?count:visible;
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
    while((m=dolly_amiga_frame_message(v->parent->UserPort))!=NULL) {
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

static int choose_target(VetWindow *v) {
    if(!v->w || !AslBase || !v->source_lock)return 0;
    struct FileRequester *f=AllocAslRequestTags(ASL_FileRequest,TAG_DONE);
    if(!f)return 0;
    int accepted=0;
    /* V37 ASL exposes directory-only and save mode as legacy flags. */
    const int legacy_asl=AslBase->lib_Version<38;
    const int ok=AslRequestTags(f,ASLFR_Window,(ULONG)v->w,
        ASLFR_TitleText,(ULONG)"Select Undelete target directory",ASLFR_PositiveText,(ULONG)"Use",
        ASLFR_InitialDrawer,(ULONG)(v->target_lock?v->target_path:"RAM:"),
        legacy_asl?ASL_FuncFlags:TAG_IGNORE,(ULONG)FILF_SAVE,
        legacy_asl?ASL_ExtFlags1:TAG_IGNORE,(ULONG)FIL1F_NOFILES,
        legacy_asl?TAG_IGNORE:ASLFR_DrawersOnly,TRUE,
        legacy_asl?TAG_IGNORE:ASLFR_DoSaveMode,TRUE,TAG_DONE);
    if(ok) {
        char path[sizeof(v->target_path)];
        BPTR lock=f->fr_Drawer && *f->fr_Drawer?Lock(f->fr_Drawer,ACCESS_READ):0;
        /* Examine() requires a longword-aligned FileInfoBlock. */
        const int separate=lock && SameLock(v->source_lock,lock)==LOCK_DIFFERENT;
        struct FileInfoBlock *fib=separate?AllocDosObject(DOS_FIB,NULL):NULL;
        const int valid=fib && Examine(lock,fib) && fib->fib_DirEntryType>0 &&
                        NameFromLock(lock,path,sizeof(path));
        if(fib)FreeDosObject(DOS_FIB,fib);
        if(!valid) {
            dolly_amiga_easy_request(v->w,"Dolly - Undelete target","Choose an existing directory on a different volume.",
                                     "OK",NULL,NULL);
            if(lock)UnLock(lock);
        } else {
            if(v->target_lock)UnLock(v->target_lock);
            v->target_lock=lock;
            memcpy(v->target_path,path,strlen(path)+1u);
            accepted=1;
        }
    }
    FreeAslRequest(f);
    return accepted;
}

static void build_pick_lists(VetWindow *v) {
    NewList(&v->pick_rows[0]);NewList(&v->pick_rows[1]);
    for(unsigned i=0;i<v->file_count;++i) {
        VetPickRow *r=&v->files[i];
        AddTail(&v->pick_rows[r->picked],&r->node);
    }
}

static void pick_click(VetWindow *v,unsigned pane,unsigned index,ULONG sec,ULONG micros) {
    VetPickRow *row=NULL;
    for(unsigned i=0;i<v->file_count;++i) {
        VetPickRow *r=&v->files[i];
        if(r->picked==pane && index--==0u){row=r;break;}
    }
    const int twice=row && row==v->last_clicked && pane==v->last_list &&
        DoubleClick(v->click_seconds,v->click_micros,sec,micros);
    v->last_clicked=twice?NULL:row;
    v->last_list=pane;v->click_seconds=sec;v->click_micros=micros;
    if(!twice || !row->item->recoverable)return;
    for(unsigned i=0;i<2;++i)
        GT_SetGadgetAttrs(v->pick_list[i],v->w,NULL,GTLV_Labels,(ULONG)~0UL,TAG_DONE);
    row->picked^=1u;
    if(row->picked){++v->selected;v->selected_bytes+=row->item->size;}
    else {--v->selected;v->selected_bytes-=row->item->size;}
    build_pick_lists(v);
    const Tag clear_highlight=GadToolsBase->lib_Version>=39?GTLV_Selected:TAG_IGNORE;
    for(unsigned i=0;i<2;++i)
        GT_SetGadgetAttrs(v->pick_list[i],v->w,NULL,GTLV_Labels,(ULONG)&v->pick_rows[i],
                          clear_highlight,(ULONG)~0UL,TAG_DONE);
    GT_SetGadgetAttrs(v->recover,v->w,NULL,GA_Disabled,(ULONG)(!v->selected || !AslBase),TAG_DONE);
    v->changed=1;
}

static void pump(VetWindow *v) {
    struct IntuiMessage *m;
    int resize=0;
    while(v->w && (m=dolly_amiga_frame_message(v->w->UserPort))!=NULL) {
        const ULONG cls=m->Class;
        const UWORD id=(cls==IDCMP_GADGETUP || cls==IDCMP_GADGETDOWN) && m->IAddress?
                      ((struct Gadget *)m->IAddress)->GadgetID:
                      cls==IDCMP_MOUSEMOVE && v->scroll && m->IAddress==v->scroll?VET_SCROLL:0;
        const UWORD code=m->Code;
        const ULONG sec=m->Seconds,micros=m->Micros;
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
        if(selecting_files(v) && (cls==IDCMP_CLOSEWINDOW ||
            (!resize && !v->detached && cls==IDCMP_GADGETUP && id==VET_ABORT))) {
            if(dolly_amiga_easy_request(v->w,"Dolly - Abort Undelete",
                "Abort Undelete and discard these scan results?\nNo files will be recovered.",
                "Yes","No",NULL)==1) {
                v->close_now=1;
                break;
            }
        } else if(cls==IDCMP_CLOSEWINDOW || (cls==IDCMP_GADGETUP && id==VET_HIDE)) {
            if(v->running)close_view(v);
            else v->close_now=1;
            break;
        } else if(cls==IDCMP_GADGETUP && id==VET_STOP && v->running) {
            if((v->mode==VET_RDB)){v->paused=!v->paused;resize=1;}
            else v->stop_now=1;
        } else if(cls==IDCMP_GADGETUP && id==VET_STOP && v->mode==VET_RDB && v->reached_end && (v->source_lock || v->recovery_file || v->recovery_disk) && !v->running)
            v->rdb_action=1;
        else if(cls==IDCMP_GADGETUP && id==VET_SAVE && !v->running)save_log(v);
        else if(!resize && !v->detached && selecting_files(v) && cls==IDCMP_GADGETUP) {
            if(id==VET_FOUND || id==VET_SELECTED)
                pick_click(v,id==VET_SELECTED,code,sec,micros);
            else if(id==VET_UNDELETE && v->selected) {
                v->last_clicked=NULL;
                if((!(v->history_layout.dos_type&1u) ||
                    dolly_amiga_easy_request(v->w,"Warning - FFS Undelete",
                        "FFS data blocks have no ownership or checksum.\n"
                        "Free blocks can contain overwritten data.\nProceed with best-effort recovery?",
                        "Continue","Cancel",NULL)==1) && choose_target(v))v->export_requested=1;
            }
        }
        else if(!resize && id==VET_SCROLL && !v->detached) {
            const unsigned last=last_top(v);
            v->top=code>last?last:code;
            v->scroll_top=v->top;
            v->changed=1;
        }
        if(v->close_now || v->export_requested || (v->stop_now && v->running))break;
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
        dolly_amiga_frame_wait(view_signals(v));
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
    struct RastPort measure=screen->RastPort;
    SetFont(&measure,dolly_amiga_font(0));
    const LONG row=measure.TxHeight+6L,button_w=dolly_amiga_dialog_button_width(&measure,"Cancel");
    const LONG width=screen->Width-24L<520?screen->Width-24L:520;
    const LONG height=156L+4L*(row-14);
    if(width<2*button_w+28 || height+screen->BarHeight+4>screen->Height)goto out;
    /* The log can be hidden while this modal picker remains open. */
    visual=GetVisualInfo(screen,TAG_DONE);
    if(!visual)goto out;
    w=OpenWindowTags(NULL,WA_PubScreen,(ULONG)screen,
        WA_Title,(ULONG)"Select OFS/FFS partition",WA_Width,(ULONG)width,WA_Height,(ULONG)height,
        WA_Left,(ULONG)((screen->Width-width)/2),WA_Top,(ULONG)screen->BarHeight+3UL,
        WA_CloseGadget,TRUE,WA_DragBar,TRUE,DOLLY_WINDOW_FRAME,WA_SmartRefresh,TRUE,WA_Activate,TRUE,
        WA_IDCMP,LISTVIEWIDCMP|BUTTONIDCMP|IDCMP_CLOSEWINDOW|IDCMP_REFRESHWINDOW,TAG_DONE);
    if(!w)goto out;
    dolly_amiga_window_font(w,0);
    last=CreateContext(&gadgets);
    if(!last)goto out;
    ng.ng_VisualInfo=visual;ng.ng_TextAttr=dolly_amiga_text_attr(0);
    const LONG left=w->BorderLeft+10,right=w->Width-w->BorderRight-10;
    const LONG top=w->BorderTop+5,footer=w->Height-w->BorderBottom-row-7;
    ng.ng_LeftEdge=(WORD)left;ng.ng_TopEdge=(WORD)top;
    ng.ng_Width=(WORD)(right-left);ng.ng_Height=(WORD)(footer-top-5);
    ng.ng_GadgetID=VET_PARTITIONS;
    last=CreateGadget(LISTVIEW_KIND,last,&ng,GTLV_Labels,(ULONG)&rows,
        GTLV_ShowSelected,(ULONG)NULL,GTLV_Selected,(ULONG)~0UL,TAG_DONE);
    if(!last)goto out;
    last=dolly_amiga_dialog_button(last,visual,right-2*button_w-6,footer,button_w,row,VET_SCAN,"Scan",1);
    if(!last)goto out;
    scan=last;
    last=dolly_amiga_dialog_button(last,visual,right-button_w,footer,button_w,row,VET_CANCEL,"Cancel",0);
    if(!last)goto out;
    dolly_amiga_dialog_panel(w,visual,left-4,footer-3,right-left+8,row+6);
    AddGList(w,gadgets,(ULONG)-1,-1,NULL);
    RefreshGList(gadgets,w,NULL,-1);
    GT_RefreshWindow(w,NULL);
    while(!done) {
        struct IntuiMessage *m;
        dolly_amiga_frame_wait((1UL<<w->UserPort->mp_SigBit)|view_signals(v));
        pump(v);
        if(v->stop_now){result=-1;break;}
        if(v->changed)draw(v,0);
        while(!done && (m=dolly_amiga_frame_message(w->UserPort))!=NULL) {
            const ULONG cls=m->Class;
            const UWORD id=cls==IDCMP_GADGETUP && m->IAddress?
                ((struct Gadget *)m->IAddress)->GadgetID:0;
            const UWORD code=m->Code;
            if(cls==IDCMP_REFRESHWINDOW){
                GT_BeginRefresh(w);
                dolly_amiga_dialog_panel(w,visual,left-4,footer-3,right-left+8,row+6);
                GT_EndRefresh(w,TRUE);
            }
            GT_ReplyIMsg(m);
            if(cls==IDCMP_CLOSEWINDOW || id==VET_CANCEL){result=-1;done=1;}
            else if(id==VET_PARTITIONS && (unsigned)code<count) {
                selected=(int)code;
                GT_SetGadgetAttrs(scan,w,NULL,GA_Disabled,FALSE,TAG_DONE);
            } else if(id==VET_SCAN && selected>=0){result=selected;done=1;}
        }
    }
out:
    if(w)dolly_amiga_frame_close(w);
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
        dolly_amiga_frame_close(v->w);
        v->w=NULL;
    }
    if(v->gadgets)FreeGadgets(v->gadgets);
    if(v->visual)FreeVisualInfo(v->visual);
    if(v->di)FreeScreenDrawInfo(v->parent->WScreen,v->di);
    v->gadgets=v->stop=v->save=v->scroll=v->recover=NULL;
    v->visual=NULL;v->di=NULL;v->detached=0;
}

static int layout(VetWindow *v) {
    struct NewGadget ng={0};
    struct Gadget *last;
    const int following=v->top==last_top(v);
    const int selecting=selecting_files(v);
    dolly_amiga_window_font(v->w,0);
    v->h=v->w->RPort->TxHeight;
    v->log_row=selecting?v->h:dolly_amiga_font(1)->tf_YSize;
    ng.ng_TextAttr=dolly_amiga_text_attr(0);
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
    if(selecting) {
        v->bar=v->w->Height-v->w->BorderBottom-2-v->bar_h;
        v->controls=v->bar-8-footer.controls_h;
    }
    v->count_y=v->controls+(footer.controls_h-v->h)/2;
    const LONG recover_x=footer.hide_x;
    const LONG left_button=selecting?footer.log_x:footer.action_x;
    v->count_right=left_button-v->pad;
    v->log_bottom=(selecting?v->controls:v->bar)-v->pad-1;
    v->log_right=v->right-VET_LIST_RAIL_WIDTH-1;
    v->visible=(v->log_bottom-v->log_y-2*v->pad)/v->log_row;
    if(v->visible<2)return 0;

    struct Screen *s=v->w->WScreen;
    const LONG min_height=v->w->Height-(v->log_bottom-v->log_y)+
                          (selecting?3*v->h+5:2*v->log_row+2*v->pad);
    struct RastPort *rp=v->w->RPort;
    const LONG counter=footer_counter_width(v,rp,selecting);
    LONG min_width=v->w->Width-left_button+v->x+counter+v->pad;
    if(selecting) {
        const char *title="Selected for recovery";
        const LONG list_min=2*(TextLength(rp,(STRPTR)title,strlen(title))+2*v->pad)+
                            v->w->Width-(v->right-v->x+1);
        if(min_width<list_min)min_width=list_min;
    }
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
    v->stop=v->save=v->scroll=v->recover=v->pick_list[0]=v->pick_list[1]=NULL;
    v->last_clicked=NULL;
    ng.ng_VisualInfo=v->visual;
    last=CreateContext(&v->gadgets);
    if(!last)return 0;
    if(selecting) {
        const LONG span=v->right-v->x+1;
        const LONG width=span/2;
        /* Leave a font-height line for headings above the listviews. */
        const LONG y=v->log_y+v->h+2;
        const LONG height=v->log_bottom-y+1;
        if(height<2*v->h+4)return 0;
        /* Before V39, ShowSelected adds a separate display under each list
         * and the current row cannot be explicitly deselected after a move.
         * Leave it off: the lists still report clicks and allow scrolling. */
        const Tag show_highlight=GadToolsBase->lib_Version>=39?GTLV_ShowSelected:TAG_IGNORE;
        for(unsigned i=0;i<2;++i) {
            ng.ng_LeftEdge=(WORD)(v->x+(i?width:0));
            ng.ng_TopEdge=(WORD)y;
            ng.ng_Width=(WORD)(i?span-width:width);
            ng.ng_Height=(WORD)height;
            ng.ng_GadgetID=i?VET_SELECTED:VET_FOUND;
            ng.ng_GadgetText=(STRPTR)(i?"Selected for recovery":"Items found");
            ng.ng_Flags=PLACETEXT_ABOVE;
            last=CreateGadget(LISTVIEW_KIND,last,&ng,GTLV_Labels,(ULONG)&v->pick_rows[i],
                show_highlight,(ULONG)NULL,TAG_DONE);
            if(!last)return 0;
            v->pick_list[i]=last;
        }
        ng.ng_Flags=0;
        last=button(last,&ng,left_button,v->controls,footer.button_w,footer.controls_h,
                    VET_ABORT,"Abort",0);
        if(!last)return 0;
        last=button(last,&ng,recover_x,v->controls,footer.button_w,footer.controls_h,
                    VET_UNDELETE,"Undelete",!v->selected || !AslBase || !v->source_lock);
        if(!last)return 0;
        v->recover=last;
    } else {
        last=button(last,&ng,footer.action_x,v->controls,footer.button_w,footer.controls_h,VET_STOP,
                    (v->mode==VET_RDB)?(!v->running && v->reached_end && (v->source_lock || v->recovery_file || v->recovery_disk)?"RDB...":
                        (v->paused?"Resume":"Pause")):"Stop",
                        !v->running && (!v->reached_end || !(v->source_lock || v->recovery_file || v->recovery_disk) || !AslBase));
        if(!last)return 0;
        v->stop=last;
        last=button(last,&ng,footer.log_x,v->controls,footer.button_w,footer.controls_h,VET_SAVE,"Save log...",
                     v->running || !AslBase || !v->source_lock);
        if(!last)return 0;
        v->save=last;
        last=button(last,&ng,footer.hide_x,v->controls,footer.button_w,footer.controls_h,VET_HIDE,
                    dolly_amiga_progress_dismiss_label(v->running),0);
        if(!last)return 0;
        ng.ng_LeftEdge=(WORD)(v->log_right+2);
        ng.ng_TopEdge=(WORD)v->log_y;
        ng.ng_Width=(WORD)(v->right-v->log_right-1);
        ng.ng_Height=(WORD)(v->log_bottom-v->log_y+1);
        ng.ng_GadgetID=VET_SCROLL;
        ng.ng_GadgetText=NULL;
        v->scroll_visible=(unsigned)v->visible;
        const unsigned count=view_count(v);
        v->scroll_total=count>v->scroll_visible?count:v->scroll_visible;
        v->scroll_top=v->top;
        v->scroll=CreateGadget(SCROLLER_KIND,last,&ng,PGA_Freedom,LORIENT_VERT,
                               GA_Immediate,TRUE,GA_RelVerify,TRUE,GTSC_Arrows,(ULONG)VET_LIST_ARROW_HEIGHT,
                               GTSC_Total,(ULONG)v->scroll_total,GTSC_Top,(ULONG)v->top,
                               GTSC_Visible,(ULONG)v->scroll_visible,TAG_DONE);
        if(!v->scroll)return 0;
    }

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
    struct RastPort metrics;
    InitRastPort(&metrics);
    SetFont(&metrics,dolly_amiga_font(0));
    const DollyAmigaProgressFooter footer=dolly_amiga_progress_footer(&metrics,0,0,0,0);
    const int selecting=selecting_files(v);
    const LONG pad_x=4;
    const LONG pad=metrics.TxHeight>5?(metrics.TxHeight+1)/2:3;
    const LONG min_width=screen->WBorLeft+screen->WBorRight+2*pad_x+pad+
        footer_counter_width(v,&metrics,selecting)+
        (selecting?2*footer.button_w+6:3*footer.button_w+12);
    if(width<min_width)width=min_width;
    if(width>screen->Width)width=screen->Width;
    if(height>usable)height=usable;
    if(left<0 || left+width>screen->Width)left=screen->Width-width;
    if(y<top || y+height>screen->Height)y=top;
    if(width<440 || height<165)return 0;
    v->di=GetScreenDrawInfo(screen);v->visual=GetVisualInfo(screen,TAG_DONE);
    if(!v->di || !v->visual)return 0;
    const ULONG idcmp=IDCMP_GADGETUP|IDCMP_CLOSEWINDOW|IDCMP_REFRESHWINDOW|
        SCROLLERIDCMP|IDCMP_SIZEVERIFY|IDCMP_NEWSIZE|
        (v->mode==VET_HISTORY?LISTVIEWIDCMP:0u);
    v->w=OpenWindowTags(NULL,WA_PubScreen,(ULONG)screen,
        WA_Title,(ULONG)((v->mode==VET_RDB)?"Dolly - RDB Recovery":
                        v->mode==VET_HISTORY?"Dolly - Undelete":"Dolly - Disk Vet"),
        WA_Width,(ULONG)width,WA_Height,(ULONG)height,WA_Left,(ULONG)left,WA_Top,(ULONG)y,
        WA_CloseGadget,TRUE,WA_DragBar,TRUE,DOLLY_WINDOW_FRAME,
        WA_SizeGadget,TRUE,WA_SizeBBottom,TRUE,
        WA_MinWidth,440UL,WA_MinHeight,165UL,
        WA_MaxWidth,(ULONG)screen->Width,WA_MaxHeight,(ULONG)usable,
        WA_SmartRefresh,TRUE,WA_Activate,TRUE,WA_IDCMP,idcmp,TAG_DONE);
    return v->w && layout(v);
}

typedef struct RecoveryReview {
    VetWindow *view;
    DollyChecksum checksum;
    DollyRdbCandidate *rows;
    unsigned count;
    int overflow;
    char conflict[220];
} RecoveryReview;

static void observe_recovery(void *context,const void *data,size_t bytes) {
    RecoveryReview *review=context;
    (void)dolly_checksum_update(&review->checksum,data,bytes);
}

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
    const unsigned captured=v->total_sectors<DOLLY_RDB_PLACEMENT_MAX_SECTORS?
                            (unsigned)v->total_sectors:DOLLY_RDB_PLACEMENT_MAX_SECTORS;
    const size_t snapshot_bytes=(size_t)captured*DOLLY_RDB_REBUILD_SECTOR;
    unsigned char *snapshot=malloc(snapshot_bytes);
    if(snapshot) {
        const DollyBlockReadResult before=dolly_block_read(source,0,snapshot,snapshot_bytes);
        if(before.status!=DOLLY_BLOCK_OK || before.bytes_read!=snapshot_bytes) {
            free(snapshot);snapshot=NULL;
        }
    }
    const DollyRdbSurveyHooks hooks={&review,survey_tick,log_recovery_candidate};
    dolly_checksum_init(&review.checksum);
    const DollyRdbSurveyReport r=dolly_rdb_survey_observed(source,0,v->total_sectors,&hooks,observe_recovery);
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
            (void)dolly_amiga_easy_request(v->w?v->w:v->parent,"Dolly - Warning: Surviving PART",notice,"OK",NULL,NULL);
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
                const char *why=snapshot?dolly_rdb_rebuild(source,snapshot,captured,&r,review.rows,
                                    review.count,&v->draft):"Cannot capture source metadata for export.";
                if(why)add_line(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,why);
                else {
                    v->recovery_fingerprint=dolly_checksum_final(&review.checksum);
                    add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,"RDB... offers file export or explicit disk write.");
                }
            }
        } else v->result=used==DOLLY_RDB_REVIEW_DECLINED?"PART not used; no draft":"PART review unavailable";
    }
    free(snapshot);free(review.rows);
}

static void history_candidate(void *ctx,const DollyVetHistoryCandidate *c) {
    VetWindow *v=ctx;
    char line[LOG_COLS];
    if(!dolly_vet_undelete_tree_add(v->tree,c))++v->tree_missing;
    /* Keep candidate rows together and reserve room for the final summary. */
    if(v->count>LOG_LINES-5u)return;
    ++v->history_logged;
    snprintf(line,sizeof(line),"File lead: \"%.80s\" (%lu bytes)",c->name,(unsigned long)c->size);
    add_line(v,DOLLY_VET_INFO,c->header,line);
    snprintf(line,sizeof(line),"  Current: %lu metadata, %lu live data, %lu other allocated",
             (unsigned long)c->current_metadata,(unsigned long)c->current_data,
             (unsigned long)c->allocated_unattributed);
    add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
    snprintf(line,sizeof(line),"  Free: %lu OFS match, %lu unverified",
             (unsigned long)c->ofs_verified,(unsigned long)(c->free_blocks-c->ofs_verified));
    add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
}

static void free_pick_rows(VetWindow *v) {
    for(unsigned i=0;i<v->file_count;++i)free(v->files[i].node.ln_Name);
    free(v->files);v->files=NULL;v->file_count=0;
}

static int init_pick_rows(VetWindow *v) {
    const unsigned rows=dolly_vet_undelete_tree_rows(v->tree);
    unsigned n=0;
    for(unsigned i=0;i<rows;++i)
        n+=dolly_vet_undelete_tree_row(v->tree,i)->kind==DOLLY_VET_UNDELETE_FILE;
    if(!n)return 1;
    v->files=calloc(n,sizeof(*v->files));
    if(!v->files)return 0;
    for(unsigned i=0;i<rows;++i) {
        const DollyVetUndeleteRow *r=dolly_vet_undelete_tree_row(v->tree,i);
        if(r->kind!=DOLLY_VET_UNDELETE_FILE)continue;
        /* Size the label exactly and fill backwards from the final name.
         * This preserves full paths without a fixed path or per-row limit. */
        const size_t prefix=r->recoverable?0u:4u;
        size_t size=prefix+strlen(r->name)+1u;
        for(const DollyVetUndeleteRow *d=r->parent;d;d=d->parent)
            size+=strlen(d->name)+1u;
        char *path=malloc(size);
        if(!path){free_pick_rows(v);return 0;}
        char *end=path+size-1u;
        *end=0;
        for(const DollyVetUndeleteRow *d=r;d;d=d->parent) {
            if(d!=r)*--end='/';
            const size_t len=strlen(d->name);
            end-=len;memcpy(end,d->name,len);
        }
        if(prefix)memcpy(path,"[-] ",prefix);
        VetPickRow *file=&v->files[v->file_count++];
        file->item=r;file->node.ln_Name=path;
    }
    build_pick_lists(v);
    return 1;
}

static void run_history(VetWindow *v,DollyBlockSource *source) {
    const DollyVetHooks hooks={v,tick,add_line};
    v->tree=dolly_vet_undelete_tree_open();
    add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,"Read-only: unlinked file headers, not proof of a quick format.");
    add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,"OFS matches confirm structure only; original contents are not verified.");
    const DollyVetHistoryReport r=dolly_vet_history_image_pick(source,&hooks,pick_partition,v,
                                                             history_candidate,v);
    v->reached_end=r.complete;v->history_layout=r.layout;
    const char *outcome=r.stopped?"Stopped":r.complete?"Complete":"Incomplete";
    const int sealed=dolly_vet_undelete_tree_seal(v->tree);
    const int limited=!sealed || v->tree_missing || r.omitted;
    snprintf(v->history_result,sizeof(v->history_result),
             "%s: %lu file leads%s",outcome,(unsigned long)r.candidates,limited?"; tree limited":"");
    v->result=v->history_result;
    if(!sealed)
        add_line(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Not enough memory to display the result tree.");
    else {
        v->tree_visible=1;
        v->top=0;
        v->paint.valid=0;
        if(r.complete && !init_pick_rows(v))
            add_line(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Not enough memory to display the selection lists.");
    }
    if(r.candidates>v->history_logged) {
        char line[LOG_COLS];
        snprintf(line,sizeof(line),"Details omitted for %lu file leads.",
                 (unsigned long)(r.candidates-v->history_logged));
        add_line(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,line);
    }
}

/* Build the idle footer once: GadTools button labels are set at
 * creation, and reopening through Details must use the same state. */
static void finish_diagnostic_view(VetWindow *v) {
    v->running=0;v->paused=0;
    add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,v->result);
    if(v->tree_visible)v->top=0;
    if(v->w && !layout(v)) {
        if(selecting_files(v)) {
            if(v->gadgets && v->detached){FreeGadgets(v->gadgets);v->gadgets=NULL;}
            free_pick_rows(v);
            if(!layout(v))close_view(v);
        } else close_view(v);
    }
    sync_scroll(v);
    draw(v,0);
    notify_parent(v,0);
}

typedef struct ExportDir {
    struct ExportDir *next;
    const DollyVetUndeleteRow *row;
    char name[DOLLY_VET_HISTORY_NAME_MAX+1];
} ExportDir;

typedef struct UndeleteExport {
    VetWindow *view;
    const DollyVetUndeleteRow *files[128];
    ExportDir *dirs;
    BPTR root_lock,staged;
    char root[288],part[320];
} UndeleteExport;

static int valid_export_name(const char *s) {
    return *s && strcmp(s,".") && strcmp(s,"..") && !strchr(s,':') && !strchr(s,'/');
}

static int export_root(UndeleteExport *e) {
    VetWindow *v=e->view;
    if(e->root_lock)return 1;
    if(SameLock(v->source_lock,v->target_lock)!=LOCK_DIFFERENT ||
       !NameFromLock(v->target_lock,v->target_path,sizeof(v->target_path)))return 0;
    for(unsigned i=0;i<10000u;++i) {
        char name[32];
        snprintf(name,sizeof(name),"Dolly-Undelete-%04u",i);
        strcpy(e->root,v->target_path);
        if(!AddPart(e->root,name,sizeof(e->root)))return 0;
        e->root_lock=CreateDir(e->root);
        if(e->root_lock) {
            char line[LOG_COLS];
            snprintf(line,sizeof(line),"Target: %.90s",e->root);
            add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
            return 1;
        }
        if(IoErr()!=ERROR_OBJECT_EXISTS)return 0;
    }
    return 0;
}

static int export_subdir(UndeleteExport *e,const DollyVetUndeleteRow *r,char *path,size_t room) {
    if(r->parent && !export_subdir(e,r->parent,path,room))return 0;
    for(const ExportDir *d=e->dirs;d;d=d->next)
        if(d->row==r)return AddPart(path,(STRPTR)d->name,(LONG)room)!=0;
    if(!valid_export_name(r->name))return 0;
    ExportDir *d=calloc(1,sizeof(*d));
    if(!d)return 0;
    const size_t base=strlen(path);
    strcpy(d->name,r->name);
    BPTR lock=0;
    if(AddPart(path,d->name,(LONG)room)) {
        lock=CreateDir(path);
        if(!lock && IoErr()==ERROR_OBJECT_EXISTS) {
            path[base]=0;
            snprintf(d->name,sizeof(d->name),"dir-%lu",(unsigned long)r->block);
            if(AddPart(path,d->name,(LONG)room))lock=CreateDir(path);
        }
    }
    if(!lock){free(d);return 0;}
    UnLock(lock);
    d->row=r;d->next=e->dirs;e->dirs=d;
    char line[LOG_COLS];
    snprintf(line,sizeof(line),"Directory: %.85s",path);
    add_line(e->view,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
    return 1;
}

static int export_stage(void *ctx,unsigned i,const unsigned char *payload,uint32_t size) {
    UndeleteExport *e=ctx;
    const DollyVetUndeleteRow *r=e->files[i];
    if(!e->staged) {
        char tmpname[32];
        if(!valid_export_name(r->name) || !export_root(e))return 0;
        strcpy(e->part,e->root);
        snprintf(tmpname,sizeof(tmpname),".dolly-part-%lu",(unsigned long)r->block);
        if(!AddPart(e->part,tmpname,sizeof(e->part)) || !path_unused(e->part) ||
           !(e->staged=Open(e->part,MODE_NEWFILE))) {
            e->part[0]=0;
            return 0;
        }
    }
    return Write(e->staged,(APTR)payload,(LONG)size)==(LONG)size;
}

static void export_finish(void *ctx,unsigned i,DollyVetUndeleteResult result) {
    UndeleteExport *e=ctx;
    VetWindow *v=e->view;
    const DollyVetUndeleteRow *r=e->files[i];
    int ok=0;
    if(e->staged) {
        const int closed=Close(e->staged)!=0;
        e->staged=0;
        if(closed && result==DOLLY_VET_UNDELETE_VERIFIED) {
            char dest[288u+(DOLLY_VET_HISTORY_DEPTH_MAX+2u)*(DOLLY_VET_HISTORY_NAME_MAX+1u)];
            strcpy(dest,e->root);
            if((!r->parent || export_subdir(e,r->parent,dest,sizeof(dest))) &&
               AddPart(dest,(STRPTR)r->name,sizeof(dest)) && path_unused(dest))
                ok=Rename(e->part,dest)!=0;
        }
        if(!ok && !DeleteFile(e->part))
            add_line(v,DOLLY_VET_ISSUE,r->block,"Could not remove the incomplete temporary file.");
        e->part[0]=0;
    }
    if(result==DOLLY_VET_UNDELETE_INTERRUPTED)return;
    char line[LOG_COLS];
    const char *why=ok?"Recovered":result==DOLLY_VET_UNDELETE_REJECTED?
        "Skipped (source changed or not verified)":"Skipped (target error)";
    snprintf(line,sizeof(line),"%s: %.70s",why,r->name);
    add_line(v,ok?DOLLY_VET_INFO:DOLLY_VET_ISSUE,r->block,line);
    ++v->processed;
    if(ok)++v->recovered;
    pump(v);
    draw(v,0);
}

static void run_undelete_export(VetWindow *v) {
    v->export_requested=0;
    if(!v->files || !v->selected || !v->target_lock ||
       SameLock(v->source_lock,v->target_lock)!=LOCK_DIFFERENT)return;
    UndeleteExport e={.view=v};
    DollyVetUndeleteRequest requests[128];
    unsigned n=0;
    for(unsigned i=0;i<v->file_count && n<128u;++i) {
        if(!v->files[i].picked)continue;
        const DollyVetUndeleteRow *r=v->files[i].item;
        if(!r->recoverable)continue;
        requests[n]=(DollyVetUndeleteRequest){r->block,r->stamp};
        e.files[n++]=r;
    }
    if(!n)return;
    v->selected=n;
    v->export_mode=v->running=1;v->tree_visible=v->reached_end=v->stop_now=0;
    v->count=v->omitted=v->top=v->processed=v->recovered=0;
    v->stage=DOLLY_VET_SOURCE;v->bytes=0;v->paint.valid=0;
    add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,"Rechecking selected files; source stays read-only.");
    if(v->history_layout.dos_type&1u)
        add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,"FFS is best-effort; historical contents are unverified.");
    if(v->w && !layout(v))close_view(v);
    notify_parent(v,0);
    draw(v,0);
    BPTR lock=DupLock(v->source_lock),f=lock?OpenFromLock(lock):0;
    if(lock && !f)UnLock(lock);
    DollyBlockSource *source=NULL;
    uint64_t size=0;
    DollyAmigaDiagnosticFile reader={0};
    DollyVetReport result={.outcome=DOLLY_VET_INCOMPLETE};
    if(f && dolly_amiga_diagnostic_open(&reader,f,&source,&size)==DOLLY_BLOCK_OK) {
        const DollyVetHooks hooks={v,tick,add_line};
        const DollyVetUndeleteSink sink={&e,export_stage,export_finish};
        result=dolly_vet_undelete_read(source,&v->history_layout,&hooks,requests,n,&sink);
        dolly_block_close(source);
    } else add_line(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Could not reopen the source read-only.");
    dolly_amiga_diagnostic_dispose(&reader);
    if(f)Close(f);
    if(e.root_lock)UnLock(e.root_lock);
    while(e.dirs){ExportDir *next=e.dirs->next;free(e.dirs);e.dirs=next;}
    v->reached_end=v->processed==n;
    snprintf(v->history_result,sizeof(v->history_result),"%s: recovered %u of %u",
             v->stop_now?"Stopped":result.outcome==DOLLY_VET_CHECKED && v->processed==n?
             "Finished":"Incomplete",v->recovered,n);
    v->result=v->history_result;
    finish_diagnostic_view(v);
    char summary[320];
    snprintf(summary,sizeof(summary),"%s.\nSkipped: %u. Not processed: %u.%s%.250s",
        v->result,v->processed-v->recovered,n-v->processed,e.root_lock?"\nTarget: ":"",
        e.root_lock?e.root:"");
    dolly_amiga_easy_request(v->w?v->w:v->parent,"Dolly - Undelete result",summary,"OK",NULL,NULL);
}

static int choose_rdb_unit(VetWindow *v,DollyEndpoint *target) {
    DollyEndpointPicker *picker=calloc(1,sizeof(*picker));
    if(!picker)return 0;
    int accepted=0;
    if(dolly_picker_open(picker,v->parent->WScreen,1,NULL,DOLLY_MODE_PHYSICAL,
                        DOLLY_MODE_BIT(DOLLY_MODE_PHYSICAL))) {
        while(picker->window) {
            dolly_amiga_frame_wait(1UL<<picker->window->UserPort->mp_SigBit);
            dolly_picker_pump(picker);
        }
        accepted=picker->changed && picker->result.kind==DOLLY_ENDPOINT_UNIT;
        if(accepted)*target=picker->result;
    }
    dolly_picker_close(picker);free(picker);
    return accepted;
}

static int poll_rdb_target(void *context,uint64_t sectors) {
    VetWindow *v=context;
    v->bytes=sectors*DOLLY_RDB_REBUILD_SECTOR;
    pump(v);wait_if_paused(v);
    if(v->changed || (v->polls++&15u)==0)draw(v,0);
    return !v->stop_now;
}

static int image_rdb_idle(void *context) {
    return *(const BPTR *)context!=0;
}
static int image_rdb_read(void *context,uint64_t offset,void *data,size_t bytes) {
    const BPTR file=*(const BPTR *)context;
    return offset<=INT32_MAX && bytes<=INT32_MAX &&
           Seek(file,(LONG)offset,OFFSET_BEGINNING)>=0 &&
           Read(file,data,(LONG)bytes)==(LONG)bytes;
}
static int image_rdb_flush(void *context) {
    return Flush(*(const BPTR *)context)!=0;
}
static int image_rdb_write(void *context,uint64_t offset,const void *data,size_t bytes) {
    const BPTR file=*(const BPTR *)context;
    unsigned char check[DOLLY_RDB_REBUILD_SECTOR];
    return bytes==sizeof(check) && offset<=INT32_MAX &&
           Seek(file,(LONG)offset,OFFSET_BEGINNING)>=0 &&
           Write(file,(APTR)data,(LONG)bytes)==(LONG)bytes && Flush(file) &&
           image_rdb_read(context,offset,check,bytes) && !memcmp(data,check,bytes);
}

static const char *change_scanned_rdb(VetWindow *v,int restore) {
    enum { BS=DOLLY_RDB_REBUILD_SECTOR, BATCH=16*1024 };
    char path[256],target[256],warning[480];
    if(!v->recovery_file && !v->recovery_disk)
        return "The scanned file is read-only or could not be opened exclusively. No sectors written.";
    const int physical=v->recovery_disk!=NULL;
    strcpy(target,physical?v->path:v->recovery_name);
    if(!dolly_amiga_pick_undo_file(v->w,!restore,path))return NULL;
    BPTR drawer=0,handle=0;
    DollyRdbRebuild loaded={0};
    const DollyRdbRebuild *draft=&v->draft;
    uint32_t fingerprint=v->recovery_fingerprint;
    unsigned char *packet=NULL,*buffer=NULL;
    size_t packet_size=0;
    const char *failure="Cannot read or verify the RDB recovery copy. No sectors written.";
    if(restore) {
        handle=Open(path,MODE_OLDFILE);
        if(!handle || Seek(handle,0,OFFSET_END)<0)goto done;
        const LONG size=Seek(handle,0,OFFSET_BEGINNING);
        if(size<(LONG)dolly_rdb_undo_size(16u) ||
           size>(LONG)dolly_rdb_undo_size(DOLLY_RDB_PLACEMENT_MAX_SECTORS))goto done;
        packet_size=(size_t)size;
        packet=malloc(packet_size);
        if(!packet || Read(handle,packet,size)!=size ||
           !dolly_rdb_undo_decode(packet,packet_size,&loaded,&fingerprint))goto done;
        Close(handle);handle=0;free(packet);packet=NULL;draft=&loaded;
    } else {
        drawer=dolly_amiga_lock_rdb_drawer(path);
        if(!drawer)goto done;
        if(physical) {
            /* The raw unit must remain entirely outside AmigaDOS, and
             * volatile RAM: is not an emergency copy for a physical disk. */
            BPTR ram=Lock((STRPTR)"RAM:",ACCESS_READ);
            const int volatile_target=ram && SameLock(drawer,ram)!=LOCK_DIFFERENT;
            if(ram)UnLock(ram);
            if(volatile_target || !dolly_amiga_recheck_scanned_rdb_disk(v->recovery_disk)) {
                failure="Choose a persistent backup volume separate from an unchanged offline disk. No sectors written.";
                goto done;
            }
        }
        packet_size=dolly_rdb_undo_size(draft->sectors);
        packet=packet_size?malloc(packet_size):NULL;
        if(!packet || !dolly_rdb_undo_encode(draft,fingerprint,packet,packet_size))goto done;
    }
    failure="The copy or draft does not match the scanned source size. No sectors written.";
    if((!physical && draft->disk_bytes>INT32_MAX) || draft->disk_bytes/BS!=v->total_sectors)goto done;
    unsigned low=draft->slot[0],high=low;
    for(unsigned i=1;i<draft->count;++i) {
        if(draft->slot[i]<low)low=draft->slot[i];
        if(draft->slot[i]>high)high=draft->slot[i];
    }
    snprintf(warning,sizeof(warning),"%s the scanned %s?\n%s\n"
        "Only RDB sectors within LBA %u-%u may change. %s",
        restore?"Restore the recovery copy to":"Write the reconstructed RDB to",
        physical?"disk":"image",target,low,high,
        restore?"Restoring removes the rebuilt RDB; recovered partitions may no longer be visible.":
                "A verified recovery copy is saved first. Recovered partitions remain disabled for boot and automount.");
    failure="Cancelled. No sectors written.";
    if(!(restore?dolly_amiga_confirm_rdb_rollback(v->w,warning):
                 physical?dolly_amiga_confirm_rdb_disk_write(v->w,warning):
                          dolly_amiga_confirm_rdb_image_write(v->w,warning)))goto done;
    failure="Not enough memory to verify the scanned source. No sectors written.";
    buffer=malloc(BATCH);
    if(!buffer)goto done;
    handle=v->recovery_file;
    failure="The scanned source changed or the disk is no longer offline. No sectors written.";
    if(physical?!dolly_amiga_recheck_scanned_rdb_disk(v->recovery_disk):
       Seek(handle,0,OFFSET_END)<0 || Seek(handle,0,OFFSET_BEGINNING)!=(LONG)draft->disk_bytes)goto done;
    v->bytes=0;v->running=1;v->stop_now=0;v->paused=0;
    v->result=physical?"Verifying the scanned disk":"Verifying the scanned image";
    if(v->w && !layout(v))close_view(v);
    notify_parent(v,1);draw(v,0);
    DollyChecksum state;dolly_checksum_init(&state);
    failure="The scanned source changed, became busy or does not match the recovery copy. No sectors written.";
    for(uint64_t off=0;off<draft->disk_bytes;) {
        const size_t n=draft->disk_bytes-off>BATCH?BATCH:(size_t)(draft->disk_bytes-off);
        if(!poll_rdb_target(v,off/BS)) {
            failure="Comparison cancelled. No sectors written.";goto done;
        }
        if(physical) {
            const DollyBlockReadResult r=dolly_block_read(v->recovery_disk_reader,off,buffer,n);
            if(r.status!=DOLLY_BLOCK_OK || r.bytes_read!=n)goto done;
        } else if(!image_rdb_read(&handle,off,buffer,n))goto done;
        if(restore && off<(uint64_t)draft->sectors*BS) {
            const size_t prefix=draft->sectors*BS-(size_t)off;
            const size_t check=prefix<n?prefix:n;
            const unsigned char *original=draft->original+(size_t)off;
            if(!dolly_rdb_rollback_match(draft,off,original,buffer,check))goto done;
            memcpy(buffer,original,check);
        }
        if(dolly_checksum_update(&state,buffer,n))goto done;
        off+=n;
    }
    if(dolly_checksum_final(&state)!=fingerprint)goto done;
    if(!restore) {
        failure="Could not save and verify the recovery copy. No sectors written.";
        const DollyRdbRecoveryFile output={drawer,path};
        if(!dolly_amiga_save_rdb_recovery((void *)&output,packet,(ULONG)packet_size))goto done;
    }
    DollyRdbRebuildIO io={&handle,image_rdb_idle,image_rdb_read,image_rdb_flush,image_rdb_write};
    if(physical) {
        failure="The disk changed or is no longer offline. No sectors written.";
        if(!dolly_amiga_recheck_scanned_rdb_disk(v->recovery_disk))goto done;
        dolly_amiga_scanned_rdb_io(v->recovery_disk,&io);
    }
    const DollyRdbRebuildWrite result=restore?dolly_rdb_rollback_write(draft,&io):dolly_rdb_rebuild_write(draft,&io);
    failure=result==DOLLY_REBUILD_WRITTEN?NULL:result==DOLLY_REBUILD_KEEP_BACKUP?
        "Write or verification failed. The source may be partially changed. Keep the recovery copy.":
        "The source changed or did not accept writing. No sectors written.";
    if(!failure && !physical && !Flush(handle))
        failure="The file could not be flushed. Keep the recovery copy and verify the image.";
    if(!failure && !restore)dolly_rdb_rebuild_free(&v->draft);
done:
    if(handle && handle!=v->recovery_file)Close(handle);
    if(drawer)UnLock(drawer);
    free(packet);free(buffer);dolly_rdb_rebuild_free(&loaded);
    v->bytes=v->total_sectors*BS;
    v->result=failure?"Scanned source update not completed":
                       restore?"Original RDB area restored and verified":"Reconstructed RDB written and verified";
    v->stop_now=0;
    finish_diagnostic_view(v);
    const char *message=failure?failure:restore?(physical?
        "Original RDB area restored and verified on the scanned disk. It was not mounted.":
        "Original RDB area restored and verified on the scanned image."):(physical?
        "Reconstructed RDB written and verified on the scanned disk. It was not mounted.":
        "Reconstructed RDB written and verified on the scanned image.");
    add_line(v,failure?DOLLY_VET_LIMIT:DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,message);
    return message;
}

static void run_rdb_action(VetWindow *v) {
    v->rdb_action=0;
    if(!v->w || !(v->source_lock || v->recovery_file || v->recovery_disk) || !AslBase || !v->reached_end)return;
    const int choice=v->draft.count?
        dolly_amiga_easy_request(v->w,"Reconstructed RDB",
            "Export the reconstructed RDB, or open write and recovery actions.",
            "Save RDB...","RDB actions...","Cancel"):
        dolly_amiga_easy_request(v->w,"Reconstructed RDB",
            v->recovery_disk?"Restore an RDB recovery copy to the scanned disk.":
                             "Restore an RDB recovery copy to the scanned image.",
            "Restore copy...","Cancel",NULL);
    if(!choice)return;
    char path[256];
    const char *message;
    if(!v->draft.count) {
        message=change_scanned_rdb(v,1);
        if(!message)return;
    } else if(choice==1) {
        if(!dolly_amiga_pick_named_rdb_save(v->w,"Save reconstructed RDB","dolly-rebuilt-rdb.bin",path))return;
        BPTR drawer=dolly_amiga_lock_rdb_drawer(path);
        const DollyRdbRecoveryFile output={drawer,path};
        int ok=drawer && dolly_amiga_save_rdb_recovery((void *)&output,v->draft.replacement,
                                    v->draft.sectors*DOLLY_RDB_REBUILD_SECTOR);
        if(drawer)UnLock(drawer);
        message=ok?"Reconstructed RDB saved and verified. Source unchanged.":
                    "Could not save the reconstructed RDB. Choose a new filename.";
        add_line(v,ok?DOLLY_VET_INFO:DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,message);
    } else if(v->recovery_disk) {
        const int action=dolly_amiga_easy_request(v->w,"Scanned disk",
            "Only the scanned device and unit will be changed. The recovery copy is a separate file.",
            "Write RDB...","Restore copy...","Cancel");
        if(!action)return;
        message=change_scanned_rdb(v,action==2);
        if(!message)return;
    } else {
        const int action=dolly_amiga_easy_request(v->w,"RDB actions",
            "Write or restore on the scanned image. Choose a separate disk only to apply the rebuild to an exact clone.",
            "Scanned image...","Write to clone...","Cancel");
        if(!action)return;
        if(action==1) {
            const int update=dolly_amiga_easy_request(v->w,"Scanned image",
                "Only the scanned image will be changed. The recovery copy is a separate file.",
                "Write RDB...","Restore copy...","Cancel");
            if(update) {
                message=change_scanned_rdb(v,update==2);
                if(message)dolly_amiga_easy_request(v->w?v->w:v->parent,"Reconstructed RDB",message,"OK",NULL,NULL);
            }
            return;
        }
        DollyEndpoint target={0};
        char driver[DOLLY_PHYS_DRIVER_LEN];
        ULONG unit;
        if(!choose_rdb_unit(v,&target))return;
        const char *tail=dolly_amiga_parse_unit(target.path,driver,sizeof(driver),&unit);
        if(!tail || *tail)return;
        if(!dolly_amiga_pick_rdb_file(v->w,1,path))return;
        BPTR drawer=dolly_amiga_lock_rdb_drawer(path);
        if(!drawer)return;
        const DollyRdbRecoveryFile output={drawer,path};
        BPTR file=v->recovery_file;
        if(!file && v->source_lock) {
            BPTR lock=DupLock(v->source_lock);
            file=lock?OpenFromLock(lock):0;
            if(lock && !file)UnLock(lock);
        }
        DollyAmigaDiagnosticFile reader={0};
        DollyBlockSource *image=NULL;
        uint64_t size=0;
        const char *failure="Cannot reopen the surveyed image. No sectors written.";
        int submitted=0;
        if(file && dolly_amiga_diagnostic_open(&reader,file,&image,&size)==DOLLY_BLOCK_OK) {
            v->bytes=0;v->running=1;v->stop_now=0;v->paused=0;
            v->result="Comparing the offline target with the image";
            if(v->w && !layout(v))close_view(v);
            notify_parent(v,1);draw(v,0);
            failure=dolly_amiga_write_rebuilt_rdb(v->w?v->w:v->parent,driver,unit,image,
                         v->recovery_fingerprint,&v->draft,drawer,dolly_amiga_save_rdb_recovery,
                         (void *)&output,poll_rdb_target,v,&submitted);
            dolly_block_close(image);
        }
        dolly_amiga_diagnostic_dispose(&reader);
        if(file && file!=v->recovery_file)Close(file);
        UnLock(drawer);
        if(submitted)dolly_rdb_rebuild_free(&v->draft);
        v->bytes=v->total_sectors*DOLLY_RDB_REBUILD_SECTOR;
        v->result=failure?"Reconstructed RDB write not completed":"Reconstructed RDB written and verified";
        v->stop_now=0;
        finish_diagnostic_view(v);
        message=failure?failure:"RDB sectors written and verified. The disk was not mounted.";
        add_line(v,failure?DOLLY_VET_LIMIT:DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,message);
    }
    dolly_amiga_easy_request(v->w?v->w:v->parent,"Reconstructed RDB",message,"OK",NULL,NULL);
}

static int disk_metadata_window(struct Window *parent,const char *path,VetMode mode,int physical,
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
    if(!physical && mode==VET_RDB && strlen(path)<sizeof(v->recovery_name)) {
        /* Retain the same exclusive file handle from survey through commit.
         * The survey itself issues reads only. A handler that cannot provide
         * exclusivity still supports the existing read-only operations. */
        const BPTR image_lock=Lock((STRPTR)path,ACCESS_WRITE);
        if(image_lock) {
            /* Some handlers reject NameFromLock on an exclusive lock.
             * The selected path is for display; I/O uses only this handle. */
            strcpy(v->recovery_name,path);
            f=OpenFromLock(image_lock);
            if(f) {
                v->recovery_file=f;
                v->source_lock=ParentOfFH(f); /* volume guard for Save log */
            } else UnLock(image_lock);
        }
    }
    if(!physical && !f) {
        v->source_lock=Lock((STRPTR)path,ACCESS_READ);
        if(v->source_lock) {
            BPTR image_lock=DupLock(v->source_lock);
            if(image_lock && !(f=OpenFromLock(image_lock)))UnLock(image_lock);
        }
    }
    DollyBlockSource *source=NULL;
    uint64_t size=0;
    DollyAmigaDiagnosticFile reader={0};
    DollyBlockStatus status=f?dolly_amiga_diagnostic_open(&reader,f,&source,&size):DOLLY_BLOCK_EIO;
    if(physical) {
        char driver[DOLLY_PHYS_DRIVER_LEN];
        ULONG unit;
        const char *tail=dolly_amiga_parse_unit(path,driver,sizeof(driver),&unit);
        const char *why=tail && !*tail?dolly_amiga_open_scanned_rdb_disk(driver,unit,
                            &v->recovery_disk,&v->recovery_disk_reader):
                                      "Invalid physical disk selection.";
        if(why) {
            add_line(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,why);
            v->result=why;
        } else {
            run_recovery(v,v->recovery_disk_reader,dolly_block_size(v->recovery_disk_reader));
        }
    } else if(status==DOLLY_BLOCK_OK && v->mode==VET_RDB) {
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
                  mode==VET_HISTORY?"Undelete incomplete":"Audit incomplete";
    }
    dolly_amiga_diagnostic_dispose(&reader);
    if(f && f!=v->recovery_file)Close(f);
    finish_diagnostic_view(v);
    while(!v->close_now) {
        ULONG mask=view_signals(v);
        if(!mask)break;
        dolly_amiga_frame_wait(mask);
        pump(v);
        if(v->export_requested && !v->close_now)run_undelete_export(v);
        if(v->rdb_action && !v->close_now)run_rdb_action(v);
        if(v->changed && !v->close_now)draw(v,0);
    }
done:
    if(v->recovery_file)Close(v->recovery_file);
    dolly_block_close(v->recovery_disk_reader);
    dolly_amiga_close_scanned_rdb_disk(v->recovery_disk);
    if(v->source_lock)UnLock(v->source_lock);
    if(v->target_lock)UnLock(v->target_lock);
    close_view(v);
    free_pick_rows(v);
    if(masked)(void)ModifyIDCMP(parent,parent_mask);
    if(update && masked)update(context,DOLLY_DIAGNOSTIC_VIEW_CLOSED,0,0,NULL,0,0);
    dolly_vet_undelete_tree_close(v->tree);
    dolly_rdb_rebuild_free(&v->draft);
    free(v);
    return ok;
}

int dolly_amiga_disk_vet(struct Window *parent,const char *path,unsigned details_id,unsigned stop_id,
                        DollyDiagnosticViewUpdate update,void *context) {
    return disk_metadata_window(parent,path,VET_AUDIT,0,details_id,stop_id,update,context);
}

int dolly_amiga_disk_vet_history(struct Window *parent,const char *path,unsigned details_id,unsigned stop_id,
                                DollyDiagnosticViewUpdate update,void *context) {
    return disk_metadata_window(parent,path,VET_HISTORY,0,details_id,stop_id,update,context);
}

int dolly_amiga_rdb_recovery(struct Window *parent,const char *path,int physical,unsigned details_id,unsigned stop_id,
                            DollyDiagnosticViewUpdate update,void *context) {
    return disk_metadata_window(parent,path,VET_RDB,physical,details_id,stop_id,update,context);
}
