#include "dolly_amiga_locale.h"
#include "dolly_amiga_operation_plugin.h"
#include "dolly_amiga_frame.h"
#include "dolly_amiga_group_frame.h"
#include "dolly_amiga_transfer_guard.h"
#include "dolly_amiga_fonts.h"
#include "dolly_amiga_about.h"
#include "dolly_amiga_disk_vet.h"
/* M1.12: responsive, two-window GadTools OperationSession demo.
 * MC68000 / AmigaOS 2.04: system pens, live window borders, aspect margins,
 * recessed 24x8 grid and incremental (not full-screen) progress painting.
 * Sheep Hide never cancels operation.
 */
#include "dolly_operation_session.h"
#include "dolly_gui_minimum.h"
#include "dolly_sheep_grid.h"
#include "dolly_amiga_progress.h"
#include "dolly_endpoint.h"
#include "dolly_amiga_endpoint_picker.h"
#include "dolly_amiga_device_query.h"
#include "dolly_amiga_requester.h"
#include "dolly_amiga_inventory_view.h"
#include "dolly_amiga_surface_scan.h"
#include "dolly_amiga_log_view.h"
#include "dolly_amiga_image.h"
#include "dolly_amiga_image_convert.h"
#include "dolly_amiga_io_settings.h"
#include "dolly_operation_pointer.h"
#include "dolly_amiga_transfer.h"
#include "dolly_amiga_plugin_catalog.h"
#include "dolly_version.h"
#include <exec/types.h>
#include <exec/libraries.h>
#include <exec/memory.h>
#include <exec/tasks.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <graphics/gfxbase.h>
#include <graphics/gfxmacros.h>
#include <graphics/rastport.h>
#include <graphics/text.h>
#include <dos/dosextens.h>
#include <devices/timer.h>
#include <libraries/gadtools.h>
#include <utility/tagitem.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/gadtools.h>
#include <proto/timer.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

/* libnix expects a pointer. NULL disables the Workbench console. */
const char *__stdiowin=NULL;

struct IntuitionBase *IntuitionBase;
struct GfxBase *GfxBase;
struct Library *GadToolsBase;
struct Library *AslBase;
struct Device *TimerBase;
/* dos.library base is initialized by the C runtime; do not replace it. */

#define COUNTER_UPDATE_STEPS 8u
#define MAIN_DETAILS_ID 201u
#define SHEEP_HIDE_ID 203u
#define SHEEP_COUNT_ID 205u
#define SHEEP_ERRORS_ID 206u
#define SHEEP_LOG_ID 220u
#define SHEEP_PAUSE_ID 221u
#define MAIN_START_ID 208u
#define MAIN_OPERATION_ID 210u
#define MAIN_SOURCE_MODE_ID 220u
#define MAIN_TARGET_MODE_ID 221u
#define MAIN_IMAGE_FORMAT_ID 222u
#define MAIN_COMPRESSION_ID 223u
#define MAIN_COPY_MODE_ID 224u
#define MAIN_VET_MODE_ID 225u
#define MAIN_STATUS_ID 211u
#define MAIN_SOURCE_ID 212u
#define MAIN_TARGET_ID 213u
#define MAIN_SETTINGS_ID 217u
#define MAIN_STOP_ID 218u
#define MAIN_PROGRESS_GAP 6
#define MAIN_GROUP_MARGIN_X 2
#define MAIN_GROUP_STROKE 2
#define MAIN_GROUP_GAP (2*MAIN_GROUP_MARGIN_X)

/* Window setup and completed summaries are not live-progress work. */
#if defined(__GNUC__) && !defined(__clang__) && defined(__OPTIMIZE__)
#define MAIN_UI_SIZE __attribute__((optimize("Os")))
#else
#define MAIN_UI_SIZE
#endif

typedef struct DemoLayout {
    LONG left, right, top, bottom;
    LONG endpoint_button_y,endpoint_frame_y,main_operation_y,main_group_bottom;
    LONG main_control_y,main_control_bottom,main_progress_y;
    LONG main_status_title_y,main_status_bottom,main_status_y;
    LONG main_status_left,main_status_right;
    LONG group_left[3],group_right[3];
    LONG progress_x, details_x, details_w;
    LONG selector_x[3],selector_w[3],selector_y,selector_h;
    LONG pad_x, pad_y;
    LONG controls_y, bar_y, grid_top, grid_bottom;
    DollySheepGrid grid;
    LONG grid_border_x;
    LONG number_w, error_x, error_w, log_x, footer_button_w, hide_x, pause_x;
} DemoLayout;
typedef struct DollyDemoView {
    int use_topaz;
    struct Window *window;
    struct Gadget *gadgets;
    struct Gadget *details, *settings, *stop;
    struct Gadget *start, *log, *pause, *count, *errors;
    const char *action_label,*dismiss_label;
    struct Gadget *device,*target_button;
    struct Gadget *selectors[3],*operation_options[2],*status;
    STRPTR mode_labels[2][5];
    DollyEndpointMode mode_ids[2][4];
    unsigned mode_count[2],mode_active[2];
    char source_label[72],target_label[72];
    char status_label[64],shown_status[96];
    char block_label[48];
    APTR visual;
    unsigned char gadgets_detached;
    unsigned counter_steps;
    ULONG displayed_percent,displayed_errors;
    unsigned displayed_timing;
    LONG bar_filled;
    int bar_disabled;
    uint64_t displayed_grid_total;
    UBYTE *cell_result;
    unsigned cell_count,cell_allocated;
    DemoLayout l;
} DollyDemoView;

static struct Screen *public_screen;
static struct Menu *settings_menu;
#define IO_SETTINGS_ITEM FULLMENUNUM(0,0,NOSUB)
#define RESUME_IMAGE_ITEM FULLMENUNUM(1,0,NOSUB)
#define ABOUT_ITEM FULLMENUNUM(1,1,NOSUB)

static struct NewMenu settings_items[]={
    {NM_TITLE,NULL,NULL,0,0,NULL},
    {NM_ITEM,NULL,NULL,0,0,NULL},
    {NM_TITLE,NULL,NULL,0,0,NULL},
    {NM_ITEM,NULL,NULL,0,0,NULL},
    {NM_ITEM,NULL,NULL,0,0,NULL},
    {NM_END,NULL,NULL,0,0,NULL}
};
static struct DrawInfo *screen_info;
static DollyOperationSession operation;
static DollyOperationTiming operation_timing;
static struct MsgPort *timing_port;
static struct timerequest *timing_request;
static uint32_t timing_frequency;
static uint64_t last_timing_display;
static unsigned timing_revision;
static char timing_caption[68];
static char elapsed_caption[32];
static DollySurfaceScan surface;
/* Retain transfer state only for Copy/Restore and their displayed result. */
static DollyAmigaTransfer *transfer;
static int transfer_result;
static UWORD transfer_operation;
static char transfer_from[72],transfer_to[72];
static unsigned char scan_result,image_result;
static DollyAmigaImage image;
static DollyAmigaImageConvert conversion;
static int conversion_result,conversion_source_valid;
static DollyImageFormat conversion_source_format;
static const char *conversion_probe_error;
static uint64_t transfer_fault_at,transfer_fault_total;
static DollyDemoView main_view, sheep_view;
static DollyEndpoint selected_source,selected_target;
static char source_file_status[64];
/* Main controls prevent opening a second picker over the active one.
 * Keep one gadget/list buffer for either role, not two permanent copies. */
static DollyEndpointPicker *endpoint_picker;
static DollyEndpoint pending_endpoint;
enum { PICKER_PENDING_NONE,PICKER_PENDING_SOURCE,PICKER_PENDING_DESTINATION };
static unsigned pending_endpoint_role;
static STRPTR demo_operations[7];
static const DollyMessage demo_descriptions[]={
    DOLLY_MSG_MAIN_HINT_SCAN,
    DOLLY_MSG_MAIN_HINT_INFO,
    DOLLY_MSG_MAIN_HINT_COPY,
    DOLLY_MSG_MAIN_HINT_RESTORE,
    DOLLY_MSG_MAIN_HINT_IMAGE,
    DOLLY_MSG_MAIN_HINT_VET,
    DOLLY_MSG_MAIN_HINT_RDB
};
static STRPTR image_types[3];
static STRPTR raw_image_types[2];
static STRPTR compression_types[4];
static STRPTR copy_modes[4];
enum { VET_AUDIT_MODE, VET_RDB_MODE, VET_HISTORY_MODE, VET_VALIDATE_MODE, VET_UNFORMAT_MODE, VET_MODE_COUNT };
static STRPTR vet_modes[6];
static unsigned vet_mode;
static const char *undelete_unavailable,*diagnostics_unavailable,*rdb_unavailable;
static unsigned image_type,compression_type,copy_mode;
static int shape_raw_only;
static DollyImageFormat selected_image_format(void) {
    static const DollyImageFormat formats[]={
        DOLLY_IMAGE_IFF_DOLY,DOLLY_IMAGE_IFF_FAST,DOLLY_IMAGE_IFF_COMPACT
    };
    return image_type && !shape_raw_only?formats[compression_type]:DOLLY_IMAGE_RAW;
}
/* Only the primary Cycle groups these operations. The active action
 * still owns source validation, status, and its own read-only engine. */
static UWORD selected_operation=0;
static UWORD primary_operation(void) {
    return selected_operation==DOLLY_DEMO_RDB_RECOVERY?DOLLY_DEMO_DISK_VET:selected_operation;
}
static unsigned berserk_mode=0; /* Future explicit opt-in; NORMAL only for now. */
static int converting_files(void) {
    return selected_operation==DOLLY_DEMO_COPY && copy_mode==0u &&
           selected_source.kind==DOLLY_ENDPOINT_FILE;
}
static DollyImageFormat convert_target_format(void) {
    return conversion_source_format==DOLLY_IMAGE_IFF_DOLY?
           DOLLY_IMAGE_RAW:DOLLY_IMAGE_IFF_DOLY;
}
static void refresh_convert_source(void) {
    conversion_source_valid=0;
    conversion_probe_error=NULL;
    if(converting_files()) {
        conversion_source_valid=dolly_amiga_convert_probe(&selected_source,
                                     &conversion_source_format,&conversion_probe_error);
        /* A destination chosen for another encoding is never reused. */
        dolly_endpoint_clear(&selected_target);
    }
}
static unsigned source_mode_mask(void) {
    if(selected_operation==DOLLY_DEMO_DISK_VET && vet_mode==VET_UNFORMAT_MODE)
        return DOLLY_MODE_BIT(DOLLY_MODE_PHYSICAL)|DOLLY_MODE_BIT(DOLLY_MODE_PARTITION)|
               DOLLY_MODE_BIT(DOLLY_MODE_FILE);
    if(selected_operation==DOLLY_DEMO_DISK_VET && vet_mode==VET_HISTORY_MODE)
        return DOLLY_MODE_BIT(DOLLY_MODE_FILE);
    if(selected_operation==DOLLY_DEMO_COPY && copy_mode!=0u)
        return dolly_smart_copy_modes();
    return dolly_allowed_modes((DollyDemoOperation)selected_operation,
                               0u,DOLLY_ENDPOINT_NONE,berserk_mode);
}
static unsigned destination_mode_mask(void) {
    if(selected_source.kind==DOLLY_ENDPOINT_NONE ||
       !dolly_mode_allowed(source_mode_mask(),
                          dolly_endpoint_mode(&selected_source)))
        return 0u;
    if(selected_operation==DOLLY_DEMO_COPY && copy_mode!=0u)
        return dolly_smart_copy_modes();
    unsigned modes=dolly_allowed_modes((DollyDemoOperation)selected_operation,
                                      1u,selected_source.kind,berserk_mode);
    if(selected_operation==DOLLY_DEMO_COPY && selected_source.kind==DOLLY_ENDPOINT_UNIT)
        modes|=DOLLY_MODE_BIT(DOLLY_MODE_PARTITION);
    if(selected_operation==DOLLY_DEMO_COPY && selected_source.kind==DOLLY_ENDPOINT_PARTITION &&
       selected_source.selected_rdb_dos_type==UINT32_C(0x48465300) && AslBase)
        modes|=DOLLY_MODE_BIT(DOLLY_MODE_PHYSICAL);
    return modes;
}

static int destination_button_available(void) {
    if(converting_files())return AslBase && conversion_source_valid;
    if(selected_operation==DOLLY_DEMO_CREATE_IMAGE)
        return AslBase && destination_mode_mask();
    return destination_mode_mask()!=0u;
}

static DollyEndpointMode medium_modes[2]={DOLLY_MODE_PHYSICAL,DOLLY_MODE_PHYSICAL};
static int main_cycle_rebuild;
static STRPTR blank_cycle_labels[]={(STRPTR)"",NULL};
static const char *selector_titles[3];
static STRPTR medium_names[4];

static void localize_main_controls(void) {
    settings_items[0].nm_Label=(STRPTR)DOLLY_TEXT(SETTINGS);
    settings_items[1].nm_Label=(STRPTR)DOLLY_TEXT(IO_OVERRIDE);
    settings_items[2].nm_Label=(STRPTR)DOLLY_TEXT(PROJECT);
    settings_items[3].nm_Label=(STRPTR)DOLLY_TEXT(RESUME_OPERATION);
    settings_items[4].nm_Label=(STRPTR)DOLLY_TEXT(ABOUT);
    demo_operations[0]=(STRPTR)DOLLY_TEXT(SURFACE_SCAN);
    demo_operations[1]=(STRPTR)DOLLY_TEXT(INFORMATION);
    demo_operations[2]=(STRPTR)DOLLY_TEXT(COPY);
    demo_operations[3]=(STRPTR)DOLLY_TEXT(RESTORE_IMAGE);
    demo_operations[4]=(STRPTR)DOLLY_TEXT(CREATE_IMAGE);
    demo_operations[5]=(STRPTR)DOLLY_TEXT(DISK_VET);
    image_types[0]=(STRPTR)DOLLY_TEXT(RAW_IMAGE);
    image_types[1]=(STRPTR)"IFF DOLY";
    raw_image_types[0]=(STRPTR)DOLLY_TEXT(RAW_IMAGE);
    compression_types[0]=(STRPTR)DOLLY_TEXT(NOT_COMPRESSED);
    compression_types[1]=(STRPTR)DOLLY_TEXT(FAST);
    compression_types[2]=(STRPTR)DOLLY_TEXT(COMPACT);
    copy_modes[0]=(STRPTR)DOLLY_TEXT(SECTOR_COPY);
    copy_modes[1]=(STRPTR)DOLLY_TEXT(SMART_COPY);
    copy_modes[2]=(STRPTR)DOLLY_TEXT(CLONE_RESIZE);
    vet_modes[0]=(STRPTR)DOLLY_TEXT(FS_AUDIT);
    vet_modes[1]=(STRPTR)DOLLY_TEXT(RDB_RECOVERY);
    vet_modes[2]=(STRPTR)DOLLY_TEXT(UNDELETE);
    vet_modes[3]=(STRPTR)DOLLY_TEXT(VALIDATE_FFS);
    vet_modes[4]=(STRPTR)DOLLY_TEXT(UNFORMAT);
    selector_titles[0]=DOLLY_TEXT(OPERATION);
    selector_titles[1]=DOLLY_TEXT(SOURCE);
    selector_titles[2]=DOLLY_TEXT(DESTINATION);
    medium_names[0]=(STRPTR)DOLLY_TEXT(PHYSICAL_DEVICE);
    medium_names[1]=(STRPTR)DOLLY_TEXT(LOGICAL_DEVICE);
    medium_names[2]=(STRPTR)DOLLY_TEXT(PARTITION);
    medium_names[3]=(STRPTR)DOLLY_TEXT(FILE);
}

static MAIN_UI_SIZE void prepare_medium_modes(DollyDemoView *v) {
    const unsigned masks[]={source_mode_mask(),destination_mode_mask()};
    unsigned role,mode;
    for(role=0;role<2u;++role) {
        v->mode_count[role]=0;
        v->mode_active[role]=0;
        if(!dolly_mode_allowed(masks[role],medium_modes[role])) {
            for(mode=0;mode<4u;++mode)
                if(masks[role] & (1u<<mode)) {
                    medium_modes[role]=(DollyEndpointMode)mode;
                    break;
                }
        }
        for(mode=0;mode<4u;++mode) {
            unsigned index;
            if(!(masks[role] & (1u<<mode)))continue;
            index=v->mode_count[role]++;
            v->mode_labels[role][index]=medium_names[mode];
            v->mode_ids[role][index]=(DollyEndpointMode)mode;
            if(medium_modes[role]==(DollyEndpointMode)mode)v->mode_active[role]=index;
        }
        v->mode_labels[role][v->mode_count[role]]=NULL;
    }
}
#define DEMO_WINDOW_PAD_Y 2
static MAIN_UI_SIZE LONG place_main_rows(DemoLayout *d,const struct TextFont *font) {
    const LONG margin_y=dolly_amiga_group_margin_y(screen_info);
    LONG row=d->selector_h=dolly_amiga_group_gadget_height(font);
    d->main_operation_y=d->top+margin_y;
    d->selector_y=d->main_operation_y+font->tf_YSize+margin_y;
    d->endpoint_button_y=d->selector_y+row+4;
    d->endpoint_frame_y=d->endpoint_button_y+row+4;
    d->main_group_bottom=d->endpoint_frame_y+row-1+2*margin_y+MAIN_GROUP_STROKE;
    /* Keep an exterior margin for each group at their shared boundary. */
    d->main_control_y=d->main_group_bottom+1+2*margin_y;
    d->controls_y=d->main_control_y+font->tf_YSize+margin_y;
    d->main_control_bottom=d->controls_y+row-1+2*margin_y+MAIN_GROUP_STROKE;
    d->main_status_title_y=d->main_control_bottom+1+2*margin_y;
    d->main_progress_y=d->main_status_title_y+font->tf_YSize+margin_y;
    d->main_status_y=d->main_progress_y+row+4;
    /* The recessed text field extends two pixels beyond its gadget. */
    d->main_status_bottom=d->main_status_y+row+1+2*margin_y+MAIN_GROUP_STROKE;
    return d->main_status_bottom+1-d->top;
}
static MAIN_UI_SIZE LONG main_label_width(struct RastPort *rp,const char *label,LONG padding) {
    return TextLength(rp,(STRPTR)label,strlen(label))+padding;
}

