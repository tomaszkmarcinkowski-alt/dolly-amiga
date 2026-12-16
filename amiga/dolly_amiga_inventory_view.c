#include "dolly_amiga_locale.h"
#include "dolly_amiga_frame.h"
#include "dolly_amiga_group_frame.h"
#include "dolly_amiga_fonts.h"
/* Information: device snapshot and explicit RDB backup/restore.
 * Only the selected device/unit from the established picker is queried.
 * Registered AmigaDOS entries do not guarantee usable media.
 */
#include "dolly_amiga_inventory_view.h"
#include "dolly_amiga_operation_plugin.h"
#include "dolly_surface_log.h"
#include "dolly_amiga_device_query.h"
#include "dolly_amiga_clipboard.h"
#include "dolly_amiga_destructive.h"
#include "dolly_amiga_requester.h"
#include "dolly_amiga_physical_catalog.h"
#include "dolly_amiga_transfer_guard.h"
#include "dolly_amiga_transfer.h"
#include <exec/types.h>
#include <dos/dosextens.h>
#include <libraries/asl.h>
#include <proto/asl.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/gadtools.h>
#include <proto/graphics.h>
#include "dolly_amiga_hfs.h"
#include "dolly_amiga_hfs_mount_guard.h"
#include "dolly_amiga_diagnostic_file.h"
#include "dolly_format.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include "dolly_mac_system.h"
#include "dolly_inventory_engine.h"
#include "dolly_amiga_partition_scan.h"
#include <utility/hooks.h>

/* GadTools keeps both pointers while a list is attached. Allocate the
 * nodes and labels together once the source has supplied an exact count. */
typedef struct InventoryPartitionRow {
    struct Node node;
    char text[88];
} InventoryPartitionRow;

typedef struct InventorySystemRow {
    struct Node node;
    DollyMacSystemFolder folder;
    char text[DOLLY_MAC_SYSTEM_PATH_CAP+48];
} InventorySystemRow;

typedef struct DollyNativeInventoryView {
    int use_topaz;
    struct Window *window;
    APTR visual;
    BPTR module;
    uint32_t module_entry;
    struct Gadget *gadgets;
    struct Menu *menu;
    struct List rows;
    InventoryPartitionRow *partition_rows;
    struct List header_rows;
    char ata_identify[88];
    struct Node header_nodes[DOLLY_INVENTORY_HEADER_ROWS];
    char header_text[DOLLY_INVENTORY_HEADER_ROWS][DOLLY_INVENTORY_HEADER_BYTES];
    const char *clipboard_row;
    struct List details;
    struct Node detail_nodes[DOLLY_INVENTORY_DETAILS];
    char detail_text[DOLLY_INVENTORY_DETAILS][DOLLY_INVENTORY_DETAIL_BYTES];
    unsigned detail_count,selected_detail;
    DollyNativePartitionMap map;
    DollyMediaGeometry geometry;
    char driver[64];
    ULONG unit;
    char device_info[112];
    char status[112];
    unsigned count;
    unsigned selected_partition;
    unsigned char verified,hfs_file;
    DollyEndpoint hfs_endpoint;
    uint64_t hfs_media_bytes;
    DollyAppleVolume hfs_volume;
    unsigned char hfs_volume_header[512];
    char hfs_metadata[4][88];
    /* Keep the verified volume identity and only the rows actually shown.
     * The plugin's fixed-size scan result is temporary and does not change ABI. */
    struct {
        uint64_t volume_start,volume_bytes,header_offset;
        DollyAppleMedia media;
        uint32_t volume_entry,current_cnid;
        unsigned count;
    } hfs_snapshot;
    InventorySystemRow *system_rows;
    struct List hfs_rows,hfs_header;
    struct Node hfs_header_nodes[4];
    struct Gadget *hfs_listview,*hfs_header_view,*hfs_bless;
    struct Hook hfs_row_render;
    unsigned hfs_selected;
    ULONG hfs_top_item,hfs_header_top;
} DollyNativeInventoryView;
static DollyNativeInventoryView *view;

#define INV_CLOSE_ID 601u
#define INV_PART_ID 602u
#define INV_BACKUP_ID 603u
#define INV_RESTORE_ID 604u
#define INV_DETAIL_ID 605u
#define INV_HEADER_ID 606u
#define INV_BLESS_ID 607u
#define INV_SYSTEM_ID 608u
#define INV_MAC_HEADER_ID 609u
#define INV_MAC_SCROLL_WIDTH 16u
#define INV_COPY_MENU FULLMENUNUM(0,0,NOSUB)
#define INV_WIDTH 606
#define INV_MIN_WIDTH 504
#define INV_HEIGHT 246
#define INV_MIN_HEIGHT 230
#define INV_MARGIN 16
#define INV_HEADER_TOP 5
#define INV_BUTTON_WIDTH 136
#define INV_STATUS_HEIGHT 16
extern struct Library *AslBase;
extern struct Library *GadToolsBase;
extern struct DosLibrary *DOSBase;

static LONG header_height(LONG font_height) {
    return 6+(LONG)DOLLY_INVENTORY_HEADER_ROWS*(font_height+2);
}

static LONG partition_caption_top(const struct Window *w) {
    return (LONG)w->BorderTop+INV_HEADER_TOP+header_height(w->RPort->TxHeight)+4;
}

static LONG partition_list_top(const struct Window *w) {
    return partition_caption_top(w)+w->RPort->TxHeight+4;
}

static LONG list_width(const DollyNativeInventoryView *v) {
    const struct Window *w=v->window;
    LONG width=(LONG)w->Width-w->BorderLeft-w->BorderRight-2*INV_MARGIN;
    return v->map.format==DOLLY_NATIVE_PARTITION_MBR?width/2:width*2/5;
}

static LONG details_x(const DollyNativeInventoryView *v) {
    return (LONG)v->window->BorderLeft+INV_MARGIN+list_width(v);
}

static LONG client_bottom(const struct Window *w) {
    return (LONG)w->Height-w->BorderBottom-1;
}
static LONG footer_height(const struct Window *w,LONG minimum) {
    LONG height=(LONG)w->RPort->TxHeight+6;
    return height>minimum?height:minimum;
}
static LONG status_top(const struct Window *w) {
    return client_bottom(w)-footer_height(w,18)-4-footer_height(w,INV_STATUS_HEIGHT);
}
static LONG minimum_height(const struct Window *w) {
    LONG minimum=partition_list_top(w)+w->RPort->TxHeight+6+
                 w->BorderBottom+1+footer_height(w,18)+4+
                 footer_height(w,INV_STATUS_HEIGHT)+5;
    return minimum>INV_MIN_HEIGHT?minimum:INV_MIN_HEIGHT;
}
static void init_list(struct List *list) {
    list->lh_Head=(struct Node *)&list->lh_Tail;
    list->lh_Tail=NULL;
    list->lh_TailPred=(struct Node *)&list->lh_Head;
    list->lh_Type=NT_USER;
    list->l_pad=0;
}
/* Explicit bounded copies avoid strncpy truncation diagnostics with
 * -Werror while still providing guaranteed NUL termination.
 */
static void copy_text(char *dst,unsigned size,const char *s) {
    unsigned i=0;
    if(!size)return;
    while(i+1u<size && s[i]) {
        dst[i]=s[i];
        ++i;
    }
    dst[i]='\0';
}
typedef struct InventoryHeaderOutput {
    DollyNativeInventoryView *view;
    unsigned next;
} InventoryHeaderOutput;

static void add_header(void *context,const char *text) {
    InventoryHeaderOutput *out=context;
    DollyNativeInventoryView *v=out->view;
    const unsigned i=out->next;
    if(i>=DOLLY_INVENTORY_HEADER_ROWS)return;
    copy_text(v->header_text[i],sizeof(v->header_text[i]),text);
    v->header_nodes[i].ln_Name=v->header_text[i];
    AddTail(&v->header_rows,&v->header_nodes[i]);
    ++out->next;
}
static void add_row(void *context,const char *description) {
    DollyNativeInventoryView *v=context;
    unsigned i=v->count;
    if(!v->partition_rows || i>=v->map.count || i>=DOLLY_PART_MAX)return;
    InventoryPartitionRow *row=&v->partition_rows[i];
    copy_text(row->text,sizeof(row->text),description);
    row->node.ln_Name=row->text;
    AddTail(&v->rows,&row->node);
    v->count++;
}
static struct Gadget *create_button(struct Gadget *previous,
                                    DollyNativeInventoryView *v,
                                   LONG x,LONG y,
                                    LONG width,UWORD id,STRPTR label,
                                    ULONG disabled) {
    struct NewGadget ng;
    memset(&ng,0,sizeof(ng));
    ng.ng_VisualInfo=v->visual;
    ng.ng_TextAttr=(v->use_topaz?dolly_amiga_topaz_attr():dolly_amiga_text_attr(0));
    ng.ng_LeftEdge=(WORD)x;ng.ng_TopEdge=(WORD)y;
    ng.ng_Width=(WORD)width;ng.ng_Height=(WORD)footer_height(v->window,16);
    ng.ng_GadgetID=id;
    ng.ng_GadgetText=label;
    return CreateGadget(BUTTON_KIND,previous,&ng,GA_Disabled,disabled,TAG_DONE);
}
static struct Gadget *create_list(struct Gadget *previous,
                                  DollyNativeInventoryView *v,
                                  LONG x,LONG y,LONG w,LONG h,
                                  UWORD id,struct List *rows,
                                  unsigned selection,unsigned count) {
    struct NewGadget ng;
    memset(&ng,0,sizeof(ng));
    ng.ng_VisualInfo=v->visual;
    ng.ng_TextAttr=(v->use_topaz?dolly_amiga_topaz_attr():dolly_amiga_text_attr(0));
    ng.ng_LeftEdge=(WORD)x;ng.ng_TopEdge=(WORD)y;
    ng.ng_Width=(WORD)w;ng.ng_Height=(WORD)h;
    ng.ng_GadgetID=id;
    ng.ng_GadgetText=(STRPTR)"";
    return CreateGadget(LISTVIEW_KIND,previous,&ng,
                        GTLV_Labels,(ULONG)rows,
                        id==INV_HEADER_ID?TAG_IGNORE:GTLV_ShowSelected,(ULONG)NULL,
                        id==INV_HEADER_ID?TAG_IGNORE:GTLV_Selected,(ULONG)selection,
                        GTLV_Top,(ULONG)(selection<count?selection:0u),
                        TAG_DONE);
}
static void draw_text(struct Window *w,struct DrawInfo *info,
                      LONG x,LONG y,LONG right,const char *s) {
    struct RastPort *rp=w->RPort;
    ULONG length=(ULONG)strlen(s);
    LONG width=right-x;
    while(length && TextLength(rp,(STRPTR)s,length)>width)
        --length;
    if(!length)return;
    SetDrMd(rp,JAM1);
    SetAPen(rp,info->dri_Pens[TEXTPEN]);
    Move(rp,x,y);
    Text(rp,(STRPTR)s,length);
}
/* Right-hand partition details reuse the already validated snapshot.
 * Selecting a LISTVIEW row never sends a device I/O request.
 */
