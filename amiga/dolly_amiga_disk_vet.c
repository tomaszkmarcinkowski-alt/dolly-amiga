#include "dolly_amiga_locale.h"
#include "dolly_format.h"
#include "dolly_apm_display.h"
#ifdef DOLLY_QA_SHAPESHIFTER_RESIZE
#include "dolly_amiga_hfs.h"
#include "dolly_amiga_hfs_thread.h"
#include "dolly_amiga_hfs_mdb_commit.h"
#include "dolly_amiga_hfs_mount_guard.h"
#include "dolly_apm_mbr_guard.h"
#endif
#include "dolly_unformat_ffs.h"
#include "dolly_unformat_snapshot.h"
#include "dolly_unformat_ffs_selective.h"
#include "dolly_unformat_selective_txn.h"
#include "dolly_unformat_resume_iff.h"
#include "dolly_unformat_restart_view.h"
#ifdef DOLLY_QA_GUI_UNFORMAT
#include "dolly_maintenance_endpoint_qa.h"
#endif
#include "dolly_unformat_reference_txn.h"
#include "dolly_sha256.h"
#include "dolly_unformat_sfs.h"
#include "dolly_unformat_pfs.h"
#include "dolly_unformat_selection.h"
#include "dolly_amiga_operation_plugin.h"
#include "dolly_amiga_frame.h"
#include "dolly_amiga_group_frame.h"
#include "dolly_amiga_disk_vet.h"
#include "dolly_amiga_fonts.h"
#include "dolly_amiga_progress.h"
#include "dolly_gui_minimum.h"
#include "dolly_amiga_diagnostic_file.h"
#include "dolly_amiga_surface_scan.h"
#include "dolly_amiga_write.h"
#include "dolly_amiga_mount_snapshot.h"
#include "dolly_amiga_image.h"
#include "dolly_amiga_raw_output.h"
#include "dolly_sfs_rescue_hdf.h"
#include "dolly_amiga_transfer_guard.h"
#include "dolly_disk_vet.h"
#include "dolly_rdb_review.h"
#include "dolly_rdb_operation.h"
#include "dolly_rdb.h"
#include "dolly_rdb_rebuild.h"
#include "dolly_checksum.h"
#include "dolly_amiga_endpoint_picker.h"
#include "dolly_amiga_destructive.h"
#include "dolly_amiga_requester.h"
#include "dolly_amiga_dialog_style.h"
#include "dolly_surface_log.h"
#include <exec/memory.h>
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
#include <strings.h>

extern struct Library *AslBase;

/* The font determines the visible row count, not the rail/arrow size. */
enum { VET_LIST_RAIL_WIDTH=16,VET_LIST_ARROW_HEIGHT=8 };
enum { VET_STOP=601,VET_SAVE,VET_PARTITIONS=606,VET_SCAN,VET_CANCEL,VET_SCROLL,VET_HIDE,VET_FOUND,VET_UNDELETE,VET_SELECTED,VET_ABORT,VET_REPAIR,VET_SFS_EXPORT, LOG_LINES=192,LOG_COLS=116 };
typedef struct VetPaint {
    const char *status;
    uint64_t sectors;
    ULONG seconds,micros,fill;
    unsigned top,count;
    int valid,running,capped;
    char caption[12];
} VetPaint;

typedef enum VetMode { VET_AUDIT, VET_RDB, VET_HISTORY, VET_VALIDATE, VET_UNFORMAT } VetMode;

typedef struct RebuildChoice {
    const char *path;
    uint64_t bytes;
    unsigned source_row;
} RebuildChoice;

typedef struct VetPickRow {
    struct Node node;
    char *label,*compact;
    const DollyVetUndeleteRow *item;
    unsigned picked,choice_index;
} VetPickRow;

#ifdef DOLLY_QA_SHAPESHIFTER_RESIZE
typedef struct HfsPartitionRepair {
    uint64_t start,length,capacity;
    uint32_t dos_type,apm_entry;
    int apm_copy_only,projected_copy_only;
    uint64_t apm_partition_bytes;
    DollyHfsAudit audit;
    HfsFileMdbEdit edits[2];
} HfsPartitionRepair;
#endif

enum { VET_LOG_PAGE_ROWS=16, VET_LOG_PAGES=LOG_LINES/VET_LOG_PAGE_ROWS };
typedef struct VetLogRow {
    UBYTE level;
    char text[LOG_COLS];
} VetLogRow;
typedef char VetLogPageCount[(LOG_LINES%VET_LOG_PAGE_ROWS)==0?1:-1];

typedef struct VetWindow {
    DollyWindowFit window_fit;
    int use_topaz;

    struct Window *w,*parent;
    struct Gadget *gadgets,*scroll,*recover,*pick_list[2];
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
    BPTR operation_segment;
    uint32_t operation_offset;
    DollyVetUndeleteTree *tree;
    int tree_visible,export_requested,export_mode,verify_selection_requested;
    VetPickRow *files,*last_clicked;
    const RebuildChoice *rebuild_choices;
    const char *rebuild_title;
    int rebuild_picked;
    DollyUnformatFile *review_files;
    DollyUnformatRow *review_rows;
    char **review_paths;
    unsigned file_count,last_list;
    ULONG click_seconds,click_micros;
    struct List pick_rows[2];
    uint64_t selected_bytes;
    unsigned selected,processed,recovered;
    DollyVetLayout history_layout,repair_layout;
    DollyVetSfsCatalog *sfs_catalog;
    int sfs_requested,sfs_modal;
    uint64_t repair_bytes,repair_size;
#ifdef DOLLY_QA_SHAPESHIFTER_RESIZE
    int hfs_repair_available,hfs_thread_restore_available;
    unsigned hfs_repair_issue;
    HfsFileMdbEdit *hfs_flat_edits;
    int hfs_flat_copy_only;
    HfsPartitionRepair *hfs_partition_repair,*hfs_apm_repair;
#endif
#ifdef DOLLY_VET_MEMORY_QA
    ULONG fast_baseline,fast_minimum;
    int sample_fast;
#endif
    DollyScannedRdbDisk *vet_disk;
    DollyBlockSource *vet_disk_reader;
    DollySurfaceScan *unformat_scope;
    DollyVetJournal *vet_undo;
    DollyVetBitmapJournal *vet_session;
    int vet_restore_offer,vet_native_repair,vet_copy_repair,vet_raw_copy;
    DollyPhysicalEntry vet_device;
    const DollyEndpoint *vet_selected;
    uint64_t vet_capacity;
    char vet_device_name[112];
    uint32_t vet_disk_map;
    char vet_backup[256];
    char target_path[256],recovery_name[256];
    char history_result[80];
    DollyVetStage stage;
    DollyRdbRebuild draft;
    uint32_t recovery_fingerprint;
    int snapshot_offer;
    int rdb_action,native_audit,repair_available,repair_requested,repair_phase,restore_image_offer,restart_preview,restart_final,restart_local;
    int running,paused,stop_now,close_now,changed,reached_end;
    const char *path,*result;
    DollyVetLevel result_level;
    VetPaint paint;
    /* Keep the first page even under memory pressure. Further pages
     * only exist once the audit actually has that many findings. */
    VetLogRow first_log[VET_LOG_PAGE_ROWS];
    VetLogRow *more_log[VET_LOG_PAGES-1u];
} VetWindow;

#ifdef DOLLY_QA_SHAPESHIFTER_RESIZE
static int audit_apm_hfs(VetWindow *,DollyBlockSource *,uint64_t,DollySurfaceScan *);
static int audit_partition_hfs(VetWindow *,DollyBlockSource *,uint64_t,uint64_t,uint32_t,uint64_t);
#endif

/* Keep scan/repair and incremental redraw at the target's normal
 * optimization level. Only measure size optimization in one-shot UI. */
#if defined(__GNUC__) && !defined(__clang__) && defined(__OPTIMIZE__)
#define VET_UI_SIZE __attribute__((optimize("Os")))
#else
#define VET_UI_SIZE
#endif
static VET_UI_SIZE int setup(VetWindow *,struct Screen *);
static void selected_label(char *,size_t,unsigned,uint64_t);

static LONG footer_counter_width(const VetWindow *v,struct RastPort *rp,int selecting) {
    LONG digit_width=0;
    for(char d='0';d<='9';++d) {
        const LONG measured=TextLength(rp,&d,1);
        if(measured>digit_width)digit_width=measured;
    }
    char formatted[112];
    if(selecting) {
        selected_label(formatted,sizeof(formatted),128u,UINT64_C(1048471142));
        return TextLength(rp,formatted,(ULONG)strlen(formatted));
    }
    if(v->export_mode) {
        snprintf(formatted,sizeof(formatted),DOLLY_FORMAT(VET_FILES_PROGRESS_FMT,
                 "Files: %u/%u"),128u,128u);
        return TextLength(rp,formatted,(ULONG)strlen(formatted));
    }
    const char *label=v->repair_phase==2?DOLLY_TEXT(VET_SECTORS_COPIED):
                      v->mode==VET_RDB?DOLLY_TEXT(VET_SECTORS_SCANNED):DOLLY_TEXT(VET_SECTORS_READ);
    LONG digits=v->mode==VET_RDB?7:9;
    if(v->mode==VET_RDB)
        for(uint64_t n=v->total_sectors;n>=UINT64_C(10000000);n/=10)++digits;
    return TextLength(rp,(STRPTR)label,(ULONG)strlen(label))+TextLength(rp,": ",2u)+digits*digit_width;
}

/* Measure only captions that can occupy each Disk Vet control. Shared
 * progress layouts were reserving the widest caption three times,
 * refusing otherwise usable 640-pixel localized screens. */
typedef struct VetFooter {
    LONG action,log,dismiss,group,controls_h;
} VetFooter;

static LONG vet_button_width(struct RastPort *rp,const char *const *labels) {
    LONG widest=0;
    for(;*labels;++labels) {
        const LONG width=TextLength(rp,(STRPTR)*labels,(ULONG)strlen(*labels));
        if(width>widest)widest=width;
    }
    return (LONG)dolly_gui_progress_button_width((uint32_t)widest);
}

static VetFooter vet_footer(const VetWindow *v,struct RastPort *rp,int selecting) {
    VetFooter f={0};
    const char *const scan[]={DOLLY_TEXT(VET_STOP),DOLLY_TEXT(VET_EXPORT),
        DOLLY_TEXT(VET_ACTIONS),DOLLY_TEXT(VET_REPAIR),DOLLY_TEXT(VET_UNDO_REPAIR),
        DOLLY_TEXT(VET_RESTORE),NULL};
    const char *const rdb[]={DOLLY_TEXT(VET_PAUSE),DOLLY_TEXT(VET_RESUME),"RDB...",NULL};
    const char *const pick[]={DOLLY_TEXT(VET_REVIEW),DOLLY_TEXT(VET_UNDELETE),NULL};
    const char *const abort[]={DOLLY_TEXT(VET_ABORT),NULL};
    const char *const log[]={DOLLY_TEXT(VET_SAVE_LOG),NULL};
    const char *const dismiss[]={DOLLY_TEXT(MAIN_HIDE),DOLLY_TEXT(MAIN_CLOSE),NULL};
    f.action=selecting?0:vet_button_width(rp,v->mode==VET_RDB?rdb:scan);
    f.log=vet_button_width(rp,selecting?abort:log);
    f.dismiss=vet_button_width(rp,selecting?pick:dismiss);
    f.group=f.action+f.log+f.dismiss+(selecting?6:12);
    f.controls_h=rp->TxHeight+4;
    if(f.controls_h<15)f.controls_h=15;
    return f;
}

static VET_UI_SIZE int layout(VetWindow *);
static VET_UI_SIZE void close_view(VetWindow *);
static void run_undelete_export(VetWindow *);
static void run_sfs_export(VetWindow *);
static void audit_device_no_close(void *);
static BPTR choose_image_copy(VetWindow *,char [256],char [256],const char *,const char *);

static int has_sfs_linked_files(const VetWindow *v) {
    if(v->sfs_catalog)for(unsigned i=0;i<v->sfs_catalog->count;++i)
        if(v->sfs_catalog->items[i].evidence==DOLLY_VET_SFS_LINKED)return 1;
    return 0;
}
static void run_rdb_action(VetWindow *);
static int same_pfs_index_sequence_copy(DollyBlockSource *source,const DollyVetLayout *layout,
    const DollyVetHooks *hooks,const DollyVetRootChecksumPlan *plan) {
    DollyVetRootChecksumPlan *again=malloc(sizeof(*again));
    const int same=again && dolly_vet_plan_pfs_index_sequence_copy(source,layout,hooks,again) &&
        again->offset==plan->offset && !memcmp(again->before,plan->before,512u) &&
        !memcmp(again->after,plan->after,512u);
    free(again);
    return same;
}

static void run_repair_copy(VetWindow *,DollyWarnings *);

static const char *const stages[]={"Source","Root","Bitmap","Directory / files","Scanning free blocks","Scanning SFS metadata"};

static unsigned tree_lines(const VetWindow *v) {
    return v->tree_visible?dolly_vet_undelete_tree_rows(v->tree)+2u:0u;
}

static unsigned view_count(const VetWindow *v) {
    return tree_lines(v)+v->count;
}

static const VetLogRow *log_row(const VetWindow *v,unsigned index) {
    const unsigned page=index/VET_LOG_PAGE_ROWS;
    const VetLogRow *rows=page?v->more_log[page-1u]:v->first_log;
    return &rows[index%VET_LOG_PAGE_ROWS];
}

static void reset_log(VetWindow *v) {
    for(unsigned i=0;i<VET_LOG_PAGES-1u;++i) {
        if(v->more_log[i])FreeVec(v->more_log[i]);
        v->more_log[i]=NULL;
    }
    v->count=v->omitted=v->top=0;
}

static const char *view_line(const VetWindow *v,unsigned row,char buf[LOG_COLS]) {
    const unsigned lines=tree_lines(v);
    if(row>=lines)return log_row(v,row-lines)->text;
    if(!row)return DOLLY_TEXT(UNDL_TREE);
    if(row==lines-1u)return DOLLY_TEXT(UNDL_SCAN_LOG);
    const DollyVetUndeleteRow *r=dolly_vet_undelete_tree_row(v->tree,row-1u);
    if(r->kind==DOLLY_VET_UNDELETE_FILE) {
        snprintf(buf,LOG_COLS,DOLLY_FORMAT(UNDL_TREE_FILE,"%*s%s (%lu bytes; block %lu)"),(int)(2u*r->depth),"",
                 r->name,(unsigned long)r->size,(unsigned long)r->block);
    }
    else
        snprintf(buf,LOG_COLS,"%*s%s/%s",(int)(2u*r->depth),"",r->name,
                 r->kind==DOLLY_VET_UNDELETE_UNKNOWN?DOLLY_TEXT(UNDL_TREE_UNKNOWN):"");
    return buf;
}

static unsigned last_top(const VetWindow *v) {
    const unsigned count=view_count(v);
    return count>(unsigned)v->visible ? count-(unsigned)v->visible : 0u;
}

static void add_line(void *ctx,DollyVetLevel level,uint32_t block,const char *s) {
    VetWindow *v=ctx;
    const char *tag=level==DOLLY_VET_INFO?"INFO":level==DOLLY_VET_ISSUE?"ERR!":"LIMIT";
    if(v->count==LOG_LINES || v->omitted)goto omitted;
    const unsigned page=v->count/VET_LOG_PAGE_ROWS;
    VetLogRow *rows=v->first_log;
    if(page) {
        VetLogRow **entry=&v->more_log[page-1u];
        if(!*entry)*entry=AllocVec(sizeof(v->first_log),MEMF_PUBLIC);
        if(!*entry)goto omitted;
        rows=*entry;
    }
    const int following=v->top==last_top(v);
    VetLogRow *line=&rows[v->count++%VET_LOG_PAGE_ROWS];
    line->level=(UBYTE)level;
    char *dst=line->text;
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
    return;
omitted:
    if(v->omitted!=~0u)++v->omitted;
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
    if(n && (rp->AlgoStyle&FSF_BOLD)) {
        struct TextExtent extent;
        n=TextFit(rp,(STRPTR)s,(ULONG)n,&extent,NULL,1,width,rp->TxHeight);
        if(n) {
            used=extent.te_Width;
            if(used<=extent.te_Extent.MaxX)used=extent.te_Extent.MaxX+1;
        }
    } else while(n && (used=TextLength(rp,(STRPTR)s,(ULONG)n))>width)--n;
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
    SetFont(v->w->RPort,v->use_topaz?dolly_amiga_topaz():dolly_amiga_font(1));
    /* The main log is custom drawn even on GadTools V37. Keep severity
     * independent of the text so clipping/export never affects styling. */
    const unsigned tree=tree_lines(v);
    const ULONG old_style=rp->AlgoStyle;
    int bold=0;
    SetSoftStyle(rp,0,FSF_BOLD);
    for(unsigned i=0;i<(unsigned)v->visible;++i) {
        const unsigned row=v->top+i,old_row=p->top+i;
        const int present=row<count,was_present=old_row<p->count;
        if(full ? present : present!=was_present || (present && row!=old_row)) {
            char buf[LOG_COLS];
            const int error=present && row>=tree && log_row(v,row-tree)->level!=DOLLY_VET_INFO;
            if(error!=bold) {
                SetSoftStyle(rp,error?FSF_BOLD:0,FSF_BOLD);
                bold=error;
            }
            paint_line(rp,pen,x,y+(LONG)i*v->log_row,width,present?view_line(v,row,buf):"");
        }
    }
    SetSoftStyle(rp,old_style,FSF_BOLD);
    SetFont(v->w->RPort,v->use_topaz?dolly_amiga_topaz():dolly_amiga_font(0));
    p->top=v->top;p->count=count;
}

static unsigned audit_total(const VetWindow *v) {
    return v->mode==VET_HISTORY?5u:4u;
}

static unsigned audit_progress(const VetWindow *v) {
    if(!v->running && !v->stop_now && v->reached_end)return audit_total(v);
    return v->stage==DOLLY_VET_SFS_SURVEY?2u:(unsigned)v->stage;
}

static const char *view_status(const VetWindow *v) {
    if(!v->running || (v->mode==VET_RDB))return v->paused?DOLLY_TEXT(VET_PAUSED):v->result;
    if(v->repair_phase)return v->result;
    if(v->export_mode)return v->stage==DOLLY_VET_HISTORY?DOLLY_TEXT(VET_RECOVERING_FILES):DOLLY_TEXT(VET_RECHECK_SOURCE);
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
    snprintf(buf,cap,DOLLY_FORMAT(VET_SELECTED_COUNT_FMT, "Selected files: %u (%s.%u %s)"),n,whole,(unsigned)(tenths%10u),name);
}

static int reviewing_unformat(const VetWindow *v) {
    return v->rebuild_choices || (v->mode==VET_UNFORMAT && v->review_rows!=NULL);
}

static void draw_selection(VetWindow *v,int full) {
    VetPaint *p=&v->paint;
    struct RastPort *rp=v->w->RPort;
    const UWORD *pen=v->di->dri_Pens;
    char line[270];
    if(full) {
        snprintf(line,sizeof(line),DOLLY_FORMAT(VET_SOURCE_FMT, "Source: %s"),v->path);
        paint_line(rp,pen,v->x+2,v->y,v->right-v->x-3,line);
        paint_line(rp,pen,v->x+2,v->y+v->h+1,v->right-v->x-3,
                   v->rebuild_choices?DOLLY_TEXT(VET_DBCLICK_MOVE_LISTS):
                   reviewing_unformat(v)?DOLLY_TEXT(VET_DBCLICK_PREVIEW):
                   DOLLY_TEXT(VET_DBCLICK_MOVE));
        const LONG split=v->x+(v->right-v->x+1)/2;
        dolly_amiga_section_heading(rp,v->di,v->x,v->log_y,split-1,DOLLY_TEXT(VET_ITEMS_FOUND));
        dolly_amiga_section_heading(rp,v->di,split,v->log_y,v->right,
            reviewing_unformat(v)?DOLLY_TEXT(VET_SELECTED_REBUILD):DOLLY_TEXT(VET_SELECTED_RECOVERY));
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
        snprintf(info,sizeof(info),DOLLY_FORMAT(VET_SOURCE_FMT, "Source: %s"),v->path);
        paint_line(rp,pen,v->x+2,v->y,v->right-v->x-3,info);
    }
    if(status_changed) {
        snprintf(info,sizeof(info),"%s%s",v->running?DOLLY_TEXT(VET_STAGE_PREFIX):DOLLY_TEXT(VET_RESULT_PREFIX),status);
        paint_line(rp,pen,v->x+2,v->y+v->h+1,v->right-v->x-3,info);
        p->running=v->running;p->status=status;
    }
    paint_log(v,rp,pen,full);
    p->valid=1;
    v->changed=0;

    const uint64_t sector_count=(v->repair_phase==2 || v->repair_phase==4)?v->repair_bytes/512u:
                                v->export_mode?v->processed:v->bytes/512u;
    const int capped=v->omitted!=0;
    if(!status_changed && p->sectors==sector_count && p->capped==capped)return;
    ULONG now_s,now_us;
    CurrentTime(&now_s,&now_us);
    if(!status_changed && v->running && !v->stop_now && !footer_due(p,now_s,now_us))return;
    if(full || p->sectors!=sector_count || p->capped!=capped) {
        char count[21];
        dolly_surface_log_decimal(count,sector_count);
        if(v->export_mode)snprintf(info,sizeof(info),DOLLY_FORMAT(VET_FILES_PROGRESS_FMT, "Files: %u/%u"),v->processed,v->selected);
        else snprintf(info,sizeof(info),"%s: %s%s",v->repair_phase==2?DOLLY_TEXT(VET_SECTORS_COPIED):
                      (v->mode==VET_RDB)?DOLLY_TEXT(VET_SECTORS_SCANNED):DOLLY_TEXT(VET_SECTORS_READ),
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
    if((v->repair_phase==2 || v->repair_phase==4)) {
        filled=v->repair_size?(ULONG)(v->repair_bytes*span/v->repair_size):0u;
        snprintf(progress,sizeof(progress),"%lu%%",
                 (unsigned long)(v->repair_size?v->repair_bytes*100u/v->repair_size:0u));
        caption=progress;
    } else if(v->export_mode) {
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
    if(v->stop_now)caption=DOLLY_TEXT(VET_STOP);
    if(full || p->fill!=filled || strcmp(p->caption,caption)!=0) {
        dolly_amiga_draw_progress(rp,v->visual,pen,v->x,v->bar,v->right,v->bar_h,
                                  filled,caption,full,0);
        p->fill=filled;
        snprintf(p->caption,sizeof(p->caption),"%s",caption);
    }
}

static VET_UI_SIZE int write_vet_report(BPTR fh,void *context) {
    VetWindow *v=context;
    char summary[310],count[21];
    int ok;
    dolly_surface_log_decimal(count,v->bytes/512u);
    snprintf(summary,sizeof(summary),DOLLY_FORMAT(VET_SOURCE_FMT, "Source: %s"),v->path);
    ok=dolly_amiga_report_line(fh,(v->mode==VET_RDB)?"Dolly RDB Recovery (read-only draft)":
                  v->mode==VET_HISTORY?"Dolly Undelete (read-only)":
                  v->mode==VET_VALIDATE?"Dolly OFS/FFS validation (read-only scan)":
                  "Dolly Disk Vet report (source read-only)") && dolly_amiga_report_line(fh,summary);
    snprintf(summary,sizeof(summary),"Result: %s; %s: %s",v->result,
             (v->mode==VET_RDB)?"sectors scanned":"sectors read",count);
    ok=ok && dolly_amiga_report_line(fh,summary);
    for(unsigned i=0;ok && i<view_count(v);++i) {
        char buf[LOG_COLS];
        ok=dolly_amiga_report_line(fh,view_line(v,i,buf));
    }
    if(ok && v->omitted) {
        snprintf(summary,sizeof(summary),"Log truncated: %lu additional entries omitted.",(unsigned long)v->omitted);
        ok=dolly_amiga_report_line(fh,summary);
    }
    return ok;
}

static VET_UI_SIZE void save_log(VetWindow *v) {
    struct FileRequester *f;
    char path[256];
    BPTR dest=0;
    if(!AslBase || (!v->source_lock && !v->native_audit))return;
    f=(struct FileRequester *)AllocAslRequestTags(ASL_FileRequest,
        ASL_FuncFlags,(ULONG)FILF_SAVE,ASLFR_Window,(ULONG)v->w,
        ASLFR_TitleText,(ULONG)((v->mode==VET_RDB)?DOLLY_TEXT(VET_LOG_RDB_TITLE):
                        v->mode==VET_HISTORY?DOLLY_TEXT(VET_LOG_UNDELETE_TITLE):DOLLY_TEXT(VET_LOG_AUDIT_TITLE)),
        ASLFR_InitialDrawer,(ULONG)(v->native_audit?"RAM:":""),
        ASLFR_InitialFile,(ULONG)((v->mode==VET_RDB)?"dolly-rdb-recovery.txt":
                          v->mode==VET_HISTORY?"dolly-undelete.txt":
                          v->mode==VET_VALIDATE?"dolly-validate-ofs-ffs.txt":"dolly-disk-vet.txt"),TAG_DONE);
    if(!f)return;
    if(!AslRequest(f,NULL))goto out;
    if(!f->fr_File || !*f->fr_File || strpbrk((const char *)f->fr_File,":/"))goto out;
    dest=Lock(f->fr_Drawer && *f->fr_Drawer?f->fr_Drawer:(STRPTR)"",ACCESS_READ);
    DollyPhysicalEntry log_device;
    uint64_t start,length;
    if(!dest || (v->native_audit?
        dolly_physical_from_lock(dest,&log_device,&start,&length)!=2:
        SameLock(v->source_lock,dest)!=LOCK_DIFFERENT)) {
        add_line(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,v->native_audit?
                 DOLLY_TEXT(VET_LOG_RAM_ONLY):
                 DOLLY_TEXT(VET_LOG_OTHER_VOLUME));
        goto out;
    }
    if(!NameFromLock(dest,(STRPTR)path,sizeof(path)) ||
       !AddPart((STRPTR)path,f->fr_File,sizeof(path))) {
        add_line(v,DOLLY_VET_ISSUE,DOLLY_VET_NO_BLOCK,DOLLY_TEXT(VET_LOG_TARGET_INVALID));
        goto out;
    }
    const DollyDiagnosticReportResult result=dolly_amiga_save_diagnostic_report(path,write_vet_report,v);
    if(result==DOLLY_REPORT_TARGET_UNAVAILABLE)
        add_line(v,DOLLY_VET_ISSUE,DOLLY_VET_NO_BLOCK,DOLLY_TEXT(VET_LOG_TARGET_INVALID));
    else if(result!=DOLLY_REPORT_STAGE_UNAVAILABLE)
        add_line(v,result==DOLLY_REPORT_SAVED?DOLLY_VET_INFO:DOLLY_VET_ISSUE,
                 DOLLY_VET_NO_BLOCK,result==DOLLY_REPORT_SAVED?DOLLY_TEXT(VET_LOG_SAVED):DOLLY_TEXT(VET_LOG_SAVE_FAILED));
out:
    if(dest)UnLock(dest);
    FreeAslRequest(f);
}

static void notify_parent(VetWindow *v,int refresh) {
    if(v->update)v->update(v->update_context,v->w?DOLLY_DIAGNOSTIC_VIEW_VISIBLE:
        DOLLY_DIAGNOSTIC_VIEW_HIDDEN,(v->repair_phase==2 || v->repair_phase==4)?v->repair_bytes:v->export_mode?v->processed:selecting_files(v)?0u:(v->mode==VET_RDB)?v->bytes/512u:audit_progress(v),
        (v->repair_phase==2 || v->repair_phase==4)?v->repair_size:v->export_mode?v->selected:
        (v->mode==VET_RDB)?v->total_sectors:audit_total(v),view_status(v),v->running,refresh);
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

static int choose_target(VetWindow *v,const char *label) {
    if(!v->w || !AslBase || !v->source_lock)return 0;
    struct FileRequester *f=AllocAslRequestTags(ASL_FileRequest,TAG_DONE);
    if(!f)return 0;
    int accepted=0;
    /* V37 ASL exposes directory-only and save mode as legacy flags. */
    const int legacy_asl=AslBase->lib_Version<38;
    const int ok=AslRequestTags(f,ASLFR_Window,(ULONG)v->w,
        ASLFR_TitleText,(ULONG)label,ASLFR_PositiveText,(ULONG)DOLLY_TEXT(USE),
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
            dolly_amiga_easy_request(v->w,v->mode==VET_HISTORY?DOLLY_TEXT(VET_UNDELETE_TARGET):DOLLY_TEXT(VET_EXPORT_TARGET),
                                     DOLLY_TEXT(VET3_EXISTING_DIR),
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

/* Keep the exact display path and the selected metadata separate from
 * a width-dependent ListView caption. Prefer the leaf and its nearest
 * directory; if the leaf alone is too wide, keep both its ends so an
 * extension or version suffix remains visible. Called with gadgets detached. */
static void fit_unformat_pick_labels(VetWindow *v,struct RastPort *rp,LONG pixels) {
    for(unsigned i=0;i<v->file_count;++i) {
        VetPickRow *r=&v->files[i];
        free(r->compact);r->compact=NULL;
        char *label=r->label;
        r->node.ln_Name=label;
        if(!label || pixels<=0)continue;
        const size_t n=strlen(label),mark=!strncmp(label,"[-] ",4u)?4u:0u;
        if(TextLength(rp,label,(ULONG)n)<=pixels)continue;
        const char *path=label+mark,*slash=strrchr(path,'/');
        const char *leaf=slash?slash+1:path;
        const size_t leaf_n=strlen(leaf);
        char *caption=malloc(n+5u);
        if(!caption)continue;
        memcpy(caption,label,mark);
        const char *start=leaf;
        if(slash && TextLength(rp,label,(ULONG)mark)+TextLength(rp,".../",4u)+
                    TextLength(rp,(STRPTR)leaf,(ULONG)leaf_n)<=pixels) {
            /* Use available space for as much of the nearest directory
             * and filename as will fit. Never hide the end of the leaf. */
            while(start>path+1u && TextLength(rp,label,(ULONG)mark)+TextLength(rp,".../",4u)+
                         TextLength(rp,(STRPTR)(start-1),(ULONG)strlen(start-1))<=pixels)--start;
            memcpy(caption+mark,".../",4u);
            strcpy(caption+mark+4u,start);
        } else {
            const LONG room=pixels-TextLength(rp,label,(ULONG)mark)-TextLength(rp,"...",3u);
            size_t head=0,tail=0;
            if(room<=0 || leaf_n<4u) {free(caption);continue;}
            while(tail<leaf_n/2u && TextLength(rp,(STRPTR)(leaf+leaf_n-tail-1u),(ULONG)(tail+1u))<=room/2)
                ++tail;
            while(head+tail+3u<n-mark && head+tail<leaf_n &&
                  TextLength(rp,(STRPTR)leaf,(ULONG)(head+1u))+
                  TextLength(rp,(STRPTR)(leaf+leaf_n-tail),(ULONG)tail)<=room)++head;
            memcpy(caption+mark,leaf,head);
            memcpy(caption+mark+head,"...",3u);
            memcpy(caption+mark+head+3u,leaf+leaf_n-tail,tail+1u);
        }
        r->compact=caption;
        r->node.ln_Name=caption;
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
    if(!twice || (!v->rebuild_choices && !row->item->recoverable))return;
    if(v->review_rows && reviewing_unformat(v) &&
        dolly_unformat_preview_choose(v->review_rows,v->file_count,(size_t)(row-v->files),!row->picked)
           !=DOLLY_UNFORMAT_SELECT_OK) {
        dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET_SELECT_CONFLICT),
            DOLLY_TEXT(VET3_PATH_CONFLICT),
            "OK",NULL,NULL);
        return;
    }
    for(unsigned i=0;i<2;++i)
        GT_SetGadgetAttrs(v->pick_list[i],v->w,NULL,GTLV_Labels,(ULONG)~0UL,TAG_DONE);
    row->picked^=1u;
    const uint64_t bytes=v->rebuild_choices?v->rebuild_choices[row->choice_index].bytes:row->item->size;
    if(row->picked){++v->selected;v->selected_bytes+=bytes;}
    else {--v->selected;v->selected_bytes-=bytes;}
    build_pick_lists(v);
    const Tag clear_highlight=GadToolsBase->lib_Version>=39?GTLV_Selected:TAG_IGNORE;
    for(unsigned i=0;i<2;++i)
        GT_SetGadgetAttrs(v->pick_list[i],v->w,NULL,GTLV_Labels,(ULONG)&v->pick_rows[i],
                          clear_highlight,(ULONG)~0UL,TAG_DONE);
    GT_SetGadgetAttrs(v->recover,v->w,NULL,GA_Disabled,(ULONG)(!v->selected || (!reviewing_unformat(v) && !AslBase)),TAG_DONE);
    v->changed=1;
}

typedef struct VetDraftCount { unsigned files,dirs; } VetDraftCount;
static int count_unformat_node(void *ctx,const char *path,size_t len,
                               const DollyUnformatFile *file) {
    VetDraftCount *count=ctx;
    (void)path;(void)len;
    if(file)++count->files;
    else ++count->dirs;
    return 1;
}

static unsigned selected_empty_files(const VetWindow *v) {
    unsigned empty=0;
    for(unsigned i=0;i<v->file_count;++i)
        if(v->files[i].picked && !v->files[i].item->size)++empty;
    return empty;
}

static int can_unformat_local(const VetWindow *v,unsigned empty) {
    const uint32_t type=v->history_layout.dos_type;
    return (v->restart_preview?v->restart_local:v->unformat_scope!=NULL) && v->selected &&
        dolly_unformat_selective_staged_type(type) &&
        (!(type&1u) || empty==v->selected);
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
            if(dolly_amiga_easy_request(v->w,reviewing_unformat(v)?DOLLY_TEXT(VET_ABORT_UNFORMAT):DOLLY_TEXT(VET_ABORT_UNDELETE),
                reviewing_unformat(v)?DOLLY_TEXT(VET2_DISCARD_DRAFT):
                DOLLY_TEXT(VET2_ABORT_UNDELETE_PROMPT),
                DOLLY_TEXT(VET3_YES),DOLLY_TEXT(VET3_NO),NULL)==1) {
                v->close_now=1;
                break;
            }
        } else if(cls==IDCMP_CLOSEWINDOW || (cls==IDCMP_GADGETUP && id==VET_HIDE)) {
            if(v->running)close_view(v);
            else if(!v->vet_session || dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET_DISCARD_UNDO),
                DOLLY_TEXT(VET2_NO_JOURNAL_UNDO),
                DOLLY_TEXT(VET3_CLOSE_ANYWAY),DOLLY_TEXT(VET3_STAY_OPEN),NULL)==1)v->close_now=1;
            break;
        } else if(cls==IDCMP_GADGETUP && id==VET_STOP && v->running) {
            if((v->mode==VET_RDB)){v->paused=!v->paused;resize=1;}
            else v->stop_now=1;
        } else if(cls==IDCMP_GADGETUP && id==VET_STOP && v->mode==VET_RDB && v->reached_end && (v->source_lock || v->recovery_file || v->recovery_disk) && !v->running)
            v->rdb_action=1;
        else if(!resize && !v->detached && cls==IDCMP_GADGETUP &&
                id==VET_REPAIR && !v->running && v->repair_available)v->repair_requested=1;
        else if(!resize && !v->detached && cls==IDCMP_GADGETUP && id==VET_SFS_EXPORT &&
                !v->running && !v->sfs_modal)v->sfs_requested=1;
        else if(cls==IDCMP_GADGETUP && id==VET_SAVE && !v->running && !v->sfs_modal)save_log(v);
        else if(!resize && !v->detached && selecting_files(v) && cls==IDCMP_GADGETUP) {
            if(id==VET_FOUND || id==VET_SELECTED)
                pick_click(v,id==VET_SELECTED,code,sec,micros);
            else if(id==VET_UNDELETE && v->selected) {
                v->last_clicked=NULL;
                if(v->rebuild_choices)v->rebuild_picked=1;
                else if(reviewing_unformat(v)) {
                    VetDraftCount count={0};
                    char preview[310];
                    if(dolly_unformat_draft(v->review_rows,v->file_count,count_unformat_node,&count) &&
                       count.files==v->selected)
                        snprintf(preview,sizeof(preview),
                            DOLLY_FORMAT(VETRC_DRAFT_PREVIEW,"Draft: files %u, folders %u.\n"
                                         "The right-hand list shows the selected versions.\n%s"),
                            count.files,count.dirs,
                            DOLLY_TEXT(VET2_HISTORICAL_NOT_VERIFIED));
                    else
                        snprintf(preview,sizeof(preview),"%s",DOLLY_TEXT(VETRC_DRAFT_INCONSISTENT));
                    const unsigned empty=selected_empty_files(v);
                    const int can_export=!empty && !v->restart_preview && v->vet_disk_reader && AslBase &&
                        count.files==v->selected;
                    const int can_local=can_unformat_local(v,empty) && count.files==v->selected;
                    const int can_verify=(can_local || can_export || (!empty && v->restart_preview && AslBase &&
                        dolly_unformat_selective_type(v->history_layout.dos_type) &&
                        count.files==v->selected)) && dolly_unformat_selective_native_apply_type(v->history_layout.dos_type) &&
                        v->selected<=DOLLY_UNFORMAT_FFS_SELECT_MAX_FILES;
                    if(empty && !can_local) {
                        if((v->history_layout.dos_type&1u) && empty!=v->selected)
                            snprintf(preview,sizeof(preview),"%s",DOLLY_TEXT(VETRC_DRAFT_EMPTY_SEPARATE));
                        else
                            snprintf(preview,sizeof(preview),"%s",DOLLY_TEXT(VETRC_DRAFT_EMPTY_IN_PLACE));
                    }
                    else if(v->restart_preview)
                        strncat(preview,can_local?DOLLY_TEXT(VETRC_DRAFT_ABRT):
                                can_verify?DOLLY_TEXT(VETRC_DRAFT_REFERENCE):
                                DOLLY_TEXT(VETRC_DRAFT_NO_WRITE),sizeof(preview)-strlen(preview)-1u);
                    const LONG choice=!can_export && can_verify?
                        dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET_PREVIEW),preview,
                            DOLLY_TEXT(VET3_VERIFY),DOLLY_TEXT(VET3_BACK),NULL):
                        can_export?dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET_PREVIEW),preview,
                            DOLLY_TEXT(VET_SAVE_NEW_HDF),can_verify?DOLLY_TEXT(VET3_VERIFY):DOLLY_TEXT(VET3_BACK),can_verify?DOLLY_TEXT(VET3_BACK):NULL):
                        dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET_PREVIEW),preview,"OK",NULL,NULL);
                    if(choice==1 && can_export)v->export_requested=1;
                    else if(choice==(can_export?2:1) && can_verify)v->verify_selection_requested=1;
                } else
                if((!(v->history_layout.dos_type&1u) ||
                    dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET3_WARN_UNDELETE),
                        DOLLY_TEXT(VET3_FFS_UNVERIFIED),
                        DOLLY_TEXT(DIALOG_CONTINUE),DOLLY_TEXT(VET_CANCEL),NULL)==1) && choose_target(v,DOLLY_TEXT(VET_UNDELETE_PICK_DEST)))v->export_requested=1;
            }
        }
        else if(!resize && id==VET_SCROLL && !v->detached) {
            const unsigned last=last_top(v);
            v->top=code>last?last:code;
            v->scroll_top=v->top;
            v->changed=1;
        }
        if(v->close_now || v->export_requested || v->verify_selection_requested ||
           v->rebuild_picked || (v->stop_now && v->running))break;
    }
    if(v->w && resize && !v->close_now) {
        if(!layout(v)) {
            if((v->mode!=VET_RDB)){v->stop_now=1;v->close_now=1;}
            close_view(v);
        } else v->changed=1;
    }
    if(!v->rebuild_choices)pump_parent(v);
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
#ifdef DOLLY_VET_MEMORY_QA
    if(v->sample_fast) {
        const ULONG now=AvailMem(MEMF_FAST);
        if(now<v->fast_minimum)v->fast_minimum=now;
    }
#endif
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
    int unavailable;
} VetPartitionRow;

static VET_UI_SIZE int pick_vet_rows_alt(VetWindow *v,VetPartitionRow *items,unsigned count,
                         const char *title,const char *action,int multiple,int review,const char *alt,int fixed_columns,struct Window *parent) {
    struct Window *w=NULL;
    struct Gadget *gadgets=NULL,*last,*scan,*listview;
    struct TextFont *font=dolly_amiga_font(0);
    DollyWindowFit fit={0};
    int use_topaz=0,displayed=0;
    APTR visual=NULL;
    struct NewGadget ng={0};
    struct List rows;
    int result=-2,selected=-1,done=0;
    uint32_t mask=0;
    if(multiple && (!count || count>=32u))goto out;
    if(v) {
        pump(v);
        if(v->stop_now || v->close_now){result=-1;goto out;}
        parent=v->parent;
    }
    if(!items || !parent)goto out;
    if(v)draw(v,0);
    NewList(&rows);
    for(unsigned i=0;i<count;++i) {
        items[i].node.ln_Name=items[i].text;
        AddTail(&rows,&items[i].node);
    }
    struct Screen *screen=parent->WScreen;
    struct RastPort measure=screen->RastPort;
measure_picker:
    SetFont(&measure,font);
    const LONG row=measure.TxHeight+6L,cancel_w=dolly_amiga_dialog_button_width(&measure,DOLLY_TEXT(VET_CANCEL));
    const LONG action_w=dolly_amiga_dialog_button_width(&measure,action);
    const LONG button_w=cancel_w>action_w?cancel_w:action_w;
    const LONG max_width=screen->Width-24L;
    LONG width=max_width<520?max_width:520;
    struct TextAttr *button_font=use_topaz?dolly_amiga_topaz_attr():dolly_amiga_text_attr(0);
    struct TextAttr *list_font=button_font;
    const LONG height=156L+4L*(row-14);
    const LONG alt_w=alt?dolly_amiga_dialog_button_width(&measure,alt):0;
    LONG required_w=2*button_w+28+screen->WBorLeft+screen->WBorRight;
    if(alt)required_w+=alt_w+14L;
    if(fixed_columns) {
        struct TextFont *fixed=use_topaz?dolly_amiga_topaz():dolly_amiga_font(1);
        list_font=use_topaz?dolly_amiga_topaz_attr():dolly_amiga_text_attr(1);
        if(!fixed)goto out;
        SetFont(&measure,fixed);
        LONG widest=0;
        for(unsigned i=0;i<count;++i) {
            const LONG pixels=TextLength(&measure,items[i].text,(ULONG)strlen(items[i].text));
            if(pixels>widest)widest=pixels;
        }
        const LONG needed=widest+screen->WBorLeft+screen->WBorRight+50;
        if(required_w<needed)required_w=needed;
    }
    if(!dolly_amiga_window_fits(&fit,required_w,height,max_width,
                               (LONG)screen->Height-screen->BarHeight-3)) {
        if(!use_topaz && dolly_amiga_topaz()) {
            font=dolly_amiga_topaz();
            use_topaz=1;
            goto measure_picker;
        }
        goto out;
    }
    if(width<required_w)width=required_w;
    /* The log can be hidden while this modal picker remains open. */
    visual=GetVisualInfo(screen,TAG_DONE);
    if(!visual)goto out;
    w=OpenWindowTags(NULL,WA_PubScreen,(ULONG)screen,
        WA_Title,(ULONG)title,WA_Width,(ULONG)width,WA_Height,(ULONG)height,
        WA_Left,(ULONG)((screen->Width-width)/2),WA_Top,(ULONG)screen->BarHeight+3UL,
        WA_CloseGadget,TRUE,WA_DragBar,TRUE,DOLLY_WINDOW_FRAME,WA_SmartRefresh,TRUE,WA_Activate,TRUE,
        WA_IDCMP,LISTVIEWIDCMP|BUTTONIDCMP|IDCMP_CLOSEWINDOW|IDCMP_REFRESHWINDOW,TAG_DONE);
    if(!w)goto out;
    SetFont(w->RPort,font);
    last=CreateContext(&gadgets);
    if(!last)goto out;
    ng.ng_VisualInfo=visual;ng.ng_TextAttr=list_font;
    const LONG left=w->BorderLeft+10,right=w->Width-w->BorderRight-10;
    const LONG top=w->BorderTop+5,footer=w->Height-w->BorderBottom-row-7;
    ng.ng_LeftEdge=(WORD)left;ng.ng_TopEdge=(WORD)top;
    ng.ng_Width=(WORD)(right-left);ng.ng_Height=(WORD)(footer-top-5);
    ng.ng_GadgetID=VET_PARTITIONS;
    last=CreateGadget(LISTVIEW_KIND,last,&ng,GTLV_Labels,(ULONG)&rows,
        GTLV_ReadOnly,(ULONG)review,GTLV_ShowSelected,(ULONG)NULL,GTLV_Selected,(ULONG)~0UL,TAG_DONE);
    if(!last)goto out;
    listview=last;
    ng.ng_TextAttr=button_font;
    ng.ng_LeftEdge=(WORD)(right-2*button_w-6);
    ng.ng_TopEdge=(WORD)footer;
    ng.ng_Width=(WORD)button_w;
    ng.ng_Height=(WORD)row;
    ng.ng_GadgetID=VET_SCAN;ng.ng_GadgetText=(STRPTR)action;
    scan=last=CreateGadget(BUTTON_KIND,last,&ng,GA_Disabled,(ULONG)!review,TAG_DONE);
    if(!last)goto out;
    ng.ng_LeftEdge=(WORD)(right-button_w);
    ng.ng_GadgetID=VET_CANCEL;ng.ng_GadgetText=(STRPTR)DOLLY_TEXT(VET_CANCEL);
    last=CreateGadget(BUTTON_KIND,last,&ng,TAG_DONE);
    if(!last)goto out;
    if(alt) {
        ng.ng_LeftEdge=(WORD)left;ng.ng_Width=(WORD)alt_w;
        ng.ng_GadgetID=VET_REPAIR;ng.ng_GadgetText=(STRPTR)alt;
        last=CreateGadget(BUTTON_KIND,last,&ng,TAG_DONE);
        if(!last)goto out;
    }
    displayed=1;
    dolly_amiga_dialog_panel(w,visual,left-4,footer-3,right-left+8,row+6);
    AddGList(w,gadgets,(ULONG)-1,-1,NULL);
    RefreshGList(gadgets,w,NULL,-1);
    GT_RefreshWindow(w,NULL);
    while(!done) {
        struct IntuiMessage *m;
        dolly_amiga_frame_wait((1UL<<w->UserPort->mp_SigBit)|(v?view_signals(v):0));
        if(v) {
            pump(v);
            if(v->stop_now || v->close_now){result=-1;break;}
            if(v->changed)draw(v,0);
        }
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
            else if(alt && id==VET_REPAIR){result=-3;done=1;}
            else if(id==VET_PARTITIONS && !review && (unsigned)code<count) {
                if(multiple) {
                    const uint32_t bit=UINT32_C(1)<<code;
                    mask^=bit;
                    GT_SetGadgetAttrs(listview,w,NULL,GTLV_Labels,(ULONG)-1,TAG_DONE);
                    items[code].text[1]=(mask&bit)?'x':' ';
                    /* Reveal the changed row without pinning every click to
                     * the top of the list. */
                    GT_SetGadgetAttrs(listview,w,NULL,GTLV_Labels,(ULONG)&rows,
                                      GTLV_Selected,(ULONG)code,TAG_DONE);
                } else selected=items[code].unavailable?-1:(int)code;
                GT_SetGadgetAttrs(scan,w,NULL,GA_Disabled,multiple?!mask:selected<0,TAG_DONE);
            } else if(id==VET_SCAN && (review || (multiple?mask!=0:selected>=0))){
                result=review?0:multiple?(int)mask:selected;done=1;
            }
        }
    }
out:
    if(w)dolly_amiga_frame_close(w);
    if(gadgets)FreeGadgets(gadgets);
    if(visual)FreeVisualInfo(visual);
    if(result==-2 && !displayed && parent)dolly_amiga_window_error(parent,title,&fit,use_topaz);

    return result;
}

static int pick_apple_rows(VetWindow *v,struct Window *parent,const DollyAppleMap *map,
                           const char *action,uint64_t limit) {
    if(!map->count)return -2;
    if(map->count==1)return !limit || dolly_apple_volume_fits_filedisk(map->volumes,limit)?0:-3;
    VetPartitionRow *items=calloc(map->count,sizeof(*items));
    if(!items)return -2;
    const unsigned name_width=dolly_apm_display_name_width(map);
    unsigned usable=0;
    for(unsigned i=0;i<map->count;++i) {
        const DollyAppleVolume *part=&map->volumes[i];
        char amount[40];
        dolly_format_block_amount(amount,part->bytes/512u,512u);
        char *capacity=strchr(amount,'(');
        if(capacity) {
            ++capacity;
            char *end=strchr(capacity,')');
            if(end)*end=0;
        } else capacity=amount;
        dolly_apm_display_row(items[i].text,sizeof(items[i].text),part,name_width,capacity);
        items[i].unavailable=limit && !dolly_apple_volume_fits_filedisk(part,limit);
        usable+=!items[i].unavailable;
    }
    const int selected=usable?pick_vet_rows_alt(v,items,map->count,
        DOLLY_TEXT(VETRC_PICK_APM),action,0,0,NULL,1,parent):-3;
    free(items);
    return selected;
}

int dolly_amiga_pick_apple_volume(struct Window *parent,const DollyAppleMap *map,uint64_t limit) {
    return pick_apple_rows(NULL,parent,map,DOLLY_TEXT(USE),limit);
}

static int pick_vet_rows(VetWindow *v,VetPartitionRow *items,unsigned count,
                         const char *title,const char *action,int multiple,int review) {
    return pick_vet_rows_alt(v,items,count,title,action,multiple,review,NULL,0,NULL);
}

static int pick_partition(void *ctx,const DollyVetPartition *choices,unsigned count) {
    VetWindow *v=ctx;
    VetPartitionRow *items=calloc(count,sizeof(*items));
    if(!items)return -2;
    int has_other_fs=0;
    const unsigned unavailable=v->mode==VET_HISTORY?0u:
        (dolly_amiga_operation_status(DOLLY_OPERATION_OFS_FFS_VET)?1u:0u) |
        (dolly_amiga_operation_status(DOLLY_OPERATION_SFS_VET)?2u:0u) |
        (dolly_amiga_operation_status(DOLLY_OPERATION_PFS_VET)?4u:0u);
    for(unsigned i=0;i<count;++i) {
        const uint32_t family=choices[i].layout.dos_type>>8;
        const int sfs=family==UINT32_C(0x534653),pfs=family==UINT32_C(0x504653);
        has_other_fs|=sfs || pfs;
        char sectors[21];
        dolly_surface_log_decimal(sectors,choices[i].layout.length/512u);
        items[i].unavailable=(unavailable&(sfs?2u:pfs?4u:1u))!=0;
        if(items[i].unavailable) {
            const uint32_t module=dolly_amiga_vet_plugin_id(choices[i].layout.dos_type);
            snprintf(items[i].text,sizeof(items[i].text),DOLLY_FORMAT(VETRC_PICK_NEEDS,"#%u %.22s [requires %s]"),
                     choices[i].number,choices[i].name,dolly_amiga_operation_filename(module));
            continue;
        }
        snprintf(items[i].text,sizeof(items[i].text),DOLLY_FORMAT(VETRC_PICK_PART_CAPACITY,"#%u %s  %s/%u  %s sect."),
                 choices[i].number,choices[i].name[0]?choices[i].name:DOLLY_TEXT(VET_RDB_UNNAMED),
                 sfs?"SFS":pfs?"PFS":"DOS",(unsigned)(choices[i].layout.dos_type&255u),sectors);
    }
    const int result=pick_vet_rows(v,items,count,
        has_other_fs?DOLLY_TEXT(VETRC_PICK_FS):DOLLY_TEXT(VETRC_PICK_OFS),DOLLY_TEXT(VETRC_PICK_SCAN),0,0);
    free(items);
    if(result==-1)v->stop_now=1;
    if(result==-2)add_line(v,DOLLY_VET_ISSUE,DOLLY_VET_NO_BLOCK,DOLLY_TEXT(VETRC_PICK_FAILED));
    return result;
}

static VET_UI_SIZE void close_view(VetWindow *v) {
    if(v->w) {
        v->saved_x=v->w->LeftEdge;v->saved_y=v->w->TopEdge;
        v->saved_width=v->w->Width;v->saved_height=v->w->Height;
        dolly_amiga_frame_close(v->w);
        v->w=NULL;
    }
    if(v->gadgets)FreeGadgets(v->gadgets);
    if(v->visual)FreeVisualInfo(v->visual);
    if(v->di)FreeScreenDrawInfo(v->parent->WScreen,v->di);
    v->gadgets=v->scroll=v->recover=NULL;
    v->visual=NULL;v->di=NULL;v->detached=0;
}

static VET_UI_SIZE int layout(VetWindow *v) {
    struct NewGadget ng={0};
    struct Gadget *last;
    const int following=v->top==last_top(v);
    const int selecting=selecting_files(v);
    SetFont(v->w->RPort,v->use_topaz?dolly_amiga_topaz():dolly_amiga_font(0));
    v->h=v->w->RPort->TxHeight;
    v->log_row=(selecting || v->use_topaz)?v->h:dolly_amiga_font(1)->tf_YSize;
    ng.ng_TextAttr=v->use_topaz?dolly_amiga_topaz_attr():dolly_amiga_text_attr(0);
    v->pad=(v->h+1)/2;
    if(v->pad<3)v->pad=3;
    const LONG pad_x=v->di->dri_Resolution.X==v->di->dri_Resolution.Y?2:4;
    v->x=v->w->BorderLeft+pad_x;
    v->right=v->w->Width-v->w->BorderRight-pad_x-1;
    v->y=v->w->BorderTop+v->pad;
    v->log_y=v->y+v->h*2+v->pad;
    v->bar_h=v->h+2*v->pad+2;
    struct RastPort *rp=v->w->RPort;
    const VetFooter footer=vet_footer(v,rp,selecting);
    const LONG count_width=footer_counter_width(v,rp,selecting);
    const LONG recover_x=v->right-footer.dismiss+1;
    const LONG log_x=recover_x-footer.log-6;
    const LONG left_button=selecting?log_x:log_x-footer.action-6;
    const LONG inner_width=v->right-v->x+1;
    const LONG footer_width=footer.group;
    const int own_row=dolly_gui_vet_counter_separate((uint32_t)inner_width,
        (uint32_t)footer_width,(uint32_t)count_width,(uint32_t)v->pad);
    if(own_row<0)return 0;
    const LONG count_row=own_row?v->h+v->pad:0;
    v->controls=v->w->Height-v->w->BorderBottom-2-footer.controls_h;
    v->bar=v->controls-8-v->bar_h-count_row;
    if(selecting) {
        v->bar=v->w->Height-v->w->BorderBottom-2-v->bar_h;
        v->controls=v->bar-8-footer.controls_h;
    }
    v->count_y=own_row?v->controls-count_row:v->controls+(footer.controls_h-v->h)/2;
    v->count_right=own_row?v->right:left_button-v->pad;
    v->log_bottom=(selecting?v->controls-count_row:v->bar)-v->pad-1;
    v->log_right=v->right-VET_LIST_RAIL_WIDTH-1;
    v->visible=(v->log_bottom-v->log_y-2*v->pad)/v->log_row;


    struct Screen *s=v->w->WScreen;
    const LONG min_height=v->w->Height-(v->log_bottom-v->log_y)+
                          (selecting?3*v->h+5:2*v->log_row+2*v->pad);
    LONG min_width=v->w->Width-inner_width+(footer_width>count_width?footer_width:count_width);
    if(selecting) {
        const char *title=DOLLY_TEXT(VET_SELECTED_RECOVERY);
        const LONG list_min=2*(TextLength(rp,(STRPTR)title,strlen(title))+2*v->pad)+
                            v->w->Width-(v->right-v->x+1);
        if(min_width<list_min)min_width=list_min;
    }
    const LONG max_h=(LONG)s->Height-((LONG)s->BarHeight+2);
    if(!dolly_amiga_window_fits(&v->window_fit,min_width>440?min_width:440,
        min_height>165?min_height:165,v->w->Width,v->w->Height) || v->visible<2 ||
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
    v->scroll=v->recover=v->pick_list[0]=v->pick_list[1]=NULL;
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
        if(reviewing_unformat(v))fit_unformat_pick_labels(v,rp,width-VET_LIST_RAIL_WIDTH-8);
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
            ng.ng_GadgetText=NULL;
            last=CreateGadget(LISTVIEW_KIND,last,&ng,GTLV_Labels,(ULONG)&v->pick_rows[i],
                show_highlight,(ULONG)NULL,TAG_DONE);
            if(!last)return 0;
            v->pick_list[i]=last;
        }
        ng.ng_Flags=0;
        last=button(last,&ng,left_button,v->controls,footer.log,footer.controls_h,
                    VET_ABORT,DOLLY_TEXT(VET_ABORT),0);
        if(!last)return 0;
        last=button(last,&ng,recover_x,v->controls,footer.dismiss,footer.controls_h,
                    VET_UNDELETE,reviewing_unformat(v)?DOLLY_TEXT(VET_REVIEW):DOLLY_TEXT(VET_UNDELETE),
                    !v->selected || (!reviewing_unformat(v) && (!AslBase || !v->source_lock)));
        if(!last)return 0;
        v->recover=last;
    } else {
        const int repair=(v->mode==VET_AUDIT || v->mode==VET_VALIDATE || v->mode==VET_UNFORMAT) &&
            !v->running && v->repair_available && (AslBase || (v->native_audit &&
            (v->restore_image_offer || (v->mode==VET_UNFORMAT &&
             dolly_amiga_unformat_reference_selected(v->vet_selected)))));
        const int sfs_export=v->mode==VET_AUDIT && !v->running && AslBase &&
            v->source_lock && v->sfs_catalog && v->sfs_catalog->count;
        last=button(last,&ng,left_button,v->controls,footer.action,footer.controls_h,
                    sfs_export?VET_SFS_EXPORT:repair?VET_REPAIR:VET_STOP,
                    sfs_export?((repair || has_sfs_linked_files(v))?DOLLY_TEXT(VET_ACTIONS):DOLLY_TEXT(VET_EXPORT)):repair?((v->mode==VET_UNFORMAT || v->snapshot_offer)?DOLLY_TEXT(VET_ACTIONS):(v->vet_undo || v->vet_session)?DOLLY_TEXT(VET_UNDO_REPAIR):v->vet_restore_offer?DOLLY_TEXT(VET_RESTORE):DOLLY_TEXT(VET_REPAIR)):
                    (v->mode==VET_RDB)?(!v->running && v->reached_end && (v->source_lock || v->recovery_file || v->recovery_disk)?"RDB...":
                        (v->paused?DOLLY_TEXT(VET_RESUME):DOLLY_TEXT(VET_PAUSE))):DOLLY_TEXT(VET_STOP),
                    !sfs_export && !repair && !v->running && (v->mode!=VET_RDB || !v->reached_end ||
                          !(v->source_lock || v->recovery_file || v->recovery_disk) || !AslBase));
        if(!last)return 0;
        last=button(last,&ng,log_x,v->controls,footer.log,footer.controls_h,VET_SAVE,DOLLY_TEXT(VET_SAVE_LOG),
                     v->running || !AslBase || (!v->source_lock && !v->native_audit));
        if(!last)return 0;
        last=button(last,&ng,recover_x,v->controls,footer.dismiss,footer.controls_h,VET_HIDE,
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

static VET_UI_SIZE int setup_once(VetWindow *v,struct Screen *screen,const char **title,int use_room) {
    const LONG top=(LONG)screen->BarHeight+2;
    const LONG usable=(LONG)screen->Height-top;
    LONG width=v->saved_width?v->saved_width:600;
    LONG height=v->saved_height?v->saved_height:220;
    LONG left=v->saved_width?v->saved_x:8;
    LONG y=v->saved_height?v->saved_y:top;
    struct RastPort metrics;
    InitRastPort(&metrics);
    SetFont(&metrics,v->use_topaz?dolly_amiga_topaz():dolly_amiga_font(0));
    const int selecting=selecting_files(v);
    const VetFooter footer=vet_footer(v,&metrics,selecting);
    const LONG pad_x=4;
    const LONG pad=metrics.TxHeight>5?(metrics.TxHeight+1)/2:3;
    const LONG borders=screen->WBorLeft+screen->WBorRight+2*pad_x;
    const LONG counter=footer_counter_width(v,&metrics,selecting);
    const LONG single_line=borders+footer.group+pad+counter;
    const LONG min_width=borders+(footer.group>counter?footer.group:counter);
    const LONG width_min=min_width>440?min_width:440;
    if(!dolly_amiga_window_fits(&v->window_fit,width_min,165,screen->Width,usable))return 0;
    if(single_line<=screen->Width && width<single_line)width=single_line;
    if(width<min_width)width=min_width;
    if(width>screen->Width)width=screen->Width;
    if(height>usable)height=usable;
    if(use_room){width=screen->Width;height=usable;left=0;y=top;}
    if(left<0 || left+width>screen->Width)left=screen->Width-width;
    if(y<top || y+height>screen->Height)y=top;
    if(width<440 || height<165)return 0;
    v->di=GetScreenDrawInfo(screen);v->visual=GetVisualInfo(screen,TAG_DONE);
    if(!v->di || !v->visual)return 0;
    const ULONG idcmp=IDCMP_GADGETUP|IDCMP_CLOSEWINDOW|IDCMP_REFRESHWINDOW|
        SCROLLERIDCMP|IDCMP_SIZEVERIFY|IDCMP_NEWSIZE|
        ((v->mode==VET_HISTORY || v->rebuild_choices)?LISTVIEWIDCMP:0u);
    const char *unformat_title=v->native_audit?DOLLY_TEXT(VET_TITLE_UNFORMAT_OFS):DOLLY_TEXT(VET_TITLE_UNFORMAT_SFS_PFS);
    if(v->native_audit && dolly_amiga_unformat_reference_selected(v->vet_selected))
        unformat_title=v->vet_selected->selected_rdb_dos_type==UINT32_C(0x50465303)?
            DOLLY_TEXT(VETRC_UNFORMAT_PFS):DOLLY_TEXT(VETRC_UNFORMAT_SFS);
    *title=v->rebuild_choices?v->rebuild_title:
                        (v->mode==VET_RDB)?DOLLY_TEXT(VET_TITLE_RDB):
                        v->mode==VET_HISTORY?DOLLY_TEXT(VET_TITLE_UNDELETE):
                        v->mode==VET_VALIDATE?DOLLY_TEXT(VET_TITLE_VALIDATE):
                        v->mode==VET_UNFORMAT?unformat_title:DOLLY_TEXT(VET_TITLE_VET);
    v->w=OpenWindowTags(NULL,WA_PubScreen,(ULONG)screen,
        WA_Title,(ULONG)*title,
        WA_Width,(ULONG)width,WA_Height,(ULONG)height,WA_Left,(ULONG)left,WA_Top,(ULONG)y,
        WA_CloseGadget,TRUE,WA_DragBar,TRUE,DOLLY_WINDOW_FRAME,
        WA_SizeGadget,TRUE,WA_SizeBBottom,TRUE,
        WA_MinWidth,440UL,WA_MinHeight,165UL,
        WA_MaxWidth,(ULONG)screen->Width,WA_MaxHeight,(ULONG)usable,
        WA_SmartRefresh,TRUE,WA_Activate,TRUE,WA_IDCMP,idcmp,TAG_DONE);
    return v->w && layout(v);
}

static VET_UI_SIZE int setup(VetWindow *v,struct Screen *screen) {
    const char *title=DOLLY_TEXT(VET_TITLE_VET);
    if(setup_once(v,screen,&title,0))return 1;
    const int room=v->window_fit.reason && v->w &&
        v->window_fit.required_width<=screen->Width &&
        v->window_fit.required_height<=screen->Height-screen->BarHeight-2;
    close_view(v);
    if(room) {
        if(setup_once(v,screen,&title,1))return 1;
        close_view(v);
    }
    if(v->window_fit.reason && !v->use_topaz && dolly_amiga_topaz()) {
        v->use_topaz=1;
        if(setup_once(v,screen,&title,1))return 1;
        close_view(v);
    }
    dolly_amiga_window_error(v->parent,title,&v->window_fit,v->use_topaz);
    return 0;
}

typedef struct RecoveryReview {
    VetWindow *view;
    DollyChecksum checksum;
    DollyRdbCandidate *rows;
    unsigned count,capacity;
    int overflow,no_memory;
    char conflict[220];
} RecoveryReview;

static void remember_recovery_candidate(RecoveryReview *review,const DollyRdbCandidate *candidate) {
    if(review->no_memory)return;
    const unsigned limit=DOLLY_RDB_PLACEMENT_MAX_SECTORS;
    if(review->count==limit){review->overflow=1;return;}
    if(review->count==review->capacity) {
        const unsigned doubled=review->capacity?2u*review->capacity:4u;
        const unsigned capacity=doubled<limit?doubled:limit;
        DollyRdbCandidate *rows=realloc(review->rows,capacity*sizeof(*rows));
        if(!rows){review->no_memory=1;return;}
        review->rows=rows;
        review->capacity=capacity;
    }
    review->rows[review->count++]=*candidate;
}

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
    snprintf(line,sizeof(line),DOLLY_FORMAT(VET_RDB_SCAN_RANGE,"DOS/%u start LBA %s, last LBA %s..%s"),
             (unsigned)(c->dos_type&255u),start,minimum,maximum);
    add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
    if(c->relation==DOLLY_CANDIDATE_CONTAINED ||
       c->relation==DOLLY_CANDIDATE_START_INSIDE ||
       c->relation==DOLLY_CANDIDATE_POSSIBLE_OVERLAP) {
        dolly_surface_log_decimal(parent,c->enclosing_lba);
        snprintf(line,sizeof(line),DOLLY_FORMAT(VET_RDB_RELATION,"%s at LBA %s."),
                 c->relation==DOLLY_CANDIDATE_CONTAINED?DOLLY_TEXT(VET_RDB_NESTED):
                 c->relation==DOLLY_CANDIDATE_START_INSIDE?DOLLY_TEXT(VET_RDB_INSIDE):
                 DOLLY_TEXT(VET_RDB_OVERLAP),parent);
        add_line(v,DOLLY_VET_ISSUE,DOLLY_VET_NO_BLOCK,line);
    }
    const DollyRdbPartEvidence *e=&c->part;
    if(e->status==DOLLY_PART_CORROBORATES) {
        snprintf(line,sizeof(line),DOLLY_FORMAT(VET_RDB_SURVIVING_LOG,
                                 "Surviving PART LBA %lu: %.31s, %lu sectors."),
                 (unsigned long)e->descriptor_lba,e->device[0]?e->device:DOLLY_TEXT(VET_RDB_UNNAMED),
                 (unsigned long)e->blocks);
        add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
    }
    if(e->settings_conflict || e->status==DOLLY_PART_CONFLICT) {
        if(e->settings_conflict)snprintf(review->conflict,sizeof(review->conflict),
            DOLLY_FORMAT(VET_RDB_SETTINGS_CONFLICT,
                         "PART LBA %lu conflicts with settings at LBA %lu; volume LBA %s."),
            (unsigned long)e->descriptor_lba,(unsigned long)e->conflicting_settings_lba,start);
        else snprintf(review->conflict,sizeof(review->conflict),
            DOLLY_FORMAT(VET_RDB_GEOMETRY_CONFLICT,
                         "PART LBA %lu conflicts with geometry or DosType; volume LBA %s."),
            (unsigned long)e->descriptor_lba,start);
        add_line(v,DOLLY_VET_ISSUE,DOLLY_VET_NO_BLOCK,review->conflict);
    }
    if(dolly_rdb_candidate_plan_member(c))remember_recovery_candidate(review,c);
}

typedef struct RdbPartDetails {
    char text[672];
} RdbPartDetails;

static const char *describe_part(const DollyWarning *warning,void *context) {
    RdbPartDetails *details=context;
    const DollyRdbCandidate *c=warning->context;
    const DollyRdbPartEvidence *e=&c->part;
    const DollyRdbPartSettings *s=&e->settings;
    char start[21],end[21],boot[11],baud[11],control[10];
    const char *absent=DOLLY_TEXT(VET_RDB_NOT_RECORDED);
    dolly_surface_log_decimal(start,c->start_lba);
    dolly_surface_log_decimal(end,c->start_lba+e->blocks-1u);
    if(s->env_last>=19u)snprintf(boot,sizeof(boot),"%lu",(unsigned long)s->boot_blocks);
    if(s->env_last>=17u)snprintf(baud,sizeof(baud),"%lu",(unsigned long)s->baud);
    if(s->env_last>=18u)snprintf(control,sizeof(control),"$%08lX",(unsigned long)s->control);
    int n=snprintf(details->text,sizeof(details->text),DOLLY_FORMAT(VET_RDB_PART_DETAILS,
        "Read-only draft. No disk or image will be changed.\n"
        "Surviving PART at LBA %lu: %.31s (DOS/%u)\n"
        "Partition LBA %s to %s; cylinders %lu to %lu\n"
        "Geometry: %lu heads x %lu blocks per track\n"
        "Bootable: %s   Automount: %s   BootPri: %ld\n"
        "MaxTransfer: $%08lX   Mask: $%08lX\n"
        "Buffers: %lu   BufMemType: $%08lX   Interleave: %lu\n"
        "Flags: $%08lX   HostID: %lu   DevFlags: $%08lX\n"
        "BootBlocks: %s   Baud: %s   Control: %s%s"),
        (unsigned long)e->descriptor_lba,e->device[0]?e->device:DOLLY_TEXT(VET_RDB_UNNAMED),
        (unsigned)(c->dos_type&255u),start,end,(unsigned long)e->low_cylinder,
        (unsigned long)e->high_cylinder,(unsigned long)e->heads,(unsigned long)e->blocks_per_track,
        (s->part_flags&1u)?DOLLY_TEXT(VET3_YES):DOLLY_TEXT(VET3_NO),
        (s->part_flags&2u)?DOLLY_TEXT(VET3_NO):DOLLY_TEXT(VET3_YES),(long)s->boot_priority,
        (unsigned long)s->max_transfer,(unsigned long)s->mask,(unsigned long)s->buffers,
        (unsigned long)s->buffer_memory,(unsigned long)s->interleave,(unsigned long)s->part_flags,
        (unsigned long)s->host_id,(unsigned long)s->device_flags,
        s->env_last>=19u?boot:absent,s->env_last>=17u?baud:absent,s->env_last>=18u?control:absent,
        (s->env_last>19u || (s->part_flags&~UINT32_C(3)))?DOLLY_TEXT(VET_RDB_EXTRA_FIELDS):"");
    return n>=0 && (size_t)n<sizeof(details->text)?details->text:NULL;
}

static DollyRdbReviewResult review_recovery_parts(VetWindow *v,const DollyRdbSurveyReport *report,
                                                  DollyRdbCandidate *rows,unsigned count) {
    if(!dolly_rdb_review_eligible(report,rows,count))return DOLLY_RDB_REVIEW_BLOCKED;
    RdbPartDetails details;
    DollyWarnings warnings={.window_title=DOLLY_TEXT(VET_RDB_PART_REVIEW_TITLE),
                            .resolve_rows=1,.row_details=describe_part,.row_details_context=&details};
    if(count>DOLLY_WARNING_MAX) {
        warnings.choices=calloc(count,sizeof(*warnings.choices));
        if(!warnings.choices)return DOLLY_RDB_REVIEW_BLOCKED;
        warnings.choice_capacity=count;
    }
    DollyRdbReviewResult result=DOLLY_RDB_REVIEW_BLOCKED;
    for(unsigned i=0;i<count;++i) {
        char label[46];
        const DollyRdbPartEvidence *e=&rows[i].part;
        snprintf(label,sizeof(label),"LBA %lu: %.24s",(unsigned long)e->descriptor_lba,
                 e->device[0]?e->device:DOLLY_TEXT(VET_RDB_UNNAMED));
        DollyWarning *row=dolly_warning_add(&warnings,label,"",DOLLY_TEXT(VET_RDB_PART_USE_IN_DRAFT));
        if(!row)goto done;
        row->context=&rows[i];
    }
    pump(v);
    wait_if_paused(v);
    if(v->stop_now || v->close_now) {result=DOLLY_RDB_REVIEW_DECLINED;goto done;}
    draw(v,0);
    const int choice=dolly_warnings_review(v->w?v->w:v->parent,&warnings);
    pump(v);
    if(v->stop_now || v->close_now || choice==0)result=DOLLY_RDB_REVIEW_DECLINED;
    else if(choice==1)result=DOLLY_RDB_REVIEW_APPROVED;
done:
    dolly_warnings_clear(&warnings);
    free(warnings.choices);
    return result;
}

/* Keep the plugin diagnostics and the native operation ABI untouched. */
static const char *rdb_draft_diagnostic(const char *original) {
    static const DollyMessage known[]={
        DOLLY_MSG_VET_RDB_DRAFT_NEEDS_PLAN,DOLLY_MSG_VET_RDB_DRAFT_SOURCE_CHANGED,
        DOLLY_MSG_VET_RDB_DRAFT_NAME_COLLISION,DOLLY_MSG_VET_RDB_DRAFT_ALLOC
    };
    for(unsigned i=0;i<sizeof(known)/sizeof(known[0]);++i) {
        const char *localized=dolly_amiga_text_if_english(known[i],original);
        if(localized)return localized;
    }
    return original;
}

static void run_recovery(VetWindow *v,DollyBlockSource *source,uint64_t size) {
    v->result_level=DOLLY_VET_LIMIT;
    unsigned char head[12];
    const DollyBlockReadResult first=dolly_block_read(source,0,head,sizeof(head));
    if(first.status!=DOLLY_BLOCK_OK || first.bytes_read!=sizeof(head)) {
        v->result=DOLLY_TEXT(VET_RDB_HEADER_UNREADABLE);return;
    }
    if(memcmp(head,"FORM",4)==0 && memcmp(head+8,"DOLY",4)==0) {
        v->result=DOLLY_TEXT(VET_RDB_PLAIN_IMAGE);return;
    }
    if(size%512u) {
        add_line(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,
                 DOLLY_TEXT(VET_RDB_PARTIAL_SECTOR));
        v->result=DOLLY_TEXT(VET_RDB_NO_DRAFT_INCOMPLETE);
        return;
    }
    v->total_sectors=size/512u;
    if(v->total_sectors>=UINT64_C(10000000) && !layout(v)) {
        v->result=DOLLY_TEXT(VET_RDB_COUNTER_NO_ROOM);
        return;
    }
    RecoveryReview review={.view=v};
    v->result=DOLLY_TEXT(VET_RDB_SCAN_METADATA);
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
    DollyRdbSurveyReport r={0};
    const DollyRdbScanRequest scan={source,0,v->total_sectors,&hooks,observe_recovery,&r};
    if(!dolly_amiga_operation_call(v->operation_segment,v->operation_offset,DOLLY_RDB_OP_SCAN,&scan,NULL)) {
        free(snapshot);free(review.rows);
        v->result=DOLLY_TEXT(VET_RDB_SCAN_PLUGIN_FAILED);
        return;
    }
    v->bytes=r.sectors_scanned*512u;
    v->reached_end=r.relationships_checked;
    pump(v);
    wait_if_paused(v);
    if(r.status==DOLLY_SURVEY_STOPPED || v->stop_now) {
        v->result=DOLLY_TEXT(VET_RDB_NO_DRAFT_STOPPED);
        v->result_level=DOLLY_VET_INFO;
    } else if(r.status!=DOLLY_SURVEY_COMPLETE || !r.relationships_checked) {
        v->result=DOLLY_TEXT(VET_RDB_NO_DRAFT_INCOMPLETE);
    } else if(review.no_memory) {
        v->result=DOLLY_TEXT(VET_RDB_PART_MEMORY);
        add_line(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,DOLLY_TEXT(VET_RDB_PART_NO_DRAFT));
    } else if(r.plan.flags || review.overflow) {
        v->result=DOLLY_TEXT(VET_RDB_PART_UNRESOLVED);
        if(r.part_matches || review.conflict[0])
            dolly_warnings_note(v->w?v->w:v->parent,DOLLY_TEXT(VET3_WARN_PART),
                DOLLY_TEXT(VET3_DRAFT_BLOCKED),DOLLY_TEXT(VET3_PLAN_CONFLICTS),
                review.conflict,NULL,NULL);
    } else {
        v->result=DOLLY_TEXT(VET_RDB_PART_CURRENT);
        const DollyRdbReviewResult used=review_recovery_parts(v,&r,review.rows,review.count);
        if(used==DOLLY_RDB_REVIEW_APPROVED) {
            v->result=r.plan.placement.flags?DOLLY_TEXT(VET_RDB_DRAFT_PLACEMENT_BLOCKED):
                                             DOLLY_TEXT(VET_RDB_DRAFT_ACCEPTED);
            for(unsigned i=0;i<review.count;++i) {
                const DollyRdbPartEvidence *e=&review.rows[i].part;
                char line[LOG_COLS];
                snprintf(line,sizeof(line),DOLLY_FORMAT(VET_RDB_DRAFT_PART_LOG,
                         "Draft uses PART LBA %lu: %.31s, MaxTransfer $%08lX, Mask $%08lX."),
                         (unsigned long)e->descriptor_lba,e->device,
                         (unsigned long)e->settings.max_transfer,(unsigned long)e->settings.mask);
                add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
            }
            if(!r.plan.placement.flags)v->result_level=DOLLY_VET_INFO;
            if(r.plan.placement.flags)
                add_line(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,DOLLY_TEXT(VET_RDB_DRAFT_PLACEMENT_NONE));
            else {
                char line[LOG_COLS];
                for(unsigned i=0;i<r.plan.placement.count;++i) {
                    snprintf(line,sizeof(line),DOLLY_FORMAT(VET_RDB_DRAFT_PROPOSED,
                             "Proposed %s sector LBA %u (not written)."),
                             i?"PART":"RDSK",r.plan.placement.sector[i]);
                    add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
                }
                const char *why=DOLLY_TEXT(VET_RDB_DRAFT_CAPTURE);
                if(snapshot) {
                    const DollyRdbDraftRequest request={source,snapshot,captured,&r,review.rows,
                                                        review.count,&v->draft,&why};
                    if(!dolly_amiga_operation_call(v->operation_segment,v->operation_offset,
                                                   DOLLY_RDB_OP_DRAFT,&request,NULL))
                        why=DOLLY_TEXT(VET_RDB_DRAFT_PLUGIN);
                    else if(why)why=rdb_draft_diagnostic(why);
                    else if(!dolly_rdb_rebuild_validate(&v->draft,source,snapshot,captured,
                                                         &r,review.rows,review.count))
                        why=DOLLY_TEXT(VET_RDB_DRAFT_VERIFY);
                }
                if(why) {
                    dolly_rdb_rebuild_free(&v->draft);
                    v->result_level=DOLLY_VET_LIMIT;
                    add_line(v,DOLLY_VET_ISSUE,DOLLY_VET_NO_BLOCK,why);
                }
                else {
                    v->recovery_fingerprint=dolly_checksum_final(&review.checksum);
                    add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,DOLLY_TEXT(VET_RDB_DRAFT_ACTION_HINT));
                }
            }
        } else if(used==DOLLY_RDB_REVIEW_DECLINED) {
            v->result=DOLLY_TEXT(VET_RDB_PART_DECLINED);
            v->result_level=DOLLY_VET_INFO;
        } else v->result=DOLLY_TEXT(VET_RDB_PART_UNAVAILABLE);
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
    snprintf(line,sizeof(line),DOLLY_FORMAT(UNDL_FILE_LEAD,"File lead: \"%.45s\" (%lu bytes)"),c->name,(unsigned long)c->size);
    add_line(v,DOLLY_VET_INFO,c->header,line);
    snprintf(line,sizeof(line),DOLLY_FORMAT(UNDL_CURRENT,"  Current: %lu metadata, %lu live data, %lu other allocated"),
             (unsigned long)c->current_metadata,(unsigned long)c->current_data,
             (unsigned long)c->allocated_unattributed);
    add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
    snprintf(line,sizeof(line),DOLLY_FORMAT(UNDL_FREE,"  Free: %lu OFS match, %lu unverified"),
             (unsigned long)c->ofs_verified,(unsigned long)(c->free_blocks-c->ofs_verified));
    add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
}

static void free_pick_rows(VetWindow *v) {
    for(unsigned i=0;i<v->file_count;++i) {
        free(v->files[i].compact);free(v->files[i].label);
    }
    if(v->review_paths)for(unsigned i=0;i<v->file_count;++i)free(v->review_paths[i]);
    free(v->review_paths);v->review_paths=NULL;
    free(v->files);v->files=NULL;v->file_count=0;v->last_clicked=NULL;
    free(v->review_rows);v->review_rows=NULL;
    free(v->review_files);v->review_files=NULL;
    v->selected=0;v->selected_bytes=0;
}

static const char *history_name_component(const DollyVetUndeleteRow *r,
    const DollyUnformatName *names,unsigned limit,int show_file,char alias[DOLLY_UNFORMAT_NAME_MAX+1]) {
    const unsigned number=names && (show_file || r->kind!=DOLLY_VET_UNDELETE_FILE)?
                          names[r->index].number:0;
    if(!number)return r->name;
    return dolly_unformat_version_name(alias,DOLLY_UNFORMAT_NAME_MAX+1,r->name,
                                       number,limit)>=0?alias:NULL;
}

/* Shared full-path construction. File numbers are only display labels. */
static char *history_pick_path(const DollyVetUndeleteRow *row,
    const DollyUnformatName *names,unsigned limit,int show_file,unsigned prefix) {
    size_t size=prefix+1u;
    char alias[DOLLY_UNFORMAT_NAME_MAX+1];
    for(const DollyVetUndeleteRow *r=row;r;r=r->parent) {
        const char *part=history_name_component(r,names,limit,show_file,alias);
        if(!part)return NULL;
        size+=strlen(part)+(r!=row);
    }
    char *path=malloc(size);
    if(!path)return NULL;
    char *end=path+size-1u;
    *end=0;
    for(const DollyVetUndeleteRow *r=row;r;r=r->parent) {
        if(r!=row)*--end='/';
        const char *part=history_name_component(r,names,limit,show_file,alias);
        if(!part){free(path);return NULL;}
        const size_t len=strlen(part);
        end-=len;memcpy(end,part,len);
    }
    if(prefix)memcpy(path,"[-] ",prefix);
    return path;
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
        char *path=history_pick_path(r,NULL,0,0,r->recoverable?0u:4u);
        if(!path){free_pick_rows(v);return 0;}
        VetPickRow *file=&v->files[v->file_count++];
        file->item=r;file->label=file->node.ln_Name=path;
    }
    build_pick_lists(v);
    return 1;
}

static DollyUnformatDate unformat_row_date(VetWindow *v,DollyBlockSource *source,
                                         const DollyVetUndeleteRow *r) {
    unsigned char sector[512];
    const uint64_t relative=(uint64_t)r->block*512u;
    if(relative<v->history_layout.length &&
       dolly_block_read(source,v->history_layout.start+relative,sector,sizeof(sector)).status==DOLLY_BLOCK_OK) {
        if(r->kind==DOLLY_VET_UNDELETE_DIRECTORY)
            return dolly_unformat_ffs_directory_date(sector,v->history_layout.dos_type,r->block);
        return dolly_unformat_ffs_display_date(sector,v->history_layout.dos_type,r->block);
    }
    return (DollyUnformatDate){-1,0,0};
}

static int prepare_unformat_review(VetWindow *v,DollyBlockSource *source) {
    const unsigned n=v->file_count, rows=dolly_vet_undelete_tree_rows(v->tree);
    if(!n)return 1;
    const unsigned variant=v->history_layout.dos_type&255u;
    const unsigned limit=dolly_unformat_ffs_name_limit(v->history_layout.dos_type);
    VetPickRow *sorted=calloc(n,sizeof(*sorted));
    DollyUnformatName *names=calloc(rows,sizeof(*names));
    v->review_paths=calloc(n,sizeof(*v->review_paths));
    v->review_files=calloc(n,sizeof(*v->review_files));
    v->review_rows=calloc(n,sizeof(*v->review_rows));
    if(!sorted || !names || !v->review_paths || !v->review_files || !v->review_rows)goto fail;
    for(unsigned i=0;i<rows;++i) {
        const DollyVetUndeleteRow *r=dolly_vet_undelete_tree_row(v->tree,i);
        const DollyUnformatNameKind kind=r->kind==DOLLY_VET_UNDELETE_DIRECTORY?
            DOLLY_UNFORMAT_NAME_DIRECTORY:r->kind==DOLLY_VET_UNDELETE_FILE?
            DOLLY_UNFORMAT_NAME_FILE:DOLLY_UNFORMAT_NAME_RESERVED;
        names[i]=(DollyUnformatName){r->name,r->parent?r->parent->index:SIZE_MAX,r->block,
            kind?unformat_row_date(v,source,r):(DollyUnformatDate){-1,0,0},kind,0};
    }
    if(!dolly_unformat_number_names(names,rows,variant>=2u,limit))goto fail;
    for(unsigned i=0;i<n;++i) {
        const DollyVetUndeleteRow *r=v->files[i].item;
        v->review_paths[i]=history_pick_path(r,names,limit,0,0);
        if(!v->review_paths[i])goto fail;
        v->review_files[i]=(DollyUnformatFile){v->review_paths[i],r->block,r->size,
            names[r->index].modified,r->recoverable?DOLLY_UNFORMAT_EXPORT_ONLY:DOLLY_UNFORMAT_UNVERIFIED};
    }
    if(!dolly_unformat_review(v->review_files,n,variant>=2u,v->review_rows))goto fail;
    for(unsigned i=0;i<n;++i) {
        const DollyUnformatRow *r=&v->review_rows[i];
        const VetPickRow *old=&v->files[r->input_index];
        char *label=history_pick_path(old->item,names,limit,1,old->item->recoverable?0u:4u);
        if(!label)goto fail;
        sorted[i].item=old->item;sorted[i].label=sorted[i].node.ln_Name=label;
    }
    for(unsigned i=0;i<n;++i)free(v->files[i].node.ln_Name);
    free(v->files);v->files=sorted;
    free(names);
    build_pick_lists(v);
    return 1;
fail:
    if(sorted)for(unsigned i=0;i<n;++i)free(sorted[i].label);
    free(names);free(sorted);free_pick_rows(v);
    return 0;
}

static int select_repair_partition(void *,const DollyVetPartition *,unsigned);

static const char *run_undelete_module(uint32_t action,const void *request) {
    BPTR segment;
    uint32_t offset;
    const char *why=dolly_amiga_operation_open(DOLLY_OPERATION_UNDELETE,&segment,&offset);
    if(why)return why;
    const int ok=dolly_amiga_operation_call(segment,offset,action,request,&dolly_vet_undelete_audit_services);
    UnLoadSeg(segment);
    return ok?NULL:DOLLY_TEXT(UNDL_PLUGIN_FAIL);
}

static void run_history(VetWindow *v,DollyBlockSource *source) {
    const DollyVetHooks hooks={v,tick,add_line};
    v->tree=dolly_vet_undelete_tree_open();
    add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,DOLLY_TEXT(UNDL_NO_QUICK_FORMAT_PROOF));
    add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,DOLLY_TEXT(UNDL_OFS_MATCH_STRUCTURE));
    DollyVetHistoryReport r={0};
    const DollyUndeleteScan scan={source,&hooks,v->mode==VET_UNFORMAT?select_repair_partition:pick_partition,
                                 v,history_candidate,v,&r};
    const char *why=run_undelete_module(v->mode==VET_UNFORMAT?DOLLY_UNFORMAT_SCAN:DOLLY_UNDELETE_SCAN,&scan);
    if(why)add_line(v,DOLLY_VET_ISSUE,DOLLY_VET_NO_BLOCK,why);
    v->reached_end=r.complete;v->history_layout=r.layout;
    const char *outcome=r.stopped?DOLLY_TEXT(MAIN_STOPPED):r.complete?DOLLY_TEXT(UNDL_COMPLETE):DOLLY_TEXT(UNDL_INCOMPLETE);
    const int sealed=dolly_vet_undelete_tree_seal(v->tree);
    const int limited=!sealed || v->tree_missing || r.omitted;
    snprintf(v->history_result,sizeof(v->history_result),
             DOLLY_FORMAT(UNDL_HISTORY_SUMMARY,"%s: %lu file leads%s"),outcome,(unsigned long)r.candidates,limited?DOLLY_TEXT(UNDL_TREE_LIMITED):"");
    v->result=v->history_result;
    v->result_level=!r.stopped && (!r.complete || limited)?DOLLY_VET_LIMIT:DOLLY_VET_INFO;
    if(!sealed)
        add_line(v,DOLLY_VET_ISSUE,DOLLY_VET_NO_BLOCK,DOLLY_TEXT(UNDL_TREE_OOM));
    else {
        v->tree_visible=1;
        v->top=0;
        v->paint.valid=0;
        if(r.complete && (!init_pick_rows(v) ||
           (v->mode==VET_UNFORMAT && !prepare_unformat_review(v,source))))
            add_line(v,DOLLY_VET_ISSUE,DOLLY_VET_NO_BLOCK,DOLLY_TEXT(UNDL_LIST_OOM));
    }
    if(r.candidates>v->history_logged) {
        char line[LOG_COLS];
        snprintf(line,sizeof(line),DOLLY_FORMAT(UNDL_DETAILS_OMITTED,"Details omitted for %lu file leads."),
                 (unsigned long)(r.candidates-v->history_logged));
        add_line(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,line);
    }
}

/* Build the idle footer once: GadTools button labels are set at
 * creation, and reopening through Details must use the same state. */
static void finish_diagnostic_view(VetWindow *v,DollyVetLevel result_level) {
    v->running=0;v->paused=0;
    add_line(v,result_level,DOLLY_VET_NO_BLOCK,v->result);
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
        if(!AddPart(e->part,tmpname,sizeof(e->part)) || !dolly_amiga_path_unused(e->part) ||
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
               AddPart(dest,(STRPTR)r->name,sizeof(dest)) && dolly_amiga_path_unused(dest))
                ok=Rename(e->part,dest)!=0;
        }
        if(!ok && !DeleteFile(e->part))
            add_line(v,DOLLY_VET_ISSUE,r->block,DOLLY_TEXT(UNDL_TEMP_REMOVE_FAIL));
        e->part[0]=0;
    }
    if(result==DOLLY_VET_UNDELETE_INTERRUPTED)return;
    char line[LOG_COLS];
    const char *why=ok?DOLLY_TEXT(VET_RECOVERED):result==DOLLY_VET_UNDELETE_REJECTED?
        DOLLY_TEXT(VET_SKIPPED_SOURCE):DOLLY_TEXT(VET_SKIPPED_TARGET);
    snprintf(line,sizeof(line),"%s: %.70s",why,r->name);
    add_line(v,ok?DOLLY_VET_INFO:DOLLY_VET_ISSUE,r->block,line);
    ++v->processed;
    if(ok)++v->recovered;
    pump(v);
    draw(v,0);
}

/* Results belong together even when the log window has been closed. */
static void vet_result_review(struct Window *parent,const char *title,const char *result,
                              const char *detail,const char *saved) {
    dolly_warnings_note(parent,title,DOLLY_TEXT(VET_OP_RESULT),result,detail,DOLLY_TEXT(VET_SAVED_FILE),saved);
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
    reset_log(v);
    v->processed=v->recovered=0;
    v->stage=DOLLY_VET_SOURCE;v->bytes=0;v->paint.valid=0;
    add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,DOLLY_TEXT(UNDL_RECHECK));
    if(v->history_layout.dos_type&1u)
        add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,DOLLY_TEXT(UNDL_FFS_UNVERIFIED));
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
        const DollyUndeleteRead read_request={source,&v->history_layout,&hooks,requests,n,&sink,&result};
        const char *why=run_undelete_module(DOLLY_UNDELETE_READ,&read_request);
        if(why)add_line(v,DOLLY_VET_ISSUE,DOLLY_VET_NO_BLOCK,why);
        dolly_block_close(source);
    } else add_line(v,DOLLY_VET_ISSUE,DOLLY_VET_NO_BLOCK,DOLLY_TEXT(UNDL_REOPEN_FAIL));
    dolly_amiga_diagnostic_dispose(&reader);
    if(f)Close(f);
    if(e.root_lock)UnLock(e.root_lock);
    while(e.dirs){ExportDir *next=e.dirs->next;free(e.dirs);e.dirs=next;}
    v->reached_end=v->processed==n;
    snprintf(v->history_result,sizeof(v->history_result),DOLLY_FORMAT(UNDL_EXPORT_SUMMARY,"%s: recovered %u of %u"),
             v->stop_now?DOLLY_TEXT(MAIN_STOPPED):result.outcome==DOLLY_VET_CHECKED && v->processed==n?
             DOLLY_TEXT(UNDL_FINISHED):DOLLY_TEXT(UNDL_INCOMPLETE),v->recovered,n);
    v->result=v->history_result;
    finish_diagnostic_view(v,v->stop_now?DOLLY_VET_INFO:v->recovered!=n?DOLLY_VET_ISSUE:DOLLY_VET_INFO);
    char summary[320];
    snprintf(summary,sizeof(summary),DOLLY_FORMAT(UNDL_EXPORT_COUNTS,"Skipped: %u. Not processed: %u.%s%.250s"),
        v->processed-v->recovered,n-v->processed,e.root_lock?DOLLY_TEXT(UNDL_EXPORT_TARGET):"",
        e.root_lock?e.root:"");
    vet_result_review(v->w?v->w:v->parent,DOLLY_TEXT(VET_UNDELETE_RESULT),v->result,summary,NULL);
}

typedef struct SfsFileExport {
    VetWindow *view;
    const DollyVetSfsCandidate *items[DOLLY_VET_SFS_CATALOG_MAX];
    BPTR drawer,part;
    unsigned next;
    char folder[288],completed[288];
    char names[DOLLY_VET_SFS_CATALOG_MAX][32];
} SfsFileExport;

static int sfs_target_error(VetWindow *v,const char *action,LONG code) {
    char line[LOG_COLS];
    snprintf(line,sizeof(line),DOLLY_FORMAT(SFSL_TARGET_ERR,"SFS export: %s (DOS error %ld)."),action,(long)code);
    add_line(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,line);
    return 0;
}

static int sfs_close_file(SfsFileExport *out) {
    if(!out->part)return 1;
    const int ok=Close(out->part)!=0;
    out->part=0;
    return ok || sfs_target_error(out->view,DOLLY_TEXT(SFSL_CLOSE),IoErr());
}

static int sfs_export_drawer(SfsFileExport *out) {
    VetWindow *v=out->view;
    char base[sizeof(v->target_path)],name[32];
    if(!NameFromLock(v->target_lock,base,sizeof(base)))
        return sfs_target_error(v,DOLLY_TEXT(SFSL_RESOLVE),IoErr());
    for(unsigned i=0;i<10000u;++i) {
        snprintf(name,sizeof(name),"Dolly-SFS-%04u",i);
        strcpy(out->completed,base);
        if(!AddPart(out->completed,name,sizeof(out->completed)))
            return sfs_target_error(v,DOLLY_TEXT(SFSL_LONG),0);
        if(dolly_amiga_path_unused(out->completed)) {
            snprintf(name,sizeof(name),"Dolly-SFS-%04u.partial",i);
            strcpy(out->folder,base);
            if(!AddPart(out->folder,name,sizeof(out->folder)))
                return sfs_target_error(v,DOLLY_TEXT(SFSL_LONG),0);
            out->drawer=CreateDir(out->folder);
            if(out->drawer)break;
            const LONG err=IoErr();
            if(err!=ERROR_OBJECT_EXISTS)return sfs_target_error(v,DOLLY_TEXT(SFSL_MKDIR),err);
        }
        if((i&31u)==31u) {
            pump(v);
            if(v->stop_now)return 0;
        }
    }
    return (out->drawer && SameLock(v->source_lock,out->drawer)==LOCK_DIFFERENT) ||
           sfs_target_error(v,DOLLY_TEXT(SFSL_ISOLATE),0);
}

static int sfs_stage_file(void *ctx,unsigned index,const unsigned char *data,uint32_t bytes) {
    SfsFileExport *out=ctx;
    VetWindow *v=out->view;
    if(v->stop_now)return 0;
    if(!v->target_lock || !v->source_lock ||
       SameLock(v->source_lock,v->target_lock)!=LOCK_DIFFERENT)
        return sfs_target_error(v,DOLLY_TEXT(SFSL_SEPARATE),0);
    if(!out->drawer && !sfs_export_drawer(out))return 0;
    if(index>=DOLLY_VET_SFS_CATALOG_MAX || index>out->next ||
       (out->next && index+1u<out->next))return 0;
    if(index==out->next) {
        if(!sfs_close_file(out))return 0;
        char path[320],name[32];
        const char *base=out->items[index]->name;
        /* Never create former directory paths. Use a short fallback for
         * long names or output names already taken (including case aliases). */
        for(unsigned attempt=0;attempt<=DOLLY_VET_SFS_CATALOG_MAX+1u;++attempt) {
            if(!attempt && valid_export_name(base) && strlen(base)<=19u)
                snprintf(name,sizeof(name),"%.19s.unverified",base);
            else snprintf(name,sizeof(name),"item-%02u-%02u.unverified",index+1u,attempt);
            strcpy(path,out->folder);
            if(!AddPart(path,name,sizeof(path)))
                return sfs_target_error(v,DOLLY_TEXT(SFSL_LONG),0);
            if(dolly_amiga_path_unused(path))break;
        }
        if(!dolly_amiga_path_unused(path) || !(out->part=Open(path,MODE_NEWFILE)))
            return sfs_target_error(v,DOLLY_TEXT(SFSL_OPEN),IoErr());
        strcpy(out->names[out->next++],name);
    }
    return (out->part && Write(out->part,(APTR)data,(LONG)bytes)==(LONG)bytes) ||
           sfs_target_error(v,DOLLY_TEXT(SFSL_WRITE),IoErr());
}

static void sfs_discard_export(SfsFileExport *out) {
    for(unsigned i=0;i<out->next;++i) {
        char path[320];
        strcpy(path,out->folder);
        if(!AddPart(path,out->names[i],sizeof(path)) || !DeleteFile(path))
            sfs_target_error(out->view,DOLLY_TEXT(SFSL_DISCARD_FILE),IoErr());
    }
    if(!DeleteFile(out->folder))
        sfs_target_error(out->view,DOLLY_TEXT(SFSL_DISCARD_DRAWER),IoErr());
}

typedef struct SfsHdfOutput {
    VetWindow *view;
    DollySfsRescueHdf *plan;
    DollyRawOutput *raw;
    BPTR drawer;
    const char *name,*why;
    int started;
} SfsHdfOutput;

static int sfs_hdf_poll(void *context) {
    SfsHdfOutput *out=context;
    pump(out->view);
    return !out->view->stop_now && !out->view->close_now;
}

static int sfs_hdf_write(void *context,uint64_t offset,const void *data,size_t bytes) {
    SfsHdfOutput *out=context;
    if(!sfs_hdf_poll(out))return 0;
    if(dolly_amiga_raw_output_write(out->raw,offset,data,bytes,1)!=DOLLY_WRITE_VERIFIED) {
        out->why=DOLLY_TEXT(SFSL_HDF_WRITE);
        return 0;
    }
    out->view->repair_bytes=offset+bytes;
    draw(out->view,0);
    return 1;
}

static int sfs_hdf_separate(const SfsHdfOutput *out) {
    return out->view->source_lock && out->drawer &&
           SameLock(out->view->source_lock,out->drawer)==LOCK_DIFFERENT;
}

static int sfs_stage_to_hdf(void *context,unsigned index,const unsigned char *data,uint32_t bytes) {
    SfsHdfOutput *out=context;
    if(!sfs_hdf_poll(out))return 0;
    if(!out->started) {
        if(!sfs_hdf_separate(out)) {
            out->why=DOLLY_TEXT(SFSL_OTHER_VOLUME);
            return 0;
        }
        /* The batch has validated the entire selection before this callback.
         * Do not create any staging file for a refused source or selection. */
        const uint64_t size=dolly_sfs_rescue_hdf_size(out->plan);
        out->why=dolly_amiga_raw_output_open(&out->raw,out->drawer,out->name,size,
                                             DOLLY_SFS_RESCUE_HDF_BATCH);
        if(out->why)return 0;
        out->view->repair_phase=2;
        out->view->repair_size=size;
        out->view->repair_bytes=0;
        out->view->result=DOLLY_TEXT(SFSL_HDF_PROGRESS);
        if(!dolly_sfs_rescue_hdf_begin(out->plan,sfs_hdf_write,sfs_hdf_poll,out))return 0;
        out->started=1;
    }
    return dolly_sfs_rescue_hdf_stage(out->plan,index,data,bytes);
}

/* Match only diagnostics from the SFS rescue planner; keep the portable
 * planner's API and on-disk manifest unchanged. */
static const char *sfs_hdf_plan_message(const char *original) {
    static const DollyMessage known[]={
        DOLLY_MSG_SFSL_PLAN_MISSING,DOLLY_MSG_SFSL_PLAN_SELECTION,DOLLY_MSG_SFSL_PLAN_SCAN,
        DOLLY_MSG_SFSL_PLAN_UNIQUE,DOLLY_MSG_SFSL_PLAN_LIMIT,DOLLY_MSG_SFSL_PLAN_MEMORY,
        DOLLY_MSG_SFSL_PLAN_MANIFEST,DOLLY_MSG_SFSL_PLAN_BITMAP
    };
    for(unsigned i=0;i<sizeof(known)/sizeof(known[0]);++i) {
        const char *localized=dolly_amiga_text_if_english(known[i],original);
        if(localized)return localized;
    }
    return original;
}

static void run_sfs_hdf(VetWindow *v,const DollyVetSfsCandidate *const *items,unsigned count) {
    DollySfsRescueHdf *plan=NULL;
    const char *why=dolly_sfs_rescue_hdf_plan(items,count,&plan);
    if(why) {
        dolly_sfs_rescue_hdf_free(plan);
        dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET_TITLE_SFS_RECOVERY),
                                 sfs_hdf_plan_message(why),"OK",NULL,NULL);
        return;
    }
    char name[256],path[256],message[384];
    const int message_size=snprintf(message,sizeof(message),DOLLY_FORMAT(SFSL_HDF_CONSENT,
        "Recover %u linked file(s) into a new DOS/1 (FFS) HDF?\n"
        "File contents are not proven. Recovered files are numbered .unverified.\n"
        "Recovery-manifest.txt lists the original filenames.\n"
        "The source stays read-only. Choose a new file on a different volume."),count);
    if(message_size<0 || (size_t)message_size>=sizeof(message)) {
        dolly_sfs_rescue_hdf_free(plan);
        return;
    }
    BPTR drawer=0;
    if(dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET3_WARN_HDF_RECOVERY),message,
                               DOLLY_TEXT(DIALOG_CONTINUE),DOLLY_TEXT(VET_CANCEL),NULL)==1)
        drawer=choose_image_copy(v,name,path,DOLLY_TEXT(SFSL_HDF_SAVE),"SFS-rescue.hdf");
    if(!drawer) {
        dolly_sfs_rescue_hdf_free(plan);
        return;
    }

    SfsHdfOutput out={.view=v,.plan=plan,.drawer=drawer,.name=name};
    if(!sfs_hdf_separate(&out) || !dolly_amiga_path_unused(path)) {
        const char *rule=sfs_hdf_separate(&out)?DOLLY_TEXT(SFSL_NEW_NAME):
            DOLLY_TEXT(SFSL_OTHER_VOLUME);
        dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET_TITLE_SFS_RECOVERY),rule,"OK",NULL,NULL);
        UnLock(drawer);
        dolly_sfs_rescue_hdf_free(plan);
        return;
    }

    v->running=1;v->repair_phase=1;v->stop_now=0;v->bytes=0;v->polls=0;
    v->stage=DOLLY_VET_SOURCE;v->result=DOLLY_TEXT(SFSL_RECHECK);v->paint.valid=0;
    if(!layout(v))close_view(v);
    draw(v,0);
    notify_parent(v,0);
    BPTR lock=DupLock(v->source_lock),f=lock?OpenFromLock(lock):0;
    if(lock && !f)UnLock(lock);
    DollyBlockSource *source=NULL,*staged=NULL;
    uint64_t size=0;
    DollyAmigaDiagnosticFile reader={0};
    const DollyVetHooks verify={v,tick,NULL};
    why=DOLLY_TEXT(SFSL_REOPEN);
    if(!f || dolly_amiga_diagnostic_open(&reader,f,&source,&size)!=DOLLY_BLOCK_OK)goto done;
    why=DOLLY_TEXT(SFSL_HDF_REFUSED);
    if(dolly_vet_sfs_export_batch(source,&verify,items,count,sfs_stage_to_hdf,&out)!=
       DOLLY_VET_SFS_EXPORT_UNVERIFIED || !out.started) {
        if(out.why)why=out.why;
        goto done;
    }
    why=DOLLY_TEXT(SFSL_HDF_STAGE_FAIL);
    if(!dolly_sfs_rescue_hdf_finish(plan)) {
        if(out.why)why=out.why;
        goto done;
    }
    v->repair_phase=3;v->stage=DOLLY_VET_SOURCE;v->bytes=0;
    v->result=DOLLY_TEXT(SFSL_HDF_AUDIT);
    draw(v,0);
    const uint64_t output_size=dolly_sfs_rescue_hdf_size(plan);
    why=DOLLY_TEXT(SFSL_HDF_AUDIT_FAIL);
    if(dolly_block_open_backend(output_size,dolly_amiga_raw_output_read,
                               audit_device_no_close,out.raw,&staged)!=DOLLY_BLOCK_OK)goto done;
    DollyVetLayout checked={0};
    const DollyVetReport result=dolly_vet_image_pick_layout(staged,&verify,NULL,NULL,&checked);
    if(result.outcome!=DOLLY_VET_CHECKED || !result.reached_end || result.issues ||
       checked.dos_type!=UINT32_C(0x444f5301) || checked.block_bytes!=512u || checked.reserved!=2u ||
       !checked.start || checked.start>=output_size || checked.length!=output_size-checked.start)
        goto done;
    dolly_block_close(staged);staged=NULL;
    if(!sfs_hdf_poll(&out))goto done;
    why=DOLLY_TEXT(SFSL_HDF_TARGET_CHANGED);
    if(!sfs_hdf_separate(&out) || !dolly_amiga_path_unused(path))goto done;
    why=dolly_amiga_raw_output_close(&out.raw,1);
done:;
    dolly_block_close(staged);
    dolly_block_close(source);
    dolly_amiga_diagnostic_dispose(&reader);
    if(f)Close(f);
    if(why && v->stop_now)why=DOLLY_TEXT(SFSL_HDF_CANCEL);
    const char *cleanup=dolly_amiga_raw_output_close(&out.raw,0);
    if(cleanup)why=cleanup;
    UnLock(drawer);
    dolly_sfs_rescue_hdf_free(plan);
    v->repair_phase=0;
    v->result=why?DOLLY_TEXT(SFSL_HDF_UNSAVED):DOLLY_TEXT(SFSL_HDF_SAVED);
    if(why)add_line(v,DOLLY_VET_ISSUE,DOLLY_VET_NO_BLOCK,why);
    else {
        char line[LOG_COLS];
        snprintf(line,sizeof(line),DOLLY_FORMAT(SFSL_HDF_FILES,"Saved %u unverified file(s) in %.64s"),count,path);
        add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
    }
    finish_diagnostic_view(v,why?DOLLY_VET_ISSUE:DOLLY_VET_INFO);
    if(v->w) {
        if(!why)snprintf(message,sizeof(message),"%s.\n%.255s",v->result,path);
        dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET_TITLE_SFS_RECOVERY),why?why:message,"OK",NULL,NULL);
    }
}

static void run_sfs_export(VetWindow *v) {
    v->sfs_requested=0;
    if(!v->w || !AslBase || !v->source_lock || !v->sfs_catalog || !v->sfs_catalog->count)return;
    const int linked=has_sfs_linked_files(v);
    if(v->repair_available) {
        int action=dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET_SFS_ACTIONS),
            DOLLY_TEXT(VET3_SFS_ACTION_PROMPT),
            linked?DOLLY_TEXT(SFSL_FILES):DOLLY_TEXT(VET_EXPORT),DOLLY_TEXT(VET_REPAIR),DOLLY_TEXT(VET_CANCEL));
        if(action==2){v->repair_requested=1;return;}
        if(action!=1)return;
    }
    int to_hdf=0;
    if(linked) {
        const int action=dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET_SFS_FILES),
            DOLLY_TEXT(VET3_SFS_HDF_OR_DIRECTORY),
            DOLLY_TEXT(VET_EXPORT),DOLLY_TEXT(VET3_RECOVER_HDF),DOLLY_TEXT(VET_CANCEL));
        if(!action)return;
        to_hdf=action==2;
    }
    const DollyVetSfsCandidate *candidates[DOLLY_VET_SFS_CATALOG_MAX];
    unsigned count=0;
    for(unsigned i=0;i<v->sfs_catalog->count;++i) {
        const DollyVetSfsCandidate *item=&v->sfs_catalog->items[i];
        if(!to_hdf || item->evidence==DOLLY_VET_SFS_LINKED)candidates[count++]=item;
    }
    if(!count)return;
    VetPartitionRow *items=calloc(count,sizeof(*items));
    if(!items) {
        dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET_TITLE_SFS_EXPORT),DOLLY_TEXT(VET3_LIST_NO_MEMORY),
                                 "OK",NULL,NULL);
        return;
    }
    for(unsigned i=0;i<count;++i) {
        const DollyVetSfsCandidate *item=candidates[i];
        char size[21],label[45];
        const size_t name_len=strlen(item->name);
        dolly_surface_log_decimal(size,item->size);
        if(name_len>44u)snprintf(label,sizeof(label),"%.25s...%.16s",
                                item->name,item->name+name_len-16u);
        else snprintf(label,sizeof(label),"%.44s",item->name);
        snprintf(items[i].text,sizeof(items[i].text),"[ ] %02u %s %lu:%s (%s B)",i+1u,
                 item->evidence==DOLLY_VET_SFS_LINKED?DOLLY_TEXT(SFSL_LINKED):DOLLY_TEXT(SFSL_OLD),
                 (unsigned long)item->container,label,size);
    }
    v->sfs_modal=1;v->stop_now=0;
    const int picked=pick_vet_rows(v,items,count,DOLLY_TEXT(VET_SFS_PICK_FILES),
                                   to_hdf?DOLLY_TEXT(VET3_RECOVER_HDF):DOLLY_TEXT(VET_EXPORT),1,0);
    v->sfs_modal=0;
    free(items);
    if(picked<=0 || !v->w || v->close_now)return;
    SfsFileExport out={.view=v};
    unsigned selected=0;
    for(unsigned i=0;i<count;++i)
        if((unsigned)picked&(1u<<i))out.items[selected++]=candidates[i];
    if(to_hdf) {
        run_sfs_hdf(v,out.items,selected);
        return;
    }
    char prompt[371];
    const int prompt_size=snprintf(prompt,sizeof(prompt),DOLLY_FORMAT(VET_SFS_EXPORT_CONSENT,
        "Export %u selected file(s) as .unverified?\n"
        "Metadata cannot prove the original bytes survived.\n"
        "Choose a directory on a separate volume. The image stays read-only."),selected);
    if(prompt_size<0 || (size_t)prompt_size>=sizeof(prompt))return;
    if(dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET3_WARN_SFS_EXPORT),prompt,
                               DOLLY_TEXT(DIALOG_CONTINUE),DOLLY_TEXT(VET_CANCEL),NULL)!=1 ||
       !choose_target(v,DOLLY_TEXT(VET_SFS_PICK_DEST)))return;

    v->running=1;v->repair_phase=1;v->stop_now=0;v->bytes=0;v->polls=0;
    v->stage=DOLLY_VET_SOURCE;v->result=DOLLY_TEXT(VET_SFS_RECHECK_EXPORT);v->paint.valid=0;
    if(!layout(v))close_view(v);
    draw(v,0);
    notify_parent(v,0);
    BPTR lock=DupLock(v->source_lock),f=lock?OpenFromLock(lock):0;
    if(lock && !f)UnLock(lock);
    DollyBlockSource *source=NULL;
    uint64_t size=0;
    DollyAmigaDiagnosticFile reader={0};
    const DollyVetHooks hooks={v,tick,NULL};
    DollyVetSfsExportResult result=DOLLY_VET_SFS_EXPORT_REJECTED;
    if(f && dolly_amiga_diagnostic_open(&reader,f,&source,&size)==DOLLY_BLOCK_OK)
        result=dolly_vet_sfs_export_batch(source,&hooks,out.items,selected,sfs_stage_file,&out);
    dolly_block_close(source);
    dolly_amiga_diagnostic_dispose(&reader);
    if(f)Close(f);
    const int closed=sfs_close_file(&out);
    pump(v);
    int ok=0;
    if(out.drawer) {
        const int separate=SameLock(v->source_lock,out.drawer)==LOCK_DIFFERENT &&
                           SameLock(v->source_lock,v->target_lock)==LOCK_DIFFERENT;
        UnLock(out.drawer);
        if(closed && out.next==selected && result==DOLLY_VET_SFS_EXPORT_UNVERIFIED && !v->stop_now) {
            if(!separate || !dolly_amiga_path_unused(out.completed))
                sfs_target_error(v,DOLLY_TEXT(SFSL_CONFIRM_DRAWER),IoErr());
            else if(!(ok=Rename(out.folder,out.completed)!=0))
                sfs_target_error(v,DOLLY_TEXT(SFSL_FINALIZE_DRAWER),IoErr());
        }
        if(!ok)sfs_discard_export(&out);
    }
    v->repair_phase=0;
    v->result=ok?DOLLY_TEXT(SFSL_EXPORT_SAVED):v->stop_now?DOLLY_TEXT(SFSL_EXPORT_CANCEL):
        result==DOLLY_VET_SFS_EXPORT_REJECTED?DOLLY_TEXT(SFSL_EXPORT_REFUSED):
        DOLLY_TEXT(SFSL_EXPORT_FAIL);
    if(ok) {
        char line[LOG_COLS];
        snprintf(line,sizeof(line),DOLLY_FORMAT(SFSL_EXPORT_FILES,"Saved %u file(s) in %.78s"),selected,out.completed);
        add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
    }
    finish_diagnostic_view(v,!ok && !v->stop_now?DOLLY_VET_ISSUE:DOLLY_VET_INFO);
    vet_result_review(v->w?v->w:v->parent,DOLLY_TEXT(VET_TITLE_SFS_EXPORT),v->result,
                      NULL,ok?out.completed:NULL);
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
    char path[256],target[256],warning[512];
    if(!v->recovery_file && !v->recovery_disk)
        return DOLLY_TEXT(RDBW_READONLY);
    const int physical=v->recovery_disk!=NULL;
    strcpy(target,physical?v->path:v->recovery_name);
    if(!dolly_amiga_pick_undo_file(v->w,!restore,path))return NULL;
    BPTR drawer=0,handle=0;
    DollyRdbRebuild loaded={0};
    const DollyRdbRebuild *draft=&v->draft;
    uint32_t fingerprint=v->recovery_fingerprint;
    unsigned char *packet=NULL,*buffer=NULL;
    size_t packet_size=0;
    const char *failure=DOLLY_TEXT(RDBW_COPY_INVALID);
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
                failure=DOLLY_TEXT(RDBW_BACKUP_MEDIA);
                goto done;
            }
        }
        packet_size=dolly_rdb_undo_size(draft->sectors);
        packet=packet_size?malloc(packet_size):NULL;
        if(!packet || !dolly_rdb_undo_encode(draft,fingerprint,packet,packet_size))goto done;
    }
    failure=DOLLY_TEXT(RDBW_SIZE);
    if((!physical && draft->disk_bytes>INT32_MAX) || draft->disk_bytes/BS!=v->total_sectors)goto done;
    unsigned low=draft->slot[0],high=low;
    for(unsigned i=1;i<draft->count;++i) {
        if(draft->slot[i]<low)low=draft->slot[i];
        if(draft->slot[i]>high)high=draft->slot[i];
    }
    const int warning_len=snprintf(warning,sizeof(warning),DOLLY_FORMAT(RDBW_WARNING_FMT,
        "%s the scanned %s?\n%s\nOnly RDB sectors within LBA %u-%u may change. %s"),
        restore?DOLLY_TEXT(RDBW_RESTORE_ACTION):DOLLY_TEXT(RDBW_WRITE_ACTION),
        physical?DOLLY_TEXT(RDBW_DISK):DOLLY_TEXT(RDBW_IMAGE),target,low,high,
        restore?DOLLY_TEXT(RDBW_RESTORE_EFFECT):
                DOLLY_TEXT(RDBW_WRITE_EFFECT));
    failure=DOLLY_TEXT(VET2_NO_SECTORS_CANCELLED);
    if(warning_len<0 || (size_t)warning_len>=sizeof(warning))goto done;
    if(!(restore?dolly_amiga_confirm_rdb_rollback(v->w,warning):
                 physical?dolly_amiga_confirm_rdb_disk_write(v->w,warning):
                          dolly_amiga_confirm_rdb_image_write(v->w,warning)))goto done;
    failure=DOLLY_TEXT(RDBW_MEMORY);
    buffer=malloc(BATCH);
    if(!buffer)goto done;
    handle=v->recovery_file;
    failure=DOLLY_TEXT(VET2_DISK_BUSY_RDB);
    if(physical?!dolly_amiga_recheck_scanned_rdb_disk(v->recovery_disk):
       Seek(handle,0,OFFSET_END)<0 || Seek(handle,0,OFFSET_BEGINNING)!=(LONG)draft->disk_bytes)goto done;
    v->bytes=0;v->running=1;v->stop_now=0;v->paused=0;
    v->result=physical?DOLLY_TEXT(VET_VERIFY_DISK):DOLLY_TEXT(VET_VERIFY_IMAGE);
    if(v->w && !layout(v))close_view(v);
    notify_parent(v,1);draw(v,0);
    DollyChecksum state;dolly_checksum_init(&state);
    failure=DOLLY_TEXT(RDBW_SOURCE_CHANGED);
    for(uint64_t off=0;off<draft->disk_bytes;) {
        const size_t n=draft->disk_bytes-off>BATCH?BATCH:(size_t)(draft->disk_bytes-off);
        if(!poll_rdb_target(v,off/BS)) {
            failure=DOLLY_TEXT(RDBW_COMPARE_CANCEL);goto done;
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
        failure=DOLLY_TEXT(RDBW_BACKUP_FAILED);
        const DollyRdbRecoveryFile output={drawer,path};
        if(!dolly_amiga_save_rdb_recovery((void *)&output,packet,(ULONG)packet_size))goto done;
    }
    DollyRdbRebuildIO io={&handle,image_rdb_idle,image_rdb_read,image_rdb_flush,image_rdb_write};
    if(physical) {
        failure=DOLLY_TEXT(RDBW_DISK_CHANGED);
        if(!dolly_amiga_recheck_scanned_rdb_disk(v->recovery_disk))goto done;
        dolly_amiga_scanned_rdb_io(v->recovery_disk,&io);
    }
    const DollyRdbRebuildWrite result=restore?dolly_rdb_rollback_write(draft,&io):dolly_rdb_rebuild_write(draft,&io);
    failure=result==DOLLY_REBUILD_WRITTEN?NULL:result==DOLLY_REBUILD_KEEP_BACKUP?
        DOLLY_TEXT(RDBW_PARTIAL):
        DOLLY_TEXT(RDBW_NO_WRITE);
    if(!failure && !physical && !Flush(handle))
        failure=DOLLY_TEXT(RDBW_FLUSH);
    if(!failure && !restore)dolly_rdb_rebuild_free(&v->draft);
done:
    if(handle && handle!=v->recovery_file)Close(handle);
    if(drawer)UnLock(drawer);
    free(packet);free(buffer);dolly_rdb_rebuild_free(&loaded);
    v->bytes=v->total_sectors*BS;
    v->result=failure?DOLLY_TEXT(RDBW_UPDATE_FAIL):
                       restore?DOLLY_TEXT(RDBW_RESTORED):DOLLY_TEXT(RDBW_WRITTEN);
    v->stop_now=0;
    finish_diagnostic_view(v,failure?DOLLY_VET_ISSUE:DOLLY_VET_INFO);
    const char *message=failure?failure:restore?(physical?
        DOLLY_TEXT(RDBW_RESTORED_DISK):
        DOLLY_TEXT(RDBW_RESTORED_IMAGE)):(physical?
        DOLLY_TEXT(RDBW_WRITTEN_DISK):
        DOLLY_TEXT(RDBW_WRITTEN_IMAGE));
    add_line(v,failure?DOLLY_VET_ISSUE:DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,message);
    return message;
}

static void run_rdb_action(VetWindow *v) {
    v->rdb_action=0;
    if(!v->w || !(v->source_lock || v->recovery_file || v->recovery_disk) || !AslBase || !v->reached_end)return;
    const int choice=v->draft.count?
        dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET_RDB_RECONSTRUCTED),
            DOLLY_TEXT(VET3_RDB_EXPORT_OR_WRITE),
            DOLLY_TEXT(VET3_RDB_SAVE),DOLLY_TEXT(VET3_RDB_ACTIONS_MORE),DOLLY_TEXT(VET_CANCEL)):
        dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET_RDB_RECONSTRUCTED),
            v->recovery_disk?DOLLY_TEXT(RDBW_RESTORE_DISK_PROMPT):
                             DOLLY_TEXT(RDBW_RESTORE_IMAGE_PROMPT),
            DOLLY_TEXT(VET3_RESTORE_COPY),DOLLY_TEXT(VET_CANCEL),NULL);
    if(!choice)return;
    char path[256];
    const char *message;
    if(!v->draft.count) {
        message=change_scanned_rdb(v,1);
        if(!message)return;
    } else if(choice==1) {
        if(!dolly_amiga_pick_named_rdb_save(v->w,DOLLY_TEXT(VET_RDB_EXPORT_ASL),"dolly-rebuilt-rdb.bin",path))return;
        BPTR drawer=dolly_amiga_lock_rdb_drawer(path);
        const DollyRdbRecoveryFile output={drawer,path};
        int ok=drawer && dolly_amiga_save_rdb_recovery((void *)&output,v->draft.replacement,
                                    v->draft.sectors*DOLLY_RDB_REBUILD_SECTOR);
        if(drawer)UnLock(drawer);
        message=ok?DOLLY_TEXT(VET_RDB_EXPORT_OK):
                    DOLLY_TEXT(VET_RDB_EXPORT_FAILED);
        add_line(v,ok?DOLLY_VET_INFO:DOLLY_VET_ISSUE,DOLLY_VET_NO_BLOCK,message);
    } else if(v->recovery_disk) {
        const int action=dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET_SCANNED_DISK),
            DOLLY_TEXT(VET2_ONLY_SCANNED_DEVICE),
            DOLLY_TEXT(VET3_WRITE_RDB),DOLLY_TEXT(VET3_RESTORE_COPY),DOLLY_TEXT(VET_CANCEL));
        if(!action)return;
        message=change_scanned_rdb(v,action==2);
        if(!message)return;
    } else {
        const int action=dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET_RDB_ACTIONS),
            DOLLY_TEXT(VET3_RDB_EXACT_CLONE),
            DOLLY_TEXT(VET3_SCANNED_IMAGE_MORE),DOLLY_TEXT(VET3_WRITE_CLONE),DOLLY_TEXT(VET_CANCEL));
        if(!action)return;
        if(action==1) {
            const int update=dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET_SCANNED_IMAGE),
                DOLLY_TEXT(VET2_ONLY_SCANNED_IMAGE),
                DOLLY_TEXT(VET3_WRITE_RDB),DOLLY_TEXT(VET3_RESTORE_COPY),DOLLY_TEXT(VET_CANCEL));
            if(update) {
                message=change_scanned_rdb(v,update==2);
                if(message)dolly_amiga_easy_request(v->w?v->w:v->parent,DOLLY_TEXT(VET_RDB_RECONSTRUCTED),message,"OK",NULL,NULL);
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
        const char *failure=DOLLY_TEXT(RDBW_REOPEN);
        int submitted=0;
        if(file && dolly_amiga_diagnostic_open(&reader,file,&image,&size)==DOLLY_BLOCK_OK) {
            v->bytes=0;v->running=1;v->stop_now=0;v->paused=0;
            v->result=DOLLY_TEXT(RDBW_COMPARE);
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
        v->result=failure?DOLLY_TEXT(RDBW_WRITE_FAIL):DOLLY_TEXT(RDBW_WRITTEN);
        v->stop_now=0;
        finish_diagnostic_view(v,failure?DOLLY_VET_ISSUE:DOLLY_VET_INFO);
        message=failure?failure:DOLLY_TEXT(RDBW_WRITE_DISK_OK);
        add_line(v,failure?DOLLY_VET_ISSUE:DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,message);
    }
    dolly_amiga_easy_request(v->w?v->w:v->parent,DOLLY_TEXT(VET_RDB_RECONSTRUCTED),message,"OK",NULL,NULL);
}

static void audit_result(VetWindow *v,DollyVetReport r) {
    v->bytes=r.bytes_read;
    v->reached_end=r.reached_end && r.outcome!=DOLLY_VET_INCOMPLETE;
    v->result_level=r.outcome==DOLLY_VET_FINDINGS?DOLLY_VET_ISSUE:
                    r.outcome==DOLLY_VET_INCOMPLETE?DOLLY_VET_LIMIT:DOLLY_VET_INFO;
    switch(r.outcome) {
    case DOLLY_VET_CHECKED:v->result=DOLLY_TEXT(VET_NO_ISSUES);break;
    case DOLLY_VET_FINDINGS:v->result=r.reached_end?DOLLY_TEXT(VET_ISSUES_FOUND):DOLLY_TEXT(VET4_PARTIAL_FINDINGS);break;
    case DOLLY_VET_INCOMPLETE:v->result=DOLLY_TEXT(VET_AUDIT_INCOMPLETE);break;
    case DOLLY_VET_STOPPED:v->result=DOLLY_TEXT(VET_STOPPED_LOG);break;
    }
}

/* Present the selected device extent as a bounded byte-addressed reader.
 * The disk audit requests a four-byte DosType, but raw device I/O always
 * transfers complete sectors. The existing surface reader checks isolation
 * on every request and applies the driver's DMA and addressing rules. */
static DollyBlockReadResult audit_device_read(void *context,uint64_t offset,
                                      void *buffer,size_t bytes) {
    DollySurfaceScan *scan=context;
    unsigned char *out=buffer;
    size_t done=0;
    while(done<bytes) {
        const uint64_t absolute=scan->first_lba*512u+offset+done;
        const size_t within=(size_t)(absolute%512u),left=bytes-done;
        if(!within && left>=512u) {
            size_t n=left-left%512u;
            if(n>scan->transfer_bytes)n=scan->transfer_bytes;
            DollyBlockReadResult r=dolly_surface_read(scan,absolute,out+done,n);
            if(r.status!=DOLLY_BLOCK_OK)return (DollyBlockReadResult){r.status,done+r.bytes_read};
            done+=n;
        } else {
            const size_t n=left<512u-within?left:512u-within;
            const DollyBlockReadResult r=dolly_surface_read(scan,absolute-within,scan->buffer,512u);
            if(r.status!=DOLLY_BLOCK_OK)return (DollyBlockReadResult){r.status,done};
            memcpy(out+done,(unsigned char *)scan->buffer+within,n);
            done+=n;
        }
    }
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,done};
}

/* SFS stores absolute byte offsets in both roots. Keep those coordinates
 * without exposing sectors outside the guarded partition/volume. */
static DollyBlockReadResult audit_device_absolute_read(void *context,uint64_t offset,
                                      void *buffer,size_t bytes) {
    const DollySurfaceScan *scan=context;
    const uint64_t start=scan->first_lba*512u,length=scan->total*512u;
    if(offset<start || offset-start>length || bytes>length-(offset-start))
        return (DollyBlockReadResult){DOLLY_BLOCK_ERANGE,0};
    return audit_device_read(context,offset-start,buffer,bytes);
}

static void audit_device_no_close(void *context) {(void)context;}

static void run_device_audit(VetWindow *v,const DollyEndpoint *endpoint) {
    DollySurfaceScan scan={0};
    DollyWarnings warnings={0};
    DollyBlockSource *source=NULL;
    DollyDosFsGeometry fs={0};
    const char *why=NULL;
    const DollyVetHooks hooks={v,tick,add_line};
    DollyEndpoint strict=*endpoint;
    strict.outside_range=DOLLY_RANGE_STRICT;
    v->result=DOLLY_TEXT(VET_AUDIT_INCOMPLETE);
    if(!dolly_surface_open(&scan,&strict,v->w,DOLLY_IO_SOURCE,0,&warnings)) {
        why=scan.failure?scan.failure:"Cannot open the selected range read-only.";
        goto done;
    }
    const uint64_t start=scan.first_lba*512u,length=scan.total*512u;
    if(endpoint->kind==DOLLY_ENDPOINT_LOGICAL) {
        DollyPhysicalEntry current;
        uint64_t first,bytes;
        ULONG sector;
        if(!dolly_logical_extent_fs(endpoint->path,&current,&first,&bytes,&sector,NULL,&fs) ||
           strcmp(current.driver,scan.device.driver) || current.unit!=scan.device.unit ||
           first!=start || bytes!=length || sector!=512u) {
            why="Cannot verify the logical device's filesystem geometry.";
            goto done;
        }
    }
    if(scan.is_rdb_partition) {
        if(scan.rdb_size_block!=512u || scan.rdb_sectors_per_block!=1u ||
           scan.rdb_sector_origin || scan.rdb_overlaps_reserved) {
            why="Unsupported RDB partition geometry.";
            goto done;
        }
        if(endpoint->kind==DOLLY_ENDPOINT_LOGICAL &&
           (fs.reserved!=scan.rdb_reserved_blocks || fs.preallocated!=scan.rdb_preallocated_blocks ||
            fs.dos_type!=scan.rdb_dos_type)) {
            why="Logical device filesystem geometry does not match its RDB partition.";
            goto done;
        }
        fs=(DollyDosFsGeometry){scan.rdb_reserved_blocks,scan.rdb_preallocated_blocks,
                                scan.rdb_dos_type};
    } else if(endpoint->kind==DOLLY_ENDPOINT_PARTITION) {
        fs.reserved=2u; /* Plain OFS/FFS inside a non-RDB partition. */
    }
    if(endpoint->kind!=DOLLY_ENDPOINT_UNIT && !fs.dos_type && fs.preallocated) {
        why="Unsupported preallocated filesystem blocks.";
        goto done;
    }
    if(!dolly_warnings_review(v->w,&warnings)) {
        why="Audit cancelled before reading filesystem metadata.";
        goto done;
    }
#ifdef DOLLY_QA_SHAPESHIFTER_RESIZE
    if(v->mode==VET_AUDIT && endpoint->kind==DOLLY_ENDPOINT_UNIT && !start) {
        /* Inspect the map before inhibiting anything. Once a volume is
         * chosen, only its logical data extent needs a read guard. */
        if(dolly_block_open_backend(length,audit_device_absolute_read,audit_device_no_close,
                                    &scan,&source)!=DOLLY_BLOCK_OK) {
            why="Cannot open the physical disk for APM detection.";
            goto done;
        }
        if(audit_apm_hfs(v,source,length,&scan))goto done;
        dolly_block_close(source);source=NULL;
    }
#endif
    if(!dolly_amiga_guard_read(&scan.mount_guard,v->w,&scan.device,start,length,0)) {
        why="Cannot isolate the selected source for a consistent audit.";
        goto done;
    }
    if(dolly_block_open_backend(start+length,audit_device_absolute_read,
                                audit_device_no_close,&scan,&source)
         !=DOLLY_BLOCK_OK) {
        why="Cannot open the bounded audit reader.";
        goto done;
    }
#ifdef DOLLY_QA_SHAPESHIFTER_RESIZE
    if(v->mode==VET_AUDIT && scan.is_rdb_partition &&
       audit_partition_hfs(v,source,start,length,scan.rdb_dos_type,scan.geometry.block_count*512u)) {
        if(!dolly_amiga_read_guard_check(scan.mount_guard)) {
            v->hfs_repair_available=v->repair_available=0;
            why="Source filesystem changed during the audit.";
        }
        goto done;
    }
#endif
    DollyVetReport result;
    if(v->mode==VET_VALIDATE) {
        const DollyVetLayout layout={start,length,512u,fs.reserved,fs.dos_type};
        result=dolly_vet_validate_ffs(source,endpoint->kind==DOLLY_ENDPOINT_UNIT?NULL:&layout,
                                   fs.preallocated,&hooks,pick_partition,v,&v->repair_layout);
    } else if(endpoint->kind==DOLLY_ENDPOINT_UNIT)
        result=dolly_vet_disk_pick_layout(source,&hooks,pick_partition,v,&v->repair_layout);
    else {
        const DollyVetLayout layout={start,length,512u,fs.reserved,fs.dos_type};
        result=fs.dos_type?dolly_vet_device_volume(source,&layout,fs.preallocated,&hooks):
                          dolly_vet_volume(source,&layout,&hooks);
        v->repair_layout=layout;
        v->repair_layout.dos_type=result.dos_type;
    }
    audit_result(v,result);
    if(!dolly_amiga_read_guard_check(scan.mount_guard))
        why="Source filesystem changed during the audit.";
    else if(result.outcome==DOLLY_VET_FINDINGS && !v->stop_now) {
        v->vet_device=scan.device;
        v->vet_capacity=scan.geometry.block_count*512u;
        snprintf(v->vet_device_name,sizeof(v->vet_device_name),"%s",scan.device_name);
        v->vet_raw_copy=endpoint->kind!=DOLLY_ENDPOINT_UNIT && !scan.is_rdb_partition &&
            (v->repair_layout.dos_type>>8)==UINT32_C(0x444f53) && fs.reserved==2u;
    }
done:
    dolly_block_close(source);
    dolly_surface_close(&scan);
    dolly_surface_log_clear(&scan.log);
    dolly_warnings_clear(&warnings);
    if(why) {
        add_line(v,DOLLY_VET_ISSUE,DOLLY_VET_NO_BLOCK,why);
        v->result=DOLLY_TEXT(VET_AUDIT_INCOMPLETE);
        v->result_level=DOLLY_VET_ISSUE;
        v->reached_end=0;
    }
}

static int same_vet_layout(const DollyVetLayout *a,const DollyVetLayout *b) {
    return a->start==b->start && a->length==b->length && a->block_bytes==b->block_bytes &&
           a->reserved==b->reserved && a->dos_type==b->dos_type;
}

static int select_repair_partition(void *ctx,const DollyVetPartition *choices,unsigned count) {
    VetWindow *v=ctx;
    for(unsigned i=0;i<count;++i)
        if(same_vet_layout(&choices[i].layout,&v->repair_layout))return (int)i;
    return -2;
}

static int vet_logical_binding(const VetWindow *v) {
    if(!v->vet_selected || v->vet_selected->kind!=DOLLY_ENDPOINT_LOGICAL)return 1;
    DollyPhysicalEntry device;
    DollyDosFsGeometry fs;
    uint64_t start,length;
    ULONG block;
    return dolly_logical_extent_fs(v->path,&device,&start,&length,&block,NULL,&fs) &&
        !strcmp(device.driver,v->vet_device.driver) && device.unit==v->vet_device.unit &&
        start==v->repair_layout.start && length==v->repair_layout.length && block==512u &&
        fs.reserved==v->repair_layout.reserved && fs.dos_type==v->repair_layout.dos_type;
}

typedef struct VetCopyPreview {
    DollySurfaceScan *scan;
    uint64_t start,length,prefix;
} VetCopyPreview;

static DollyBlockReadResult native_copy_preview_read(void *context,uint64_t offset,
                                                     void *buffer,size_t bytes) {
    VetCopyPreview *p=context;
    if((offset<=p->prefix && bytes<=p->prefix-offset) ||
       (offset>=p->start && offset-p->start<=p->length && bytes<=p->length-(offset-p->start)))
        return audit_device_read(p->scan,offset,buffer,bytes);
    return (DollyBlockReadResult){DOLLY_BLOCK_ERANGE,0};
}

static const char *open_native_copy(VetWindow *v,DollySurfaceScan *scan,DollyBlockSource **source,
                                    DollyVetLayout *layout,VetCopyPreview *preview,
                                    DollyWarnings *review) {
    if(!vet_logical_binding(v))return "The selected logical device changed.";
    *layout=v->repair_layout;
    if(v->vet_disk_reader) {
        if(!dolly_amiga_recheck_scanned_rdb_disk(v->vet_disk))
            return "The scanned offline disk changed.";
        *source=v->vet_disk_reader; /* Owned by the audit window. */
        return NULL;
    }
    if(!v->vet_capacity || !v->vet_selected)return "No verified backing device.";
    DollyEndpoint endpoint=*v->vet_selected;
    if(!v->vet_raw_copy) {
        endpoint.kind=DOLLY_ENDPOINT_UNIT;
        snprintf(endpoint.path,sizeof(endpoint.path),"%s / Unit %lu",
                 v->vet_device.driver,(unsigned long)v->vet_device.unit);
    }
    endpoint.outside_range=DOLLY_RANGE_STRICT;
    DollyWarnings preview_warnings={0};
    DollyWarnings *warnings=preview?&preview_warnings:review;
    const unsigned first=warnings->count;
    const int opened=dolly_surface_open(scan,&endpoint,v->w,DOLLY_IO_SOURCE,0,warnings);
    dolly_warnings_clear(&preview_warnings);
    if(!opened)return scan->failure?scan->failure:"Could not open the backing device.";
    const uint64_t start=scan->first_lba*512u,length=scan->total*512u;
    if(scan->geometry.block_count*512u!=v->vet_capacity ||
       strcmp(scan->device_name,v->vet_device_name) ||
       strcmp(scan->device.driver,v->vet_device.driver) || scan->device.unit!=v->vet_device.unit ||
       (v->vet_raw_copy && (start!=layout->start || length!=layout->length)) ||
       (!v->vet_raw_copy && (start || length!=v->vet_capacity)))
        return "The backing device or selected extent changed.";
    /* Previewing a repair of a selected volume must not inhibit other
     * volumes on its disk. The preview can see only the selected extent
     * and RDB metadata; the actual whole-device copy locks the full range. */
    const int scoped=preview && !v->vet_raw_copy &&
        v->vet_selected->kind!=DOLLY_ENDPOINT_UNIT && layout->start;
    if(!preview && v->vet_selected->kind!=DOLLY_ENDPOINT_UNIT && !v->vet_raw_copy &&
       !dolly_warning_add(review,DOLLY_TEXT(VET_WHOLE_BACKING_DISK),
            "The repaired image includes the whole backing disk. Dolly must temporarily isolate all of its volumes.",
            "Continue"))
        return "Could not collect the backing disk warning.";
    if(!preview && review->count>first) {
        review->keep_window=1;
        if(!dolly_warnings_review(v->w,review))
            return "Copy cancelled before isolating the backing disk.";
        review->keep_window=0;
        /* The endpoint was local to this open. Earlier rows are read-only. */
        for(unsigned i=first;i<review->count;++i)review->items[i]->settings=NULL;
    }
    if(!vet_logical_binding(v) ||
       !dolly_amiga_guard_read(&scan->mount_guard,v->w,&scan->device,
                              scoped?layout->start:start,scoped?layout->length:length,0))
        return "Could not isolate the backing device for a consistent repair copy.";
    if(scoped) {
        const uint64_t cap=16u*1024u*1024u;
        *preview=(VetCopyPreview){scan,layout->start,layout->length,
                                 layout->start<cap?layout->start:cap};
    }
    if(dolly_block_open_backend(length,scoped?native_copy_preview_read:audit_device_read,
                            audit_device_no_close,scoped?(void *)preview:(void *)scan,source)!=DOLLY_BLOCK_OK)
        return "Could not allocate the repair copy reader.";
    if(v->vet_raw_copy)layout->start=0; /* A raw OFS/FFS volume has no embedded RDB. */
    return NULL;
}

static int native_copy_separate(VetWindow *v,BPTR drawer) {
    DollyPhysicalEntry target;
    uint64_t start,length;
    const int kind=dolly_physical_from_lock(drawer,&target,&start,&length);
    if(kind==2)return 1; /* Explicitly recognized RAM: (not a durable journal). */
    if(kind!=1 || !length)return 0;
    return target.unit!=v->vet_device.unit || strcasecmp(target.driver,v->vet_device.driver)!=0;
}

/* The ordinary PFS audit cannot follow an index with the wrong ordinal.
 * Only the dedicated planner may turn this incomplete scan into a write plan. */
static int pfs_index_repair_candidate(uint32_t type,DollyVetOutcome outcome) {
    return type==UINT32_C(0x50465303) &&
           (outcome==DOLLY_VET_INCOMPLETE || outcome==DOLLY_VET_FINDINGS);
}

static int pfs_repair_copy_available(DollyBlockSource *source,const DollyVetLayout *layout,
    const DollyVetHooks *hooks,DollyVetRootChecksumPlan *candidate) {
    DollyVetPfsBitmapCopyPlan plan={0};
    const int ok=dolly_vet_plan_pfs_counter_copy(source,layout,hooks,candidate) ||
        dolly_vet_plan_pfs_bitmap_copy(source,layout,hooks,&plan);
    dolly_vet_pfs_bitmap_copy_free(&plan);
    return ok;
}

static int sfs_root_copy_available(DollyBlockSource *source,const DollyVetLayout *layout,
    const DollyVetHooks *hooks,DollyVetRootChecksumPlan *candidate) {
    if(dolly_vet_plan_sfs_root_copy(source,layout,hooks,candidate))return 1;
    DollyVetRootChecksumPlan *pair=malloc(2u*sizeof(*pair));
    const int ok=pair && dolly_vet_plan_sfs_double_checksum_copy(source,layout,hooks,pair);
    free(pair);
    return ok;
}

/* Unlike the ordinary DOS/0 and DOS/1 planner, Validate never offers
 * a repair that would clear allocations with unconfirmed owners. */
static int validate_keeps_allocations(const VetWindow *v,const DollyVetBitmapPlan *bitmap) {
    return v->mode!=VET_VALIDATE || bitmap->newly_free==0u;
}

static int eligible_repair_copy(VetWindow *v,DollyBlockSource *source,const DollyVetLayout *selected) {
    const uint64_t size=dolly_block_size(source);
    if(!size || size%512u || selected->block_bytes!=512u ||
       size>(selected->dos_type==UINT32_C(0x50465303)?DOLLY_VET_PFS_COPY_MAX_BYTES:INT32_MAX))return 0;
    /* Validate that the exact audited extent belongs to the source used
     * for the copy, not merely a matching DosType on another partition. */
    const DollyVetHooks check={v,tick,NULL};
    DollyVetLayout found={0};
    const DollyVetLayout previous=v->repair_layout;
    v->repair_layout=*selected;
    const DollyVetReport r=dolly_vet_image_pick_layout(source,&check,select_repair_partition,v,&found);
    v->repair_layout=previous;
    const int pfs_index=pfs_index_repair_candidate(selected->dos_type,r.outcome);
    if((r.outcome!=DOLLY_VET_FINDINGS && !pfs_index) || !same_vet_layout(&found,selected))return 0;
    DollyVetRootChecksumPlan *candidate=malloc(sizeof(*candidate));
    if(!candidate)return 0;
    DollyVetSfsBitmapCopyPlan sfs={0};
    DollyVetBitmapPlan bitmap={0};
    DollyVetCachePlan cache={0};
    DollyVetCommentDetach comment={0};
    int ok=0;
    if((selected->dos_type>>8)==UINT32_C(0x534653))
        ok=dolly_vet_plan_sfs_bitmap_copy(source,selected,&check,&sfs) ||
           sfs_root_copy_available(source,selected,&check,candidate);
    else if(selected->dos_type==UINT32_C(0x50465303))
        ok=(r.outcome==DOLLY_VET_FINDINGS && pfs_repair_copy_available(source,selected,&check,candidate)) ||
           (pfs_index && !v->stop_now && dolly_vet_plan_pfs_index_sequence_copy(source,selected,&check,candidate));
    else
        ok=dolly_vet_plan_ffs_copy(source,selected,&check,candidate,&bitmap,&cache,&comment)!=DOLLY_VET_FFS_COPY_NONE &&
           validate_keeps_allocations(v,&bitmap);
    dolly_vet_sfs_bitmap_copy_free(&sfs);
    dolly_vet_bitmap_plan_free(&bitmap);
    dolly_vet_cache_plan_free(&cache);
    free(candidate);
    return ok && !v->stop_now;
}

static void probe_native_copy(VetWindow *v) {
    if(!v->vet_capacity || !AslBase || v->stop_now || !v->w)return;
    DollySurfaceScan scan={0};
    DollyBlockSource *source=NULL;
    DollyVetLayout copy_layout={0};
    VetCopyPreview preview={0};
    const DollyVetStage stage=v->stage;
    const uint64_t bytes=v->bytes;
    if(!open_native_copy(v,&scan,&source,&copy_layout,&preview,NULL))
        v->vet_copy_repair=eligible_repair_copy(v,source,&copy_layout) &&
                           dolly_amiga_read_guard_check(scan.mount_guard);
    if(source!=v->vet_disk_reader)dolly_block_close(source);
    dolly_surface_close(&scan);
    dolly_surface_log_clear(&scan.log);
    v->bytes=bytes;v->stage=stage;
}

/* A native write is limited to a conventional RDB at sector zero on an
 * already offline fixed disk. Audit for all other endpoint types stays read-only. */
static int vet_native_map(VetWindow *v,uint32_t *hash) {
    unsigned char sector[512];
    DollyBlockSource *src=v->vet_disk_reader;
    const uint64_t start=v->repair_layout.start;
    const uint64_t length=v->repair_layout.length;
    const uint64_t capacity=dolly_block_size(src);
    const uint64_t legacy_prefix=(uint64_t)DOLLY_RDB_PLACEMENT_MAX_SECTORS*512u;
    const int legacy=(v->repair_layout.dos_type>>8)==UINT32_C(0x444f53);
    if(start<legacy_prefix || !length || start%512u || length%512u ||
       start>capacity || length>capacity-start ||
       !(v->unformat_scope?dolly_amiga_read_guard_check(v->unformat_scope->mount_guard):
                            dolly_amiga_recheck_scanned_rdb_disk(v->vet_disk)) ||
       dolly_block_read(src,0,sector,sizeof(sector)).status!=DOLLY_BLOCK_OK ||
       memcmp(sector,"RDSK",4u) || (sector[510]==0x55u && sector[511]==0xaau))
        return 0;
    /* Fingerprint all declared RDB sectors, including embedded handlers.
     * Keep the original bounds and fingerprint for DVM1/DVM2. */
    const uint32_t hi=((uint32_t)sector[132]<<24)|((uint32_t)sector[133]<<16)|
                      ((uint32_t)sector[134]<<8)|sector[135];
    const uint64_t declared=((uint64_t)hi+1u)*512u;
    if((legacy && declared>legacy_prefix) || declared>start || declared>16u*1024u*1024u)return 0;
    const uint64_t prefix=declared>legacy_prefix?declared:legacy_prefix;
    DollyChecksum state;
    dolly_checksum_init(&state);
    /* Same RDB bytes, fewer device commands; the offline reader rechecks
     * registration, open count and change number on every batch. */
    enum { MAP_BATCH=4096 };
    unsigned char *map=malloc(MAP_BATCH);
    if(!map)return 0;
    int ok=1;
    for(uint64_t off=0;off<prefix && ok;) {
        const size_t n=prefix-off<MAP_BATCH?(size_t)(prefix-off):MAP_BATCH;
        ok=dolly_block_read(src,off,map,n).status==DOLLY_BLOCK_OK &&
           !dolly_checksum_update(&state,map,n);
        off+=n;
    }
    free(map);
    if(!ok)return 0;
    /* DVM1/DVM2 also fingerprint the unchanged OFS/FFS boot sector.
     * For SFS the partition's first sector can itself be the repair. */
    if((v->repair_layout.dos_type>>8)==UINT32_C(0x444f53) &&
       (dolly_block_read(src,start,sector,sizeof(sector)).status!=DOLLY_BLOCK_OK ||
        dolly_checksum_update(&state,sector,sizeof(sector))))return 0;
    *hash=dolly_checksum_final(&state);
    return 1;
}

static int vet_extended_ofs_bitmap(uint32_t type) {
    return type==UINT32_C(0x444f5302) || type==UINT32_C(0x444f5304) ||
           type==UINT32_C(0x444f5306);
}

static int vet_special_type(uint32_t type) {
    return type==UINT32_C(0x53465300) || type==UINT32_C(0x53465302) ||
           type==UINT32_C(0x50465303);
}

static int selected_offline_partition_matches(const DollyEndpoint *ep,const char *label,
                                              DollyBlockSource *source) {
    DollyRdb *rdb=malloc(sizeof(*rdb));
    if(!rdb)return 0;
    int match=0;
    if(dolly_rdb_scan(source,0,512u,DOLLY_RDB_PLACEMENT_MAX_SECTORS,rdb)==DOLLY_RDB_OK &&
       ep->partition<rdb->partition_count) {
        const DollyPartition *part=&rdb->partitions[ep->partition];
        match=!strcmp(part->name,label) && part->start_bytes==ep->partition_start_bytes &&
            part->length_bytes==ep->partition_length_bytes &&
            (!ep->selected_rdb_dos_type || part->dos_type==ep->selected_rdb_dos_type);
    }
    free(rdb);
    return match;
}

/* A supported selected PART can be inspected with standard Inhibit,
 * without asking unrelated volumes on the same unit to go offline. */
static void close_unformat_scope(VetWindow *v) {
    if(!v->unformat_scope)return;
    dolly_block_close(v->vet_disk_reader);v->vet_disk_reader=NULL;
    dolly_surface_close(v->unformat_scope);
    dolly_surface_log_clear(&v->unformat_scope->log);
    free(v->unformat_scope);v->unformat_scope=NULL;
}

static const char *open_unformat_scope(VetWindow *v,const DollyEndpoint *ep) {
    DollySurfaceScan *whole=calloc(1,sizeof(*whole));
    DollySurfaceScan one={0};
    DollyWarnings warnings={0};
    const char *why="Could not open the selected partition for review.";
    if(!whole || !dolly_surface_open(&one,ep,v->w,DOLLY_IO_SOURCE,0,&warnings) ||
       !one.is_rdb_partition || one.rdb_overlaps_reserved || one.rdb_size_block!=512u ||
       one.rdb_sectors_per_block!=1u || one.rdb_sector_origin ||
       !dolly_unformat_selective_native_apply_type(one.rdb_dos_type) ||
       one.rdb_dos_type!=ep->selected_rdb_dos_type || one.rdb_preallocated_blocks)goto done;
    char driver[DOLLY_PHYS_DRIVER_LEN];
    ULONG unit=0;
    const char *tail=dolly_amiga_parse_unit(ep->path,driver,sizeof(driver),&unit);
    if(!tail || strncmp(tail," / ",3) || !tail[3])goto done;
    DollyEndpoint full=*ep;
    full.kind=DOLLY_ENDPOINT_UNIT;
    snprintf(full.path,sizeof(full.path),"%s / Unit %lu",driver,(unsigned long)unit);
    if(!dolly_surface_open(whole,&full,v->w,DOLLY_IO_SOURCE,0,&warnings) ||
       whole->geometry.block_count!=one.geometry.block_count ||
       strcmp(whole->device_name,one.device_name) ||
       !dolly_warnings_review(v->w,&warnings) ||
       !dolly_amiga_guard_read(&whole->mount_guard,v->w,&whole->device,
                                ep->partition_start_bytes,ep->partition_length_bytes,0))
        goto done;
    const uint64_t bytes=whole->geometry.block_count*512u;
    if(dolly_block_open_backend(bytes,audit_device_read,audit_device_no_close,whole,&v->vet_disk_reader)
       !=DOLLY_BLOCK_OK)goto done;
    v->unformat_scope=whole;
    v->repair_layout=(DollyVetLayout){ep->partition_start_bytes,ep->partition_length_bytes,512u,
                                     one.rdb_reserved_blocks,one.rdb_dos_type};
    if(!selected_offline_partition_matches(ep,tail+3,v->vet_disk_reader) ||
       !vet_native_map(v,&v->vet_disk_map)) {
        close_unformat_scope(v);
        whole=NULL;
        goto done;
    }
    v->vet_device=whole->device;
    v->vet_capacity=bytes;
    whole=NULL;
    why=NULL;
done:
    if(whole) {
        dolly_surface_close(whole);
        dolly_surface_log_clear(&whole->log);
        free(whole);
    }
    dolly_surface_close(&one);
    dolly_surface_log_clear(&one.log);
    dolly_warnings_clear(&warnings);
    return why;
}

static int select_native_partition(void *ctx,const DollyVetPartition *choices,unsigned count) {
    VetWindow *v=ctx;
    for(unsigned i=0;i<count;++i)
        if(choices[i].layout.start==v->vet_selected->partition_start_bytes &&
           choices[i].layout.length==v->vet_selected->partition_length_bytes &&
           (!v->vet_selected->selected_rdb_dos_type ||
            choices[i].layout.dos_type==v->vet_selected->selected_rdb_dos_type))
            return (int)i;
    return -2;
}

static void probe_offline_actions(VetWindow *v,DollyVetOutcome outcome) {
    const uint32_t type=v->repair_layout.dos_type;
    if(!AslBase || v->stop_now || !v->w || !vet_native_map(v,&v->vet_disk_map))return;
    if(v->mode==VET_UNFORMAT) {
        if(type>=UINT32_C(0x444f5300) && type<=UINT32_C(0x444f5307))
            v->vet_native_repair=1;
        return;
    }
    if((type>>8)==UINT32_C(0x444f53)) {
        if(outcome==DOLLY_VET_FINDINGS || (outcome==DOLLY_VET_CHECKED && v->reached_end)) {
            int repair=outcome==DOLLY_VET_FINDINGS;
            if(repair && v->mode==VET_VALIDATE) {
                const DollyVetStage stage=v->stage;
                const uint64_t bytes=v->bytes;
                const DollyVetHooks check={v,tick,NULL};
                DollyVetBitmapPlan bitmap={0};
                DollyVetBitmapJournal *journal=malloc(sizeof(*journal));
                DollyVetRootChecksumPlan root;
                repair=(dolly_vet_bitmap_plan(v->vet_disk_reader,&v->repair_layout,&check,&bitmap) &&
                        bitmap.count && validate_keeps_allocations(v,&bitmap) && journal &&
                        dolly_vet_bitmap_journal_build(v->vet_disk_reader,&v->repair_layout,&bitmap,
                                                       v->path,v->vet_disk_map,journal)) ||
                    (!v->stop_now && journal &&
                     dolly_vet_metadata_journal_plan(v->vet_disk_reader,&v->repair_layout,&check,
                                                    v->path,v->vet_disk_map,journal,NULL)) ||
                    (!v->stop_now &&
                     dolly_vet_repair_root_checksum(v->vet_disk_reader,&v->repair_layout,&check,&root));
                free(journal);
                dolly_vet_bitmap_plan_free(&bitmap);
                v->stage=stage;v->bytes=bytes;
            }
            if(!v->stop_now) {
                v->vet_native_repair=1;
                v->vet_restore_offer=!repair;
            }
        }
    } else if(vet_special_type(type)) {
        if(outcome==DOLLY_VET_FINDINGS || pfs_index_repair_candidate(type,outcome)) {
            const DollyVetStage stage=v->stage;
            const uint64_t bytes=v->bytes;
            const DollyVetHooks check={v,tick,NULL};
            DollyVetBitmapJournal *j=malloc(sizeof(*j));
            const int eligible=j && dolly_vet_special_journal_plan(v->vet_disk_reader,&v->repair_layout,
                                               &check,v->path,v->vet_disk_map,j);
            free(j);
            v->stage=stage;v->bytes=bytes;
            if(eligible && !v->stop_now) {v->vet_native_repair=1;return;}
        }
        /* A partially applied journal can make the current audit
         * incomplete. Offer restore, never a speculative forward write. */
        if(!v->stop_now) {v->vet_native_repair=1;v->vet_restore_offer=1;}
    }
}

static const char *audit_offline_repair_disk(VetWindow *v,const DollyEndpoint *ep) {
    if(ep->kind!=DOLLY_ENDPOINT_UNIT && ep->kind!=DOLLY_ENDPOINT_PARTITION)
        return "Select a physical disk or RDB partition.";
    char driver[DOLLY_PHYS_DRIVER_LEN];
    ULONG unit;
    const char *tail=dolly_amiga_parse_unit(ep->path,driver,sizeof(driver),&unit);
    if(!tail || (ep->kind==DOLLY_ENDPOINT_UNIT && *tail) ||
       (ep->kind==DOLLY_ENDPOINT_PARTITION && (strncmp(tail," / ",3) || !tail[3])))
        return "The selected device or partition address is invalid.";
    const char *why=dolly_amiga_open_scanned_vet_disk(driver,unit,&v->vet_disk,&v->vet_disk_reader);
    if(why)return why;
    if(ep->kind==DOLLY_ENDPOINT_PARTITION &&
       !selected_offline_partition_matches(ep,tail+3,v->vet_disk_reader)) {
        dolly_block_close(v->vet_disk_reader);v->vet_disk_reader=NULL;
        dolly_amiga_close_scanned_rdb_disk(v->vet_disk);v->vet_disk=NULL;
        return "The selected partition no longer matches the disk's RDB.";
    }
#ifdef DOLLY_QA_SHAPESHIFTER_RESIZE
    const uint64_t capacity=dolly_block_size(v->vet_disk_reader);
    if(v->mode==VET_AUDIT &&
       ((ep->kind==DOLLY_ENDPOINT_UNIT && audit_apm_hfs(v,v->vet_disk_reader,capacity,NULL)) ||
        (ep->kind==DOLLY_ENDPOINT_PARTITION &&
         audit_partition_hfs(v,v->vet_disk_reader,ep->partition_start_bytes,
                             ep->partition_length_bytes,ep->selected_rdb_dos_type,capacity)))) {
        dolly_block_close(v->vet_disk_reader);v->vet_disk_reader=NULL;
        dolly_amiga_close_scanned_rdb_disk(v->vet_disk);v->vet_disk=NULL;
        return NULL;
    }
#endif
    const DollyVetHooks hooks={v,tick,add_line};
    const DollyVetPick pick=ep->kind==DOLLY_ENDPOINT_PARTITION?select_native_partition:pick_partition;
    const DollyVetReport r=v->mode==VET_VALIDATE?
        dolly_vet_validate_ffs(v->vet_disk_reader,NULL,0u,&hooks,pick,v,&v->repair_layout):
        dolly_vet_disk_pick_layout(v->vet_disk_reader,&hooks,pick,v,&v->repair_layout);
    if(ep->kind==DOLLY_ENDPOINT_PARTITION &&
       (v->repair_layout.start!=ep->partition_start_bytes ||
        v->repair_layout.length!=ep->partition_length_bytes ||
        (ep->selected_rdb_dos_type && ep->selected_rdb_dos_type!=v->repair_layout.dos_type))) {
        dolly_block_close(v->vet_disk_reader);v->vet_disk_reader=NULL;
        dolly_amiga_close_scanned_rdb_disk(v->vet_disk);v->vet_disk=NULL;
        memset(&v->repair_layout,0,sizeof(v->repair_layout));
        return v->stop_now ? "Disk check stopped." :
               "The scanned partition does not match the selected range or filesystem.";
    }
    audit_result(v,r);
    snprintf(v->vet_device.driver,sizeof(v->vet_device.driver),"%s",driver);
    v->vet_device.unit=unit;
    v->vet_capacity=dolly_block_size(v->vet_disk_reader);
    probe_offline_actions(v,r.outcome);
    return NULL;
}

static int vet_native_plan(VetWindow *v,DollyVetRootChecksumPlan *plan) {
    uint32_t hash;
    DollyVetLayout selected={0};
    const DollyVetHooks check={v,tick,NULL};
    if(!vet_native_map(v,&hash) || hash!=v->vet_disk_map)return 0;
    const DollyVetReport r=dolly_vet_disk_pick_layout(v->vet_disk_reader,&check,
                                      select_repair_partition,v,&selected);
    return r.outcome==DOLLY_VET_FINDINGS && !v->stop_now &&
           same_vet_layout(&selected,&v->repair_layout) &&
           dolly_vet_repair_root_checksum(v->vet_disk_reader,&selected,&check,plan);
}

static int read_vet_backup(const char *path,unsigned char *packet,DollyVetJournal *journal) {
    BPTR lock=Lock((STRPTR)path,ACCESS_READ),file=0;
    struct FileInfoBlock *info=AllocDosObject(DOS_FIB,NULL);
    if(lock && info && Examine(lock,info) && info->fib_DirEntryType<0 &&
       info->fib_Size==DOLLY_VET_JOURNAL_BYTES)file=OpenFromLock(lock);
    if(info)FreeDosObject(DOS_FIB,info);
    if(!file) {
        if(lock)UnLock(lock);
        return 0;
    }
    unsigned char trailing;
    const int ok=Read(file,packet,DOLLY_VET_JOURNAL_BYTES)==DOLLY_VET_JOURNAL_BYTES &&
                 Read(file,&trailing,1)==0;
    return Close(file) && ok && dolly_vet_journal_decode(packet,DOLLY_VET_JOURNAL_BYTES,journal);
}

static int vet_journal_progress(void *context,uint64_t checked) {
    VetWindow *v=context;
    v->repair_bytes=checked;
    pump(v);
    draw(v,0);
    notify_parent(v,0);
    return !v->stop_now && v->w;
}

static int vet_journal_matches(VetWindow *v,const DollyVetJournal *j) {
    uint64_t root;
    return j->disk_bytes==dolly_block_size(v->vet_disk_reader) &&
           j->map_crc==v->vet_disk_map && !strcmp(j->endpoint,v->path) &&
           same_vet_layout(&j->layout,&v->repair_layout) &&
           dolly_vet_root_sector_offset(v->vet_disk_reader,&v->repair_layout,&root) &&
           root==j->plan.offset;
}

/* Keep the selected backup policy visible while ASL chooses a path and
 * the exact write plan is appended. Choosing a policy never writes. */
static int vet_choose_backup_policy(VetWindow *v,DollyWarnings *review,
                                    const char *save,const char *session) {
    const unsigned first=review->count;
    if(!dolly_warning_add(review,save,
            "Save and verify a rollback file on a separate persistent volume before writing.",
            DOLLY_TEXT(VET_SELECT_FILE)) ||
       !dolly_warning_add(review,session,
            "Keep undo in memory only. Closing Disk Vet or restarting loses the ability to undo.",
            session))return 0;
    const int choice=dolly_warnings_choose_and_keep(v->w,review,first);
    review->select_one=0;
    review->keep_window=0;
    return choice;
}

static void run_repair_native_single(VetWindow *v,DollyWarnings *review) {
    v->repair_requested=0;
    if(!v->repair_available || !v->w || !AslBase)return;
    const int reuse=v->vet_undo!=NULL,undo=reuse || v->vet_restore_offer;
    const char *why="Disk or partition changed, or no isolated checksum repair passed verification. No sectors written.";
    BPTR drawer=0;
    DollyVetJournal *j=reuse?v->vet_undo:calloc(1,sizeof(*j));
    DollyVetRootChecksumPlan *check=NULL;
    unsigned char *packet=NULL;
    char path[256]={0},warning[760];
    uint32_t hash;
    v->running=1;v->stop_now=0;v->repair_phase=1;
    v->result=undo?"Checking whether restore is safe":"Checking whether a repair is safe";
    if(!layout(v) || !j)goto done;
    notify_parent(v,0);
    if(!vet_native_map(v,&hash) || hash!=v->vet_disk_map)goto done;
    if(!undo) {
        if(!vet_native_plan(v,&j->plan) || !v->w || v->stop_now)goto done;
        why=DOLLY_TEXT(VET2_NO_SECTORS_CANCELLED);
        const int choice=vet_choose_backup_policy(v,review,"Save backup","No file");
        if(choice!=1 && choice!=2)goto done;
        if(choice==1) {
            why="Backup cancelled or not on a separate persistent volume. No sectors written.";
            if(!dolly_amiga_pick_named_rdb_save(review->retained_window,"Save original sector","disk-vet-sector.dvb",path) ||
               !(drawer=dolly_amiga_lock_rdb_drawer(path)))goto done;
            BPTR ram=Lock((STRPTR)"RAM:",ACCESS_READ);
            const int separate=ram && SameLock(drawer,ram)==LOCK_DIFFERENT;
            if(ram)UnLock(ram);
            if(!separate || !dolly_amiga_recheck_scanned_rdb_disk(v->vet_disk))goto done;
        }
        if(strlen(v->path)>=sizeof(j->endpoint))goto done;
        j->disk_bytes=(uint32_t)dolly_block_size(v->vet_disk_reader);
        j->map_crc=v->vet_disk_map;
        j->layout=v->repair_layout;
        strcpy(j->endpoint,v->path);
    } else {
        if(reuse)strcpy(path,v->vet_backup);
        else {
            why=DOLLY_TEXT(VET2_NO_SECTORS_SELECTION);
            if(!dolly_amiga_pick_named_backup_open(review->retained_window?review->retained_window:v->w,"Select sector backup","disk-vet-sector.dvb",path))goto done;
            why="Invalid, damaged or older sector backup. No sectors written.";
            packet=malloc(DOLLY_VET_JOURNAL_BYTES);
            if(!packet || !read_vet_backup(path,packet,j))goto done;
        }
        why="Backup does not match the scanned disk, partition or root sector. No sectors written.";
        if(!vet_journal_matches(v,j))goto done;
    }
    snprintf(warning,sizeof(warning),"%s\nDisk: %s\nAbsolute LBA: %lu\nBackup: %s\n\n%s",
        undo?"Restore the original sector (including the bad checksum)?":"Repair the OFS/FFS root-block checksum on disk?",
        v->path,(unsigned long)(j->plan.offset/512u),*path?path:"None (in-memory undo only)",
        undo?"The entire disk must match the backup except for the verified repair. The disk stays offline.":
        drawer?DOLLY_TEXT(VET2_VERIFY_BACKUP_PREWRITE):
               DOLLY_TEXT(VET2_NO_BACKUP_LOSES_UNDO));
    why=DOLLY_TEXT(VET2_NO_SECTORS_CANCELLED);
    if(!dolly_warning_add(review,undo?"Restore original sector":"Repair root checksum",
                          warning,undo?"Restore sector":"Write sector")) {
        why="Could not collect the sector write confirmation. No sectors written.";
        goto done;
    }
    if(!dolly_warnings_review(v->w,review))goto done;
    dolly_warnings_clear(review);
    pump(v);
    if(v->stop_now || !v->w)goto done;

    v->repair_phase=4;v->repair_size=j->disk_bytes;v->repair_bytes=0;
    v->result=undo?"Comparing the disk with the backup":"Fingerprinting the original disk";
    why="Disk comparison failed or stopped. No sectors written.";
    if(!dolly_vet_journal_disk_crc(v->vet_disk_reader,&j->plan,undo,vet_journal_progress,v,&hash) ||
       (undo && hash!=j->disk_crc))goto done;
    v->repair_phase=1;
    if(!undo) {
        j->disk_crc=hash;
        if(drawer) {
            why="Could not save and verify the backup. No sectors written.";
            packet=malloc(DOLLY_VET_JOURNAL_BYTES);
            if(!packet || !dolly_vet_journal_encode(j,packet,DOLLY_VET_JOURNAL_BYTES))goto done;
            const DollyRdbRecoveryFile output={drawer,path};
            if(!dolly_amiga_save_rdb_recovery((void *)&output,packet,DOLLY_VET_JOURNAL_BYTES))goto done;
        }
        why="Not enough memory to verify the repair. No sectors written.";
        check=malloc(sizeof(*check));
        if(!check)goto done;
        why="Disk or selected root changed after review. No sectors written.";
        v->result="Checking whether a repair is safe";
        if(!vet_native_plan(v,check) || check->offset!=j->plan.offset ||
           memcmp(check->before,j->plan.before,512u) || memcmp(check->after,j->plan.after,512u))goto done;
    }
    pump(v);
    why="Offline or sector verification failed. No sectors written.";
    if(v->stop_now || !v->w || !vet_native_map(v,&hash) || hash!=v->vet_disk_map)goto done;
    DollyVetSectorIO io;
    dolly_amiga_scanned_vet_io(v->vet_disk,j->plan.offset,&io);
    const DollyVetSectorResult result=dolly_vet_root_sector_write(&j->plan,&io,1,undo);
    if(result==DOLLY_VET_SECTOR_REFUSED)goto done;
    if(!undo) {
        v->vet_undo=j;
        strcpy(v->vet_backup,path);
    }
    why=*path?"The sector write could not be verified. Keep the backup and do not mount the disk.":
              "The sector write could not be verified. Keep Disk Vet open and do not mount the disk.";
    if(result!=DOLLY_VET_SECTOR_VERIFIED)goto done;
    if(undo) {
        v->vet_undo=NULL;
        v->vet_restore_offer=0;
        v->reached_end=1;
    } else {
        const DollyVetHooks verify={v,tick,add_line};
        v->result="Auditing repaired disk";
        const DollyVetReport final=dolly_vet_volume(v->vet_disk_reader,&v->repair_layout,&verify);
        why=*path?DOLLY_TEXT(VET2_AUDIT_FAILED_KEEP_BACKUP):
                  DOLLY_TEXT(VET2_AUDIT_FAILED_KEEP_OPEN);
        if(final.outcome!=DOLLY_VET_CHECKED || !final.reached_end || final.issues ||
           !vet_native_map(v,&hash) || hash!=v->vet_disk_map)goto done;
        v->reached_end=1;
    }
    why=NULL;
done:
    dolly_warnings_clear(review);
    if(drawer)UnLock(drawer);
    free(packet);free(check);
    if(j!=v->vet_undo)free(j);
    v->repair_phase=0;v->stop_now=0;
    v->result=why?"Disk repair action not completed":
              undo?"Original sector restored and verified":"Disk repair written and audited";
    if(why)add_line(v,DOLLY_VET_ISSUE,DOLLY_VET_NO_BLOCK,why);
    finish_diagnostic_view(v,why?DOLLY_VET_ISSUE:DOLLY_VET_INFO);
    if(v->w)vet_result_review(v->w,DOLLY_TEXT(VET_TITLE_DISK_REPAIR),v->result,why,NULL);
}

static int read_bitmap_backup(const char *path,DollyVetBitmapJournal *j) {
    BPTR lock=Lock((STRPTR)path,ACCESS_READ),file=0;
    struct FileInfoBlock *info=AllocDosObject(DOS_FIB,NULL);
    LONG bytes=0;
    if(lock && info && Examine(lock,info) && info->fib_DirEntryType<0 &&
       info->fib_Size>=DOLLY_VET_BITMAP_JOURNAL_MIN && info->fib_Size<=DOLLY_VET_BITMAP_JOURNAL_MAX) {
        bytes=info->fib_Size;file=OpenFromLock(lock);
    }
    if(info)FreeDosObject(DOS_FIB,info);
    if(!file) {
        if(lock)UnLock(lock);
        return 0;
    }
    unsigned char trailing,*packet=malloc((size_t)bytes);
    const int ok=packet && Read(file,packet,bytes)==bytes && Read(file,&trailing,1)==0 &&
                 dolly_vet_bitmap_journal_decode(packet,(size_t)bytes,j);
    const int closed=Close(file)!=0;
    free(packet);
    return closed && ok;
}

static void show_unformat_refusal(VetWindow *v,const char *reason) {
    add_line(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,reason);
    if(v->w)dolly_amiga_unformat_refusal_request(v->w,reason);
}

/* Return false only when a bitmap plan is not applicable, allowing the
 * isolated root checksum repair to keep its original behavior. */
static int run_repair_native_bitmap(VetWindow *v,int undo,DollyWarnings *review) {
    unsigned char *packet=NULL;
    BPTR drawer=0,ref_file=0;
    DollyBlockSource *reference=NULL;
    DollyAmigaDiagnosticFile ref_reader={0};
    DollyVetLayout reference_layout={0};
    const int unformat=v->mode==VET_UNFORMAT;
    /* Do not fall back to the older reference journal for Unformat.
     * Disk Vet repairs still use this path; the Unformat controller must
     * enforce a persistent fence independently of AmigaDOS registration. */
    if(unformat) {
        show_unformat_refusal(v,dolly_amiga_unformat_write_unavailable);
        return 1;
    }
    char path[256]={0},warning[800];
    int session_only=undo==2;
    DollyVetBitmapJournal *j=session_only?v->vet_session:calloc(1,sizeof(*j));
    DollyVetBitmapPlan plan={0};
    DollyVetCommentDetach comment={0};
    uint32_t hash;
    int handled=1,written=0;
    const char *why="Disk or partition changed. No sectors written.";
    v->running=1;v->stop_now=0;v->repair_phase=1;
    v->result=undo?"Checking whether restore is safe":"Checking whether filesystem repair is safe";
    if(!j || !layout(v))goto done;
    notify_parent(v,0);
    if(!vet_native_map(v,&hash) || hash!=v->vet_disk_map)goto done;
    if(unformat) {
        char ref_path[256];
        why="Select a trusted RAW backup of the partition from before the quick format.";
        if(!dolly_amiga_pick_named_backup_open(v->w,"Select pre-format partition image",
                                               "pre-format.hdf",ref_path))goto done;
        BPTR lock=Lock((STRPTR)ref_path,ACCESS_READ);
        ref_file=lock?OpenFromLock(lock):0;
        if(lock && !ref_file)UnLock(lock);
        uint64_t size=0;
        why="A raw reference with the same partition length is required. No sectors written.";
        if(!ref_file || dolly_amiga_diagnostic_open(&ref_reader,ref_file,&reference,&size)!=DOLLY_BLOCK_OK ||
           size!=v->repair_layout.length)goto done;
        reference_layout=v->repair_layout;
        reference_layout.start=0;
    }
    if(undo) {
        if(!session_only) {
            why=DOLLY_TEXT(VET2_NO_SECTORS_SELECTION);
            if(!dolly_amiga_pick_named_backup_open(review->retained_window?review->retained_window:v->w,"Select filesystem repair journal","disk-vet-bitmap.dvm",path))goto done;
            why="Invalid or damaged filesystem repair journal. No sectors written.";
            if(!read_bitmap_backup(path,j))goto done;
        }
        why=DOLLY_TEXT(VET2_JOURNAL_MISMATCH);
        if((j->kind==DOLLY_VET_JOURNAL_FFS_UNFORMAT)!=unformat || j->disk_bytes!=dolly_block_size(v->vet_disk_reader) || j->map_crc!=hash ||
           strcmp(j->endpoint,v->path) || !same_vet_layout(&j->layout,&v->repair_layout))goto done;
    } else {
        const DollyVetHooks check={v,tick,NULL};
        DollyVetLayout selected={0};
        if(unformat) {
            why="Reference does not prove a clean pre-format state. No sectors written.";
            if(!dolly_unformat_ffs_journal_plan(v->vet_disk_reader,&v->repair_layout,reference,
                 &reference_layout,&check,v->path,hash,j) || v->stop_now || !v->w)goto done;
            add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,"Reference matches outside the proposed filesystem metadata changes.");
        } else {
            DollyVetReport r=dolly_vet_disk_pick_layout(v->vet_disk_reader,&check,
                                          select_repair_partition,v,&selected);
            if(v->stop_now || !v->w || !same_vet_layout(&selected,&v->repair_layout))goto done;
            if(r.outcome!=DOLLY_VET_FINDINGS && !pfs_index_repair_candidate(selected.dos_type,r.outcome)) {
                handled=0;goto done;
            }
            if(vet_special_type(selected.dos_type)) {
                why="No filesystem repair could be revalidated. No sectors written.";
                if(!dolly_vet_special_journal_plan(v->vet_disk_reader,&selected,&check,
                                                  v->path,hash,j))goto done;
            } else if(dolly_vet_bitmap_plan(v->vet_disk_reader,&selected,&check,&plan) && plan.count) {
                why="Validate will not release blocks with unconfirmed owners. No sectors written.";
                if(!validate_keeps_allocations(v,&plan))goto done;
                if(!dolly_vet_bitmap_journal_build(v->vet_disk_reader,&selected,&plan,v->path,hash,j))goto done;
            } else if(v->stop_now || !v->w)goto done;
            else if(!dolly_vet_metadata_journal_plan(v->vet_disk_reader,&selected,&check,
                                                    v->path,hash,j,&comment)) {
                if(!v->stop_now && v->w)handled=0;
                goto done;
            }
        }
        const int bitmap=(j->kind==DOLLY_VET_JOURNAL_BITMAP || j->kind==DOLLY_VET_JOURNAL_OFS_BITMAP);
        if(dolly_vet_repair_can_omit_file(j)) {
            why=DOLLY_TEXT(VET2_NO_SECTORS_CANCELLED);
            const int pick=vet_choose_backup_policy(v,review,"Save journal","Session only");
            if(pick!=1 && pick!=2)goto done;
            session_only=pick==2;
        }
        if(!session_only) {
            why=DOLLY_TEXT(VET2_NEW_JOURNAL_VOLUME);
            if(!dolly_amiga_pick_named_rdb_save(review->retained_window?review->retained_window:v->w,unformat?"Save Unformat rollback journal":bitmap?"Save bitmap rollback journal":"Save metadata repair journal",
               unformat?"dolly-unformat.dvm":bitmap?"disk-vet-bitmap.dvm":"disk-vet-metadata.dvm",path) ||
               !(drawer=dolly_amiga_lock_rdb_drawer(path)))goto done;
            BPTR ram=Lock((STRPTR)"RAM:",ACCESS_READ);
            const int separate=ram && SameLock(drawer,ram)==LOCK_DIFFERENT;
            if(ram)UnLock(ram);
            if(!separate || !dolly_amiga_recheck_scanned_rdb_disk(v->vet_disk))goto done;
        }
    }
    const int bitmap=(j->kind==DOLLY_VET_JOURNAL_BITMAP || j->kind==DOLLY_VET_JOURNAL_OFS_BITMAP);
    const char *description=unformat?
        (undo?"Restore the state before Unformat?":"Restore the verified pre-format root, allocation map and any eligible root cache?"):
        undo?(bitmap?"Restore the original bitmap and root sectors?":
                                    "Restore the original metadata and root sectors?"):
        j->kind==DOLLY_VET_JOURNAL_SFS_ROOT?"Rebuild the damaged SFS root on the scanned offline disk?":
        j->kind==DOLLY_VET_JOURNAL_SFS_DOUBLE_CHECKSUM?"Correct both SFS root checksums on the scanned offline disk?":
        j->kind==DOLLY_VET_JOURNAL_SFS_BITMAP?"Correct the verified SFS allocation on the scanned offline disk?":
        j->kind==DOLLY_VET_JOURNAL_PFS_COUNTER?"Correct the PFS/3 free-block count on the scanned offline disk?":
        j->kind==DOLLY_VET_JOURNAL_PFS_INDEX_SEQUENCE?"Correct the PFS/3 bitmap index sequence on the scanned offline disk?":
        j->kind==DOLLY_VET_JOURNAL_PFS_BITMAP?"Mark verified live PFS/3 blocks allocated on the scanned offline disk?":
        j->kind==DOLLY_VET_JOURNAL_CACHE?"Rebuild the OFS/FFS directory cache on the scanned disk?":
        j->kind==DOLLY_VET_JOURNAL_COMMENT?"Discard the damaged OFS/FFS comment on the scanned disk?":
        j->layout.dos_type>UINT32_C(0x444f5301)?
        "Repair the OFS/FFS bitmap without freeing unclassified blocks?":
        "Rebuild the OFS/FFS allocation bitmap on this disk?";
    char identity[154]={0};
    if(comment.block)
        snprintf(identity,sizeof(identity),"Entry: %.107s; comment block: %lu\n",
                 comment.name,(unsigned long)comment.block);
    const unsigned repair_sectors=vet_special_type(j->layout.dos_type)?j->count+1u:
        j->count+!!memcmp(j->root.before,j->root.after,512u);
    snprintf(warning,sizeof(warning),"%s\nDisk: %.175s\n%s%s: %lu; repair sectors: %u\nJournal: %.180s\n\n%s",
        description,v->path,identity,vet_special_type(j->layout.dos_type)?"Last repair LBA":"Root LBA",
        (unsigned long)(j->root.offset/512u),
        repair_sectors,
        session_only?"None (undo in memory)":path,
        undo?(unformat?"The disk and the pre-format reference must match the journal. The disk stays offline.":
                        DOLLY_TEXT(VET2_JOURNAL_UNDO_DAMAGE)):
        session_only?(comment.block?
        "The damaged comment will be discarded; its block remains allocated. Undo is lost if Disk Vet closes or the Amiga restarts.":
        DOLLY_TEXT(VET2_SESSION_UNDO_LOSS)):
        comment.block?"The comment will be lost on the disk. Its old block remains allocated. The verified journal is saved first. Do not mount an interrupted disk.":
        DOLLY_TEXT(VET2_JOURNAL_BEFORE_REPAIR));
    why=DOLLY_TEXT(VET2_NO_SECTORS_CANCELLED);
    const char *title=unformat?"Unformat OFS/FFS":undo?(bitmap?"Restore bitmap":"Restore metadata"):
        bitmap?"Repair bitmap":"Repair metadata";
    const char *action=unformat?(undo?"Undo Unformat":"Write Unformat"):undo?(bitmap?"Restore bitmap":"Restore metadata"):
        comment.block?"Discard comment":bitmap?"Write bitmap":
        vet_special_type(j->layout.dos_type)?"Write repair":"Rebuild cache";
    if(!dolly_warning_add(review,title,warning,action)) {
        why="Could not collect the metadata write confirmation. No sectors written.";
        goto done;
    }
    if(!dolly_warnings_review(v->w,review))goto done;
    dolly_warnings_clear(review);
    v->repair_phase=4;v->repair_size=j->disk_bytes;v->repair_bytes=0;
    if(!undo) {
        v->result="Fingerprinting the original disk";
        why="Disk comparison failed or stopped. No sectors written.";
        if(!vet_native_map(v,&hash) || hash!=j->map_crc) {
            why="Disk is no longer offline or its partition map changed. No sectors written.";
            goto done;
        }
        if(!dolly_vet_bitmap_disk_crc(v->vet_disk_reader,j,0,vet_journal_progress,v,&j->disk_crc)) {
            why=v->stop_now || !v->w?"Disk comparison stopped. No sectors written.":
                "Could not verify the original disk bytes. No sectors written.";
            goto done;
        }
        if(!session_only) {
            const size_t size=dolly_vet_bitmap_journal_size(j);
            packet=size?malloc(size):NULL;
            why=DOLLY_TEXT(VET2_JOURNAL_DURABILITY_FAILED);
            if(!packet || !dolly_vet_bitmap_journal_encode(j,packet,size))goto done;
            const DollyRdbRecoveryFile output={drawer,path};
            if(!dolly_amiga_save_durable_vet_journal(&output,packet,(ULONG)size))goto done;
            /* Replan after the journal is durable: a changed filesystem
             * must not be repaired using even a newly fingerprinted stale plan. */
            /* DVM2 replays and compares its semantic plan inside the shared
             * write gate, including on cold rollback from a partial state. */
            if(bitmap) {
                DollyVetBitmapPlan again={0};
                DollyVetBitmapJournal *comparison=calloc(1,sizeof(*comparison));
                const DollyVetHooks check={v,tick,NULL};
                v->repair_phase=1;
                v->result=DOLLY_TEXT(VET_RECHECK_REPAIR_PLAN);
                why="The repair plan changed after review. No sectors written.";
                int unchanged=comparison && dolly_vet_bitmap_plan(v->vet_disk_reader,&v->repair_layout,&check,&again) &&
                    validate_keeps_allocations(v,&again) &&
                   dolly_vet_bitmap_journal_build(v->vet_disk_reader,&v->repair_layout,&again,v->path,j->map_crc,comparison) &&
                   comparison->count==j->count && comparison->root.offset==j->root.offset &&
                   !memcmp(comparison->root.before,j->root.before,512u);
                for(unsigned i=0;unchanged && i<j->count;++i)
                    unchanged=comparison->page[i].offset==j->page[i].offset &&
                      !memcmp(comparison->page[i].before,j->page[i].before,512u) &&
                      !memcmp(comparison->page[i].after,j->page[i].after,512u);
                free(comparison);dolly_vet_bitmap_plan_free(&again);
                if(!unchanged)goto done;
            }
        }
    }
    why="The disk changed, is mounted, or did not match the journal. No sectors written.";
    if(v->stop_now || !v->w || !vet_native_map(v,&hash) || hash!=j->map_crc)goto done;
    v->repair_phase=4;v->repair_bytes=0;
    v->result=undo?"Comparing the disk with the journal":"Verifying the disk before repair";
    DollyVetSectorIO io;
    dolly_amiga_scanned_bitmap_io(v->vet_disk,j,&io);
    const DollyVetSectorResult result=unformat?
        dolly_unformat_ffs_disk_write(v->vet_disk_reader,reference,&reference_layout,j,&io,1,undo,
                                      vet_journal_progress,v):session_only?
        dolly_vet_repair_session_write(v->vet_disk_reader,j,&io,undo!=0,vet_journal_progress,v):
        dolly_vet_bitmap_disk_write(v->vet_disk_reader,j,&io,1,undo,vet_journal_progress,v);
    dolly_amiga_scanned_bitmap_io(v->vet_disk,NULL,&io);
    if(result==DOLLY_VET_SECTOR_REFUSED)goto done;
    written=1;
    if(session_only && !undo)v->vet_session=j;
    why=session_only?
        DOLLY_TEXT(VET2_WRITE_INTERRUPTED_SESSION):
        DOLLY_TEXT(VET2_WRITE_INTERRUPTED_JOURNAL);
    if(result!=DOLLY_VET_SECTOR_VERIFIED)goto done;
    v->result=undo?"Verifying original disk bytes":DOLLY_TEXT(VET_AUDIT_REPAIRED_DISK);
    if(undo) {
        v->repair_bytes=0;
        if(!dolly_vet_bitmap_disk_crc(v->vet_disk_reader,j,0,vet_journal_progress,v,&hash) ||
           hash!=j->disk_crc)goto done;
    } else {
        v->repair_phase=1;
        const DollyVetHooks check={v,tick,add_line};
        DollyVetLayout audited={0};
        const DollyVetReport audit=vet_special_type(v->repair_layout.dos_type)?
            dolly_vet_disk_pick_layout(v->vet_disk_reader,&check,select_repair_partition,v,&audited):
            dolly_vet_volume(v->vet_disk_reader,&v->repair_layout,&check);
        if(vet_special_type(v->repair_layout.dos_type) &&
           !same_vet_layout(&audited,&v->repair_layout))goto done;
        if(audit.outcome!=DOLLY_VET_CHECKED || !audit.reached_end || audit.issues ||
           !vet_native_map(v,&hash) || hash!=j->map_crc)goto done;
    }
    if(undo && session_only)v->vet_session=NULL;
    v->vet_restore_offer=!undo && !session_only;
    v->reached_end=1;
    why=NULL;
done:
    if(handled)dolly_warnings_clear(review);
    dolly_block_close(reference);
    dolly_amiga_diagnostic_dispose(&ref_reader);
    if(ref_file)Close(ref_file);
    if(drawer)UnLock(drawer);
    const int was_bitmap=!j || (j->kind==DOLLY_VET_JOURNAL_BITMAP || j->kind==DOLLY_VET_JOURNAL_OFS_BITMAP);
    free(packet);
    if(j!=v->vet_session)free(j);
    dolly_vet_bitmap_plan_free(&plan);
    v->repair_phase=0;
    if(!handled) {v->running=0;return 0;}
    v->stop_now=0;
    v->result=unformat?(why?"Unformat action not completed":
                       undo?"Unformat undone and verified":"Unformat written and audited"):
        why?(was_bitmap?"Bitmap action not completed":"Metadata action not completed"):
        undo?(was_bitmap?"Original bitmap restored and verified":"Original metadata restored and verified"):
        was_bitmap?"Bitmap repaired and audited":"Metadata repaired and audited";
    if(why)add_line(v,DOLLY_VET_ISSUE,DOLLY_VET_NO_BLOCK,why);
    if(written && *path)add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,path);
    finish_diagnostic_view(v,why?DOLLY_VET_ISSUE:DOLLY_VET_INFO);
    if(v->w)vet_result_review(v->w,unformat?DOLLY_TEXT(VET_TITLE_UNFORMAT_OFS):
                                   was_bitmap?"Dolly - Bitmap repair":"Dolly - Metadata repair",
                             v->result,why,written && *path?path:NULL);
    return 1;
}

static void run_repair_native(VetWindow *v) {
    v->repair_requested=0;
    if(!v->repair_available || !v->w || !AslBase)return;
    if(v->mode==VET_UNFORMAT) {
        const LONG pick=dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET3_TITLE_UNFORMAT),
            DOLLY_TEXT(VET3_REVIEW_OR_WRITE),
            DOLLY_TEXT(VET_REVIEW_FILES),DOLLY_TEXT(VET_WRITE_TO_DISK),DOLLY_TEXT(VET_CANCEL));
        if(pick==1) {
            if(dolly_amiga_operation_status(DOLLY_OPERATION_UNDELETE)) {
                dolly_amiga_operation_warn(DOLLY_OPERATION_UNDELETE);
                return;
            }
            if(v->tree) {
                dolly_vet_undelete_tree_close(v->tree);v->tree=NULL;
                v->tree_visible=0;
            }
            v->running=1;v->stop_now=0;v->history_logged=0;v->tree_missing=0;
            v->bytes=0;v->stage=DOLLY_VET_SOURCE;
            if(!layout(v)) {v->running=0;return;}
            run_history(v,v->vet_disk_reader);
            finish_diagnostic_view(v,v->result_level);
        } else if(pick==2) {
            show_unformat_refusal(v,dolly_amiga_unformat_write_unavailable);
        }
        return;
    }
    DollyWarnings review={.window_title=DOLLY_TEXT(VET_TITLE_REPAIR),
                          .keep_text=DOLLY_TEXT(VET_CHECKING_PLAN)};
    if(v->vet_undo)run_repair_native_single(v,&review);
    else if(v->vet_session)run_repair_native_bitmap(v,2,&review);
    else {
        enum { REPAIR_DISK, REPAIR_COPY, RESTORE_DVM, RESTORE_DVB };
        unsigned actions[4];
        int built=1;
        if(!v->vet_restore_offer) {
            actions[review.count]=REPAIR_DISK;
            built=dolly_warning_add(&review,DOLLY_TEXT(VET_REPAIR_IN_PLACE),
                  DOLLY_TEXT(VET_VERIFY_DISK_ACTION),
                  DOLLY_TEXT(VET_SELECT))!=NULL;
            if(built && v->vet_copy_repair) {
                actions[review.count]=REPAIR_COPY;
                built=dolly_warning_add(&review,DOLLY_TEXT(VET_REPAIR_TO_IMAGE),
                      DOLLY_TEXT(VET_NEW_IMAGE_ONLY),DOLLY_TEXT(VET_SELECT))!=NULL;
            }
        }
        if(built) {
            actions[review.count]=RESTORE_DVM;
            built=dolly_warning_add(&review,DOLLY_TEXT(VET_RESTORE_JOURNAL),
                  DOLLY_TEXT(VET_OPEN_DVM),
                  DOLLY_TEXT(VET_SELECT_FILE))!=NULL;
        }
        if(built && v->vet_restore_offer && !vet_special_type(v->repair_layout.dos_type)) {
            actions[review.count]=RESTORE_DVB;
            built=dolly_warning_add(&review,DOLLY_TEXT(VET_RESTORE_BACKUP),
                  DOLLY_TEXT(VET_OPEN_DVB),
                  DOLLY_TEXT(VET_SELECT_FILE))!=NULL;
        }
        const int chosen=built?dolly_warnings_choose_and_keep(v->w,&review,0):0;
        review.select_one=0;
        review.keep_window=0;
        if(chosen)switch(actions[chosen-1]) {
            case REPAIR_DISK:
                if(!run_repair_native_bitmap(v,0,&review) &&
                   !vet_special_type(v->repair_layout.dos_type))run_repair_native_single(v,&review);
                break;
            case REPAIR_COPY: run_repair_copy(v,&review);break;
            case RESTORE_DVM: run_repair_native_bitmap(v,1,&review);break;
            case RESTORE_DVB: run_repair_native_single(v,&review);break;
        }
    }
    dolly_warnings_clear(&review);
}

static BPTR choose_image_copy_window(struct Window *parent,char name[256],char path[256],
                              const char *title,const char *initial_name) {
    BPTR drawer=0;
    struct FileRequester *f=(struct FileRequester *)AllocAslRequestTags(ASL_FileRequest,
        ASL_FuncFlags,(ULONG)FILF_SAVE,ASLFR_Window,(ULONG)parent,
        ASLFR_TitleText,(ULONG)title,
        ASLFR_InitialFile,(ULONG)initial_name,TAG_DONE);
    if(!f)return 0;
    if(AslRequest(f,NULL) && f->fr_File && *f->fr_File &&
       strlen((const char *)f->fr_File)<256u && !strpbrk((const char *)f->fr_File,":/") &&
       strcmp((const char *)f->fr_File,".") && strcmp((const char *)f->fr_File,"..")) {
        drawer=Lock(f->fr_Drawer && *f->fr_Drawer?f->fr_Drawer:(STRPTR)"",ACCESS_READ);
        if(drawer) {
            strcpy(name,(const char *)f->fr_File);
            if(!NameFromLock(drawer,(STRPTR)path,256) || !AddPart((STRPTR)path,(STRPTR)name,256)) {
                UnLock(drawer);
                drawer=0;
            }
        }
    }
    FreeAslRequest(f);
    return drawer;
}
static BPTR choose_image_copy(VetWindow *v,char name[256],char path[256],
                              const char *title,const char *initial_name) {
    return choose_image_copy_window(v->w,name,path,title,initial_name);
}

static int same_sfs_bitmap_copy(DollyBlockSource *source,const DollyVetLayout *layout,
                                 const DollyVetHooks *hooks,const DollyVetSfsBitmapCopyPlan *expected) {
    DollyVetSfsBitmapCopyPlan again={0};
    int same=dolly_vet_plan_sfs_bitmap_copy(source,layout,hooks,&again) && again.count==expected->count;
    for(unsigned i=0;same && i<again.count;++i) {
        const DollyVetRootChecksumPlan *a=&again.patches[i],*b=&expected->patches[i];
        same=a->offset==b->offset && !memcmp(a->before,b->before,512u) &&
                                     !memcmp(a->after,b->after,512u);
    }
    dolly_vet_sfs_bitmap_copy_free(&again);
    return same;
}

static int same_sfs_double_copy(DollyBlockSource *source,const DollyVetLayout *layout,
    const DollyVetHooks *hooks,const DollyVetRootChecksumPlan *expected) {
    DollyVetRootChecksumPlan *again=malloc(2u*sizeof(*again));
    int same=again && dolly_vet_plan_sfs_double_checksum_copy(source,layout,hooks,again);
    for(unsigned i=0;same && i<2u;++i)
        same=again[i].offset==expected[i].offset &&
             !memcmp(again[i].before,expected[i].before,512u) &&
             !memcmp(again[i].after,expected[i].after,512u);
    free(again);
    return same;
}

static int same_pfs_bitmap_copy(DollyBlockSource *source,const DollyVetLayout *layout,
                                 const DollyVetHooks *hooks,const DollyVetPfsBitmapCopyPlan *expected) {
    DollyVetPfsBitmapCopyPlan again={0};
    int same=dolly_vet_plan_pfs_bitmap_copy(source,layout,hooks,&again) &&
             again.count==expected->count && again.newly_used==expected->newly_used;
    for(unsigned i=0;same && i<again.count;++i) {
        const DollyVetRootChecksumPlan *a=&again.patches[i],*b=&expected->patches[i];
        same=a->offset==b->offset && !memcmp(a->before,b->before,512u) &&
                                     !memcmp(a->after,b->after,512u);
    }
    dolly_vet_pfs_bitmap_copy_free(&again);
    return same;
}

enum { REPAIR_COPY_BATCH = 16u * 1024u, SFS_COPY_BATCH = 64u * 1024u };

static size_t sfs_bitmap_copy_batch(void) {
    /* Three buffers (source, immediate readback, final compare). Leave
     * Fast RAM for the ownership graph, plan revalidation and the GUI.
     * AvailMem is advisory; the actual allocations can still fail. */
    const ULONG overhead=2u*1024u; /* writer state and allocator overhead */
    const ULONG reserve=384u*1024u;
    return AvailMem(MEMF_FAST)>=3u*SFS_COPY_BATCH+overhead+reserve &&
           AvailMem(MEMF_FAST|MEMF_LARGEST)>=SFS_COPY_BATCH+overhead ?
           SFS_COPY_BATCH:REPAIR_COPY_BATCH;
}

typedef struct UnformatHdfPlan {
    VetWindow *view;
    DollyRebuildHdfEntry entries[DOLLY_REBUILD_HDF_MAX_ENTRIES];
    char names[DOLLY_REBUILD_HDF_MAX_ENTRIES][DOLLY_VET_HISTORY_NAME_MAX+1u];
    const char *path[DOLLY_REBUILD_HDF_MAX_ENTRIES];
    size_t lengths[DOLLY_REBUILD_HDF_MAX_ENTRIES];
    DollyVetUndeleteRequest files[DOLLY_REBUILD_HDF_MAX_FILES];
    unsigned count,files_n;
} UnformatHdfPlan;

static unsigned draft_fold(unsigned c,int intl) {
    if((c>='a' && c<='z') || (intl && c>=224u && c<=254u && c!=247u))return c-32u;
    return c;
}

static int draft_same_prefix(const char *a,const char *b,size_t n,int intl) {
    for(size_t i=0;i<n;++i)
        if(draft_fold((unsigned char)a[i],intl)!=draft_fold((unsigned char)b[i],intl))return 0;
    return 1;
}

static int collect_unformat_node(void *ctx,const char *path,size_t len,const DollyUnformatFile *f) {
    UnformatHdfPlan *c=ctx;
    const unsigned i=c->count;
    if(i>=DOLLY_REBUILD_HDF_MAX_ENTRIES)return 0;
    size_t name_at=len;
    while(name_at && path[name_at-1u]!='/')--name_at;
    if(len-name_at>=sizeof(c->names[0]))return 0;
    int parent=-1;
    if(name_at) {
        const int intl=(c->view->history_layout.dos_type&255u)>=2u;
        for(unsigned j=0;j<i;++j)if(c->entries[j].directory && c->lengths[j]==name_at-1u &&
                                     draft_same_prefix(c->path[j],path,name_at-1u,intl)) {
            parent=(int)j;break;
        }
        if(parent<0)return 0;
    }
    if(f) {
        if(c->files_n>=DOLLY_REBUILD_HDF_MAX_FILES || f->bytes>UINT32_MAX)return 0;
        const DollyVetUndeleteRow *r=NULL;
        for(unsigned j=0;j<c->view->file_count;++j) {
            const VetPickRow *picked=&c->view->files[j];
            if(picked->picked && picked->item->block==f->source_block){r=picked->item;break;}
        }
        if(!r || !r->recoverable)return 0;
        c->files[c->files_n++]=(DollyVetUndeleteRequest){r->block,r->stamp};
    }
    memcpy(c->names[i],path+name_at,len-name_at);
    c->entries[i]=(DollyRebuildHdfEntry){c->names[i],f?(uint32_t)f->bytes:0u,parent,f==NULL};
    c->path[i]=path;c->lengths[i]=len;++c->count;
    return 1;
}

typedef struct UnformatHdfRun {
    SfsHdfOutput output;
    unsigned finished;
    int failed;
} UnformatHdfRun;

static int unformat_payload(void *ctx,unsigned i,const unsigned char *data,uint32_t bytes) {
    UnformatHdfRun *r=ctx;
    return !r->failed && sfs_hdf_poll(&r->output) &&
           dolly_sfs_rescue_hdf_stage(r->output.plan,i,data,bytes);
}

static void unformat_payload_done(void *ctx,unsigned i,DollyVetUndeleteResult result) {
    UnformatHdfRun *r=ctx;
    if(result!=DOLLY_VET_UNDELETE_VERIFIED || i!=r->finished)r->failed=1;
    else ++r->finished;
}

static const char *run_unformat_apply_copy(VetWindow *,DollyBlockSource *,BPTR,
    const DollyUnformatFfsSelectedHeader *,const char *const *,unsigned,
    const DollyUnformatFfsSelectivePlan *);

static void run_unformat_apply_native(VetWindow *,DollyBlockSource *,BPTR,
    const DollyUnformatFfsSelectedHeader *,const char *const *,unsigned,
    const DollyUnformatFfsSelectivePlan *,void *,size_t);

/* Verify the exact selection before offering writes. For a local plan,
 * keep the full reviewed IFF unchanged through approval and execution. */
static void unformat_transaction_id(VetWindow *v,unsigned char id[32]) {
    struct DateStamp stamp={0};
    DateStamp(&stamp);
    DollySha256 sha;
    dolly_sha256_init(&sha);
    dolly_sha256_update(&sha,&stamp,sizeof(stamp));
    dolly_sha256_update(&sha,v->path,strlen(v->path)+1u);
    dolly_sha256_final(&sha,id);
}
static void run_unformat_verify_selection(VetWindow *v) {
    v->verify_selection_requested=0;
    const int restart=v->restart_preview;
    if(!v->w || (!restart && (!v->vet_disk_reader ||
       (!v->vet_disk && !v->unformat_scope))) || !v->review_rows ||
       !dolly_unformat_selective_native_apply_type(v->history_layout.dos_type) || !v->selected ||
       v->selected>DOLLY_UNFORMAT_FFS_SELECT_MAX_FILES)return;

    const unsigned empty=selected_empty_files(v);
    const int eligible_local=can_unformat_local(v,empty);
    if(empty && !eligible_local)return;
    const int reference_option=AslBase && !empty &&
        (!restart || dolly_unformat_selective_type(v->history_layout.dos_type));
    const int empty_ffs=empty && (v->history_layout.dos_type&1u);
    int root_empty=0,local=0;
    for(unsigned i=0;empty && i<v->file_count;++i) {
        const VetPickRow *f=&v->files[i];
        if(f->picked && !f->item->size && !f->item->parent) {
            root_empty=1;
            break;
        }
    }
    if(eligible_local) {
        char verify_question[384];
        snprintf(verify_question,sizeof(verify_question),"%s\n%s",
            empty_ffs?"Verify the selected empty FFS files using surviving filesystem metadata?":
                "Check just the selected files using surviving OFS metadata?",
            empty_ffs?DOLLY_TEXT(VET2_NO_PRE_FORMAT_IMAGE):
                "No pre-format image is needed for this partial reconstruction.");
        const char *question=verify_question;
        if(root_empty)question=empty_ffs?
            "For empty root files, select the whole linked chain\n"
            "and an empty file in the surviving drawer that anchors it.\n"
            "No pre-format image is needed.":
            "For empty root files, select the whole linked chain\n"
            "and the nonempty OFS file that anchors it.\n"
            "No pre-format image is needed.";
        const LONG mode=dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET_VERIFY_SELECTION),
            question,empty_ffs?"Check surviving metadata":"Check surviving data",
            reference_option?"Use reference...":DOLLY_TEXT(VET_CANCEL),reference_option?DOLLY_TEXT(VET_CANCEL):NULL);
        if(mode!=1 && !(reference_option && mode==2))return;
        local=mode==1;
    } else if(!reference_option || dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET_VERIFY_SELECTION),
        v->history_layout.dos_type&1u?
        "FFS data blocks cannot prove that their original contents survived.\n"
        "Select a trusted pre-format RAW partition image to verify these files.":
        "Select a trusted RAW partition image from before Quick Format.\n"
        "Dolly will check these exact paths and their data without writing anything.",
        DOLLY_TEXT(VET3_SELECT_REFERENCE),DOLLY_TEXT(VET_CANCEL),NULL)!=1)return;
    char path[256];
    if(!local && !dolly_amiga_pick_named_backup_open(v->w,"Select pre-format partition image",
                                          "pre-format.hdf",path))return;

    DollyAmigaDiagnosticFile reader={0};
    DollyBlockSource *reference=NULL;
    DollyUnformatFfsSelectivePlan *plan=NULL;
    unsigned char *header=NULL;
    const BPTR lock=local?0:Lock((STRPTR)path,ACCESS_READ);
    const BPTR copy=lock?DupLock(lock):0;
    const BPTR file=copy?OpenFromLock(copy):0;
    if(copy && !file)UnLock(copy);
    char summary[340];
    void *local_packet=NULL;size_t local_bytes=0;
    const char *why="Cannot read a compatible reference. The disk was not written.";
    uint64_t size=0;
    uint32_t hash;
    unsigned count=0;
    DollyUnformatFfsSelectedHeader selected[DOLLY_UNFORMAT_FFS_SELECT_MAX_FILES];
    const char *paths[DOLLY_UNFORMAT_FFS_SELECT_MAX_FILES]={0};
    int running=0;
    if(restart) {
        const uint32_t previous_map=v->vet_disk_map;
        why=open_unformat_scope(v,v->vet_selected);
        if(why)goto done;
        why="The scanned device or partition changed. The disk was not written.";
        if(previous_map!=v->vet_disk_map) {v->vet_disk_map=previous_map;goto done;}
        why="Cannot read a compatible reference. The disk was not written.";
    }
    if(local)size=v->history_layout.length;
    else if(!file || (v->unformat_scope &&
        !dolly_amiga_read_guard_allows_lock(v->unformat_scope->mount_guard,lock)) ||
       dolly_amiga_diagnostic_open(&reader,file,&reference,&size)!=DOLLY_BLOCK_OK ||
       size!=v->history_layout.length)goto done;
    why="The scanned device or partition changed. The disk was not written.";
    if(!vet_native_map(v,&hash) || hash!=v->vet_disk_map)goto done;
    if(v->history_layout.start!=v->repair_layout.start ||
       v->history_layout.length!=v->repair_layout.length ||
       v->history_layout.reserved!=v->repair_layout.reserved)goto done;
    why="The selected paths or file headers could not be verified. The disk was not written.";
    plan=malloc(sizeof(*plan));header=malloc(512u*v->selected);
    if(!plan || !header)goto done;
    for(unsigned i=0;i<v->file_count;++i) {
        const DollyUnformatRow *r=&v->review_rows[i];
        if(!r->selected)continue;
        if(!r->file || !r->file->path || count>=v->selected ||
           !v->files[i].picked || r->file->source_block!=v->files[i].item->block)goto done;
        const uint64_t offset=(uint64_t)r->file->source_block*512u;
        if(offset>size || 512u>size-offset ||
           dolly_block_read(local?v->vet_disk_reader:reference,
                            local?v->history_layout.start+offset:offset,header+512u*count,512u).status!=DOLLY_BLOCK_OK)
            goto done;
        char *reviewed=malloc(strlen(r->file->path)+1u);
        if(!reviewed)goto done;
        strcpy(reviewed,r->file->path);paths[count]=reviewed;
        selected[count]=(DollyUnformatFfsSelectedHeader){r->file->source_block,header+512u*count};
        ++count;
    }
    if(count!=v->selected)goto done;

    const DollyVetLayout ref={0,size,512u,v->history_layout.reserved,v->history_layout.dos_type};
    const DollyVetHooks check={v,tick,NULL};
    running=v->running=1;v->repair_phase=1;v->stop_now=0;v->bytes=0;v->polls=0;
    v->stage=DOLLY_VET_SOURCE;v->result="Verifying the selected original paths";v->paint.valid=0;
    if(!layout(v))goto done;
    notify_parent(v,0);
    if(restart && !local) {
        const unsigned char id[32]={1}; /* proposal only; real execution creates a new receipt */
        void *receipt=NULL;
        size_t bytes=0;
        DollyUnformatResumeIff env;
        DollyUnformatSelectiveJournal *j=malloc(sizeof(*j));
        why="The partition does not match the verified selection. The disk was not written.";
        const int valid=j && dolly_unformat_selective_review_restart(v->vet_disk_reader,id,
            (unsigned)v->vet_selected->partition+1u,&v->history_layout,reference,selected,paths,count,
            &check,&receipt,&bytes,v->restart_final)==DOLLY_UNFORMAT_FFS_READY &&
            dolly_unformat_resume_iff_decode(receipt,bytes,&env) &&
            dolly_unformat_selective_journal_decode(env.payload,env.payload_size,j);
        if(valid)*plan=j->plan;
        free(j);free(receipt);
        if(!valid || v->stop_now)goto done;
    } else if(local) {
        unsigned char id[32];
        unformat_transaction_id(v,id);
        DollyUnformatResumeIff env;
        DollyUnformatSelectiveJournal *j=malloc(sizeof(*j));
        why=empty_ffs?"Surviving metadata does not verify these empty FFS files. No sectors were written.":
                  "Surviving metadata does not verify these paths and their OFS data chains. No sectors were written.";
        const int valid=j && (restart?dolly_unformat_ofs_local_review_restart:
                              dolly_unformat_ofs_local_review_image)(v->vet_disk_reader,id,
            (unsigned)v->vet_selected->partition+1u,&v->history_layout,selected,paths,count,
            &check,&local_packet,&local_bytes)==DOLLY_UNFORMAT_FFS_READY &&
            dolly_unformat_resume_iff_decode(local_packet,local_bytes,&env) &&
            dolly_unformat_selective_journal_decode(env.payload,env.payload_size,j);
        if(valid)*plan=j->plan;
        free(j);
        if(!valid || v->stop_now)goto done;
    } else if(dolly_unformat_ffs_selective_review(v->vet_disk_reader,&v->history_layout,
              reference,&ref,selected,paths,count,&check,plan)!=DOLLY_UNFORMAT_FFS_READY || v->stop_now)
        goto done;
    why="The scanned device or partition changed. The disk was not written.";
    if(!vet_native_map(v,&hash) || hash!=v->vet_disk_map)goto done;
    if(local)
        snprintf(summary,sizeof(summary),"%s: %u file(s), %u folder(s).\n"
                 "Unverified and unselected files will not be restored.\n"
                 "Later writes may overwrite data still recoverable now. No sectors were written.",
                 empty_ffs?"Empty FFS reconstruction":"Partial OFS reconstruction",plan->files,plan->directories);
    else if(restart && v->restart_final)
        snprintf(summary,sizeof(summary),"Completed filesystem verified: %u file(s), %u folder(s).\n"
                 "Only the original DosType needs restoring. Nothing has been written.",
                 plan->files,plan->directories);
    else
        snprintf(summary,sizeof(summary),"Verified against the reference: %u file(s), %u folder(s).\n"
                 "%u sector(s) in the proposed reconstruction. The disk was not written.",
                 plan->files,plan->directories,plan->count);
    why=NULL;
done:
    if(running) {
        if(v->stop_now)why="Verification stopped. The disk was not written.";
        v->repair_phase=0;
        v->result=why?DOLLY_TEXT(VET_SELECTION_UNVERIFIED):DOLLY_TEXT(VET_SELECTION_VERIFIED);
        add_line(v,why?DOLLY_VET_ISSUE:DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,why?why:summary);
        finish_diagnostic_view(v,why && !v->stop_now?DOLLY_VET_ISSUE:DOLLY_VET_INFO);
    }
    if(v->w && !why && (restart || local)) {
        if(dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET_VERIFY_SELECTION),summary,
                                   v->restart_final?"Finish in place...":"Apply in place...",DOLLY_TEXT(VET3_BACK),NULL)==1)
            run_unformat_apply_native(v,reference,lock,selected,paths,count,plan,local_packet,local_bytes);
    } else if(v->w && !why) {
        const LONG action=dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET_VERIFY_SELECTION),summary,
                                                   DOLLY_TEXT(VET3_APPLY_NEW_MORE),
                                                   v->unformat_scope?"Apply in place...":"Close",
                                                   v->unformat_scope?"Close":NULL);
        if(action==2 && v->unformat_scope) {
            run_unformat_apply_native(v,reference,lock,selected,paths,count,plan,local_packet,local_bytes);
        } else if(action==1) {
            /* The reference lock, reader and selected headers must survive
             * approval, preparation and application of the exact proposal. */
            const char *result=run_unformat_apply_copy(v,reference,lock,selected,paths,count,plan);
            if(result && v->w)dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET3_TITLE_APPLY_NEW),
                                                       result,"OK",NULL,NULL);
        }
    } else if(v->w)dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET_VERIFY_SELECTION),why,"OK",NULL,NULL);
    if(restart)close_unformat_scope(v);
    dolly_block_close(reference);
    dolly_amiga_diagnostic_dispose(&reader);
    if(file)Close(file);
    if(lock)UnLock(lock);
    for(unsigned i=0;i<count;++i)free((void *)paths[i]);
    free(header);free(plan);free(local_packet);
}

/* A marker is only a reason to offer inspection, never evidence that
 * this image belongs to the supplied restore file. */
static int has_selective_abort_marker(DollyBlockSource *image) {
    DollyRdb *map=malloc(sizeof(*map));
    int found=0;
    if(map && dolly_rdb_scan(image,0u,512u,16u,map)==DOLLY_RDB_OK)
        for(unsigned i=0;i<map->partition_count && !found;++i) {
            const DollyPartition *part=map->partitions+i;
            unsigned char marker[4];
            if(part->dos_type_present && dolly_unformat_selective_type(part->dos_type) &&
               part->length_bytes>=512u &&
               dolly_block_read(image,part->start_bytes,marker,sizeof(marker)).status==DOLLY_BLOCK_OK)
                found=!memcmp(marker,"ABRT",4);
        }
    free(map);
    return found;
}

typedef struct RestoreImageFile {
    BPTR lock,fh;
    DollyBlockSource *source;
    DollyAmigaDiagnosticFile reader;
    uint64_t size;
} RestoreImageFile;

static int restore_image_open(RestoreImageFile *f,BPTR lock) {
    f->lock=lock?DupLock(lock):0;
    const BPTR file=f->lock?DupLock(f->lock):0;
    f->fh=file?OpenFromLock(file):0;
    if(file && !f->fh)UnLock(file);
    return f->fh && dolly_amiga_diagnostic_open(&f->reader,f->fh,&f->source,&f->size)==DOLLY_BLOCK_OK;
}

static int restore_image_pick(RestoreImageFile *f,struct Window *parent,
                              const char *title,const char *name,int *cancelled) {
    char path[256];
    if(!dolly_amiga_pick_named_backup_open(parent,title,name,path)) {
        *cancelled=1;
        return 0;
    }
    const BPTR lock=Lock((STRPTR)path,ACCESS_READ);
    const int ok=restore_image_open(f,lock);
    if(lock)UnLock(lock);
    return ok;
}

static void restore_image_close(RestoreImageFile *f) {
    dolly_block_close(f->source);
    dolly_amiga_diagnostic_dispose(&f->reader);
    if(f->fh)Close(f->fh);
    if(f->lock)UnLock(f->lock);
}

static int restore_stage_digest(VetWindow *v,DollyRawOutput *raw,uint64_t size,
                                unsigned char *buf,size_t batch,unsigned char *digest) {
    DollySha256 sha;
    dolly_sha256_init(&sha);
    for(uint64_t at=0;at<size;) {
        const size_t n=size-at>batch?batch:(size_t)(size-at);
        if(!tick(v,DOLLY_VET_SOURCE,at) ||
           dolly_amiga_raw_output_read(raw,at,buf,n).status!=DOLLY_BLOCK_OK)return 0;
        dolly_sha256_update(&sha,buf,n);
        at+=n;
        v->repair_bytes=at;
    }
    dolly_sha256_final(&sha,digest);
    return 1;
}

typedef struct UnformatApproval {
    BPTR drawer;
    const char *name,*path;
    const void *packet;
    size_t bytes;
    unsigned char *readback;
    int saved,published;
} UnformatApproval;

/* Reuse the new-file-only staging path. Verify the exact bytes both after
 * reopening the stage and after publishing it under the chosen name. */
static int save_unformat_packet(UnformatApproval *a) {
    DollyRawOutput *raw=NULL;
    int ok=!dolly_amiga_raw_output_open(&raw,a->drawer,a->name,a->bytes,a->bytes) &&
           dolly_amiga_raw_output_write(raw,0,a->packet,a->bytes,1)==DOLLY_WRITE_VERIFIED &&
           dolly_amiga_raw_output_reopen_readonly(raw) &&
           dolly_amiga_raw_output_read(raw,0,a->readback,a->bytes).status==DOLLY_BLOCK_OK &&
           !memcmp(a->packet,a->readback,a->bytes) && dolly_amiga_path_unused(a->path);
    const char *result=dolly_amiga_raw_output_close(&raw,ok);
    if(!ok || result)return 0;
    /* A failed reopen cannot undo a successful Rename. Never delete at
     * the final path: a different object may now be bound to that name. */
    a->published=1;
    RestoreImageFile written={0};
    const BPTR published=Lock((STRPTR)a->path,ACCESS_READ);
    ok=published && restore_image_open(&written,published) && written.size==a->bytes &&
       dolly_block_read(written.source,0,a->readback,a->bytes).status==DOLLY_BLOCK_OK &&
       !memcmp(a->packet,a->readback,a->bytes);
    restore_image_close(&written);
    if(published)UnLock(published);
    return ok;
}

static int same_snapshot_gui(VetWindow *v,DollyBlockSource *source,uint64_t created,
                             const unsigned char *expected,size_t size) {
    unsigned char *fresh=NULL;
    size_t n=0;
    const DollyVetHooks hooks={v,tick,NULL};
    const int ok=dolly_unformat_snapshot_make_with_hooks(source,created,&fresh,&n,
        DOLLY_SNAPSHOT_CONSTRAINED_ENTRIES,&hooks) && n==size && !memcmp(fresh,expected,n);
    free(fresh);
    return ok;
}

static void run_snapshot_gui(VetWindow *v) {
    v->repair_requested=0;
    if(!AslBase || !v->w || !v->source_lock)return;
    DollyWarnings choice={.window_title=DOLLY_TEXT(VET_SNAPSHOT_TITLE)};
    if(!dolly_warning_add(&choice,DOLLY_TEXT(VET_SNAPSHOT_SAVE),
                          DOLLY_TEXT(VET_SNAPSHOT_SAVE_DESC),DOLLY_TEXT(VET_SELECT_FILE)) ||
       !dolly_warning_add(&choice,DOLLY_TEXT(VET_SNAPSHOT_LOAD),
                          DOLLY_TEXT(VET_SNAPSHOT_LOAD_DESC),DOLLY_TEXT(VET_SELECT_FILE))) {
        dolly_warnings_clear(&choice);
        return;
    }
    const int selected=dolly_warnings_choose_and_keep(v->w,&choice,0);
    struct Window *parent=choice.retained_window?choice.retained_window:v->w;
    RestoreImageFile input={0},snapshot={0};
    BPTR drawer=0;
    unsigned char *packet=NULL,*buf=NULL;
    size_t size=0;
    DollyBlockSource *view=NULL,*staged=NULL,*again=NULL;
    DollyRawOutput *raw=NULL;
    uint64_t created=0;
    char name[256],path[256],details[256];
    const DollyVetHooks hooks={v,tick,NULL};
    const char *why=NULL,*previous_result=v->result;
    const DollyVetLevel previous_level=v->result_level;
    int ok=0;
    if(selected!=1 && selected!=2)goto done;
    why=DOLLY_TEXT(VET_SNAPSHOT_REFUSED);
    if(!restore_image_open(&input,v->source_lock))goto done;
    if(selected==2) {
        int cancelled=0;
        if(!restore_image_pick(&snapshot,parent,DOLLY_TEXT(VET_SNAPSHOT_LOAD),"Unformat-metadata.dumb",&cancelled)){
            if(cancelled)why=NULL;
            goto done;
        }
        if(SameLock(input.lock,snapshot.lock)==LOCK_SAME ||
           !snapshot.size || snapshot.size>DOLLY_SNAPSHOT_CONSTRAINED_BYTES)goto done;
        size=(size_t)snapshot.size;
        packet=malloc(size);
        if(!packet || dolly_block_read(snapshot.source,0,packet,size).status!=DOLLY_BLOCK_OK)goto done;
    }
    drawer=choose_image_copy_window(parent,name,path,
             selected==1?DOLLY_TEXT(VET_SNAPSHOT_SAVE):DOLLY_TEXT(VET_REPAIR_TO_IMAGE),
             selected==1?"Unformat-metadata.dumb":"Recovered.raw");
    if(!drawer){why=NULL;goto done;}
    /* New destination only, including case-equivalent names and aliases.
     * RawOutput reserves a temporary file before atomically publishing. */
    if(!dolly_amiga_path_unused(path))goto done;
    dolly_warnings_clear(&choice);
    v->stop_now=0;v->running=1;v->repair_phase=1;
    v->repair_bytes=0;v->repair_size=input.size;
    v->result=DOLLY_TEXT(VET_CHECKING_PLAN);
    if(!layout(v))goto done;
    if(selected==1) {
        struct DateStamp stamp={0};
        DateStamp(&stamp);
        if(stamp.ds_Days<0 || stamp.ds_Minute<0 || stamp.ds_Tick<0)goto done;
        created=((uint64_t)(ULONG)stamp.ds_Days+2922u)*86400u+
                (uint64_t)(ULONG)stamp.ds_Minute*60u+(ULONG)stamp.ds_Tick/50u;
        if(!dolly_unformat_snapshot_make_with_hooks(input.source,created,&packet,&size,
             DOLLY_SNAPSHOT_CONSTRAINED_ENTRIES,&hooks) || size>DOLLY_SNAPSHOT_CONSTRAINED_BYTES ||
           !same_snapshot_gui(v,input.source,created,packet,size))goto done;
        buf=malloc(size);
        if(!buf || v->stop_now || !dolly_amiga_path_unused(path))goto done;
        UnformatApproval save={drawer,name,path,packet,size,buf,0,0};
        if(!save_unformat_packet(&save)) {
            if(save.published)why=DOLLY_TEXT(VET_SNAPSHOT_UNCERTAIN);
            goto done;
        }
    } else {
        if(!dolly_unformat_snapshot_preview_with_hooks(input.source,packet,size,&view,&created,
             DOLLY_SNAPSHOT_CONSTRAINED_ENTRIES,&hooks) || v->stop_now)goto done;
        /* Put the capture date in the final, explicitly non-destructive
         * review; consent applies to the whole historically saved tree. */
        const uint64_t epoch_days=created/86400u;
        if(epoch_days<2922u || epoch_days-2922u>INT32_MAX)goto done;
        const unsigned long days=(unsigned long)(epoch_days-2922u);
        struct DateTime when={0};
        UBYTE day[32],date[64],clock[32];
        when.dat_Stamp.ds_Days=(LONG)days;
        when.dat_Stamp.ds_Minute=(LONG)((created%86400u)/60u);
        when.dat_Stamp.ds_Tick=(LONG)((created%60u)*50u);
        when.dat_Format=FORMAT_DOS;when.dat_StrDay=day;when.dat_StrDate=date;when.dat_StrTime=clock;
        if(!DateToStr(&when))goto done;
        snprintf(details,sizeof(details),DOLLY_FORMAT(VET_SNAPSHOT_DATED,
            "Backup date: %s %s. Recover this historical tree to a new file? The source and backup stay unchanged."),
            (const char *)date,(const char *)clock);
        DollyWarnings approval={.window_title=DOLLY_TEXT(VET_SNAPSHOT_TITLE)};
        const int proceed=dolly_warning_add(&approval,DOLLY_TEXT(VET_REPAIR_TO_IMAGE),
             details,DOLLY_TEXT(VET_WRITE_COPY)) && dolly_warnings_review(v->w,&approval);
        dolly_warnings_clear(&approval);
        if(!proceed){why=NULL;goto done;}
        buf=malloc(REPAIR_COPY_BATCH);
        if(!buf || !dolly_amiga_path_unused(path) ||
           dolly_amiga_raw_output_open(&raw,drawer,name,input.size,REPAIR_COPY_BATCH))goto done;
        for(uint64_t at=0;at<input.size;) {
            const size_t n=input.size-at>REPAIR_COPY_BATCH?REPAIR_COPY_BATCH:(size_t)(input.size-at);
            if(!tick(v,DOLLY_VET_HISTORY,at) ||
               dolly_block_read(view,at,buf,n).status!=DOLLY_BLOCK_OK ||
               dolly_amiga_raw_output_write(raw,at,buf,n,1)!=DOLLY_WRITE_VERIFIED)goto done;
            at+=n;
            v->repair_bytes=at;
        }
        if(!dolly_amiga_raw_output_reopen_readonly(raw) ||
           dolly_block_open_backend(input.size,dolly_amiga_raw_output_read,audit_device_no_close,
                                    raw,&staged)!=DOLLY_BLOCK_OK ||
           !same_snapshot_gui(v,staged,created,packet,size) ||
           !dolly_unformat_snapshot_preview_with_hooks(input.source,packet,size,&again,NULL,
                 DOLLY_SNAPSHOT_CONSTRAINED_ENTRIES,&hooks) ||
           !dolly_unformat_snapshot_exact_copy(again,staged,&hooks) ||
           v->stop_now || !dolly_amiga_path_unused(path))goto done;
        for(size_t at=0;at<size;) {
            const size_t n=size-at>REPAIR_COPY_BATCH?REPAIR_COPY_BATCH:size-at;
            if(dolly_block_read(snapshot.source,at,buf,n).status!=DOLLY_BLOCK_OK ||
               memcmp(packet+at,buf,n))goto done;
            at+=n;
        }
        dolly_block_close(staged);staged=NULL;
        if(dolly_amiga_raw_output_close(&raw,1))goto done;
    }
    ok=1;
    why=selected==1?DOLLY_TEXT(VET_SNAPSHOT_SAVED):DOLLY_TEXT(VET_SNAPSHOT_COPY_VERIFIED);
done:;
    dolly_block_close(again);dolly_block_close(staged);dolly_block_close(view);
    dolly_amiga_raw_output_close(&raw,0);
    restore_image_close(&snapshot);restore_image_close(&input);
    if(drawer)UnLock(drawer);
    free(buf);free(packet);
    dolly_warnings_clear(&choice);
    v->repair_phase=0;
    if(why)add_line(v,ok?DOLLY_VET_INFO:DOLLY_VET_ISSUE,DOLLY_VET_NO_BLOCK,why);
    v->result=why?why:previous_result;
    finish_diagnostic_view(v,why?(ok?DOLLY_VET_INFO:DOLLY_VET_ISSUE):previous_level);
}

static int persist_unformat_approval(void *context,DollyUnformatSelectiveDurability action,
                                    const void *packet,size_t bytes) {
    UnformatApproval *a=context;
    if(action!=DOLLY_UNFORMAT_SELECTIVE_PERSIST_APPROVED || a->saved ||
       bytes!=a->bytes || memcmp(a->packet,packet,bytes))return 0;
    return a->saved=save_unformat_packet(a);
}

static unsigned unformat_partition_for(DollyBlockSource *image,const DollyVetLayout *layout) {
    DollyRdb *map=malloc(sizeof(*map));
    unsigned chosen=0;
    if(map && dolly_rdb_scan(image,0u,512u,16u,map)==DOLLY_RDB_OK)
        for(unsigned i=0;i<map->partition_count;++i) {
            const DollyPartition *p=map->partitions+i;
            if(p->start_bytes==layout->start && p->length_bytes==layout->length &&
               p->dos_type_present && p->dos_type==layout->dos_type &&
               p->reserved_blocks==layout->reserved) {
                if(chosen){chosen=0;break;}
                chosen=i+1u;
            }
        }
    free(map);
    return chosen;
}

typedef struct UnformatExport {
    VetWindow *view;
    UnformatApproval *approved;
} UnformatExport;

static void export_unformat_restore_file(struct Window *parent,void *context) {
    UnformatExport *export=context;
    UnformatApproval *approved=export->approved;
    char name[256],path[256];
    const BPTR drawer=choose_image_copy_window(parent,name,path,"Save Unformat restore file","Unformat-restore.iff");
    if(!drawer)return;
    UnformatApproval file={drawer,name,path,approved->packet,approved->bytes,approved->readback,0,0};
    const int ok=native_copy_separate(export->view,drawer) &&
                 (!approved->drawer || SameLock(approved->drawer,drawer)==LOCK_DIFFERENT) &&
                 dolly_amiga_path_unused(path) && save_unformat_packet(&file);
    if(ok && export->view->native_audit && !approved->drawer &&
       dolly_amiga_easy_request(parent,DOLLY_TEXT(VET3_TITLE_FINGERPRINT),
           DOLLY_TEXT(VET3_SAVE_SHA_PROMPT), DOLLY_TEXT(VET3_SAVE_FINGERPRINT),DOLLY_TEXT(VET3_SKIP),NULL)==1) {
        char proof_name[256],proof_path[256],proof[DOLLY_UNFORMAT_APPROVAL_BYTES];
        unsigned char verify[DOLLY_UNFORMAT_APPROVAL_BYTES];
        const BPTR where=choose_image_copy_window(parent,proof_name,proof_path,
             "Save Unformat approval fingerprint","Unformat-approved.sha256");
        if(where) {
            UnformatApproval fp={where,proof_name,proof_path,proof,sizeof(proof),verify,0,0};
            const int saved=SameLock(drawer,where)==LOCK_DIFFERENT &&
                native_copy_separate(export->view,where) &&
                dolly_amiga_path_unused(proof_path) && dolly_unformat_resume_approval_encode(
                    approved->packet,approved->bytes,proof) && save_unformat_packet(&fp);
            UnLock(where);
            dolly_amiga_easy_request(parent,DOLLY_TEXT(VET_SAVE_RESTORE_FILE),
                saved?"Restore file and separate fingerprint saved and verified.":
                    fp.published?DOLLY_TEXT(VET_SNAPSHOT_UNCERTAIN):
                    "The restore file was saved, but not the fingerprint.\n"
                    "Use a new file on a different volume, or keep a separate approved IFF copy.",
                "OK",NULL,NULL);
            UnLock(drawer);
            return;
        }
    }
    UnLock(drawer);
    dolly_amiga_easy_request(parent,DOLLY_TEXT(VET_SAVE_RESTORE_FILE),ok?DOLLY_TEXT(VET_RESTORE_FILE_VERIFIED):
        file.published?DOLLY_TEXT(VET_SNAPSHOT_UNCERTAIN):
        "Restore file was not saved and verified. Choose a new file outside the approval volume.",
        "OK",NULL,NULL);
}

static void unformat_apply_summary(VetWindow *v,const char *status,
    const char *image,UnformatApproval *approved) {
    struct Window *parent=v->w?v->w:v->parent;
    if(!parent)return;
    const char *title=DOLLY_TEXT(VET_UNFORMAT_WARN_STOP);
    char message[620];
    snprintf(message,sizeof(message),
        "%s\nWorking HDF (do not mount): %s\nApproval record: %s\n"
        "The original disk was not written.",status,image,approved->path);
    UnformatExport export={v,approved};
    DollyWarnings warning={.window_title=title,.information_only=1,
        .select_restore_file=export_unformat_restore_file,.restore_context=&export};
    warning.restore_summary=dolly_warning_add(&warning,"Unformat stopped",message,NULL);
    if(warning.restore_summary)(void)dolly_warnings_review(parent,&warning);
    else dolly_amiga_easy_request(parent,title,message,"OK",NULL,NULL);
    dolly_warnings_clear(&warning);
}

static const char *run_unformat_apply_copy(VetWindow *v,DollyBlockSource *reference,BPTR reference_lock,
        const DollyUnformatFfsSelectedHeader *selected,const char *const *paths,unsigned count,
        const DollyUnformatFfsSelectivePlan *reviewed) {
    DollyBlockSource *image=v->vet_disk_reader;
    const uint64_t bytes=dolly_block_size(image);
    const DollyVetLayout target=v->history_layout;
    if(!v->w || v->stop_now || !bytes || bytes>INT32_MAX)return "No working HDF was created.";
    char name[256],path[256],aname[256],apath[256],message[620];
    const BPTR drawer=choose_image_copy(v,name,path,"Choose new Unformat working HDF","Unformat-working.hdf");
    if(!drawer)return NULL;
    BPTR receipt=0;
    const char *why="Choose a new working HDF outside the source disk and reference volume.";
    DollyRawOutput *raw=NULL;
    DollyBlockSource *staged=NULL;
    unsigned char *buf=NULL,*readback=NULL;
    void *packet=NULL;
    size_t packet_bytes=0;
    int running=0,stopped=0,success=0;
    UnformatApproval approval={0};
    unsigned char id[32],before_close[32],after_open[32];
    uint32_t map;
    if(!native_copy_separate(v,drawer) || SameLock(reference_lock,drawer)!=LOCK_DIFFERENT ||
       !dolly_amiga_path_unused(path))goto done;
    receipt=choose_image_copy(v,aname,apath,"Choose independent Unformat approval record","Unformat-approved.iff");
    if(!receipt){why=NULL;goto done;}
    why="Choose a new approval file on a separate persistent disk volume, not RAM:.";
    DollyPhysicalEntry record;
    uint64_t record_start,record_length;
    if(dolly_physical_from_lock(receipt,&record,&record_start,&record_length)!=1 || !record_length ||
       !native_copy_separate(v,receipt) || SameLock(receipt,drawer)!=LOCK_DIFFERENT ||
       SameLock(receipt,reference_lock)!=LOCK_DIFFERENT || !dolly_amiga_path_unused(apath))goto done;
    snprintf(message,sizeof(message),
        "Apply the verified selection (%u files) to a new working HDF?\n"
        "Working HDF: %.170s\nApproval record: %.170s\n"
        "The scanned disk will not be written.",count,path,apath);
    if(dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET3_APPROVE_SELECTION),message,
                               DOLLY_TEXT(VET3_APPLY_NEW),DOLLY_TEXT(VET_CANCEL),NULL)!=1){why=NULL;goto done;}
    /* The ID binds this operation; it is not an authentication key, a
     * media serial number or evidence of exclusive raw device access. */
    struct DateStamp stamp={0};
    DateStamp(&stamp);
    DollySha256 sha;
    dolly_sha256_init(&sha);
    dolly_sha256_update(&sha,&stamp,sizeof(stamp));
    dolly_sha256_update(&sha,path,strlen(path)+1u);
    dolly_sha256_update(&sha,apath,strlen(apath)+1u);
    dolly_sha256_final(&sha,id);
    const DollyVetHooks check={v,tick,NULL};
    running=v->running=1;v->stop_now=0;v->polls=0;v->paint.valid=0;
    v->result="Preparing exact Unformat selection";v->repair_phase=1;
    why="The source or exact selection could not be verified.";
    if(!layout(v) || !vet_native_map(v,&map) || map!=v->vet_disk_map)goto done;
    notify_parent(v,0);
    const unsigned part=unformat_partition_for(image,&target);
    if(!part || dolly_unformat_selective_review_image(image,id,part,&target,reference,selected,paths,count,
               &check,&packet,&packet_bytes)!=DOLLY_UNFORMAT_FFS_READY)goto done;
    /* Do not silently substitute a newly derived plan after the user saw
     * the reviewed plan, even if it happens to contain the same paths. */
    DollyUnformatResumeIff envelope;
    DollyUnformatSelectiveJournal *exact=malloc(sizeof(*exact));
    const int matches=exact && dolly_unformat_resume_iff_decode(packet,packet_bytes,&envelope) &&
        dolly_unformat_selective_journal_decode(envelope.payload,envelope.payload_size,exact) &&
        dolly_unformat_ffs_selective_same(reviewed,&exact->plan);
    free(exact);
    if(!matches || !vet_native_map(v,&map) || map!=v->vet_disk_map)goto done;
    buf=malloc(REPAIR_COPY_BATCH);readback=malloc(packet_bytes);
    why="Not enough memory to stage and verify the working HDF.";
    if(!buf || !readback)goto done;
    approval=(UnformatApproval){receipt,aname,apath,packet,packet_bytes,readback,0,0};
    why=dolly_amiga_raw_output_open(&raw,drawer,name,bytes,REPAIR_COPY_BATCH);
    if(why)goto done;
    v->result="Staging a private copy of the scanned disk";
    v->repair_phase=2;v->repair_size=bytes;v->repair_bytes=0;
    why="Could not stage and verify the source disk.";
    for(uint64_t at=0;at<bytes;) {
        const size_t n=bytes-at>REPAIR_COPY_BATCH?REPAIR_COPY_BATCH:(size_t)(bytes-at);
        if(!tick(v,DOLLY_VET_SOURCE,at) ||
           dolly_block_read(image,at,buf,n).status!=DOLLY_BLOCK_OK ||
           dolly_amiga_raw_output_write(raw,at,buf,n,1)!=DOLLY_WRITE_VERIFIED)goto done;
        at+=n;v->repair_bytes=at;
    }
    why="The destination handler did not grant exclusive access to the staged file.";
    if(!dolly_amiga_raw_output_sector_lease(raw))goto done;
    const DollyVetSectorIO stage={raw,dolly_amiga_raw_output_sector_idle,dolly_amiga_raw_output_sector_flush,
                                     dolly_amiga_raw_output_sector_read,dolly_amiga_raw_output_sector_write};
    v->result="Applying Unformat to the private HDF";v->repair_phase=1;
    int offer=0;
    const DollyVetSectorResult applied=dolly_unformat_selective_apply_staged_image(&stage,bytes,id,reference,
           &target,packet,packet_bytes,persist_unformat_approval,&approval,&check,&offer);
    why=approval.saved?"Could not safely finish the private HDF.":
        approval.published?DOLLY_TEXT(VET_SNAPSHOT_UNCERTAIN):
                        "Could not save and verify the approval record. No HDF sectors were patched.";
    if(applied!=DOLLY_VET_SECTOR_VERIFIED && !(offer && approval.saved))goto done;
    stopped=offer!=0;
    /* Stop is already latched for a verified ABRT state. For its final
     * readback, verify without polling that latched cancellation again. */
    v->result=stopped?"Verifying the stopped HDF":"Verifying the finished HDF";
    v->repair_phase=3;
    why="Could not verify the private HDF after reopening it.";
    if(stopped)v->stop_now=0;
    if(!restore_stage_digest(v,raw,bytes,buf,REPAIR_COPY_BATCH,before_close) ||
       !dolly_amiga_raw_output_reopen_readonly(raw) ||
       !restore_stage_digest(v,raw,bytes,buf,REPAIR_COPY_BATCH,after_open) ||
       memcmp(before_close,after_open,sizeof(before_close)))goto done;
    if(stopped && (dolly_block_open_backend(bytes,dolly_amiga_raw_output_read,audit_device_no_close,
                                             raw,&staged)!=DOLLY_BLOCK_OK ||
                   dolly_unformat_selective_inspect_image(staged,reference,packet,packet_bytes,
                                         readback,packet_bytes,&check)!=DOLLY_VET_SECTOR_VERIFIED))goto done;
    dolly_block_close(staged);staged=NULL;
    if(v->stop_now || !dolly_amiga_path_unused(path))goto done;
    why=dolly_amiga_raw_output_close(&raw,1);
    success=!why;
done:;
    dolly_block_close(staged);
    const char *cleanup=dolly_amiga_raw_output_close(&raw,0);
    if(cleanup)why=cleanup;
    else if(v->stop_now && !success)why="Unformat stopped. The working HDF was not published.";
    if(running) {
        v->repair_phase=0;v->stop_now=0;
        v->result=success?(stopped?"Verified stopped HDF retained with ABRT":
                                  "Unformat completed and verified in a new HDF"):
                           "Unformat did not complete; original disk unchanged";
        finish_diagnostic_view(v,!success?DOLLY_VET_ISSUE:DOLLY_VET_INFO);
    }
    if(success && stopped)unformat_apply_summary(v,"Unformat stopped after writing ABRT.",path,&approval);
    else if(success)why="Unformat completed and verified in a new HDF. The original disk was not written.";
    if(approval.saved && !success)
        add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,"The saved approval record may remain; no final HDF was verified.");
    free(packet);free(readback);free(buf);
    if(receipt)UnLock(receipt);
    UnLock(drawer);
    return why;
}

static const char *restore_image_make_copy(VetWindow *v,RestoreImageFile *img,
        RestoreImageFile *reference,RestoreImageFile *iff,RestoreImageFile *approved,
        const void *packet,const void *trusted,DollyUnformatSelectiveMode mode) {
    const int undo=mode==DOLLY_UNFORMAT_SELECTIVE_UNDO;
    if(!v->w || v->stop_now)return "Unformat stopped. The original image was not changed.";
    char name[256],path[256];
    const BPTR drawer=choose_image_copy(v,name,path,undo?"Save Unformat undo HDF":"Save Unformat resumed HDF",
                                         undo?"Unformat-Undo.hdf":"Unformat-Resumed.hdf");
    if(!drawer)return "No new image was saved.";
    const char *why="Choose a new file on a different volume from the inputs.";
    DollyRawOutput *raw=NULL;
    unsigned char *buf=NULL;
    unsigned char before_close[DOLLY_SHA256_BYTES],after_open[DOLLY_SHA256_BYTES];
    if(SameLock(img->lock,drawer)!=LOCK_DIFFERENT || SameLock(reference->lock,drawer)!=LOCK_DIFFERENT ||
       SameLock(iff->lock,drawer)!=LOCK_DIFFERENT || SameLock(approved->lock,drawer)!=LOCK_DIFFERENT ||
       !dolly_amiga_path_unused(path))goto done;
    if(img->size>INT32_MAX) {why="The working HDF must be smaller than 2 GiB.";goto done;}
    buf=malloc(REPAIR_COPY_BATCH);
    if(!buf){why="Not enough memory to verify the working image.";goto done;}
    why=dolly_amiga_raw_output_open(&raw,drawer,name,img->size,REPAIR_COPY_BATCH);
    if(why)goto done;
    v->result="Staging a private copy of the interrupted HDF";
    v->repair_phase=2;v->repair_size=img->size;v->repair_bytes=0;
    why="Could not stage and verify the interrupted HDF.";
    for(uint64_t at=0;at<img->size;) {
        const size_t n=img->size-at>REPAIR_COPY_BATCH?REPAIR_COPY_BATCH:(size_t)(img->size-at);
        if(!tick(v,DOLLY_VET_SOURCE,at) ||
           dolly_block_read(img->source,at,buf,n).status!=DOLLY_BLOCK_OK ||
           dolly_amiga_raw_output_write(raw,at,buf,n,1)!=DOLLY_WRITE_VERIFIED)goto done;
        at+=n;
        v->repair_bytes=at;
    }
    why="The destination handler did not grant exclusive access to the staged file.";
    if(!dolly_amiga_raw_output_sector_lease(raw))goto done;
    const DollyVetSectorIO stage={raw,dolly_amiga_raw_output_sector_idle,dolly_amiga_raw_output_sector_flush,
                                    dolly_amiga_raw_output_sector_read,dolly_amiga_raw_output_sector_write};
    const DollyVetHooks check={v,tick,NULL};
    v->result=undo?"Undoing Unformat on the private HDF":"Resuming Unformat on the private HDF";
    v->repair_phase=1;
    why="The private HDF could not be reconstructed and verified.";
    if(dolly_unformat_selective_restore_staged_image(&stage,img->size,reference->source,
        packet,(size_t)iff->size,trusted,(size_t)approved->size,mode,&check)!=DOLLY_VET_SECTOR_VERIFIED)
        goto done;
    v->result="Verifying the complete HDF before publication";
    v->repair_phase=3;v->repair_bytes=0;
    if(!restore_stage_digest(v,raw,img->size,buf,REPAIR_COPY_BATCH,before_close) ||
       !dolly_amiga_raw_output_reopen_readonly(raw) ||
       !restore_stage_digest(v,raw,img->size,buf,REPAIR_COPY_BATCH,after_open) ||
       memcmp(before_close,after_open,sizeof(before_close)) || v->stop_now || !dolly_amiga_path_unused(path))goto done;
    why=dolly_amiga_raw_output_close(&raw,1);
done:;
    const char *cleanup=dolly_amiga_raw_output_close(&raw,0);
    if(cleanup)why=cleanup;
    else if(v->stop_now && why)why="Unformat stopped. No final image was saved.";
    free(buf);
    UnLock(drawer);
    return why;
}

#ifdef DOLLY_QA_GUI_UNFORMAT
typedef struct RestoreFixtureApproval { const void *packet;size_t bytes; } RestoreFixtureApproval;
static int fixture_sector_idle(void *unused) {
    (void)unused;return dolly_qa_endpoint_live();
}
static int fixture_sector_read(void *unused,uint64_t at,void *out,size_t bytes) {
    (void)unused;return dolly_qa_endpoint_read(at,out,bytes);
}
static int fixture_sector_write(void *unused,uint64_t at,const void *data,size_t bytes) {
    (void)unused;return dolly_qa_endpoint_write(at,data,bytes);
}
static int fixture_sector_flush(void *unused) {
    (void)unused;return dolly_qa_endpoint_flush();
}
static int fixture_restore_approval(void *opaque,DollyUnformatSelectiveDurability action,
                                    const void *packet,size_t bytes) {
    const RestoreFixtureApproval *a=opaque;
    return action==DOLLY_UNFORMAT_SELECTIVE_AUTHENTICATE_STORED &&
           a->bytes==bytes && !memcmp(a->packet,packet,bytes);
}
static int restore_fixture_enabled(void) {
    /* Second opt-in marker; the stock adapter independently checks the
     * mounted marker, prestate, extent, driver/unit and on-disk fixture. */
    BPTR marker=Lock("QAAPP:gui-device",ACCESS_READ);
    if(!marker)return 0;
    UnLock(marker);
    return 1;
}
static const char *restore_device_fixture(VetWindow *v,uint64_t capacity,
    const RestoreImageFile *ref,const void *packet,const void *approved,size_t bytes,int *cancelled) {
    const char *title="Test partition - Unformat";
    const DollyEndpoint *ep=v->vet_selected;
    char driver[DOLLY_PHYS_DRIVER_LEN];
    ULONG unit=0;
    const char *tail=ep?dolly_amiga_parse_unit(ep->path,driver,sizeof(driver),&unit):NULL;
    /* This adapter is intentionally restricted to our disposable HDF.
     * The selected endpoint must match that exact adapter, not merely
     * contain the same data somewhere else. Repeat the engine proof
     * after confirmation, on the retained Inhibited test handle. */
    if(!restore_fixture_enabled() || v->stop_now || !ep ||
       ep->kind!=DOLLY_ENDPOINT_PARTITION || ep->partition!=0u ||
       !tail || strcmp(tail," / 1") || strcmp(driver,"scsi.device") || unit!=0u ||
       !dolly_unformat_selective_receipt_matches_partition(packet,bytes,
             (unsigned)ep->partition+1u,ep->partition_start_bytes,ep->partition_length_bytes))
        return "The selected partition is not the disposable WinUAE test partition.";
    char confirm[360];
    snprintf(confirm,sizeof(confirm),
        "Resume Unformat on the selected WinUAE test partition?\n%.86s\n"
        "This overwrites filesystem metadata on that test partition.",
        ep->path);
    if(dolly_amiga_easy_request(v->w,title,confirm,DOLLY_TEXT(VET3_WRITE_TEST_PART),DOLLY_TEXT(VET_CANCEL),NULL)!=1) {
        *cancelled=1;
        return NULL;
    }
    DollyUnformatResumeIff env;
    DollyUnformatSelectiveJournal *j=malloc(sizeof(*j));
    if(!j)return "No memory to verify the test restore file.";
    const char *why="Test restore file or partition did not match. No writes started.";
    if(dolly_unformat_resume_iff_decode(packet,bytes,&env) && env.engine==DOLLY_UNFORMAT_RESUME_DUF1 &&
       dolly_unformat_selective_journal_decode(env.payload,env.payload_size,j) &&
       !j->reference.start && j->reference.length==ref->size &&
       dolly_qa_endpoint_begin(j->media_id,capacity,env.start,env.length,2)) {
        const DollyVetSectorIO io={NULL,fixture_sector_idle,fixture_sector_flush,
                                       fixture_sector_read,fixture_sector_write};
        RestoreFixtureApproval approval={approved,bytes};
        const DollyVetSectorResult result=dolly_unformat_selective_execute_guarded(&io,capacity,
            j->media_id,ref->source,&j->reference,packet,bytes,DOLLY_UNFORMAT_SELECTIVE_RESUME,
            fixture_restore_approval,&approval,NULL,NULL);
        const int ended=dolly_qa_endpoint_end();
        why=!ended?"Test partition: could not release Inhibit.":
            result==DOLLY_VET_SECTOR_VERIFIED?NULL:
            result==DOLLY_VET_SECTOR_REFUSED?"Test partition failed recheck. No writes started.":
            "Test partition write did not finish. Check the ABRT state.";
    }
    free(j);
    return why;
}
#endif

/* Probe only the explicitly selected RDB PART, never another partition
 * carrying ABRT. The probe offers inspection, not authorization. */
/* A readable non-ABRT sector is normal, but a failed probe is not:
 * propagate the actual read/setup error rather than falling through to the
 * unrelated offline-repair eligibility checks. */
static DollyUnformatResumeEngine native_local_engine(uint32_t type) {
    if(type==UINT32_C(0x50465303))return DOLLY_UNFORMAT_RESUME_PFS_LOCAL;
    if(type==UINT32_C(0x53465300) || type==UINT32_C(0x53465302))
        return DOLLY_UNFORMAT_RESUME_SFS_LOCAL;
    return DOLLY_UNFORMAT_RESUME_DUR1;
}

int dolly_amiga_unformat_reference_selected(const DollyEndpoint *ep) {
    if(!ep || ep->kind!=DOLLY_ENDPOINT_PARTITION ||
       !ep->partition_start_bytes || ep->partition_start_bytes%512u ||
       ep->partition_length_bytes<=40u*512u || ep->partition_length_bytes%512u ||
       ep->outside_range!=DOLLY_RANGE_STRICT)return 0;
    const uint32_t type=ep->selected_rdb_dos_type;
    const int is_sfs=type==UINT32_C(0x53465300) || type==UINT32_C(0x53465302);
    const int is_pfs=type==UINT32_C(0x50465303);
#ifdef DOLLY_QA_GUI_UNFORMAT
    if((!is_sfs && !is_pfs) || ep->partition!=0 || ep->partition_start_bytes!=262144u ||
       ep->partition_length_bytes!=(is_pfs?8388608u:8126464u))return 0;
    struct Process *self=(struct Process *)FindTask(NULL);
    APTR previous=self->pr_WindowPtr;
    self->pr_WindowPtr=(APTR)-1;
    BPTR flag=Lock(is_pfs?"QAAPP:pfs-unformat-test":"QAAPP:sfs-unformat-test",ACCESS_READ);
    self->pr_WindowPtr=previous;
    if(!flag)return 0;
    UnLock(flag);
    return 1;
#else
    return is_sfs || is_pfs;
#endif
}

static int native_restore_marker(VetWindow *v,DollySurfaceScan *scan,DollyWarnings *warnings,
                                 const char **failure) {
    const DollyEndpoint *ep=v->vet_selected;
    *failure=NULL;
    if(!ep || ep->kind!=DOLLY_ENDPOINT_PARTITION ||
       (!dolly_unformat_selective_native_apply_type(ep->selected_rdb_dos_type)
        && !dolly_amiga_unformat_reference_selected(ep)) || ep->outside_range!=DOLLY_RANGE_STRICT)return 0;
    if(!dolly_surface_open(scan,ep,v->w,DOLLY_IO_SOURCE,0,warnings)) {
        *failure=scan->failure?scan->failure:"Cannot open the selected partition for reading.";
        return 0;
    }
    if(!scan->is_rdb_partition || scan->rdb_dos_type!=ep->selected_rdb_dos_type ||
       scan->rdb_size_block!=512u || scan->rdb_sectors_per_block!=1u ||
       scan->rdb_sector_origin || scan->rdb_overlaps_reserved ||
       scan->first_lba*512u!=ep->partition_start_bytes ||
       scan->total*512u!=ep->partition_length_bytes) {
        *failure="The selected partition did not match its current RDB geometry.";
        return 0;
    }
    unsigned char marker[4];
    if(audit_device_read(scan,0,marker,sizeof(marker)).status!=DOLLY_BLOCK_OK) {
        *failure=scan->failure?scan->failure:"Cannot read sector zero of the selected partition.";
        return 0;
    }
    return !memcmp(marker,"ABRT",4);
}

static int offer_native_restore(VetWindow *v,const char **failure) {
    DollySurfaceScan scan={0};
    DollyWarnings warnings={0};
    const int found=native_restore_marker(v,&scan,&warnings,failure);
    dolly_surface_close(&scan);
    dolly_surface_log_clear(&scan.log);
    dolly_warnings_clear(&warnings);
    return found;
}

static const char *check_native_restore(VetWindow *v,const RestoreImageFile *iff,
    const RestoreImageFile *approved,const RestoreImageFile *ref,const void *packet,
    const void *trusted,size_t bytes,const DollyVetHooks *hooks
#ifdef DOLLY_QA_GUI_UNFORMAT
    ,uint64_t *verified_capacity
#endif
    ) {
#ifdef DOLLY_QA_GUI_UNFORMAT
    *verified_capacity=0;
#endif
    const DollyEndpoint *ep=v->vet_selected;
    DollySurfaceScan selected={0},disk={0};
    DollyWarnings warnings={0};
    DollyBlockSource *source=NULL;
    const char *why="The restore file points to a different RDB partition. No sectors were written.";
    if(!dolly_unformat_selective_receipt_matches_partition(packet,bytes,
           (unsigned)ep->partition+1u,ep->partition_start_bytes,ep->partition_length_bytes))
        goto done;
    why="The selected partition changed or no longer has ABRT. No sectors were written.";
    const char *probe_failure=NULL;
    if(!native_restore_marker(v,&selected,&warnings,&probe_failure)) {
        if(probe_failure)why=probe_failure;
        goto done;
    }
    const uint64_t capacity=selected.geometry.block_count*512u;
    /* DUF1 authenticates the whole backing disk. Read sibling sectors but
     * only inhibit the selected extent. Simultaneous sibling changes cause
     * content verification to fail; no writing is implemented here. */
    DollyEndpoint full=*ep;
    full.kind=DOLLY_ENDPOINT_UNIT;
    snprintf(full.path,sizeof(full.path),"%s / Unit %lu",selected.device.driver,
             (unsigned long)selected.device.unit);
    why="Cannot verify the backing disk. No sectors were written.";
    if(!dolly_surface_open(&disk,&full,v->w,DOLLY_IO_SOURCE,0,&warnings) ||
       disk.total*512u!=capacity || disk.device.unit!=selected.device.unit ||
       strcmp(disk.device.driver,selected.device.driver) ||
       strcmp(disk.device_name,selected.device_name))goto done;
    dolly_surface_close(&selected);
    why="Checking the selected partition was cancelled.";
    if(!dolly_warnings_review(v->w,&warnings))goto done;
    why="Keep all three input files off the selected partition and the approval on a separate volume.";
    DollyMountList *mounts=malloc(sizeof(*mounts));
    if(!mounts)goto done;
    int separate=dolly_amiga_mounted_extents(&disk.device,ep->partition_start_bytes,
                                            ep->partition_length_bytes,1,mounts);
    for(unsigned i=0;separate && i<mounts->count;++i) {
        const DollyMountedVolume *mount=&mounts->entries[i];
        separate=!dolly_amiga_lock_uses_mount(iff->lock,mount) &&
                 !dolly_amiga_lock_uses_mount(approved->lock,mount) &&
                 !dolly_amiga_lock_uses_mount(ref->lock,mount);
    }
    free(mounts);
    if(!separate)goto done;
    why="Could not isolate the selected partition. No sectors were written.";
    if(!dolly_amiga_guard_read(&disk.mount_guard,v->w,&disk.device,
                              ep->partition_start_bytes,ep->partition_length_bytes,iff->lock))
        goto done;
    why="The selected partition or reference could not be verified. No sectors were written.";
    if(dolly_block_open_backend(capacity,audit_device_read,audit_device_no_close,&disk,&source)
        !=DOLLY_BLOCK_OK)goto done;
    char driver[DOLLY_PHYS_DRIVER_LEN];
    ULONG unit;
    const char *name=dolly_amiga_parse_unit(ep->path,driver,sizeof(driver),&unit);
    if(!name || strncmp(name," / ",3) || !selected_offline_partition_matches(ep,name+3,source))goto done;
    if(dolly_unformat_selective_inspect_image(source,ref->source,packet,bytes,trusted,bytes,
                                             hooks)==DOLLY_VET_SECTOR_VERIFIED &&
       !v->stop_now && dolly_amiga_read_guard_check(disk.mount_guard)) {
#ifdef DOLLY_QA_GUI_UNFORMAT
        *verified_capacity=capacity;
#endif
        why=NULL;
    }
done:
    dolly_block_close(source);
    dolly_surface_close(&disk);
    dolly_surface_close(&selected);
    dolly_surface_log_clear(&disk.log);
    dolly_surface_log_clear(&selected.log);
    dolly_warnings_clear(&warnings);
    return why;
}

typedef struct NativeUnformatResume {
    DollySurfaceScan scan;
    DollyAmigaWriteTarget writer;
    DollyMountList mounts;
    DollyMountedVolume mount;
    const DollyUnformatSelectiveJournal *journal;
    const unsigned char *approved;
    size_t packet_bytes;
    int inhibited,unregistered,invalidated,applying,terminal_only;
    const DollyUnformatReferenceJournal *reference_journal;
#ifdef DOLLY_QA_GUI_UNFORMAT
    VetWindow *qa_stop_window;
    unsigned qa_writes;
#endif
} NativeUnformatResume;

static int native_resume_idle(void *context) {
    NativeUnformatResume *r=context;
    if(r->invalidated || (!r->inhibited && !r->unregistered) ||
       !dolly_amiga_mounted_extents(&r->scan.device,r->writer.start,r->writer.length,1,&r->mounts) ||
       (r->unregistered?r->mounts.count!=0:
          (r->mounts.count!=1 ||
           dolly_amiga_classify_mount_hidden(&r->mount,&r->mounts)!=DOLLY_MOUNT_HIDDEN))) {
        r->invalidated=1;
        return 0;
    }
    return 1;
}

static int native_resume_read(void *context,uint64_t offset,void *data,size_t bytes) {
    NativeUnformatResume *r=context;
    if(bytes!=512u || offset%512u || !native_resume_idle(r))return 0;
    const DollyBlockReadResult got=dolly_surface_read(&r->scan,offset,data,bytes);
    return got.status==DOLLY_BLOCK_OK && got.bytes_read==bytes;
}

static int native_resume_write(void *context,uint64_t offset,const void *data,size_t bytes) {
    NativeUnformatResume *r=context;
    if(bytes!=512u || offset%512u || offset<r->writer.start ||
       offset-r->writer.start>r->writer.length-512u || !native_resume_idle(r))return 0;
    if(offset!=r->writer.start) {
        if(r->terminal_only)return 0;
        if(r->reference_journal) {
            unsigned i=0;
            while(i<r->reference_journal->count && r->reference_journal->patches[i].offset!=offset)++i;
            if(i==r->reference_journal->count)return 0;
        } else {
            unsigned i=0;
            while(i<r->journal->plan.count && r->journal->plan.patch[i].offset!=offset)++i;
            if(i==r->journal->plan.count)return 0;
        }
    }
    /* The existing transport performs CMD_UPDATE and exact readback.
     * This request never inherits permission to write RDB or neighbors. */
    const int verified=dolly_amiga_write_batch(&r->writer,offset-r->writer.start,data,bytes,1)==DOLLY_WRITE_VERIFIED;
#ifdef DOLLY_QA_GUI_UNFORMAT
    if(verified && r->qa_stop_window && ++r->qa_writes==3u) {
        VetWindow *v=r->qa_stop_window;
        v->result="QA: press Stop now (3 writes verified)";
        const int pfs=r->reference_journal && r->reference_journal->layout.dos_type==UINT32_C(0x50465303);
        if(r->reference_journal && v->w)SetWindowTitles(v->w,
            (STRPTR)(pfs?"Dolly - PFS Stop checkpoint":"Dolly - SFS Stop checkpoint"),(STRPTR)-1);
        for(unsigned n=0;n<1500u && !v->stop_now;++n) {
            pump_parent(v);
            pump(v);
            Delay(1);
        }
        if(r->reference_journal && v->w)SetWindowTitles(v->w,
            (STRPTR)(pfs?DOLLY_TEXT(VETRC_UNFORMAT_PFS):DOLLY_TEXT(VETRC_UNFORMAT_SFS)),(STRPTR)-1);
    }
#endif
    return verified;
}

static int native_resume_flush(void *context) {
    /* write_batch already issues CMD_UPDATE before verified completion. */
    return native_resume_idle(context);
}

static int native_resume_approve(void *context,DollyUnformatSelectiveDurability action,
                                 const void *packet,size_t bytes) {
    const NativeUnformatResume *r=context;
    return action==(r->applying?DOLLY_UNFORMAT_SELECTIVE_AUTHORIZE_VOLATILE:
                                DOLLY_UNFORMAT_SELECTIVE_AUTHENTICATE_STORED) &&
           bytes==r->packet_bytes && !memcmp(r->approved,packet,bytes);
}

static const char *run_native_resume(VetWindow *v,const RestoreImageFile *iff,
    const RestoreImageFile *approved,const RestoreImageFile *ref,const void *packet,
    const void *trusted,size_t bytes,const DollyVetHooks *hooks,int *may_have_written,int *offer) {
    const int local=ref==NULL;
    const int fresh=offer!=NULL, restart=fresh && v->restart_preview, apply=fresh && !restart;
    if(offer)*offer=0;
    const DollyEndpoint *ep=v->vet_selected;
    DollyWarnings warnings={0};
    NativeUnformatResume *r=calloc(1,sizeof(*r));
    DollyUnformatSelectiveJournal *j=malloc(sizeof(*j));
    DollyUnformatResumeIff env;
    const char *why="Not enough memory to resume Unformat.";
    if(!r || !j)goto done;
    why="The restore file no longer matches a supported native partition. No sectors were written.";
    if(!ep || !dolly_unformat_selective_native_apply_type(ep->selected_rdb_dos_type) ||
       !dolly_unformat_selective_receipt_matches_partition(packet,bytes,
           (unsigned)ep->partition+1u,ep->partition_start_bytes,ep->partition_length_bytes) ||
       !dolly_unformat_resume_iff_decode(packet,bytes,&env) ||
       env.engine!=(local?DOLLY_UNFORMAT_RESUME_OFS_LOCAL:DOLLY_UNFORMAT_RESUME_DUF1) ||
       (local && ((restart && !v->restart_local) ||
                  !dolly_unformat_selective_staged_type(ep->selected_rdb_dos_type))) ||
       !dolly_unformat_selective_journal_decode(env.payload,env.payload_size,j) ||
       j->target.dos_type!=ep->selected_rdb_dos_type ||
       (!local && (j->reference.start || j->reference.length!=ref->size)))goto done;
    r->journal=j;r->approved=trusted;r->packet_bytes=bytes;r->applying=fresh;r->terminal_only=restart && v->restart_final;
    why="Cannot open the selected partition for verified writes.";
    if(!dolly_surface_open_partition_io(&r->scan,ep,v->w,&warnings,&r->writer)) {
        if(r->scan.failure)why=r->scan.failure;
        goto done;
    }
    if(!dolly_warnings_review(v->w,&warnings)) {
        why="Resume cancelled before any write.";
        goto done;
    }
    why="The selected partition or its boot sector changed. No sectors were written.";
    unsigned char marker[512];
    if(r->writer.capacity!=j->disk_bytes || r->writer.start!=env.start ||
       r->writer.length!=env.length ||
       dolly_surface_read(&r->scan,r->writer.start,marker,sizeof(marker)).status!=DOLLY_BLOCK_OK ||
       memcmp(marker,apply?env.original_sector:(const unsigned char *)"ABRT",apply?512u:4u))goto done;
    why="Cannot identify a single filesystem handler for the selected partition. No sectors were written.";
    if(!dolly_amiga_mounted_extents(&r->scan.device,r->writer.start,r->writer.length,1,&r->mounts) ||
       r->mounts.count!=1)goto done;
    r->mount=r->mounts.entries[0];
    if(!r->mount.handler || !r->mount.entry || r->mount.start!=r->writer.start ||
       r->mount.length!=r->writer.length || r->mount.block_bytes!=512u ||
       r->mount.dos_type!=j->target.dos_type)goto done;
    why=DOLLY_TEXT(VET2_KEEP_RESTORE_SEPARATE);
    if((iff && dolly_amiga_lock_uses_mount(iff->lock,&r->mount)) ||
       (approved && dolly_amiga_lock_uses_mount(approved->lock,&r->mount)) ||
       (ref && dolly_amiga_lock_uses_mount(ref->lock,&r->mount)))goto done;
    if(v->stop_now || v->close_now) {
        why="Resume cancelled before any write.";
        goto done;
    }
    LONG dos_error=0;
    why="Inhibit failed for the selected partition. No sectors were written.";
    r->inhibited=dolly_amiga_inhibit_mount_ex(&r->mount,1,&dos_error);
    if(!r->inhibited) {
        if(dos_error==ERROR_OBJECT_IN_USE)
            why="The selected partition is in use. Close any open files and try again.";
        goto done;
    }
    why="The selected DOS volume did not go offline after Inhibit. No sectors were written.";
    if((r->mount.volume[0] &&
        dolly_amiga_wait_mount_hidden(&r->scan.device,&r->mount,101,&r->mounts)!=DOLLY_MOUNT_HIDDEN) ||
       !native_resume_idle(r))goto done;
    why="The driver rejected CMD_UPDATE before the repair. No sectors were written.";
    if(!dolly_amiga_write_target_update(&r->writer))goto done;
#ifdef DOLLY_QA_GUI_UNFORMAT
    if(fresh && r->writer.capacity==516096u && r->writer.start==262144u &&
       r->writer.length==65536u && !strcmp(r->scan.device.driver,"scsi.device") &&
       r->scan.device.unit==0) {
        BPTR opt_in=Lock("QAAPP:stop-after-writes",ACCESS_READ);
        if(opt_in) { UnLock(opt_in); r->qa_stop_window=v; }
    }
    /* Exact disposable cache fixtures, including the cylinder-padded
     * OS 3.1 copy. This path is not linked into the ordinary GUI. */
    if(fresh && dolly_unformat_selective_cached(j->target.dos_type) &&
       (r->writer.capacity==1122304u || r->writer.capacity==1548288u) &&
       r->writer.start==135168u &&
       r->writer.length==901120u && !strcmp(r->scan.device.driver,"scsi.device") &&
       r->scan.device.unit==0) {
        BPTR opt_in=Lock("QAAPP:stop-after-writes",ACCESS_READ);
        if(opt_in) { UnLock(opt_in); r->qa_stop_window=v; }
    }
    if(apply && local && j->target.dos_type==UINT32_C(0x444f5306)) {
        static const unsigned char expected[]=
            "\x6c\x5f\x0b\x36\x78\x1a\x50\xfa\x75\xa3\xd2\x98\x0c\x55\x24\x9a"
            "\xc1\x77\xe0\xd3\x4f\xa2\x18\xc6\x8c\xf6\x9d\x4e\x27\x6e\xee\x26";
        if(r->writer.capacity==1122304u && r->writer.start==135168u &&
           r->writer.length==901120u && !strcmp(r->scan.device.driver,"scsi.device") &&
           !r->scan.device.unit && j->selected_count==1u && j->selected[0]==867u &&
           !memcmp(j->disk_sha256,expected,32u)) {
            BPTR opt_in=Lock("QAAPP:stop-after-writes",ACCESS_READ);
            if(opt_in) { UnLock(opt_in); r->qa_stop_window=v; }
        }
    }
    if(apply && dolly_unformat_selective_long_names(j->target.dos_type)) {
        static const unsigned char expected[2][2][33]={
            {"\x3e\xe2\x4c\x56\xcd\x9e\x51\x36\xcc\x57\x85\xd9\x53\xbd\x4a\x85\xca\xfd\xd4\xf2\xad\x17\x65\xec\x50\xd6\x6f\x48\x59\xe3\x09\x17",
             "\x63\x6d\xe1\x65\xbf\xbb\x15\xf4\x48\x19\x00\xfe\x59\xf9\xfd\x33\xf3\xc6\xa1\x1c\x3f\x27\xd0\x75\xd4\x20\x1f\x46\xd8\x62\xc1\xd2"},
            {"\x41\x34\x1e\xb4\x87\x70\x90\x5e\x82\x84\x36\x8c\xdc\xf1\xb3\xbf\x09\xbb\xcb\x1f\x76\x2c\x92\x69\x6c\x17\x0e\x70\x30\x38\x14\x90",
             "\xbb\x49\x9b\xc7\xe0\x31\x6b\x0f\x45\x9d\x37\xb9\xdd\x0c\x7c\x64\xd7\x9b\x39\x16\x64\xf0\xa3\xac\xa3\x7b\x3e\xa6\x4d\x28\x83\x9d"},
        };
        const unsigned k=(unsigned)(j->target.dos_type&1u);
        if(r->writer.capacity==1122304u && r->writer.start==135168u &&
           r->writer.length==901120u && !strcmp(r->scan.device.driver,"scsi.device") &&
           !r->scan.device.unit && j->selected_count==1u && j->selected[0]==(k?867u:883u) &&
           !memcmp(j->disk_sha256,expected[k][0],32u) &&
           !memcmp(j->reference_sha256,expected[k][1],32u)) {
            BPTR opt_in=Lock("QAAPP:stop-after-writes",ACCESS_READ);
            if(opt_in) { UnLock(opt_in); r->qa_stop_window=v; }
        }
    }
#endif
    const DollyVetSectorIO io={r,native_resume_idle,native_resume_flush,native_resume_read,native_resume_write};
    const DollyVetSectorResult result=local && restart?
        dolly_unformat_ofs_local_restart_native(&io,r->writer.capacity,j->media_id,packet,bytes,
            native_resume_approve,r,hooks,offer):
        local?dolly_unformat_ofs_local_execute(&io,r->writer.capacity,j->media_id,packet,bytes,
            apply?DOLLY_UNFORMAT_SELECTIVE_APPLY:DOLLY_UNFORMAT_SELECTIVE_RESUME,
            native_resume_approve,r,hooks,offer):
        restart?
        dolly_unformat_selective_restart_native(&io,r->writer.capacity,j->media_id,ref->source,
                  &j->reference,packet,bytes,native_resume_approve,r,hooks,offer,r->terminal_only):
        apply?dolly_unformat_selective_apply_native(&io,r->writer.capacity,j->media_id,ref->source,
                  &j->reference,packet,bytes,native_resume_approve,r,hooks,offer):
        dolly_unformat_selective_execute_guarded(&io,r->writer.capacity,j->media_id,ref->source,
                  &j->reference,packet,bytes,DOLLY_UNFORMAT_SELECTIVE_RESUME,native_resume_approve,r,hooks,NULL);
    *may_have_written=result!=DOLLY_VET_SECTOR_REFUSED;
    why=result==DOLLY_VET_SECTOR_VERIFIED?NULL:result==DOLLY_VET_SECTOR_REFUSED?
        "Resume failed the final recheck. No sectors were written.":
        "Resume did not finish. Check the partition and keep the restore file.";
done:
    if(r) {
        dolly_surface_close(&r->scan);
        dolly_surface_log_clear(&r->scan.log);
        if(r->inhibited) {
            /* The ABRT state must not provoke a system requester on
             * release. Enable only the exact DOS entry we inhibited. */
            struct Process *self=(struct Process *)FindTask(NULL);
            APTR previous=self->pr_WindowPtr;
            self->pr_WindowPtr=(APTR)-1;
            const int released=dolly_amiga_inhibit_mount(&r->mount,0);
            self->pr_WindowPtr=previous;
            if(!released)why=*may_have_written?
                "Could not release Inhibit. The selected partition may have been changed.":
                "Could not release Inhibit. No sectors were written.";
        }
    }
    dolly_warnings_clear(&warnings);
    free(j);free(r);
    return why;
}

static int show_native_unformat_stop(VetWindow *v,const void *packet,size_t bytes) {
    unsigned char *readback=malloc(bytes);
    if(!readback)return 0;
    UnformatApproval approval={.packet=packet,.bytes=bytes,.readback=readback};
    UnformatExport export={v,&approval};
    DollyWarnings warning={.window_title=DOLLY_TEXT(VET_UNFORMAT_WARN_STOP),.information_only=1,
        .select_restore_file=export_unformat_restore_file,.restore_context=&export};
    warning.restore_summary=dolly_warning_add(&warning,"Unformat stopped",
        "The partition still has ABRT and is not ready to mount.\n"
        "You can save a restore file on another disk.",NULL);
    struct Window *parent=v->w?v->w:v->parent;
    if(parent && warning.restore_summary)(void)dolly_warnings_review(parent,&warning);
    dolly_warnings_clear(&warning);
    free(readback);
    return 1;
}

static void run_unformat_apply_native(VetWindow *v,DollyBlockSource *reference,BPTR lock,
    const DollyUnformatFfsSelectedHeader *selected,const char *const *paths,unsigned count,
    const DollyUnformatFfsSelectivePlan *reviewed,void *local_packet,size_t local_bytes) {
    if(!v->w || !v->unformat_scope || v->stop_now)return;
    if(dolly_unformat_selective_long_names(v->history_layout.dos_type)) {
        for(unsigned i=0;i<count;++i) {
            unsigned component=0;
            for(const char *p=paths[i];*p;++p) {
                if(*p=='/')component=0;
                else if(++component>DOLLY_UNFORMAT_FFS_NATIVE_LONG_NAME_MAX) {
                    dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET3_TITLE_APPLY_IN_PLACE),
                        DOLLY_TEXT(VET3_NAME_TOO_LONG),
                        "OK",NULL,NULL);
                    return;
                }
            }
        }
    }
    char confirm[480];
    if(local_packet)
        snprintf(confirm,sizeof(confirm),
            "Apply the %s (%u files) in place?\n%.105s\n"
            "Only the reviewed files will be restored.\n"
            "If you stop after writing begins, you can save a restore file.",
            v->history_layout.dos_type&1u?"empty FFS reconstruction":"partial OFS reconstruction",count,v->path);
    else if(v->restart_final)
        snprintf(confirm,sizeof(confirm),
            "Restore the original DosType on this verified partition?\n%.105s\n"
            "Only the first four bytes will change. No filesystem structures will be rewritten.",v->path);
    else
        snprintf(confirm,sizeof(confirm),
            "Apply the verified selection (%u files) in place?\n%.105s\n"
            "The partition will stay unavailable until Unformat finishes.\n"
            "If you stop after writing begins, you can save a restore file.",count,v->path);
    if(dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET_UNFORMAT_APPLY),confirm,
                               v->restart_final?"Restore DosType":"Apply in place",DOLLY_TEXT(VET_CANCEL),NULL)!=1)return;
    const DollyVetHooks check={v,tick,NULL};
    v->running=1;v->stop_now=0;v->polls=0;v->repair_phase=1;v->paint.valid=0;
    v->result="Preparing exact Unformat selection";v->stage=DOLLY_VET_SOURCE;
    const char *why="The partition or reviewed selection changed. No sectors were written.";
    void *packet=local_packet;
    size_t bytes=local_bytes;
    int changed=0,offer=0;
    uint32_t map=0;
    if(!layout(v) || !vet_native_map(v,&map) || map!=v->vet_disk_map)goto done;
    notify_parent(v,0);
    unsigned char id[32];
    if(!local_packet)unformat_transaction_id(v,id);
    const DollyUnformatFfsResult prepared=local_packet?DOLLY_UNFORMAT_FFS_READY:v->restart_preview?
        dolly_unformat_selective_review_restart(v->vet_disk_reader,id,
            (unsigned)v->vet_selected->partition+1u,&v->history_layout,reference,selected,paths,count,
            &check,&packet,&bytes,v->restart_final):
        dolly_unformat_selective_review_image(v->vet_disk_reader,id,
            (unsigned)v->vet_selected->partition+1u,&v->history_layout,reference,selected,paths,count,
            &check,&packet,&bytes);
    if(prepared!=DOLLY_UNFORMAT_FFS_READY || v->stop_now)goto done;
    DollyUnformatResumeIff env;
    DollyUnformatSelectiveJournal *exact=malloc(sizeof(*exact));
    const int matches=exact && dolly_unformat_resume_iff_decode(packet,bytes,&env) &&
        dolly_unformat_selective_journal_decode(env.payload,env.payload_size,exact) &&
        dolly_unformat_ffs_selective_same(reviewed,&exact->plan);
    free(exact);
    if(!matches || !vet_native_map(v,&map) || map!=v->vet_disk_map)goto done;
    close_unformat_scope(v);
    free_pick_rows(v);
    v->tree_visible=v->repair_available=v->vet_native_repair=0;
    v->result="Applying Unformat to the selected partition";
    if(!layout(v))goto done;
    const RestoreImageFile ref={.source=reference,.lock=lock,.size=reference?dolly_block_size(reference):0};
    why=run_native_resume(v,NULL,NULL,local_packet?NULL:&ref,packet,packet,bytes,&check,&changed,&offer);
done:;
    const int stopped=v->stop_now;
    if(stopped && !changed)why="Unformat stopped before any disk write.";
    v->stop_now=0;v->repair_phase=0;
    v->result=!why?"Unformat completed and verified":offer?"Unformat stopped; ABRT retained":
               changed?"Unformat not completed":"Unformat not started";
    if(why)add_line(v,DOLLY_VET_ISSUE,DOLLY_VET_NO_BLOCK,why);
    finish_diagnostic_view(v,why && !stopped?DOLLY_VET_ISSUE:DOLLY_VET_INFO);
    if(!(offer && stopped && show_native_unformat_stop(v,packet,bytes))) {
        if(v->w)vet_result_review(v->w,"Dolly - Unformat",v->result,
            offer && stopped?"Unformat stopped with ABRT intact. Not enough memory to save the restore file.":
            why,NULL);
    }
    if(!local_packet)free(packet);
}

/* Start a fresh scan, not a resumption of the previously chosen plan.
 * The view and exact-target Inhibit are released before displaying results. */
static void run_unformat_start_over(VetWindow *v) {
    if(dolly_amiga_operation_status(DOLLY_OPERATION_UNDELETE)) {
        dolly_amiga_operation_warn(DOLLY_OPERATION_UNDELETE);
        return;
    }
    close_unformat_scope(v);
    dolly_vet_undelete_tree_close(v->tree);v->tree=NULL;
    v->tree_visible=v->history_logged=v->tree_missing=v->reached_end=0;
    v->restart_preview=1;v->restart_final=v->restart_local=0;
    v->running=1;v->stop_now=0;v->polls=0;v->bytes=0;v->stage=DOLLY_VET_SOURCE;
    v->result="Checking the interrupted partition";v->paint.valid=0;
    const char *why="Could not open the preview window. No sectors were written.";
    DollyBlockSource *preview=NULL;
    DollyVetRootChecksumPlan *candidate=NULL;
    if(!layout(v))goto done;
    notify_parent(v,0);
    why=open_unformat_scope(v,v->vet_selected);
    if(why)goto done;
    DollyUnformatRestartView view={.raw=v->vet_disk_reader,.start=v->repair_layout.start,
        .dos_type=v->repair_layout.dos_type};
    why="The selected partition no longer has a readable ABRT marker. No sectors were written.";
    if(dolly_unformat_restart_open(&view,audit_device_no_close,&preview)!=DOLLY_BLOCK_OK)goto done;
    candidate=malloc((1u+DOLLY_VET_BITMAP_MAX_PAGES)*sizeof(*candidate));
    why="Not enough memory to inspect the interrupted filesystem. No sectors were written.";
    if(!candidate)goto done;
    const DollyUnformatRestartRoot root_state=dolly_unformat_restart_root(preview,&v->repair_layout,candidate);
    v->restart_final=root_state==DOLLY_RESTART_FINAL_ROOT;
    v->restart_local=root_state==DOLLY_RESTART_NO_OVERLAY;
    if(root_state) {
        why="This partition already contains changes from an interrupted Unformat. Use the approved restore file. No sectors were written.";
        if(!dolly_unformat_selective_type(v->repair_layout.dos_type))goto done;
        why="The interrupted root has an unreadable or inconsistent bitmap. No sectors were written.";
        if(!dolly_unformat_restart_empty_maps(preview,&v->repair_layout,candidate,&view.patch_count))
            goto done;
        view.patch=candidate;
        add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,
            "Previewing the empty root and bitmap in memory. A new selection must match the actual sector writes.");
    }
    add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,
        "Start over: read-only preview. ABRT remains on the partition.");
    run_history(v,preview);
    /* The existing history scanner needs a consistent allocation map.
     * Failure here is not evidence that old data is absent. */
    why=v->reached_end?NULL:
        "Cannot verify a consistent filesystem for this preview. The partition was not changed.";
done:;
    const int stopped=v->stop_now;
    dolly_block_close(preview);free(candidate);
    close_unformat_scope(v);
    if(why)v->result=stopped?"Start-over scan stopped":"Start-over scan incomplete";
    finish_diagnostic_view(v,why && !stopped?DOLLY_VET_ISSUE:DOLLY_VET_INFO);
    if(why && !stopped && !v->close_now)show_unformat_refusal(v,why);
}

static int native_reference_same_medium(void *ctx,const unsigned char id[32],uint64_t bytes) {
    NativeUnformatResume *r=ctx;
    return r->reference_journal && bytes==r->writer.capacity &&
           !memcmp(id,r->reference_journal->media_id,32u) && native_resume_idle(r);
}

static int native_reference_read_aligned(void *ctx,uint64_t off,void *data,size_t bytes) {
    NativeUnformatResume *r=ctx;
    if(!bytes || bytes>16384u || bytes%512u || off%512u ||
       off>r->writer.capacity || bytes>r->writer.capacity-off)return 0;
    const DollyBlockReadResult got=dolly_surface_read(&r->scan,off,data,bytes);
    return got.status==DOLLY_BLOCK_OK && got.bytes_read==bytes;
}

static int native_reference_approve(void *ctx,DollyUnformatReferenceDurability action,
                               const void *packet,size_t bytes) {
    const NativeUnformatResume *r=ctx;
    return action==(r->applying?DOLLY_UNFORMAT_REFERENCE_AUTHORIZE_VOLATILE:
                                DOLLY_UNFORMAT_REFERENCE_AUTHENTICATE_STORED) &&
           r->approved && bytes==r->packet_bytes && !memcmp(r->approved,packet,bytes);
}

#ifdef DOLLY_QA_GUI_UNFORMAT
static int native_reference_fixture_proof(const DollyUnformatReferenceJournal *j) {
    static const unsigned char expected[2][2][33]={
        {"\xc9\x5a\xe6\x8b\xf8\x28\xd6\xa9\x4a\x9b\x33\x4b\xea\xc4\xd6\x64\x1b\x5a\xed\x09\x7a\xbc\x59\xbc\x0e\xb6\xaf\x78\xac\xb4\x54\x83",
         "\x05\x71\x75\x42\x74\x3a\x8f\x3b\x1d\x76\x0f\x4f\x27\xa5\xa0\xa6\xef\x1d\xf9\x7d\x15\xbc\xf8\x60\xbd\x03\xb6\x5b\x1a\xb1\x48\xd5"},
        {"\x0b\xd8\xeb\x8a\x15\x00\x93\xb7\x37\x18\x05\xa7\x6f\xe3\x66\x34\x5c\x3c\xde\x13\x38\xbd\xa0\x44\x67\x0c\xd7\xfe\x4b\x23\x48\x5f",
         "\x5a\x77\x85\x9a\xea\xf9\xdd\xc0\xf4\x83\xc2\x67\x37\xe0\xd4\x6c\x26\x6c\x62\xef\x82\x55\xc8\x19\xfb\x1c\xc3\x09\xc3\xcb\x63\x1a"},
    };
    if(j->layout.dos_type==UINT32_C(0x50465303)) {
        static const unsigned sectors[]={514,515,516,530,532,534,536,538,554};
        DollySha256 sha;
        unsigned char digest[32],sector[512];
        if(j->disk_bytes!=8650752u || j->partition!=1u ||
           j->count!=sizeof(sectors)/sizeof(sectors[0]) ||
           j->layout.start!=262144u || j->layout.length!=8388608u ||
           memcmp(j->reference_sha256,"\x78\x5c\xa4\xcb\x8c\x98\x0f\xb6\x84\xe3\x23\x3c\x9b\x3d\xe7\x9d\x31\x13\xa2\x0a\x6a\x5a\xc3\xf9\x1b\x0e\x7a\x89\x6d\x02\xa0\xb0",32u))return 0;
        /* The native PFS handler refreshes the EX timestamp on this fixture.
           Normalize it only for this QA allowlist, not for the receipt or transaction. */
        dolly_sha256_init(&sha);
        for(unsigned k=0;k<j->count;k++) {
            unsigned i=0;
            while(i<j->count && j->patches[i].offset!=(uint64_t)sectors[k]*512u)i++;
            if(i==j->count)return 0;
            memcpy(sector,j->patches[i].before,sizeof(sector));
            if(sectors[k]==538u)memset(sector+25u,0,3u);
            dolly_sha256_update(&sha,sector,sizeof(sector));
        }
        dolly_sha256_final(&sha,digest);
        return !memcmp(digest,"\x9c\xe8\xa9\x10\x6f\x43\x73\xf5\xb0\x06\x10\xb5\xb5\xf7\xaa\x29\xfd\x9a\x6e\x70\x94\xbb\xd0\xad\x4e\xdd\x5f\x38\xc4\xc7\x8e\xbd",32u);
    }
    const unsigned k=j->layout.dos_type==UINT32_C(0x53465302);
    return j->disk_bytes==8388608u && j->partition==1u && j->count==9u &&
           j->layout.start==262144u && j->layout.length==8126464u &&
           !memcmp(j->original_sha256,expected[k][0],32u) &&
           !memcmp(j->reference_sha256,expected[k][1],32u);
}

#endif

static int native_reference_bound(const DollyUnformatReferenceJournal *j,const DollyEndpoint *ep,
                                  int local) {
#ifdef DOLLY_QA_GUI_UNFORMAT
    if(local && native_local_engine(ep->selected_rdb_dos_type)==DOLLY_UNFORMAT_RESUME_SFS_LOCAL) {
        static const unsigned char expected[][33]={
            "\xc9\x5a\xe6\x8b\xf8\x28\xd6\xa9\x4a\x9b\x33\x4b\xea\xc4\xd6\x64"
            "\x1b\x5a\xed\x09\x7a\xbc\x59\xbc\x0e\xb6\xaf\x78\xac\xb4\x54\x83",
            "\x0b\xd8\xeb\x8a\x15\x00\x93\xb7\x37\x18\x05\xa7\x6f\xe3\x66\x34"
            "\x5c\x3c\xde\x13\x38\xbd\xa0\x44\x67\x0c\xd7\xfe\x4b\x23\x48\x5f"};
        /* Exact disposable SFS/0 and SFS/2 mixed empty-file fixtures. */
        static const unsigned char mixed[][33]={
            "\x9e\x03\x0b\x16\x3e\xf0\xb8\x8f\xe0\xe2\xca\x78\xd6\xd6\xdf\x69"
            "\x1d\xcd\xcf\xd0\x64\x07\xbc\x2b\x37\x4c\x73\x9a\xd4\x67\x71\xcc",
            "\x04\xaf\xda\xb2\xb1\x38\x56\xe8\x67\x35\x62\xaa\xbe\xf0\x44\x69"
            "\xa9\x08\x25\xb6\x5d\xc8\x3a\x62\xf9\xc5\xba\x6c\xdb\x90\x3e\xf2"};
        /* Allow the deterministic Stop checkpoint for the same two
         * disposable fixtures and exactly their qualified selections. */
        static const unsigned char selected[][33]={
            "\xa6\xf5\xb7\xeb\x8b\x04\x98\xc1\xe5\x3a\x4a\xc7\x03\x71\x16\xf9"
            "\x1e\x71\xc9\x1a\xdb\x9d\x87\x52\xd6\xc8\xf6\x6f\x76\x3e\xbd\xc9",
            "\xdb\x53\x59\xac\x28\x76\x5c\xc5\xd1\x5a\x0b\xa3\xde\x77\x1b\xe7"
            "\x35\xc1\xaa\x8e\x20\xfb\x96\x8e\xbc\x47\xb7\x68\x25\x30\xf4\x7c"};
        const unsigned k=(ep->selected_rdb_dos_type&255u)!=0u;
        if(j->disk_bytes!=8388608u) return 0;
        if(j->count==DOLLY_SFS_LOCAL_PROJECTION_SECTORS) {
            if(memcmp(j->original_sha256,expected[k],32u) &&
               memcmp(j->original_sha256,mixed[k],32u)) return 0;
        } else if(j->count!=9u || j->partition!=1u ||
                  j->layout.start!=262144u || j->layout.length!=8126464u ||
                  memcmp(j->original_sha256,mixed[k],32u) ||
                  memcmp(j->reference_sha256,selected[k],32u)) return 0;
    } else if(local) {
        static const unsigned char expected[]=
            "\x80\x59\x8f\x8a\xf6\xbe\x39\x38\xb0\xb2\xc4\xa7\x4e\x3c\xe7\x9b"
            "\xf1\x46\x75\x77\x50\x25\x3c\x29\xca\x01\x95\x66\x0a\xfe\x95\xec";
        /* Exact disposable three-file PFS fixture, its whole-tree preview,
         * and the approved selection retaining only Ref/KeepBin. */
        static const unsigned char multi[33]=
            "\x61\x5b\x32\x38\xc6\x84\x96\x6f\x20\x65\x5b\x06\xc7\x9a\xa6\x9b"
            "\x51\x8f\x4b\xc5\xa0\x87\xc8\x61\x90\xad\x6d\x23\xe1\xbf\x49\x68";
        static const unsigned char whole[33]=
            "\xd5\xae\x27\x7b\x47\x15\xe8\xf0\xa8\x0c\x93\xfe\xbd\x47\x81\xd2"
            "\xe4\x66\x99\xac\x4a\xc2\x1e\x52\xeb\xd5\x7b\x54\xf1\x4d\x45\x19";
        static const unsigned char selected[33]=
            "\x78\x5b\xb7\x36\x8c\x39\x8c\x9b\x4f\x6e\xeb\xa4\x95\x8d\x4d\x39"
            "\xbb\xf7\xb5\x5d\xeb\x0e\xe2\x18\x8d\x3c\x9d\x91\xe9\xd8\x29\xce";
        if(j->disk_bytes!=8650752u || j->partition!=1u ||
           j->layout.start!=262144u || j->layout.length!=8388608u)return 0;
        if(!memcmp(j->original_sha256,multi,32u)) {
            if(!((j->count==2u && !memcmp(j->reference_sha256,whole,32u)) ||
                 (j->count==5u && !memcmp(j->reference_sha256,selected,32u))))return 0;
        } else if(j->count!=2u || memcmp(j->original_sha256,expected,32u))return 0;
    } else if(!native_reference_fixture_proof(j))return 0;
#else
    (void)local;
#endif
    return j->partition==(unsigned)ep->partition+1u &&
           j->layout.start==ep->partition_start_bytes && j->layout.length==ep->partition_length_bytes &&
           j->layout.block_bytes==512u && j->layout.dos_type==ep->selected_rdb_dos_type;
}

typedef struct UnformatReviewRows {
    VetPartitionRow *items;
    unsigned count,capacity;
    unsigned char no_memory;
} UnformatReviewRows;

static VetPartitionRow *append_review_row(UnformatReviewRows *rows) {
    if(rows->count>=LOG_LINES)return NULL;
    if(rows->capacity==rows->count) {
        const unsigned doubled=rows->capacity?2u*rows->capacity:8u;
        const unsigned capacity=doubled<LOG_LINES?doubled:LOG_LINES;
        VetPartitionRow *next=realloc(rows->items,capacity*sizeof(*next));
        if(!next){rows->no_memory=1;return NULL;}
        rows->items=next;
        rows->capacity=capacity;
    }
    VetPartitionRow *row=&rows->items[rows->count++];
    memset(row,0,sizeof(*row));
    return row;
}

/* Wrap against the actual review ListView width with space for its
 * borders and scrollbar. Preserve every character, including long names. */
static int unformat_review_row(UnformatReviewRows *rows,struct RastPort *rp,
                               LONG pixels,const char *line) {
    while(*line) {
        size_t n=strlen(line);
        if(n>=sizeof(rows->items[0].text))n=sizeof(rows->items[0].text)-1u;
        while(n && TextLength(rp,(STRPTR)line,(ULONG)n)>pixels)--n;
        VetPartitionRow *row=n?append_review_row(rows):NULL;
        if(!row)return 0;
        memcpy(row->text,line,n);
        row->text[n]=0;
        line+=n;
    }
    return 1;
}
static int sfs_review_proposal(VetWindow *v,const DollyUnformatSfsReview *review,int selective) {
    if(!review || !review->count || review->count>DOLLY_UNFORMAT_SFS_MAX_FILE_LINKS)return -2;
    UnformatReviewRows rows={0};
    struct Screen *screen=v->parent->WScreen;
    struct RastPort rp=screen->RastPort;
    SetFont(&rp,dolly_amiga_font(0));
    const LONG width=screen->Width-24L<520?screen->Width-24L:520;
    const LONG pixels=width-screen->WBorLeft-screen->WBorRight-20L-VET_LIST_RAIL_WIDTH-12L;
    char line[sizeof(review->names)+64u];
    int result=-2;
    if(pixels<1 || !unformat_review_row(&rows,&rp,pixels,"Partial reconstruction only.") ||
       !unformat_review_row(&rows,&rp,pixels,selective?
           "Only the files below will be restored.":"Unverified entries will not be restored.") ||
       !unformat_review_row(&rows,&rp,pixels,"Later writes may overwrite data still recoverable now."))
        goto done;
    snprintf(line,sizeof(line),"Drawer: %s (%u files)",review->directory,review->count);
    if(!unformat_review_row(&rows,&rp,pixels,line))goto done;
    for(unsigned i=0;i<review->count;++i) {
        const unsigned off=review->files[i].name_offset;
        if(off>=sizeof(review->names) ||
           !memchr(review->names+off,0,sizeof(review->names)-off))goto done;
        char bytes[21];
        dolly_surface_log_decimal(bytes,review->files[i].logical_bytes);
        snprintf(line,sizeof(line),"%s  (%s bytes)",review->names+off,bytes);
        if(!unformat_review_row(&rows,&rp,pixels,line))goto done;
    }
    result=pick_vet_rows_alt(v,rows.items,rows.count,"SFS Unformat - Review files","Continue",0,1,
                            !selective && review->count>=2u?"Choose files...":NULL,0,NULL);
done:
    free(rows.items);
    return result;
}

static int pfs_review_proposal(VetWindow *v,const DollyPfsUnformatReview *review,
                               const DollyPfsUnformatOmission *excluded,unsigned excluded_count) {
    if(!review || review->count>DOLLY_PFS_UNFORMAT_PREVIEW_MAX ||
       !(review->count || review->omitted))return -2;
    UnformatReviewRows rows={0};
    struct Screen *screen=v->parent->WScreen;
    struct RastPort rp=screen->RastPort;
    SetFont(&rp,dolly_amiga_font(0));
    const LONG width=screen->Width-24L<520?screen->Width-24L:520;
    const LONG pixels=width-screen->WBorLeft-screen->WBorRight-20L-VET_LIST_RAIL_WIDTH-12L;
    unsigned shown=0;
    int result=-2;
    char line[sizeof(review->rows[0].path)+40u];
    if(pixels<1 || !unformat_review_row(&rows,&rp,pixels,excluded_count?
            "The verified tree will be restored without the files below:":
            "The whole verified tree will be restored."))goto done;
    for(unsigned i=0;i<excluded_count;++i)
        if(!unformat_review_row(&rows,&rp,pixels,excluded[i].path))goto done;
    if(!unformat_review_row(&rows,&rp,pixels,"This preview does not verify the old contents of file data."))
        goto done;
    unsigned files=0,links=0;
    for(;shown<review->count;++shown) {
        char bytes[21];
        const char *suffix=NULL;
        switch(review->rows[shown].kind) {
            case DOLLY_PFS_UNFORMAT_DRAWER: suffix=" (drawer)";break;
            case DOLLY_PFS_UNFORMAT_FILE_LINK: suffix=" (file link)";++links;break;
            case DOLLY_PFS_UNFORMAT_DRAWER_LINK: suffix=" (drawer link)";++links;break;
            case DOLLY_PFS_UNFORMAT_FILE: ++files;break;
        }
        if(suffix)snprintf(line,sizeof(line),"%s%s",review->rows[shown].path,suffix);
        else {
            dolly_surface_log_decimal(bytes,review->rows[shown].bytes);
            snprintf(line,sizeof(line),"%s (%s bytes)",review->rows[shown].path,bytes);
        }
        const unsigned before=rows.count;
        if(!unformat_review_row(&rows,&rp,pixels,line) || rows.count>LOG_LINES-12u) {
            /* The normal row cap may be reported, but a failed allocation
             * cannot silently expand what a user approves. */
            if(rows.no_memory)goto done;
            rows.count=before;
            break;
        }
    }
    const unsigned omitted=review->omitted+review->count-shown;
    if(omitted) {
        snprintf(line,sizeof(line),"%u additional entries are not shown in this preview.",omitted);
        if(!unformat_review_row(&rows,&rp,pixels,line))goto done;
    }
    result=pick_vet_rows_alt(v,rows.items,rows.count,"PFS Unformat - Review files","Continue",0,1,
                            !excluded_count && !omitted && !links && files>=2u?"Choose files...":NULL,0,NULL);
done:
    free(rows.items);
    return result;
}

/* Use Undelete's resize and double-click handling. Return only reviewed
 * row positions; display captions never grant write authority. */
static int choose_rebuild_files(VetWindow *v,const char *title,const RebuildChoice *choices,
                                unsigned count,unsigned char *selected) {
    VetWindow *pick=calloc(1,sizeof(*pick));
    if(!pick)return -2;
    pick->parent=v->parent;
    pick->mode=VET_UNFORMAT;
    pick->path=v->path;
    pick->rebuild_choices=choices;
    pick->rebuild_title=title;
    pick->files=calloc(count,sizeof(*pick->files));
    int result=-2;
    if(!pick->files || count<2u)goto done;
    for(unsigned i=0;i<count;++i) {
        VetPickRow *r=&pick->files[pick->file_count++];
        r->label=malloc(strlen(choices[i].path)+1u);
        if(!r->label)goto done;
        strcpy(r->label,choices[i].path);
        r->node.ln_Name=r->label;
        r->choice_index=i;
    }
    build_pick_lists(pick);
    if(!setup(pick,v->parent->WScreen))goto done;
    draw(pick,1);
    while(pick->w && !pick->close_now && !pick->rebuild_picked && !v->stop_now && !v->close_now && v->w) {
        dolly_amiga_frame_wait(view_signals(pick)|view_signals(v));
        pump(v);
        if(v->stop_now || v->close_now || !v->w)break;
        pump(pick);
        draw(v,0);
        draw(pick,0);
    }
    result=-1;
    if(pick->rebuild_picked && pick->selected && !pick->close_now && !v->stop_now && !v->close_now && v->w) {
        for(unsigned i=0;i<count;++i)selected[i]=(unsigned char)pick->files[i].picked;
        result=0;
    }
done:
    close_view(pick);
    free_pick_rows(pick);
    reset_log(pick);
    free(pick);
    return result;
}

static int pfs_pick_omission(VetWindow *v,const DollyPfsUnformatReview *review,
                             DollyPfsUnformatOmission *omitted,unsigned *count) {
    RebuildChoice items[DOLLY_PFS_UNFORMAT_PREVIEW_MAX];
    unsigned char picked[DOLLY_PFS_UNFORMAT_PREVIEW_MAX];
    unsigned n=0;
    *count=0;
    for(unsigned i=0;i<review->count;++i)
        if(review->rows[i].kind==DOLLY_PFS_UNFORMAT_FILE)
            items[n++]=(RebuildChoice){review->rows[i].path,review->rows[i].bytes,i};
    const int result=choose_rebuild_files(v,"PFS Unformat - Select files",items,n,picked);
    if(result==0)
        for(unsigned i=0;i<n;++i)
            if(!picked[i]) {
                const unsigned k=items[i].source_row;
                omitted[(*count)++]=(DollyPfsUnformatOmission){review->rows[k].node,review->rows[k].path};
            }
    return result;
}

static int sfs_pick_selection(VetWindow *v,const DollyUnformatSfsReview *review,
                              DollyUnformatSfsSelection *selected,unsigned *count) {
    RebuildChoice items[DOLLY_UNFORMAT_SFS_MAX_FILE_LINKS];
    unsigned char picked[DOLLY_UNFORMAT_SFS_MAX_FILE_LINKS];
    *count=0;
    if(review->count>DOLLY_UNFORMAT_SFS_MAX_FILE_LINKS)return -2;
    for(unsigned i=0;i<review->count;++i) {
        const unsigned off=review->files[i].name_offset;
        if(off>=sizeof(review->names) || !memchr(review->names+off,0,sizeof(review->names)-off))
            return -2;
        items[i]=(RebuildChoice){review->names+off,review->files[i].logical_bytes,i};
    }
    const int result=choose_rebuild_files(v,"SFS Unformat - Select files",items,review->count,picked);
    if(result==0)
        for(unsigned i=0;i<review->count;++i)
            if(picked[i])selected[(*count)++]=(DollyUnformatSfsSelection){review->files[i].object,items[i].path};
    return result;
}

static int native_local_matches(DollyUnformatResumeEngine wanted,DollyUnformatResumeEngine received) {
    return wanted==received ||
           (wanted==DOLLY_UNFORMAT_RESUME_PFS_LOCAL && received==DOLLY_UNFORMAT_RESUME_PFS_OMIT) ||
           (wanted==DOLLY_UNFORMAT_RESUME_SFS_LOCAL && received==DOLLY_UNFORMAT_RESUME_SFS_SELECT);
}

static const char *run_native_reference(VetWindow *v,const RestoreImageFile *iff,
    const RestoreImageFile *approved,const RestoreImageFile *ref,const void *resume_packet,
    const void *trusted,size_t bytes,const DollyVetHooks *hooks,int *changed,int *cancelled,int restart) {
    const int apply=resume_packet==NULL;
    const DollyEndpoint *ep=v->vet_selected;
    const int pfs=ep && ep->selected_rdb_dos_type==UINT32_C(0x50465303);
    const int local=ref==NULL;
    DollyUnformatResumeEngine engine=local && ep?native_local_engine(ep->selected_rdb_dos_type):
                                                  DOLLY_UNFORMAT_RESUME_DUR1;
    const int partial=engine==DOLLY_UNFORMAT_RESUME_SFS_LOCAL;
    DollyWarnings warnings={0};
    NativeUnformatResume *r=calloc(1,sizeof(*r));
    DollyUnformatReferenceJournal *j=malloc(sizeof(*j));
    void *packet=NULL;
    unsigned char *accepted=NULL;
    DollyUnformatResumeIff env;
    int offer=0;
    DollyUnformatSfsReview *review=NULL,*sfs_retained=NULL;
    DollyPfsUnformatReview *pfs_review=NULL,*retained=NULL;
    *changed=0;
    const char *why="Not enough memory to prepare Unformat.";
    if(!r || !j)goto done;
    why=local?"Select an eligible SFS or PFS/3 RDB partition.":
              "Select an eligible RDB partition and a whole-disk pre-format HDF.";
    if(!dolly_amiga_unformat_reference_selected(ep) || (restart && (!apply || !local)) ||
       (local?engine==DOLLY_UNFORMAT_RESUME_DUR1:(!ref->size || ref->size>INT32_MAX)))goto done;
    why="The restore file does not describe the selected partition.";
    if(!apply && (!dolly_unformat_resume_iff_decode(resume_packet,bytes,&env) ||
       !native_local_matches(engine,env.engine) ||
       env.start!=ep->partition_start_bytes || env.length!=ep->partition_length_bytes || (env.original_dos_type!=ep->selected_rdb_dos_type &&
        !(pfs && env.original_dos_type==UINT32_C(0x50465301))) ||
       !dolly_unformat_reference_iff_journal(resume_packet,bytes,j) ||
       !native_reference_bound(j,ep,local)))goto done;
    if(!apply)engine=env.engine;
    why="Cannot open the selected partition for verified I/O.";
    if(!dolly_surface_open_partition_io(&r->scan,ep,v->w,&warnings,&r->writer)) {
        if(r->scan.failure)why=r->scan.failure;
        goto done;
    }
    why=local?"The selected partition no longer matches.":
              "The reference must cover the whole disk and the selected partition must still match.";
    if((ref && r->writer.capacity!=ref->size) || r->writer.start!=ep->partition_start_bytes ||
       r->writer.length!=ep->partition_length_bytes)goto done;
    if(!dolly_warnings_review(v->w,&warnings)) {*cancelled=1;goto done;}
    why="Cannot identify a single filesystem handler for the selected partition.";
    if(!dolly_amiga_mounted_extents(&r->scan.device,r->writer.start,r->writer.length,1,&r->mounts))
        goto done;
    if(local && r->scan.is_rdb_partition && r->scan.rdb_dos_type==ep->selected_rdb_dos_type &&
       !r->scan.rdb_automount && !r->mounts.count) {
        /* Do not start a handler just to inhibit it: mounting can reuse
         * the very blocks we need. The validated PART explicitly opts out and
         * DOS has no existing registration (including inactive entries).
         * Every I/O checkpoint still rejects a new/ambiguous registration. */
        r->unregistered=1;
    } else {
        if(r->mounts.count!=1)goto done;
        r->mount=r->mounts.entries[0];
        if(!r->mount.handler || !r->mount.entry || r->mount.start!=r->writer.start ||
           r->mount.length!=r->writer.length || r->mount.block_bytes!=512u ||
           r->mount.dos_type!=ep->selected_rdb_dos_type)goto done;
        why=DOLLY_TEXT(VET2_KEEP_RESTORE_SEPARATE);
        if((iff && dolly_amiga_lock_uses_mount(iff->lock,&r->mount)) ||
           (approved && dolly_amiga_lock_uses_mount(approved->lock,&r->mount)) ||
           (ref && dolly_amiga_lock_uses_mount(ref->lock,&r->mount)))goto done;
    }
    why="Unformat cancelled before writing.";
    if(v->stop_now || v->close_now) {*cancelled=1;goto done;}
    if(!r->unregistered) {
        why="Inhibit failed for the selected partition.";
        if(!(r->inhibited=dolly_amiga_inhibit_mount(&r->mount,1)))goto done;
        why="The selected volume did not go offline after Inhibit.";
        if(r->mount.volume[0] &&
           dolly_amiga_wait_mount_hidden(&r->scan.device,&r->mount,101,&r->mounts)!=DOLLY_MOUNT_HIDDEN)
            goto done;
    }
    why="The selected partition is no longer offline.";
    if(!native_resume_idle(r))goto done;

    v->vet_device=r->scan.device;
    r->reference_journal=j;r->applying=apply;
    const DollyUnformatReferenceOffline io={
        {r,native_resume_idle,native_resume_flush,native_resume_read,native_resume_write},
        native_reference_same_medium,native_reference_read_aligned};
    if(apply) {
        unsigned char id[32];
        struct DateStamp stamp={0};DateStamp(&stamp);
        DollySha256 sha;dolly_sha256_init(&sha);
        dolly_sha256_update(&sha,&stamp,sizeof(stamp));
        dolly_sha256_update(&sha,v->path,strlen(v->path)+1u);
        dolly_sha256_final(&sha,id);
        why=restart?"Cannot verify the signature and intact post-format metadata.\n"
                    "Use the approved restore file. No sectors were written.":
                  local?"The surviving metadata does not establish a safe reconstruction. No sectors were written.":
                  "The Quick Format state or trusted reference could not be verified.";
        const unsigned partition=(unsigned)ep->partition+1u;
        if(partial) {
            review=malloc(sizeof(*review));
            if(!review){why="Not enough memory for the SFS review.";goto done;}
            const DollyUnformatReferenceResult plan=restart?
                dolly_unformat_local_restart_prepare(&io,r->writer.capacity,id,partition,hooks,j,
                    &packet,&bytes,review,NULL,NULL):
                dolly_unformat_sfs_local_prepare(&io,r->writer.capacity,id,partition,hooks,j,
                    &packet,&bytes,review);
            if(plan!=DOLLY_UNFORMAT_REFERENCE_READY)goto done;
        } else if(local) {
            pfs_review=malloc(sizeof(*pfs_review));
            if(!pfs_review){why="Not enough memory for the PFS review.";goto done;}
            const DollyUnformatReferenceResult plan=restart?
                dolly_unformat_local_restart_prepare(&io,r->writer.capacity,id,partition,hooks,j,
                    &packet,&bytes,NULL,pfs_review,NULL):
                dolly_unformat_pfs_local_prepare_review(&io,r->writer.capacity,id,partition,hooks,j,
                    &packet,&bytes,pfs_review);
            if(plan!=DOLLY_UNFORMAT_REFERENCE_READY)goto done;
        } else if(dolly_unformat_reference_prepare(&io,r->writer.capacity,id,partition,
                   ref->source,hooks,j)!=DOLLY_UNFORMAT_REFERENCE_READY ||
                  !dolly_unformat_reference_build_iff(j,ref->source,&packet,&bytes))goto done;
        if(!native_reference_bound(j,ep,local))goto done;
        if(local) {
            int decision=partial?sfs_review_proposal(v,review,0):pfs_review_proposal(v,pfs_review,NULL,0);
            if(partial && decision==-3) {
                DollyUnformatSfsSelection wanted[DOLLY_UNFORMAT_SFS_MAX_FILE_LINKS];
                unsigned count=0;
                decision=sfs_pick_selection(v,review,wanted,&count);
                if(decision==0 && count<review->count) {
                    unsigned char original[32];
                    memcpy(original,j->original_sha256,sizeof(original));
                    why="Not enough memory to review the retained SFS files.";
                    if(!(sfs_retained=malloc(sizeof(*sfs_retained))))goto done;
                    free(packet);packet=NULL;bytes=0;
                    why="Cannot safely rebuild the selected SFS files. No sectors were written.";
                    const DollyUnformatLocalRestartChoice choice={.keep=wanted,.count=count};
                    const DollyUnformatReferenceResult plan=restart?
                        dolly_unformat_local_restart_prepare(&io,r->writer.capacity,id,partition,
                            hooks,j,&packet,&bytes,sfs_retained,NULL,&choice):
                        dolly_unformat_sfs_select_prepare(&io,r->writer.capacity,id,partition,wanted,count,
                            hooks,j,&packet,&bytes,sfs_retained);
                    if(plan!=DOLLY_UNFORMAT_REFERENCE_READY ||
                       memcmp(original,j->original_sha256,sizeof(original)) ||
                       !native_reference_bound(j,ep,local))goto done;
                    engine=DOLLY_UNFORMAT_RESUME_SFS_SELECT;
                    decision=sfs_review_proposal(v,sfs_retained,1);
                }
            }
            if(!partial && decision==-3) {
                DollyPfsUnformatOmission excluded[DOLLY_PFS_UNFORMAT_PREVIEW_MAX];
                unsigned count=0;
                decision=pfs_pick_omission(v,pfs_review,excluded,&count);
                if(decision==0 && count) {
                    unsigned char original[32];
                    memcpy(original,j->original_sha256,sizeof(original));
                    why="Not enough memory to review the retained PFS files.";
                    if(!(retained=malloc(sizeof(*retained))))goto done;
                    free(packet);packet=NULL;bytes=0;
                    why="Cannot safely omit these files. No sectors were written.";
                    const DollyUnformatLocalRestartChoice choice={.omit=excluded,.count=count};
                    const DollyUnformatReferenceResult plan=restart?
                        dolly_unformat_local_restart_prepare(&io,r->writer.capacity,id,partition,
                            hooks,j,&packet,&bytes,NULL,retained,&choice):
                        dolly_unformat_pfs_omit_many_prepare(&io,r->writer.capacity,id,partition,excluded,count,
                            hooks,j,&packet,&bytes,retained);
                    if(plan!=DOLLY_UNFORMAT_REFERENCE_READY ||
                       memcmp(original,j->original_sha256,sizeof(original)) ||
                       !native_reference_bound(j,ep,local))goto done;
                    engine=DOLLY_UNFORMAT_RESUME_PFS_OMIT;
                    decision=pfs_review_proposal(v,retained,excluded,count);
                }
            }
            if(decision!=0) {
                *cancelled=decision==-1;
                why=*cancelled?"Unformat cancelled before writing.":"Cannot display the reconstruction proposal. No sectors were written.";
                goto done;
            }
        }
        why="Not enough memory to retain the approved proposal.";
        if(!(accepted=malloc(bytes)))goto done;
        memcpy(accepted,packet,bytes);
        char message[320];
        snprintf(message,sizeof(message),
            "Rebuild %s %s filesystem on this partition?\n%.100s\n"
            "%u metadata sectors %s.\n"
            "Only the selected partition will be written.",partial?"part of the":engine==DOLLY_UNFORMAT_RESUME_PFS_OMIT?"the selected":"the complete",pfs?"PFS":"SFS",ep->path,j->count,
            local?"will be rebuilt from surviving metadata":"match the pre-format reference");
        why="Unformat cancelled before writing.";
        if(v->stop_now || v->close_now || !v->w ||
           dolly_amiga_easy_request(v->w,pfs?"Warning - Apply PFS Unformat":"Warning - Apply SFS Unformat",message,
                                    DOLLY_TEXT(VET3_APPLY_IN_PLACE),DOLLY_TEXT(VET_CANCEL),NULL)!=1) {
            *cancelled=1;goto done;
        }
#ifdef DOLLY_QA_GUI_UNFORMAT
        BPTR pause=Lock("QAAPP:stop-after-writes",ACCESS_READ);
        if(pause) {UnLock(pause);r->qa_stop_window=v;}
#endif
    } else {
        why="Unformat Resume cancelled before writing.";
        if(v->stop_now || v->close_now || !v->w ||
           dolly_amiga_easy_request(v->w,pfs?"Warning - Resume PFS Unformat":"Warning - Resume SFS Unformat",
               partial?"Resume the approved partial SFS reconstruction?\n"
                       "Unverified entries will not be restored.":
               local?"Resume on the selected partition?\n"
                     "Dolly will recheck its surviving metadata and exact interrupted state before writing.":
                     "Resume on the selected partition?\n"
                     "Dolly will recheck the reference and the exact interrupted state before writing.",
               DOLLY_TEXT(VET3_RESUME_PART),DOLLY_TEXT(VET_CANCEL),NULL)!=1) {*cancelled=1;goto done;}
    }
    r->approved=apply?accepted:trusted;
    r->packet_bytes=bytes;
    v->result=apply?DOLLY_TEXT(VET_UNFORMAT_APPLYING):DOLLY_TEXT(VET_UNFORMAT_RESUMING);
    const DollyVetSectorResult result=local?
        (engine==DOLLY_UNFORMAT_RESUME_SFS_SELECT?dolly_unformat_sfs_select_execute:
         partial?dolly_unformat_sfs_local_execute:engine==DOLLY_UNFORMAT_RESUME_PFS_OMIT?
                 dolly_unformat_pfs_omit_execute:dolly_unformat_pfs_local_execute)(&io,r->writer.capacity,j->media_id,
            apply?packet:resume_packet,bytes,restart?DOLLY_UNFORMAT_REFERENCE_START_OVER:
                apply?DOLLY_UNFORMAT_REFERENCE_APPLY:DOLLY_UNFORMAT_REFERENCE_RESUME,
            native_reference_approve,r,hooks,apply?&offer:NULL):
        apply?dolly_unformat_reference_apply_volatile(&io,r->writer.capacity,j->media_id,
            ref->source,packet,bytes,native_reference_approve,r,hooks,&offer):
        dolly_unformat_reference_execute_guarded(&io,r->writer.capacity,j->media_id,
            ref->source,resume_packet,bytes,DOLLY_UNFORMAT_REFERENCE_RESUME,native_reference_approve,r,hooks,NULL);
    *changed=result!=DOLLY_VET_SECTOR_REFUSED;
    why=result==DOLLY_VET_SECTOR_VERIFIED?NULL:result==DOLLY_VET_SECTOR_REFUSED?
        "Unformat failed the final recheck. No sectors were written.":
        offer?"Unformat stopped; ABRT retained.":
        "Unformat did not finish. Do not mount the partition.";
done:
    if(r) {
        dolly_surface_close(&r->scan);
        dolly_surface_log_clear(&r->scan.log);
        if(r->inhibited) {
            struct Process *self=(struct Process *)FindTask(NULL);
            APTR previous=self->pr_WindowPtr;
            self->pr_WindowPtr=(APTR)-1;
            const int released=dolly_amiga_inhibit_mount(&r->mount,0);
            self->pr_WindowPtr=previous;
            if(!released)why=*changed?
                "Could not release Inhibit. The selected partition may have been changed.":
                "Could not release Inhibit. No sectors were written.";
        }
    }
    dolly_warnings_clear(&warnings);
    if(offer && v->stop_now && show_native_unformat_stop(v,packet,bytes))*cancelled=1;
    free(sfs_retained);free(retained);free(pfs_review);free(review);free(accepted);free(packet);free(j);free(r);
    return why;
}

static void run_native_reference_apply(VetWindow *v,int restart) {
    v->repair_requested=0;
    if(!v->w)return;
    const DollyUnformatResumeEngine engine=native_local_engine(v->vet_selected->selected_rdb_dos_type);
    const int sfs=engine==DOLLY_UNFORMAT_RESUME_SFS_LOCAL;
    const LONG mode=restart?1:dolly_amiga_easy_request(v->w,sfs?"SFS Unformat":"PFS Unformat",
        sfs?"Scan for a partial reconstruction from surviving SFS metadata?\n"
            "No pre-format image is needed for this scan.":
            "Scan the selected partition for surviving PFS metadata?\n"
            "No pre-format image is needed for this scan.",
        DOLLY_TEXT(VET3_SCAN_PART),AslBase?"Use reference...":DOLLY_TEXT(VET_CANCEL),AslBase?DOLLY_TEXT(VET_CANCEL):NULL);
    if(mode!=1 && !(AslBase && mode==2))return;
    const int local=mode==1;
    RestoreImageFile ref={0};
    int cancelled=0,changed=0;
    if(!local && !restore_image_pick(&ref,v->w,"Select the trusted pre-format whole-disk HDF",
                           "before.hdf",&cancelled))return;
    v->running=1;v->repair_phase=1;v->stop_now=0;v->bytes=0;v->polls=0;
    v->stage=DOLLY_VET_SOURCE;v->result=restart?"Checking the ABRT-marked partition":DOLLY_TEXT(VET_VERIFY_PARTITION);v->paint.valid=0;
    const DollyVetHooks hooks={v,tick,NULL};
    const char *why="Could not open the Unformat progress view.";
    if(layout(v)) {
        notify_parent(v,0);
        why=run_native_reference(v,NULL,NULL,local?NULL:&ref,NULL,NULL,0,&hooks,&changed,&cancelled,restart);
    }
    restore_image_close(&ref);
    if(!why || changed)v->repair_available=0;
    v->repair_phase=0;
    v->result=why?why:local && sfs?"Partial SFS reconstruction completed and verified.":"Unformat completed and verified.";
    add_line(v,why?DOLLY_VET_ISSUE:DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,v->result);
    finish_diagnostic_view(v,why && !cancelled?DOLLY_VET_ISSUE:DOLLY_VET_INFO);
    if(v->w && !cancelled)vet_result_review(v->w,sfs?"Dolly - SFS Unformat":"Dolly - PFS Unformat",
        why?(changed?"Unformat not completed":"Unformat not started"):v->result,why,NULL);
}

static void run_restore_image_check(VetWindow *v) {
    const char *title=DOLLY_TEXT(VET_CHECK_RESTORE_FILE);
    v->repair_requested=0;
    const int native=v->native_audit;
    const int reference_assisted=native && dolly_amiga_unformat_reference_selected(v->vet_selected);
    if(!v->w || !v->restore_image_offer || (!native && (!v->source_lock || !AslBase)))return;
    if(reference_assisted) {
        const LONG action=dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET_UNFORMAT_INTERRUPTED),
            DOLLY_TEXT(VET3_ABRT_START_OVER),
            AslBase?"Check restore file":"Start over...",AslBase?"Start over...":DOLLY_TEXT(VET_CANCEL),
            AslBase?DOLLY_TEXT(VET_CANCEL):NULL);
        if(action==(AslBase?2:1)) {
            run_native_reference_apply(v,1);
            return;
        }
        if(!AslBase || action!=1)return;
    } else if(native && !dolly_unformat_selective_staged_type(v->vet_selected->selected_rdb_dos_type)) {
        if(dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET_UNFORMAT_INTERRUPTED),
                AslBase?"The selected partition is marked ABRT. An approved restore file is required for this filesystem.":
                        "The selected partition is marked ABRT. ASL is required to select the approved restore file.",
                AslBase?"Check restore file":"OK",AslBase?DOLLY_TEXT(VET_CANCEL):NULL,NULL)!=1 || !AslBase)return;
    } else if(native) {
        const LONG action=dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET_UNFORMAT_INTERRUPTED),
            AslBase?"The selected partition is marked ABRT. Check a restore file or scan the same partition again without writing.":
                    "The selected partition is marked ABRT. The ASL library is unavailable, but you can scan the partition again without writing.",
            AslBase?"Check restore file":"Start over...",AslBase?"Start over...":DOLLY_TEXT(VET_CANCEL),
            AslBase?DOLLY_TEXT(VET_CANCEL):NULL);
        if(action==(AslBase?2:1)) {
            run_unformat_start_over(v);
            return;
        }
        if(!AslBase || action!=1)return;
    }
    if(!native && dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET_CHECK_RESTORE_FILE),
        DOLLY_TEXT(VET3_CHECK_RESTORE_PROMPT),
        DOLLY_TEXT(VET3_CHECK_RESTORE),DOLLY_TEXT(VET_CANCEL),NULL)!=1)return;
    RestoreImageFile img={0},iff={0},approved={0},reference={0};
    unsigned char *packet=NULL,*trusted=NULL;
    int cancelled=0,running=0,written=0,may_have_written=0;
    const char *success="Restore file matches the approved copy and the interrupted image.\nNo files were changed.";
    const char *status="Cannot open an input for reading. No files were changed.";
    if(!restore_image_pick(&iff,v->w,"Select the Unformat restore file","dolly-unformat.iff",&cancelled) ||
       !restore_image_pick(&approved,v->w,native?"Select the separate fingerprint or approved IFF":"Select the separately kept approved copy",
                           native?"Unformat-approved.sha256":"approved.iff",&cancelled) ||
       (!native && !restore_image_open(&img,v->source_lock)))goto done;
    status="Keep the approval on a different volume from the restore file. No files were changed.";
    if(SameLock(iff.lock,approved.lock)!=LOCK_DIFFERENT ||
       (!native && SameLock(img.lock,approved.lock)!=LOCK_DIFFERENT))goto done;
    status="The restore file does not match its independent approval. No files were changed.";
    if(!iff.size || iff.size>DOLLY_UNFORMAT_RESUME_IFF_MAX_BYTES)goto done;
    packet=malloc((size_t)iff.size);trusted=malloc((size_t)iff.size);
    if(!packet || !trusted ||
       dolly_block_read(iff.source,0,packet,(size_t)iff.size).status!=DOLLY_BLOCK_OK)goto done;
    if(native && approved.size>=DOLLY_UNFORMAT_APPROVAL_HEX &&
       approved.size<=DOLLY_UNFORMAT_APPROVAL_BYTES+1u) {
        unsigned char proof[DOLLY_UNFORMAT_APPROVAL_BYTES+1u];
        if(dolly_block_read(approved.source,0,proof,(size_t)approved.size).status!=DOLLY_BLOCK_OK ||
           !dolly_unformat_resume_approval_matches(packet,(size_t)iff.size,
                                                   proof,(size_t)approved.size))goto done;
        /* Preserve the authenticated bytes for the existing rechecks;
         * only the independently read fingerprint grants approval. */
        memcpy(trusted,packet,(size_t)iff.size);
    } else if(iff.size!=approved.size ||
              dolly_block_read(approved.source,0,trusted,(size_t)iff.size).status!=DOLLY_BLOCK_OK ||
              memcmp(packet,trusted,(size_t)iff.size))goto done;
    DollyUnformatResumeIff restore;
    status="Invalid Unformat restore file. No files were changed.";
    if(!dolly_unformat_resume_iff_decode(packet,(size_t)iff.size,&restore))goto done;
    const int local=restore.engine==DOLLY_UNFORMAT_RESUME_PFS_LOCAL ||
                    restore.engine==DOLLY_UNFORMAT_RESUME_PFS_OMIT ||
                    restore.engine==DOLLY_UNFORMAT_RESUME_SFS_LOCAL ||
                    restore.engine==DOLLY_UNFORMAT_RESUME_SFS_SELECT;
    const int local_ofs=restore.engine==DOLLY_UNFORMAT_RESUME_OFS_LOCAL;
    if(local_ofs && (!native || !v->vet_selected ||
       !dolly_unformat_selective_staged_type(v->vet_selected->selected_rdb_dos_type) ||
       restore.original_dos_type!=v->vet_selected->selected_rdb_dos_type ||
       !dolly_unformat_selective_receipt_matches_partition(packet,(size_t)iff.size,
           (unsigned)v->vet_selected->partition+1u,v->vet_selected->partition_start_bytes,
           v->vet_selected->partition_length_bytes))) {
        status="Select the matching OFS/FFS RDB partition. No sectors were written.";
        goto done;
    }
    if(local && (!reference_assisted ||
       !native_local_matches(native_local_engine(v->vet_selected->selected_rdb_dos_type),restore.engine))) {
        status="Select the matching SFS or PFS RDB partition for this restore file. No files were changed.";
        goto done;
    }
    status="Cannot open the pre-format reference. No files were changed.";
    if(!local && !local_ofs && !restore_image_pick(&reference,v->w,reference_assisted?
                        "Select the trusted pre-format whole-disk HDF":
                        "Select the trusted pre-format partition image",
                        "pre-format.hdf",&cancelled))goto done;
    const DollyVetHooks check={v,tick,NULL};
    running=v->running=1;v->repair_phase=1;v->stop_now=0;v->bytes=0;v->polls=0;
    v->stage=DOLLY_VET_SOURCE;
    v->result=native?"Checking the selected RDB partition":"Checking the interrupted image";
    v->paint.valid=0;
    status="The interrupted image or reference could not be verified. No files were changed.";
    if(!layout(v))goto done;
    notify_parent(v,0);
    if(native) {
        if(local_ofs) {
            if(dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET_UNFORMAT_RESUME),
                DOLLY_TEXT(VET3_RESUME_APPROVED),
                DOLLY_TEXT(VET3_RESUME_PART),DOLLY_TEXT(VET_CANCEL),NULL)!=1) {
                cancelled=1;goto done;
            }
            status=run_native_resume(v,&iff,&approved,NULL,packet,trusted,(size_t)iff.size,
                                     &check,&may_have_written,NULL);
            written=!status;
            if(written)v->repair_available=0;
            success="OFS/FFS reconstruction resumed and verified.";
            goto done;
        }
        if(reference_assisted) {
            status=run_native_reference(v,&iff,&approved,local?NULL:&reference,packet,trusted,(size_t)iff.size,
                                  &check,&may_have_written,&cancelled,0);
            written=!status;
            if(written)v->repair_available=0;
            success=(restore.engine==DOLLY_UNFORMAT_RESUME_SFS_LOCAL ||
                     restore.engine==DOLLY_UNFORMAT_RESUME_SFS_SELECT)?
                    "Partial SFS reconstruction resumed and verified.":
                    "Unformat resumed and verified on the selected partition.";
            goto done;
        }
#ifdef DOLLY_QA_GUI_UNFORMAT
        uint64_t verified_capacity=0;
#endif
        status=check_native_restore(v,&iff,&approved,&reference,packet,trusted,(size_t)iff.size,&check
#ifdef DOLLY_QA_GUI_UNFORMAT
                                    ,&verified_capacity
#endif
                                    );
        success="Restore file matches the selected partition and reference. No sectors were written.";
#ifdef DOLLY_QA_GUI_UNFORMAT
        if(!status && verified_capacity && v->w && restore_fixture_enabled()) {
            status=restore_device_fixture(v,verified_capacity,&reference,packet,trusted,
                                          (size_t)iff.size,&cancelled);
            if(!status && !cancelled) {
                written=may_have_written=1;
                success="Unformat resumed and verified on the selected test partition.";
            }
            goto done;
        }
#endif
        if(!status && v->w && !v->stop_now) {
            char confirm[416];
            snprintf(confirm,sizeof(confirm),
                "Restore file matches the selected partition.\n%.92s\n"
                "Resume in place? This rewrites filesystem metadata on that partition.",
                v->vet_selected->path);
            if(dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET_UNFORMAT_RESUME),confirm,
                                      DOLLY_TEXT(VET3_RESUME_PART),DOLLY_TEXT(VET_CANCEL),NULL)==1) {
                status=run_native_resume(v,&iff,&approved,&reference,packet,trusted,
                                         (size_t)iff.size,&check,&may_have_written,NULL);
                written=!status;
                if(written)success="Unformat resumed and verified on the selected partition.";
            } else cancelled=1;
        }
        goto done;
    }
    if(dolly_unformat_selective_inspect_image(img.source,reference.source,packet,(size_t)iff.size,
                  trusted,(size_t)approved.size,&check)==DOLLY_VET_SECTOR_VERIFIED && !v->stop_now) {
        status=NULL;
        if(v->w) {
            const LONG action=dolly_amiga_easy_request(v->w,title,
                DOLLY_TEXT(VET3_RESTORE_MATCHES),
                DOLLY_TEXT(VET3_RESUME_NEW),DOLLY_TEXT(VET3_UNDO_NEW),DOLLY_TEXT(DIALOG_CLOSE));
            if(action==1 || action==2) {
                status=restore_image_make_copy(v,&img,&reference,&iff,&approved,packet,trusted,
                    action==1?DOLLY_UNFORMAT_SELECTIVE_RESUME:DOLLY_UNFORMAT_SELECTIVE_UNDO);
                if(!status)success=action==1?"Unformat resumed and verified in a new HDF.":
                                             "Unformat undone and verified in a new HDF.";
            } else {
                /* A successful check alone must not open another requester. */
                cancelled=1;
            }
        }
    }
done:
    restore_image_close(&reference);restore_image_close(&approved);
    restore_image_close(&iff);restore_image_close(&img);
    free(trusted);free(packet);
    if(cancelled && !running)return;
    if(v->stop_now && running && !may_have_written)status=native?"Check stopped. No sectors were written.":
                                           "Check stopped. No files were changed.";
    v->result=status?(may_have_written?"Resume not completed":"Restore file not verified"):
                     written?"Unformat resumed and verified":native?"Restore file verified on partition":
                     "Restore file verified on image";
    if(running) {
        v->repair_phase=0;
        finish_diagnostic_view(v,status?DOLLY_VET_ISSUE:DOLLY_VET_INFO);
    } else {
        /* Invalid IFFs are refused before scanning, after a previous check
         * may have succeeded. Do not retain the old successful headline. */
        v->bytes=0;
        v->paint.valid=0;
    }
    const char *message=status?status:success;
    add_line(v,status?DOLLY_VET_ISSUE:DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,message);
    if(v->w && !cancelled)dolly_amiga_easy_request(v->w,title,message,"OK",NULL,NULL);
}

static void run_unformat_hdf(VetWindow *v) {
    v->export_requested=0;
    if(!v->w || !AslBase || !v->vet_disk_reader || !v->vet_disk || !v->review_rows ||
       !v->selected || selected_empty_files(v))return;
    if(dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET3_WARN_UNFORMAT_NEW),
        DOLLY_TEXT(VET3_REBUILD_NEW_PROMPT),
        DOLLY_TEXT(DIALOG_CONTINUE),DOLLY_TEXT(VET_CANCEL),NULL)!=1)return;
    char name[256],path[256];
    BPTR drawer=choose_image_copy(v,name,path,"Save new Unformat HDF","Unformat.hdf");
    if(!drawer)return;
    UnformatHdfPlan *c=calloc(1,sizeof(*c));
    UnformatHdfRun r={.output={.view=v,.drawer=drawer,.name=name}};
    DollyBlockSource *staged=NULL;
    const char *why="Choose a distinct destination volume and a new filename; nothing was saved.";
    int running=0;
    if(!native_copy_separate(v,drawer) || !dolly_amiga_path_unused(path))goto done;
    why="The selection does not form a supported draft (up to 256 entries and 128 files).";
    if(!c)goto done;
    c->view=v;
    if(!dolly_unformat_draft(v->review_rows,v->file_count,collect_unformat_node,c) ||
       c->files_n!=v->selected)goto done;
    why=dolly_rebuild_hdf_plan(c->entries,c->count,v->history_layout.dos_type,&r.output.plan);
    if(why)goto done;
    uint32_t hash;
    why="The offline source changed; nothing was saved.";
    if(!vet_native_map(v,&hash) || hash!=v->vet_disk_map)goto done;

    const DollyVetHooks check={v,tick,NULL};
    running=v->running=1;v->repair_phase=2;v->stop_now=0;v->bytes=0;v->polls=0;
    v->stage=DOLLY_VET_SOURCE;v->repair_size=dolly_sfs_rescue_hdf_size(r.output.plan);
    v->repair_bytes=0;v->result="Rechecking and staging the selected files";v->paint.valid=0;
    if(!layout(v)){why="Could not open the progress view.";goto done;}
    notify_parent(v,0);
    why=dolly_amiga_raw_output_open(&r.output.raw,drawer,name,v->repair_size,DOLLY_SFS_RESCUE_HDF_BATCH);
    if(why)goto done;
    why="Could not start the provisional HDF.";
    if(!dolly_sfs_rescue_hdf_begin(r.output.plan,sfs_hdf_write,sfs_hdf_poll,&r.output))goto done;
    const DollyVetUndeleteSink sink={&r,unformat_payload,unformat_payload_done};
    DollyVetReport result={0};
    const DollyUndeleteRead read={v->vet_disk_reader,&v->history_layout,&check,c->files,c->files_n,&sink,&result};
    why=run_undelete_module(DOLLY_UNFORMAT_READ,&read);
    if(why)goto done;
    why="A selected file or its historical parent changed; no final image was saved.";
    if(r.failed || r.finished!=c->files_n || result.outcome!=DOLLY_VET_CHECKED || !result.reached_end)goto done;
    why="Could not finish the provisional HDF.";
    if(!dolly_sfs_rescue_hdf_finish(r.output.plan))goto done;

    v->repair_phase=3;v->bytes=0;v->stage=DOLLY_VET_SOURCE;
    v->result="Auditing the rebuilt filesystem";
    why="The new filesystem did not pass audit; no final image was saved.";
    DollyVetLayout checked={0};
    const uint64_t size=v->repair_size;
    if(dolly_block_open_backend(size,dolly_amiga_raw_output_read,audit_device_no_close,
                                r.output.raw,&staged)!=DOLLY_BLOCK_OK)goto done;
    result=dolly_vet_image_pick_layout(staged,&check,NULL,NULL,&checked);
    const unsigned source_variant=v->history_layout.dos_type&255u;
    const uint32_t expected_type=UINT32_C(0x444f5301)+(source_variant>=6u?6u:source_variant>=2u?2u:0u);
    if(result.outcome!=DOLLY_VET_CHECKED || !result.reached_end || result.issues ||
       checked.dos_type!=expected_type || checked.block_bytes!=512u || checked.reserved!=2u ||
       !checked.start || checked.start>=size || checked.length!=size-checked.start)goto done;
    dolly_block_close(staged);staged=NULL;
    why="Source or destination changed. No final image was saved.";
    if(!sfs_hdf_poll(&r.output) || !vet_native_map(v,&hash) || hash!=v->vet_disk_map ||
       !native_copy_separate(v,drawer) || !dolly_amiga_path_unused(path))goto done;
    why=dolly_amiga_raw_output_close(&r.output.raw,1);
done:;
    dolly_block_close(staged);
    if(r.output.why)why=r.output.why;
    if(why && v->stop_now)why="Unformat stopped. No final image was saved.";
    const char *cleanup=dolly_amiga_raw_output_close(&r.output.raw,0);
    if(cleanup)why=cleanup;
    dolly_sfs_rescue_hdf_free(r.output.plan);
    free(c);UnLock(drawer);
    if(running) {
        v->repair_phase=0;
        v->result=why?"Rebuild HDF not saved":"Rebuild HDF saved; source unchanged";
        add_line(v,why?DOLLY_VET_ISSUE:DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,why?why:path);
        finish_diagnostic_view(v,why?DOLLY_VET_ISSUE:DOLLY_VET_INFO);
    }
    if(v->w)vet_result_review(v->w,"Dolly - Unformat",
        why?"Rebuild HDF not saved":"Rebuild HDF saved and audited; source unchanged",
        why?why:"Original file contents are unverified.",why?NULL:path);
}

typedef struct ReferenceHdfOutput {
    SfsHdfOutput base;
    uint64_t written;
} ReferenceHdfOutput;

static int unformat_sfs_write(void *ctx,const void *data,size_t bytes) {
    ReferenceHdfOutput *out=ctx;
    if(!sfs_hdf_write(&out->base,out->written,data,bytes))return 0;
    out->written+=bytes;
    return 1;
}

static int unformat_pfs_write(void *ctx,uint64_t offset,const void *data,size_t bytes) {
    ReferenceHdfOutput *out=ctx;
    return sfs_hdf_write(&out->base,offset,data,bytes);
}

static int unformat_pfs_flush(void *ctx) {
    ReferenceHdfOutput *out=ctx;
    return dolly_amiga_raw_output_reopen_readonly(out->base.raw);
}

static DollyBlockReadResult unformat_pfs_read(void *ctx,uint64_t offset,void *data,size_t bytes) {
    ReferenceHdfOutput *out=ctx;
    return dolly_amiga_raw_output_read(out->base.raw,offset,data,bytes);
}

static int unformat_pfs_poll(void *ctx,DollyUnformatPfsStage phase,uint64_t done,uint64_t total) {
    VetWindow *v=ctx;
    if(phase==DOLLY_UNFORMAT_PFS_COPY) {
        v->repair_phase=2;v->repair_bytes=done;v->repair_size=total;
        v->result="Staging the verified reference";
    } else {
        v->repair_phase=phase==DOLLY_UNFORMAT_PFS_PROVE?1:3;
        v->result=phase==DOLLY_UNFORMAT_PFS_PROVE?"Proving the quick-format limits":
                                                 "Verifying the staged HDF";
    }
    return tick(v,DOLLY_VET_SOURCE,done);
}

static BPTR open_shared_image(BPTR lock) {
    const BPTR copy=lock?DupLock(lock):0;
    const BPTR file=copy?OpenFromLock(copy):0;
    if(copy && !file)UnLock(copy);
    return file;
}

static void run_unformat_reference_hdf(VetWindow *v) {
    v->repair_requested=0;
    if(!v->w || !AslBase || !v->source_lock || !vet_special_type(v->repair_layout.dos_type))return;
    if(dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET3_WARN_REFERENCE),
        DOLLY_TEXT(VET3_TRUSTED_REFERENCE),
        DOLLY_TEXT(VET3_SELECT_REFERENCE),DOLLY_TEXT(VET_CANCEL),NULL)!=1)return;
    char reference_path[256],name[256],path[256];
    if(!dolly_amiga_pick_named_backup_open(v->w,"Select trusted pre-format HDF","pre-format.hdf",reference_path))
        return;
    BPTR old=Lock((STRPTR)reference_path,ACCESS_READ),drawer=0,files[2]={0};
    DollyAmigaDiagnosticFile readers[2]={{0}};
    DollyBlockSource *sources[2]={0},*staged=NULL;
    DollyUnformatSfsPlan *sfs_plan=NULL;
    DollyUnformatPfsPlan pfs_plan={0};
    ReferenceHdfOutput out={.base={.view=v}};
    const uint32_t type=v->repair_layout.dos_type;
    const int pfs=type==UINT32_C(0x50465303);
    const char *why="Choose a different input file for the trusted reference.";
    if(!old || SameLock(old,v->source_lock)==LOCK_SAME)goto done;
    uint64_t sizes[2]={0};
    files[0]=open_shared_image(v->source_lock);files[1]=open_shared_image(old);
    why="Could not open both HDF inputs read-only.";
    for(unsigned i=0;i<2;++i)
        if(!files[i] || dolly_amiga_diagnostic_open(&readers[i],files[i],&sources[i],&sizes[i])!=DOLLY_BLOCK_OK)
            goto done;
    why="Unformat to HDF requires equal-sized images smaller than 2 GiB.";
    if(!sizes[0] || sizes[0]!=sizes[1] || sizes[0]>INT32_MAX)goto done;
    v->running=1;v->repair_phase=1;v->stop_now=0;v->bytes=0;v->polls=0;
    v->stage=DOLLY_VET_SOURCE;v->result="Comparing the offline images";v->paint.valid=0;
    if(!layout(v)){why="Could not open the progress view.";goto done;}
    notify_parent(v,0);
    const DollyVetHooks check={v,tick,NULL};
    DollyVetLayout limits[2]={{0}};
    unsigned changes=0;
    why="The trusted image, format state or unchanged sectors did not pass verification.";
    if(pfs) {
        if(dolly_unformat_pfs_probe(sources[0],sources[1],0,unformat_pfs_poll,v,&pfs_plan)!=DOLLY_UNFORMAT_PFS_READY ||
           pfs_plan.start!=v->repair_layout.start || pfs_plan.length!=v->repair_layout.length)goto done;
        changes=pfs_plan.scope.changed_metadata;
    } else {
        for(unsigned i=0;i<2;++i) {
            const DollyVetReport audit=dolly_vet_image_pick_layout(sources[i],&check,NULL,NULL,&limits[i]);
            if(audit.outcome!=DOLLY_VET_CHECKED || !audit.reached_end || audit.issues ||
               limits[i].dos_type!=type || limits[i].start!=v->repair_layout.start ||
               limits[i].length!=v->repair_layout.length)goto done;
        }
        sfs_plan=malloc(sizeof(*sfs_plan));
        if(!sfs_plan || dolly_unformat_sfs_plan(sources[0],&limits[0],sources[1],&limits[1],&check,sfs_plan)!=
                        DOLLY_UNFORMAT_SFS_READY)goto done;
        changes=sfs_plan->count;
    }
    why="Unformat to HDF cancelled. No final image was saved.";
    if(v->stop_now || !v->w)goto done;
    char review[180];
    snprintf(review,sizeof(review),"The images differ in %u supported metadata sector(s).\n"
             "Save the audited result as a new HDF on another volume?",changes);
    if(dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET3_VERIFY_PROPOSAL),review,DOLLY_TEXT(VET_SAVE_NEW_HDF),DOLLY_TEXT(VET_CANCEL),NULL)!=1 ||
       !(drawer=choose_image_copy(v,name,path,"Save reference-assisted Unformat HDF","Unformat.hdf")))goto done;
    why="Choose a new file on a different volume from both inputs.";
    if(SameLock(v->source_lock,drawer)!=LOCK_DIFFERENT || SameLock(old,drawer)!=LOCK_DIFFERENT ||
       !dolly_amiga_path_unused(path))goto done;
    v->repair_phase=2;v->repair_size=sizes[0];v->repair_bytes=0;v->result="Staging the verified reference";
    why=dolly_amiga_raw_output_open(&out.base.raw,drawer,name,sizes[0],REPAIR_COPY_BATCH);
    if(why)goto done;
    why="The new HDF was not verified. No final image was saved.";
    if(pfs) {
        const DollyUnformatPfsScratch scratch={&out,unformat_pfs_write,unformat_pfs_flush,unformat_pfs_read};
        if(dolly_unformat_pfs_stage(sources[0],sources[1],&pfs_plan,&scratch,unformat_pfs_poll,v)!=
           DOLLY_UNFORMAT_PFS_READY)goto done;
    } else {
        if(dolly_unformat_sfs_stage(sources[0],&limits[0],sources[1],&limits[1],&check,sfs_plan,
                                    unformat_sfs_write,&out)!=DOLLY_UNFORMAT_SFS_READY ||
           !dolly_amiga_raw_output_reopen_readonly(out.base.raw) ||
           dolly_block_open_backend(sizes[0],dolly_amiga_raw_output_read,audit_device_no_close,
                                    out.base.raw,&staged)!=DOLLY_BLOCK_OK)goto done;
        v->repair_phase=3;v->result="Verifying the staged HDF";
        if(dolly_unformat_sfs_verify(staged,sources[1],&limits[1],&check)!=DOLLY_UNFORMAT_SFS_READY)goto done;
    }
    dolly_block_close(staged);staged=NULL;
    why="The destination changed. No final image was saved.";
    if(v->stop_now || SameLock(v->source_lock,drawer)!=LOCK_DIFFERENT ||
       SameLock(old,drawer)!=LOCK_DIFFERENT || !dolly_amiga_path_unused(path))goto done;
    why=dolly_amiga_raw_output_close(&out.base.raw,1);
done:;
    dolly_block_close(staged);
    for(unsigned i=0;i<2;++i) {
        dolly_block_close(sources[i]);
        dolly_amiga_diagnostic_dispose(&readers[i]);
        if(files[i])Close(files[i]);
    }
    if(out.base.why)why=out.base.why;
    if(v->stop_now && why)why="Unformat stopped. No final image was saved.";
    const char *cleanup=dolly_amiga_raw_output_close(&out.base.raw,0);
    if(cleanup)why=cleanup;
    if(drawer)UnLock(drawer);
    if(old)UnLock(old);
    free(sfs_plan);
    v->repair_phase=0;
    v->result=why?"Reference HDF not saved":"Reference HDF saved and verified; inputs unchanged";
    add_line(v,why?DOLLY_VET_ISSUE:DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,why?why:path);
    finish_diagnostic_view(v,why?DOLLY_VET_ISSUE:DOLLY_VET_INFO);
    if(v->w)vet_result_review(v->w,"Dolly - Reference-assisted Unformat",
                             v->result,why,why?NULL:path);
}

#ifdef DOLLY_QA_SHAPESHIFTER_RESIZE
typedef struct VetHfsRead {
    VetWindow *vet;
    void *context;
    DollyBlockReadFn read;
} VetHfsRead;

static DollyBlockReadResult read_hfs_blocks(void *context,uint64_t offset,void *data,size_t bytes) {
    return dolly_block_read(context,offset,data,bytes);
}

static DollyBlockReadResult read_hfs_vet(void *context,uint64_t offset,void *data,size_t bytes) {
    VetHfsRead *read=context;
    if(!tick(read->vet,DOLLY_VET_SOURCE,offset))
        return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
    return read->read(read->context,offset,data,bytes);
}

static int disk_vet_can_audit_hfs(DollyBlockSource *source,uint64_t size) {
    DollyAppleMedia media=dolly_apple_media_probe(source,0,size);
    if(media==DOLLY_APPLE_HFS)return 1;
    if(media!=DOLLY_APPLE_UNKNOWN || dolly_amiga_operation_status(DOLLY_OPERATION_HFS))return 0;
    DollyAmigaHfs hfs={0};
    DollyHfsPluginResult probe;
    const int found=!dolly_amiga_hfs_call(&hfs,DOLLY_HFS_OP_PROBE_REPAIR,source,0,size,0,&probe) &&
                    probe.media==DOLLY_APPLE_HFS;
    dolly_amiga_hfs_close(&hfs);
    return found;
}

static int hfs_expected_mdb_edit(unsigned,unsigned,unsigned *,unsigned *);

static int hfs_valence_field(const unsigned char sector[512],unsigned field) {
    const unsigned records=(unsigned)sector[10]*256u+sector[11];
    if(sector[8]!=255u || sector[9]!=1u || !records || records>124u)return 0;
    const unsigned end=512u-2u*(records+1u);
    unsigned start=14u;
    int match=0;
    for(unsigned i=0;i<records;++i) {
        const unsigned at=510u-2u*i;
        const unsigned actual=(unsigned)sector[at]*256u+sector[at+1u];
        const unsigned next=(unsigned)sector[at-2u]*256u+sector[at-1u];
        if(actual!=start || (next&1u) || next<=start || next>end)return 0;
        const unsigned key=sector[start];
        const unsigned data=start+((key+2u)&~1u);
        if(data>=next)return 0;
        if(key>=6u && key<=37u && next-data==70u &&
           sector[data]==1u && data+4u==field)match=1;
        start=next;
    }
    return match;
}

static int hfs_index_repair(unsigned issue) {
    return issue==DOLLY_HFS_INDEX_COPY_REPAIR || issue==DOLLY_HFS_EXTENT_INDEX_COPY_REPAIR;
}

static int hfs_thread_copy_repair(unsigned issue) {
    return issue==DOLLY_HFS_DIR_THREAD_COPY_REPAIR || issue==DOLLY_HFS_FILE_THREAD_COPY_REPAIR;
}

static int hfs_leaf_header_repair(unsigned issue) {
    return issue==DOLLY_HFS_LEAF_COUNT_COPY_REPAIR || issue==DOLLY_HFS_LEAF_ANCHOR_COPY_REPAIR ||
           issue==DOLLY_HFS_TREE_HEADER_REPAIR;
}

static int hfs_reviewed_tree_edit(unsigned issue) {
    return hfs_index_repair(issue) || hfs_leaf_header_repair(issue);
}

static unsigned hfs_collect_edits(DollyBlockSource *source,DollyBlockSource *view,uint64_t bytes,
                                  const DollyHfsFreeCountRepair *repair,HfsFileMdbEdit edits[2]) {
    const unsigned issue=repair->audit.issues;
    if(hfs_thread_copy_repair(issue) || bytes%HFS_MDB_SECTOR)return 0;
    if(hfs_reviewed_tree_edit(issue)) {
        const unsigned field=repair->repair_field;
        if((issue==DOLLY_HFS_LEAF_COUNT_COPY_REPAIR && field!=20u) ||
           (issue==DOLLY_HFS_LEAF_ANCHOR_COPY_REPAIR && field!=24u && field!=28u) ||
           (issue==DOLLY_HFS_TREE_HEADER_REPAIR && field!=16u && field!=36u && field!=40u))return 0;
        HfsFileMdbEdit *mdb=&edits[0],*index=&edits[1];
        mdb->offset=2u*HFS_MDB_SECTOR; mdb->first=mdb->limit=0;
        index->offset=(uint64_t)repair->repair_sector*HFS_MDB_SECTOR;
        if(dolly_block_read(source,mdb->offset,mdb->before,HFS_MDB_SECTOR).status!=DOLLY_BLOCK_OK ||
           dolly_block_read(view,mdb->offset,mdb->after,HFS_MDB_SECTOR).status!=DOLLY_BLOCK_OK ||
           memcmp(mdb->before,mdb->after,HFS_MDB_SECTOR) ||
           dolly_block_read(source,index->offset,index->before,HFS_MDB_SECTOR).status!=DOLLY_BLOCK_OK ||
           dolly_block_read(view,index->offset,index->after,HFS_MDB_SECTOR).status!=DOLLY_BLOCK_OK)return 0;
        if(hfs_leaf_header_repair(issue)) {
            if(!dolly_hfs_inline_leaf_header_edit(mdb->before,bytes/HFS_MDB_SECTOR,index,field))return 0;
        } else if(issue==DOLLY_HFS_EXTENT_INDEX_COPY_REPAIR) {
            if(!dolly_hfs_inline_extent_index_edit(mdb->before,bytes/HFS_MDB_SECTOR,index,field))return 0;
        } else if(!dolly_hfs_inline_index_edit_reviewed(mdb->before,bytes/HFS_MDB_SECTOR,index,field,
                                                         repair->repair_key_length)) {
            if(!repair->repair_aux_sector ||
               dolly_block_read(source,(uint64_t)repair->repair_aux_sector*HFS_MDB_SECTOR,
                                index->witness,HFS_MDB_SECTOR).status!=DOLLY_BLOCK_OK ||
               !dolly_hfs_continued_catalog_index_edit(mdb->before,bytes/HFS_MDB_SECTOR,index,field,
                         repair->repair_key_length,repair->repair_aux_sector,repair->repair_logical_sector))return 0;
        }
        return 2u; /* MDB is an unchanged guard and only the tree sector is written. */
    }
    unsigned pending=0;
    if(bytes<5u*HFS_MDB_SECTOR)return 0;
    const int leaf=issue==DOLLY_HFS_LEAF_BACKLINK_REPAIR || issue==DOLLY_HFS_LEAF_FORWARD_REPAIR;
    const int node_map=issue==DOLLY_HFS_NODE_MAP_REPAIR;
    const int valence=issue==DOLLY_HFS_DIR_VALENCE_REPAIR;
    if(issue==DOLLY_HFS_BITMAP_REPAIR || leaf || node_map || valence) {
        HfsFileMdbEdit *header=&edits[0],*bitmap=&edits[1];
        header->offset=2u*HFS_MDB_SECTOR;
        header->first=header->limit=0;
        if(dolly_block_read(source,header->offset,header->before,HFS_MDB_SECTOR).status!=DOLLY_BLOCK_OK ||
           dolly_block_read(view,header->offset,header->after,HFS_MDB_SECTOR).status!=DOLLY_BLOCK_OK ||
           memcmp(header->before,header->after,HFS_MDB_SECTOR) ||
           memcmp(header->before,"BD",2u))return 0;
        const unsigned char *mdb=header->before;
        const unsigned start=(unsigned)mdb[14]*256u+mdb[15];
        const unsigned count=(unsigned)mdb[18]*256u+mdb[19];
        const unsigned first=(unsigned)mdb[28]*256u+mdb[29];
        if(leaf || node_map || valence) {
            const uint32_t block_bytes=(uint32_t)mdb[20]<<24 | (uint32_t)mdb[21]<<16 |
                                       (uint32_t)mdb[22]<<8 | mdb[23];
            const unsigned sector=repair->repair_sector;
            if(!block_bytes || block_bytes%HFS_MDB_SECTOR || sector<first ||
               sector>=bytes/HFS_MDB_SECTOR-2u)return 0;
            const uint32_t owned=(sector-first)/(block_bytes/HFS_MDB_SECTOR);
            int metadata=0,tree_header=0;
            for(unsigned i=0;i<6;++i) {
                const unsigned char *e=mdb+(i<3u?134u:150u)+4u*(i%3u);
                const unsigned from=(unsigned)e[0]*256u+e[1],n=(unsigned)e[2]*256u+e[3];
                if(n && from<count && n<=count-from && owned>=from && owned-from<n &&
                   (!valence || i>=3u)) {
                    metadata=1;
                    if((i%3u)==0 && owned==from && (sector-first)%(block_bytes/HFS_MDB_SECTOR)==0)
                        tree_header=1;
                }
            }
            if(!metadata)return 0;
            bitmap->offset=(uint64_t)sector*HFS_MDB_SECTOR;
            if(valence) {
                bitmap->first=repair->repair_field;
                bitmap->limit=bitmap->first+2u;
                if(bitmap->limit>HFS_MDB_SECTOR ||
                   dolly_block_read(source,bitmap->offset,bitmap->before,HFS_MDB_SECTOR).status!=DOLLY_BLOCK_OK ||
                   dolly_block_read(view,bitmap->offset,bitmap->after,HFS_MDB_SECTOR).status!=DOLLY_BLOCK_OK ||
                   !hfs_valence_field(bitmap->before,bitmap->first) ||
                   memcmp(bitmap->before,bitmap->after,bitmap->first) ||
                   !memcmp(bitmap->before+bitmap->first,bitmap->after+bitmap->first,2u) ||
                   memcmp(bitmap->before+bitmap->limit,bitmap->after+bitmap->limit,
                          HFS_MDB_SECTOR-bitmap->limit))return 0;
                return 2u;
            }
            if(node_map) {
                if(dolly_block_read(source,bitmap->offset,bitmap->before,HFS_MDB_SECTOR).status!=DOLLY_BLOCK_OK ||
                   dolly_block_read(view,bitmap->offset,bitmap->after,HFS_MDB_SECTOR).status!=DOLLY_BLOCK_OK ||
                   bitmap->before[9])return 0;
                if(tree_header && bitmap->before[8]==1u) {
                    bitmap->first=DOLLY_HFS_NODE_MAP_START;
                    bitmap->limit=bitmap->first+DOLLY_HFS_NODE_MAP_BYTES;
                } else if(!tree_header && bitmap->before[8]==2u &&
                          bitmap->before[10]==0u && bitmap->before[11]==1u &&
                          bitmap->before[510]==0u && bitmap->before[511]==DOLLY_HFS_MAP_NODE_START) {
                    bitmap->first=DOLLY_HFS_MAP_NODE_START;
                    bitmap->limit=(unsigned)bitmap->before[508]*256u+bitmap->before[509];
                    if(bitmap->limit!=DOLLY_HFS_MAP_NODE_END &&
                       bitmap->limit!=DOLLY_HFS_MAP_NODE_PADDED_END)return 0;
                } else return 0;
                if(memcmp(bitmap->before,bitmap->after,bitmap->first) ||
                   !memcmp(bitmap->before+bitmap->first,bitmap->after+bitmap->first,bitmap->limit-bitmap->first) ||
                   memcmp(bitmap->before+bitmap->limit,bitmap->after+bitmap->limit,
                          HFS_MDB_SECTOR-bitmap->limit))return 0;
                for(unsigned j=bitmap->first;j<bitmap->limit;++j)
                    if(bitmap->before[j]&~bitmap->after[j])return 0;
                return 2u;
            }
            bitmap->first=issue==DOLLY_HFS_LEAF_FORWARD_REPAIR?0u:4u;
            bitmap->limit=bitmap->first+4u;
            if(dolly_block_read(source,bitmap->offset,bitmap->before,HFS_MDB_SECTOR).status!=DOLLY_BLOCK_OK ||
               dolly_block_read(view,bitmap->offset,bitmap->after,HFS_MDB_SECTOR).status!=DOLLY_BLOCK_OK ||
               bitmap->before[8]!=255u || bitmap->before[9]!=1u ||
               memcmp(bitmap->before,bitmap->after,bitmap->first) ||
               !memcmp(bitmap->before+bitmap->first,bitmap->after+bitmap->first,4u) ||
               memcmp(bitmap->before+bitmap->limit,bitmap->after+bitmap->limit,
                      HFS_MDB_SECTOR-bitmap->limit))return 0;
            return 2u;
        }
        const unsigned end=start+(count+4095u)/4096u;
        if(start<3u || start>=end || end>first || end>bytes/HFS_MDB_SECTOR-2u)return 0;
        unsigned char before[HFS_MDB_SECTOR],after[HFS_MDB_SECTOR];
        for(unsigned sector=start;sector<end;++sector) {
            const uint64_t off=(uint64_t)sector*HFS_MDB_SECTOR;
            if(dolly_block_read(source,off,before,HFS_MDB_SECTOR).status!=DOLLY_BLOCK_OK ||
               dolly_block_read(view,off,after,HFS_MDB_SECTOR).status!=DOLLY_BLOCK_OK)return 0;
            if(!memcmp(before,after,HFS_MDB_SECTOR))continue;
            if(pending)return 0;
            const unsigned base=(sector-start)*4096u;
            for(unsigned bit=0;bit<4096u;++bit) {
                const unsigned mask=0x80u>>(bit%8u);
                if(((before[bit/8u]^after[bit/8u])&mask) &&
                   (base+bit>=count || (before[bit/8u]&mask)))return 0;
            }
            bitmap->offset=off;
            bitmap->first=0;
            bitmap->limit=HFS_MDB_SECTOR;
            memcpy(bitmap->before,before,HFS_MDB_SECTOR);
            memcpy(bitmap->after,after,HFS_MDB_SECTOR);
            pending=2u;
        }
        return pending;
    }
    for(unsigned i=0;i<2;++i) {
        HfsFileMdbEdit *e=&edits[i];
        e->offset=i?bytes-2u*HFS_MDB_SECTOR:2u*HFS_MDB_SECTOR;
        if(!hfs_expected_mdb_edit(issue,i,&e->first,&e->limit) ||
           dolly_block_read(source,e->offset,e->before,sizeof(e->before)).status!=DOLLY_BLOCK_OK ||
           dolly_block_read(view,e->offset,e->after,sizeof(e->after)).status!=DOLLY_BLOCK_OK ||
           memcmp(e->before,e->after,e->first) ||
           memcmp(e->before+e->limit,e->after+e->limit,sizeof(e->before)-e->limit))return 0;
        if(memcmp(e->before,e->after,sizeof(e->before)))pending|=1u<<i;
    }
    return pending;
}

static unsigned hfs_snapshot_projected_copy(DollyBlockSource *source,DollyBlockSource *view,
                uint64_t bytes,const DollyHfsFreeCountRepair *repair,HfsFileMdbEdit edits[2]) {
    const unsigned issue=repair->audit.issues;
    if(hfs_thread_copy_repair(issue) && repair->repair_aux_sector)
        return dolly_hfs_copy_snapshot(source,view,bytes,repair->repair_sector,repair->repair_aux_sector,edits);
    if(hfs_reviewed_tree_edit(issue))
        return dolly_hfs_copy_snapshot(source,view,bytes,repair->repair_sector,0,edits);
    return 0;
}

static void audit_flat_hfs(VetWindow *v,DollyBlockSource *source,uint64_t bytes,
                           HfsPartitionRepair *partition,int file_repair) {
    DollyBlockSource *guarded=NULL,*view=NULL;
    VetHfsRead reads={v,source,read_hfs_blocks};
    DollyAmigaHfs hfs={0};
    DollyHfsPluginResult result;
    char line[160];
    free(v->hfs_flat_edits);
    v->hfs_flat_edits=NULL;
    v->hfs_flat_copy_only=0;
    v->result=DOLLY_TEXT(VET4_AUDIT_INCOMPLETE);
    v->result_level=DOLLY_VET_LIMIT;
    add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,
             DOLLY_TEXT(VET4_SCAN));
    if(dolly_block_open_backend(bytes,read_hfs_vet,audit_device_no_close,&reads,&guarded)!=DOLLY_BLOCK_OK) {
        add_line(v,DOLLY_VET_ISSUE,DOLLY_VET_NO_BLOCK,DOLLY_TEXT(VET4_READER));
        return;
    }
    /* Large sources remain eligible for the read-only audit. */
    const int audit_only=bytes>INT32_MAX;
    const char *why=dolly_amiga_hfs_call(&hfs,audit_only?DOLLY_HFS_OP_AUDIT:DOLLY_HFS_OP_REPAIR_TREE_HEADER,
                                        guarded,0,bytes,0,&result);
    const DollyHfsAuditStatus status=result.audit_status;
    view=hfs.view;
    if(!v->stop_now && (status==DOLLY_HFS_AUDIT_OK || status==DOLLY_HFS_AUDIT_ISSUES)) {
        v->result_level=status==DOLLY_HFS_AUDIT_ISSUES || view?DOLLY_VET_ISSUE:DOLLY_VET_INFO;
        const DollyHfsAudit *audit=audit_only?&result.detail.audit:&result.detail.repair.audit;
        v->reached_end=1;
        const int preserved=audit->issues==DOLLY_HFS_SIGNATURE_PRESERVES_BLESSING;
        const int alternate_signature=audit->issues==DOLLY_HFS_BAD_ALTERNATE_SIGNATURE;
        const int alternate_erased=audit->issues==DOLLY_HFS_ERASED_ALTERNATE;
        const int signature=audit->issues==DOLLY_HFS_BAD_PRIMARY || preserved || alternate_signature;
        const int erased=audit->issues==DOLLY_HFS_ERASED_PRIMARY || alternate_erased;
        const int bitmap=view && audit->issues==DOLLY_HFS_BITMAP_REPAIR;
        const int forward=view && audit->issues==DOLLY_HFS_LEAF_FORWARD_REPAIR;
        const int backlink=view && audit->issues==DOLLY_HFS_LEAF_BACKLINK_REPAIR;
        const int node_map=view && audit->issues==DOLLY_HFS_NODE_MAP_REPAIR;
        const int valence=view && audit->issues==DOLLY_HFS_DIR_VALENCE_REPAIR;
        const int thread_copy=view && hfs_thread_copy_repair(audit->issues);
        const int index_copy=view && audit->issues==DOLLY_HFS_INDEX_COPY_REPAIR;
        const int extent_copy=view && audit->issues==DOLLY_HFS_EXTENT_INDEX_COPY_REPAIR;
        const int leaf_header=view && hfs_leaf_header_repair(audit->issues);
        v->result=view?(leaf_header?"HFS B-tree leaf header damage; verified copy repair available":
                        extent_copy?"HFS Extents Overflow index damage; verified copy repair available":
                        index_copy?"HFS catalog index damage; verified copy repair available":
                        thread_copy?"HFS catalog thread missing; verified repair available":
                        valence?"HFS directory item count damage; verified repair available":
                        node_map?"HFS B-tree node map damage; verified repair available":
                        (backlink || forward)?"HFS B-tree leaf link damage; verified repair available":
                        bitmap?"HFS allocation bitmap damage; verified repair available":
                        alternate_erased?"Erased alternate HFS MDB; repaired copy available":
                        alternate_signature?"Damaged alternate HFS signature; repaired copy available":
                        erased?"Erased primary HFS MDB; repaired copy available":
                        signature?"Damaged primary HFS signature; repaired copy available":
                                   "Incorrect HFS free-block count; repaired copy available"):
            status==DOLLY_HFS_AUDIT_OK?DOLLY_TEXT(VET4_AUDIT_OK):file_repair?
            DOLLY_TEXT(VET4_NO_REPAIR):DOLLY_TEXT(VET4_PART_ISSUES);
        if(view && erased) {
            add_line(v,DOLLY_VET_ISSUE,DOLLY_VET_NO_BLOCK,alternate_erased?
                "The alternate HFS MDB is erased.":"The primary HFS MDB is erased.");
            add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,alternate_erased?
                "The primary MDB agrees with the catalog, extents and allocation bitmap.":
                "The alternate MDB agrees with the catalog, extents and allocation bitmap.");
        }
        if(view && preserved)
            add_line(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,
                "The MDBs name different System Folders. Signature repair keeps the primary's choice.");
        if(view && signature && !preserved)
            add_line(v,DOLLY_VET_ISSUE,DOLLY_VET_NO_BLOCK,alternate_signature?
                "Only the alternate MDB signature needs repair. Catalog and allocation checks passed.":
                "The alternate MDB matches the primary except for its signature. Allocation checks passed.");
        if(bitmap) {
            snprintf(line,sizeof(line),DOLLY_FORMAT(VET4_BITMAP_FMT,"HFS bitmap: %lu verified used blocks are incorrectly marked free."),
                     (unsigned long)audit->claimed_free_blocks);
            add_line(v,DOLLY_VET_ISSUE,DOLLY_VET_NO_BLOCK,line);
        }
        if(backlink || forward)
            add_line(v,DOLLY_VET_ISSUE,result.detail.repair.repair_sector,forward?
                     "One HFS B-tree forward leaf link disagrees with the verified index and backward chain.":
                     "One HFS B-tree leaf backlink disagrees with the verified index and forward chain.");
        if(node_map)
            add_line(v,DOLLY_VET_ISSUE,result.detail.repair.repair_sector,
                     "Verified HFS B-tree nodes are incorrectly marked free in the node map.");
        if(valence)
            add_line(v,DOLLY_VET_ISSUE,result.detail.repair.repair_sector,
                     "One HFS directory item count differs from the verified catalog hierarchy.");
        if(thread_copy)
            add_line(v,DOLLY_VET_ISSUE,result.detail.repair.repair_sector,
                     audit->issues==DOLLY_HFS_FILE_THREAD_COPY_REPAIR?
                     "One HFS file-ID reference can be restored from its verified file record.":
                     "One HFS directory thread can be reconstructed from its verified directory record.");
        if(index_copy)
            add_line(v,DOLLY_VET_ISSUE,result.detail.repair.repair_sector,
                     "One HFS catalog index key disagrees with its verified leaf.");
        if(extent_copy)
            add_line(v,DOLLY_VET_ISSUE,result.detail.repair.repair_sector,
                     "One HFS Extents Overflow index key disagrees with its verified leaf.");
        if(leaf_header)
            add_line(v,DOLLY_VET_ISSUE,result.detail.repair.repair_sector,
                     audit->issues==DOLLY_HFS_LEAF_COUNT_COPY_REPAIR?
                     "One HFS B-tree header count disagrees with the verified leaf chain.":
                     audit->issues==DOLLY_HFS_TREE_HEADER_REPAIR?
                     (result.detail.repair.repair_field==16u?"HFS B-tree root disagrees with the verified single leaf.":
                      result.detail.repair.repair_field==36u?"HFS B-tree total nodes disagree with the verified fork size.":
                      "HFS B-tree free nodes disagree with the verified node map."):
                     result.detail.repair.repair_field==24u?
                     "The HFS B-tree header names the wrong first leaf. Both leaf links were verified.":
                     "The HFS B-tree header names the wrong last leaf. Both leaf links were verified.");
        if(audit->bitmap_scanned && !bitmap && !backlink && !forward && !node_map && !valence &&
           !thread_copy && !index_copy && !extent_copy && !leaf_header) {
            if(view && !signature && !erased)
                snprintf(line,sizeof(line),DOLLY_FORMAT(VET4_FREE_BOTH_FMT,"HFS free blocks: primary MDB %lu, alternate MDB %lu, verified bitmap %lu."),
                         (unsigned long)audit->recorded_free_blocks,
                         (unsigned long)result.detail.repair.previous_alternate,(unsigned long)audit->free_blocks);
            else if(view && erased)
                snprintf(line,sizeof(line),DOLLY_FORMAT(VET4_FREE_ONE_FMT,"HFS free blocks: surviving MDB %lu, verified bitmap %lu."),
                         (unsigned long)audit->recorded_free_blocks,(unsigned long)audit->free_blocks);
            else
                snprintf(line,sizeof(line),DOLLY_FORMAT(VET4_FREE_FLAGS_FMT,"HFS free blocks: primary MDB %lu, bitmap %lu; audit flags 0x%08lX."),
                         (unsigned long)audit->recorded_free_blocks,(unsigned long)audit->free_blocks,
                         (unsigned long)audit->issues);
            const int count_mismatch=audit->recorded_free_blocks!=audit->free_blocks ||
                (view && !signature && !erased && result.detail.repair.previous_alternate!=audit->free_blocks);
            add_line(v,count_mismatch?DOLLY_VET_ISSUE:DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
        }
        if(!view && status!=DOLLY_HFS_AUDIT_OK && why)
            add_line(v,DOLLY_VET_ISSUE,DOLLY_VET_NO_BLOCK,why);
        v->hfs_repair_available=v->repair_available=file_repair && view && v->source_lock;
        v->hfs_repair_issue=view?audit->issues:0;
        if(view && file_repair && !partition && v->source_lock && !v->stop_now) {
            HfsFileMdbEdit *snapshot=calloc(2,sizeof(*snapshot));
            if(snapshot && hfs_collect_edits(source,view,bytes,&result.detail.repair,snapshot)) {
                v->hfs_flat_edits=snapshot;
                if(leaf_header || extent_copy || index_copy)
                    v->result=leaf_header?"Verified HFS B-tree leaf header repair available":
                              extent_copy?"Verified HFS Extents Overflow index repair available":
                                          "Verified HFS catalog index repair available";
            } else if(snapshot &&
                      hfs_snapshot_projected_copy(source,view,bytes,&result.detail.repair,snapshot)) {
                v->hfs_flat_edits=snapshot;
                v->hfs_flat_copy_only=1;
            } else {
                free(snapshot);
                v->hfs_repair_available=v->repair_available=0;
            }
        }
        if(view && partition && !v->stop_now &&
           hfs_collect_edits(source,view,bytes,&result.detail.repair,partition->edits)) {
            partition->audit=*audit;
            v->hfs_repair_available=v->repair_available=1;
            v->result=leaf_header?"Verified HFS B-tree leaf header repair available":
                      extent_copy?"Verified HFS Extents Overflow index repair available":
                      index_copy?"Verified HFS catalog index repair available":
                      valence?"Verified HFS directory item count repair available":
                      node_map?"Verified HFS B-tree node map repair available":
                      (backlink || forward)?"Verified HFS leaf link repair available":
                      bitmap?"Verified HFS bitmap repair available":"Verified HFS MDB repair available";
        } else if(view && partition && AslBase && !v->stop_now &&
                  hfs_snapshot_projected_copy(source,view,bytes,&result.detail.repair,partition->edits)) {
            partition->audit=*audit;
            partition->projected_copy_only=1;
            v->hfs_repair_available=v->repair_available=1;
            v->result=DOLLY_TEXT(VET4_COPY_ONLY);
        } else if(view && !file_repair)
            v->result=DOLLY_TEXT(VET4_PART_NO_WRITE);
        else if(view && !v->repair_available)
            v->result=erased?"Erased HFS MDB; repair unavailable":
                signature?"Damaged HFS signature; repair unavailable":
                extent_copy?"HFS Extents Overflow index damaged; repair unavailable":
                leaf_header?"HFS B-tree leaf header damaged; repair unavailable":
                                "Incorrect HFS free-block count; repair unavailable";
    } else if(v->stop_now) {
        v->result=DOLLY_TEXT(VET_STOPPED_LOG);
        v->result_level=DOLLY_VET_INFO;
    } else {
        const char *failure=why?why:status==DOLLY_HFS_AUDIT_NOT_STANDARD?
            DOLLY_TEXT(VET4_BAD_MDB):
            status==DOLLY_HFS_AUDIT_READ_ERROR?
            DOLLY_TEXT(VET4_READ_ERROR):DOLLY_TEXT(VET4_BAD_EXTENT);
        add_line(v,DOLLY_VET_ISSUE,DOLLY_VET_NO_BLOCK,failure);
        v->result_level=DOLLY_VET_ISSUE;
    }
    if(!view && status==DOLLY_HFS_AUDIT_OK && !v->stop_now) {
        DollyHfsPluginResult graph;
        const char *why_graph=dolly_amiga_hfs_call(&hfs,DOLLY_HFS_OP_AUDIT_CATALOG_ORDER,
                                                  guarded,0,bytes,0,&graph);
        if(!why_graph && graph.audit_status==DOLLY_HFS_AUDIT_OK)
            add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,"HFS catalog relationships and supported key order verified.");
        else if(!v->stop_now) {
            const int issue=graph.audit_status==DOLLY_HFS_AUDIT_ISSUES;
            const char *detail=why_graph?why_graph:DOLLY_TEXT(HFS_DIAG_GRAPH_INCOMPLETE);
            if(graph.bad_cnid)snprintf(line,sizeof(line),"CNID %lu: %s",(unsigned long)graph.bad_cnid,detail);
            else snprintf(line,sizeof(line),"%s",detail);
            add_line(v,issue?DOLLY_VET_ISSUE:DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,line);
            v->result=issue?"HFS catalog issues found; no writes":
                graph.detail.catalog_graph_status==DOLLY_HFS_GRAPH_ORDER_INCOMPLETE?
                "HFS catalog relationships verified; key-order check incomplete":
                "HFS catalog check incomplete";
            v->result_level=issue?DOLLY_VET_ISSUE:DOLLY_VET_LIMIT;
        } else {
            v->result=DOLLY_TEXT(VET_STOPPED_LOG);
            v->result_level=DOLLY_VET_INFO;
        }
    }
    if(!view && status==DOLLY_HFS_AUDIT_OK && !v->stop_now) {
        DollyHfsPluginResult index;
        const char *why_index=dolly_amiga_hfs_call(&hfs,DOLLY_HFS_OP_AUDIT_EXTENT_INDEX,
                                                  guarded,0,bytes,0,&index);
        if(!v->stop_now && !why_index && index.audit_status==DOLLY_HFS_AUDIT_OK)
            add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,"HFS Extents Overflow index and key order verified.");
        else if(!v->stop_now) {
            const int issue=index.audit_status==DOLLY_HFS_AUDIT_ISSUES;
            add_line(v,issue?DOLLY_VET_ISSUE:DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,
                why_index?why_index:DOLLY_TEXT(HFS_DIAG_EXT_INDEX_INCOMPLETE));
            if(issue || v->result_level!=DOLLY_VET_ISSUE) {
                v->result=issue?"HFS Extents Overflow index issues found; no writes":
                                "HFS Extents Overflow index check incomplete";
                v->result_level=issue?DOLLY_VET_ISSUE:DOLLY_VET_LIMIT;
            }
        } else {
            v->result=DOLLY_TEXT(VET_STOPPED_LOG);
            v->result_level=DOLLY_VET_INFO;
        }
    }
    if(file_repair && !partition && AslBase && bytes<=INT32_MAX && !v->stop_now &&
       v->source_lock && status!=DOLLY_HFS_AUDIT_INVALID_SPAN &&
       status!=DOLLY_HFS_AUDIT_NOT_STANDARD) {
        v->hfs_thread_restore_available=1;
        v->repair_available=1;
    }
    dolly_amiga_hfs_close(&hfs);
    dolly_block_close(guarded);
}

typedef struct VetHfsPartition {
    DollyBlockSource *disk;
    uint64_t start,length;
    DollySurfaceScan *scan;
} VetHfsPartition;

static DollyBlockReadResult read_hfs_partition(void *context,uint64_t offset,void *data,size_t bytes) {
    const VetHfsPartition *p=context;
    if(offset>p->length || (uint64_t)bytes>p->length-offset)
        return (DollyBlockReadResult){DOLLY_BLOCK_ERANGE,0};
    return p->scan?audit_device_absolute_read(p->scan,p->start+offset,data,bytes):
        dolly_block_read(p->disk,p->start+offset,data,bytes);
}

/* Present the exact PART extent at offset zero. This also keeps alternate
 * MDB recovery probes from inspecting the end of the enclosing disk. The
 * plugin's projected repair is read-only and never enables raw writes. */
static int audit_partition_hfs(VetWindow *v,DollyBlockSource *disk,uint64_t start,uint64_t length,
                               uint32_t dos_type,uint64_t disk_capacity) {
    const uint64_t capacity=dolly_block_size(disk);
    if(!length || (start%512u) || (length%512u) || start>capacity || length>capacity-start)
        return 0;
    VetHfsPartition range={disk,start,length,NULL};
    DollyBlockSource *volume=NULL;
    if(dolly_block_open_backend(length,read_hfs_partition,audit_device_no_close,&range,&volume)
            !=DOLLY_BLOCK_OK)return 0;
    /* The RDB tag is only a hint: the plugin still checks every HFS
     * claim. It lets us report damaged metadata even without an MDB magic. */
    const int found=dos_type==UINT32_C(0x48465300) || disk_vet_can_audit_hfs(volume,length);
    if(found) {
        HfsPartitionRepair *partition=NULL;
        if(v->vet_selected && v->vet_selected->kind==DOLLY_ENDPOINT_PARTITION &&
           start && v->vet_selected->selected_rdb_dos_type==dos_type &&
           dos_type==UINT32_C(0x48465300)) {
            partition=calloc(1,sizeof(*partition));
            if(partition) {
                partition->start=start;partition->length=length;
                partition->capacity=disk_capacity;partition->dos_type=dos_type;
            }
        }
        audit_flat_hfs(v,volume,length,partition,0);
        if(partition && !v->hfs_repair_available) {free(partition);partition=NULL;}
        v->hfs_partition_repair=partition;
    }
    dolly_block_close(volume);
    return found;
}

/* Compare only the selected entry while revalidating the whole map.
 * The native reader also checks the chosen device's mount guard. */
static int hfs_apm_audit_selection_matches(DollyBlockSource *disk,uint64_t size,
                                          const DollyAppleVolume *chosen,DollyAppleMap *map) {
    if(dolly_apple_map_candidates(disk,0,size,map)!=DOLLY_APPLE_APM)return 0;
    for(unsigned i=0;i<map->count;++i) {
        const DollyAppleVolume *p=&map->volumes[i];
        if(p->entry==chosen->entry)
            return p->offset==chosen->offset && p->bytes==chosen->bytes &&
                p->partition_bytes==chosen->partition_bytes && p->media==chosen->media &&
                !strcmp(p->name,chosen->name);
    }
    return 0;
}

static int hfs_apm_write_map_safe(DollyBlockSource *,const HfsPartitionRepair *);

static int audit_apm_hfs(VetWindow *v,DollyBlockSource *disk,uint64_t size,DollySurfaceScan *scan) {
    const DollyAppleMedia media=dolly_apple_map_candidates(disk,0,size,NULL);
    if(media==DOLLY_APPLE_UNKNOWN || media==DOLLY_APPLE_UNREADABLE)return 0;
    v->result="Apple Partition Map audit incomplete";
    v->result_level=DOLLY_VET_LIMIT;
    DollyAppleMap *map=NULL;
    DollyBlockSource *volume=NULL;
    int selected=-1;
    char line[160];
    if(media!=DOLLY_APPLE_APM) {
        v->result_level=media==DOLLY_APPLE_INVALID?DOLLY_VET_ISSUE:DOLLY_VET_LIMIT;
        add_line(v,v->result_level,DOLLY_VET_NO_BLOCK,dolly_apple_media_name(media));
        return 1;
    }
    map=malloc(sizeof(*map));
    if(!map)goto memory;
    if(dolly_apple_map_candidates(disk,0,size,map)!=DOLLY_APPLE_APM) {
        v->result_level=DOLLY_VET_ISSUE;
        add_line(v,DOLLY_VET_ISSUE,DOLLY_VET_NO_BLOCK,"Apple Partition Map could not be rechecked.");
        goto done;
    }
    if(!map->count) {
        v->result="No Apple_HFS partitions in this map";
        add_line(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,v->result);
        goto done;
    }
    selected=pick_apple_rows(v,NULL,map,"Scan",0);
    if(selected<0 || (unsigned)selected>=map->count) {
        v->result=selected==-1?"Apple partition audit cancelled":"Cannot open the partition picker";
        v->result_level=selected==-1?DOLLY_VET_INFO:DOLLY_VET_ISSUE;
        goto done;
    }
    const DollyAppleVolume chosen=map->volumes[(unsigned)selected],*part=&chosen;
    if(scan && !dolly_amiga_guard_read(&scan->mount_guard,v->w,&scan->device,part->offset,part->bytes,0)) {
        v->result="Cannot isolate the selected Apple partition for audit";
        v->result_level=DOLLY_VET_ISSUE;
        goto done;
    }
    if(v->vet_selected && !hfs_apm_audit_selection_matches(disk,size,part,map)) {
        v->result="Apple partition changed before audit";
        v->result_level=DOLLY_VET_ISSUE;
        goto done;
    }
    snprintf(line,sizeof(line),"Apple Partition Map: #%lu %.32s (read-only audit).",
             (unsigned long)part->entry,part->name[0]?part->name:"(unnamed)");
    add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
    if(dolly_apple_media_is_volume(part->media) && part->media!=DOLLY_APPLE_HFS) {
        v->result="HFS+/X recognized; audit supports HFS Standard only";
        goto done;
    }
    VetHfsPartition range={disk,part->offset,part->bytes,NULL};
    if(part->offset>size || part->bytes>size-part->offset ||
       dolly_block_open_backend(part->bytes,read_hfs_partition,audit_device_no_close,&range,&volume)
            !=DOLLY_BLOCK_OK) {
        v->result_level=DOLLY_VET_ISSUE;
        add_line(v,DOLLY_VET_ISSUE,DOLLY_VET_NO_BLOCK,"Cannot open the bounded Apple partition reader.");
        goto done;
    }
    HfsPartitionRepair *plan=NULL;
    if((v->vet_selected || v->source_lock) && part->bytes<=INT32_MAX &&
       dolly_apple_map_classic_target(disk,size,part->entry,part->offset,
                                     part->bytes,part->partition_bytes)) {
        plan=calloc(1,sizeof(*plan));
        if(plan) {
            plan->start=part->offset;plan->length=part->bytes;plan->capacity=size;
            plan->apm_entry=part->entry;plan->apm_partition_bytes=part->partition_bytes;
            plan->apm_copy_only=!hfs_apm_write_map_safe(disk,plan);
        }
    }
    audit_flat_hfs(v,volume,part->bytes,plan,0);
    if(v->vet_selected && !v->stop_now &&
       (!hfs_apm_audit_selection_matches(disk,size,part,map) ||
        (scan && !dolly_amiga_read_guard_check(scan->mount_guard)))) {
        v->result="Apple partition changed during audit";
        v->result_level=DOLLY_VET_ISSUE;
        v->hfs_repair_available=v->repair_available=v->reached_end=0;
    }
    if(plan && !v->hfs_repair_available) {free(plan);plan=NULL;}
    if(plan && plan->apm_copy_only) {
        v->result=AslBase?"Verified HFS repair available as a copy only":
                          "Verified HFS repair needs ASL to save a copy";
        add_line(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,
                 "An overlapping or unsupported secondary map prevents in-place repair.");
        if(!AslBase)v->hfs_repair_available=v->repair_available=0;
    }
    if(v->vet_selected)v->hfs_partition_repair=plan;
    else v->hfs_apm_repair=plan;
    dolly_block_close(volume);
    goto done;
memory:
    add_line(v,DOLLY_VET_LIMIT,DOLLY_VET_NO_BLOCK,"Not enough memory to list the Apple partitions.");
done:
    free(map);
    return 1;
}

static int hfs_open_apm_scope(DollyBlockSource *disk,uint64_t size,const HfsPartitionRepair *plan,
                              VetHfsPartition *range,DollyBlockSource **volume) {
    if(size!=plan->capacity ||
       !dolly_apple_map_classic_target(disk,size,plan->apm_entry,plan->start,
                                     plan->length,plan->apm_partition_bytes))return 0;
    *range=(VetHfsPartition){disk,plan->start,plan->length,NULL};
    return dolly_block_open_backend(plan->length,read_hfs_partition,audit_device_no_close,
                                    range,volume)==DOLLY_BLOCK_OK;
}

/* Re-read the map through the very same device session used for repair. */
static int hfs_repair_partition_matches(const VetWindow *v,const DollySurfaceScan *scan) {
    const HfsPartitionRepair *plan=v->hfs_partition_repair;
    const DollyEndpoint *ep=v->vet_selected;
    char driver[DOLLY_PHYS_DRIVER_LEN];
    ULONG unit=0;
    const char *tail=dolly_amiga_parse_unit(ep->path,driver,sizeof(driver),&unit);
    if(plan->apm_entry) {
        return tail && !*tail && ep->kind==DOLLY_ENDPOINT_UNIT && scan->source &&
            scan->outside_range==DOLLY_RANGE_STRICT && scan->sector_bytes==512u &&
            !scan->first_lba && scan->total==plan->capacity/512u &&
            !strcmp(driver,scan->device.driver) && unit==scan->device.unit &&
            dolly_apple_map_classic_target(scan->source,plan->capacity,plan->apm_entry,
                                           plan->start,plan->length,plan->apm_partition_bytes);
    }
    if(!tail || strncmp(tail," / ",3) || !tail[3] || !scan->source ||
       !scan->is_rdb_partition || scan->rdb_overlaps_reserved ||
       scan->outside_range!=DOLLY_RANGE_STRICT || scan->sector_bytes!=512u ||
       scan->geometry.block_count!=plan->capacity/512u || scan->rdb_dos_type!=plan->dos_type ||
       scan->first_lba!=plan->start/512u || scan->total!=plan->length/512u ||
       strcmp(driver,scan->device.driver) || unit!=scan->device.unit)return 0;
    DollyRdb *map=malloc(sizeof(*map));
    if(!map)return 0;
    int match=dolly_rdb_scan(scan->source,0,512u,DOLLY_RDB_PLACEMENT_MAX_SECTORS,map)==DOLLY_RDB_OK &&
        ep->partition<map->partition_count;
    if(match) {
        const DollyPartition *part=&map->partitions[ep->partition];
        match=!strcmp(part->name,tail+3) && part->dos_type==plan->dos_type &&
            part->start_bytes==plan->start && part->length_bytes==plan->length &&
            part->block_size_longwords==128u && part->sectors_per_block==1u && !part->sector_origin;
        const uint64_t end=plan->start+plan->length;
        for(unsigned i=0;match && i<map->partition_count;++i) {
            const DollyPartition *other=&map->partitions[i];
            if(i!=ep->partition && other->start_bytes<end &&
                (other->start_bytes>=plan->start || other->length_bytes>plan->start-other->start_bytes))
                match=0;
        }
    }
    free(map);
    return match;
}

/* The APM is checked separately. Accept only simple MBR primary ranges
 * proven disjoint. RDB ownership and reserved-sector conflicts are not
 * qualified on combined APM/RDB media yet. */
static int hfs_apm_write_map_safe(DollyBlockSource *disk,const HfsPartitionRepair *plan) {
    unsigned char first[512];
    if(dolly_block_size(disk)!=plan->capacity ||
       dolly_block_read(disk,0,first,sizeof(first)).status!=DOLLY_BLOCK_OK ||
       !dolly_apm_mbr_disjoint(first,plan->capacity,plan->start,plan->length))return 0;
    DollyRdb *map=malloc(sizeof(*map));
    if(!map)return 0;
    const int safe=dolly_rdb_scan(disk,0,512u,DOLLY_RDB_PLACEMENT_MAX_SECTORS,map)==DOLLY_RDB_NOT_FOUND;
    free(map);
    return safe;
}

static int hfs_same_repair_counts(const DollyHfsAudit *a,const DollyHfsAudit *b) {
    return a->issues==b->issues && a->free_blocks==b->free_blocks &&
           a->allocated_blocks==b->allocated_blocks && a->claimed_free_blocks==b->claimed_free_blocks;
}

static unsigned hfs_recheck_edits(const HfsPartitionRepair *plan,DollyBlockSource *source,
                                  const DollyHfsPluginResult *result,HfsFileMdbEdit edits[2]) {
    if(plan->projected_copy_only || !hfs_same_repair_counts(&result->detail.repair.audit,&plan->audit))return 0;
    const unsigned pending=hfs_collect_edits(source,result->view,plan->length,&result->detail.repair,edits);
    return pending && dolly_hfs_same_edits(edits,plan->edits)?pending:0;
}

static int hfs_recheck_copy(const HfsPartitionRepair *plan,DollyBlockSource *source,
                           const DollyHfsPluginResult *result,HfsFileMdbEdit edits[2]) {
    if(!plan->projected_copy_only)return hfs_recheck_edits(plan,source,result,edits)!=0;
    return hfs_same_repair_counts(&result->detail.repair.audit,&plan->audit) &&
           hfs_snapshot_projected_copy(source,result->view,plan->length,&result->detail.repair,edits) &&
           dolly_hfs_same_edits(edits,plan->edits);
}

typedef struct VetHfsCommit {
    VetWindow *vet;
    DollySurfaceScan *scan;
    DollyAmigaWriteTarget *writer;
    DollyMountList *before,*scratch;
    DollyBlockSource *volume;
    DollyAmigaHfs *hfs;
    DollyHfsPluginResult *result;
} VetHfsCommit;

static int hfs_commit_safe(void *context,int restoring) {
    VetHfsCommit *c=context;
    const HfsPartitionRepair *plan=c->vet->hfs_partition_repair;
    const int recheck=restoring || hfs_reviewed_tree_edit(plan->audit.issues);
    const HfsFileMdbEdit *edited=&plan->edits[1];
    if(edited->witness_offset) {
        unsigned char check[HFS_MDB_SECTOR];
        if(!c->volume || dolly_block_read(c->volume,edited->witness_offset,check,sizeof(check)).status!=DOLLY_BLOCK_OK ||
           memcmp(check,edited->witness,sizeof(check)))return 0;
    }
    return (!recheck || (hfs_repair_partition_matches(c->vet,c->scan) &&
        (!plan->apm_entry || hfs_apm_write_map_safe(c->scan->source,plan)))) &&
        dolly_amiga_mounted_extents(&c->scan->device,c->writer->start,c->writer->length,1,c->scratch) &&
        dolly_hfs_mount_still_offline(c->before,c->scratch);
}

static DollyBlockWriteStatus hfs_commit_write(void *context,uint64_t offset,const unsigned char *data) {
    VetHfsCommit *c=context;
    return dolly_amiga_write_batch(c->writer,offset,data,HFS_MDB_SECTOR,1);
}

static int hfs_verify_edited_tree(DollyAmigaHfs *hfs,DollyBlockSource *source,uint64_t size,
                                   unsigned issue,DollyHfsPluginResult *result) {
    if(!hfs_reviewed_tree_edit(issue))return 1;
    return !dolly_amiga_hfs_call(hfs,DOLLY_HFS_OP_AUDIT_CATALOG_ORDER,source,0,size,0,result) &&
           result->audit_status==DOLLY_HFS_AUDIT_OK &&
           !dolly_amiga_hfs_call(hfs,DOLLY_HFS_OP_AUDIT_EXTENT_INDEX,source,0,size,0,result) &&
           result->audit_status==DOLLY_HFS_AUDIT_OK &&
           ((!hfs_leaf_header_repair(issue) && issue!=DOLLY_HFS_INDEX_COPY_REPAIR) ||
            !dolly_amiga_hfs_call(hfs,DOLLY_HFS_OP_VERIFY_NODE_MAPS,source,0,size,0,result));
}

static int hfs_commit_audit(void *context) {
    VetHfsCommit *c=context;
    const HfsPartitionRepair *plan=c->vet->hfs_partition_repair;
    const int tree=hfs_reviewed_tree_edit(plan->audit.issues);
    if((plan->apm_entry || tree) && !hfs_repair_partition_matches(c->vet,c->scan))return 0;
    if(plan->apm_entry && !hfs_apm_write_map_safe(c->scan->source,plan))return 0;
    if(dolly_amiga_hfs_call(c->hfs,DOLLY_HFS_OP_AUDIT,c->volume,0,plan->length,0,c->result) ||
       c->result->audit_status!=DOLLY_HFS_AUDIT_OK || !c->result->detail.audit.ownership_scanned ||
       c->result->detail.audit.free_blocks!=plan->audit.free_blocks ||
       c->result->detail.audit.allocated_blocks!=plan->audit.allocated_blocks)return 0;
    return hfs_verify_edited_tree(c->hfs,c->volume,plan->length,plan->audit.issues,c->result);
}

static int run_hfs_partition_repair(VetWindow *v,DollyWarnings *review) {
    const HfsPartitionRepair *plan=v->hfs_partition_repair;
    DollySurfaceScan scan={0};
    DollyWarnings warnings={0};
    DollyAmigaWriteTarget writer={0};
    DollyBlockSource *volume=NULL;
    VetHfsPartition range={NULL,plan->start,plan->length,NULL};
    DollyAmigaHfs hfs={0};
    DollyHfsPluginResult result;
    HfsFileMdbEdit *edits=NULL;
    DollyMountList *mounts=NULL,*scratch=NULL;
    unsigned attempted=0,pending=0;
    int offer_copy=0,locked=0;
    const char *why="Could not open the selected partition for bounded writing.";
    char message[192];

    if(!dolly_surface_open_hfs_io(&scan,v->vet_selected,v->w,&warnings,&writer)) {
        if(scan.failure)why=scan.failure;
        offer_copy=1;
        goto done;
    }
    if(warnings.count) {
        if(!dolly_warnings_prepend_kept(&warnings,review)) {
            why="Could not collect all HFS repair warnings.";
            goto done;
        }
        if(!dolly_warnings_review(v->w,&warnings))goto cancelled;
    }
    dolly_warnings_clear(review);
    why=plan->apm_entry?"The selected Apple partition changed or is no longer supported.":
        "The selected RDB partition changed, overlaps another partition, or is no longer supported.";
    if(writer.capacity!=plan->capacity || !hfs_repair_partition_matches(v,&scan))goto done;
    if(plan->apm_entry) {
        if(writer.start || writer.length!=writer.capacity || plan->start>writer.capacity ||
           plan->length>writer.capacity-plan->start)goto done;
        why="The secondary partition map overlaps or cannot be verified. No sectors were written.";
        if(!hfs_apm_write_map_safe(scan.source,plan)){offer_copy=1;goto done;}
        /* Qualify the entire disk for reads, but never give the commit
         * helper a whole-device write extent. */
        writer.start=plan->start;
        writer.length=plan->length;
    } else if(writer.start!=plan->start || writer.length!=plan->length)goto done;
    mounts=calloc(1,sizeof(*mounts));scratch=malloc(sizeof(*scratch));edits=calloc(2,sizeof(*edits));
    why="Could not verify access to the selected HFS partition.";
    if(!mounts || !scratch || !edits ||
       !dolly_amiga_mounted_extents(&scan.device,writer.start,writer.length,1,mounts) ||
       mounts->count>1)goto done;
    switch(dolly_hfs_acquire_mount(&scan.device,writer.start,writer.length,mounts,scratch,&locked)) {
    case DOLLY_HFS_MOUNT_READY: break;
    case DOLLY_HFS_MOUNT_UNCERTAIN: goto done;
    case DOLLY_HFS_MOUNT_INHIBIT_REFUSED:
        why="Could not inhibit the mounted volume. No sectors were written.";goto done;
    case DOLLY_HFS_MOUNT_STILL_VISIBLE:
        why="Could not verify that the volume went offline. No sectors were written.";goto done;
    }
    VetHfsCommit commit={v,&scan,&writer,mounts,scratch,NULL,&hfs,&result};
    range.scan=&scan;
    why="The selected HFS metadata or partition changed. Run Disk Vet again.";
    if(!hfs_commit_safe(&commit,0) ||
       dolly_block_open_backend(plan->length,read_hfs_partition,audit_device_no_close,&range,&volume)
            !=DOLLY_BLOCK_OK)goto done;
    why=dolly_amiga_hfs_call(&hfs,DOLLY_HFS_OP_REPAIR_TREE_HEADER,volume,0,plan->length,0,&result);
    if(why)goto done;
    why="The verified HFS repair or partition changed. Run Disk Vet again.";
    if(!(pending=hfs_recheck_edits(plan,volume,&result,edits)) ||
       !hfs_repair_partition_matches(v,&scan) ||
       (plan->apm_entry && !hfs_apm_write_map_safe(scan.source,plan)))goto done;
    dolly_amiga_hfs_close(&hfs);
    why="The driver rejected CMD_UPDATE. No sectors were written.";
    if(!dolly_amiga_write_target_update(&writer)){offer_copy=1;goto done;}
    why="The verified HFS metadata sectors changed before repair.";
    for(unsigned i=0;i<2;++i) {
        unsigned char actual[HFS_MDB_SECTOR];
        if(dolly_block_read(volume,edits[i].offset,actual,sizeof(actual)).status!=DOLLY_BLOCK_OK ||
           memcmp(actual,edits[i].before,sizeof(actual)))goto done;
    }
    commit.volume=volume;
    const DollyHfsMdbIo io={&commit,hfs_commit_safe,hfs_commit_write,hfs_commit_audit};
    switch(dolly_hfs_commit_mdb(&io,edits,pending)) {
    case DOLLY_HFS_MDB_BLOCKED:
        why=DOLLY_TEXT(VET7_BLOCKED);break;
    case DOLLY_HFS_MDB_WRITE_REJECTED:
        why=DOLLY_TEXT(VET7_REJECTED);offer_copy=1;break;
    case DOLLY_HFS_MDB_VERIFIED: why=NULL;attempted=1;break;
    case DOLLY_HFS_MDB_ROLLED_BACK:
        why=DOLLY_TEXT(VET7_PART_ROLLBACK);attempted=1;break;
    case DOLLY_HFS_MDB_RECOVERY_REQUIRED:
        why=DOLLY_TEXT(VET7_PART_RECHECK);attempted=1;break;
    }
    goto done;
cancelled:
    why=DOLLY_TEXT(VET7_CANCEL);
done:
    dolly_warnings_clear(review);
    if(locked && !dolly_amiga_inhibit_mount(&mounts->entries[0],0)) {
        why=why?DOLLY_TEXT(VET7_INHIBIT_RECHECK):
                DOLLY_TEXT(VET7_INHIBIT_VERIFIED);
        offer_copy=0;
    }
    if(why)snprintf(message,sizeof(message),"%s",why);
    dolly_amiga_hfs_close(&hfs);
    dolly_block_close(volume);
    dolly_surface_close(&scan);
    dolly_surface_log_clear(&scan.log);
    dolly_warnings_clear(&warnings);
    free(mounts);free(scratch);free(edits);
    if(attempted) {
        v->hfs_repair_available=v->repair_available=0;
        (void)layout(v);
    }
    v->result=why?DOLLY_TEXT(VET7_PART_INCOMPLETE):DOLLY_TEXT(VET7_PART_VERIFIED);
    v->result_level=why?DOLLY_VET_ISSUE:DOLLY_VET_INFO;
    add_line(v,v->result_level,DOLLY_VET_NO_BLOCK,why?message:v->result);
    draw(v,0);
    if(v->w && !v->close_now)
        dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET_TITLE_HFS_IN_PLACE),
                                 why?message:v->result,"OK",NULL,NULL);
    return offer_copy && AslBase;
}

static void run_hfs_repair_copy(VetWindow *v,DollyWarnings *review) {
    const HfsPartitionRepair *partition=v->hfs_partition_repair;
    const HfsPartitionRepair *apm=v->hfs_apm_repair,*snapshot=apm?apm:partition;
    DollySurfaceScan scan={0};
    VetHfsPartition range={0};
    HfsFileMdbEdit *edits=NULL;
    BPTR lock=partition?0:DupLock(v->source_lock),f=lock?OpenFromLock(lock):0,drawer=0;
    if(lock && !f)UnLock(lock);
    DollyAmigaDiagnosticFile reader={0};
    DollyBlockSource *disk=NULL,*source=NULL,*guarded=NULL,*view=NULL,*staged=NULL;
    DollyRawOutput *output=NULL;
    DollyAmigaHfs hfs={0};
    DollyHfsPluginResult result;
    DollyHfsFreeCountRepair repair;
    VetHfsRead reads={v,NULL,read_hfs_blocks},verify={v,NULL,dolly_amiga_raw_output_read};
    unsigned char *buffer=NULL;
    uint64_t size=0;
    char name[256],path[256],message[210],details[490];
    const char *why="Could not reopen the flat HFS image read-only.";
    if(partition) {
        drawer=choose_image_copy_window(review->retained_window?review->retained_window:v->w,
                                        name,path,"Save repaired HFS image","repaired.hfv");
        if(!drawer)return;
    }
    v->repair_requested=0;v->stop_now=0;v->running=1;v->reached_end=0;v->repair_phase=1;
    v->result="Checking HFS allocation ownership";
    if(!layout(v)){why="Could not display repair progress.";goto done;}
    notify_parent(v,0);
    if(partition) {
        why="Could not reopen or isolate the same HFS partition for a read-only copy.";
        const unsigned previous=review->count;
        if(!dolly_surface_open(&scan,v->vet_selected,v->w,DOLLY_IO_SOURCE,0,review))goto done;
        if(review->count!=previous && !dolly_warnings_review(v->w,review)) {
            why="HFS repair cancelled; no file was written.";
            goto done;
        }
        if(!hfs_repair_partition_matches(v,&scan) ||
           !dolly_amiga_guard_read(&scan.mount_guard,v->w,&scan.device,
                                 partition->start,partition->length,drawer))goto done;
        size=partition->length;
        range=(VetHfsPartition){scan.source,partition->start,size,&scan};
        if(dolly_block_open_backend(size,read_hfs_partition,audit_device_no_close,&range,&source)
                !=DOLLY_BLOCK_OK)goto done;
    } else if(apm) {
        why="The APM selection no longer matches the original image.";
        if(!f || dolly_amiga_diagnostic_open(&reader,f,&disk,&size)!=DOLLY_BLOCK_OK ||
           !hfs_open_apm_scope(disk,size,apm,&range,&source))goto done;
        size=apm->length;
    } else if(!f || dolly_amiga_diagnostic_open(&reader,f,&source,&size)!=DOLLY_BLOCK_OK ||
              !disk_vet_can_audit_hfs(source,size))goto done;
    reads.context=source;
    why="Could not open the guarded HFS reader.";
    if(dolly_block_open_backend(size,read_hfs_vet,audit_device_no_close,&reads,&guarded)!=DOLLY_BLOCK_OK)
        goto done;
    why=dolly_amiga_hfs_call(&hfs,DOLLY_HFS_OP_REPAIR_TREE_HEADER,guarded,0,size,0,&result);
    if(why)goto done;
    view=result.view;
    if(snapshot) {
        why="The HFS partition or the verified repair changed. No file was written.";
        edits=calloc(2,sizeof(*edits));
        if(!edits || !hfs_recheck_copy(snapshot,guarded,&result,edits))goto done;
    }
    repair=result.detail.repair;
    if(!snapshot) {
        why="The reviewed HFS repair changed. No file was written.";
        edits=calloc(2,sizeof(*edits));
        if(!edits || !v->hfs_flat_edits || v->hfs_repair_issue!=repair.audit.issues ||
           !(v->hfs_flat_copy_only?
             hfs_snapshot_projected_copy(guarded,view,size,&repair,edits):
             hfs_collect_edits(guarded,view,size,&repair,edits)) ||
           !dolly_hfs_same_edits(edits,v->hfs_flat_edits))goto done;
    }
    why="HFS repair cancelled; no file was written.";
    if(v->stop_now || !v->w ||
       (!drawer && !(drawer=choose_image_copy_window(
            review->retained_window?review->retained_window:v->w,
            name,path,"Save repaired HFS image","repaired.hfv"))))goto done;
    if(hfs_leaf_header_repair(repair.audit.issues))
        snprintf(message,sizeof(message),"Correct one verified HFS B-tree leaf header field in a new FileDisk? The original stays read-only.");
    else if(repair.audit.issues==DOLLY_HFS_EXTENT_INDEX_COPY_REPAIR)
        snprintf(message,sizeof(message),"Correct one verified HFS Extents Overflow index key in a new FileDisk? The original stays read-only.");
    else if(repair.audit.issues==DOLLY_HFS_INDEX_COPY_REPAIR)
        snprintf(message,sizeof(message),"Correct one verified HFS catalog index key in a new FileDisk? The original stays read-only.");
    else if(hfs_thread_copy_repair(repair.audit.issues))
        snprintf(message,sizeof(message),"Reconstruct one verified HFS catalog thread in a new FileDisk? The original stays read-only.");
    else if(repair.audit.issues==DOLLY_HFS_DIR_VALENCE_REPAIR)
        snprintf(message,sizeof(message),"Correct one verified HFS directory item count in the new FileDisk? The original stays read-only.");
    else if(repair.audit.issues==DOLLY_HFS_NODE_MAP_REPAIR)
        snprintf(message,sizeof(message),
            "Mark only verified HFS B-tree nodes used in the new FileDisk? The original stays read-only.");
    else if(repair.audit.issues==DOLLY_HFS_LEAF_BACKLINK_REPAIR || repair.audit.issues==DOLLY_HFS_LEAF_FORWARD_REPAIR)
        snprintf(message,sizeof(message),
            "Repair a verified HFS B-tree leaf link in the new FileDisk? Only four bytes will change. "
            "The original stays read-only.");
    else if(repair.audit.issues==DOLLY_HFS_BITMAP_REPAIR)
        snprintf(message,sizeof(message),
            "Mark %lu verified used blocks in the new FileDisk? Only one bitmap sector will change. "
            "The original stays read-only.",(unsigned long)repair.audit.claimed_free_blocks);
    else if(repair.audit.issues==DOLLY_HFS_ERASED_PRIMARY)
        snprintf(message,sizeof(message),
            "Restore the erased primary MDB from the alternate into a new FileDisk?\n"
            "The alternate may contain an older System Folder choice. The original stays read-only.");
    else if(repair.audit.issues==DOLLY_HFS_ERASED_ALTERNATE)
        snprintf(message,sizeof(message),
            "Rebuild the erased alternate MDB from the verified primary in a new FileDisk?\n"
            "The primary MDB and original image stay unchanged.");
    else if(repair.audit.issues==DOLLY_HFS_BAD_ALTERNATE_SIGNATURE)
        snprintf(message,sizeof(message),
            "Restore only the alternate MDB signature in a new FileDisk?\n"
            "The primary MDB and original image stay unchanged.");
    else if(repair.audit.issues==DOLLY_HFS_SIGNATURE_PRESERVES_BLESSING)
        snprintf(message,sizeof(message),
            "Restore only the primary MDB signature in a new FileDisk?\n"
            "The primary's System Folder choice will be kept. The source stays read-only.");
    else if(repair.audit.issues==DOLLY_HFS_BAD_PRIMARY)
        snprintf(message,sizeof(message),
            "Restore the primary MDB signature from the matching alternate MDB?\n"
            "Only two bytes will change in the new FileDisk. The original stays read-only.");
    else
        snprintf(message,sizeof(message),
            "Free blocks: primary %lu, alternate %lu, verified bitmap %lu.\n"
            "Only these MDB counters will change in the new FileDisk. The original stays read-only.",
            (unsigned long)repair.audit.recorded_free_blocks,(unsigned long)repair.previous_alternate,
            (unsigned long)repair.audit.free_blocks);
    snprintf(details,sizeof(details),"%s\nDestination: %s",message,path);
    if(!dolly_warning_add(review,DOLLY_TEXT(VET_VERIFIED_HFS_REPAIR),details,DOLLY_TEXT(VET_WRITE_COPY))) {
        why="Could not collect the HFS copy confirmation.";
        goto done;
    }
    review->select_one=0;
    review->keep_window=0;
    if(!dolly_warnings_review(v->w,review) || v->stop_now)goto done;
    dolly_warnings_clear(review);
    why="Not enough memory to stage the HFS copy.";
    buffer=malloc(REPAIR_COPY_BATCH);
    if(!buffer)goto done;
    why=dolly_amiga_raw_output_open(&output,drawer,name,size,REPAIR_COPY_BATCH);
    if(why)goto done;
    v->result="Writing and verifying the repaired HFS copy";
    v->repair_phase=2;v->repair_size=size;v->repair_bytes=0;
    while(v->repair_bytes<size) {
        const uint64_t off=v->repair_bytes;
        const size_t n=size-off<REPAIR_COPY_BATCH?(size_t)(size-off):REPAIR_COPY_BATCH;
        pump(v);
        if(v->stop_now){why="HFS repair stopped; no final file was published.";goto done;}
        if(dolly_block_read(view,off,buffer,n).status!=DOLLY_BLOCK_OK ||
           dolly_amiga_raw_output_write(output,off,buffer,n,1)!=DOLLY_WRITE_VERIFIED) {
            why="Could not read the repair projection or verify the new HFS copy.";goto done;
        }
        v->repair_bytes+=n;
        draw(v,0);
    }
    v->repair_phase=3;v->result="Auditing the repaired HFS copy";
    verify.context=output;
    why="The staged HFS copy failed verification; no final file was published.";
    if(!dolly_amiga_raw_output_reopen_readonly(output) ||
       dolly_block_open_backend(size,read_hfs_vet,audit_device_no_close,&verify,&staged)!=DOLLY_BLOCK_OK ||
       dolly_amiga_hfs_call(&hfs,DOLLY_HFS_OP_AUDIT,staged,0,size,0,&result) ||
       result.audit_status!=DOLLY_HFS_AUDIT_OK || !result.detail.audit.ownership_scanned ||
       result.detail.audit.free_blocks!=repair.audit.free_blocks ||
       result.detail.audit.allocated_blocks!=repair.audit.allocated_blocks || v->stop_now)goto done;
    if((repair.audit.issues&(DOLLY_HFS_DIR_THREAD_COPY_REPAIR|DOLLY_HFS_FILE_THREAD_COPY_REPAIR|DOLLY_HFS_INDEX_COPY_REPAIR|
                             DOLLY_HFS_EXTENT_INDEX_COPY_REPAIR|DOLLY_HFS_LEAF_COUNT_COPY_REPAIR|DOLLY_HFS_LEAF_ANCHOR_COPY_REPAIR|DOLLY_HFS_TREE_HEADER_REPAIR)) &&
       (dolly_amiga_hfs_call(&hfs,DOLLY_HFS_OP_AUDIT_CATALOG_ORDER,staged,0,size,0,&result) ||
        result.audit_status!=DOLLY_HFS_AUDIT_OK || v->stop_now))goto done;
    if((hfs_thread_copy_repair(repair.audit.issues) || (repair.audit.issues&(DOLLY_HFS_INDEX_COPY_REPAIR|DOLLY_HFS_EXTENT_INDEX_COPY_REPAIR|DOLLY_HFS_LEAF_COUNT_COPY_REPAIR|DOLLY_HFS_LEAF_ANCHOR_COPY_REPAIR|DOLLY_HFS_TREE_HEADER_REPAIR))) &&
       (dolly_amiga_hfs_call(&hfs,DOLLY_HFS_OP_AUDIT_EXTENT_INDEX,staged,0,size,0,&result) ||
        result.audit_status!=DOLLY_HFS_AUDIT_OK || v->stop_now))goto done;
    if((hfs_leaf_header_repair(repair.audit.issues) || hfs_thread_copy_repair(repair.audit.issues)) &&
       (dolly_amiga_hfs_call(&hfs,DOLLY_HFS_OP_VERIFY_NODE_MAPS,staged,0,size,0,&result) ||
        v->stop_now))goto done;
    /* Read back the exact reviewed edit and guard sectors as well as the
     * semantic audit above. A clean but different result is not approved. */
    unsigned char checked[HFS_MDB_SECTOR];
    for(unsigned i=0;i<2;++i) {
        const HfsFileMdbEdit *e=&edits[i];
        if(!e->offset)continue; /* A single-sector projection uses only slot zero. */
        if(dolly_block_read(staged,e->offset,checked,sizeof(checked)).status!=DOLLY_BLOCK_OK ||
           memcmp(checked,e->after,sizeof(checked)) ||
           dolly_block_read(guarded,e->offset,checked,sizeof(checked)).status!=DOLLY_BLOCK_OK ||
           memcmp(checked,e->before,sizeof(checked)))goto done;
        if(e->witness_offset &&
           (dolly_block_read(staged,e->witness_offset,checked,sizeof(checked)).status!=DOLLY_BLOCK_OK ||
            memcmp(checked,e->witness,sizeof(checked)) ||
            dolly_block_read(guarded,e->witness_offset,checked,sizeof(checked)).status!=DOLLY_BLOCK_OK ||
            memcmp(checked,e->witness,sizeof(checked))))goto done;
    }
    dolly_block_close(staged);staged=NULL;
    if(partition && (!dolly_amiga_read_guard_check(scan.mount_guard) ||
       !hfs_repair_partition_matches(v,&scan))) {
        why="The source partition changed. No final file was published.";goto done;
    }
    if(apm && !dolly_apple_map_classic_target(disk,apm->capacity,apm->apm_entry,apm->start,
                                              apm->length,apm->apm_partition_bytes)) {
        why="The source Apple partition changed. No final file was published.";goto done;
    }
    why=dolly_amiga_raw_output_close(&output,1);
done:;
    dolly_warnings_clear(review);
    dolly_block_close(staged);
    const char *cleanup=dolly_amiga_raw_output_close(&output,0);
    if(cleanup)why=cleanup;
    if(drawer)UnLock(drawer);
    dolly_amiga_hfs_close(&hfs);
    dolly_block_close(guarded);
    dolly_block_close(source);
    dolly_block_close(disk);
    dolly_amiga_diagnostic_dispose(&reader);
    if(f)Close(f);
    dolly_surface_close(&scan);
    dolly_surface_log_clear(&scan.log);
    free(edits);free(buffer);
    v->repair_phase=0;
    if(!why)v->reached_end=1;
    v->result=why?DOLLY_TEXT(VET7_COPY_UNSAVED):DOLLY_TEXT(VET7_COPY_VERIFIED);
    add_line(v,why?DOLLY_VET_ISSUE:DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,why?why:v->result);
    finish_diagnostic_view(v,why?DOLLY_VET_ISSUE:DOLLY_VET_INFO);
    if(v->w && !v->close_now)
        vet_result_review(v->w,DOLLY_TEXT(VET_TITLE_HFS_COPY),v->result,why,NULL);
}
static int hfs_expected_mdb_edit(unsigned issue,unsigned index,unsigned *first,unsigned *limit) {
    *first=0;*limit=0;
    switch(issue) {
    case DOLLY_HFS_FREE_COUNT_DIFFERS: *first=34;*limit=36;break;
    case DOLLY_HFS_ERASED_PRIMARY: if(!index)*limit=HFS_MDB_DEFINED;break;
    case DOLLY_HFS_ERASED_ALTERNATE: if(index)*limit=HFS_MDB_DEFINED;break;
    case DOLLY_HFS_BAD_PRIMARY:
    case DOLLY_HFS_SIGNATURE_PRESERVES_BLESSING: if(!index)*limit=2;break;
    case DOLLY_HFS_BAD_ALTERNATE_SIGNATURE: if(index)*limit=2;break;
    default:return 0;
    }
    return 1;
}

static int hfs_file_mdb_read(BPTR file,uint64_t at,void *buffer) {
    return at<=INT32_MAX && Seek(file,(LONG)at,OFFSET_BEGINNING)>=0 &&
           Read(file,buffer,HFS_MDB_SECTOR)==HFS_MDB_SECTOR;
}

static int hfs_file_mdb_write(BPTR file,const HfsFileMdbEdit *edit,const unsigned char *data) {
    unsigned char checked[HFS_MDB_SECTOR];
    const unsigned length=edit->limit-edit->first;
    const uint64_t at=edit->offset+edit->first;
    return length && at<=INT32_MAX && Seek(file,(LONG)at,OFFSET_BEGINNING)>=0 &&
           Write(file,(APTR)(data+edit->first),length)==(LONG)length && Flush(file) &&
           hfs_file_mdb_read(file,edit->offset,checked) &&
           !memcmp(data,checked,sizeof(checked));
}

static int hfs_file_witness_matches(BPTR file,const HfsFileMdbEdit *edit) {
    unsigned char checked[HFS_MDB_SECTOR];
    return !edit->witness_offset || (hfs_file_mdb_read(file,edit->witness_offset,checked) &&
                                    !memcmp(checked,edit->witness,sizeof(checked)));
}

static int hfs_file_mdb_matches(BPTR file,const HfsFileMdbEdit *edit) {
    unsigned char checked[HFS_MDB_SECTOR];
    return hfs_file_mdb_read(file,edit->offset,checked) &&
           !memcmp(checked,edit->before,sizeof(checked));
}

static int hfs_file_can_write(VetWindow *v) {
    struct FileInfoBlock *fib=v->source_lock?AllocDosObject(DOS_FIB,NULL):NULL;
    const int ok=fib && Examine(v->source_lock,fib) && fib->fib_DirEntryType<0 &&
                 !(fib->fib_Protection&FIBF_WRITE);
    if(fib)FreeDosObject(DOS_FIB,fib);
    return ok;
}

static int hfs_same_file(BPTR lock,BPTR parent,const struct FileInfoBlock *before) {
    struct FileInfoBlock *after=lock?AllocDosObject(DOS_FIB,NULL):NULL;
    BPTR directory=after?ParentDir(lock):0;
    const int same=directory && SameLock(directory,parent)==LOCK_SAME && Examine(lock,after) &&
                   after->fib_DirEntryType<0 && after->fib_DiskKey==before->fib_DiskKey &&
                   after->fib_Size==before->fib_Size &&
                   after->fib_Date.ds_Days==before->fib_Date.ds_Days &&
                   after->fib_Date.ds_Minute==before->fib_Date.ds_Minute &&
                   after->fib_Date.ds_Tick==before->fib_Date.ds_Tick &&
                   !strncmp((const char *)after->fib_FileName,(const char *)before->fib_FileName,sizeof(after->fib_FileName));
    if(directory)UnLock(directory);
    if(after)FreeDosObject(DOS_FIB,after);
    return same;
}

/* Return 1 only when exclusive access was not obtained and a copy may
 * safely be offered. Never offer a copy after submitting a write. */
static int run_hfs_repair_in_place(VetWindow *v) {
    const HfsPartitionRepair *apm=v->hfs_apm_repair;
    DollyBlockSource *source=NULL,*disk=NULL;
    VetHfsPartition range={0};
    const uint64_t base=apm?apm->start:0;
    DollyAmigaDiagnosticFile reader={0};
    DollyAmigaHfs hfs={0};
    DollyHfsPluginResult result;
    DollyHfsAudit planned;
    HfsFileMdbEdit *edits=NULL;
    BPTR file=0,parent=0;
    struct FileInfoBlock *before=NULL;
    unsigned pending=0,attempted=0;
    int unavailable=0,consumed=0,reopened=0,exclusive=0;
    uint64_t bytes=0,disk_bytes=0,old_size=0;
    char path[256];
    const char *why="Could not obtain exclusive write access. No bytes were changed.";
    v->repair_requested=0;v->stop_now=0;
    if(apm && apm->capacity>INT32_MAX) {
        unavailable=1;
        goto done;
    }
    if(!hfs_file_can_write(v) || !NameFromLock(v->source_lock,(STRPTR)path,sizeof(path))) {
        unavailable=1;
        goto done;
    }
    edits=calloc(2,sizeof(*edits));
    if(!edits) {why="Not enough memory to stage the HFS metadata edit.";goto done;}
    exclusive=ChangeMode(CHANGE_LOCK,v->source_lock,EXCLUSIVE_LOCK)!=0;
    if(!exclusive) {
        /* Some older or emulated handlers cannot upgrade a lock.
         * Reacquire by canonical name, but only accept the same pinned
         * parent, file identity, length and two exact header snapshots. */
        parent=ParentDir(v->source_lock);
        before=AllocDosObject(DOS_FIB,NULL);
        if(!parent || !before || !Examine(v->source_lock,before) ||
           before->fib_Size<6*HFS_MDB_SECTOR || before->fib_Size%HFS_MDB_SECTOR) {
            unavailable=1;
            goto done;
        }
        old_size=(uint64_t)before->fib_Size;
        BPTR shared=DupLock(v->source_lock);
        BPTR input=shared?OpenFromLock(shared):0;
        if(!input && shared)UnLock(shared);
        const uint64_t span=apm?apm->length:old_size;
        int headers=input && (!apm || apm->capacity==old_size) &&
                    hfs_file_mdb_read(input,base+2u*HFS_MDB_SECTOR,edits[0].before) &&
                    hfs_file_mdb_read(input,base+span-2u*HFS_MDB_SECTOR,edits[1].before);
        if(input)Close(input);
        if(!headers) {unavailable=1;goto done;}
        UnLock(v->source_lock);
        v->source_lock=Lock((STRPTR)path,ACCESS_WRITE);
        exclusive=v->source_lock!=0;
        if(!exclusive)v->source_lock=Lock((STRPTR)path,ACCESS_READ);
        if(!hfs_same_file(v->source_lock,parent,before)) {
            if(v->source_lock)UnLock(v->source_lock);
            v->source_lock=0;
            why="The source could not be reidentified after reopening. No bytes were changed.";
            goto done;
        }
        if(!exclusive) {unavailable=1;goto done;}
        reopened=1;
    }
    file=OpenFromLock(v->source_lock);
    if(!file) {
        if(ChangeMode(CHANGE_LOCK,v->source_lock,SHARED_LOCK))unavailable=1;
        else {
            UnLock(v->source_lock);v->source_lock=0;
            why="Could not reopen the locked source. Select it again before retrying.";
        }
        goto done;
    }
    consumed=1; v->source_lock=0;
    why=apm?"The locked image no longer contains the same APM partition.":"Could not verify the locked FileDisk.";
    if(dolly_amiga_diagnostic_open(&reader,file,&disk,&disk_bytes)!=DOLLY_BLOCK_OK ||
       disk_bytes<6u*HFS_MDB_SECTOR || disk_bytes>INT32_MAX || disk_bytes%HFS_MDB_SECTOR)goto done;
    if(apm) {
        if(!hfs_open_apm_scope(disk,disk_bytes,apm,&range,&source))goto done;
        if(!hfs_apm_write_map_safe(disk,apm)) {
            why="The secondary partition map overlaps or cannot be verified. No bytes were changed.";
            unavailable=1;
            goto done;
        }
        bytes=apm->length;
    } else {source=disk;disk=NULL;bytes=disk_bytes;}
    if(reopened) {
        unsigned char checked[HFS_MDB_SECTOR];
        why="The FileDisk headers changed during reopening. No bytes were changed.";
        if(disk_bytes!=old_size ||
           dolly_block_read(source,2u*HFS_MDB_SECTOR,checked,sizeof(checked)).status!=DOLLY_BLOCK_OK ||
           memcmp(checked,edits[0].before,sizeof(checked)) ||
           dolly_block_read(source,bytes-2u*HFS_MDB_SECTOR,checked,sizeof(checked)).status!=DOLLY_BLOCK_OK ||
           memcmp(checked,edits[1].before,sizeof(checked)))goto done;
    }
    why=dolly_amiga_hfs_call(&hfs,DOLLY_HFS_OP_REPAIR_TREE_HEADER,source,0,bytes,0,&result);
    if(why)goto done;
    planned=result.detail.repair.audit;
    why="The HFS repair has changed. Run Disk Vet again before writing.";
    if(planned.issues!=v->hfs_repair_issue)goto done;
    why="The HFS repair would change bytes outside the verified metadata.";
    pending=apm?hfs_recheck_edits(apm,source,&result,edits):
                hfs_collect_edits(source,result.view,bytes,&result.detail.repair,edits);
    if(!pending)goto done;
    if(!apm && (!v->hfs_flat_edits || v->hfs_flat_copy_only ||
                !dolly_hfs_same_edits(edits,v->hfs_flat_edits))) {
        why="The HFS metadata differs from the reviewed repair. No bytes were changed.";
        goto done;
    }
    /* The APM plan uses volume-relative offsets. Only add the verified
     * data-area base when addressing the exclusively held image. */
    for(unsigned i=0;i<2;++i) {
        edits[i].offset+=base;
        if(edits[i].witness_offset)edits[i].witness_offset+=base;
    }
    dolly_amiga_hfs_close(&hfs);
    dolly_block_close(source);source=NULL;
    dolly_block_close(disk);disk=NULL;
    dolly_amiga_diagnostic_dispose(&reader);
    why="The locked HFS headers changed before repair. No bytes were written.";
    if(!pending || !hfs_file_mdb_matches(file,&edits[0]) ||
       !hfs_file_mdb_matches(file,&edits[1]) || !hfs_file_witness_matches(file,&edits[1]))goto done;
    /* If both independent free counts need repair, alter backup first.
     * Always keep the successful operations bounded to the planned bytes. */
    for(unsigned i=2;i--;)if(pending&(1u<<i)) {
        attempted|=1u<<i;
        if(!hfs_file_mdb_write(file,&edits[i],edits[i].after))goto rollback;
    }
    if(dolly_amiga_diagnostic_open(&reader,file,&disk,&disk_bytes)!=DOLLY_BLOCK_OK)goto rollback;
    if(apm) {
        if(!hfs_open_apm_scope(disk,disk_bytes,apm,&range,&source) ||
           !hfs_apm_write_map_safe(disk,apm))goto rollback;
    } else {
        source=disk;disk=NULL;
        if(disk_bytes!=bytes)goto rollback;
    }
    if(dolly_amiga_hfs_call(&hfs,DOLLY_HFS_OP_AUDIT,source,0,bytes,0,&result) ||
       result.audit_status!=DOLLY_HFS_AUDIT_OK || !result.detail.audit.ownership_scanned ||
       result.detail.audit.free_blocks!=planned.free_blocks ||
       result.detail.audit.allocated_blocks!=planned.allocated_blocks)goto rollback;
    if(!hfs_verify_edited_tree(&hfs,source,bytes,planned.issues,&result))goto rollback;
    why=NULL;
    goto done;
rollback:;
    int restored=1;
    dolly_amiga_hfs_close(&hfs);
    if(apm) {
        if(!disk && dolly_amiga_diagnostic_open(&reader,file,&disk,&disk_bytes)!=DOLLY_BLOCK_OK)
            restored=0;
        if(restored && (!dolly_apple_map_classic_target(disk,apm->capacity,apm->apm_entry,apm->start,
                                                        apm->length,apm->apm_partition_bytes) ||
                        !hfs_apm_write_map_safe(disk,apm)))restored=0;
    }
    const int safe_to_restore=restored && hfs_file_witness_matches(file,&edits[1]);
    restored=safe_to_restore;
    dolly_block_close(source);source=NULL;
    dolly_block_close(disk);disk=NULL;
    dolly_amiga_diagnostic_dispose(&reader);
    for(unsigned i=0;safe_to_restore && i<2;++i)
        if((attempted&(1u<<i)) && !hfs_file_mdb_write(file,&edits[i],edits[i].before))restored=0;
    why=restored?DOLLY_TEXT(VET7_IMAGE_ROLLBACK):
                 DOLLY_TEXT(VET7_IMAGE_RECHECK);
done:;
    char result_message[192];
    if(why)snprintf(result_message,sizeof(result_message),"%s",why);
    dolly_amiga_hfs_close(&hfs);
    dolly_block_close(source);
    dolly_block_close(disk);
    dolly_amiga_diagnostic_dispose(&reader);
    if(file && !Close(file) && !why) {
        snprintf(result_message,sizeof(result_message),"%s",
                 DOLLY_TEXT(VET7_IMAGE_CLOSE));
        why=result_message;
    }
    if(consumed)v->source_lock=Lock((STRPTR)path,ACCESS_READ);
    if(before)FreeDosObject(DOS_FIB,before);
    if(parent)UnLock(parent);
    free(edits);
    if(unavailable && AslBase && v->source_lock)return 1;
    if(attempted || !v->source_lock) {
        v->hfs_repair_available=v->repair_available=0;
        (void)layout(v);
    }
    v->result=why?DOLLY_TEXT(VET7_IMAGE_INCOMPLETE):DOLLY_TEXT(VET7_IMAGE_VERIFIED);
    v->result_level=why?DOLLY_VET_ISSUE:DOLLY_VET_INFO;
    add_line(v,why?DOLLY_VET_ISSUE:DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,why?result_message:v->result);
    draw(v,0);
    if(v->w && !v->close_now)
        vet_result_review(v->w,DOLLY_TEXT(VET_TITLE_HFS_IN_PLACE),v->result,
                          why?result_message:NULL,NULL);
    return 0;
}

static BPTR choose_hftx_existing(struct Window *parent,char name[256]) {
    struct FileRequester *f=AllocAslRequestTags(ASL_FileRequest,
        ASLFR_Window,(ULONG)parent,ASLFR_TitleText,(ULONG)DOLLY_TEXT(HFTX_SELECT),
        ASLFR_PositiveText,(ULONG)DOLLY_TEXT(USE),TAG_DONE);
    if(!f)return 0;
    BPTR drawer=0;
    if(AslRequest(f,NULL) && f->fr_Drawer && *f->fr_Drawer && f->fr_File && *f->fr_File &&
       !strpbrk((const char *)f->fr_File,":/") && strlen((const char *)f->fr_File)<108u) {
        drawer=Lock(f->fr_Drawer,ACCESS_READ);
        if(drawer)snprintf(name,256,"%s",(const char *)f->fr_File);
    }
    FreeAslRequest(f);
    return drawer;
}

static int hfs_thread_snapshot_matches(const VetWindow *v,const DollyHfsThreadJournal *j) {
    const HfsFileMdbEdit *edits=v->hfs_flat_edits;
    return edits && j->kind==v->hfs_repair_issue &&
        edits[0].offset==(uint64_t)j->leaf_sector*512u &&
        edits[1].offset==(uint64_t)j->header_sector*512u &&
        !memcmp(edits[0].before,j->before[1],512u) && !memcmp(edits[1].before,j->before[0],512u) &&
        !memcmp(edits[0].after,j->after[1],512u) && !memcmp(edits[1].after,j->after[0],512u);
}

static void run_hftx(VetWindow *v,DollyWarnings *review,int restore) {
    char name[256],path[256];
    DollyHfsThreadJournal *j=malloc(sizeof(*j));
    DollyAmigaHfsThreadResult outcome={0};
    int done=0,undo=0,report=0;
    BPTR drawer=0;
    if(!j || !v->source_lock || !v->w || v->hfs_partition_repair || v->hfs_apm_repair)goto cleanup;
    struct Window *parent=review->retained_window?review->retained_window:v->w;
    if(restore)drawer=choose_hftx_existing(parent,name);
    else drawer=choose_image_copy_window(parent,name,path,DOLLY_TEXT(HFTX_SAVE),"HFS-restore.iff");
    if(!drawer)goto cleanup;
    if(!dolly_amiga_hfs_thread_preview(v->source_lock,drawer,name,j,restore,&outcome)) {
        report=1;
        goto cleanup;
    }
    if(!restore && !hfs_thread_snapshot_matches(v,j)) {
        snprintf(outcome.error,sizeof(outcome.error),
                 "%s",DOLLY_TEXT(HFTX_REVIEW_CHANGED));
        report=1;
        goto cleanup;
    }
    const char *state=outcome.applied==3u?DOLLY_TEXT(VET5_JOURNAL_BOTH):
        outcome.applied?DOLLY_TEXT(VET5_JOURNAL_ONE):DOLLY_TEXT(VET5_JOURNAL_NONE);
    char sectors[112], detail[240];
    snprintf(sectors,sizeof(sectors),DOLLY_FORMAT(VET5_JOURNAL_SECTORS_FMT,
         "Catalog header sector %lu, leaf sector %lu."),
         (unsigned long)j->header_sector,(unsigned long)j->leaf_sector);
    if(restore)
        snprintf(detail,sizeof(detail),"%s %s %s",sectors,state,
                 DOLLY_TEXT(VET5_JOURNAL_UNDO_DAMAGE));
    else
        snprintf(detail,sizeof(detail),"%s %s",sectors,DOLLY_TEXT(VET5_JOURNAL_MUST_VERIFY));
    DollyWarning *item=dolly_warning_add(review,restore?DOLLY_TEXT(VET_VERIFIED_RESTORE_FILE):DOLLY_TEXT(VET_VERIFIED_THREAD),
                                        detail,NULL);
    if(!item)goto cleanup;
    review->action_all=restore?DOLLY_TEXT(VET5_JOURNAL_FINISH):DOLLY_TEXT(VET_REPAIR_PLAIN);
    review->alternate_all=restore?DOLLY_TEXT(VET5_JOURNAL_UNDO):NULL;
    review->action_all_summary=item;
    review->action_all_delay=2;
    int selected=dolly_warnings_review(v->w,review);
    if(selected<=0)goto cleanup;
    undo=selected==2;
    report=1;
    done=dolly_amiga_hfs_thread_apply(&v->source_lock,drawer,name,j,restore,undo,&outcome);
cleanup:
    dolly_warnings_clear(review);
    if(drawer)UnLock(drawer);
    free(j);
    if(!report)return;
    if(outcome.write_attempted || !v->source_lock) {
        v->hfs_repair_available=0;
        if(!v->source_lock)v->hfs_thread_restore_available=0;
        v->repair_available=v->hfs_thread_restore_available;
        (void)layout(v);
    }
    v->result=done?(undo?DOLLY_TEXT(VET7_THREAD_UNDONE):DOLLY_TEXT(VET7_THREAD_VERIFIED)):
                     DOLLY_TEXT(VET7_THREAD_INCOMPLETE);
    v->result_level=done && !outcome.error[0]?DOLLY_VET_INFO:DOLLY_VET_ISSUE;
    add_line(v,v->result_level,DOLLY_VET_NO_BLOCK,v->result);
    if(outcome.error[0])add_line(v,DOLLY_VET_ISSUE,DOLLY_VET_NO_BLOCK,outcome.error);
    if(outcome.journal_published)
        add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,DOLLY_TEXT(VET7_JOURNAL_KEPT));
    draw(v,0);
    if(v->w && !v->close_now)vet_result_review(v->w,DOLLY_TEXT(VET7_THREAD_TITLE),
        v->result,outcome.error[0]?outcome.error:NULL,
        outcome.journal_published?DOLLY_TEXT(VET7_JOURNAL_KEPT):NULL);
}

static void choose_hfs_repair_method(VetWindow *v) {
    v->repair_requested=0;
    const int partition=v->hfs_partition_repair!=NULL;
    const int raw_apm=partition && v->hfs_partition_repair->apm_entry;
    const HfsPartitionRepair *apm=v->hfs_apm_repair;
    const int thread_copy=hfs_thread_copy_repair(v->hfs_repair_issue);
    const int index_copy=v->hfs_repair_issue==DOLLY_HFS_INDEX_COPY_REPAIR;
    const int extent_copy=v->hfs_repair_issue==DOLLY_HFS_EXTENT_INDEX_COPY_REPAIR;
    const int leaf_header=hfs_leaf_header_repair(v->hfs_repair_issue);
    const int journal_fresh=AslBase && thread_copy && v->hfs_repair_available && v->hfs_flat_edits &&
        v->hfs_thread_restore_available && hfs_file_can_write(v);
    const int journal_restore=AslBase && v->hfs_thread_restore_available && hfs_file_can_write(v);
    const int copy_only=thread_copy || (!partition && !apm && v->hfs_flat_copy_only) ||
                        (partition && v->hfs_partition_repair->projected_copy_only) ||
                        (raw_apm && v->hfs_partition_repair->apm_copy_only) ||
                        (apm && (apm->apm_copy_only || apm->projected_copy_only));
    const int writable=v->hfs_repair_available && !copy_only &&
        (partition || ((!apm || apm->capacity<=INT32_MAX) && hfs_file_can_write(v)));
    if(!AslBase && !writable) {
        dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET_TITLE_HFS_REPAIR),
            DOLLY_TEXT(VET_HFS_ASL_REQUIRED),
            "OK",NULL,NULL);
        return;
    }
    DollyWarnings review={.window_title=DOLLY_TEXT(VET_TITLE_HFS_REPAIR),
                          .keep_text=DOLLY_TEXT(VET_CHECKING_HFS)};
    const int can_copy=AslBase && v->hfs_repair_available;
    unsigned jnew=0,jload=0,copy=0, inplace=0;
    int built=1;
    if(journal_fresh) {
        built=dolly_warning_add(&review,DOLLY_TEXT(VET_REPAIR_IN_PLACE),
            DOLLY_TEXT(VET5_JOURNAL_NEW),
            DOLLY_TEXT(VET_SELECT_FILE))!=NULL;
        jnew=review.count;
    }
    if(built && journal_restore) {
        built=dolly_warning_add(&review,DOLLY_TEXT(VET_RESTORE_JOURNAL),
            DOLLY_TEXT(VET5_JOURNAL_LOAD),
            DOLLY_TEXT(VET_SELECT_FILE))!=NULL;
        jload=review.count;
    }
    built=built && (!writable ||
        dolly_warning_add(&review,DOLLY_TEXT(VET_REPAIR_IN_PLACE),
            leaf_header?(partition || apm?
            DOLLY_TEXT(VET6_LEAF_PART):
            DOLLY_TEXT(VET6_LEAF_FILE)):
            extent_copy?(partition || apm?
            DOLLY_TEXT(VET6_EXT_PART):
            DOLLY_TEXT(VET6_EXT_FILE)):
            index_copy?(partition || apm?
            DOLLY_TEXT(VET6_INDEX_PART):
            DOLLY_TEXT(VET6_INDEX_FILE)):
            v->hfs_repair_issue==DOLLY_HFS_DIR_VALENCE_REPAIR?
            DOLLY_TEXT(VET6_DIR_COUNT):
            v->hfs_repair_issue==DOLLY_HFS_NODE_MAP_REPAIR?
            DOLLY_TEXT(VET6_NODE_MAP):
            (v->hfs_repair_issue==DOLLY_HFS_LEAF_BACKLINK_REPAIR ||
             v->hfs_repair_issue==DOLLY_HFS_LEAF_FORWARD_REPAIR)?
            DOLLY_TEXT(VET6_LEAF_LINK):
            v->hfs_repair_issue==DOLLY_HFS_BITMAP_REPAIR?
            DOLLY_TEXT(VET6_BITMAP):
            raw_apm?DOLLY_TEXT(VET6_MDB_RAW_APM):
            partition?DOLLY_TEXT(VET6_MDB_PART):
            apm?DOLLY_TEXT(VET6_MDB_APM_IMAGE):
            DOLLY_TEXT(VET6_MDB_FILE),DOLLY_TEXT(VET_REPAIR_PLAIN)));
    if(built && writable)inplace=review.count;
    built=built && (!can_copy || dolly_warning_add(&review,DOLLY_TEXT(VET_REPAIR_TO_IMAGE),
            leaf_header?DOLLY_TEXT(VET6_COPY_LEAF):
            extent_copy?DOLLY_TEXT(VET6_COPY_EXT):
            index_copy?DOLLY_TEXT(VET6_COPY_INDEX):
            thread_copy?DOLLY_TEXT(VET6_COPY_THREAD):
            copy_only?DOLLY_TEXT(VET5_COPY_NO_MAP):
            (apm || raw_apm)?DOLLY_TEXT(VET5_COPY_NO_APM):
            writable?DOLLY_TEXT(VET5_COPY_VERIFIED):
            DOLLY_TEXT(VET5_COPY_READONLY),
            DOLLY_TEXT(VET_SELECT_FILE)));
    if(built && can_copy)copy=review.count;
    const unsigned selected=built?(unsigned)dolly_warnings_choose_and_keep(v->w,&review,0):0u;
    review.select_one=0;
    if(selected && (selected==jnew || selected==jload)) {
        run_hftx(v,&review,selected==jload);
    } else if(selected && selected==copy) {
        run_hfs_repair_copy(v,&review);
    } else if(selected && selected==inplace) {
        int offer_copy;
        if(partition)offer_copy=run_hfs_partition_repair(v,&review);
        else {
            dolly_warnings_clear(&review);
            offer_copy=run_hfs_repair_in_place(v);
        }
        if(offer_copy && dolly_amiga_easy_request(v->w,DOLLY_TEXT(VET_TITLE_HFS_REPAIR),
                DOLLY_TEXT(VET_HFS_COPY_FALLBACK),
                DOLLY_TEXT(VET_REPAIR_TO_IMAGE),DOLLY_TEXT(VET_CANCEL),NULL)==1)
            run_hfs_repair_copy(v,&review);
    }
    dolly_warnings_clear(&review);
}

#endif

static void run_repair_copy(VetWindow *v,DollyWarnings *review) {
    v->repair_requested=0;
    if(!v->repair_available || (!v->source_lock && !v->vet_copy_repair) || !AslBase || !v->w)return;
    const char *why="Could not reopen the original image read-only.";
    BPTR lock=v->source_lock?DupLock(v->source_lock):0,f=lock?OpenFromLock(lock):0,drawer=0;
    if(lock && !f)UnLock(lock);
    DollySurfaceScan device_scan={0};
    const DollyVetLayout original_layout=v->repair_layout;
    DollyAmigaDiagnosticFile reader={0};
    DollyBlockSource *source=NULL,*staged=NULL;
    DollyRawOutput *output=NULL;
    DollyVetRootChecksumPlan *plan=malloc(sizeof(*plan)),*sfs_double=NULL;
    DollyVetBitmapPlan bitmap={0},readback={0};
    DollyVetSfsBitmapCopyPlan sfs_bitmap={0};
    DollyVetPfsBitmapCopyPlan pfs_bitmap={0};
    DollyVetCommentDetach comment={0};
    DollyVetCachePlan cache={0};
    const DollyVetRootChecksumPlan *patches=plan;
    unsigned count=1;
    int use_bitmap=0,use_sfs=0,use_pfs=0,pfs_index_sequence=0,compare_copy=0;
    size_t batch=REPAIR_COPY_BATCH;
    unsigned char *buf=NULL,*compare=NULL;
    uint64_t size=0;
    char name[256],path[256],warning[680];
    DollyVetLayout selected_layout={0};
    const DollyVetHooks check={v,tick,NULL}, verify={v,tick,add_line};
    v->stop_now=0;v->running=1;v->reached_end=0;v->repair_phase=1;
    v->result="Checking whether a repair is safe";
    if(!layout(v)){why="Could not display repair progress.";goto done;}
    notify_parent(v,0);
    if(v->native_audit) {
        DollyVetLayout copy_layout;
        why=open_native_copy(v,&device_scan,&source,&copy_layout,NULL,review);
        if(why)goto done;
        size=dolly_block_size(source);
        v->repair_layout=copy_layout;
    } else if(!f || dolly_amiga_diagnostic_open(&reader,f,&source,&size)!=DOLLY_BLOCK_OK)goto done;
    const int pfs_source=v->repair_layout.dos_type==UINT32_C(0x50465303);
    why=pfs_source?"Only a complete flat PFS repair image up to 8 GiB can be copied.":
                   "Only a complete flat image smaller than 2 GiB can be copied.";
    if(!size || size%512u || size>(pfs_source?DOLLY_VET_PFS_COPY_MAX_BYTES:INT32_MAX))goto done;
    if(size>INT32_MAX)batch=128u*1024u;
    why="Not enough memory to plan a repair.";
    if(!plan)goto done;
    const DollyVetReport old=dolly_vet_image_pick_layout(source,&check,select_repair_partition,v,&selected_layout);
    why="No supported repair could be verified. No file was written.";
    const int try_pfs_index=pfs_index_repair_candidate(v->repair_layout.dos_type,old.outcome);
    if((old.outcome!=DOLLY_VET_FINDINGS && !try_pfs_index) ||
       !same_vet_layout(&selected_layout,&v->repair_layout))goto done;
    use_sfs=(selected_layout.dos_type>>8)==UINT32_C(0x534653);
    use_pfs=selected_layout.dos_type==UINT32_C(0x50465303);
    if(use_pfs) {
        if(old.outcome!=DOLLY_VET_FINDINGS ||
           !dolly_vet_plan_pfs_counter_copy(source,&selected_layout,&check,plan)) {
            if(v->stop_now)goto done;
            if(old.outcome==DOLLY_VET_FINDINGS &&
               dolly_vet_plan_pfs_bitmap_copy(source,&selected_layout,&check,&pfs_bitmap)) {
                patches=pfs_bitmap.patches;
                count=pfs_bitmap.count;
                for(unsigned i=0;i<count;++i)
                    add_line(v,DOLLY_VET_INFO,(uint32_t)(patches[i].offset/512u),
                             "PFS allocation repair: proposed absolute image sector.");
            } else {
                if(v->stop_now || !try_pfs_index ||
                   !dolly_vet_plan_pfs_index_sequence_copy(source,&selected_layout,&check,plan))
                    goto done;
                pfs_index_sequence=1;
                add_line(v,DOLLY_VET_INFO,(uint32_t)(plan->offset/512u),
                         "PFS bitmap index sequence repair: proposed absolute image sector.");
            }
        }
    } else if(use_sfs) {
        if(dolly_vet_plan_sfs_bitmap_copy(source,&selected_layout,&check,&sfs_bitmap)) {
            patches=sfs_bitmap.patches;
            count=sfs_bitmap.count;
            for(unsigned i=0;i<count;++i)
                add_line(v,DOLLY_VET_INFO,(uint32_t)(patches[i].offset/512u),
                         "SFS allocation repair: proposed absolute image sector.");
        } else if(!dolly_vet_plan_sfs_root_copy(source,&selected_layout,&check,plan)) {
            if(v->stop_now)goto done;
            sfs_double=malloc(2u*sizeof(*sfs_double));
            if(!sfs_double ||
               !dolly_vet_plan_sfs_double_checksum_copy(source,&selected_layout,&check,sfs_double))
                goto done;
            patches=sfs_double;
            count=2u;
        }
    } else {
        const DollyVetFfsCopyKind kind=dolly_vet_plan_ffs_copy(source,&selected_layout,
                                                &check,plan,&bitmap,&cache,&comment);
        if(kind==DOLLY_VET_FFS_COPY_NONE)goto done;
        if(!validate_keeps_allocations(v,&bitmap)) {
            why="Validate will not release blocks with unconfirmed owners. No file was written.";
            goto done;
        }
        if(kind==DOLLY_VET_FFS_COPY_BITMAP || kind==DOLLY_VET_FFS_COPY_CACHE) {
            use_bitmap=kind==DOLLY_VET_FFS_COPY_BITMAP;
            patches=use_bitmap?bitmap.patches:cache.patches;
            count=use_bitmap?bitmap.count:cache.count;
            for(unsigned i=0;i<count;++i)
                add_line(v,DOLLY_VET_INFO,(uint32_t)(patches[i].offset/512u),
                         use_bitmap?"Bitmap repair: proposed absolute image sector.":
                                    "Directory cache rebuild: proposed absolute image sector.");
        }
    }
    compare_copy=use_pfs || sfs_bitmap.count || sfs_double || v->native_audit ||
        ((use_bitmap || cache.count || comment.block) &&
         vet_extended_ofs_bitmap(selected_layout.dos_type));
    why="Repair copy cancelled. No file was written.";
    if(v->stop_now || !v->w || !(drawer=choose_image_copy_window(review->retained_window?review->retained_window:v->w,
                      name,path,"Save repaired image copy","repaired.hdf")))goto done;
    if(v->native_audit && !native_copy_separate(v,drawer)) {
        why="Choose a destination on a different physical device or in RAM:.";
        goto done;
    }
    if(pfs_bitmap.count)
        snprintf(warning,sizeof(warning),
                 "Correct the PFS/3 data allocation bitmap in a new copy?\n"
                 "Blocks marked used: %lu; metadata sectors: %u (including counter if needed).\n"
                 "Source (read-only): %.150s\nNew copy: %.150s\n\n"
                 "Only blocks with confirmed live owners are marked used. No blocks are freed.",
                 (unsigned long)pfs_bitmap.newly_used,count,v->path,path);
    else if(pfs_index_sequence) {
        unsigned long before=0,after=0;
        for(unsigned i=8u;i<12u;++i) {
            before=(before<<8)|plan->before[i];
            after=(after<<8)|plan->after[i];
        }
        snprintf(warning,sizeof(warning),
                 "Correct the PFS/3 bitmap index sequence in a new copy?\n"
                 "Sequence: %lu -> %lu; image sector: %lu\n"
                 "Source (read-only): %.150s\nNew copy: %.150s\n\n"
                 "The root link and bitmap pages agree. Only the sequence number changes.",
                 before,after,(unsigned long)(plan->offset/512u),v->path,path);
    }
    else if(use_pfs) {
        unsigned long before=0,after=0;
        for(unsigned i=68u;i<72u;++i) {
            before=(before<<8)|plan->before[i];
            after=(after<<8)|plan->after[i];
        }
        snprintf(warning,sizeof(warning),
                 "Correct the PFS/3 free-block counter in a new copy?\n"
                 "Free data blocks: %lu -> %lu; image sector: %lu\n"
                 "Source (read-only): %.150s\nNew copy: %.150s\n\n"
                 "Only the counter changes. The bitmap and file contents are not modified.",
                 before,after,(unsigned long)(plan->offset/512u),v->path,path);
    } else if(sfs_bitmap.count)
        snprintf(warning,sizeof(warning),
                 "Correct the SFS allocation bitmap in a new copy?\n"
                 "Metadata sectors: %u (including free-block counter if needed).\n"
                 "Source (read-only): %.150s\nNew copy: %.150s\n\n"
                 "Only blocks with confirmed owners will be marked used. "
                 "No blocks are freed and file contents are unchanged.",
                 count,v->path,path);
    else if(sfs_double)
        snprintf(warning,sizeof(warning),
                 "Correct both SFS root checksums in a new copy?\n"
                 "Image sectors: %lu and %lu\n"
                 "Source (read-only): %.150s\nNew copy: %.150s\n\n"
                 "Both roots agree and the referenced filesystem metadata passed the audit. "
                 "Only the checksums change. File contents were not checked.",
                 (unsigned long)(patches[0].offset/512u),(unsigned long)(patches[1].offset/512u),
                 v->path,path);
    else if(use_sfs)
        snprintf(warning,sizeof(warning),
                 "Rebuild one SFS root in a new copy?\n"
                 "Image sector: %lu\nSource (read-only): %.150s\nNew copy: %.150s\n\n"
                 "The other root and its referenced metadata were checked. "
                 "Only the damaged root sector changes. File contents were not checked.",
                 (unsigned long)(plan->offset/512u),v->path,path);
    else if(use_bitmap)
        snprintf(warning,sizeof(warning),
                 "Rebuild the OFS/FFS bitmap in a new copy?\n\n"
                 "Source (read-only): %s\nNew copy: %s\n\n"
                 "%u metadata sector(s); %lu blocks marked used, %lu marked free. "
                 "Unreferenced blocks may contain recoverable data. Keep the original unchanged.",
                 v->path,path,count,(unsigned long)bitmap.newly_used,(unsigned long)bitmap.newly_free);
    else if(cache.count)
        snprintf(warning,sizeof(warning),
                 "Rebuild the directory cache in a new copy?\n"
                 "Directory block: %lu; cache sectors to replace: %u\n"
                 "Source (read-only): %.160s\nNew copy: %.160s\n\n"
                 "Only existing cache sectors will change. "
                 "The bitmap, files and original image stay unchanged.",
                 (unsigned long)cache.directory,count,v->path,path);
    else if(comment.block)
        snprintf(warning,sizeof(warning),
                 "Discard the damaged external comment in a new copy?\n"
                 "Entry: %.107s\nComment block: %lu; entry sector: %lu\n"
                 "Source (read-only): %.140s\nNew copy: %.140s\n\n"
                 "The comment will be lost in the copy. Its old block stays allocated. "
                 "The entry, file data and source will be preserved.",
                 comment.name,(unsigned long)comment.block,(unsigned long)(plan->offset/512u),
                 v->path,path);
    else
        snprintf(warning,sizeof(warning),
                 "Repair the root-block checksum at image sector %lu?\n\n"
                 "Source (read-only): %s\nNew copy: %s\n\n"
                 "Only the checksum word changes. The original and any existing file are not overwritten.",
                 (unsigned long)(plan->offset/512u),v->path,path);
    if(v->native_audit) {
        char bytes[21];
        dolly_surface_log_decimal(bytes,size);
        const size_t used=strlen(warning);
        snprintf(warning+used,sizeof(warning)-used,"\n\nCopies %s (%s bytes).",
                 v->vet_raw_copy?"the selected volume":"the whole backing disk",bytes);
    }
    if(!dolly_warning_add(review,comment.block?"Discard comment":
        cache.count?"Rebuild cache":"Verified repair copy",
        warning,comment.block?"Discard in copy":DOLLY_TEXT(VET_WRITE_COPY))) {
        why="Could not collect the copy confirmation. No file was written.";
        goto done;
    }
    if(!dolly_warnings_review(v->w,review))goto done;
    dolly_warnings_clear(review);
    if(v->stop_now)goto done;
    if(v->native_audit && (!native_copy_separate(v,drawer) ||
                           !dolly_amiga_read_guard_check(device_scan.mount_guard))) {
        why="The source or destination changed. No file was written.";
        goto done;
    }
    if(sfs_bitmap.count && !same_sfs_bitmap_copy(source,&selected_layout,&check,&sfs_bitmap)) {
        why="Source changed or the SFS bitmap repair could not be revalidated.";
        goto done;
    }
    if(pfs_index_sequence && !same_pfs_index_sequence_copy(source,&selected_layout,&check,plan)) {
        why="Source changed or the PFS bitmap index could not be revalidated.";
        goto done;
    }
    if(sfs_double && !same_sfs_double_copy(source,&selected_layout,&check,sfs_double)) {
        why="Source changed or both SFS root checksums could not be revalidated.";
        goto done;
    }
    if(sfs_bitmap.count)batch=sfs_bitmap_copy_batch();
    for(;;) {
        int memory_shortage=0;
        if(!(buf=malloc(batch)) || (compare_copy && !(compare=malloc(batch)))) {
            memory_shortage=1;
            why="Not enough memory to copy the image.";
        } else if(sfs_bitmap.count)
            why=dolly_amiga_raw_output_open_sfs_copy(&output,drawer,name,size,(uint32_t)batch,
                                                    &memory_shortage);
        else
            why=use_pfs?dolly_amiga_raw_output_open_pfs_copy(&output,drawer,name,size,(uint32_t)batch):
                        dolly_amiga_raw_output_open(&output,drawer,name,size,(uint32_t)batch);
        if(!memory_shortage || !sfs_bitmap.count || batch!=SFS_COPY_BATCH || output)break;
        /* No staging exists yet. Only allocation failures permit a retry. */
        free(buf);buf=NULL;
        free(compare);compare=NULL;
        batch=REPAIR_COPY_BATCH;
    }
    if(why)goto done;
    if(sfs_bitmap.count) {
        char line[64];
        snprintf(line,sizeof(line),"Repair copy batch size: %lu KiB.",(unsigned long)(batch/1024u));
        add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,line);
    }
    v->result="Writing and verifying the repaired copy";
    v->repair_phase=2;v->repair_size=size;v->repair_bytes=0;
    add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,"Writing a new image; the original stays read-only.");
    while(v->repair_bytes<size) {
        const uint64_t off=v->repair_bytes;
        const size_t n=size-off<batch?(size_t)(size-off):batch;
        pump(v);
        if(v->stop_now){why="Repair copy stopped; no final file was published.";goto done;}
        if(dolly_block_read(source,off,buf,n).status!=DOLLY_BLOCK_OK) {
            why="Could not completely read the source.";goto done;
        }
        for(unsigned i=0;i<count;++i) {
            const DollyVetRootChecksumPlan *p=&patches[i];
            if(p->offset<off || p->offset>=off+n)continue;
            unsigned char *sector=buf+(size_t)(p->offset-off);
            if(memcmp(sector,p->before,512u)) {
                why="Source changed after repair review.";goto done;
            }
            memcpy(sector,p->after,512u);
        }
        if(dolly_amiga_raw_output_write(output,off,buf,n,1)!=DOLLY_WRITE_VERIFIED) {
            why="Could not write or verify the new image.";goto done;
        }
        v->repair_bytes+=n;
        draw(v,0);
    }
    v->repair_phase=3;v->result="Auditing the repaired copy";
    v->stage=DOLLY_VET_SOURCE;
    DollyVetLayout staged_layout={0};
    why="The repaired copy did not pass the audit; no final file was published.";
    if(dolly_block_open_backend(size,dolly_amiga_raw_output_read,
                          audit_device_no_close,output,&staged)!=DOLLY_BLOCK_OK)goto done;
    const DollyVetReport final=dolly_vet_image_pick_layout(staged,&verify,select_repair_partition,v,&staged_layout);
    if(final.outcome!=DOLLY_VET_CHECKED || !final.reached_end || final.issues ||
       !same_vet_layout(&staged_layout,&selected_layout))goto done;
    if(sfs_bitmap.count) {
        if(!same_sfs_bitmap_copy(source,&selected_layout,&check,&sfs_bitmap)) {
            why="Source changed or the SFS bitmap repair could not be revalidated.";
            goto done;
        }
    } else if(pfs_bitmap.count) {
        if(!same_pfs_bitmap_copy(source,&selected_layout,&check,&pfs_bitmap)) {
            why="Source changed or the PFS bitmap repair could not be revalidated.";
            goto done;
        }
    } else if(pfs_index_sequence) {
        if(!same_pfs_index_sequence_copy(source,&selected_layout,&check,plan)) {
            why="Source changed or the PFS bitmap index could not be revalidated.";
            goto done;
        }
    } else if(sfs_double) {
        if(!same_sfs_double_copy(source,&selected_layout,&check,sfs_double)) {
            why="Source changed or both SFS root checksums could not be revalidated.";
            goto done;
        }
    } else if(use_sfs || use_pfs) {
        DollyVetRootChecksumPlan *again=malloc(sizeof(*again));
        const int same=again && (use_pfs?
            dolly_vet_plan_pfs_counter_copy(source,&selected_layout,&check,again):
            dolly_vet_plan_sfs_root_copy(source,&selected_layout,&check,again)) &&
            plan->offset==again->offset && !memcmp(plan->before,again->before,512u) &&
            !memcmp(plan->after,again->after,512u);
        free(again);
        if(!same){why="Source changed or the repair could not be revalidated.";goto done;}
    }
    if(compare_copy) {
        why="Source changed or the corrected copy differs from the reviewed repair.";
        v->result="Comparing the repaired copy with the original";
        v->repair_phase=2;v->repair_bytes=0;
        while(v->repair_bytes<size) {
            const uint64_t off=v->repair_bytes;
            const size_t n=size-off<batch?(size_t)(size-off):batch;
            pump(v);
            if(v->stop_now){why="Repair copy stopped; no final file was published.";goto done;}
            if(dolly_block_read(source,off,buf,n).status!=DOLLY_BLOCK_OK ||
               dolly_block_read(staged,off,compare,n).status!=DOLLY_BLOCK_OK)goto done;
            for(unsigned i=0;i<count;++i) {
                const DollyVetRootChecksumPlan *p=&patches[i];
                if(p->offset<off || p->offset>=off+n)continue;
                unsigned char *sector=buf+(size_t)(p->offset-off);
                if(memcmp(sector,p->before,512u))goto done;
                memcpy(sector,p->after,512u);
            }
            if(memcmp(buf,compare,n))goto done;
            v->repair_bytes+=n;
            draw(v,0);
        }
    }
    if(use_bitmap && (!dolly_vet_bitmap_plan(staged,&staged_layout,&check,&readback) ||
                     readback.count!=0))goto done;
    dolly_block_close(staged);staged=NULL;
    pump(v);
    if(v->stop_now)goto done;
    if(v->native_audit && (!native_copy_separate(v,drawer) ||
        !dolly_amiga_read_guard_check(device_scan.mount_guard) ||
        (v->vet_disk && !dolly_amiga_recheck_scanned_rdb_disk(v->vet_disk)))) {
        why="The source or destination changed. No final file was published.";
        goto done;
    }
    why=dolly_amiga_raw_output_close(&output,1);
done:;
    dolly_warnings_clear(review);
    dolly_block_close(staged);
    const int cache_rebuilt=cache.count!=0;
    dolly_vet_cache_plan_free(&cache);
    dolly_vet_sfs_bitmap_copy_free(&sfs_bitmap);
    free(sfs_double);
    dolly_vet_pfs_bitmap_copy_free(&pfs_bitmap);
    dolly_vet_bitmap_plan_free(&bitmap);dolly_vet_bitmap_plan_free(&readback);
    const char *cleanup=dolly_amiga_raw_output_close(&output,0);
    if(cleanup)why=cleanup;
    if(drawer)UnLock(drawer);
    if(source!=v->vet_disk_reader)dolly_block_close(source);
    dolly_surface_close(&device_scan);
    dolly_surface_log_clear(&device_scan.log);
    v->repair_layout=original_layout;
    dolly_amiga_diagnostic_dispose(&reader);
    if(f)Close(f);
    free(buf);free(compare);free(plan);
    if(!why){v->repair_available=v->native_audit;v->reached_end=1;}
    v->repair_phase=0;
    v->result=why?"Repair copy not saved":comment.block?
        "Comment detached in verified copy; source unchanged":cache_rebuilt?
        "Directory cache rebuilt in verified copy; source unchanged":
        "Repaired copy saved and verified; source unchanged";
    if(why)add_line(v,DOLLY_VET_ISSUE,DOLLY_VET_NO_BLOCK,why);
    finish_diagnostic_view(v,why?DOLLY_VET_ISSUE:DOLLY_VET_INFO);
    if(v->w)vet_result_review(v->w,DOLLY_TEXT(VET_TITLE_REPAIR_COPY),v->result,why,NULL);
}

static int disk_metadata_window(struct Window *parent,const char *path,VetMode mode,int physical,
                                unsigned details_id,unsigned stop_id,DollyDiagnosticViewUpdate update,void *context,
                                const DollyEndpoint *native_audit) {
    if(!parent || !path || !*path)return 0;
    VetWindow *v=calloc(1,sizeof(*v));
    if(!v)return 0;
    if(mode==VET_HISTORY || mode==VET_RDB) {
        const char *why=mode==VET_HISTORY?dolly_amiga_operation_status(DOLLY_OPERATION_UNDELETE):
            dolly_amiga_operation_open(DOLLY_OPERATION_RDB_RECOVERY,&v->operation_segment,&v->operation_offset);
        if(why) {
            if(mode==VET_HISTORY)dolly_amiga_operation_warn(DOLLY_OPERATION_UNDELETE);
            free(v);
            return 1; /* Error already shown; do not open the Disk Vet window. */
        }
    }
    struct Screen *screen=parent->WScreen;
    const ULONG parent_mask=parent->IDCMPFlags;
    BPTR f=0;
    v->mode=mode;v->parent=parent;v->native_audit=native_audit!=NULL;
    v->vet_selected=native_audit;
    v->details_id=details_id;v->stop_id=stop_id;v->update=update;v->update_context=context;
    v->path=path;v->running=1;v->result="Not analyzed";
    int ok=setup(v,screen),masked=0;
    if(!ok)goto done;
    masked=ModifyIDCMP(parent,IDCMP_REFRESHWINDOW|IDCMP_GADGETUP)!=0;
    if(!masked){ok=0;goto done;}
    if(mode==VET_VALIDATE)
        add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,"Independent OFS/FFS validation. No writes during the scan.");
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
    if(!physical && !native_audit && !f) {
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
    const char *restore_probe_failure=NULL;
    if(native_audit && mode==VET_UNFORMAT && offer_native_restore(v,&restore_probe_failure)) {
        v->restore_image_offer=v->repair_available=v->reached_end=1;
        v->result="Interrupted Unformat marker found on selected partition";
        add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,v->result);
    } else if(restore_probe_failure) {
        v->result="Could not check the selected partition";
        v->result_level=DOLLY_VET_LIMIT;
        if(!v->stop_now && !v->close_now)show_unformat_refusal(v,restore_probe_failure);
    } else if(native_audit && mode==VET_UNFORMAT && dolly_amiga_unformat_reference_selected(native_audit)) {
        v->repair_available=v->reached_end=1;
        v->result=native_audit->selected_rdb_dos_type==UINT32_C(0x50465303)?
            "Scan the partition for surviving PFS metadata or use a pre-format reference":
            "Scan the partition for a partial SFS reconstruction or use a pre-format reference";
        add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,v->result);
    } else if(native_audit && mode==VET_UNFORMAT && native_audit->kind==DOLLY_ENDPOINT_PARTITION &&
              dolly_unformat_selective_native_apply_type(native_audit->selected_rdb_dos_type)) {
        const char *refusal=open_unformat_scope(v,native_audit);
        if(!refusal) {
            if(dolly_amiga_operation_status(DOLLY_OPERATION_UNDELETE)) {
                dolly_amiga_operation_warn(DOLLY_OPERATION_UNDELETE);
                v->result="Unformat plugin unavailable";
                v->result_level=DOLLY_VET_LIMIT;
            } else run_history(v,v->vet_disk_reader);
        } else {
            v->result="Unformat check not completed";
            v->result_level=DOLLY_VET_LIMIT;
            if(!v->stop_now && !v->close_now)show_unformat_refusal(v,refusal);
        }
    } else if(native_audit) {
        const char *refusal=audit_offline_repair_disk(v,native_audit);
        if(refusal) {
            if(mode==VET_UNFORMAT) {
                v->result="Unformat check not completed";
                v->result_level=DOLLY_VET_LIMIT;
                if(!v->stop_now && !v->close_now)show_unformat_refusal(v,refusal);
            } else run_device_audit(v,native_audit);
        } else if(mode==VET_UNFORMAT && !v->vet_native_repair &&
                  !v->stop_now && !v->close_now) {
            const uint32_t type=v->repair_layout.dos_type;
            const char *why=!AslBase?"The ASL file requester library is unavailable.":
                (type<UINT32_C(0x444f5300) || type>UINT32_C(0x444f5307))?
                "Unformat on this disk needs an OFS/FFS RDB partition.":
                "Dolly could not recheck the selected disk and partition after scanning.";
            show_unformat_refusal(v,why);
        }
        if(mode!=VET_UNFORMAT)probe_native_copy(v);
        if(mode==VET_VALIDATE && v->vet_restore_offer && v->vet_copy_repair) {
            v->vet_native_repair=0;
            v->vet_restore_offer=0;
        }
        v->repair_available=v->vet_native_repair || v->vet_copy_repair
#ifdef DOLLY_QA_SHAPESHIFTER_RESIZE
                            || v->hfs_repair_available
#endif
                            ;
    }
    else if(physical) {
        char driver[DOLLY_PHYS_DRIVER_LEN];
        ULONG unit;
        const char *tail=dolly_amiga_parse_unit(path,driver,sizeof(driver),&unit);
        const char *why=tail && !*tail?dolly_amiga_open_scanned_rdb_disk(driver,unit,
                            &v->recovery_disk,&v->recovery_disk_reader):
                                      "Invalid physical disk selection.";
        if(why) {
            add_line(v,DOLLY_VET_ISSUE,DOLLY_VET_NO_BLOCK,why);
            v->result=why;
            v->result_level=DOLLY_VET_ISSUE;
        } else {
            run_recovery(v,v->recovery_disk_reader,dolly_block_size(v->recovery_disk_reader));
        }
    } else if(status==DOLLY_BLOCK_OK && v->mode==VET_RDB) {
        run_recovery(v,source,size);
        dolly_block_close(source);
    } else if(status==DOLLY_BLOCK_OK && mode==VET_UNFORMAT) {
        const DollyVetHooks check={v,tick,add_line};
        v->restore_image_offer=AslBase && has_selective_abort_marker(source);
        if(v->restore_image_offer) {
            v->repair_available=v->reached_end=1;
            v->result="Interrupted OFS/FFS Unformat marker found";
            add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,v->result);
        } else {
            const DollyVetReport report=dolly_vet_image_pick_layout(source,&check,NULL,NULL,&v->repair_layout);
            audit_result(v,report);
            v->repair_available=AslBase && report.outcome==DOLLY_VET_CHECKED && report.reached_end &&
                                vet_special_type(v->repair_layout.dos_type) && v->repair_layout.start!=0u;
            if(!v->repair_available && !v->stop_now && !v->close_now) {
                const char *why=!AslBase?"The ASL file requester library is unavailable.":
                    "This path needs a clean SFS/0, SFS/2 or PFS/3 RDB image.";
                show_unformat_refusal(v,why);
            }
        }
        dolly_block_close(source);
    } else if(status==DOLLY_BLOCK_OK && mode==VET_HISTORY) {
        run_history(v,source);
        dolly_block_close(source);
#ifdef DOLLY_QA_SHAPESHIFTER_RESIZE
    } else if(status==DOLLY_BLOCK_OK && mode==VET_AUDIT &&
              audit_apm_hfs(v,source,size,NULL)) {
        dolly_block_close(source);
    } else if(status==DOLLY_BLOCK_OK && mode==VET_AUDIT &&
              disk_vet_can_audit_hfs(source,size)) {
        audit_flat_hfs(v,source,size,NULL,v->source_lock!=0);
        dolly_block_close(source);
#endif
    } else if(status==DOLLY_BLOCK_OK) {
        const DollyVetHooks hooks={v,tick,add_line};
        if(mode==VET_AUDIT && AslBase && v->source_lock)
            v->sfs_catalog=calloc(1,sizeof(*v->sfs_catalog));
#ifdef DOLLY_VET_MEMORY_QA
        v->fast_baseline=v->fast_minimum=AvailMem(MEMF_FAST);
        v->sample_fast=1;
#endif
        const DollyVetReport r=mode==VET_VALIDATE?
            dolly_vet_validate_ffs(source,NULL,0u,&hooks,pick_partition,v,&v->repair_layout):
            dolly_vet_image_pick_catalog(source,&hooks,pick_partition,v,&v->repair_layout,v->sfs_catalog);
#ifdef DOLLY_VET_MEMORY_QA
        v->sample_fast=0;
        char memline[116];
        snprintf(memline,sizeof(memline),"QA Fast RAM bytes: before %lu, minimum sampled %lu, after %lu.",
                 (unsigned long)v->fast_baseline,(unsigned long)v->fast_minimum,
                 (unsigned long)AvailMem(MEMF_FAST));
        add_line(v,DOLLY_VET_INFO,DOLLY_VET_NO_BLOCK,memline);
#endif
        audit_result(v,r);
        const uint32_t family=v->repair_layout.dos_type>>8;
        if(mode==VET_AUDIT && AslBase && v->source_lock && !v->stop_now &&
           r.outcome==DOLLY_VET_CHECKED && r.reached_end && !r.issues &&
           !v->repair_layout.start && v->repair_layout.length==size &&
           v->repair_layout.block_bytes==512u && v->repair_layout.reserved==2u &&
           v->repair_layout.dos_type>=UINT32_C(0x444f5300) &&
           v->repair_layout.dos_type<=UINT32_C(0x444f5303)) {
            v->snapshot_offer=1;
            v->repair_available=1;
        }
        const int try_pfs_index=pfs_index_repair_candidate(v->repair_layout.dos_type,r.outcome);
        if((r.outcome==DOLLY_VET_FINDINGS || try_pfs_index) && AslBase && v->source_lock &&
           size && !(size%512u) &&
           size<=(v->repair_layout.dos_type==UINT32_C(0x50465303)?
                    DOLLY_VET_PFS_COPY_MAX_BYTES:INT32_MAX) &&
           v->repair_layout.block_bytes==512u) {
            const DollyVetStage audit_stage=v->stage;
            const DollyVetHooks preflight={v,tick,NULL};
            DollyVetRootChecksumPlan *candidate=malloc(sizeof(*candidate));
            if(candidate) {
                if(family==UINT32_C(0x534653)) {
                    DollyVetSfsBitmapCopyPlan sfs_bitmap={0};
                    v->repair_available=dolly_vet_plan_sfs_bitmap_copy(source,&v->repair_layout,
                        &preflight,&sfs_bitmap) || sfs_root_copy_available(source,&v->repair_layout,
                        &preflight,candidate);
                    dolly_vet_sfs_bitmap_copy_free(&sfs_bitmap);
                } else if(v->repair_layout.dos_type==UINT32_C(0x50465303))
                    v->repair_available=(r.outcome==DOLLY_VET_FINDINGS &&
                        pfs_repair_copy_available(source,&v->repair_layout,&preflight,candidate)) ||
                        (try_pfs_index && !v->stop_now &&
                         dolly_vet_plan_pfs_index_sequence_copy(source,&v->repair_layout,
                                                              &preflight,candidate));
                else if(family==UINT32_C(0x444f53)) {
                    DollyVetBitmapPlan bitmap={0};
                    DollyVetCachePlan cache={0};
                    DollyVetCommentDetach comment={0};
                    v->repair_available=dolly_vet_plan_ffs_copy(source,&v->repair_layout,
                        &preflight,candidate,&bitmap,&cache,&comment)!=DOLLY_VET_FFS_COPY_NONE &&
                        validate_keeps_allocations(v,&bitmap);
                    dolly_vet_cache_plan_free(&cache);
                    dolly_vet_bitmap_plan_free(&bitmap);
                }
                free(candidate);
            }
            if(v->stop_now)v->repair_available=0;
            v->stage=audit_stage;v->bytes=r.bytes_read;
        }
        dolly_block_close(source);
    } else {
        const char *why=!f?DOLLY_TEXT(VET4_OPEN_SOURCE):
            status==DOLLY_BLOCK_EUNSUPPORTED?DOLLY_TEXT(VET4_SIZE_ACCESS):
            status==DOLLY_BLOCK_ENOMEM?DOLLY_TEXT(VET4_READER_MEMORY):
            DOLLY_TEXT(VET4_SOURCE_INFO);
        if(mode==VET_UNFORMAT && !v->close_now)show_unformat_refusal(v,why);
        else add_line(v,DOLLY_VET_ISSUE,DOLLY_VET_NO_BLOCK,why);
        v->result_level=DOLLY_VET_ISSUE;
        v->result=(v->mode==VET_RDB)?DOLLY_TEXT(VET4_RDB_INCOMPLETE):
                  mode==VET_HISTORY?DOLLY_TEXT(VET4_UNDELETE_INCOMPLETE):DOLLY_TEXT(VET_AUDIT_INCOMPLETE);
    }
    /* Outputs are plain host-allocated bytes. No module is needed by
     * post-survey ASL, recheck, backup, undo or physical/image writers. */
    if(mode==VET_RDB && v->operation_segment) {
        UnLoadSeg(v->operation_segment);
        v->operation_segment=0;
    }
    dolly_amiga_diagnostic_dispose(&reader);
    if(f && f!=v->recovery_file)Close(f);
    finish_diagnostic_view(v,v->result_level);
    while(!v->close_now) {
        ULONG mask=view_signals(v);
        if(!mask)break;
        dolly_amiga_frame_wait(mask);
        pump(v);
        if(v->verify_selection_requested && !v->close_now)run_unformat_verify_selection(v);
        if(v->export_requested && !v->close_now) {
            if(v->mode==VET_UNFORMAT) {if(!v->restart_preview)run_unformat_hdf(v);}
            else run_undelete_export(v);
        }
        if(v->sfs_requested && !v->close_now)run_sfs_export(v);
        if(v->rdb_action && !v->close_now)run_rdb_action(v);
        if(v->repair_requested && !v->close_now) {
#ifdef DOLLY_QA_SHAPESHIFTER_RESIZE
            if(v->hfs_repair_available || v->hfs_thread_restore_available){choose_hfs_repair_method(v);continue;}
#endif
            if(v->snapshot_offer)run_snapshot_gui(v);
            else if(v->restore_image_offer)run_restore_image_check(v);
            else if(v->mode==VET_UNFORMAT && v->native_audit &&
                    dolly_amiga_unformat_reference_selected(v->vet_selected))run_native_reference_apply(v,0);
            else if(v->mode==VET_UNFORMAT && !v->native_audit)run_unformat_reference_hdf(v);
            else if(v->vet_native_repair)run_repair_native(v);
            else {
                DollyWarnings review={.window_title="Disk Vet - Repair copy",
                                      .keep_text=DOLLY_TEXT(VET_CHECKING_PLAN)};
                run_repair_copy(v,&review);
                dolly_warnings_clear(&review);
            }
        }
        if(v->changed && !v->close_now)draw(v,0);
    }
done:
    if(v->recovery_file)Close(v->recovery_file);
#ifdef DOLLY_QA_SHAPESHIFTER_RESIZE
    free(v->hfs_partition_repair);
    free(v->hfs_apm_repair);
    free(v->hfs_flat_edits);
#endif
    free(v->vet_undo);free(v->vet_session);free(v->sfs_catalog);
    close_unformat_scope(v);
    dolly_block_close(v->vet_disk_reader);
    dolly_amiga_close_scanned_rdb_disk(v->vet_disk);
    dolly_block_close(v->recovery_disk_reader);
    dolly_amiga_close_scanned_rdb_disk(v->recovery_disk);
    if(v->source_lock)UnLock(v->source_lock);
    if(v->target_lock)UnLock(v->target_lock);
    close_view(v);
    free_pick_rows(v);
    if(masked)(void)ModifyIDCMP(parent,parent_mask);
    if(update && masked)update(context,DOLLY_DIAGNOSTIC_VIEW_CLOSED,0,0,NULL,0,0);
    dolly_vet_undelete_tree_close(v->tree);
    if(v->operation_segment)UnLoadSeg(v->operation_segment);
    dolly_rdb_rebuild_free(&v->draft);
    reset_log(v);
    free(v);
    return ok;
}

int dolly_amiga_disk_vet(struct Window *parent,const DollyEndpoint *source,unsigned details_id,unsigned stop_id,
                        DollyDiagnosticViewUpdate update,void *context) {
    if(!source || source->kind==DOLLY_ENDPOINT_NONE)return 0;
    return disk_metadata_window(parent,source->path,VET_AUDIT,0,details_id,stop_id,update,context,
                                source->kind==DOLLY_ENDPOINT_FILE?NULL:source);
}

int dolly_amiga_disk_vet_validate(struct Window *parent,const DollyEndpoint *source,unsigned details_id,
                                  unsigned stop_id,DollyDiagnosticViewUpdate update,void *context) {
    if(!source || source->kind==DOLLY_ENDPOINT_NONE)return 0;
    const char *why=dolly_amiga_operation_status(DOLLY_OPERATION_OFS_FFS_VET);
    if(why) {
        dolly_amiga_operation_warn(DOLLY_OPERATION_OFS_FFS_VET);
        return 1;
    }
    return disk_metadata_window(parent,source->path,VET_VALIDATE,0,details_id,stop_id,update,context,
                                source->kind==DOLLY_ENDPOINT_FILE?NULL:source);
}

int dolly_amiga_disk_vet_unformat(struct Window *parent,const DollyEndpoint *source,unsigned details_id,
                                  unsigned stop_id,DollyDiagnosticViewUpdate update,void *context) {
    if(!source || (source->kind!=DOLLY_ENDPOINT_UNIT && source->kind!=DOLLY_ENDPOINT_PARTITION &&
                   source->kind!=DOLLY_ENDPOINT_FILE))return 0;
    const uint32_t plugin=dolly_amiga_unformat_reference_selected(source)?
        (source->selected_rdb_dos_type==UINT32_C(0x50465303)?DOLLY_OPERATION_PFS_VET:DOLLY_OPERATION_SFS_VET):
        DOLLY_OPERATION_OFS_FFS_VET;
    if(source->kind!=DOLLY_ENDPOINT_FILE && dolly_amiga_operation_status(plugin)) {
        dolly_amiga_operation_warn(plugin);
        return 1;
    }
    return disk_metadata_window(parent,source->path,VET_UNFORMAT,0,details_id,stop_id,
                                update,context,source->kind==DOLLY_ENDPOINT_FILE?NULL:source);
}

int dolly_amiga_disk_vet_history(struct Window *parent,const char *path,unsigned details_id,unsigned stop_id,
                                DollyDiagnosticViewUpdate update,void *context) {
    return disk_metadata_window(parent,path,VET_HISTORY,0,details_id,stop_id,update,context,NULL);
}

int dolly_amiga_rdb_recovery(struct Window *parent,const char *path,int physical,unsigned details_id,unsigned stop_id,
                            DollyDiagnosticViewUpdate update,void *context) {
    return disk_metadata_window(parent,path,VET_RDB,physical,details_id,stop_id,update,context,NULL);
}