static MAIN_UI_SIZE void main_group_widths(struct RastPort *rp,uint32_t widths[3]) {
    STRPTR *const operation_cycles[]={demo_operations,vet_modes,copy_modes,
                                    image_types,compression_types};
    const char *const conversion_labels[]={DOLLY_TEXT(CONVERT_TO_FLAT),
        DOLLY_TEXT(CONVERT_TO_DLY),DOLLY_TEXT(CONVERT_IMAGE)};
    const char *const source_buttons[]={DOLLY_TEXT(SOURCE_BUTTON),DOLLY_TEXT(START),
        DOLLY_TEXT(PAUSE),DOLLY_TEXT(RESUME)};
    const char *const target_labels[]={DOLLY_TEXT(DESTINATION_BUTTON),DOLLY_TEXT(STOP),
        DOLLY_TEXT(NOT_REQUIRED)};
    LONG operation_width=main_label_width(rp,DOLLY_TEXT(SETTINGS),12);
    LONG source_width=0,target_width=0;
    const LONG inset=2*dolly_amiga_group_inset_x(screen_info);
    LONG details=2*main_label_width(rp,DOLLY_TEXT(DETAILS),12);
    unsigned i,j;
    for(i=0;i<sizeof(operation_cycles)/sizeof(operation_cycles[0]);++i)
        for(j=0;operation_cycles[i][j];++j) {
            LONG w=main_label_width(rp,(const char *)operation_cycles[i][j],30);
            if(w>operation_width)operation_width=w;
        }
    for(i=0;i<sizeof(conversion_labels)/sizeof(conversion_labels[0]);++i) {
        LONG w=main_label_width(rp,conversion_labels[i],30);
        if(w>operation_width)operation_width=w;
    }
    for(i=0;i<4u;++i) {
        LONG w=main_label_width(rp,(const char *)medium_names[i],30);
        if(w>source_width)source_width=w;
    }
    target_width=source_width;
    for(i=0;i<sizeof(source_buttons)/sizeof(source_buttons[0]);++i) {
        LONG w=main_label_width(rp,source_buttons[i],12);
        if(w>source_width)source_width=w;
    }
    for(i=0;i<sizeof(target_labels)/sizeof(target_labels[0]);++i) {
        LONG w=main_label_width(rp,target_labels[i],12);
        if(w>target_width)target_width=w;
    }
    widths[0]=(uint32_t)(operation_width+inset);
    widths[1]=(uint32_t)(source_width+inset);
    widths[2]=(uint32_t)(target_width+inset);
    if((uint32_t)details>widths[2])widths[2]=(uint32_t)details;
}

static void text_copy(char *dst,size_t cap,const char *src) {
    size_t n=src?strlen(src):0u;
    if(n>=cap)n=cap-1u;
    if(n)memcpy(dst,src,n);
    dst[n]='\0';
}
static const char *endpoint_basename(const char *path) {
    const char *name=path;
    for(;*path;++path)
        if(*path==':' || *path=='/')name=path+1;
    return *name?name:path;
}
static void format_endpoint(char *out,size_t cap,const DollyEndpoint *e) {
    char driver[DOLLY_PHYS_DRIVER_LEN];
    ULONG unit;
    if(e->kind==DOLLY_ENDPOINT_NONE) {
        text_copy(out,cap,DOLLY_TEXT(MAIN_NOT_SELECTED));
    } else if(e->kind==DOLLY_ENDPOINT_FILE) {
        text_copy(out,cap,endpoint_basename(e->path));
    } else if((e->kind==DOLLY_ENDPOINT_UNIT || e->kind==DOLLY_ENDPOINT_PARTITION) &&
               dolly_amiga_parse_unit(e->path,driver,sizeof(driver),&unit)) {
        driver[strlen(driver)-7u]='\0';
        if(e->kind==DOLLY_ENDPOINT_PARTITION)
            snprintf(out,cap,"%s:%lu:%u",driver,(unsigned long)unit,
                     (unsigned)e->partition+1u);
        else snprintf(out,cap,"%s:%lu",driver,(unsigned long)unit);
    } else text_copy(out,cap,e->path[0]?e->path:DOLLY_TEXT(MAIN_UNKNOWN));
}
/* Text is pre-clipped against the live system font. Some early
 * GadTools versions do not implement later clipping attributes.
 */
static void clip_main(char *value,LONG width) {
    ULONG len;
    struct RastPort *rp;
    if(!main_view.window || width<1)return;
    rp=main_view.window->RPort;
    len=(ULONG)strlen(value);
    while(len && (LONG)TextLength(rp,(STRPTR)value,len)>width)
        value[--len]='\0';
}
typedef enum CopyBackend {
    COPY_BACKEND_UNRESOLVED, COPY_BACKEND_MODULE, COPY_BACKEND_PREVIEW, COPY_BACKEND_UNAVAILABLE
} CopyBackend;

static CopyBackend selected_copy_backend(void) {
    const uint32_t type=selected_source.selected_rdb_dos_type;
    if(!type)return COPY_BACKEND_UNRESOLVED;
    const uint64_t source_bytes=selected_source.partition_length_bytes;
    const uint64_t target_bytes=selected_target.partition_length_bytes;
    const int resize=copy_mode==2u;
#ifdef DOLLY_QA_SHAPESHIFTER_RESIZE
    if(resize && type==UINT32_C(0x48465300) &&
       selected_source.kind==DOLLY_ENDPOINT_PARTITION &&
       selected_target.kind==DOLLY_ENDPOINT_PARTITION &&
       selected_target.selected_rdb_dos_type==type)
        return dolly_amiga_operation_status(DOLLY_OPERATION_HFS)?COPY_BACKEND_UNAVAILABLE:COPY_BACKEND_MODULE;
#endif
    const uint32_t capabilities=dolly_amiga_plugin_capabilities(type);
    if(capabilities&dolly_plugin_copy_slots(resize,source_bytes,target_bytes))
        return COPY_BACKEND_MODULE;
    if(!capabilities && dolly_amiga_vet_plugin_id(type))return COPY_BACKEND_UNAVAILABLE;
    if(dolly_allocation_family(type)!=DOLLY_ALLOCATION_UNKNOWN ||
       (resize && (capabilities&(1u<<DOLLY_PLUGIN_PREVIEW_SLOT)) &&
        (!source_bytes || !target_bytes || source_bytes!=target_bytes)))
        return COPY_BACKEND_PREVIEW;
    return COPY_BACKEND_UNAVAILABLE;
}

static const uint32_t audit_plugins[]={DOLLY_OPERATION_OFS_FFS_VET,
    DOLLY_OPERATION_SFS_VET,DOLLY_OPERATION_PFS_VET};
static const char *audit_plugin_errors[3];

static void refresh_vet_plugins(void) {
    for(unsigned i=0;i<3u;++i)audit_plugin_errors[i]=dolly_amiga_operation_status(audit_plugins[i]);
}

static const char *vet_audit_unavailable(void) {
    if(selected_operation!=DOLLY_DEMO_DISK_VET)return NULL;
    if(vet_mode==VET_UNFORMAT_MODE) {
        if(!AslBase)return "Unformat requires asl.library.";
        if(selected_source.kind==DOLLY_ENDPOINT_FILE)return NULL;
        if(dolly_amiga_unformat_reference_selected(&selected_source))
            return audit_plugin_errors[selected_source.selected_rdb_dos_type==UINT32_C(0x50465303)?2:1];
        if(audit_plugin_errors[0])return audit_plugin_errors[0];
        const uint32_t type=selected_source.selected_rdb_dos_type;
        return type && (type<UINT32_C(0x444f5300) || type>UINT32_C(0x444f5307))?
               "Unformat needs an OFS/FFS, SFS/0 or SFS/2 RDB partition.":NULL;
    }
    if(vet_mode==VET_VALIDATE_MODE) {
        if(audit_plugin_errors[0])return audit_plugin_errors[0];
        const uint32_t type=selected_source.selected_rdb_dos_type;
        return type && dolly_amiga_vet_plugin_id(type)!=DOLLY_OPERATION_OFS_FFS_VET?
               "Validate OFS/FFS requires an OFS/FFS source.":NULL;
    }
    if(vet_mode!=VET_AUDIT_MODE)return NULL;
    const uint32_t id=dolly_amiga_vet_plugin_id(selected_source.selected_rdb_dos_type);
    for(unsigned i=0;i<3u;++i)
        if(id==audit_plugins[i])return audit_plugin_errors[i];
    if(audit_plugin_errors[0] && audit_plugin_errors[1] && audit_plugin_errors[2])
        return "Disk Vet requires an OFS/FFS, SFS or PFS audit plugin.";
    return NULL;
}

static unsigned plugin_notice_count;
static void show_plugin_notice(const char *body) {
    ++plugin_notice_count;
    dolly_amiga_easy_request(main_view.window,DOLLY_TEXT(MAIN_PLUGIN_UNAVAILABLE),body,"OK",NULL,NULL);
}

static int can_start_operation(void) {
    if(vet_audit_unavailable())return 0;
    if(selected_operation==DOLLY_DEMO_RDB_RECOVERY && rdb_unavailable)return 0;
    if((selected_operation==DOLLY_DEMO_SCAN || selected_operation==DOLLY_DEMO_INVENTORY) && diagnostics_unavailable)return 0;
    if(selected_operation==DOLLY_DEMO_DISK_VET && vet_mode==VET_HISTORY_MODE && undelete_unavailable)
        return 0;
    if(!dolly_mode_allowed(source_mode_mask(),dolly_endpoint_mode(&selected_source)))
        return 0;
    if(converting_files())
        return AslBase && conversion_source_valid &&
               selected_target.image_format==convert_target_format() &&
               dolly_demo_can_start(DOLLY_DEMO_COPY,&selected_source,&selected_target);
    if(selected_operation==DOLLY_DEMO_COPY && copy_mode!=0u)
        return dolly_smart_copy_can_start(&selected_source,&selected_target) &&
               selected_copy_backend()!=COPY_BACKEND_UNAVAILABLE;
    return dolly_demo_can_start((DollyDemoOperation)selected_operation,
                                &selected_source,&selected_target);
}
static int operation_active(void) {
    return operation.state==DOLLY_OP_RUNNING || operation.state==DOLLY_OP_PAUSED;
}
static DollyDiagnosticViewState diagnostic_view;
static int diagnostic_running;
static uint64_t diagnostic_current,diagnostic_total;

static int main_controls_busy(void) {
    return operation_active() || diagnostic_view!=DOLLY_DIAGNOSTIC_VIEW_CLOSED ||
           endpoint_picker;
}

typedef struct DollyOperationOption {
    UWORD id;
    STRPTR *labels;
    unsigned active;
    int unavailable;
} DollyOperationOption;

static unsigned operation_options(DollyOperationOption options[2]) {
    switch(selected_operation) {
    case DOLLY_DEMO_CREATE_IMAGE:
        options[0]=(DollyOperationOption){MAIN_IMAGE_FORMAT_ID,
             shape_raw_only?raw_image_types:image_types,shape_raw_only?0u:image_type,0};
        options[1]=(DollyOperationOption){MAIN_COMPRESSION_ID,compression_types,
             compression_type,shape_raw_only || !image_type};
        return 2;
    case DOLLY_DEMO_COPY:
        if(converting_files()) {
            static STRPTR to_flat[2];
            to_flat[0]=(STRPTR)DOLLY_TEXT(CONVERT_TO_FLAT);
            static STRPTR to_dly[2];
            to_dly[0]=(STRPTR)DOLLY_TEXT(CONVERT_TO_DLY);
            static STRPTR not_valid[2];
            not_valid[0]=(STRPTR)DOLLY_TEXT(CONVERT_IMAGE);
            options[0]=(DollyOperationOption){MAIN_COPY_MODE_ID,
                !conversion_source_valid?not_valid:
                convert_target_format()==DOLLY_IMAGE_RAW?to_flat:to_dly,0,1};
            return 1;
        }
        options[0]=(DollyOperationOption){MAIN_COPY_MODE_ID,copy_modes,copy_mode,0};
        return 1;
    case DOLLY_DEMO_DISK_VET:
    case DOLLY_DEMO_RDB_RECOVERY:
        options[0]=(DollyOperationOption){MAIN_VET_MODE_ID,vet_modes,
             vet_mode,0};
        return 1;
    default:
        return 0;
    }
}

static const char *action_label(int main_window) {
    if(operation.state==DOLLY_OP_PAUSED)return DOLLY_TEXT(RESUME);
    if(operation.state==DOLLY_OP_RUNNING || !main_window)return DOLLY_TEXT(PAUSE);
    return DOLLY_TEXT(START);
}
static int quit_blocked;
static const char *image_source_name(void) {
    const char *source=image.reader.source_path;
    const char *unit=strstr(source," / Unit ");
    const char *partition=unit?strstr(unit+8," / "):NULL;
    return partition?partition+3:source;
}
static void release_transfer_state(void) {
    if(transfer) {
        dolly_amiga_log_view_close();
        dolly_amiga_transfer_close(transfer);
        dolly_surface_log_clear(&transfer->reader.log);
        free(transfer);
        transfer=NULL;
    }
    transfer_result=0;
}
static int allocate_transfer_state(struct Window *parent) {
    transfer=calloc(1,sizeof(*transfer));
    if(transfer)return 1;
    dolly_warnings_blocked(parent,DOLLY_TEXT(MAIN_TRANSFER_BLOCKED),
                           DOLLY_TEXT(MAIN_TRANSFER_NO_MEM));
    return 0;
}
static const char *source_check_heading(const DollyAmigaTransfer *t) {
    if(t->job.resume_read)return DOLLY_TEXT(MAIN_CHECKPOINT);
    if(t->hfs_projection)return DOLLY_TEXT(MAIN_VERIFY_HFS);
    if(t->whole_apple)return DOLLY_TEXT(MAIN_VERIFY_APPLE);
    if(t->image.is_dly)return DOLLY_TEXT(MAIN_VERIFY_DOLY);
    return DOLLY_TEXT(VET_RECHECK_SOURCE);
}

static int validating_restore(void) {
    return transfer && transfer->opened && transfer->job.source_checked<transfer->job.source_check_bytes;
}

static void open_operation_clock(void) {
    struct EClockVal now;
    timing_port=CreateMsgPort();
    if(timing_port)
        timing_request=(struct timerequest *)CreateIORequest(timing_port,sizeof(*timing_request));
    if(timing_request && !OpenDevice(TIMERNAME,UNIT_ECLOCK,&timing_request->tr_node,0)) {
        TimerBase=timing_request->tr_node.io_Device;
        timing_frequency=ReadEClock(&now);
    }
}

static void close_operation_clock(void) {
    if(TimerBase)CloseDevice(&timing_request->tr_node);
    if(timing_request)DeleteIORequest((struct IORequest *)timing_request);
    if(timing_port)DeleteMsgPort(timing_port);
}

static uint64_t operation_now(void) {
    struct EClockVal now;
    if(!timing_frequency)return 0;
    ReadEClock(&now);
    return ((uint64_t)now.ev_hi<<32)|now.ev_lo;
}

static uint64_t operation_payload_bytes(void) {
    if(conversion_result)return conversion.processed*conversion.sector_bytes;
    if(scan_result)return surface.processed*surface.sector_bytes;
    if(image_result)
        return image.reader.processed>=image.resume_until?
               (image.reader.processed-image.resume_until)*image.reader.sector_bytes:0;
    return transfer?transfer->job.processed-transfer->job.resume_committed:0u;
}

static void format_duration(char text[32],uint64_t seconds) {
    char leading[21];
    if(seconds>=3600u) {
        dolly_surface_log_decimal(leading,seconds/3600u);
        snprintf(text,32,"%s:%02u:%02u",leading,(unsigned)(seconds/60u%60u),(unsigned)(seconds%60u));
    } else
        snprintf(text,32,"%u:%02u",(unsigned)(seconds/60u),(unsigned)(seconds%60u));
}

static void format_rate(char text[32],uint64_t bytes_per_second) {
    static const char *const units[]={"B/s","KiB/s","MiB/s","GiB/s"};
    uint64_t scale=1;
    unsigned unit=0;
    char whole[21];
    while(unit<3u && bytes_per_second>=scale*1024u) {
        scale*=1024u;
        ++unit;
    }
    dolly_surface_log_decimal(whole,bytes_per_second/scale);
    if(unit) {
        int fraction=(int)((bytes_per_second%scale)*10u/scale);
        snprintf(text,32,"%s.%c %s",whole,'0'+fraction,units[unit]);
    } else snprintf(text,32,"%s %s",whole,units[unit]);
}

static void update_timing_caption(uint64_t now,int force) {
    char duration[32],rate[32],caption[sizeof(timing_caption)];
    if(!operation_timing.frequency ||
       (!force && now-last_timing_display<operation_timing.frequency))return;
    last_timing_display=now;
    dolly_operation_timing_sample(&operation_timing,now,operation_payload_bytes());
    format_duration(duration,dolly_operation_timing_elapsed(&operation_timing,now)/
                             operation_timing.frequency);
    if(operation_timing.rate_valid) {
        format_rate(rate,operation_timing.rate);
        snprintf(caption,sizeof(caption),"%s  %s",duration,rate);
    } else snprintf(caption,sizeof(caption),"%s",duration);
    if(strcmp(timing_caption,caption)) {
        strcpy(timing_caption,caption);
        strcpy(elapsed_caption,duration);
        ++timing_revision;
    }
}

static void set_transfer_activity(int active) {
    uint64_t now=operation_now();
    dolly_operation_timing_active(&operation_timing,now,operation_payload_bytes(),active);
    update_timing_caption(now,1);
}

static void finish_operation_timing(void) {
    dolly_operation_timing_finish(&operation_timing,operation_now(),operation_payload_bytes());
}

static unsigned transfer_check_percent(void) {
    if(validating_restore()) {
        uint32_t sector=transfer->target.sector_bytes;
        return (unsigned)((transfer->job.source_checked/sector)*100u/
                          (transfer->job.source_check_bytes/sector));
    }
    return 100u;
}