static void add_detail(void *context,const char *text) {
    DollyNativeInventoryView *v=context;
    unsigned i=v->detail_count;
    struct Node *node;
    if(i>=DOLLY_INVENTORY_DETAILS)return;
    node=&v->detail_nodes[i];
    memset(node,0,sizeof(*node));
    copy_text(v->detail_text[i],sizeof(v->detail_text[i]),text);
    node->ln_Name=v->detail_text[i];
    AddTail(&v->details,node);
    ++v->detail_count;
}
static void populate_details(DollyNativeInventoryView *v) {
    init_list(&v->details);
    v->detail_count=0;
    v->selected_detail=~0u;
    if(v->selected_partition>=v->map.count)return;
    const DollyInventoryPartitionText request={
        &v->map.parts[v->selected_partition],v->selected_partition+1u,add_detail,v
    };
    (void)dolly_amiga_operation_call(v->module,v->module_entry,DOLLY_DIAG_INVENTORY_DETAILS,&request,NULL);
}
static void paint_status(DollyNativeInventoryView *v,struct DrawInfo *info) {
    struct Window *w=v->window;
    LONG left=(LONG)w->BorderLeft+INV_MARGIN;
    LONG right=(LONG)w->Width-w->BorderRight-INV_MARGIN;
    LONG y=status_top(w);
    struct TagItem tags[]={
        {GT_VisualInfo,(ULONG)v->visual},
        {GTBB_Recessed,TRUE},
        {TAG_DONE,0}
    };
    SetDrMd(w->RPort,JAM1);
    SetAPen(w->RPort,info->dri_Pens[BACKGROUNDPEN]);
    RectFill(w->RPort,left,y,right-1,y+footer_height(w,INV_STATUS_HEIGHT)-1);
    DrawBevelBoxA(w->RPort,left,y,right-left,footer_height(w,INV_STATUS_HEIGHT),tags);
    draw_text(w,info,left+6,y+11,right-6,v->status);
}
static void paint_hfs_inventory(DollyNativeInventoryView *v);
static int rebuild_hfs_inventory(DollyNativeInventoryView *v);

static void paint(DollyNativeInventoryView *v,struct Screen *screen) {
    struct DrawInfo *info;
    struct Window *w=v->window;
    LONG caption,left;
    char line[88];
    if(!w)return;
    if(v->hfs_file){paint_hfs_inventory(v);return;}
    info=GetScreenDrawInfo(screen);
    if(!info)return;
    caption=partition_caption_top(w);
    left=(LONG)w->BorderLeft+INV_MARGIN;
    sprintf(line,DOLLY_FORMAT(VIEW_PART_COUNT, "%lu %sPartitions"),(unsigned long)v->count,
            v->map.format==DOLLY_NATIVE_PARTITION_MBR?"MBR ":
            v->map.format==DOLLY_NATIVE_PARTITION_RDB?"RDB ":"");
    const LONG right=w->Width-w->BorderRight-INV_MARGIN;
    dolly_amiga_section_heading(w->RPort,info,left,caption,v->count?details_x(v)-1:right-1,line);
    if(v->count)
        dolly_amiga_section_heading(w->RPort,info,details_x(v),caption,right-1,
                                   v->detail_count?DOLLY_TEXT(VIEW_PART_DETAILS):DOLLY_TEXT(VIEW_PART_PROMPT));
    if(!v->count)
        draw_text(w,info,left+4,partition_list_top(w)+w->RPort->TxBaseline,w->Width-w->BorderRight-INV_MARGIN,
                  DOLLY_TEXT(VIEW_NO_PARTS));
    paint_status(v,info);
    FreeScreenDrawInfo(screen,info);
}
static int path_is_unused(STRPTR path) {
    BPTR lock=Lock(path,ACCESS_READ);
    if(lock) {
        UnLock(lock);
        return 0;
    }
    return IoErr()==ERROR_OBJECT_NOT_FOUND;
}
static void set_status(DollyNativeInventoryView *v,const char *message) {
    struct Window *w=v->window;
    copy_text(v->status,sizeof(v->status),message);
    if(v->hfs_file){paint_hfs_inventory(v);return;}
    struct DrawInfo *info=GetScreenDrawInfo(w->WScreen);
    if(!info)return;
    paint_status(v,info);
    FreeScreenDrawInfo(w->WScreen,info);
}
static void copy_selected_row(DollyNativeInventoryView *v) {
    if(v->clipboard_row)
        set_status(v,dolly_amiga_copy_text(v->clipboard_row)?
                   DOLLY_TEXT(VIEW_COPIED):DOLLY_TEXT(VIEW_COPY_FAILED));
}
static int backup_available(const DollyNativeInventoryView *v) {
    return AslBase && (v->map.mbr_backup_available ||
                       v->map.rdb_backup_blocks!=0);
}
static int restore_available(const DollyNativeInventoryView *v) {
    return AslBase && v->verified && v->map.format==DOLLY_NATIVE_PARTITION_RDB &&
           v->map.rdb_backup_blocks>=16 &&
           v->map.rdb_backup_blocks<=DOLLY_RDB_RESTORE_MAX_BLOCKS &&
           strcmp(v->driver,"scsi.device")==0;
}
static int rebuild_gadgets(DollyNativeInventoryView *v,int details_changed) {
    struct Window *w=v->window;
    struct Screen *screen=w->WScreen;
    struct Gadget *last;
    struct DrawInfo *info;
    LONG left=(LONG)w->BorderLeft+INV_MARGIN;
    LONG right=(LONG)w->Width-w->BorderRight-INV_MARGIN;
    LONG bottom=client_bottom(w);
    LONG list_top=partition_list_top(w);
    LONG list_height=status_top(w)-5-list_top;
    LONG button_top=bottom-footer_height(w,18);
    LONG button_width=TextLength(w->RPort,(STRPTR)DOLLY_TEXT(VIEW_RESTORE_RDB),strlen(DOLLY_TEXT(VIEW_RESTORE_RDB)))+16;
    const char *backup_label=(v->map.format==DOLLY_NATIVE_PARTITION_MBR?DOLLY_TEXT(VIEW_BACKUP_MBR):DOLLY_TEXT(VIEW_BACKUP_RDB));
    LONG backup_width=TextLength(w->RPort,(STRPTR)backup_label,strlen(backup_label))+16;
    if(list_height<w->RPort->TxHeight+6)return 0;
    if(button_width<backup_width)button_width=backup_width;
    if(button_width<INV_BUTTON_WIDTH)button_width=INV_BUTTON_WIDTH;
    if(button_width>(right-left-12)/3)button_width=(right-left-12)/3;
    if(v->gadgets) {
        RemoveGList(w,v->gadgets,-1);
        FreeGadgets(v->gadgets);
        v->gadgets=NULL;
    }
    if(details_changed) {
        if(v->selected_detail<v->detail_count &&
           v->clipboard_row==v->detail_text[v->selected_detail]) {
            v->clipboard_row=NULL;
            if(v->menu)OffMenu(w,INV_COPY_MENU);
        }
        /* GadTools no longer holds these nodes, so they can be reused. */
        populate_details(v);
    }
    last=CreateContext(&v->gadgets);
    if(!last)return 0;
    last=create_list(last,v,left,(LONG)w->BorderTop+INV_HEADER_TOP,right-left,
                     header_height(w->RPort->TxHeight),
                     INV_HEADER_ID,&v->header_rows,~0u,DOLLY_INVENTORY_HEADER_ROWS);
    if(!last)return 0;
    if(v->count) {
        LONG x=details_x(v);
        last=create_list(last,v,left,list_top,list_width(v),list_height,
                         INV_PART_ID,&v->rows,v->selected_partition,v->count);
        if(!last)return 0;
        last=create_list(last,v,x,list_top,right-x,list_height,
                         INV_DETAIL_ID,&v->details,v->selected_detail,v->detail_count);
        if(!last)return 0;
    }
    {
        int mbr=v->map.format==DOLLY_NATIVE_PARTITION_MBR;
        last=create_button(last,v,left,button_top,button_width,
                           INV_BACKUP_ID,(STRPTR)(mbr?DOLLY_TEXT(VIEW_BACKUP_MBR):DOLLY_TEXT(VIEW_BACKUP_RDB)),
                           (ULONG)!backup_available(v));
        if(!last)return 0;
        last=create_button(last,v,(left+right-button_width)/2,
                           button_top,button_width,INV_RESTORE_ID,
                           (STRPTR)DOLLY_TEXT(VIEW_RESTORE_RDB),FALSE);
        if(!last)return 0;
    }
    last=create_button(last,v,right-button_width,button_top,button_width,
                       INV_CLOSE_ID,(STRPTR)DOLLY_TEXT(VIEW_CLOSE),FALSE);
    if(!last)return 0;
    info=GetScreenDrawInfo(screen);
    if(info) {
        SetDrMd(w->RPort,JAM1);
        SetAPen(w->RPort,info->dri_Pens[BACKGROUNDPEN]);
        RectFill(w->RPort,w->BorderLeft,w->BorderTop,
                 (LONG)w->Width-w->BorderRight-1,bottom);
        FreeScreenDrawInfo(screen,info);
    }
    /* Smart refresh can retain pixels from the old footer in the frame. */
    RefreshWindowFrame(w);
    AddGList(w,v->gadgets,(ULONG)-1,-1,NULL);
    RefreshGList(v->gadgets,w,NULL,-1);
    GT_RefreshWindow(w,NULL);
    paint(v,screen);
    return 1;
}
static void show_metadata_summary(DollyNativeInventoryView *v,const char *title,
                                  const char *text,const char *detail,const char *recovery) {
    if(!detail && !recovery) {
        dolly_amiga_easy_request(v->window,title,text,"OK",NULL,NULL);
        return;
    }
    DollyWarnings summary={.window_title=DOLLY_TEXT(VIEW_SUMMARY_TITLE)};
    if(dolly_warning_add(&summary,title,text,"OK")) {
        if(recovery) {
            char path[290];
            snprintf(path,sizeof(path),DOLLY_FORMAT(VIEW_RECOVERY_SAVED_AS, "Recovery copy saved as \"%s\"."),recovery);
            (void)dolly_warning_add(&summary,DOLLY_TEXT(VIEW_RECOVERY_COPY),path,"OK");
        }
        if(detail)(void)dolly_warning_add(&summary,DOLLY_TEXT(DETAILS),detail,"OK");
        (void)dolly_warnings_review(v->window,&summary);
    }
    dolly_warnings_clear(&summary);
}

