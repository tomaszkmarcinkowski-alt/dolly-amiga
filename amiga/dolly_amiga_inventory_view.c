#include "dolly_amiga_frame.h"
#include "dolly_amiga_fonts.h"
/* Sheep Inventory: device snapshot and explicit RDB backup/restore.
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
#include "dolly_amiga_diagnostic_file.h"
#include "dolly_amiga_raw_output.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#define INV_CLOSE_ID 601u
#define INV_PART_ID 602u
#define INV_BACKUP_ID 603u
#define INV_RESTORE_ID 604u
#define INV_DETAIL_ID 605u
#define INV_HEADER_ID 606u
#define INV_BLESS_ID 607u
#define INV_COPY_MENU FULLMENUNUM(0,0,NOSUB)
#define INV_MAX_PARTITIONS DOLLY_PART_MAX
#define INV_WIDTH 606
#define INV_MIN_WIDTH 504
#define INV_HEIGHT 246
#define INV_MIN_HEIGHT 230
#define INV_MARGIN 16
#define INV_HEADER_TOP 5
#define INV_BUTTON_WIDTH 136
#define INV_STATUS_HEIGHT 16
extern struct Library *AslBase;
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
    struct Node *n;
    unsigned i=v->count;
    if(i>=INV_MAX_PARTITIONS)return;
    copy_text(v->row_text[i],sizeof(v->row_text[i]),description);
    n=&v->nodes[i];
    memset(n,0,sizeof(*n));
    n->ln_Name=v->row_text[i];
    AddTail(&v->rows,n);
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
    ng.ng_TextAttr=dolly_amiga_text_attr(0);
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
    ng.ng_TextAttr=dolly_amiga_text_attr(0);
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
static void paint(DollyNativeInventoryView *v,struct Screen *screen) {
    struct DrawInfo *info;
    struct Window *w=v->window;
    LONG caption,left;
    char line[88];
    if(!w)return;
    info=GetScreenDrawInfo(screen);
    if(!info)return;
    caption=partition_caption_top(w)+w->RPort->TxBaseline;
    left=(LONG)w->BorderLeft+INV_MARGIN;
    sprintf(line,"%lu %sPartitions:",(unsigned long)v->count,
            v->map.format==DOLLY_NATIVE_PARTITION_MBR?"MBR ":
            v->map.format==DOLLY_NATIVE_PARTITION_RDB?"RDB ":"");
    draw_text(w,info,left,caption,details_x(v)-4,line);
    if(v->count)
        draw_text(w,info,details_x(v),caption,w->Width-w->BorderRight-INV_MARGIN,
                  v->detail_count?"Partition details":"Select a partition");
    if(!v->count)
        draw_text(w,info,left+4,partition_list_top(w)+w->RPort->TxBaseline,w->Width-w->BorderRight-INV_MARGIN,
                  "No partitions to display");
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
    struct DrawInfo *info=GetScreenDrawInfo(w->WScreen);
    copy_text(v->status,sizeof(v->status),message);
    if(!info)return;
    paint_status(v,info);
    FreeScreenDrawInfo(w->WScreen,info);
}
static void copy_selected_row(DollyNativeInventoryView *v) {
    if(v->clipboard_row)
        set_status(v,dolly_amiga_copy_text(v->clipboard_row)?
                   "Copied to Clipboard":"Clipboard copy failed");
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
    LONG button_width=TextLength(w->RPort,(STRPTR)"Restore RDB",11)+16;
    LONG backup_width=TextLength(w->RPort,(STRPTR)"Backup MBR",10)+16;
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
        if(v->hfs_path[0]) {
            LONG bw=TextLength(w->RPort,(STRPTR)"Change System Folder",20)+24;
            last=create_button(last,v,left,button_top,bw,INV_BLESS_ID,
                (STRPTR)"Change System Folder",(ULONG)(!v->hfs_file || !AslBase ||
                    dolly_amiga_operation_status(DOLLY_OPERATION_HFS)!=NULL));
            if(!last)return 0;
        } else {
        last=create_button(last,v,left,button_top,button_width,
                           INV_BACKUP_ID,(STRPTR)(mbr?"Backup MBR":"Backup RDB"),
                           (ULONG)!backup_available(v));
        if(!last)return 0;
        last=create_button(last,v,(left+right-button_width)/2,
                           button_top,button_width,INV_RESTORE_ID,
                           (STRPTR)"Restore RDB",FALSE);
        if(!last)return 0;
        }
    }
    last=create_button(last,v,right-button_width,button_top,button_width,
                       INV_CLOSE_ID,(STRPTR)"Close",FALSE);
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
    DollyWarnings summary={.window_title="Dolly - Operation summary"};
    if(dolly_warning_add(&summary,title,text,"OK")) {
        if(recovery) {
            char path[290];
            snprintf(path,sizeof(path),"Recovery copy saved as \"%s\".",recovery);
            (void)dolly_warning_add(&summary,"Recovery copy",path,"OK");
        }
        if(detail)(void)dolly_warning_add(&summary,"Details",detail,"OK");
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
        ASLFR_TitleText,(ULONG)(mbr?"Save MBR backup":"Save RDB backup"),
        ASLFR_InitialFile,(ULONG)(mbr?"dolly-mbr.bin":"dolly-rdb.bin"),TAG_DONE);
    if(!fr) {
        set_status(v,"Could not open save requester");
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
        set_status(v,"Invalid backup filename or drawer");
        return;
    }
    if(!path_is_unused((STRPTR)path)) {
        set_status(v,"Destination exists or inaccessible");
        return;
    }
    strcpy(partial,path);
    strcat(partial,".part");
    if(!path_is_unused((STRPTR)partial)) {
        set_status(v,"Temporary backup file unavailable");
        return;
    }
    prefix=(size_t)((const char *)FilePart((STRPTR)path)-path);
    memcpy(output_drawer,path,prefix);
    output_drawer[prefix]=0;
    drawer_lock=Lock((STRPTR)output_drawer,ACCESS_READ);
    if(!drawer_lock) {
        set_status(v,"Could not lock the backup drawer");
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
        set_status(v,"Partition table backup cancelled");
        return;
    }
    handle=Open((STRPTR)partial,MODE_NEWFILE);
    if(!handle) {
        dolly_amiga_read_guard_close(&guard);
        set_status(v,"Could not create backup file");
        return;
    }
    ok=dolly_amiga_partition_backup(v->driver,v->unit,&v->geometry,
                                   v->map.format,blocks,handle,&exported);
    dolly_amiga_read_guard_close(&guard);
    if(!Close(handle))ok=0;
    published=ok && path_is_unused((STRPTR)path) && Rename((STRPTR)partial,(STRPTR)path);
    if(published) {
        set_status(v,mbr?"MBR backup saved":"RDB backup saved");
    } else if(DeleteFile((STRPTR)partial)) {
        detail="The backup could not be published. The temporary file was removed.";
        set_status(v,"Partition table backup failed");
    } else {
        detail="The backup could not be published. The temporary .part file remains.";
        set_status(v,"Backup failed. .part file remains");
    }
    {
        char text[500],bytes[21];
        const char *operation=mbr?"Backup MBR":"Backup RDB";
        dolly_surface_log_decimal(bytes,(uint64_t)exported*512u);
        snprintf(text,sizeof(text),
                 "%s - %s\nSource: \"%s / Unit %lu\"\nDestination: \"%s\"\n"
                 "%s: %lu of %lu.\n%s: %s.",
                 operation,published?"Completed":"Failed",v->driver,(unsigned long)v->unit,path,
                 published?"Sectors exported":"Complete sectors staged",(unsigned long)exported,
                 (unsigned long)blocks,published?"Output file bytes":"Bytes in complete staged sectors",bytes);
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
    dolly_amiga_easy_request(v->window,"Dolly - Restore RDB",reason,"OK",NULL,NULL);
}
static void restore_partition_table(DollyNativeInventoryView *v) {
    char input[256],recovery[256],warning[128];
    BPTR file,image_lock,recovery_lock;
    const char *reason;
    DollyRdbRestoreResult result;
    if(v->driver[0])
        snprintf(warning,sizeof(warning),"Restore RDB on %s / Unit %lu.",
                 v->driver,(unsigned long)v->unit);
    else snprintf(warning,sizeof(warning),"Restore RDB on the selected device.");
    if(!dolly_amiga_confirm_destructive(v->window,warning))return;
    if(!restore_available(v)) {
        reason=!AslBase?"The ASL file requester is unavailable.":
               !v->verified?"Cannot verify the target device and geometry.":
               v->map.format==DOLLY_NATIVE_PARTITION_MBR?
                   "The target contains MBR. Restore RDB requires an existing RDB.":
               v->map.format!=DOLLY_NATIVE_PARTITION_RDB?
                   "No compatible RDB was found on the target.":
               strcmp(v->driver,"scsi.device")!=0?
                   "Restore RDB requires ROM scsi.device.":
                   "The target's reserved RDB area is outside the supported range.";
        show_restore_failure(v,reason);
        return;
    }
    if(!dolly_amiga_pick_rdb_file(v->window,0,input) ||
       !dolly_amiga_pick_rdb_file(v->window,1,recovery))return;
    file=Open((STRPTR)input,MODE_OLDFILE);
    if(!file) {
        show_restore_failure(v,"Could not open the RDB backup.");
        return;
    }
    image_lock=DupLockFromFH(file);
    recovery_lock=dolly_amiga_lock_rdb_drawer(recovery);
    if(!image_lock || !recovery_lock) {
        if(image_lock)UnLock(image_lock);
        if(recovery_lock)UnLock(recovery_lock);
        Close(file);
        show_restore_failure(v,"Cannot verify the backup and recovery locations.");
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
    else set_status(v,"RDB checked. Reopen Inventory to refresh the device snapshot.");
    {
        char text[624];
        const char *outcome=reason?
            (!strcmp(reason,"Restore RDB cancelled.")?"Cancelled":"Failed"):
            (result.written_verified?"Completed":"Already matches the backup");
        snprintf(text,sizeof(text),
                 "Restore RDB - %s\nSource: \"%s\"\nDestination: \"%s / Unit %lu\"\n"
                 "Sectors compared: %lu of %lu.\nSectors already identical: %lu.\n"
                 "Sectors written and verified: %lu (%lu bytes).",
                 outcome,input,v->driver,(unsigned long)v->unit,
                 (unsigned long)result.compared,(unsigned long)v->map.rdb_backup_blocks,
                 (unsigned long)result.identical,(unsigned long)result.written_verified,
                 (unsigned long)result.written_verified*512u);
        if(result.final_check_started) {
            size_t used=strlen(text);
            snprintf(text+used,sizeof(text)-used,"\nSectors matching on final reread: %lu of %lu.",
                     (unsigned long)result.final_verified,(unsigned long)v->map.rdb_backup_blocks);
        }
        show_metadata_summary(v,"Restore RDB",text,reason,result.recovery_saved?recovery:NULL);
    }
}

typedef struct BlessRows {
    struct List list;
    struct Node rows[DOLLY_MAC_SYSTEM_FOLDER_LIMIT];
} BlessRows;

static void paint_system_version(struct Window *w,APTR visual,LONG x,LONG y,LONG right,
                                 LONG height,const char *detail) {
    struct DrawInfo *info=GetScreenDrawInfo(w->WScreen);
    if(!info)return;
    const struct TagItem frame[]={{GT_VisualInfo,(ULONG)visual},{GTBB_Recessed,TRUE},{TAG_DONE,0}};
    SetDrMd(w->RPort,JAM1);
    SetAPen(w->RPort,info->dri_Pens[BACKGROUNDPEN]);
    RectFill(w->RPort,x+2,y+2,right-3,y+height-3);
    DrawBevelBoxA(w->RPort,x,y,right-x,height,frame);
    draw_text(w,info,x+6,y+(height-w->RPort->TxHeight)/2+w->RPort->TxBaseline,right-6,detail);
    FreeScreenDrawInfo(w->WScreen,info);
}

static int pick_system_folder(struct Window *parent,DollyMacSystemFolders *list) {
    enum { PICK=701, BLESS, CANCEL };
    struct Screen *screen=parent->WScreen;
    LONG width=screen->Width<610?screen->Width:610;
    LONG height=screen->Height<198?screen->Height-12:186;
    if(width<312 || height<110)return -1;
    struct Window *w=OpenWindowTags(NULL,WA_PubScreen,(ULONG)screen,
        WA_Title,(ULONG)"Dolly - Change System Folder",WA_Width,width,WA_Height,height,
        WA_Left,(screen->Width-width)/2,WA_Top,(screen->Height-height)/2,
        WA_DragBar,TRUE,WA_DepthGadget,TRUE,WA_CloseGadget,TRUE,WA_Activate,TRUE,
        WA_SmartRefresh,TRUE,WA_IDCMP,LISTVIEWIDCMP|BUTTONIDCMP|IDCMP_CLOSEWINDOW|IDCMP_REFRESHWINDOW,
        TAG_DONE);
    if(!w)return -1;
    dolly_amiga_window_font(w,0);
    APTR visual=GetVisualInfo(screen,TAG_DONE);
    BlessRows *storage=calloc(1,sizeof(*storage));
    struct Gadget *gads=NULL,*prev=NULL,*bless=NULL;
    int result=-1;
    if(!visual || !storage)goto done;
    init_list(&storage->list);
    unsigned selected=~0u;
    for(unsigned i=0;i<list->count;++i) {
        storage->rows[i].ln_Name=list->folders[i].path;
        AddTail(&storage->list,&storage->rows[i]);
        if(list->folders[i].cnid==list->current_cnid)selected=i;
    }
    prev=CreateContext(&gads);
    if(!prev)goto done;
    LONG x=w->BorderLeft+12, y=w->BorderTop+8;
    LONG right=w->Width-w->BorderRight-12;
    LONG bottom=w->Height-w->BorderBottom-8;
    LONG h=w->RPort->TxHeight+6, by=bottom-h, vy=by-h-4;
    if(vy-y-3<h)goto done;
    struct NewGadget ng={0};
    ng.ng_VisualInfo=visual;ng.ng_TextAttr=dolly_amiga_text_attr(0);
    ng.ng_LeftEdge=(WORD)x;ng.ng_TopEdge=(WORD)y;
    ng.ng_Width=(WORD)(right-x);ng.ng_Height=(WORD)(vy-y-3);
    ng.ng_GadgetID=PICK;
    prev=CreateGadget(LISTVIEW_KIND,prev,&ng,GTLV_Labels,(ULONG)&storage->list,
        GTLV_ShowSelected,0,GTLV_Selected,(ULONG)selected,
        GTLV_Top,(ULONG)(selected<list->count?selected:0u),TAG_DONE);
    if(!prev)goto done;
    char detail[112]="";
    LONG bw=(right-x-16)/2;
    ng.ng_TopEdge=(WORD)by;ng.ng_Height=(WORD)h;ng.ng_Width=(WORD)bw;
    ng.ng_GadgetText=(STRPTR)"Bless";ng.ng_GadgetID=BLESS;
    bless=prev=CreateGadget(BUTTON_KIND,prev,&ng,GA_Disabled,TRUE,TAG_DONE);
    if(!prev)goto done;
    ng.ng_LeftEdge=(WORD)(right-bw);ng.ng_GadgetText=(STRPTR)"Cancel";ng.ng_GadgetID=CANCEL;
    prev=CreateGadget(BUTTON_KIND,prev,&ng,TAG_DONE);
    if(!prev)goto done;
    AddGList(w,gads,(ULONG)-1,-1,NULL);
    RefreshGList(gads,w,NULL,-1);
    GT_RefreshWindow(w,NULL);
    for(;;) {
        int enabled=0;
        if(selected<list->count) {
            const DollyMacSystemFolder *row=&list->folders[selected];
            snprintf(detail,sizeof(detail),"Mac OS %u.%u.%u%s",row->version.major,row->version.minor,
                     row->version.patch,row->cnid==list->current_cnid?" (current System Folder)":
                     dolly_mac_system_newer_than_81(row->version)?" (newer than 8.1)":"");
            enabled=row->cnid!=list->current_cnid && !dolly_mac_system_newer_than_81(row->version);
        } else strcpy(detail,"Select a System Folder.");
        paint_system_version(w,visual,x,vy,right,h,detail);
        GT_SetGadgetAttrs(bless,w,NULL,GA_Disabled,(ULONG)!enabled,TAG_DONE);
        int selected_row=0;
        while(!selected_row) {
            WaitPort(w->UserPort);
            struct IntuiMessage *msg;
            while((msg=GT_GetIMsg(w->UserPort))!=NULL) {
                ULONG cls=msg->Class;
                UWORD code=msg->Code,id=0;
                if(cls==IDCMP_GADGETUP && msg->IAddress)
                    id=((struct Gadget *)msg->IAddress)->GadgetID;
                if(cls==IDCMP_REFRESHWINDOW){
                    GT_BeginRefresh(w);
                    paint_system_version(w,visual,x,vy,right,h,detail);
                    GT_EndRefresh(w,TRUE);
                }
                GT_ReplyIMsg(msg);
                if(cls==IDCMP_CLOSEWINDOW || id==CANCEL)goto done;
                if(id==BLESS && enabled){result=(int)selected;goto done;}
                if(id==PICK && code<list->count){selected=code;selected_row=1;break;}
            }
        }
    }
done:
    CloseWindow(w);
    if(gads)FreeGadgets(gads);
    if(visual)FreeVisualInfo(visual);
    free(storage);
    return result;
}

static int is_flat_hfs_file(const char *path) {
    DollyBlockSource *source=NULL;
    DollyAmigaDiagnosticFile reader={0};
    uint64_t size=0;
    BPTR file=Open((STRPTR)path,MODE_OLDFILE);
    int hfs=file && dolly_amiga_diagnostic_open(&reader,file,&source,&size)==DOLLY_BLOCK_OK &&
        size<=INT32_MAX && dolly_apple_media_probe(source,0,size)==DOLLY_APPLE_HFS;
    dolly_block_close(source);
    dolly_amiga_diagnostic_dispose(&reader);
    if(file)Close(file);
    return hfs;
}

static void borrow_hfs_output(void *output) { (void)output; }

static void change_system_folder(DollyNativeInventoryView *v) {
    enum { BATCH=16384 };
    DollyBlockSource *source=NULL,*staged=NULL;
    DollyAmigaDiagnosticFile reader={0};
    DollyAmigaHfs hfs={0};
    DollyHfsPluginResult result;
    DollyRawOutput *output=NULL;
    DollyMacSystemFolders *rows=NULL;
    struct FileRequester *fr=NULL;
    unsigned char *block=NULL;
    uint64_t bytes=0;
    BPTR drawer=0,file=0;
    const char *why=NULL;
    char name[256],question[256];
    if(!v->hfs_file || !AslBase)return;
    why="Could not open the HFS image read-only.";
    file=Open((STRPTR)v->hfs_path,MODE_OLDFILE);
    if(!file || dolly_amiga_diagnostic_open(&reader,file,&source,&bytes)!=DOLLY_BLOCK_OK)goto done;
    why="Not enough memory to list System Folders.";
    rows=malloc(sizeof(*rows));
    if(!rows)goto done;
    why=dolly_amiga_hfs_list_system_folders(&hfs,source,bytes,rows);
    if(why)goto done;
    if(!rows->count){why="No folder with a readable System and Finder was found.";goto done;}
    int choice=pick_system_folder(v->window,rows);
    if(choice<0)goto done;
    const DollyMacSystemFolder *row=&rows->folders[choice];
    why=dolly_amiga_hfs_call(&hfs,DOLLY_HFS_OP_BLESS_VIEW,source,0,bytes,row->cnid,&result);
    if(why)goto done;
    fr=(struct FileRequester *)AllocAslRequestTags(ASL_FileRequest,ASL_FuncFlags,(ULONG)FILF_SAVE,
        ASLFR_Window,(ULONG)v->window,ASLFR_TitleText,(ULONG)"Save blessed HFS copy",
        ASLFR_InitialFile,(ULONG)"blessed.hfv",TAG_DONE);
    if(!fr){why="Could not open save requester.";goto done;}
    if(!AslRequest(fr,NULL))goto done;
    why="Invalid destination filename or drawer.";
    if(!fr->fr_File || !*fr->fr_File || strpbrk((const char *)fr->fr_File,":/") ||
       strlen((const char *)fr->fr_File)>=sizeof(name) || !fr->fr_Drawer ||
       !(drawer=Lock(fr->fr_Drawer,SHARED_LOCK)))goto done;
    strcpy(name,(const char *)fr->fr_File);
    FreeAslRequest(fr);fr=NULL;
    why=NULL;
    snprintf(question,sizeof(question),"Bless %.110s (Mac OS %u.%u.%u) in a new FileDisk?\nThe original image stays read-only.",
             row->path,row->version.major,row->version.minor,row->version.patch);
    if(dolly_amiga_easy_request(v->window,"Change System Folder",question,"Write copy","Cancel",NULL)!=1)goto done;
    why="Not enough memory to write the HFS copy.";
    block=malloc(BATCH);if(!block)goto done;
    why=dolly_amiga_raw_output_open(&output,drawer,name,bytes,BATCH);
    if(why)goto done;
    set_status(v,"Writing and verifying the new HFS copy...");
    for(uint64_t at=0;at<bytes;) {
        const size_t amount=bytes-at<BATCH?(size_t)(bytes-at):BATCH;
        if(dolly_block_read(hfs.view,at,block,amount).status!=DOLLY_BLOCK_OK ||
           dolly_amiga_raw_output_write(output,at,block,amount,1)!=DOLLY_WRITE_VERIFIED) {
            why="Could not read the HFS source or verify the new copy.";goto done;
        }
        at+=amount;
    }
    why="The staged HFS copy could not be verified.";
    if(!dolly_amiga_raw_output_reopen_readonly(output) ||
       dolly_block_open_backend(bytes,dolly_amiga_raw_output_read,borrow_hfs_output,output,&staged)!=DOLLY_BLOCK_OK ||
       dolly_amiga_hfs_call(&hfs,DOLLY_HFS_OP_AUDIT,staged,0,bytes,0,&result) ||
       result.audit_status!=DOLLY_HFS_AUDIT_OK || !result.detail.audit.ownership_scanned)goto done;
    unsigned char blessed[4];
    if(dolly_block_read(staged,2u*512u+92u,blessed,sizeof(blessed)).status!=DOLLY_BLOCK_OK ||
       (((uint32_t)blessed[0]<<24)|((uint32_t)blessed[1]<<16)|((uint32_t)blessed[2]<<8)|blessed[3])!=row->cnid)
        goto done;
    dolly_block_close(staged);staged=NULL;
    why=dolly_amiga_raw_output_close(&output,1);
    if(!why)set_status(v,"System Folder blessed in new copy; source unchanged.");
done:
    dolly_block_close(staged);
    {
        const char *cleanup=dolly_amiga_raw_output_close(&output,0);
        if(cleanup)why=cleanup;
    }
    if(fr)FreeAslRequest(fr);
    if(drawer)UnLock(drawer);
    if(why) {
        set_status(v,why);
        dolly_amiga_easy_request(v->window,"Change System Folder",why,"OK",NULL,NULL);
    }
    dolly_amiga_hfs_close(&hfs);
    dolly_block_close(source);
    dolly_amiga_diagnostic_dispose(&reader);
    if(file)Close(file);
    free(rows);free(block);
}

void dolly_inventory_view_close(DollyNativeInventoryView *v) {
    if(!v)return;
    if(v->window) {
        if(v->menu)ClearMenuStrip(v->window);
        dolly_amiga_frame_close(v->window);
        v->window=NULL;
    }
    if(v->menu){FreeMenus(v->menu);v->menu=NULL;}
    if(v->gadgets){FreeGadgets(v->gadgets);v->gadgets=NULL;}
    if(v->visual){FreeVisualInfo(v->visual);v->visual=NULL;}
    dolly_amiga_diagnostics_release(&v->module);
}
int dolly_inventory_view_open(DollyNativeInventoryView *v,
                               struct Screen *screen,
                               const DollyEndpoint *source) {
    LONG top;
    LONG width,height;
    unsigned i;
    static struct NewMenu menu_items[]={
        {NM_TITLE,(STRPTR)"Edit",NULL,0,0,NULL},
        {NM_ITEM,(STRPTR)"Copy",(STRPTR)"C",NM_ITEMDISABLED,0,NULL},
        {NM_END,NULL,NULL,0,0,NULL}
    };
    if(!v || !screen || !source)return 0;
    if(v->window)return 1;
    top=(LONG)screen->BarHeight+1;
    width=screen->Width<INV_WIDTH?screen->Width:INV_WIDTH;
    height=(LONG)screen->Height-top;
    {
        LONG font_height=dolly_amiga_font(0)->tf_YSize;
        LONG wanted=header_height(font_height)+2*font_height+94;
        if(wanted<INV_HEIGHT)wanted=INV_HEIGHT;
        if(height>wanted)height=wanted;
    }
    memset(v,0,sizeof(*v));
    if(dolly_amiga_diagnostics_acquire(&v->module,&v->module_entry))return 0;
    init_list(&v->rows);
    strcpy(v->ata_identify,"Not queried");
    v->selected_partition=~0u;
    copy_text(v->device_info,sizeof(v->device_info),"Unavailable");
    char size[40]="";
    if((source->kind==DOLLY_ENDPOINT_UNIT || source->kind==DOLLY_ENDPOINT_PARTITION) &&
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
                for(i=0;i<v->map.count && i<DOLLY_PART_MAX;++i) {
                    const DollyInventoryPartitionText row={&v->map.parts[i],i+1u,add_row,v};
                    if(!dolly_amiga_operation_call(v->module,v->module_entry,DOLLY_DIAG_INVENTORY_ROW,&row,NULL)) {
                        dolly_inventory_view_close(v);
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
                              "Partition scan unavailable");
            }
        } else {
            copy_text(v->status,sizeof(v->status),
                      "Query failed: media capacity not verified");
        }
    } else if(source->kind==DOLLY_ENDPOINT_FILE) {
        copy_text(v->hfs_path,sizeof(v->hfs_path),source->path);
        v->hfs_file=(unsigned char)is_flat_hfs_file(v->hfs_path);
        copy_text(v->device_info,sizeof(v->device_info),source->path);
        copy_text(v->status,sizeof(v->status),v->hfs_file?"Classic HFS FileDisk":"Not a supported Classic HFS FileDisk");
    } else {
        copy_text(v->device_info,sizeof(v->device_info),
                  source->path[0]?source->path:"No source");
        copy_text(v->status,sizeof(v->status),
                  "Inventory of this source type is not yet supported");
    }
    /* A zero-partition result is NOT a LISTVIEW with placeholder
     * nodes. Display that state as plain text instead. */
    init_list(&v->header_rows);
    InventoryHeaderOutput output={v,0};
    const DollyInventoryHeader header={
        v->driver,v->device_info,size,v->ata_identify,v->unit,v->verified?&v->geometry:NULL,
        add_header,&output
    };
    if(!dolly_amiga_operation_call(v->module,v->module_entry,DOLLY_DIAG_INVENTORY_HEADER,&header,NULL) ||
       output.next!=DOLLY_INVENTORY_HEADER_ROWS) {
        dolly_inventory_view_close(v);
        return 0;
    }
    if(!v->status[0])
        copy_text(v->status,sizeof(v->status),"Click a header or detail row to copy it");
    v->visual=GetVisualInfo(screen,TAG_DONE);
    if(!v->visual){dolly_inventory_view_close(v);return 0;}
    v->window=OpenWindowTags(NULL,
                  WA_PubScreen,(ULONG)screen,
                  WA_Title,(ULONG)"Dolly - Sheep Inventory",
                  WA_Left,(ULONG)((screen->Width-width)/2),WA_Top,(ULONG)top,
                  WA_Width,(ULONG)width,WA_Height,(ULONG)height,
                  WA_MinWidth,INV_MIN_WIDTH,WA_MinHeight,INV_MIN_HEIGHT,
                  WA_MaxWidth,(ULONG)screen->Width,WA_MaxHeight,(ULONG)screen->Height,
                  WA_SizeGadget,TRUE,WA_SizeBBottom,TRUE,
                  WA_DragBar,TRUE,DOLLY_WINDOW_FRAME,
                  WA_CloseGadget,TRUE,WA_Activate,TRUE,
                  WA_SmartRefresh,TRUE,
                  WA_IDCMP,LISTVIEWIDCMP|BUTTONIDCMP|
                           IDCMP_CLOSEWINDOW|IDCMP_REFRESHWINDOW|IDCMP_NEWSIZE|
                           IDCMP_MENUPICK,
                  TAG_DONE);
    if(!v->window){dolly_inventory_view_close(v);return 0;}
    dolly_amiga_window_font(v->window,0);
    {
        struct Window *w=v->window;
        LONG available=(LONG)screen->Height-top;
        LONG minimum=minimum_height(w);
        if(minimum>w->Height ||
           !WindowLimits(w,INV_MIN_WIDTH,minimum,screen->Width,available)) {
            dolly_inventory_view_close(v);
            return 0;
        }
    }
    v->menu=CreateMenus(menu_items,TAG_DONE);
    if(!v->menu || !LayoutMenus(v->menu,v->visual,TAG_DONE) ||
       !SetMenuStrip(v->window,v->menu) || !rebuild_gadgets(v,1)) {
        dolly_inventory_view_close(v);
        return 0;
    }
    return 1;
}
void dolly_inventory_view_pump(DollyNativeInventoryView *v) {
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
            dolly_inventory_view_close(v);return;
        }
        if(!relayout && id==INV_BACKUP_ID)backup_partition_table(v);
        if(id==INV_RESTORE_ID)restore_partition_table(v);
        if(!relayout && id==INV_BLESS_ID)change_system_folder(v);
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
    if((relayout || details_changed) && !rebuild_gadgets(v,details_changed))
        dolly_inventory_view_close(v);
}

void dolly_inventory_view_refresh_font(DollyNativeInventoryView *v) {
    struct Window *w=v->window;
    LONG minimum,available;
    if(!w)return;
    dolly_amiga_window_font(w,0);
    minimum=minimum_height(w);
    available=(LONG)w->WScreen->Height-w->TopEdge;
    if(minimum>available ||
       !WindowLimits(w,INV_MIN_WIDTH,minimum,w->WScreen->Width,available)) {
        dolly_inventory_view_close(v);
        return;
    }
    if(w->Height<minimum)
        SizeWindow(w,0,minimum-w->Height); /* IDCMP_NEWSIZE rebuilds the lists. */
    else if(!rebuild_gadgets(v,0))dolly_inventory_view_close(v);
}