static void update_main_status(void) {
    const DollyAmigaTransfer *const t=transfer;
    int need=dolly_demo_needs_target((DollyDemoOperation)selected_operation);
    int can=can_start_operation();
    if(quit_blocked && operation_active())
        text_copy(main_view.status_label,sizeof(main_view.status_label),
                  DOLLY_TEXT(MAIN_BUSY_QUIT));
    else if(operation.state==DOLLY_OP_PAUSED)
        text_copy(main_view.status_label,sizeof(main_view.status_label),DOLLY_TEXT(MAIN_PAUSED));
    else if(converting_files() && conversion_result)
        text_copy(main_view.status_label,sizeof(main_view.status_label),
                  conversion.failure?conversion.failure:
                  operation.state==DOLLY_OP_COMPLETED?DOLLY_TEXT(MAIN_CONVERTED):
                  operation.state==DOLLY_OP_CANCELLED?DOLLY_TEXT(MAIN_CONVERT_CANCELLED):
                  DOLLY_TEXT(MAIN_CONVERT_VERIFY));
    else if(transfer_result && selected_operation==transfer_operation) {
        if(t->failure)
            snprintf(main_view.status_label,sizeof(main_view.status_label),"%.*s%s",
                     t->destination_reload_needed?43:63,t->failure,
                     t->destination_reload_needed?DOLLY_TEXT(MAIN_REMOUNT):"");
        else if(operation.state==DOLLY_OP_COMPLETED) {
            if(t->sfs_export_path[0])
                snprintf(main_view.status_label,sizeof(main_view.status_label),
                         "SFS working image saved: %.35s",t->sfs_export_path);
            else if(t->reader.errors)
                text_copy(main_view.status_label,sizeof(main_view.status_label),DOLLY_TEXT(MAIN_READ_ERRORS));
            else if(t->mount_skipped) {
                char summary[88];
                snprintf(summary,sizeof(summary),
                         "Copy complete: %.8s -> %.8s. Mounted %u, skipped %u.",
                         transfer_from,transfer_to,t->mounted_count,t->mount_skipped);
                text_copy(main_view.status_label,sizeof(main_view.status_label),summary);
            } else if(t->destination_reload_needed)
                snprintf(main_view.status_label,sizeof(main_view.status_label),
                         "Copy complete: %.12s -> %.12s. Reboot to remount.",
                         transfer_from,transfer_to);
            else if(t->mounted_count)
                snprintf(main_view.status_label,sizeof(main_view.status_label),
                         "Copy complete: %.10s -> %.10s. Mounted: %u.",
                         transfer_from,transfer_to,t->mounted_count);
            else
                snprintf(main_view.status_label,sizeof(main_view.status_label),
                         "Copy complete: %.20s -> %.23s",transfer_from,transfer_to);
        }
        else if(operation.state==DOLLY_OP_CANCELLED)
            text_copy(main_view.status_label,sizeof(main_view.status_label),
                      t->destination_reload_needed?
                         (t->may_have_written?"Stopped. Target partly written. Reboot to remount.":
                                                   "Stopped before writing. Reboot to remount."):
                      t->may_have_written?"Stopped. Destination may be partly overwritten.":
                                                "Stopped. No sectors were written.");
        else if(operation.state==DOLLY_OP_RUNNING && transfer_check_percent()<100u)
            snprintf(main_view.status_label,sizeof(main_view.status_label),
                     "%s: %u%%",source_check_heading(t),transfer_check_percent());
        else if(operation.state==DOLLY_OP_RUNNING)
            snprintf(main_view.status_label,sizeof(main_view.status_label),
                     "%s: %.18s -> %.21s",
                     t->sfs_export_path[0]?DOLLY_TEXT(MAIN_SAVE_SFS):t->hfs_projection?DOLLY_TEXT(MAIN_WRITE_HFS):
                     t->restoring?DOLLY_TEXT(MAIN_WRITE_IMAGE):
                     t->resizing?DOLLY_TEXT(MAIN_CLONING):DOLLY_TEXT(MAIN_COPY_SECTORS),transfer_from,transfer_to);
    }
    else if(selected_operation==DOLLY_DEMO_CREATE_IMAGE && image_result && image.failure)
        text_copy(main_view.status_label,sizeof(main_view.status_label),image.failure);
    else if(selected_operation==DOLLY_DEMO_CREATE_IMAGE && image_result &&
            operation.state==DOLLY_OP_COMPLETED) {
        if(image.reader.errors)text_copy(main_view.status_label,sizeof(main_view.status_label),DOLLY_TEXT(MAIN_READ_ERRORS));
        else snprintf(main_view.status_label,sizeof(main_view.status_label),
                 "Copy complete: %.20s -> %.23s",image_source_name(),image.name);
    }
    else if(selected_operation==DOLLY_DEMO_CREATE_IMAGE && image_result &&
            operation.state==DOLLY_OP_CANCELLED)
        text_copy(main_view.status_label,sizeof(main_view.status_label),DOLLY_TEXT(MAIN_IMAGE_CANCELLED));
    else if((selected_operation==DOLLY_DEMO_SCAN || selected_operation==DOLLY_DEMO_INVENTORY) && diagnostics_unavailable)
        text_copy(main_view.status_label,sizeof(main_view.status_label),diagnostics_unavailable);
    else if(scan_result && selected_operation==DOLLY_DEMO_SCAN && surface.failure)
        text_copy(main_view.status_label,sizeof(main_view.status_label),surface.failure);
    else if(scan_result && selected_operation==DOLLY_DEMO_SCAN &&
            operation.state==DOLLY_OP_COMPLETED)
        snprintf(main_view.status_label,sizeof(main_view.status_label),DOLLY_FORMAT(MAIN_SCAN_COMPLETE,"Scan complete: %lu unreadable sectors."),
                (unsigned long)operation.errors);
    else if(scan_result && selected_operation==DOLLY_DEMO_SCAN &&
            operation.state==DOLLY_OP_CANCELLED)
        snprintf(main_view.status_label,sizeof(main_view.status_label),DOLLY_FORMAT(MAIN_SCAN_STOPPED,"Scan stopped: %lu unreadable sectors."),
                (unsigned long)operation.errors);
    else if(operation.state==DOLLY_OP_RUNNING) {
        const char *kind=selected_source.kind==DOLLY_ENDPOINT_PARTITION?"partition":
                         selected_source.kind==DOLLY_ENDPOINT_LOGICAL?"volume":"disk";
        if(image_result && image.resume_buffer)
            text_copy(main_view.status_label,sizeof(main_view.status_label),
                      "Verifying retained image against source...");
        else if(image_result)
            snprintf(main_view.status_label,sizeof(main_view.status_label),
                     "Writing %s to image: %.32s",kind,image.name);
        else if(scan_result)
            snprintf(main_view.status_label,sizeof(main_view.status_label),
                     "Scanning %s: %.38s",kind,surface.source_path);
        else
            text_copy(main_view.status_label,sizeof(main_view.status_label),
                      DOLLY_TEXT(MAIN_BUSY));
    }
    else if(converting_files()) {
        const char *detail=!conversion_source_valid?
            (conversion_probe_error?conversion_probe_error:"Unsupported image source."):
            !AslBase?"File conversion requires asl.library.":
            !selected_target.kind?
                (convert_target_format()==DOLLY_IMAGE_RAW?
                      "IFF DOLY source. Choose a new flat image file.":
                      "Flat RAW/HDF/ADF source. Choose a new IFF DOLY file."):
            can?DOLLY_TEXT(MAIN_READY_CONVERT):DOLLY_TEXT(MAIN_OTHER_TARGET);
        text_copy(main_view.status_label,sizeof(main_view.status_label),detail);
    }
    else if(vet_audit_unavailable())
        text_copy(main_view.status_label,sizeof(main_view.status_label),vet_audit_unavailable());
    else if(selected_operation==DOLLY_DEMO_DISK_VET && vet_mode==VET_HISTORY_MODE && undelete_unavailable)
        text_copy(main_view.status_label,sizeof(main_view.status_label),undelete_unavailable);
    else if(selected_operation==DOLLY_DEMO_RDB_RECOVERY && rdb_unavailable)
        text_copy(main_view.status_label,sizeof(main_view.status_label),rdb_unavailable);
    else if(selected_source.kind==DOLLY_ENDPOINT_FILE && source_file_status[0] &&
            dolly_mode_allowed(source_mode_mask(),DOLLY_MODE_FILE))
        text_copy(main_view.status_label,sizeof(main_view.status_label),source_file_status);
    else if(selected_operation==DOLLY_DEMO_INVENTORY && can)
        text_copy(main_view.status_label,sizeof(main_view.status_label),
                  DOLLY_TEXT(MAIN_READY_INFO));
    else if(selected_operation==DOLLY_DEMO_DISK_VET)
        text_copy(main_view.status_label,sizeof(main_view.status_label),
                  can?(vet_mode==VET_HISTORY_MODE?"Ready to scan for deleted files (read-only).":
                       vet_mode==VET_VALIDATE_MODE?"Ready for independent read-only OFS/FFS validation.":
                       vet_mode==VET_UNFORMAT_MODE?"Ready to analyze the selected disk or image.":
                       DOLLY_TEXT(MAIN_READY_AUDIT)):
                       vet_mode==VET_HISTORY_MODE?"Select a RAW, ADF or RDB HDF image.":
                       vet_mode==VET_UNFORMAT_MODE?"Select an OFS/FFS or SFS partition, or a disk image.":
                       "Select a disk, partition, logical device or image.");
    else if(selected_operation==DOLLY_DEMO_RDB_RECOVERY)
        text_copy(main_view.status_label,sizeof(main_view.status_label),
                  can?DOLLY_TEXT(MAIN_READY_RDB):"Select an offline disk or a plain RAW/HDF image.");
    else if(!selected_source.kind)
        text_copy(main_view.status_label,sizeof(main_view.status_label),
                  DOLLY_TEXT(MAIN_PICK_SOURCE));
    else if(!dolly_mode_allowed(source_mode_mask(),
                                dolly_endpoint_mode(&selected_source)))
        text_copy(main_view.status_label,sizeof(main_view.status_label),
                  DOLLY_TEXT(MAIN_SOURCE_INCOMPATIBLE));
    else if(need && !selected_target.kind)
        text_copy(main_view.status_label,sizeof(main_view.status_label),
                  DOLLY_TEXT(MAIN_PICK_TARGET));
    else if(need && !dolly_mode_allowed(destination_mode_mask(),
                                    dolly_endpoint_mode(&selected_target)))
        text_copy(main_view.status_label,sizeof(main_view.status_label),
                  DOLLY_TEXT(MAIN_TARGET_INCOMPATIBLE));
    else if(selected_operation==DOLLY_DEMO_COPY && copy_mode!=0) {
        const CopyBackend backend=selected_copy_backend();
        const uint32_t type=selected_source.selected_rdb_dos_type;
        const char *status="Choose distinct partitions or logical devices.";
        if(dolly_smart_copy_can_start(&selected_source,&selected_target)) {
            if(backend==COPY_BACKEND_UNAVAILABLE)
                status=dolly_amiga_plugin_missing(type);
            else if(backend==COPY_BACKEND_PREVIEW) {
                if(!dolly_amiga_plugin_capabilities(type)) {
                    snprintf(main_view.status_label,sizeof(main_view.status_label),
                             "Read-only preview. %s",dolly_amiga_plugin_missing(type));
                    status=NULL;
                } else status="Read-only preview available for this DosType.";
            } else if(backend==COPY_BACKEND_UNRESOLVED)
                status="Start to check filesystem support.";
            else
                status=copy_mode==1u?"Ready for Smart Copy.":"Ready for Clone and resize.";
        }
        if(status)text_copy(main_view.status_label,sizeof(main_view.status_label),status);
    }
    else if(!can)
        text_copy(main_view.status_label,sizeof(main_view.status_label),
                  "Check source/destination identity or overlap.");
    else
        text_copy(main_view.status_label,sizeof(main_view.status_label),
                  selected_operation==DOLLY_DEMO_SCAN?
                  DOLLY_TEXT(MAIN_READY_SCAN):
                  selected_operation==DOLLY_DEMO_CREATE_IMAGE?
                  DOLLY_TEXT(MAIN_READY_IMAGE):DOLLY_TEXT(MAIN_READY));
    format_endpoint(main_view.source_label,sizeof(main_view.source_label),
                    &selected_source);
    if(need)
        format_endpoint(main_view.target_label,sizeof(main_view.target_label),&selected_target);
    else text_copy(main_view.target_label,sizeof(main_view.target_label),DOLLY_TEXT(NOT_REQUIRED));
    if(main_view.window) {
        DemoLayout *d=&main_view.l;
        clip_main(main_view.source_label,d->selector_w[1]-8);
        clip_main(main_view.target_label,d->selector_w[2]-8);
        clip_main(main_view.status_label,d->main_status_right-d->main_status_left-8);
    }
}

static const char *main_group_hint(const DollyDemoView *v) {
    const struct Window *w=v->window;
    const DemoLayout *d=&v->l;
    if(!w || !(w->Flags&WFLG_WINDOWACTIVE) || main_controls_busy() ||
       w->MouseY<d->main_operation_y || w->MouseY>d->main_group_bottom)return NULL;
    const LONG x=w->MouseX;
    if(x>=d->group_left[0] && x<=d->group_right[0])
        return selected_operation==DOLLY_DEMO_COPY && copy_mode?
               (copy_mode==1?"Copy or preview allocated blocks.":
                             "Clone Source to a different size Destination."):
               dolly_amiga_text(demo_descriptions[selected_operation]);
    if(x>=d->group_left[1] && x<=d->group_right[1])
        return medium_modes[0]==DOLLY_MODE_FILE?
               DOLLY_TEXT(MAIN_SELECT_SOURCE_IMAGE):
               "Choose the device, volume or partition to read.";
    if(x>=d->group_left[2] && x<=d->group_right[2]) {
        if(!dolly_demo_needs_target((DollyDemoOperation)selected_operation))
            return DOLLY_TEXT(MAIN_NO_TARGET);
        return medium_modes[1]==DOLLY_MODE_FILE?
               DOLLY_TEXT(MAIN_SELECT_TARGET_IMAGE):
               "Choose the device, volume or partition to write.";
    }
    return NULL;
}
static void render_main_status(int hover) {
    DollyDemoView *v=&main_view;
    if(!v->window || (v->gadgets_detached && v->status))return;
    const int plugin_blocked=vet_audit_unavailable() ||
        (selected_operation==DOLLY_DEMO_DISK_VET && vet_mode==VET_HISTORY_MODE && undelete_unavailable) ||
        (selected_operation==DOLLY_DEMO_RDB_RECOVERY && rdb_unavailable) ||
        ((selected_operation==DOLLY_DEMO_SCAN || selected_operation==DOLLY_DEMO_INVENTORY) &&
          diagnostics_unavailable);
    const char *hint=hover && !plugin_blocked?main_group_hint(v):NULL;
    char next[sizeof(v->shown_status)];
    text_copy(next,sizeof(next),hint?hint:v->status_label);
    clip_main(next,v->l.main_status_right-v->l.main_status_left-8);
    if(!strcmp(next,v->shown_status))return;
    text_copy(v->shown_status,sizeof(v->shown_status),next);
    if(v->status)
        GT_SetGadgetAttrs(v->status,v->window,NULL,
                          GTTX_Text,(ULONG)v->shown_status,TAG_DONE);
}

/* Bounds-checked C99 decimal formatter. No format varargs or overflow. */
static void append_u32(char **out,char *limit,unsigned long n) {
    char digits[10];
    unsigned p=0;
    do {
        digits[p++]=(char)('0'+n%10ul);
        n/=10ul;
    } while(n && p<sizeof(digits));
    while(p && *out<limit)
        *(*out)++=digits[--p];
}
static const DollySurfaceScan *operation_log(void) {
    if(scan_result && surface.source_path[0] && !surface.source)return &surface;
    if(image_result && image.reader.salvage_enabled && image.reader.errors && !dolly_image_active(&image))
        return &image.reader;
    if(transfer_result && transfer && transfer->reader.salvage_enabled &&
       transfer->reader.errors && !transfer->opened)return &transfer->reader;
    return NULL;
}
static int log_available(void) { return operation_log()!=NULL; }
static const char *log_outcome(void) {
    const DollySurfaceScan *log=operation_log();
    if(!log)return "";
    if(log->failure)return log->failure;
    if(image_result && image.failure)return image.failure;
    if(transfer_result && transfer->failure)return transfer->failure;
    return log->processed==log->total?(log->errors?"Completed with read errors":"Completed"):"Stopped";
}
static int counter_available(void) {
    return operation.state==DOLLY_OP_RUNNING || operation.state==DOLLY_OP_PAUSED ||
           (operation.total_blocks &&
            ((scan_result && selected_operation==DOLLY_DEMO_SCAN) ||
             (image_result && selected_operation==DOLLY_DEMO_CREATE_IMAGE) ||
             (conversion_result && converting_files()) ||
             (transfer_result && transfer && transfer->reader.errors)));
}
static int bitmap_progress=-1;