static void backup_partition_table(DollyNativeInventoryView *v) {
    struct FileRequester *fr;
    char path[256],partial[sizeof(path)+sizeof(".part")-1u];
    const char *drawer,*file;
    BPTR handle,drawer_lock;
    DollyReadGuard *guard=NULL;
    DollyWarnings warnings={0};
    DollyPhysicalEntry device={0};
    uint64_t read_bytes;
    size_t prefix;
    char output_drawer[256];
    ULONG blocks,exported;
    int ok,published;
    const char *detail=NULL;
    int mbr=v->map.format==DOLLY_NATIVE_PARTITION_MBR;
    if(!backup_available(v))return;
    fr=(struct FileRequester *)AllocAslRequestTags(
        ASL_FileRequest,ASL_FuncFlags,(ULONG)FILF_SAVE,
        ASLFR_Window,(ULONG)v->window,
        ASLFR_TitleText,(ULONG)(mbr?DOLLY_TEXT(VIEW_SAVE_MBR_TITLE):DOLLY_TEXT(VIEW_SAVE_RDB_TITLE)),
        ASLFR_InitialFile,(ULONG)(mbr?"dolly-mbr.bin":"dolly-rdb.bin"),TAG_DONE);
    if(!fr) {
        set_status(v,DOLLY_TEXT(VIEW_LOG_SAVE_REQUEST_FAIL));
        return;
    }
    if(!AslRequest(fr,NULL)) {
        FreeAslRequest(fr);
        return;
    }
    drawer=fr->fr_Drawer?(const char *)fr->fr_Drawer:"";
    file=(const char *)fr->fr_File;
    copy_text(path,sizeof(path),drawer);
    ok=strlen(drawer)<sizeof(path) && file && *file &&
       !strpbrk(file,":/") && AddPart((STRPTR)path,(STRPTR)file,sizeof(path));
    FreeAslRequest(fr);
    if(!ok) {
        set_status(v,DOLLY_TEXT(VIEW_BACKUP_BAD_NAME));
        return;
    }
    if(!path_is_unused((STRPTR)path)) {
        set_status(v,DOLLY_TEXT(VIEW_LOG_UNAVAILABLE));
        return;
    }
    strcpy(partial,path);
    strcat(partial,".part");
    if(!path_is_unused((STRPTR)partial)) {
        set_status(v,DOLLY_TEXT(VIEW_TEMP_BACKUP_FAIL));
        return;
    }
    prefix=(size_t)((const char *)FilePart((STRPTR)path)-path);
    memcpy(output_drawer,path,prefix);
    output_drawer[prefix]=0;
    drawer_lock=Lock((STRPTR)output_drawer,ACCESS_READ);
    if(!drawer_lock) {
        set_status(v,DOLLY_TEXT(VIEW_BACKUP_LOCK_FAIL));
        return;
    }
    strcpy(device.driver,v->driver);
    device.unit=v->unit;
    blocks=mbr?1u:v->map.rdb_backup_blocks;
    read_bytes=(uint64_t)(mbr?16u:blocks)*512u;
    ok=dolly_amiga_guard_read(&guard,v->window,&device,0,read_bytes,drawer_lock) &&
       dolly_warnings_review(v->window,&warnings) && dolly_amiga_read_guard_check(guard);
    dolly_warnings_clear(&warnings);
    UnLock(drawer_lock);
    if(!ok) {
        dolly_amiga_read_guard_close(&guard);
        set_status(v,DOLLY_TEXT(VIEW_BACKUP_CANCELLED));
        return;
    }
    handle=Open((STRPTR)partial,MODE_NEWFILE);
    if(!handle) {
        dolly_amiga_read_guard_close(&guard);
        set_status(v,DOLLY_TEXT(VIEW_BACKUP_CREATE_FAIL));
        return;
    }
    ok=dolly_amiga_partition_backup(v->driver,v->unit,&v->geometry,
                                   v->map.format,blocks,handle,&exported);
    dolly_amiga_read_guard_close(&guard);
    if(!Close(handle))ok=0;
    published=ok && path_is_unused((STRPTR)path) && Rename((STRPTR)partial,(STRPTR)path);
    if(published) {
        set_status(v,mbr?DOLLY_TEXT(VIEW_BACKUP_MBR_DONE):DOLLY_TEXT(VIEW_BACKUP_RDB_DONE));
    } else if(DeleteFile((STRPTR)partial)) {
        detail=DOLLY_TEXT(VIEW_BACKUP_PUBLISH_REMOVED);
        set_status(v,DOLLY_TEXT(VIEW_BACKUP_FAILED));
    } else {
        detail=DOLLY_TEXT(VIEW_BACKUP_PUBLISH_LEFT);
        set_status(v,DOLLY_TEXT(VIEW_BACKUP_PART_REMAINS));
    }
    {
        char text[500],bytes[21];
        const char *operation=mbr?DOLLY_TEXT(VIEW_BACKUP_MBR):DOLLY_TEXT(VIEW_BACKUP_RDB);
        dolly_surface_log_decimal(bytes,(uint64_t)exported*512u);
        snprintf(text,sizeof(text),
                 DOLLY_FORMAT(VIEW_BACKUP_SUMMARY, "%s - %s\nSource: \"%s / Unit %lu\"\nDestination: \"%s\"\n%s: %lu of %lu.\n%s: %s."),
                 operation,published?DOLLY_TEXT(VIEW_DONE):DOLLY_TEXT(VIEW_FAILED),v->driver,(unsigned long)v->unit,path,
                 published?DOLLY_TEXT(VIEW_EXPORTED_SECTORS):DOLLY_TEXT(VIEW_STAGED_SECTORS),(unsigned long)exported,
                 (unsigned long)blocks,published?DOLLY_TEXT(VIEW_OUTPUT_BYTES):DOLLY_TEXT(VIEW_STAGED_BYTES),bytes);
        show_metadata_summary(v,operation,text,detail,NULL);
    }
}
static void set_restore_failure_status(DollyNativeInventoryView *v,const char *reason) {
    char first_line[sizeof(v->status)];
    size_t len=strcspn(reason,"\n");
    if(len>=sizeof(first_line))len=sizeof(first_line)-1;
    memcpy(first_line,reason,len);
    first_line[len]=0;
    set_status(v,first_line);
}
static void show_restore_failure(DollyNativeInventoryView *v,const char *reason) {
    set_restore_failure_status(v,reason);
    dolly_amiga_easy_request(v->window,DOLLY_TEXT(VIEW_RESTORE_TITLE),reason,"OK",NULL,NULL);
}
static void restore_partition_table(DollyNativeInventoryView *v) {
    char input[256],recovery[256],warning[128];
    BPTR file,image_lock,recovery_lock;
    const char *reason;
    DollyRdbRestoreResult result;
    if(v->driver[0])
        snprintf(warning,sizeof(warning),DOLLY_FORMAT(VIEW_RESTORE_WARNING, "Restore RDB on %s / Unit %lu."),
                 v->driver,(unsigned long)v->unit);
    else snprintf(warning,sizeof(warning),"%s",DOLLY_TEXT(VIEW_RESTORE_WARNING_GENERIC));
    if(!dolly_amiga_confirm_destructive(v->window,warning))return;
    if(!restore_available(v)) {
        reason=!AslBase?DOLLY_TEXT(VIEW_ASL_UNAVAILABLE):
               !v->verified?DOLLY_TEXT(VIEW_RESTORE_TARGET_UNVERIFIED):
               v->map.format==DOLLY_NATIVE_PARTITION_MBR?
                   DOLLY_TEXT(VIEW_RESTORE_MBR_TARGET):
               v->map.format!=DOLLY_NATIVE_PARTITION_RDB?
                   DOLLY_TEXT(VIEW_RESTORE_NO_RDB):
               strcmp(v->driver,"scsi.device")!=0?
                   DOLLY_TEXT(VIEW_RESTORE_ROM_ONLY):
                   DOLLY_TEXT(VIEW_RESTORE_RESERVED_RANGE);
        show_restore_failure(v,reason);
        return;
    }
    if(!dolly_amiga_pick_rdb_file(v->window,0,input) ||
       !dolly_amiga_pick_rdb_file(v->window,1,recovery))return;
    file=Open((STRPTR)input,MODE_OLDFILE);
    if(!file) {
        show_restore_failure(v,DOLLY_TEXT(VIEW_RESTORE_OPEN_FAILED));
        return;
    }
    image_lock=DupLockFromFH(file);
    recovery_lock=dolly_amiga_lock_rdb_drawer(recovery);
    if(!image_lock || !recovery_lock) {
        if(image_lock)UnLock(image_lock);
        if(recovery_lock)UnLock(recovery_lock);
        Close(file);
        show_restore_failure(v,DOLLY_TEXT(VIEW_RESTORE_PATHS_UNVERIFIED));
        return;
    }
    DollyRdbRecoveryFile output={recovery_lock,recovery};
    reason=dolly_amiga_restore_rdb(v->window,v->driver,v->unit,&v->geometry,
                 v->map.rdb_backup_blocks,file,image_lock,recovery_lock,
                 dolly_amiga_save_rdb_recovery,&output,&result);
    UnLock(image_lock);
    UnLock(recovery_lock);
    Close(file);
    if(reason)set_restore_failure_status(v,reason);
    else set_status(v,DOLLY_TEXT(VIEW_RESTORE_REOPEN_INFO));
    {
        char text[624];
        const char *outcome=reason?
            (!strcmp(reason,"Restore RDB cancelled.")?DOLLY_TEXT(VIEW_CANCELLED):DOLLY_TEXT(VIEW_FAILED)):
            (result.written_verified?DOLLY_TEXT(VIEW_DONE):DOLLY_TEXT(VIEW_BACKUP_IDENTICAL));
        snprintf(text,sizeof(text),
                 DOLLY_FORMAT(VIEW_RESTORE_SUMMARY, "Restore RDB - %s\nSource: \"%s\"\nDestination: \"%s / Unit %lu\"\nSectors compared: %lu of %lu.\nSectors already identical: %lu.\nSectors written and verified: %lu (%lu bytes)."),
                 outcome,input,v->driver,(unsigned long)v->unit,
                 (unsigned long)result.compared,(unsigned long)v->map.rdb_backup_blocks,
                 (unsigned long)result.identical,(unsigned long)result.written_verified,
                 (unsigned long)result.written_verified*512u);
        if(result.final_check_started) {
            size_t used=strlen(text);
            snprintf(text+used,sizeof(text)-used,DOLLY_FORMAT(VIEW_RESTORE_REREAD, "\nSectors matching on final reread: %lu of %lu."),
                     (unsigned long)result.final_verified,(unsigned long)v->map.rdb_backup_blocks);
        }
        show_metadata_summary(v,DOLLY_TEXT(VIEW_RESTORE_RDB),text,reason,result.recovery_saved?recovery:NULL);
    }
}

typedef struct HfsInventoryLayout {
    LONG x,top,right,details_y,details_h,list_caption,list_y,list_h,status_y,button_y;
    LONG font_h,control_h,pad,gap;
} HfsInventoryLayout;

static LONG larger(LONG a,LONG b) { return a>b?a:b; }

static LONG measure_system_text(struct RastPort *rp,const char *label) {
    return TextLength(rp,(STRPTR)label,(ULONG)strlen(label));
}

static int hfs_bless_enabled(const DollyNativeInventoryView *v) {
    if(v->hfs_selected>=v->hfs_snapshot.count)return 0;
    const DollyMacSystemFolder *chosen=&v->system_rows[v->hfs_selected].folder;
    return chosen->cnid!=v->hfs_snapshot.current_cnid &&
           !dolly_mac_system_newer_than_81(chosen->version);
}

/* GadTools V39 listview hook: a0=hook, a2=row, a1=draw message.
 * The entry bridge supplies the stack ABI used by our C build. */
extern ULONG dolly_inventory_system_row_hook(void);
__asm__(".text\n"
        "_dolly_inventory_system_row_hook:\n"
        "move.l %a1,-(%sp)\n"
        "move.l %a2,-(%sp)\n"
        "move.l %a0,-(%sp)\n"
        "jsr _dolly_inventory_system_row_draw\n"
        "lea 12(%sp),%sp\n"
        "rts\n");

ULONG __attribute__((used)) dolly_inventory_system_row_draw(struct Hook *hook,
                                           struct Node *node,const struct LVDrawMsg *msg) {
    if(msg->lvdm_MethodID!=LV_DRAW)return LVCB_UNKNOWN;
    (void)hook;
    const struct Rectangle bounds=msg->lvdm_Bounds;
    struct RastPort rp=*msg->lvdm_RastPort;
    const UWORD *pens=msg->lvdm_DrawInfo->dri_Pens;
    const int selected=msg->lvdm_State==LVR_SELECTED || msg->lvdm_State==LVR_SELECTEDDISABLED;
    const int is_current=node->ln_Pri!=0;
    SetDrMd(&rp,JAM1);
    SetAPen(&rp,pens[selected?FILLPEN:BACKGROUNDPEN]);
    RectFill(&rp,bounds.MinX,bounds.MinY,bounds.MaxX,bounds.MaxY);
    SetAPen(&rp,pens[selected?FILLTEXTPEN:TEXTPEN]);
    SetSoftStyle(&rp,is_current?FSF_BOLD:0,FSF_BOLD);
    LONG w=bounds.MaxX-bounds.MinX+1,h=bounds.MaxY-bounds.MinY+1;
    struct TextExtent extent;
    if(w>5 && h>=rp.TxHeight) {
        ULONG fit=TextFit(&rp,(STRPTR)node->ln_Name,strlen(node->ln_Name),&extent,NULL,1,w-5,h);
        if(fit) {
            Move(&rp,bounds.MinX+2,bounds.MinY+(h-rp.TxHeight)/2+rp.TxBaseline);
            Text(&rp,(STRPTR)node->ln_Name,fit);
        }
    }
    return LVCB_OK;
}

static void format_system_row(DollyNativeInventoryView *v,unsigned i,LONG width) {
    const DollyMacSystemFolder *row=&v->system_rows[i].folder;
    DollyMacSystem version=row->version;
    const int current=row->cnid==v->hfs_snapshot.current_cnid;
    const char *mark=current && GadToolsBase->lib_Version<39?DOLLY_TEXT(VIEW_CURRENT):"";
    v->system_rows[i].node.ln_Pri=(BYTE)current;
    if(current && GadToolsBase->lib_Version>=39)width-=3;
    char suffix[36];
    if(version.patch)snprintf(suffix,sizeof(suffix)," (Mac OS %u.%u.%u)",version.major,version.minor,version.patch);
    else snprintf(suffix,sizeof(suffix)," (Mac OS %u.%u)",version.major,version.minor);
    char *label=v->system_rows[i].text;
    size_t cap=sizeof(v->system_rows[i].text);
    snprintf(label,cap,"%s%s%s",mark,row->path,suffix);
    if(measure_system_text(v->window->RPort,label)<=width)return;
    for(const char *tail=row->path;*tail;++tail) {
        snprintf(label,cap,"%s...%s%s",mark,tail,suffix);
        if(measure_system_text(v->window->RPort,label)<=width)return;
    }
    snprintf(label,cap,"%s...%s",mark,suffix);
}

static HfsInventoryLayout hfs_inventory_geometry(const struct Window *w) {
    HfsInventoryLayout l;
    LONG em=larger(4,measure_system_text(w->RPort,"M"));
    l.font_h=(LONG)w->RPort->TxHeight;
    l.pad=em;
    l.gap=larger(3,(l.font_h+1)/2);
    l.control_h=l.font_h+2*l.gap;
    l.x=(LONG)w->BorderLeft+l.pad;
    l.right=(LONG)w->Width-w->BorderRight-l.pad;
    l.top=(LONG)w->BorderTop+l.gap;
    l.button_y=(LONG)w->Height-w->BorderBottom-l.gap-l.control_h;
    l.status_y=l.button_y-l.gap-l.control_h;
    l.details_y=l.top+l.font_h+l.gap;
    const LONG caption_gap=larger(2,l.font_h/5);
    LONG available=l.status_y-l.details_y-l.font_h-2*caption_gap-l.gap;
    /* GadTools rounds to whole rows after its four border pixels. Align
     * the upper allocation, so that remainder belongs to the lower list. */
    l.details_h=available>=8?4+((available/2-4)/l.font_h)*l.font_h:0;
    l.list_caption=l.details_y+l.details_h+caption_gap;
    l.list_y=l.list_caption+l.font_h+caption_gap;
    l.list_h=available-l.details_h;
    return l;
}

static void hfs_inventory_minimum(DollyNativeInventoryView *v,LONG *width,LONG *height) {
    struct Window *w=v->window;
    HfsInventoryLayout l=hfs_inventory_geometry(w);
    LONG text=measure_system_text(w->RPort,DOLLY_TEXT(VIEW_INFO_TITLE));
    for(unsigned i=0;i<4u;++i)
        text=larger(text,measure_system_text(w->RPort,v->hfs_metadata[i])+2*l.pad);
    text=larger(text,measure_system_text(w->RPort,"* ... (Mac OS 99.9.9)")+4*l.pad+16);
    LONG button=larger(measure_system_text(w->RPort,DOLLY_TEXT(VIEW_BLESS)),measure_system_text(w->RPort,DOLLY_TEXT(VIEW_CLOSE)));
    text=larger(text,2*button+5*l.pad);
    *width=text+2*l.pad+w->BorderLeft+w->BorderRight;
    /* Two captions, at least two rows per list, the status and controls. */
    *height=l.details_y+5*l.font_h+2*l.control_h+5*l.gap+12+w->BorderBottom;
}