static void progress_counts(uint64_t *current,uint64_t *total) {
    *current=operation.completed_blocks;
    *total=operation.total_blocks;
    if(diagnostic_view!=DOLLY_DIAGNOSTIC_VIEW_CLOSED) {
        *total=diagnostic_total;
        *current=diagnostic_current<diagnostic_total?diagnostic_current:diagnostic_total;
    } else if(bitmap_progress>=0) {
        *current=(unsigned)bitmap_progress;
        *total=100u;
    } else if(validating_restore()) {
        uint32_t sector=transfer->target.sector_bytes;
        *current=transfer->job.source_checked/sector;
        *total=transfer->job.source_check_bytes/sector;
    } else if(dolly_image_active(&image) && image.resume_buffer) {
        *current=image.resume_checked;
        *total=image.resume_until;
    }
}
static ULONG progress_units(ULONG units) {
    uint64_t current,total;
    progress_counts(&current,&total);
    return total?(ULONG)(current*units/total):0;
}
static void update_labels(DollyDemoView *v) {
    uint64_t current,total;
    char reached[21],count[21];
    progress_counts(&current,&total);
    dolly_surface_log_decimal(reached,current);
    dolly_surface_log_decimal(count,total);
    snprintf(v->block_label,sizeof(v->block_label),"%s / %s",reached,count);
}
static void fill(struct RastPort *rp,UWORD pen,
                 LONG x1,LONG y1,LONG x2,LONG y2) {
    if(x2<x1 || y2<y1)return;
    SetAPen(rp,pen);
    RectFill(rp,x1,y1,x2,y2);
}
static UWORD system_pen(unsigned id) {
    return screen_info->dri_Pens[id];
}
static void label(struct Window *w,LONG x,LONG y,const char *s) {
    struct RastPort *rp=w->RPort;
    SetDrMd(rp,JAM1);
    SetAPen(rp,system_pen(TEXTPEN));
    Move(rp,x,y);
    Text(rp,(STRPTR)s,(ULONG)strlen(s));
}
/* DrawInfo resolution expresses the physical size of a pixel on each axis. */
static void grid_pixel_size(LONG *pixel_x,LONG *pixel_y) {
    *pixel_x=screen_info->dri_Resolution.X;
    *pixel_y=screen_info->dri_Resolution.Y;
    if(*pixel_x<1 || *pixel_y<1)*pixel_x=*pixel_y=1;
}
static LONG grid_gap(LONG pixel,LONG other_pixel) {
    LONG larger=pixel>other_pixel?pixel:other_pixel;
    return (larger+pixel/2)/pixel;
}
static LONG digit_width(struct RastPort *rp) {
    LONG widest=0;
    char digit;
    for(digit='0';digit<='9';++digit) {
        LONG width=TextLength(rp,(STRPTR)&digit,1);
        if(width>widest)widest=width;
    }
    return widest;
}
static LONG sheep_block_width(struct RastPort *rp) {
    /* The recessed field contains two counters, not one. */
    return 12*digit_width(rp)+TextLength(rp,(STRPTR)" / ",3)+12;
}
static LONG sheep_error_width(struct RastPort *rp) {
    LONG width=6*digit_width(rp)+12;
    LONG heading=TextLength(rp,(STRPTR)DOLLY_TEXT(MAIN_ERRORS),strlen(DOLLY_TEXT(MAIN_ERRORS)));
    return width>heading?width:heading;
}
static unsigned sheep_progress(void) {
    if(!sheep_view.window || sheep_view.gadgets_detached)return 0;
    uint64_t done,total;
    progress_counts(&done,&total);
    return dolly_sheep_grid_rank(done,total,dolly_sheep_grid_count(sheep_view.l.grid,total));
}
static void fit_grid(DemoLayout *d) {
    LONG pixel_x,pixel_y;
    grid_pixel_size(&pixel_x,&pixel_y);
    d->grid=dolly_sheep_grid_fit(d->right-d->left-3,
        d->grid_bottom-d->grid_top-3,grid_gap(pixel_x,pixel_y),
        grid_gap(pixel_y,pixel_x),pixel_x,pixel_y);
    d->grid_border_x=pixel_x==pixel_y?1:2;
}
static MAIN_UI_SIZE int calculate_layout(DollyDemoView *v,int main_window) {
    struct Window *w=v->window;
    DemoLayout d;
    LONG avail_w,avail_h;
    if(!w)return 0;
    memset(&d,0,sizeof(d));
    /* Intuition supplies actual chrome thickness; no guessed borders.
     * DrawInfo supplies the display pixel aspect ratio (V36+).
     */
    d.pad_x=dolly_amiga_group_window_gap_x(screen_info);
    d.pad_y=DEMO_WINDOW_PAD_Y;
    d.left=(LONG)w->BorderLeft+d.pad_x;
    d.right=(LONG)w->Width-(LONG)w->BorderRight-d.pad_x-1;
    d.top=(LONG)w->BorderTop+d.pad_y;
    d.bottom=(LONG)w->Height-(LONG)w->BorderBottom-
             (main_window?dolly_amiga_group_window_gap_y(screen_info):d.pad_y)-1;
    avail_w=d.right-d.left+1;
    avail_h=d.bottom-d.top+1;
    d.selector_h=dolly_amiga_group_gadget_height(w->RPort->Font);
    if(main_window) {
        unsigned column;
        /* The group frames share the same horizontal edges as Status. */
        const LONG edge=d.left;
        const LONG span=avail_w;
        const LONG usable=span-2*MAIN_GROUP_GAP;
        const LONG inset=dolly_amiga_group_inset_x(screen_info);
        uint32_t minimum[3],widths[3];
        LONG x=0;
        main_group_widths(w->RPort,minimum);
        if(usable<0 || !dolly_gui_fit_three_columns((uint32_t)usable,minimum,widths) ||
           avail_h<place_main_rows(&d,w->RPort->Font))return 0;
        for(column=0;column<3u;++column) {
            const LONG width=(LONG)widths[column];
            d.group_left[column]=edge+x+(LONG)column*MAIN_GROUP_GAP;
            d.group_right[column]=d.group_left[column]+width-1;
            d.selector_x[column]=d.group_left[column]+inset;
            d.selector_w[column]=width-2*inset;
            x+=width;
        }
        d.details_w=(d.selector_w[2]+2*inset)/2;
        d.details_x=d.selector_x[2]+d.selector_w[2]-d.details_w;
        d.main_status_left=d.left+inset;
        d.main_status_right=d.right-inset;
        d.progress_x=d.main_status_left+TextLength(w->RPort,(STRPTR)DOLLY_TEXT(PROGRESS),strlen(DOLLY_TEXT(PROGRESS)))+8;
    } else {
        if(avail_w<248 || avail_h<140)return 0;
        const DollyAmigaProgressFooter footer=
            dolly_amiga_progress_footer(w->RPort,d.right,d.bottom,d.selector_h,1);
        d.footer_button_w=footer.button_w;d.hide_x=footer.hide_x;
        d.log_x=footer.log_x;d.pause_x=footer.action_x;
        d.controls_y=footer.controls_y;d.bar_y=footer.bar_y;
        d.grid_top=d.top+w->RPort->TxHeight+5;
        d.grid_bottom=d.bar_y-5;
        fit_grid(&d);
        if(!d.grid.cols)return 0;
        const LONG block_min=sheep_block_width(w->RPort);
        const LONG error_min=sheep_error_width(w->RPort);
        const LONG spare=d.pause_x-d.left-12-block_min-error_min;
        if(spare<0)return 0;
        d.error_w=error_min+spare/4;
        d.number_w=block_min+spare-spare/4;
        d.error_x=d.left+d.number_w+6;
    }
    v->l=d;
    return 1;
}
static MAIN_UI_SIZE struct Gadget *make_button(struct Gadget *last,DollyDemoView *v,
                                  UWORD id,LONG x,LONG y,LONG width,
                                  const char *title) {
    struct NewGadget ng;
    memset(&ng,0,sizeof(ng));
    ng.ng_VisualInfo=v->visual;
    ng.ng_TextAttr=v->use_topaz?dolly_amiga_topaz_attr():dolly_amiga_text_attr(0);
    ng.ng_LeftEdge=(WORD)x;
    ng.ng_TopEdge=(WORD)y;
    ng.ng_Width=(WORD)width;
    ng.ng_Height=(WORD)v->l.selector_h;
    ng.ng_GadgetID=id;
    ng.ng_GadgetText=(STRPTR)title;
    return CreateGadget(BUTTON_KIND,last,&ng,
                        GA_Disabled,(ULONG)(
                          (id==SHEEP_LOG_ID && !log_available()) ||
                          (id==MAIN_STOP_ID &&
                           !operation_active()) ||
                          (id==MAIN_DETAILS_ID && !operation_active()) ||
                          (id==MAIN_START_ID && !operation_active() && !can_start_operation()) ||
                          (id==SHEEP_PAUSE_ID && !operation_active()) ||
                          (id==MAIN_TARGET_ID && !destination_button_available())),
                        TAG_DONE);
}
static MAIN_UI_SIZE struct Gadget *make_number(struct Gadget *last,DollyDemoView *v,
                                  UWORD id,LONG x,LONG y,LONG width,
                                  ULONG value) {
    struct NewGadget ng;
    memset(&ng,0,sizeof(ng));
    ng.ng_VisualInfo=v->visual;
    ng.ng_TextAttr=v->use_topaz?dolly_amiga_topaz_attr():dolly_amiga_text_attr(0);
    ng.ng_LeftEdge=(WORD)x;
    ng.ng_TopEdge=(WORD)y;
    ng.ng_Width=(WORD)width;
    ng.ng_Height=(WORD)v->l.selector_h;
    ng.ng_GadgetID=id;
    ng.ng_GadgetText=(STRPTR)"";
    return CreateGadget(NUMBER_KIND,last,&ng,
                        GTNM_Number,value,GTNM_Border,TRUE,TAG_DONE);
}
static MAIN_UI_SIZE struct Gadget *make_text(struct Gadget *last,DollyDemoView *v,
                                UWORD id,LONG x,LONG y,LONG width,
                                char *value,ULONG border) {
    struct NewGadget ng;
    memset(&ng,0,sizeof(ng));
    ng.ng_VisualInfo=v->visual;
    ng.ng_TextAttr=v->use_topaz?dolly_amiga_topaz_attr():dolly_amiga_text_attr(0);
    ng.ng_LeftEdge=(WORD)x;
    ng.ng_TopEdge=(WORD)y;
    ng.ng_Width=(WORD)width;
    ng.ng_Height=(WORD)v->l.selector_h;
    ng.ng_GadgetID=id;
    ng.ng_GadgetText=(STRPTR)"";
    return CreateGadget(TEXT_KIND,last,&ng,
                        GTTX_Text,(ULONG)value,
                        GTTX_Border,border,
                        GTTX_Clipped,TRUE,TAG_DONE);
}
static MAIN_UI_SIZE struct Gadget *make_selector(struct Gadget *last,DollyDemoView *v,
                                    UWORD id,unsigned column,LONG y,STRPTR *choices,
                                    unsigned active,int unavailable) {
    struct NewGadget ng={0};
    int disabled=unavailable || main_controls_busy();
    int blank=unavailable || (disabled && !operation_active() &&
                               diagnostic_view==DOLLY_DIAGNOSTIC_VIEW_CLOSED);
    LONG x=v->l.selector_x[column];
    ng.ng_VisualInfo=v->visual;
    ng.ng_TextAttr=v->use_topaz?dolly_amiga_topaz_attr():dolly_amiga_text_attr(0);
    ng.ng_LeftEdge=(WORD)x;
    ng.ng_TopEdge=(WORD)y;
    ng.ng_Width=(WORD)v->l.selector_w[column];
    ng.ng_Height=(WORD)v->l.selector_h;
    ng.ng_GadgetID=id;
    if(disabled && GadToolsBase->lib_Version<37u) {
        ng.ng_GadgetText=blank?blank_cycle_labels[0]:choices[active];
        return CreateGadget(BUTTON_KIND,last,&ng,GA_Disabled,TRUE,TAG_DONE);
    }
    return CreateGadget(CYCLE_KIND,last,&ng,
                        GTCY_Labels,(ULONG)(blank?blank_cycle_labels:choices),
                        GTCY_Active,(ULONG)(blank?0u:active),
                        GA_Disabled,(ULONG)disabled,
                        TAG_DONE);
}
static MAIN_UI_SIZE int rebuild_gadgets(DollyDemoView *v,int main_window) {
    struct Gadget *last;
    DemoLayout *d=&v->l;
    if(!calculate_layout(v,main_window))return 0;
    update_labels(v);
    if(main_window)main_cycle_rebuild=0;
    if(v->gadgets) {
        /* IDCMP_SIZEVERIFY already detached the list before sizing.
         * Never remove the same gadgets twice.
         */
        if(!v->gadgets_detached)
            RemoveGList(v->window,v->gadgets,-1);
        FreeGadgets(v->gadgets);
        v->gadgets=NULL;
        v->details=NULL;v->settings=NULL;
        v->stop=NULL;v->start=NULL;
        v->count=NULL;v->errors=NULL;v->log=NULL;v->pause=NULL;
        v->device=NULL;v->target_button=NULL;
        v->status=NULL;
        memset(v->selectors,0,sizeof(v->selectors));
        memset(v->operation_options,0,sizeof(v->operation_options));
    }
    last=CreateContext(&v->gadgets);
    if(!last)return 0;
    if(main_window) {
        unsigned role;
        prepare_medium_modes(v);
        update_main_status();
        last=make_button(last,v,MAIN_SOURCE_ID,d->selector_x[1],d->endpoint_button_y,
                         d->selector_w[1],DOLLY_TEXT(SOURCE_BUTTON));
        if(!last)return 0;
        v->device=last;
        last=make_button(last,v,MAIN_TARGET_ID,d->selector_x[2],d->endpoint_button_y,
                         d->selector_w[2],DOLLY_TEXT(DESTINATION_BUTTON));
        if(!last)return 0;
        v->target_button=last;
        last=make_selector(last,v,MAIN_OPERATION_ID,0,d->selector_y,
                           demo_operations,primary_operation(),0);
        if(!last)return 0;
        v->selectors[0]=last;
        for(role=0;role<2u;++role) {
            last=make_selector(last,v,role?MAIN_TARGET_MODE_ID:MAIN_SOURCE_MODE_ID,
                               role+1u,d->selector_y,v->mode_labels[role],
                               v->mode_active[role],!v->mode_count[role]);
            if(!last)return 0;
            v->selectors[role+1u]=last;
        }
        DollyOperationOption options[2];
        unsigned count=operation_options(options);
        for(unsigned i=0;i<count;++i) {
            const DollyOperationOption *option=&options[i];
            last=make_selector(last,v,option->id,0,i?d->endpoint_frame_y:d->endpoint_button_y,
                               option->labels,option->active,option->unavailable);
            if(!last)return 0;
            v->operation_options[i]=last;
        }
        last=make_button(last,v,MAIN_SETTINGS_ID,d->selector_x[0],d->controls_y,
                         d->selector_w[0],DOLLY_TEXT(SETTINGS));
        if(!last)return 0;
        v->settings=last;
        last=make_button(last,v,MAIN_START_ID,d->selector_x[1],d->controls_y,
                         d->selector_w[1],action_label(1));
        if(!last)return 0;
        /* Keep the label on the gadget so Intuition can repaint it
         * while tracking a pressed mouse button. */
        if(last->GadgetText)last->GadgetText->FrontPen=system_pen(SHINEPEN);
        v->start=last;
        last=make_button(last,v,MAIN_STOP_ID,d->selector_x[2],d->controls_y,
                         d->selector_w[2],DOLLY_TEXT(STOP));
        if(!last)return 0;
        v->stop=last;
        last=make_button(last,v,MAIN_DETAILS_ID,d->details_x,d->main_progress_y,
                         d->details_w,DOLLY_TEXT(DETAILS));
        if(!last)return 0;
        v->details=last;
        render_main_status(1);
        last=make_text(last,v,MAIN_STATUS_ID,d->main_status_left+3,d->main_status_y,
                       d->main_status_right-d->main_status_left-5,v->shown_status,FALSE);
        if(!last)return 0;
        v->status=last;
    } else {
        last=make_text(last,v,SHEEP_COUNT_ID,d->left,d->controls_y,
                       d->number_w,v->block_label,TRUE);
        if(!last)return 0;
        v->count=last;
        last=make_number(last,v,SHEEP_ERRORS_ID,d->error_x,d->controls_y,
                         d->error_w,(ULONG)operation.errors);
        if(!last)return 0;
        v->errors=last;
        v->displayed_errors=(ULONG)operation.errors;
        last=make_button(last,v,SHEEP_PAUSE_ID,d->pause_x,d->controls_y,
                         d->footer_button_w,action_label(0));
        if(!last)return 0;
        v->pause=last;
        last=make_button(last,v,SHEEP_LOG_ID,d->log_x,d->controls_y,
                         d->footer_button_w,DOLLY_TEXT(MAIN_SHOW_LOG));
        if(!last)return 0;
        v->log=last;
        last=make_button(last,v,SHEEP_HIDE_ID,d->hide_x,d->controls_y,
                         d->footer_button_w,dolly_amiga_progress_dismiss_label(operation_active()));
        if(!last)return 0;
    }
    AddGList(v->window,v->gadgets,(ULONG)-1,-1,NULL);
    v->gadgets_detached=0;
    RefreshGList(v->gadgets,v->window,NULL,-1);
    GT_RefreshWindow(v->window,NULL);
    v->action_label=action_label(main_window);
    v->dismiss_label=dolly_amiga_progress_dismiss_label(operation_active());
    return 1;
}
static MAIN_UI_SIZE void destroy_view(DollyDemoView *v) {
    if(v->window) {
        if(v->gadgets && v->gadgets_detached) {
            /* Already detached; leave the list freeable below. */
            v->gadgets_detached=0;
        }
        dolly_amiga_frame_close(v->window);
        v->window=NULL;
    }
    if(v->gadgets) {FreeGadgets(v->gadgets);v->gadgets=NULL;}
    if(v->visual) {FreeVisualInfo(v->visual);v->visual=NULL;}
    if(v->cell_result)FreeVec(v->cell_result);
    v->cell_result=NULL;
    v->cell_allocated=v->cell_count=0;
    v->details=NULL;v->settings=NULL;
    v->stop=NULL;v->start=NULL;
    v->count=NULL;v->errors=NULL;
    v->device=NULL;v->target_button=NULL;
    v->status=NULL;
        memset(v->selectors,0,sizeof(v->selectors));
}
/* Measure the actual active font and window chrome, then tell Intuition
 * the smallest outer rectangle that fits the required GadTools controls.
 * Optional explanatory prose is not a sizing constraint.
 */
static DollyWindowFit main_window_fit,sheep_window_fit;