static void paint_hfs_inventory(DollyNativeInventoryView *v) {
    struct Window *w=v->window;
    HfsInventoryLayout l=hfs_inventory_geometry(w);
    struct DrawInfo *info=GetScreenDrawInfo(w->WScreen);
    if(!info)return;
    const struct TagItem frame[]={{GT_VisualInfo,(ULONG)v->visual},{GTBB_Recessed,TRUE},{TAG_DONE,0}};
    dolly_amiga_section_heading(w->RPort,info,l.x,l.top,l.right-1,DOLLY_TEXT(VIEW_VOLUME_DETAILS));
    dolly_amiga_section_heading(w->RPort,info,l.x,l.list_caption,l.right-1,DOLLY_TEXT(VIEW_SYSTEM_FOLDERS));
    SetDrMd(w->RPort,JAM1);
    SetAPen(w->RPort,info->dri_Pens[BACKGROUNDPEN]);
    RectFill(w->RPort,l.x+2,l.status_y+2,l.right-3,l.status_y+l.control_h-3);
    DrawBevelBoxA(w->RPort,l.x,l.status_y,l.right-l.x,l.control_h,frame);
    draw_text(w,info,l.x+l.pad,l.status_y+l.gap+w->RPort->TxBaseline,l.right-l.pad,v->status);
    if(!v->hfs_snapshot.count)
        draw_text(w,info,l.x,l.list_y+w->RPort->TxBaseline,l.right,DOLLY_TEXT(VIEW_NO_SYSTEM_FOLDERS));
    FreeScreenDrawInfo(w->WScreen,info);
}

static int rebuild_hfs_inventory(DollyNativeInventoryView *v) {
    struct Window *w=v->window;
    HfsInventoryLayout l=hfs_inventory_geometry(w);
    unsigned count=v->hfs_snapshot.count;
    if(v->hfs_listview && GadToolsBase->lib_Version>=39) {
        ULONG top=0;
        if(GT_GetGadgetAttrs(v->hfs_listview,w,NULL,GTLV_Top,(ULONG)&top,TAG_DONE)==1 &&
           top<count)v->hfs_top_item=top;
    } else if(v->hfs_selected<count)v->hfs_top_item=v->hfs_selected;
    if(v->hfs_header_view && GadToolsBase->lib_Version>=39) {
        ULONG top=0;
        if(GT_GetGadgetAttrs(v->hfs_header_view,w,NULL,GTLV_Top,(ULONG)&top,TAG_DONE)==1 &&
           top<4u)v->hfs_header_top=top;
    }
    if(v->gadgets) {
        RemoveGList(w,v->gadgets,-1);
        FreeGadgets(v->gadgets);
        v->gadgets=NULL;
    }
    v->hfs_listview=v->hfs_header_view=v->hfs_bless=NULL;
    struct Gadget *last=CreateContext(&v->gadgets);
    if(!last || l.list_h<2*l.font_h || l.details_h<2*l.font_h || l.right-l.x<5*l.pad)return 0;
    struct NewGadget ng={0};
    ng.ng_VisualInfo=v->visual;ng.ng_TextAttr=(v->use_topaz?dolly_amiga_topaz_attr():dolly_amiga_text_attr(0));
    ng.ng_LeftEdge=(WORD)l.x;ng.ng_TopEdge=(WORD)l.details_y;
    ng.ng_Width=(WORD)(l.right-l.x);ng.ng_Height=(WORD)l.details_h;
    ng.ng_GadgetID=INV_MAC_HEADER_ID;
    v->hfs_header_view=last=CreateGadget(LISTVIEW_KIND,last,&ng,GTLV_Labels,(ULONG)&v->hfs_header,
        GTLV_Top,v->hfs_header_top,GTLV_ScrollWidth,(ULONG)INV_MAC_SCROLL_WIDTH,TAG_DONE);
    if(!last)return 0;
    if(count) {
        LONG row_width=l.right-l.x-INV_MAC_SCROLL_WIDTH-6;
        for(unsigned i=0;i<count;++i)format_system_row(v,i,row_width);
        ng.ng_LeftEdge=(WORD)l.x;ng.ng_TopEdge=(WORD)l.list_y;
        ng.ng_Width=(WORD)(l.right-l.x);ng.ng_Height=(WORD)l.list_h;
        ng.ng_GadgetID=INV_SYSTEM_ID;
        v->hfs_row_render.h_Entry=(HOOKFUNC)dolly_inventory_system_row_hook;
        v->hfs_listview=last=CreateGadget(LISTVIEW_KIND,last,&ng,GTLV_Labels,(ULONG)&v->hfs_rows,
            GTLV_ShowSelected,0,GTLV_Selected,(ULONG)v->hfs_selected,GTLV_Top,v->hfs_top_item,
            GadToolsBase->lib_Version>=39?GTLV_CallBack:TAG_IGNORE,(ULONG)&v->hfs_row_render,
            GTLV_ScrollWidth,(ULONG)INV_MAC_SCROLL_WIDTH,TAG_DONE);
        if(!last)return 0;
    }
    LONG bw=(l.right-l.x-l.pad)/2;
    ng.ng_LeftEdge=(WORD)l.x;ng.ng_TopEdge=(WORD)l.button_y;
    ng.ng_Width=(WORD)bw;ng.ng_Height=(WORD)l.control_h;
    ng.ng_GadgetText=(STRPTR)DOLLY_TEXT(VIEW_BLESS);ng.ng_GadgetID=INV_BLESS_ID;
    v->hfs_bless=last=CreateGadget(BUTTON_KIND,last,&ng,GA_Disabled,(ULONG)!hfs_bless_enabled(v),TAG_DONE);
    if(!last)return 0;
    ng.ng_LeftEdge=(WORD)(l.right-bw);
    ng.ng_GadgetText=(STRPTR)DOLLY_TEXT(VIEW_CLOSE);ng.ng_GadgetID=INV_CLOSE_ID;
    if(!CreateGadget(BUTTON_KIND,last,&ng,TAG_DONE))return 0;
    struct DrawInfo *info=GetScreenDrawInfo(w->WScreen);
    if(info) {
        SetDrMd(w->RPort,JAM1);
        SetAPen(w->RPort,info->dri_Pens[BACKGROUNDPEN]);
        RectFill(w->RPort,w->BorderLeft,w->BorderTop,
                 (LONG)w->Width-w->BorderRight-1,(LONG)w->Height-w->BorderBottom-1);
        FreeScreenDrawInfo(w->WScreen,info);
    }
    AddGList(w,v->gadgets,(ULONG)-1,-1,NULL);
    RefreshWindowFrame(w);
    RefreshGList(v->gadgets,w,NULL,-1);
    GT_RefreshWindow(w,NULL);
    paint_hfs_inventory(v);
    return 1;
}

/* One candidate needs no extra dialog. Multiple Apple volumes must be
 * selected explicitly; a cancelled chooser must never pick a default. */
static int choose_hfs_volume(struct Window *parent,DollyBlockSource *source,
        uint64_t start,uint64_t size,unsigned entry,int apm_required,DollyAppleVolume *volume) {
    DollyAppleMedia media=dolly_apple_single_volume(source,start,size,volume);
    if(media!=DOLLY_APPLE_APM)
        return dolly_apple_media_is_volume(media) && (!entry || volume->entry==entry) &&
               (!apm_required || volume->entry);
    DollyAppleMap *map=malloc(sizeof(*map));
    int selected=0;
    if(!map)return 0;
    if(dolly_apple_media_inspect(source,start,size,map)!=DOLLY_APPLE_APM || !map->count)goto done;
    if(entry) {
        for(unsigned i=0;i<map->count;++i)
            if(map->volumes[i].entry==entry)selected=(int)i+1;
    } else if(parent) {
        DollyWarnings review={.window_title=DOLLY_TEXT(VIEW_MAC_SELECT_TITLE),.choice_capacity=map->count};
        review.choices=calloc(map->count,sizeof(*review.choices));
        if(!review.choices)goto done;
        for(unsigned i=0;i<map->count;++i) {
            const DollyAppleVolume *part=&map->volumes[i];
            char label[48],details[120],amount[21];
            dolly_format_decimal(amount,part->bytes);
            snprintf(label,sizeof(label),"%lu: %s",(unsigned long)part->entry,
                     part->name[0]?part->name:DOLLY_TEXT(VIEW_MAC_VOLUME));
            snprintf(details,sizeof(details),DOLLY_FORMAT(VIEW_MAC_SELECT_DETAILS, "%s, %s bytes. Inspect this volume and its System Folders."),
                     dolly_apple_media_name(part->media),amount);
            if(!dolly_warning_add(&review,label,details,DOLLY_TEXT(VIEW_SELECT)))break;
        }
        if(review.count==map->count)selected=dolly_warnings_review(parent,&review);
        dolly_warnings_clear(&review);
        free(review.choices);
    }
    if(selected>0 && (unsigned)selected<=map->count) {
        *volume=map->volumes[(unsigned)selected-1u];
        volume->offset+=start;
    }
done:
    free(map);
    return selected>0;
}

static void inventory_hfs_volume(DollyNativeInventoryView *v,struct Window *parent,
                                 DollyBlockSource *source,uint64_t start,uint64_t size) {
    DollyAmigaHfs hfs={0};
    DollyAppleVolume volume;
    if(!choose_hfs_volume(parent,source,start,size,0,v->hfs_endpoint.kind==DOLLY_ENDPOINT_UNIT,&volume))
        return;
    v->hfs_volume=volume;
    v->hfs_media_bytes=dolly_block_size(source);
    v->hfs_file=1;
    v->hfs_selected=~0u;
    init_list(&v->hfs_rows);
    init_list(&v->hfs_header);
    for(unsigned i=0;i<4u;++i) {
        v->hfs_header_nodes[i].ln_Name=v->hfs_metadata[i];
        AddTail(&v->hfs_header,&v->hfs_header_nodes[i]);
    }
    char number[21];
    strcpy(v->hfs_metadata[0],DOLLY_TEXT(VIEW_VOL_UNVERIFIED));
    snprintf(v->hfs_metadata[1],sizeof(v->hfs_metadata[1]),DOLLY_FORMAT(VIEW_FS_TYPE, "Filesystem: %s"),dolly_apple_media_name(volume.media));
    dolly_format_decimal(number,volume.bytes);
    snprintf(v->hfs_metadata[2],sizeof(v->hfs_metadata[2]),DOLLY_FORMAT(VIEW_VOL_CAPACITY, "Capacity: %s bytes"),number);
    strcpy(v->hfs_metadata[3],DOLLY_TEXT(VIEW_VOL_FREE_UNVERIFIED));
    /* Returned immediately to Exec so a closed scan does not leave a
     * fixed-size block reserved in the application's malloc arena. */
    DollyMacSystemFolders *found=AllocVec(sizeof(*found),MEMF_PUBLIC);
    const char *why=found?dolly_amiga_hfs_inventory(&hfs,source,volume.offset,volume.bytes,found):
                          DOLLY_TEXT(VIEW_LIST_SYS_NOMEM);
    if(why) {
        copy_text(v->status,sizeof(v->status),why);
        goto done;
    }
    if(found->volume_name[0])
        snprintf(v->hfs_metadata[0],sizeof(v->hfs_metadata[0]),DOLLY_FORMAT(VIEW_VOL_LABEL, "Volume: %s"),found->volume_name);
    if(found->free_verified) {
        dolly_format_decimal(number,found->free_bytes);
        snprintf(v->hfs_metadata[3],sizeof(v->hfs_metadata[3]),DOLLY_FORMAT(VIEW_VOL_FREE, "Free space: %s bytes"),number);
    }
    if(found->scan_error[0]) {
        copy_text(v->status,sizeof(v->status),found->scan_error);
        goto done;
    }
    if(found->count>DOLLY_MAC_SYSTEM_FOLDER_LIMIT ||
       dolly_block_read(source,found->header_offset,v->hfs_volume_header,
                        sizeof(v->hfs_volume_header)).status!=DOLLY_BLOCK_OK) {
        copy_text(v->status,sizeof(v->status),DOLLY_TEXT(VIEW_HFS_HEADER_FAIL));
        goto done;
    }
    if(found->count && !(v->system_rows=AllocVec(found->count*sizeof(*v->system_rows),MEMF_PUBLIC|MEMF_CLEAR))) {
        copy_text(v->status,sizeof(v->status),DOLLY_TEXT(VIEW_SHOW_SYS_NOMEM));
        goto done;
    }
    v->hfs_snapshot.volume_start=found->volume_start;
    v->hfs_snapshot.volume_bytes=found->volume_bytes;
    v->hfs_snapshot.header_offset=found->header_offset;
    v->hfs_snapshot.media=found->media;
    v->hfs_snapshot.volume_entry=found->volume_entry;
    v->hfs_snapshot.current_cnid=found->current_cnid;
    v->hfs_snapshot.count=found->count;
    for(unsigned i=0;i<found->count;++i) {
        InventorySystemRow *row=&v->system_rows[i];
        row->folder=found->folders[i];
        row->node.ln_Name=row->text;
        AddTail(&v->hfs_rows,&row->node);
        if(row->folder.cnid==found->current_cnid)v->hfs_selected=i;
    }
    v->hfs_top_item=v->hfs_selected<found->count?v->hfs_selected:0u;
    copy_text(v->status,sizeof(v->status),volume.media==DOLLY_APPLE_HFS?
        DOLLY_TEXT(VIEW_BLESS_IN_PLACE):DOLLY_TEXT(VIEW_BLESS_CLASSIC_ONLY));
done:
    if(found)FreeVec(found);
    dolly_amiga_hfs_close(&hfs);
}

static void inventory_hfs_file(DollyNativeInventoryView *v,struct Window *parent) {
    DollyBlockSource *source=NULL;
    DollyAmigaDiagnosticFile reader={0};
    uint64_t size=0;
    BPTR file=Open((STRPTR)v->hfs_endpoint.path,MODE_OLDFILE);
    snprintf(v->status,sizeof(v->status),"%s",DOLLY_TEXT(VIEW_NOT_HFS_IMAGE));
    if(file && dolly_amiga_diagnostic_open(&reader,file,&source,&size)==DOLLY_BLOCK_OK &&
       dolly_shapeshifter_file_fits(size))
        inventory_hfs_volume(v,parent,source,0,size);
    dolly_block_close(source);
    dolly_amiga_diagnostic_dispose(&reader);
    if(file)Close(file);
}

static int read_file_blessing(BPTR file,uint64_t at,void *bytes,unsigned n) {
    return at<=INT32_MAX && Seek(file,(LONG)at,OFFSET_BEGINNING)>=0 &&
           Read(file,bytes,n)==(LONG)n;
}

static int write_file_blessing(BPTR file,uint64_t at,const void *bytes,unsigned n) {
    unsigned char actual[sizeof(((DollyHfsBlessPatch *)0)->before)];
    return at<=INT32_MAX && Seek(file,(LONG)at,OFFSET_BEGINNING)>=0 &&
           Write(file,(APTR)bytes,n)==(LONG)n && Flush(file) &&
           read_file_blessing(file,at,actual,n) && !memcmp(actual,bytes,n);
}

static void change_system_folder(DollyNativeInventoryView *v) {
    DollyBlockSource *source=NULL;
    DollyAmigaDiagnosticFile reader={0};
    DollyAmigaHfs hfs={0};
    DollyHfsPluginResult result;
    DollyMacSystemFolders *rows=NULL;
    const int is_file=v->hfs_endpoint.kind==DOLLY_ENDPOINT_FILE;
    DollySurfaceScan scan={0};
    DollyAmigaWriteTarget writer={0};
    DollyWarnings warnings={0};
    DollyMountList *mounts=NULL,*scratch=NULL;
    uint64_t start=0,bytes=0;
    BPTR file=0,lock=0;
    const char *why=NULL;
    int changed=0;
    if(!hfs_bless_enabled(v))return;
    const DollyMacSystemFolder *chosen=&v->system_rows[v->hfs_selected].folder;
    char question[256];
    snprintf(question,sizeof(question),DOLLY_FORMAT(VIEW_BLESS_QUESTION, "Bless %.86s (Mac OS %u.%u.%u)?\n%s%s"),
             chosen->path,chosen->version.major,chosen->version.minor,chosen->version.patch,
             is_file?DOLLY_TEXT(VIEW_BLESS_ORIGINAL):
                     DOLLY_TEXT(VIEW_BLESS_DISK),
             v->hfs_volume.media==DOLLY_APPLE_HFS?"":DOLLY_TEXT(VIEW_BLESS_NOT_68K));
    if(dolly_amiga_easy_request(v->window,DOLLY_TEXT(VIEW_CHANGE_SYS_FOLDER),question,DOLLY_TEXT(VIEW_BLESS),DOLLY_TEXT(CANCEL),NULL)!=1)return;
    if(is_file) {
        why=DOLLY_TEXT(VIEW_BLESS_OPEN_LOCK);
        lock=Lock((STRPTR)v->hfs_endpoint.path,ACCESS_WRITE);
        if(!lock || !(file=OpenFromLock(lock)))goto done;
        lock=0; /* The file handle now owns the exclusive lock. */
        why=DOLLY_TEXT(VIEW_BLESS_REOPEN_IMAGE);
        if(dolly_amiga_diagnostic_open(&reader,file,&source,&bytes)!=DOLLY_BLOCK_OK ||
           bytes!=v->hfs_media_bytes)goto done;
    } else {
        why=DOLLY_TEXT(VIEW_BLESS_REOPEN_DISK);
        if(!dolly_surface_open_hfs_io(&scan,&v->hfs_endpoint,v->window,&warnings,&writer))goto done;
        if(!dolly_warnings_review(v->window,&warnings))goto done;
        source=scan.source;
        start=writer.start;bytes=writer.length;
        if(writer.capacity!=v->hfs_media_bytes)goto done;
        writer.start=v->hfs_volume.offset;
        writer.length=v->hfs_volume.bytes;
        mounts=calloc(1,sizeof(*mounts));scratch=malloc(sizeof(*scratch));
        why=DOLLY_TEXT(VIEW_BLESS_VERIFY_ACCESS);
        if(!mounts || !scratch || !dolly_amiga_mounted_extents(&scan.device,writer.start,writer.length,1,mounts) ||
           mounts->count>1)goto done;
        int locked;
        const DollyHfsMountGuard state=dolly_hfs_acquire_mount(&scan.device,writer.start,
                                                               writer.length,mounts,scratch,&locked);
        if(locked)mounts->entries[0].suspended=1;
        if(state!=DOLLY_HFS_MOUNT_READY) {
            if(state==DOLLY_HFS_MOUNT_INHIBIT_REFUSED)
                why=DOLLY_TEXT(VIEW_INHIBIT_HANDLER_FAIL);
            else if(state==DOLLY_HFS_MOUNT_STILL_VISIBLE)
                why=DOLLY_TEXT(VIEW_INHIBIT_STILL_ONLINE);
            goto done;
        }
    }
    DollyAppleVolume volume;
    why=DOLLY_TEXT(VIEW_BLESS_PART_CHANGED);
    if(!choose_hfs_volume(NULL,source,start,bytes,v->hfs_volume.entry,
                          v->hfs_endpoint.kind==DOLLY_ENDPOINT_UNIT,&volume) ||
       volume.media!=v->hfs_volume.media || volume.entry!=v->hfs_volume.entry ||
       volume.offset!=v->hfs_volume.offset || volume.bytes!=v->hfs_volume.bytes ||
       volume.partition_bytes!=v->hfs_volume.partition_bytes)goto done;
    start=volume.offset;bytes=volume.bytes;
    why=DOLLY_TEXT(VIEW_BLESS_VERIFY_NOMEM);
    rows=AllocVec(sizeof(*rows),MEMF_PUBLIC);
    if(!rows)goto done;
    why=dolly_amiga_hfs_inventory(&hfs,source,start,bytes,rows);
    if(why)goto done;
    if(rows->count>DOLLY_MAC_SYSTEM_FOLDER_LIMIT) {
        why=DOLLY_TEXT(VIEW_BLESS_VERIFY_LIST);
        goto done;
    }
    const DollyMacSystemFolder *row=NULL;
    for(unsigned i=0;i<rows->count;++i)
        if(rows->folders[i].cnid==chosen->cnid)row=&rows->folders[i];
    if(!row || rows->scan_error[0] || rows->volume_start!=v->hfs_snapshot.volume_start ||
       rows->media!=v->hfs_snapshot.media || rows->header_offset!=v->hfs_snapshot.header_offset ||
       rows->volume_bytes!=v->hfs_snapshot.volume_bytes || rows->volume_entry!=v->hfs_snapshot.volume_entry ||
       rows->current_cnid!=v->hfs_snapshot.current_cnid ||
       strcmp(row->path,chosen->path) || row->version.major!=chosen->version.major ||
       row->version.minor!=chosen->version.minor || row->version.patch!=chosen->version.patch) {
        why=DOLLY_TEXT(VIEW_BLESS_LIST_CHANGED);goto done;
    }
    why=dolly_amiga_hfs_call(&hfs,DOLLY_HFS_OP_PLAN_BLESSING,source,start,bytes,row->cnid,&result);
    if(why)goto done;
    DollyHfsBlessPatch patch=result.detail.bless;
    unsigned char actual[512];
    why=DOLLY_TEXT(VIEW_BLESS_HEADER_CHANGED);
    if(!patch.length || patch.length>sizeof(patch.before) ||
       patch.offset<rows->header_offset || patch.offset-rows->header_offset>sizeof(actual)-patch.length)goto done;
    size_t patch_pos=(size_t)(patch.offset-rows->header_offset);
    if(is_file) {
        if(patch.offset<start || patch.offset-start>bytes || bytes-(patch.offset-start)<patch.length ||
           !read_file_blessing(file,rows->header_offset,actual,sizeof(actual)) ||
           memcmp(actual,v->hfs_volume_header,sizeof(actual)) ||
           memcmp(actual+patch_pos,patch.before,patch.length))goto done;
        why=NULL;
        if(!write_file_blessing(file,patch.offset,patch.after,patch.length)) {
            why=write_file_blessing(file,patch.offset,patch.before,patch.length)?
                DOLLY_TEXT(VIEW_BLESS_VERIFY_RESTORED):
                DOLLY_TEXT(VIEW_BLESS_RESTORE_FAIL);
            goto done;
        }
    } else {
        uint64_t sector=patch.offset&~UINT64_C(511);
        size_t in_sector=(size_t)(patch.offset-sector);
        unsigned char before[512],after[512];
        if(sector<writer.start || sector-writer.start>=writer.length ||
           in_sector+patch.length>sizeof(before) ||
           !dolly_amiga_mounted_extents(&scan.device,writer.start,writer.length,1,scratch) ||
           !dolly_hfs_mount_still_offline(mounts,scratch))goto done;
        if(dolly_amiga_write_target_read(&writer,sector,before,sizeof(before)).status!=DOLLY_BLOCK_OK ||
           memcmp(before,v->hfs_volume_header,sizeof(before)) ||
           memcmp(before+in_sector,patch.before,patch.length))goto done;
        memcpy(after,before,sizeof(after));
        memcpy(after+in_sector,patch.after,patch.length);
        if(!dolly_amiga_write_target_update(&writer)) {
            why=DOLLY_TEXT(VIEW_UPDATE_REJECTED);
            goto done;
        }
        DollyBlockWriteStatus written=dolly_amiga_write_batch(&writer,sector-writer.start,after,sizeof(after),1);
        if(written==DOLLY_WRITE_REJECTED)goto done;
        if(written!=DOLLY_WRITE_VERIFIED) {
            why=dolly_amiga_write_batch(&writer,sector-writer.start,before,sizeof(before),1)==DOLLY_WRITE_VERIFIED &&
                dolly_amiga_write_target_update(&writer)?
                DOLLY_TEXT(VIEW_BLESS_VERIFY_SECTOR_RESTORED):
                DOLLY_TEXT(VIEW_BLESS_VERIFY_SECTOR_FAIL);
            goto done;
        }
    }
    memcpy(v->hfs_volume_header+patch_pos,patch.after,patch.length);
    changed=1;
done:
    dolly_amiga_hfs_close(&hfs);
    if(is_file)dolly_block_close(source);
    else dolly_surface_close(&scan);
    if(mounts && mounts->count && mounts->entries[0].suspended &&
       !dolly_amiga_inhibit_mount(&mounts->entries[0],0)) {
        why=changed?DOLLY_TEXT(VIEW_BLESS_INHIBIT_LATCHED):
                    DOLLY_TEXT(VIEW_INHIBIT_RELEASE_FAIL);
        changed=0;
    }
    free(mounts);free(scratch);
    dolly_warnings_clear(&warnings);
    dolly_amiga_diagnostic_dispose(&reader);
    if(file && !Close(file) && changed) {
        why=DOLLY_TEXT(VIEW_BLESS_CLOSE_FAIL);
        changed=0;
    }
    if(lock)UnLock(lock);
    if(changed) {
        v->hfs_snapshot.current_cnid=chosen->cnid;
        set_status(v,DOLLY_TEXT(VIEW_BLESS_DONE));
        GT_SetGadgetAttrs(v->hfs_bless,v->window,NULL,GA_Disabled,TRUE,TAG_DONE);
    } else if(why) {
        set_status(v,why);
        dolly_amiga_easy_request(v->window,DOLLY_TEXT(VIEW_CHANGE_SYS_FOLDER),why,"OK",NULL,NULL);
    }
    if(rows)FreeVec(rows);
}