static MAIN_UI_SIZE int set_content_minimum(DollyDemoView *v,int main_window) {
    DollyGuiMinMetrics m;
    DollyGuiMinimum minimum;
    struct Window *w=v->window;
    struct RastPort *rp=w->RPort;
    memset(&m,0,sizeof(m));
    if(!rp->Font)return 0;
    m.border_left=(ULONG)w->BorderLeft;
    m.border_right=(ULONG)w->BorderRight;
    m.border_top=(ULONG)w->BorderTop;
    m.border_bottom=(ULONG)w->BorderBottom;
    m.padding_x=(ULONG)dolly_amiga_group_window_gap_x(screen_info);
    m.padding_y=DEMO_WINDOW_PAD_Y;
    m.line_height=(ULONG)rp->Font->tf_YSize;
    if(main_window) {
        DemoLayout d={0};
        uint32_t group[3];
        main_group_widths(rp,group);
        LONG width=(LONG)(group[0]+group[1]+group[2])+2*MAIN_GROUP_GAP+
                   w->BorderLeft+w->BorderRight+2*m.padding_x;
        LONG height=place_main_rows(&d,rp->Font)+w->BorderTop+w->BorderBottom+
                    m.padding_y+dolly_amiga_group_window_gap_y(screen_info);
        if(!dolly_amiga_window_fits(&main_window_fit,width,height,w->Width,w->Height))return 0;
        return WindowLimits(w,width,w->Height,0,w->Height)!=FALSE;
    }
    {
        ULONG scan_width=(ULONG)TextLength(rp,(STRPTR)DOLLY_TEXT(MAIN_COUNTER_SCAN),
                strlen(DOLLY_TEXT(MAIN_COUNTER_SCAN)));
        ULONG image_width=(ULONG)TextLength(rp,(STRPTR)DOLLY_TEXT(MAIN_COUNTER_IMAGE),
                strlen(DOLLY_TEXT(MAIN_COUNTER_IMAGE)));
        m.heading_width=(scan_width>image_width?scan_width:image_width)+8u+10u*(ULONG)digit_width(rp)+
                (ULONG)TextLength(rp,(STRPTR)DOLLY_TEXT(MAIN_GRID_LEGEND),
                strlen(DOLLY_TEXT(MAIN_GRID_LEGEND)));
    }
    {
        const DollyAmigaProgressFooter footer=dolly_amiga_progress_footer(rp,0,0,dolly_amiga_group_gadget_height(rp->Font),1);
        m.footer_button_width=(ULONG)footer.button_w;
        ULONG footer_width=sheep_block_width(rp)+sheep_error_width(rp)+24+3*m.footer_button_width;
        if(m.heading_width<footer_width)m.heading_width=footer_width;
    }
    minimum=dolly_gui_measure_minimum(DOLLY_GUI_WINDOW_SHEEP,m);
    if(!minimum.valid)return 0;
    if(!dolly_amiga_window_fits(&sheep_window_fit,(LONG)minimum.outer_width,
        (LONG)minimum.outer_height,w->Width,w->Height))return 0;
    return WindowLimits(w,(LONG)minimum.outer_width,
                        (LONG)minimum.outer_height,0,0)!=FALSE;
}
static MAIN_UI_SIZE int open_view(DollyDemoView *v,int main_window,const char *title,
                     ULONG left,ULONG top,ULONG width,ULONG height) {
    v->visual=GetVisualInfo(public_screen,TAG_DONE);
    if(!v->visual)return 0;
    v->window=OpenWindowTags(NULL,
        WA_PubScreen,(ULONG)public_screen,
        WA_Title,(ULONG)title,
        WA_Left,left,WA_Top,top,
        WA_Width,width,main_window?WA_InnerHeight:WA_Height,height,
        /* Safe initial limits; replaced by measured WindowLimits() below. */
        WA_MinWidth,100,WA_MinHeight,75,
        WA_MaxWidth,(ULONG)public_screen->Width,
        WA_MaxHeight,(ULONG)public_screen->Height-
                     ((ULONG)public_screen->BarHeight+1ul),
        WA_DragBar,TRUE,DOLLY_WINDOW_FRAME,
        WA_CloseGadget,TRUE,WA_SizeGadget,TRUE,
        WA_Activate,TRUE,WA_SmartRefresh,TRUE,WA_ReportMouse,main_window?TRUE:FALSE,
        WA_IDCMP,IDCMP_CLOSEWINDOW|IDCMP_GADGETUP|
                 IDCMP_REFRESHWINDOW|IDCMP_NEWSIZE|IDCMP_SIZEVERIFY|
                 (main_window?(IDCMP_MENUPICK|IDCMP_MOUSEMOVE|IDCMP_ACTIVEWINDOW|IDCMP_INACTIVEWINDOW):0),
        TAG_DONE);
    if(!v->window)return 0;
    SetFont(v->window->RPort,v->use_topaz?dolly_amiga_topaz():dolly_amiga_font(0));
    if(!set_content_minimum(v,main_window))return 0;
    return rebuild_gadgets(v,main_window);
}
static void clear_client(DollyDemoView *v) {
    struct Window *w=v->window;
    fill(w->RPort,system_pen(BACKGROUNDPEN),
         w->BorderLeft,w->BorderTop,
         (LONG)w->Width-w->BorderRight-1,
         (LONG)w->Height-w->BorderBottom-1);
}
static void update_numbers(DollyDemoView *v) {
    if(!v->window || !v->count)return;
    /* Keep the formatted counter in view-owned storage. */
    update_labels(v);
    GT_SetGadgetAttrs(v->count,v->window,NULL,
                      GTTX_Text,(ULONG)v->block_label,TAG_DONE);
    v->counter_steps=0;
    if(v->errors && v->displayed_errors!=(ULONG)operation.errors) {
        GT_SetGadgetAttrs(v->errors,v->window,NULL,
                          GTNM_Number,(ULONG)operation.errors,TAG_DONE);
    }
    v->displayed_errors=(ULONG)operation.errors;
}
static void ghost_area(struct RastPort *rp,LONG x,LONG y,LONG right,LONG bottom) {
    static UWORD pattern[]={0xaaaa,0x5555};
    SetDrMd(rp,JAM1);
    SetAfPt(rp,pattern,1);
    fill(rp,system_pen(BACKGROUNDPEN),x,y,right,bottom);
    SetAfPt(rp,NULL,0);
}
static void draw_endpoint_frame(unsigned column,const char *caption,int inactive) {
    DemoLayout *d=&main_view.l;
    struct RastPort *rp=main_view.window->RPort;
    struct TagItem tags[]={
        {GT_VisualInfo,(ULONG)main_view.visual},
        {GTBB_Recessed,TRUE},
        {TAG_DONE,0}
    };
    LONG x=d->selector_x[column],y=d->endpoint_frame_y;
    LONG width=d->selector_w[column],height=d->selector_h;
    SetDrMd(rp,JAM1);
    fill(rp,system_pen(BACKGROUNDPEN),x+2,y+2,x+width-3,y+height-3);
    DrawBevelBoxA(rp,x,y,width,height,tags);
    SetAPen(rp,system_pen(TEXTPEN));
    Move(rp,x+4,y+(height-rp->TxHeight)/2+rp->TxBaseline);
    Text(rp,(STRPTR)caption,strlen(caption));
    /* This frame is painted directly, so GadTools cannot ghost it. */
    if(inactive)ghost_area(rp,x,y,x+width-1,y+height-1);
}

static void draw_endpoint_frames(void) {
    int busy=main_controls_busy();
    draw_endpoint_frame(1,main_view.source_label,busy || !source_mode_mask());
    draw_endpoint_frame(2,main_view.target_label,
                        busy || (!destination_mode_mask() && !destination_button_available()));
}

/* Keep the timing text and percentage centred as a group. On a narrow
 * well, prefer elapsed time alone, then fall back to just the percentage. */
static void draw_progress_well(DollyDemoView *v,LONG left,LONG y,LONG right,int full,int disabled) {
    struct RastPort *rp=v->window->RPort;
    const LONG span=dolly_amiga_progress_span(left,right);
    if(!span)return;
    const ULONG filled=progress_units((ULONG)span),percent=progress_units(100);
    if(!full && filled==(ULONG)v->bar_filled && percent==v->displayed_percent &&
       timing_revision==v->displayed_timing)return;
    char pct[8],text[sizeof(timing_caption)+sizeof(pct)+2];
    char *end=pct;
    append_u32(&end,pct+sizeof(pct)-2,percent);
    *end++='%';
    *end='\0';
    const LONG space=span-TextLength(rp,(STRPTR)pct,end-pct);
    const char *timing=NULL;
    if(space>0 && operation_active() && timing_caption[0]) {
        const LONG gap=TextLength(rp,(STRPTR)"  ",2);
        const uint32_t full_width=(uint32_t)(TextLength(rp,(STRPTR)timing_caption,strlen(timing_caption))+gap);
        const uint32_t elapsed_width=(uint32_t)(TextLength(rp,(STRPTR)elapsed_caption,strlen(elapsed_caption))+gap);
        const uint32_t chosen=dolly_gui_progress_caption_width((uint32_t)space,full_width,elapsed_width);
        if(chosen)timing=chosen==full_width?timing_caption:elapsed_caption;
    }
    if(timing && *timing)snprintf(text,sizeof(text),"%s  %s",timing,pct);
    dolly_amiga_draw_progress(rp,v->visual,screen_info->dri_Pens,left,y,right,
                              v->l.selector_h,filled,timing && *timing?text:pct,full,disabled);
    v->displayed_percent=percent;
    v->displayed_timing=timing_revision;
    v->bar_filled=(LONG)filled;
}
static void draw_main_progress(int full) {
    DemoLayout *d=&main_view.l;
    struct Window *w=main_view.window;
    struct RastPort *rp=w->RPort;
    LONG right=d->details_x-MAIN_PROGRESS_GAP-1;
    LONG y=d->main_progress_y,h=d->selector_h;
    if(main_view.gadgets_detached)return;
    const int disabled=!operation_active() && bitmap_progress<0 &&
                       diagnostic_view==DOLLY_DIAGNOSTIC_VIEW_CLOSED;
    full=full || disabled!=main_view.bar_disabled;
    if(full) {
        SetDrMd(rp,JAM1);
        fill(rp,system_pen(BACKGROUNDPEN),d->main_status_left,y,d->progress_x-1,y+h-1);
        label(w,d->main_status_left,y+(h-rp->TxHeight)/2+rp->TxBaseline,DOLLY_TEXT(PROGRESS));
        if(disabled)ghost_area(rp,d->main_status_left,y,d->progress_x-1,y+h-1);
        main_view.bar_disabled=disabled;
    }
    draw_progress_well(&main_view,d->progress_x,y,right,full,disabled);
}


static void show_analysis_status(const char *status) {
    text_copy(main_view.status_label,sizeof(main_view.status_label),status);
    render_main_status(0);
}

static void show_bitmap_progress(unsigned percent) {
    if(bitmap_progress<0)
        show_analysis_status(DOLLY_TEXT(MAIN_ALLOC_BITMAP));
    bitmap_progress=(int)percent;
    draw_main_progress(0);
}

static void draw_main_static(void) {
    DemoLayout *d=&main_view.l;
    struct TagItem tags[3];
    if(!main_view.window)return;
    unsigned column;
    for(column=0;column<3u;++column) {
        const DollyAmigaGroupFrame frame={
            d->group_left[column],d->main_operation_y,d->group_right[column],
            d->main_group_bottom,selector_titles[column]
        };
        dolly_amiga_group_frame(main_view.window->RPort,screen_info,&frame);
    }
    tags[0].ti_Tag=GT_VisualInfo;
    tags[0].ti_Data=(ULONG)main_view.visual;
    tags[1].ti_Tag=GTBB_Recessed;
    tags[1].ti_Data=TRUE;
    tags[2].ti_Tag=TAG_DONE;
    tags[2].ti_Data=0;
    DrawBevelBoxA(main_view.window->RPort,d->main_status_left,d->main_status_y-2,
                  d->main_status_right-d->main_status_left+1,d->selector_h+4,tags);
    const DollyAmigaGroupFrame controls={
        d->group_left[0],d->main_control_y,d->group_right[2],
        d->main_control_bottom,DOLLY_TEXT(OPERATION_CONTROL)
    };
    dolly_amiga_group_frame(main_view.window->RPort,screen_info,&controls);
    const DollyAmigaGroupFrame status={
        d->group_left[0],d->main_status_title_y,d->group_right[2],
        d->main_status_bottom,DOLLY_TEXT(STATUS)
    };
    dolly_amiga_group_frame(main_view.window->RPort,screen_info,&status);
    draw_endpoint_frames();
}
static void sheep_mark_cells(uint64_t total,uint64_t first,uint64_t sectors,UBYTE kind) {
    DollyDemoView *v=&sheep_view;
    if(!v->cell_result || v->displayed_grid_total!=total ||
       !sectors || first>=total)return;
    const unsigned lo=dolly_sheep_grid_rank(first,total,v->cell_count);
    const uint64_t limit=sectors<total-first?first+sectors:total;
    const unsigned hi=dolly_sheep_grid_rank(limit-1,total,v->cell_count);
    for(unsigned i=lo;i<=hi && i<v->cell_count;++i)
        if(v->cell_result[i]!='X')v->cell_result[i]=kind;
}
static void sheep_reset_markers(void) {
    sheep_view.displayed_grid_total=0;
    sheep_view.cell_count=0;
    transfer_fault_total=0;
}
static void sheep_sync_markers(uint64_t total,unsigned count) {
    DollyDemoView *v=&sheep_view;
    if(v->displayed_grid_total==total && v->cell_count==count &&
       (!count || v->cell_result))return;
    if(count>v->cell_allocated) {
        if(v->cell_result)FreeVec(v->cell_result);
        v->cell_result=AllocVec(count,MEMF_PUBLIC);
        v->cell_allocated=v->cell_result?count:0;
    }
    v->displayed_grid_total=total;
    v->cell_count=count;
    if(!v->cell_result || !count)return;
    memset(v->cell_result,0,count);
    if(scan_result && total==surface.total) {
        /* Absolute LBAs keep retries/errors in the right place after resize. */
        for(const DollySurfaceLogPage *p=surface.log.first;p;p=p->next)
            for(unsigned i=0;i<p->count;++i) {
                const DollySurfaceEvent *e=&p->entries[i];
                if(e->lba<surface.first_lba)continue;
                if(e->kind==DOLLY_SURFACE_RETRY || e->kind==DOLLY_SURFACE_UNREADABLE)
                    sheep_mark_cells(total,e->lba-surface.first_lba,e->sectors,
                                     e->kind==DOLLY_SURFACE_UNREADABLE?'X':'R');
            }
    } else if(transfer_result && total==transfer_fault_total) {
        sheep_mark_cells(total,transfer_fault_at,1,'X');
    }
}
static void draw_cell(unsigned idx,unsigned completed) {
    const DemoLayout *d=&sheep_view.l;
    const DollySheepGrid *g=&d->grid;
    struct RastPort *rp=sheep_view.window->RPort;
    if(!g->cols || idx>=(unsigned)(g->cols*g->rows))return;
    const int col=(int)(idx%(unsigned)g->cols),row=(int)(idx/(unsigned)g->cols);
    const LONG x=d->left+2+dolly_sheep_grid_edge(g->width,g->gap_x,g->cols,col);
    const LONG y=d->grid_top+2+dolly_sheep_grid_edge(g->height,g->gap_y,g->rows,row);
    const LONG right=d->left+1+dolly_sheep_grid_edge(g->width,g->gap_x,g->cols,col+1)-g->gap_x;
    const LONG bottom=d->grid_top+1+dolly_sheep_grid_edge(g->height,g->gap_y,g->rows,row+1)-g->gap_y;
    const LONG bw=d->grid_border_x;
    const UBYTE marker=sheep_view.cell_result?sheep_view.cell_result[idx]:0;
    const UWORD ink=system_pen(SHADOWPEN),empty=system_pen(BACKGROUNDPEN);
    static UWORD stripes[]={0xaaaa};
    SetDrMd(rp,JAM1);
    if(marker=='X' || marker=='R') {
        fill(rp,ink,x,y,right,bottom);
        fill(rp,empty,x+bw,y+1,right-bw,bottom-1);
        if(marker=='R') {
            /* Use identical pattern rows for one-pixel vertical stripes. */
            SetAfPt(rp,stripes,0);
            fill(rp,ink,x+bw,y+1,right-bw,bottom-1);
            SetAfPt(rp,NULL,0);
        }
    } else {
        fill(rp,idx<completed?ink:empty,x,y,right,bottom);
    }
}
static void draw_sheep_static(void) {
    const DollyAmigaTransfer *const t=transfer;
    DemoLayout *d=&sheep_view.l;
    struct RastPort *rp;
    struct TagItem tags[3];
    unsigned i;
    uint64_t shown,total;
    progress_counts(&shown,&total);
    const unsigned count=dolly_sheep_grid_count(d->grid,total);
    const unsigned completed=dolly_sheep_grid_rank(shown,total,count);
    const char *heading=conversion_result?"Converting image...":transfer_result?
                       (validating_restore()?source_check_heading(t):
                        t->hfs_projection?"Writing HFS Standard...":t->restoring?"Restoring image...":t->resizing?"Cloning partition...":"Copying sectors..."):
                       image_result?DOLLY_TEXT(MAIN_COUNTER_IMAGE):DOLLY_TEXT(MAIN_COUNTER_SCAN);
    if(!sheep_view.window)return;
    rp=sheep_view.window->RPort;
    sheep_sync_markers(total,count);
    LONG heading_right=d->right;
    if(count) {
        char legend[112],lo[21],hi[21];
        const uint64_t per_cell=total/count;
        dolly_surface_log_decimal(lo,per_cell);
        if(total%count) {
            dolly_surface_log_decimal(hi,per_cell+1);
            snprintf(legend,sizeof(legend),"%s%s (%s) sectors",DOLLY_TEXT(MAIN_GRID_LEGEND),lo,hi);
        } else {
            snprintf(legend,sizeof(legend),"%s%s %s",DOLLY_TEXT(MAIN_GRID_LEGEND),lo,
                     per_cell==1?"sector":"sectors");
        }
        LONG width=(LONG)TextLength(rp,(STRPTR)legend,strlen(legend));
        label(sheep_view.window,d->right+1-width,d->top+rp->TxBaseline,legend);
        heading_right=d->right-width-8;
    }
    /* The grid legend remains a separate right-aligned value. Fit the
     * section caption and its notch in the part of the row it leaves. */
    const LONG heading_room=heading_right-d->left+1;
    const LONG heading_pad=2*TextLength(rp,(STRPTR)" ",1)+
                            4*dolly_amiga_group_stroke_x(screen_info)+4;
    if(TextLength(rp,(STRPTR)heading,strlen(heading))+heading_pad>heading_room)
        heading=DOLLY_TEXT(MAIN_COUNTER_HEADING);
    if(TextLength(rp,(STRPTR)heading,strlen(heading))+heading_pad<=heading_room)
        dolly_amiga_section_heading(rp,screen_info,d->left,d->top,heading_right,heading);
    tags[0].ti_Tag=GT_VisualInfo;
    tags[0].ti_Data=(ULONG)sheep_view.visual;
    tags[1].ti_Tag=GTBB_Recessed;
    tags[1].ti_Data=TRUE;
    tags[2].ti_Tag=TAG_DONE;
    tags[2].ti_Data=0;
    DrawBevelBoxA(rp,d->left,d->grid_top,
                  d->right-d->left+1,d->grid_bottom-d->grid_top+1,tags);
    for(i=0;i<completed;++i)draw_cell(i,completed);
    for(;sheep_view.cell_result && i<count;++i)
        if(sheep_view.cell_result[i])draw_cell(i,completed);
    draw_progress_well(&sheep_view,d->left,d->bar_y,d->right,1,0);
    label(sheep_view.window,d->left,d->controls_y-3,DOLLY_TEXT(MAIN_BLOCKS));
    label(sheep_view.window,d->error_x,d->controls_y-3,DOLLY_TEXT(MAIN_ERRORS));
}
static void draw_full(DollyDemoView *v,int main_window) {
    clear_client(v);
    if(main_window)draw_main_static();
    else draw_sheep_static();
    RefreshGList(v->gadgets,v->window,NULL,-1);
    GT_RefreshWindow(v->window,NULL);
    if(main_window)draw_main_progress(1);
}
static MAIN_UI_SIZE int show_sheep(void) {
    ULONG top=(ULONG)public_screen->BarHeight+1ul;
    if(!counter_available())return 0;
    if(sheep_view.window)return 1;
    const char *title=DOLLY_TEXT(MAIN_COUNTER_TITLE);
    sheep_view.use_topaz=0;
    for(;;) {
        memset(&sheep_window_fit,0,sizeof(sheep_window_fit));
        if(open_view(&sheep_view,0,title,0,top,(ULONG)public_screen->Width,
                     (ULONG)public_screen->Height-top))break;
        destroy_view(&sheep_view);
        if(!sheep_window_fit.reason || sheep_view.use_topaz || !dolly_amiga_topaz() ||
           dolly_amiga_topaz()==dolly_amiga_font(0)) {
            dolly_amiga_window_error(main_view.window,title,&sheep_window_fit,sheep_view.use_topaz);
            return 0;
        }
        sheep_view.use_topaz=1;
    }
    dolly_operation_show_sheep_counter(&operation);
    draw_full(&sheep_view,0);
    update_numbers(&sheep_view);
    return 1;
}
static MAIN_UI_SIZE void hide_sheep(void) {
    destroy_view(&sheep_view);
    dolly_operation_hide_sheep_counter(&operation);
}
static int io_settings_available(void) {
    return !main_controls_busy();
}
static void set_cycle_state(struct Gadget *g,STRPTR *labels,unsigned active,int unavailable) {
    int disabled=unavailable || main_controls_busy();
    int blank=unavailable || (disabled && !operation_active() &&
                               diagnostic_view==DOLLY_DIAGNOSTIC_VIEW_CLOSED);
    if(!g || ((g->Flags&GFLG_DISABLED)!=0)==disabled)return;
    if(GadToolsBase->lib_Version<37u) {
        main_cycle_rebuild=1;
        return;
    }
    GT_SetGadgetAttrs(g,main_view.window,NULL,
                      GTCY_Labels,(ULONG)(blank?blank_cycle_labels:labels),
                      GTCY_Active,(ULONG)(blank?0u:active),
                      GA_Disabled,(ULONG)disabled,TAG_DONE);
}
static int about_available(void) {
    return operation.state!=DOLLY_OP_RUNNING && diagnostic_view==DOLLY_DIAGNOSTIC_VIEW_CLOSED &&
           !endpoint_picker;
}