static void inventory_close(DollyNativeInventoryView *v) {
    if(!v)return;
    if(v->window) {
        if(v->menu)ClearMenuStrip(v->window);
        dolly_amiga_frame_close(v->window);
        v->window=NULL;
    }
    if(v->menu){FreeMenus(v->menu);v->menu=NULL;}
    if(v->gadgets){FreeGadgets(v->gadgets);v->gadgets=NULL;}
    if(v->visual){FreeVisualInfo(v->visual);v->visual=NULL;}
    if(v->system_rows)FreeVec(v->system_rows);
    v->system_rows=NULL;
    if(v->partition_rows)FreeVec(v->partition_rows);
    v->partition_rows=NULL;
    dolly_amiga_diagnostics_release(&v->module);
}
static int inventory_open(DollyNativeInventoryView *v,
                               struct Window *parent,struct Screen *screen,
                               const DollyEndpoint *source) {
    LONG top;
    LONG width,height;
    unsigned i;
    struct NewMenu menu_items[]={
        {NM_TITLE,(STRPTR)DOLLY_TEXT(VIEW_EDIT),NULL,0,0,NULL},
        {NM_ITEM,(STRPTR)DOLLY_TEXT(COPY),(STRPTR)"C",NM_ITEMDISABLED,0,NULL},
        {NM_END,NULL,NULL,0,0,NULL}
    };
    top=(LONG)screen->BarHeight+1;
    width=screen->Width<INV_WIDTH?screen->Width:INV_WIDTH;
    height=(LONG)screen->Height-top;
    {
        LONG font_height=dolly_amiga_font(0)->tf_YSize;
        LONG wanted=header_height(font_height)+2*font_height+94;
        if(wanted<INV_HEIGHT)wanted=INV_HEIGHT;
        if(height>wanted)height=wanted;
    }
    if(dolly_amiga_diagnostics_acquire(&v->module,&v->module_entry))return 0;
    init_list(&v->rows);
    strcpy(v->ata_identify,DOLLY_TEXT(VIEW_NOT_QUERIED));
    v->selected_partition=~0u;
    copy_text(v->device_info,sizeof(v->device_info),DOLLY_TEXT(VIEW_UNAVAILABLE));
    char size[40]="";
    v->hfs_endpoint=*source;
    if(source->kind==DOLLY_ENDPOINT_UNIT || source->kind==DOLLY_ENDPOINT_PARTITION ||
       source->kind==DOLLY_ENDPOINT_LOGICAL) {
        DollySurfaceScan scan={0};
        DollyWarnings warnings={0};
        if(dolly_surface_open(&scan,source,parent,DOLLY_IO_SOURCE,0,&warnings) &&
           scan.outside_range==DOLLY_RANGE_STRICT && scan.sector_bytes==512u)
            if(source->kind!=DOLLY_ENDPOINT_UNIT ||
               dolly_apple_media_probe(scan.source,0,scan.total*512u)==DOLLY_APPLE_APM)
                inventory_hfs_volume(v,parent,scan.source,scan.first_lba*512u,scan.total*512u);
        dolly_surface_close(&scan);
        dolly_warnings_clear(&warnings);
    }
    if(v->hfs_file) {
        copy_text(v->device_info,sizeof(v->device_info),source->path);
    } else if((source->kind==DOLLY_ENDPOINT_UNIT || source->kind==DOLLY_ENDPOINT_PARTITION) &&
       dolly_amiga_parse_unit(source->path,v->driver,sizeof(v->driver),&v->unit)) {
        char device_name[112];
        int queried=dolly_amiga_device_query(v->driver,v->unit,
                           device_name,sizeof(device_name),
                           size,sizeof(size),&v->geometry,1,
                           v->ata_identify,sizeof(v->ata_identify));
        if(queried && v->geometry.capacity_valid) {
            v->verified=1;
            copy_text(v->device_info,sizeof(v->device_info),device_name);
            if(dolly_amiga_inventory_scan(v->driver,v->unit,
                                          &v->geometry,&v->map)) {
                const unsigned count=v->map.count<DOLLY_PART_MAX?v->map.count:DOLLY_PART_MAX;
                if(count && !(v->partition_rows=AllocVec(count*sizeof(*v->partition_rows),MEMF_PUBLIC|MEMF_CLEAR))) {
                    inventory_close(v);
                    return 0;
                }
                for(i=0;i<count;++i) {
                    const DollyInventoryPartitionText row={&v->map.parts[i],i+1u,add_row,v};
                    if(!dolly_amiga_operation_call(v->module,v->module_entry,DOLLY_DIAG_INVENTORY_ROW,&row,NULL)) {
                        inventory_close(v);
                        return 0;
                    }
                }
                if(v->map.rdb_capacity_mismatch)
                    copy_text(v->status,sizeof(v->status),v->map.status);
            } else {
                if(v->map.status[0])
                    copy_text(v->status,sizeof(v->status),v->map.status);
                else
                    copy_text(v->status,sizeof(v->status),
                              DOLLY_TEXT(VIEW_PART_SCAN_UNAVAILABLE));
            }
        } else {
            copy_text(v->status,sizeof(v->status),
                      DOLLY_TEXT(VIEW_QUERY_CAPACITY_UNVERIFIED));
        }
    } else if(source->kind==DOLLY_ENDPOINT_FILE) {
        inventory_hfs_file(v,parent);
        copy_text(v->device_info,sizeof(v->device_info),source->path);
    } else {
        copy_text(v->device_info,sizeof(v->device_info),
                  source->path[0]?source->path:DOLLY_TEXT(VIEW_NO_SOURCE));
        copy_text(v->status,sizeof(v->status),
                  DOLLY_TEXT(VIEW_SOURCE_INFO_UNSUPPORTED));
    }
    if(v->hfs_file) {
        LONG preferred=20*dolly_amiga_font(0)->tf_YSize+52;
        LONG available=(LONG)screen->Height-top;
        height=preferred<available?preferred:available;
    }
    /* A zero-partition result is NOT a LISTVIEW with placeholder
     * nodes. Display that state as plain text instead. */
    init_list(&v->header_rows);
    InventoryHeaderOutput output={v,0};
    const DollyInventoryHeader header={
        v->driver,v->device_info,size,v->ata_identify,v->unit,v->verified?&v->geometry:NULL,
        add_header,&output
    };
    if(!v->hfs_file &&
       (!dolly_amiga_operation_call(v->module,v->module_entry,DOLLY_DIAG_INVENTORY_HEADER,&header,NULL) ||
        output.next!=DOLLY_INVENTORY_HEADER_ROWS)) {
        inventory_close(v);
        return 0;
    }
    if(!v->status[0])
        copy_text(v->status,sizeof(v->status),DOLLY_TEXT(VIEW_CLICK_TO_COPY));
    DollyWindowFit fit={0};
    const char *title=DOLLY_TEXT(VIEW_INFO_TITLE);
    const LONG available=(LONG)screen->Height-top;
    int use_room=0;
    v->visual=GetVisualInfo(screen,TAG_DONE);
    if(!v->visual)goto layout_error;
retry_inventory_window:
    if(use_room){height=available;width=screen->Width;}
    if(!dolly_amiga_window_fits(&fit,v->hfs_file?220:INV_MIN_WIDTH,v->hfs_file?100:INV_MIN_HEIGHT,screen->Width,available))goto layout_error;
    v->window=OpenWindowTags(NULL,
                  WA_PubScreen,(ULONG)screen,
                  WA_Title,(ULONG)title,
                  WA_Left,(ULONG)((screen->Width-width)/2),WA_Top,(ULONG)top,
                  WA_Width,(ULONG)width,WA_Height,(ULONG)height,
                  WA_MinWidth,v->hfs_file?220:INV_MIN_WIDTH,WA_MinHeight,v->hfs_file?100:INV_MIN_HEIGHT,
                  WA_MaxWidth,(ULONG)screen->Width,WA_MaxHeight,(ULONG)screen->Height,
                  WA_SizeGadget,TRUE,WA_SizeBBottom,TRUE,
                  WA_DragBar,TRUE,DOLLY_WINDOW_FRAME,
                  WA_CloseGadget,TRUE,WA_Activate,TRUE,
                  WA_SmartRefresh,TRUE,
                  WA_IDCMP,LISTVIEWIDCMP|BUTTONIDCMP|
                           IDCMP_CLOSEWINDOW|IDCMP_REFRESHWINDOW|IDCMP_NEWSIZE|
                           IDCMP_MENUPICK,
                  TAG_DONE);
    if(!v->window)goto layout_error;
    SetFont(v->window->RPort,v->use_topaz?dolly_amiga_topaz():dolly_amiga_font(0));
    {
        struct Window *w=v->window;
        LONG minimum=minimum_height(w), min_width=INV_MIN_WIDTH;
        if(v->hfs_file)hfs_inventory_minimum(v,&min_width,&minimum);
        if(!dolly_amiga_window_fits(&fit,min_width,minimum,w->Width,w->Height)) {
            dolly_amiga_frame_close(w);
            v->window=NULL;
            if(!use_room && min_width<=screen->Width && minimum<=available) {
                use_room=1;
                goto retry_inventory_window;
            }
            if(!v->use_topaz && dolly_amiga_topaz() && dolly_amiga_topaz()!=dolly_amiga_font(0)) {
                v->use_topaz=use_room=1;
                goto retry_inventory_window;
            }
            (void)dolly_amiga_window_fits(&fit,min_width,minimum,screen->Width,available);
            goto layout_error;
        }
        if(!WindowLimits(w,min_width,minimum,screen->Width,available))goto layout_error;
    }
    if(v->hfs_file) {
        if(rebuild_hfs_inventory(v))return 1;
        inventory_close(v);
        return 0;
    }
    v->menu=CreateMenus(menu_items,TAG_DONE);
    if(!v->menu || !LayoutMenus(v->menu,v->visual,TAG_DONE) ||
       !SetMenuStrip(v->window,v->menu) || !rebuild_gadgets(v,1)) {
        inventory_close(v);
        return 0;
    }
    return 1;
layout_error:
    dolly_amiga_window_error(parent,title,&fit,v->use_topaz);
    inventory_close(v);
    return 0;
}
static void inventory_pump(DollyNativeInventoryView *v) {
    struct IntuiMessage *msg;
    int relayout=0,details_changed=0;
    if(!v || !v->window)return;
    while((msg=dolly_amiga_frame_message(v->window->UserPort))!=NULL) {
        ULONG cls=msg->Class;
        UWORD id=0,code=msg->Code;
        const char *row=NULL;
        if(cls==IDCMP_GADGETUP && msg->IAddress)
            id=((struct Gadget *)msg->IAddress)->GadgetID;
        if(cls==IDCMP_NEWSIZE)relayout=1;
        if(cls==IDCMP_REFRESHWINDOW){
            GT_BeginRefresh(v->window);
            if(!relayout && !details_changed)paint(v,v->window->WScreen);
            GT_EndRefresh(v->window,TRUE);
        }
        GT_ReplyIMsg(msg);
        if(cls==IDCMP_CLOSEWINDOW || id==INV_CLOSE_ID) {
            inventory_close(v);return;
        }
        if(v->hfs_file) {
            if(!relayout && id==INV_BLESS_ID){change_system_folder(v);relayout=1;}
            if(id==INV_SYSTEM_ID && code<v->hfs_snapshot.count) {
                v->hfs_selected=code;
                if(!relayout) {
                    paint_hfs_inventory(v);
                    GT_SetGadgetAttrs(v->hfs_bless,v->window,NULL,GA_Disabled,
                                      (ULONG)!hfs_bless_enabled(v),TAG_DONE);
                }
            }
            continue;
        }
        if(!relayout && id==INV_BACKUP_ID)backup_partition_table(v);
        if(id==INV_RESTORE_ID)restore_partition_table(v);
        if(id==INV_HEADER_ID && (unsigned)code<DOLLY_INVENTORY_HEADER_ROWS) {
            row=v->header_text[code];
        } else if(id==INV_PART_ID && (unsigned)code<v->count) {
            if((unsigned)code!=v->selected_partition) {
                v->selected_partition=(unsigned)code;
                details_changed=1;
            }
        } else if(!details_changed && id==INV_DETAIL_ID &&
                  (unsigned)code<v->detail_count) {
            v->selected_detail=(unsigned)code;
            row=v->detail_text[code];
        }
        if(row) {
            v->clipboard_row=row;
            OnMenu(v->window,INV_COPY_MENU);
            copy_selected_row(v);
        }
        if(cls==IDCMP_MENUPICK && code==INV_COPY_MENU)
            copy_selected_row(v);
    }
    if((relayout || details_changed) &&
       !(v->hfs_file?rebuild_hfs_inventory(v):rebuild_gadgets(v,details_changed)))
        inventory_close(v);
}

static void inventory_refresh_font(DollyNativeInventoryView *v) {
    struct Window *w=v->window;
    LONG minimum,available;
    if(!w)return;
    SetFont(w->RPort,v->use_topaz?dolly_amiga_topaz():dolly_amiga_font(0));
    minimum=minimum_height(w);
    available=(LONG)w->WScreen->Height-w->TopEdge;
    LONG min_width=INV_MIN_WIDTH;
    if(v->hfs_file)hfs_inventory_minimum(v,&min_width,&minimum);
    if(minimum>available || min_width>w->WScreen->Width ||
       !WindowLimits(w,min_width,minimum,w->WScreen->Width,available)) {
        inventory_close(v);
        return;
    }
    if(w->Height<minimum || w->Width<min_width)
        SizeWindow(w,larger(w->Width,min_width)-w->Width,
                   larger(w->Height,minimum)-w->Height); /* IDCMP_NEWSIZE rebuilds the lists. */
    else if(!(v->hfs_file?rebuild_hfs_inventory(v):rebuild_gadgets(v,0)))inventory_close(v);
}

/* Release only after the handler has returned; GadTools nodes and
 * the HFS row-render hook refer to this state until the window closes. */
static void retire_closed_inventory(void) {
    if(view && !view->window) {
        FreeVec(view);
        view=NULL;
    }
}

int dolly_inventory_view_open(struct Window *parent,struct Screen *screen,
                              const DollyEndpoint *source) {
    if(!screen || !source)return 0;
    if(view)return 1;
    view=AllocVec(sizeof(*view),MEMF_PUBLIC|MEMF_CLEAR);
    if(!view)return 0;
    if(inventory_open(view,parent,screen,source))return 1;
    dolly_inventory_view_close();
    return 0;
}

ULONG dolly_inventory_view_signal(void) {
    return view && view->window ? 1UL<<view->window->UserPort->mp_SigBit : 0;
}

void dolly_inventory_view_pump(void) {
    if(view)inventory_pump(view);
    retire_closed_inventory();
}

void dolly_inventory_view_close(void) {
    inventory_close(view);
    retire_closed_inventory();
}

void dolly_inventory_view_refresh_font(void) {
    if(view)inventory_refresh_font(view);
    retire_closed_inventory();
}