static void update_main_actions(void) {
    int active=operation_active();
    int diagnostic=diagnostic_view!=DOLLY_DIAGNOSTIC_VIEW_CLOSED;
    if(sheep_view.window && sheep_view.pause)
        GT_SetGadgetAttrs(sheep_view.pause,sheep_view.window,NULL,
                          GA_Disabled,(ULONG)!active,TAG_DONE);
    if(sheep_view.window && sheep_view.log)
        GT_SetGadgetAttrs(sheep_view.log,sheep_view.window,NULL,
                          GA_Disabled,(ULONG)!log_available(),TAG_DONE);
    if(!main_view.window)return;
    if(settings_menu) {
        if(io_settings_available())OnMenu(main_view.window,IO_SETTINGS_ITEM);
        else OffMenu(main_view.window,IO_SETTINGS_ITEM);
        if(io_settings_available() && AslBase)OnMenu(main_view.window,RESUME_IMAGE_ITEM);
        else OffMenu(main_view.window,RESUME_IMAGE_ITEM);
        if(about_available())OnMenu(main_view.window,ABOUT_ITEM);
        else OffMenu(main_view.window,ABOUT_ITEM);
    }
    if(main_view.settings)
        GT_SetGadgetAttrs(main_view.settings,main_view.window,NULL,
                          GA_Disabled,(ULONG)!io_settings_available(),TAG_DONE);
    if(main_view.stop)
        GT_SetGadgetAttrs(main_view.stop,main_view.window,NULL,
                          GA_Disabled,(ULONG)(!active && !diagnostic_running),TAG_DONE);
    if(main_view.details)
        GT_SetGadgetAttrs(main_view.details,main_view.window,NULL,
                          GA_Disabled,(ULONG)(!active && diagnostic_view!=DOLLY_DIAGNOSTIC_VIEW_HIDDEN),TAG_DONE);
    if(main_view.start)
        GT_SetGadgetAttrs(main_view.start,main_view.window,NULL,
                          GA_Disabled,(ULONG)(diagnostic || (!active && (endpoint_picker ||
                          !can_start_operation()))),TAG_DONE);
    if(main_view.device)
        GT_SetGadgetAttrs(main_view.device,main_view.window,NULL,
                          GA_Disabled,(ULONG)(diagnostic || active || !source_mode_mask() ||
                          endpoint_picker),TAG_DONE);
    if(main_view.target_button)
        GT_SetGadgetAttrs(main_view.target_button,main_view.window,NULL,
                          GA_Disabled,(ULONG)(diagnostic || active || !destination_button_available() ||
                          endpoint_picker),TAG_DONE);
    {
        unsigned role;
        set_cycle_state(main_view.selectors[0],demo_operations,primary_operation(),0);
        for(role=0;role<2u;++role)
            set_cycle_state(main_view.selectors[role+1u],main_view.mode_labels[role],
                            main_view.mode_active[role],!main_view.mode_count[role]);
        DollyOperationOption options[2];
        unsigned count=operation_options(options);
        for(unsigned i=0;i<count;++i)
            set_cycle_state(main_view.operation_options[i],options[i].labels,
                            options[i].active,options[i].unavailable);
    }
    if(!main_view.gadgets_detached) {
        render_main_status(1);
        draw_endpoint_frames();
        draw_main_progress(0);
    }
}
/* Rebuild only after draining the window queues, whose IAddress fields
 * can still reference the current gadgets. */
static void sync_action_labels(void) {
    int changed=0;
    if(main_view.window && !main_view.gadgets_detached &&
       (main_cycle_rebuild ||
        (main_view.action_label && strcmp(main_view.action_label,action_label(1)))) &&
       rebuild_gadgets(&main_view,1)) {
        draw_full(&main_view,1);
        changed=1;
    }
    if(sheep_view.window && !sheep_view.gadgets_detached &&
       ((sheep_view.action_label && strcmp(sheep_view.action_label,action_label(0))) ||
        sheep_view.dismiss_label!=dolly_amiga_progress_dismiss_label(operation_active())) &&
       rebuild_gadgets(&sheep_view,0)) {
        draw_full(&sheep_view,0);
        changed=1;
    }
    if(changed)update_main_actions();
}
static void refresh_main_selection(void) {
    if(!main_view.window)return;
    update_main_status();
    update_main_actions();
}
static void progress_view_update(unsigned old,int cell_changed) {
    const int running=operation.state==DOLLY_OP_RUNNING;
    const int show_counter=sheep_view.window && !sheep_view.gadgets_detached;
    if(!running && !show_counter)return;
    uint64_t shown,total;
    progress_counts(&shown,&total);
    ULONG percent=total?(ULONG)(shown*100u/total):0;
    if(running)update_timing_caption(operation_now(),0);
    if(running && (percent!=main_view.displayed_percent ||
                   timing_revision!=main_view.displayed_timing))draw_main_progress(0);
    if(!show_counter)return;
    const unsigned count=dolly_sheep_grid_count(sheep_view.l.grid,total);
    const unsigned now=dolly_sheep_grid_rank(shown,total,count);
    unsigned cell;
    if(total!=sheep_view.displayed_grid_total)draw_full(&sheep_view,0);
    else if(old!=now || cell_changed || !running)
        for(cell=old<now?old:now;cell<count && cell<=(old>now?old:now);++cell)
            draw_cell(cell,now);
    /* For lengthy scans, keep the exact sector count moving even
     * while the integer percentage stays the same. */
    if(++sheep_view.counter_steps>=COUNTER_UPDATE_STEPS ||
       percent!=sheep_view.displayed_percent ||
       timing_revision!=sheep_view.displayed_timing ||
       (ULONG)operation.errors!=sheep_view.displayed_errors || !running) {
        DemoLayout *d=&sheep_view.l;
        if(!sheep_view.gadgets_detached)
            draw_progress_well(&sheep_view,d->left,d->bar_y,d->right,0,0);
        update_numbers(&sheep_view);
    }
}
static void toggle_pause(void) {
    quit_blocked=0;
    if(operation.state==DOLLY_OP_RUNNING) {
        set_transfer_activity(0);
        (void)dolly_operation_pause(&operation);
    } else if(operation.state==DOLLY_OP_PAUSED) {
        (void)dolly_operation_resume(&operation);
        set_transfer_activity(!validating_restore() && !image.resume_buffer);
    }
    refresh_main_selection();
    progress_view_update(sheep_progress(),1);
}

static const char *operation_outcome_text(const char *result) {
    if(!strcmp(result,"Completed"))return DOLLY_TEXT(MAIN_DONE);
    if(!strcmp(result,"Failed"))return DOLLY_TEXT(MAIN_FAILED);
    if(!strcmp(result,"Stopped"))return DOLLY_TEXT(MAIN_STOPPED);
    if(!strcmp(result,"Completed with read errors"))return DOLLY_TEXT(MAIN_READ_ERRORS);
    return result;
}
#define OPERATION_SUMMARY_SIZE 736u
static MAIN_UI_SIZE void format_operation_summary(char text[OPERATION_SUMMARY_SIZE],const char *result) {
    const DollyAmigaTransfer *const t=transfer;
    const char *source=selected_source.path;
    const char *target=scan_result?"None (read only)":
                       transfer_result && t->sfs_export_path[0]?t->sfs_export_path:selected_target.path;
    const char *name=selected_operation==DOLLY_DEMO_RDB_RECOVERY?
                     (const char *)vet_modes[1]:(const char *)demo_operations[primary_operation()];
    const char *amount=conversion_result?"Image data verified":scan_result?"Range bytes checked":image_result?"Input bytes imaged":"Bytes copied";
    uint32_t sector=conversion_result?conversion.sector_bytes:scan_result?surface.sector_bytes:image_result?image.reader.sector_bytes:
                                                            t?t->target.sector_bytes:0u;
    uint64_t bytes=operation.completed_blocks*sector;
    char completed[21],total[21],byte_count[21];
    size_t used;
    char mode[48];
    if(conversion_result)name="Convert disk image";
    else if(transfer_result && t->sfs_export_path[0])name="Prepare SFS working image";
    else if(transfer_result && t->image.apple_template)name="Build Macintosh disk";
    else if(transfer_result && t->whole_apple)name="Copy complete Apple disk";
    else if(transfer_result && t->hfs_projection==DOLLY_HFS_PROJECTION_CONVERT)name="Convert HFS Plus to HFS Standard";
    else if(transfer_result && t->hfs_projection)
        name=t->restoring?"Restore and resize HFS Standard":"Clone and resize HFS Standard";
    else if(selected_operation==DOLLY_DEMO_COPY) {
        snprintf(mode,sizeof(mode),"Copy (%s)",(const char *)copy_modes[copy_mode]);
        name=mode;
    }
    dolly_surface_log_decimal(completed,operation.completed_blocks);
    dolly_surface_log_decimal(total,operation.total_blocks);
    dolly_surface_log_decimal(byte_count,bytes);
    snprintf(text,OPERATION_SUMMARY_SIZE,
             DOLLY_FORMAT(MAIN_SUMMARY_BASE,"%s - %s\nSource: \"%s\"\nDestination: \"%s\"\nSectors processed: %s of %s (%lu B/sector).\n%s: %s."),
             name,operation_outcome_text(result),source,target,
             completed,total,(unsigned long)sector,amount,byte_count);
    used=strlen(text);
    if(scan_result) {
        char first[21],last[21];
        dolly_surface_log_decimal(first,surface.first_lba);
        dolly_surface_log_decimal(last,surface.first_lba+surface.total-1u);
        snprintf(text+used,OPERATION_SUMMARY_SIZE-used,
                 DOLLY_FORMAT(MAIN_SUMMARY_SCAN,"\nRequested LBA range: %s to %s.\nRead errors: %lu. Retries: %lu."),first,last,
                 (unsigned long)operation.errors,(unsigned long)operation.retries);
    } else if(transfer_result) {
        if(t->job.resume_read) {
            char committed[21];
            dolly_surface_log_decimal(committed,t->job.resume_committed);
            snprintf(text+used,OPERATION_SUMMARY_SIZE-used,DOLLY_FORMAT(MAIN_COMMITTED,"\nPreviously committed bytes: %s."),committed);
            used=strlen(text);
        } else if(t->job.verify) {
            snprintf(text+used,OPERATION_SUMMARY_SIZE-used,DOLLY_FORMAT(MAIN_READBACK,"\nRead-back verified bytes: %s."),byte_count);
            used=strlen(text);
        }
        if(selected_operation==DOLLY_DEMO_COPY && copy_mode==1u) {
            char skipped[21];
            dolly_surface_log_decimal(skipped,(t->target.length-t->job.bytes)/sector);
            snprintf(text+used,OPERATION_SUMMARY_SIZE-used,DOLLY_FORMAT(MAIN_OMITTED,"\nFree sectors omitted by plan: %s."),skipped);
        } else if(t->job.source_check_bytes && !t->job.resume_read) {
            char checked[21];
            dolly_surface_log_decimal(checked,t->job.source_checked);
            snprintf(text+used,OPERATION_SUMMARY_SIZE-used,DOLLY_FORMAT(MAIN_CHECKED,"\n%s bytes validated: %s."),
                     t->hfs_projection?"HFS projection":t->whole_apple?"Apple disk":"IFF DOLY",checked);
        }
    }
    const unsigned long zeroed=image_result?(unsigned long)image.reader.errors:
        transfer_result?(unsigned long)t->reader.errors:0;
    const unsigned long read_retries=image_result?(unsigned long)image.reader.retries:
        transfer_result?(unsigned long)t->reader.retries:0;
    if(read_retries) {
        used=strlen(text);
        snprintf(text+used,OPERATION_SUMMARY_SIZE-used,
                 DOLLY_FORMAT(MAIN_IO_RETRIES,"\nRead retries: %lu."),read_retries);
    }
    if(zeroed) {
        used=strlen(text);
        snprintf(text+used,OPERATION_SUMMARY_SIZE-used,
                 DOLLY_FORMAT(MAIN_ZERO_FILLED,"\nUnreadable sectors replaced with zeros: %lu. See I/O log."),zeroed);
    }
    if((image_result || conversion_result) && (!strcmp(result,"Completed") ||
                    !strcmp(result,"Completed with read errors"))) {
        dolly_surface_log_decimal(byte_count,conversion_result?conversion.output_bytes:image.closed_bytes);
        used=strlen(text);
        snprintf(text+used,OPERATION_SUMMARY_SIZE-used,DOLLY_FORMAT(MAIN_OUTPUT_BYTES,"\nOutput file bytes: %s."),byte_count);
    }
    if(operation_timing.frequency) {
        char elapsed[32],active[32],rate[32];
        uint64_t work=dolly_operation_timing_work(&operation_timing,operation_timing.end);
        uint64_t payload=conversion_result || image_result || transfer_result?operation_payload_bytes():bytes;
        uint32_t frequency=operation_timing.frequency;
        format_duration(elapsed,dolly_operation_timing_elapsed(&operation_timing,operation_timing.end)/frequency);
        format_duration(active,work/frequency);
        used=strlen(text);
        snprintf(text+used,OPERATION_SUMMARY_SIZE-used,DOLLY_FORMAT(MAIN_ELAPSED,"\nElapsed: %s. Active: %s."),
                 elapsed,work && work<frequency?"<1 s":active);
        if(work && payload) {
            format_rate(rate,dolly_operation_timing_average(&operation_timing,operation_timing.end,payload));
            used=strlen(text);
            snprintf(text+used,OPERATION_SUMMARY_SIZE-used,DOLLY_FORMAT(MAIN_AVERAGE,"\nAverage payload rate: %s."),rate);
        }
    }
}

static MAIN_UI_SIZE void show_operation_review(const char *result,const char *detail,const char *cleanup) {
    char text[OPERATION_SUMMARY_SIZE];
    const char *title=DOLLY_TEXT(MAIN_SUMMARY);
    const char *row=!strcmp(result,"Failed")?DOLLY_TEXT(MAIN_RESULT_FAILED):
                    !strcmp(result,"Stopped")?DOLLY_TEXT(MAIN_RESULT_STOPPED):DOLLY_TEXT(MAIN_RESULT_BODY);
    format_operation_summary(text,result);
    if(!strcmp(result,"Completed") && (!detail || !*detail) && (!cleanup || !*cleanup))
        dolly_amiga_easy_request(main_view.window,title,text,"OK",NULL,NULL);
    else dolly_warnings_note(main_view.window,title,row,text,detail,DOLLY_TEXT(MAIN_CLEANUP),cleanup);
}

static void show_operation_summary(const char *result,const char *detail) {
    show_operation_review(result,detail,NULL);
}

static MAIN_UI_SIZE void ask_stop(void) {
    char reason[580];
    snprintf(reason,sizeof(reason),DOLLY_FORMAT(MAIN_SUMMARY_STOP,"%s\nSource: \"%s\"\nDestination: \"%s\""),
             conversion_result?"Convert disk image":scan_result?"Surface Scan":image_result?"Create Image":
             transfer && transfer->sfs_export_path[0]?"Prepare SFS working image":
             transfer && transfer->restoring?"Restore Image":"Copy",
             selected_source.path[0]?selected_source.path:main_view.source_label,
             scan_result?"-":transfer_result && transfer->sfs_export_path[0]?transfer->sfs_export_path:
                            selected_target.path[0]?selected_target.path:main_view.target_label);
    if(operation.state==DOLLY_OP_RUNNING) {
        set_transfer_activity(0);
        (void)dolly_operation_pause(&operation);
    }
    quit_blocked=0;
    refresh_main_selection();
    int stopped=dolly_amiga_easy_request(main_view.window,DOLLY_TEXT(MAIN_BUSY_TITLE),
                                         reason,DOLLY_TEXT(MAIN_ABORT),DOLLY_TEXT(RESUME),NULL)==1;
    if(stopped) {
        finish_operation_timing();
        if(conversion_result)dolly_amiga_convert_cancel(&conversion);
        else if(dolly_image_active(&image))dolly_image_cancel(&image);
        else if(transfer && transfer->opened)dolly_amiga_transfer_close(transfer);
        else dolly_surface_close(&surface);
        (void)dolly_operation_cancel(&operation);
    } else {
        (void)dolly_operation_resume(&operation);
        set_transfer_activity(!validating_restore() && !image.resume_buffer);
    }
    refresh_main_selection();
    if(stopped) {
        const char *detail=conversion_result?
            (conversion.failure?conversion.failure:"No output file was published."):
            image_result?image.failure:NULL;
        if(transfer_result && transfer->sfs_export_path[0])
            detail=transfer->failure?transfer->failure:"No working image was published.";
        else if(transfer_result)
            detail=transfer->may_have_written?DOLLY_TEXT(MAIN_PARTLY_OVERWRITTEN):
                                             "No destination sectors were written.";
        show_operation_summary("Stopped",detail);
    }
}

static MAIN_UI_SIZE void begin_checkpoint_resume(void) {
    DollyDlrpImageResume imaging;
    DollyDlrpTransferResume writing;
    struct Window *parent=main_view.window;
    int kind=dolly_operation_pointer_pick(parent,&imaging,&writing);
    uint64_t total;
    if(!kind)return;
    show_analysis_status(DOLLY_TEXT(MAIN_CHECKPOINT_PROGRESS));
    dolly_operation_timing_start(&operation_timing,operation_now(),timing_frequency);
    if(kind==DOLLY_RESUME_TRANSFER) {
        release_transfer_state();
        if(!allocate_transfer_state(parent) ||
           !dolly_amiga_transfer_resume(transfer,parent,&writing,show_analysis_status)) {
            release_transfer_state();
            refresh_main_selection();
            return;
        }
        selected_source=writing.source.endpoint;
        selected_target=writing.target.endpoint;
        selected_operation=writing.restoring?DOLLY_DEMO_RESTORE:DOLLY_DEMO_COPY;
        transfer_operation=selected_operation;
        format_endpoint(transfer_from,sizeof(transfer_from),&selected_source);
        format_endpoint(transfer_to,sizeof(transfer_to),&selected_target);
        copy_mode=0;
        total=transfer->job.bytes/transfer->target.sector_bytes;
    } else {
        dolly_amiga_log_view_close();
        if(!dolly_image_resume_open(&image,&imaging,parent)) {
            if(image.failure)
                dolly_warnings_blocked(parent,DOLLY_TEXT(MAIN_RESUME_BLOCKED),image.failure);
            refresh_main_selection();
            return;
        }
        release_transfer_state();
        selected_source=imaging.source;
        selected_target=imaging.target;
        selected_operation=DOLLY_DEMO_CREATE_IMAGE;
        shape_raw_only=image.shapeshifter;
        image_type=image.format_dly;
        compression_type=image.codec;
        total=dolly_image_total(&image);
    }
    quit_blocked=0;
    scan_result=0;
    transfer_result=kind==DOLLY_RESUME_TRANSFER;
    conversion_result=0;
    image_result=kind==DOLLY_RESUME_IMAGE;
    medium_modes[0]=dolly_endpoint_mode(&selected_source);
    medium_modes[1]=dolly_endpoint_mode(&selected_target);
    sheep_reset_markers();
    dolly_amiga_log_view_close();
    dolly_operation_init(&operation);
    (void)dolly_operation_start(&operation,total);
    if(transfer_result)
        (void)dolly_operation_progress(&operation,
             transfer->job.resume_committed/transfer->target.sector_bytes,0,0);
    set_transfer_activity(transfer_result && !validating_restore());
    if(rebuild_gadgets(&main_view,1))draw_full(&main_view,1);
    if(sheep_view.window) {
        draw_full(&sheep_view,0);
        update_numbers(&sheep_view);
    }
    refresh_main_selection();
}

static void show_diagnostic_progress(void *context,DollyDiagnosticViewState state,
                                   uint64_t current,uint64_t total,const char *status,int running,int refresh) {
    DollyDemoView *view=context;
    if(refresh) {
        draw_full(view,1);
        return;
    }
    const int changed=state!=diagnostic_view || running!=diagnostic_running;
    diagnostic_running=running;
    diagnostic_view=state;
    diagnostic_current=current;
    diagnostic_total=total;
    if(changed)update_main_actions();
    if(state==DOLLY_DIAGNOSTIC_VIEW_CLOSED) {
        refresh_main_selection();
        return;
    }
    if(status && strcmp(view->status_label,status))show_analysis_status(status);
    if(progress_units(100)!=view->displayed_percent)draw_main_progress(0);
}

static void close_main_endpoint_picker(void) {
    dolly_picker_close(endpoint_picker);
    free(endpoint_picker);
    endpoint_picker=NULL;
}

static MAIN_UI_SIZE void open_main_endpoint_picker(struct Window *parent,unsigned role,
                                      const DollyEndpoint *initial,unsigned mask) {
    if(endpoint_picker)return;
    endpoint_picker=calloc(1,sizeof(*endpoint_picker));
    if(!endpoint_picker) {
        dolly_amiga_easy_request(parent,"Dolly",DOLLY_TEXT(MAIN_PICKER_NO_MEM),
                                 "OK",NULL,NULL);
        return;
    }
    if(!dolly_picker_open(endpoint_picker,public_screen,role,initial,medium_modes[role],
                          mask & DOLLY_MODE_BIT(medium_modes[role])))
        close_main_endpoint_picker();
}

static void process_view(DollyDemoView *v,int main_window,int *quit) {
    struct IntuiMessage *msg;
    int relayout=0,redraw=0,hide=0,hover_changed=0;
    if(!v->window)return;
    while((msg=dolly_amiga_frame_message(v->window->UserPort))!=NULL) {
        ULONG cls=msg->Class;
        UWORD id=0;
        UWORD code=msg->Code;
        if(cls==IDCMP_GADGETUP && msg->IAddress)
            id=((struct Gadget *)msg->IAddress)->GadgetID;
        if(cls==IDCMP_SIZEVERIFY && !v->gadgets_detached &&
           v->gadgets) {
            /* Remove GadTools before Intuition starts interactive sizing,
             * preventing old-size gadgets from flashing in a smaller
             * frame. Reply to SIZEVERIFY immediately afterwards.
             */
            RemoveGList(v->window,v->gadgets,-1);
            v->gadgets_detached=1;
        }
        if(cls==IDCMP_NEWSIZE)relayout=1;
        if(cls==IDCMP_REFRESHWINDOW) {
            GT_BeginRefresh(v->window);
            GT_EndRefresh(v->window,TRUE);
            redraw=1;
        }
        GT_ReplyIMsg(msg);
        if(main_window) {
            if(cls==IDCMP_MOUSEMOVE || cls==IDCMP_ACTIVEWINDOW ||
               cls==IDCMP_INACTIVEWINDOW) {
                hover_changed=1;
                continue;
            }
            const int can_select=!relayout && !main_controls_busy() &&
                                 pending_endpoint_role==PICKER_PENDING_NONE;
            if(cls==IDCMP_CLOSEWINDOW) {
                if(operation_active()) {
                    quit_blocked=1;
                    refresh_main_selection();
                } else *quit=1;
            }
            else if(id==MAIN_SOURCE_ID && can_select && source_mode_mask()) {
                if(medium_modes[0]==DOLLY_MODE_FILE && AslBase) {
                    if(dolly_amiga_pick_file(v->window,&pending_endpoint,0))
                        pending_endpoint_role=PICKER_PENDING_SOURCE;
                } else open_main_endpoint_picker(v->window,0,&selected_source,source_mode_mask());
                update_main_actions();
            } else if(id==MAIN_TARGET_ID && can_select && destination_button_available()) {
                if(converting_files()) {
                    if(dolly_amiga_pick_file(v->window,&selected_target,1)) {
                        conversion_result=0;
                        selected_target.image_format=convert_target_format();
                        refresh_main_selection();
                    }
                } else if(selected_operation==DOLLY_DEMO_CREATE_IMAGE) {
                    if(dolly_amiga_pick_file(v->window,&selected_target,1)) {
                        selected_target.image_format=selected_image_format();
                        refresh_main_selection();
                    }
                } else open_main_endpoint_picker(v->window,1,&selected_target,destination_mode_mask());
                update_main_actions();
            } else if(cls==IDCMP_GADGETUP && can_select &&
                      (id==MAIN_OPERATION_ID || id==MAIN_SOURCE_MODE_ID ||
                       id==MAIN_TARGET_MODE_ID)) {
                if(id==MAIN_OPERATION_ID && code<=DOLLY_DEMO_DISK_VET) {
                    selected_operation=code;
                    if(selected_operation==DOLLY_DEMO_SCAN || selected_operation==DOLLY_DEMO_INVENTORY)
                        diagnostics_unavailable=dolly_amiga_operation_status(DOLLY_OPERATION_DIAGNOSTICS);
                    if(selected_operation==DOLLY_DEMO_DISK_VET) {
                        vet_mode=VET_AUDIT_MODE;
                        refresh_vet_plugins();
                        medium_modes[0]=DOLLY_MODE_FILE;
                    }
                    release_transfer_state();
                    conversion_result=0;
                    refresh_convert_source();
                    shape_raw_only=selected_operation==DOLLY_DEMO_CREATE_IMAGE &&
                                   dolly_image_source_requires_raw(&selected_source,v->window);
                    if(selected_operation==DOLLY_DEMO_CREATE_IMAGE)
                        selected_target.image_format=selected_image_format();
                    if(selected_source.kind!=DOLLY_ENDPOINT_NONE &&
                       dolly_mode_allowed(source_mode_mask(),dolly_endpoint_mode(&selected_source)))
                        medium_modes[0]=dolly_endpoint_mode(&selected_source);
                    if(selected_target.kind!=DOLLY_ENDPOINT_NONE &&
                       dolly_mode_allowed(destination_mode_mask(),dolly_endpoint_mode(&selected_target)))
                        medium_modes[1]=dolly_endpoint_mode(&selected_target);
                    relayout=1;
                } else if(id!=MAIN_OPERATION_ID) {
                    unsigned role=id==MAIN_SOURCE_MODE_ID?0u:1u;
                    if(code<v->mode_count[role] && medium_modes[role]!=v->mode_ids[role][code]) {
                        medium_modes[role]=v->mode_ids[role][code];
                        conversion_result=0;
                        if(!role) {
                            dolly_endpoint_clear(&selected_source);
                            dolly_endpoint_clear(&selected_target);
                            shape_raw_only=0;
                        } else dolly_endpoint_clear(&selected_target);
                        relayout=1;
                    }
                }
            } else if(can_select &&
                      selected_operation==DOLLY_DEMO_CREATE_IMAGE && !shape_raw_only &&
                      ((id==MAIN_IMAGE_FORMAT_ID && code<2u) ||
                       (id==MAIN_COMPRESSION_ID && image_type && code<3u))) {
                if(id==MAIN_IMAGE_FORMAT_ID)image_type=code;
                else compression_type=code;
                selected_target.image_format=selected_image_format();
                refresh_main_selection();
            } else if(id==MAIN_VET_MODE_ID && code<VET_MODE_COUNT && can_select &&
                      primary_operation()==DOLLY_DEMO_DISK_VET) {
                vet_mode=code;
                if(vet_mode==VET_AUDIT_MODE || vet_mode==VET_VALIDATE_MODE || vet_mode==VET_UNFORMAT_MODE)
                    refresh_vet_plugins();
                if(vet_mode==VET_HISTORY_MODE) {
                    undelete_unavailable=dolly_amiga_operation_status(DOLLY_OPERATION_UNDELETE);
                    if(!undelete_unavailable)
                        undelete_unavailable=dolly_amiga_operation_status(DOLLY_OPERATION_OFS_FFS_VET);
                }
                selected_operation=code==VET_RDB_MODE?DOLLY_DEMO_RDB_RECOVERY:DOLLY_DEMO_DISK_VET;
                if(vet_mode==VET_RDB_MODE)
                    rdb_unavailable=dolly_amiga_operation_status(DOLLY_OPERATION_RDB_RECOVERY);
                /* Each diagnostic action has its own source modes. */
                relayout=1;
            } else if(id==MAIN_COPY_MODE_ID && code<3u && can_select &&
                      selected_operation==DOLLY_DEMO_COPY && !converting_files()) {
                copy_mode=code;
                conversion_result=0;
                if(!dolly_mode_allowed(source_mode_mask(),dolly_endpoint_mode(&selected_source))) {
                    dolly_endpoint_clear(&selected_source);
                    source_file_status[0]=0;
                }
                if(!dolly_mode_allowed(destination_mode_mask(),dolly_endpoint_mode(&selected_target)))
                    dolly_endpoint_clear(&selected_target);
                release_transfer_state();
                relayout=1;
            } else if(id==MAIN_START_ID && operation_active())toggle_pause();
            else if(id==MAIN_START_ID && can_select &&
                      can_start_operation()) {
                quit_blocked=0;
                if(selected_operation==DOLLY_DEMO_INVENTORY) {
                    const unsigned notices=plugin_notice_count;
                    if(!dolly_inventory_view_open(v->window,
                                                   public_screen,&selected_source) &&
                       notices==plugin_notice_count)
                        dolly_amiga_easy_request(v->window,"Dolly",DOLLY_TEXT(MAIN_CANT_INFO),"OK",NULL,NULL);
                } else if(selected_operation==DOLLY_DEMO_DISK_VET) {
                    const int opened=vet_mode==VET_HISTORY_MODE?
                        dolly_amiga_disk_vet_history(v->window,selected_source.path,MAIN_DETAILS_ID,MAIN_STOP_ID,
                                                   show_diagnostic_progress,v):
                        vet_mode==VET_UNFORMAT_MODE?
                        dolly_amiga_disk_vet_unformat(v->window,&selected_source,MAIN_DETAILS_ID,MAIN_STOP_ID,
                                                     show_diagnostic_progress,v):
                        vet_mode==VET_VALIDATE_MODE?
                        dolly_amiga_disk_vet_validate(v->window,&selected_source,MAIN_DETAILS_ID,MAIN_STOP_ID,
                                                     show_diagnostic_progress,v):
                        dolly_amiga_disk_vet(v->window,&selected_source,MAIN_DETAILS_ID,MAIN_STOP_ID,
                                           show_diagnostic_progress,v);
                    if(!opened)
                        dolly_amiga_easy_request(v->window,"Dolly",DOLLY_TEXT(MAIN_CANT_VET),"OK",NULL,NULL);
                    redraw=1;
                } else if(selected_operation==DOLLY_DEMO_RDB_RECOVERY) {
                    if(!dolly_amiga_rdb_recovery(v->window,selected_source.path,
                                                selected_source.kind==DOLLY_ENDPOINT_UNIT,MAIN_DETAILS_ID,MAIN_STOP_ID,
                                                show_diagnostic_progress,v))
                        dolly_amiga_easy_request(v->window,"Dolly",DOLLY_TEXT(MAIN_CANT_RDB),"OK",NULL,NULL);
                    redraw=1;
                } else {
                    uint64_t total=0;
                    release_transfer_state();
                    scan_result=(unsigned char)(selected_operation==DOLLY_DEMO_SCAN);
                    image_result=(unsigned char)(selected_operation==DOLLY_DEMO_CREATE_IMAGE);
                    conversion_result=converting_files();
                    if((selected_operation==DOLLY_DEMO_COPY && !conversion_result) ||
                       selected_operation==DOLLY_DEMO_RESTORE)
                        transfer_result=allocate_transfer_state(v->window);
                    sheep_reset_markers();
                    dolly_amiga_log_view_close();
                    dolly_operation_init(&operation);
                    dolly_operation_timing_start(&operation_timing,operation_now(),timing_frequency);
                    if(scan_result) {
                        DollyWarnings warnings={0};
                        if(dolly_surface_scan_open(&surface,&selected_source,main_view.window,&warnings)) {
                            if(dolly_amiga_guard_read(&surface.mount_guard,main_view.window,
                                   &surface.device,surface.first_lba*surface.sector_bytes,
                                   surface.total*surface.sector_bytes,0) &&
                               dolly_warnings_review(main_view.window,&warnings) &&
                               dolly_amiga_read_guard_check(surface.mount_guard))
                                total=surface.total;
                            else {
                                surface.failure="Scan cancelled or source filesystem changed.";
                                dolly_surface_close(&surface);
                            }
                        }
                        dolly_warnings_clear(&warnings);
                    } else if(image_result) {
                        total=dolly_image_open(&image,&selected_source,&selected_target,main_view.window)?
                              dolly_image_total(&image):0;
                        if(image.shapeshifter && !shape_raw_only) {
                            shape_raw_only=1;
                            selected_target.image_format=DOLLY_IMAGE_RAW;
                            relayout=1;
                        }
                    } else if(conversion_result) {
                        if(dolly_amiga_convert_open(&conversion,&selected_source,&selected_target,v->window))
                            total=conversion.total;
                        else if(conversion.failure)
                            dolly_amiga_easy_request(v->window,DOLLY_TEXT(MAIN_CONVERT_BLOCKED),
                                                     conversion.failure,"OK",NULL,NULL);
                    } else if(transfer_result) {
                        dolly_inventory_view_close();
                        transfer_operation=selected_operation;
                        format_endpoint(transfer_from,sizeof(transfer_from),&selected_source);
                        format_endpoint(transfer_to,sizeof(transfer_to),&selected_target);
                        unsigned mode=selected_operation==DOLLY_DEMO_COPY ? copy_mode : 0u;
                        if(mode)show_analysis_status(DOLLY_TEXT(MAIN_CHECK_ENDPOINTS));
                        if(dolly_amiga_transfer_open(transfer,main_view.window,&selected_source,
                              &selected_target,selected_operation==DOLLY_DEMO_RESTORE,mode,
                              mode?show_bitmap_progress:NULL,show_analysis_status)) {
                            total=transfer->job.bytes/transfer->target.sector_bytes;
                            if(transfer->sfs_export_path[0])
                                text_copy(transfer_to,sizeof(transfer_to),transfer->sfs_export_path);
                        } else if(transfer->switch_to_smart_copy) {
                            copy_mode=1u;
                            relayout=1;
                        } else if(transfer->destination_reselect) {
                            selected_target=(DollyEndpoint){0};
                        }
                        if(mode) {
                            bitmap_progress=-1;
                            draw_main_progress(0);
                        }
                    }
                    if(total) {
                        (void)dolly_operation_start(&operation,total);
                        if(image_result)image.transfer_activity=set_transfer_activity;
                        set_transfer_activity(!validating_restore());
                    }
                    if(sheep_view.window) {
                        draw_full(&sheep_view,0);
                        update_numbers(&sheep_view);
                    }
                    refresh_main_selection();
                }
            } else if(id==MAIN_STOP_ID && operation_active()) {
                ask_stop();
            } else if(id==MAIN_DETAILS_ID && operation_active() &&
                      !show_sheep())
                dolly_amiga_easy_request(v->window,"Dolly",DOLLY_TEXT(MAIN_CANT_COUNTER),"OK",NULL,NULL);
        } else if(cls==IDCMP_CLOSEWINDOW || id==SHEEP_HIDE_ID)hide=1;
        if(main_window && (id==MAIN_SETTINGS_ID ||
           (cls==IDCMP_MENUPICK && code==IO_SETTINGS_ITEM)) &&
           io_settings_available())
            dolly_amiga_io_settings(public_screen,&selected_source);
        if(main_window && cls==IDCMP_MENUPICK && code==RESUME_IMAGE_ITEM &&
           io_settings_available() && AslBase)
            begin_checkpoint_resume();
        if(main_window && cls==IDCMP_MENUPICK && code==ABOUT_ITEM && about_available() &&
           !dolly_amiga_about(v->window))
            dolly_amiga_easy_request(v->window,"Dolly",DOLLY_TEXT(MAIN_CANT_ABOUT),"OK",NULL,NULL);
        if(!main_window && id==SHEEP_PAUSE_ID && operation_active())toggle_pause();
        if(!main_window && id==SHEEP_LOG_ID && log_available() &&
           !dolly_amiga_log_view_open(public_screen,operation_log(),log_outcome()))
            dolly_amiga_easy_request(v->window,"Dolly",DOLLY_TEXT(MAIN_CANT_LOG),"OK",NULL,NULL);
        if(hide)break;
    }
    if(hide) {
        hide_sheep();
        return;
    }
    if(*quit)return;
    if(relayout) {
        if(!rebuild_gadgets(v,main_window)) {
            /* Reattach the previous list if the layout could not be
             * reconstructed. It is no longer safe to leave a detached
             * GadTools list orphaned in an otherwise usable window.
             */
            if(v->gadgets && v->gadgets_detached) {
                AddGList(v->window,v->gadgets,(ULONG)-1,-1,NULL);
                v->gadgets_detached=0;
                RefreshGList(v->gadgets,v->window,NULL,-1);
                GT_RefreshWindow(v->window,NULL);
            }
            return;
        }
        redraw=1;
    }
    if(redraw && !v->gadgets_detached)draw_full(v,main_window);
    if(relayout && main_window)update_main_actions();
    if(hover_changed && main_window)render_main_status(1);
}
static MAIN_UI_SIZE int open_main_window(void) {
    ULONG top=(ULONG)public_screen->BarHeight+1ul;
    struct RastPort measure=public_screen->RastPort;
    struct TextFont *font=dolly_amiga_font(0);
    DemoLayout layout={0};
    /* Ask Intuition to add actual title and sizing borders to the client height. */
    ULONG height=(ULONG)(place_main_rows(&layout,font)+DEMO_WINDOW_PAD_Y+
                         dolly_amiga_group_window_gap_y(screen_info));
    ULONG width;
    uint32_t group[3],widest;
    SetFont(&measure,font);
    main_group_widths(&measure,group);
    widest=group[0]>group[1]?group[0]:group[1];
    if(group[2]>widest)widest=group[2];
    /* Prefer equal columns when the screen fits them. */
    width=3u*widest+2u*MAIN_GROUP_GAP+32u;
    if(width<600u)width=600u;
    if(width>(ULONG)public_screen->Width-12u)width=(ULONG)public_screen->Width-12u;
    const LONG border_height=public_screen->WBorTop+public_screen->WBorBottom+
        (public_screen->Font?public_screen->Font->ta_YSize:8)+1;
    const LONG min_width=group[0]+group[1]+group[2]+2*MAIN_GROUP_GAP+
        public_screen->WBorLeft+public_screen->WBorRight+
        2*dolly_amiga_group_window_gap_x(screen_info);
    if(!dolly_amiga_window_fits(&main_window_fit,min_width,height+border_height,
        public_screen->Width-12,(LONG)public_screen->Height-top))return 0;
    if(!open_view(&main_view,1,DOLLY_WINDOW_TITLE,12,top,width,height))return 0;
    settings_menu=CreateMenus(settings_items,TAG_DONE);
    if(settings_menu &&
       (!LayoutMenus(settings_menu,main_view.visual,TAG_DONE) ||
        !SetMenuStrip(main_view.window,settings_menu))) {
        FreeMenus(settings_menu);
        settings_menu=NULL;
    }
    draw_full(&main_view,1);
    refresh_main_selection();
    return 1;
}
static void close_main_window(void) {
    if(settings_menu) {
        ClearMenuStrip(main_view.window);
        FreeMenus(settings_menu);
        settings_menu=NULL;
    }
    destroy_view(&main_view);
}
static MAIN_UI_SIZE int open_main_with_fallback(void) {
    if(open_main_window())return 1;
    close_main_window();
    if(!main_window_fit.reason) {
        dolly_amiga_window_error(NULL,DOLLY_WINDOW_TITLE,&main_window_fit,0);
        return 0;
    }
    const int tried=dolly_amiga_fonts_use_topaz();
    if(!(tried && open_main_window())) {
        close_main_window();
        /* The last-resort English launch must not replace the language
         * or measured geometry of the failure the user is about to see. */
        const DollyWindowFit selected_fit=main_window_fit;
        if(selected_fit.reason && dolly_amiga_locale_use_english()) {
            localize_main_controls();
            if(open_main_window())return 1;
            close_main_window();
            dolly_amiga_locale_use_catalog();
            localize_main_controls();
            main_window_fit=selected_fit;
        }
        dolly_amiga_window_error(NULL,DOLLY_WINDOW_TITLE,&main_window_fit,tried);
        return 0;
    }
    dolly_amiga_easy_request(main_view.window,DOLLY_TEXT(MAIN_FONT_TITLE),
        DOLLY_TEXT(MAIN_FONT_FALLBACK),"OK",NULL,NULL);
    return 1;
}
static ULONG window_signal(const struct Window *window) {
    return window && window->UserPort ? 1UL<<window->UserPort->mp_SigBit : 0;
}

static __attribute__((noinline)) int run_dolly(int argc,char **argv) {
    int quit=0,rc=10;
    const char *prefs_error;
    dolly_operation_init(&operation);
    IntuitionBase=(struct IntuitionBase *)OpenLibrary("intuition.library",36);
    if(!IntuitionBase)return 10;
    GfxBase=(struct GfxBase *)OpenLibrary("graphics.library",36);
    GadToolsBase=OpenLibrary("gadtools.library",36);
    AslBase=OpenLibrary("asl.library",36); /* Optional file selector. */
    /* libnix startup already owns DOSBase; no extra OpenLibrary. */
    if(!GfxBase || !GadToolsBase)goto cleanup;
    public_screen=LockPubScreen(NULL);
    if(!public_screen)goto cleanup;
    screen_info=GetScreenDrawInfo(public_screen);
    if(!screen_info)goto cleanup;
    dolly_amiga_locale_open();
    localize_main_controls();
    prefs_error=dolly_amiga_prefs_load(argc,argv);
    undelete_unavailable=dolly_amiga_operation_status(DOLLY_OPERATION_UNDELETE);
    if(!undelete_unavailable)
        undelete_unavailable=dolly_amiga_operation_status(DOLLY_OPERATION_OFS_FFS_VET);
    diagnostics_unavailable=dolly_amiga_operation_status(DOLLY_OPERATION_DIAGNOSTICS);
    rdb_unavailable=dolly_amiga_operation_status(DOLLY_OPERATION_RDB_RECOVERY);
    if(!dolly_amiga_fonts_init(public_screen) || !open_main_with_fallback())
        goto cleanup;
    dolly_amiga_plugin_init();
    refresh_vet_plugins();
    dolly_amiga_operation_notifier(show_plugin_notice);
    open_operation_clock();
    if(prefs_error)dolly_amiga_easy_request(main_view.window,DOLLY_TEXT(MAIN_PREF_TITLE),prefs_error,
                                          "OK",NULL,NULL);
    /* Sheep Counter intentionally remains closed until explicitly shown. */
    while(!quit) {
        if(operation.state==DOLLY_OP_RUNNING)WaitTOF();
        else dolly_amiga_frame_wait(window_signal(main_view.window) | window_signal(sheep_view.window) |
                  window_signal(endpoint_picker?endpoint_picker->window:NULL) |
                  dolly_inventory_view_signal() | dolly_amiga_log_view_signal());
        process_view(&main_view,1,&quit);
        if(endpoint_picker) {
            dolly_picker_pump(endpoint_picker);
            if(!endpoint_picker->window) {
                if(endpoint_picker->changed) {
                    pending_endpoint=endpoint_picker->result;
                    pending_endpoint_role=endpoint_picker->role?PICKER_PENDING_DESTINATION:
                                                               PICKER_PENDING_SOURCE;
                }
                close_main_endpoint_picker();
                update_main_actions();
            }
        }
        if(pending_endpoint_role==PICKER_PENDING_SOURCE) {
            release_transfer_state();
            conversion_result=0;
            selected_source=pending_endpoint;
            refresh_convert_source();
            if(selected_operation==DOLLY_DEMO_CREATE_IMAGE) {
                shape_raw_only=dolly_image_source_requires_raw(&selected_source,main_view.window);
                selected_target.image_format=selected_image_format();
            }
            source_file_status[0]=0;
            if(selected_source.kind==DOLLY_ENDPOINT_FILE)
                dolly_amiga_describe_file(&selected_source,source_file_status,sizeof(source_file_status));
            medium_modes[0]=dolly_endpoint_mode(&selected_source);
            pending_endpoint_role=PICKER_PENDING_NONE;
            if(!dolly_mode_allowed(destination_mode_mask(),
                                   dolly_endpoint_mode(&selected_target)))
                dolly_endpoint_clear(&selected_target);
            if(rebuild_gadgets(&main_view,1))draw_full(&main_view,1);
            refresh_main_selection();
        } else if(pending_endpoint_role==PICKER_PENDING_DESTINATION) {
            release_transfer_state();
            selected_target=pending_endpoint;
            medium_modes[1]=dolly_endpoint_mode(&selected_target);
            pending_endpoint_role=PICKER_PENDING_NONE;
            if(rebuild_gadgets(&main_view,1))draw_full(&main_view,1);
            refresh_main_selection();
        }
        if(sheep_view.window)process_view(&sheep_view,0,&quit);
        dolly_inventory_view_pump();
        dolly_amiga_log_view_pump();
        if(!quit && conversion.internal && operation.state==DOLLY_OP_RUNNING) {
            unsigned old=sheep_progress();
            int state=dolly_amiga_convert_step(&conversion);
            (void)dolly_operation_progress(&operation,conversion.processed,0,0);
            if(state<=0) {
                finish_operation_timing();
                (void)dolly_operation_finish(&operation,state==0);
                refresh_main_selection();
            }
            progress_view_update(old,0);
            if(state<0)show_operation_review("Failed",conversion.failure,conversion.cleanup_failure);
            else if(state==0)show_operation_summary("Completed",NULL);
        } else if(!quit && transfer && transfer->opened && operation.state==DOLLY_OP_RUNNING) {
            unsigned old=sheep_progress();
            int finished,was_validating=validating_restore();
            uint64_t fault_at,fault_total;
            progress_counts(&fault_at,&fault_total);
            unsigned old_check=transfer_check_percent();
            dolly_amiga_transfer_step(transfer);
            if(old_check!=transfer_check_percent())refresh_main_selection();
            finished=transfer->job.state!=DOLLY_RESTORE_TRANSFERRING;
            if(finished)finish_operation_timing();
            else if(was_validating && !validating_restore())set_transfer_activity(1);
            if(transfer->failure && fault_at<fault_total) {
                transfer_fault_at=fault_at;
                transfer_fault_total=fault_total;
                sheep_mark_cells(fault_total,fault_at,1,'X');
            }
            (void)dolly_operation_progress(&operation,
                   transfer->job.processed/transfer->target.sector_bytes,
                   transfer->reader.errors+(transfer->failure && transfer->reader.errors!=UINT32_MAX?1u:0u),transfer->reader.retries);
            if(finished) {
                if(transfer->sfs_export_path[0]) {
                    dolly_amiga_transfer_close(transfer);
                    if(transfer->failure)show_operation_summary("Failed",transfer->failure);
                    else show_operation_summary("Completed","Mount only the saved copy to empty its recycle bin. "
                        "Take the copy offline before selecting it for the resize.");
                } else if(transfer->failure &&
                   transfer->job.source_checked<transfer->job.source_check_bytes) {
                    show_operation_summary("Failed",transfer->failure);
                } else if(transfer->failure) {
                    char lba[21],reason[246];
                    uint64_t first=(transfer->target.start+transfer->job.batch_offset)/
                                   transfer->target.sector_bytes;
                    dolly_surface_log_decimal(lba,first);
                    snprintf(reason,sizeof(reason),"%s\nDestination batch starts at LBA %s.\n%s",
                             transfer->failure,lba,transfer->may_have_written?
                             DOLLY_TEXT(MAIN_PARTLY_OVERWRITTEN):DOLLY_TEXT(MAIN_NO_SECTORS));
                    char summary[OPERATION_SUMMARY_SIZE];
                    format_operation_summary(summary,"Failed");
                    if(!dolly_operation_pointer_offer_transfer(main_view.window,&selected_source,
                                      &selected_target,transfer,summary,reason))
                        show_operation_summary("Failed",reason);
                }
                if(!transfer->failure && !transfer->sfs_export_path[0]) {
                    progress_view_update(old,0);
                    if(transfer->reader.errors)
                        show_operation_summary("Completed with read errors",DOLLY_TEXT(MAIN_SALVAGE_INCOMPLETE));
                    else if(transfer->shapeshifter_320 || transfer->image.apple_template || transfer->hfs_projection || transfer->whole_apple)
                        show_operation_summary("Completed",NULL);
                    else {
                        char summary[OPERATION_SUMMARY_SIZE];
                        format_operation_summary(summary,"Completed");
                        show_analysis_status(DOLLY_TEXT(MAIN_CHECK_NAMES));
                        dolly_amiga_transfer_review_names(transfer,&selected_target,summary,show_analysis_status);
                    }
                    if(transfer->opened)
                        show_analysis_status(DOLLY_TEXT(MAIN_RELEASE_SOURCE));
                }
                dolly_amiga_transfer_close(transfer);
                (void)dolly_operation_finish(&operation,transfer->failure==NULL);
                refresh_main_selection();
                if(transfer->reader.errors)(void)dolly_amiga_log_view_open(public_screen,operation_log(),log_outcome());
            }
            if(sheep_view.window && was_validating!=validating_restore()) {
                draw_full(&sheep_view,0);
                update_numbers(&sheep_view);
            }
            progress_view_update(old,transfer->failure!=NULL);
        } else if(!quit && dolly_image_active(&image) && operation.state==DOLLY_OP_RUNNING) {
            unsigned old=sheep_progress();
            dolly_image_step(&image);
            if(!image.failure && image.resume_buffer && image.resume_checked==image.resume_until) {
                progress_view_update(old,0);
                if(!dolly_image_resume_confirm(&image,&selected_target)) {
                    finish_operation_timing();
                    dolly_image_cancel(&image);
                    if(!image.failure) {
                        (void)dolly_operation_cancel(&operation);
                        refresh_main_selection();
                        progress_view_update(old,0);
                        show_operation_summary("Stopped",DOLLY_TEXT(MAIN_CHECKPOINT_SAVED));
                        continue;
                    }
                } else {
                    set_transfer_activity(1);
                    refresh_main_selection();
                }
            }
            if(image.failure || !dolly_image_active(&image))finish_operation_timing();
            if(image.reader.processed<operation.completed_blocks) {
                (void)dolly_operation_rewind(&operation,image.reader.processed);
                operation.errors=image.reader.errors;
            }
            (void)dolly_operation_progress(&operation,image.reader.processed,image.reader.errors,image.reader.retries);
            int reviewed=0;
            if(image.failure && dolly_image_active(&image)) {
                const char *detail=image.failure;
                if(image.file) {
                    char summary[OPERATION_SUMMARY_SIZE];
                    format_operation_summary(summary,"Failed");
                    reviewed=dolly_operation_pointer_offer(main_view.window,&selected_source,
                                                        &selected_target,&image,summary,detail);
                }
                dolly_image_cancel(&image);
                if(image.failure!=detail)reviewed=0;
            }
            if(!dolly_image_active(&image)) {
                (void)dolly_operation_finish(&operation,image.failure==NULL);
                refresh_main_selection();
            }
            progress_view_update(old,0);
            if(!dolly_image_active(&image) && !reviewed)
                show_operation_summary(image.failure?"Failed":
                    image.reader.errors?"Completed with read errors":"Completed",
                    image.failure?image.failure:image.reader.errors?DOLLY_TEXT(MAIN_SALVAGE_INCOMPLETE):NULL);
            if(!dolly_image_active(&image) && image.reader.errors)
                (void)dolly_amiga_log_view_open(public_screen,operation_log(),log_outcome());
        } else if(!quit && surface.source && operation.state==DOLLY_OP_RUNNING) {
            unsigned old=sheep_progress();
            uint32_t errors=surface.errors;
            unsigned retries=surface.retries;
            uint64_t first=surface.processed;
            int cell_changed=0;
            dolly_surface_step(&surface);
            if(surface.errors!=errors) {
                sheep_mark_cells(surface.total,first,surface.processed-first,'X');
                cell_changed=1;
            } else if(surface.retries!=retries) {
                sheep_mark_cells(surface.total,first,1,'R');
                cell_changed=1;
            }
            (void)dolly_operation_progress(&operation,surface.processed,
                                           surface.errors,surface.retries);
            int finished=surface.failure || surface.processed==surface.total;
            if(finished) {
                finish_operation_timing();
                (void)dolly_operation_finish(&operation,surface.failure==NULL);
                dolly_surface_close(&surface);
                refresh_main_selection();
            }
            progress_view_update(old,cell_changed);
            if(finished)
                show_operation_summary(surface.failure?"Failed":
                                       surface.errors?"Completed with read errors":"Completed",surface.failure);
        }
        if(!quit && dolly_amiga_fonts_changed()) {
            int counter_open=sheep_view.window!=NULL;
            const int log_open=dolly_amiga_log_view_signal()!=0;
            if(log_open)dolly_amiga_log_view_close();
            hide_sheep();
            close_main_window();
            dolly_amiga_fonts_apply();
            if(!open_main_with_fallback())goto cleanup;
            if(counter_open)show_sheep();
            if(log_open)dolly_amiga_log_view_open(public_screen,operation_log(),log_outcome());
            if(endpoint_picker) {
                dolly_picker_refresh_font(endpoint_picker);
                if(!endpoint_picker->window) {
                    close_main_endpoint_picker();
                    update_main_actions();
                }
            }
            dolly_inventory_view_refresh_font();
            dolly_amiga_fonts_release_previous();
        }
        if(!quit)sync_action_labels();
    }
    rc=0;
cleanup:
    close_operation_clock();
    release_transfer_state();
    dolly_amiga_log_view_close();
    dolly_image_cancel(&image);
    dolly_surface_log_clear(&image.reader.log);
    dolly_amiga_convert_cancel(&conversion);
    dolly_surface_close(&surface);
    dolly_surface_log_clear(&surface.log);
    dolly_inventory_view_close();
    dolly_amiga_plugin_dispose();
    close_main_endpoint_picker();
    hide_sheep();
    dolly_amiga_io_settings_clear();
    close_main_window();
    dolly_amiga_locale_close();
    dolly_amiga_frame_dispose();
    dolly_amiga_fonts_close();
    if(screen_info && public_screen)
        FreeScreenDrawInfo(public_screen,screen_info);
    dolly_amiga_progress_release();
    if(public_screen)UnlockPubScreen(NULL,public_screen);
    if(AslBase)CloseLibrary(AslBase);
    if(GadToolsBase)CloseLibrary(GadToolsBase);
    if(GfxBase)CloseLibrary((struct Library *)GfxBase);
    if(IntuitionBase)CloseLibrary((struct Library *)IntuitionBase);
    return rc;
}

/* Keep this frame on the caller's stack while Dolly runs on the new one.
 * Pop the run_dolly arguments before handing that stack back to Exec. */
static __attribute__((noinline,noclone,optimize("no-omit-frame-pointer","no-defer-pop")))
int run_on_stack(struct StackSwapStruct *stack,int argc,char **argv) {
    StackSwap(stack);
    int rc=run_dolly(argc,argv);
    StackSwap(stack);
    return rc;
}

int main(int argc,char **argv) {
    const ULONG stack_bytes=32768;
    const struct Task *task=FindTask(NULL);
    const uintptr_t lower=(uintptr_t)task->tc_SPLower;
    const uintptr_t upper=(uintptr_t)task->tc_SPUpper;
    (void)dolly_version_text();
    if(upper>lower && upper-lower>=stack_bytes)return run_dolly(argc,argv);

    UBYTE *memory=AllocMem(stack_bytes,MEMF_PUBLIC);
    if(!memory)return 10;
    struct StackSwapStruct stack={memory,(ULONG)(memory+stack_bytes),memory+stack_bytes};
    int rc=run_on_stack(&stack,argc,argv);
    FreeMem(memory,stack_bytes);
    return rc;
}
