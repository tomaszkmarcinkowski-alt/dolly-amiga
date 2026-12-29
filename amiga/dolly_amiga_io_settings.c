#include "dolly_amiga_locale.h"
#include "dolly_amiga_frame.h"
#include "dolly_amiga_fonts.h"
#include "dolly_amiga_group_frame.h"
#include "dolly_amiga_io_settings.h"
#include "dolly_amiga_device_query.h"
#include <exec/types.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <libraries/gadtools.h>
#include <proto/exec.h>
#include <proto/gadtools.h>
#include <proto/graphics.h>
#include <graphics/text.h>
#include <proto/intuition.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

typedef struct Override {
    struct Override *next;
    DollyPhysicalEntry device;
    DollyIoHints hints;
} Override;
static Override *overrides;

static Override *find(const DollyPhysicalEntry *device) {
    Override *entry;
    for(entry=overrides;entry;entry=entry->next)
        if(entry->device.unit==device->unit &&
           strcasecmp(entry->device.driver,device->driver)==0)return entry;
    return NULL;
}
DollyIoHints dolly_amiga_io_override(const DollyPhysicalEntry *device) {
    Override *entry=find(device);
    DollyIoHints empty={0};
    return entry?entry->hints:empty;
}
static int legacy_override,verify_writes,suppress_same_unit_warning;
static int allow_outside_range,mount_destination_default;
static int center_intuition_requesters=1;
int dolly_amiga_center_intuition_requesters(void) { return center_intuition_requesters; }
void dolly_amiga_set_center_intuition_requesters(int enabled) {
    center_intuition_requesters=enabled!=0;
}
int dolly_amiga_mount_destination_default(void) { return mount_destination_default; }
void dolly_amiga_set_mount_destination_default(int enabled) { mount_destination_default=enabled!=0; }
int dolly_amiga_allow_outside_range(void) { return allow_outside_range; }
void dolly_amiga_set_allow_outside_range(int enabled) { allow_outside_range=enabled; }
int dolly_amiga_suppress_same_unit_warning(void) { return suppress_same_unit_warning; }
void dolly_amiga_set_suppress_same_unit_warning(int enabled) {
    suppress_same_unit_warning=enabled;
}
int dolly_amiga_verify_writes(void) { return verify_writes; }
void dolly_amiga_set_verify_writes(int enabled) { verify_writes=enabled; }
int dolly_amiga_legacy_override(void) { return legacy_override; }
void dolly_amiga_set_legacy_override(int enabled) { legacy_override=enabled; }

int dolly_amiga_io_store(const DollyPhysicalEntry *device,DollyIoHints hints) {
    Override **link=&overrides;
    Override *entry;
    unsigned count=0;
    while((entry=*link)!=NULL) {
        if(entry->device.unit==device->unit &&
           strcasecmp(entry->device.driver,device->driver)==0)break;
        ++count;
        link=&entry->next;
    }
    if(!hints.present) {
        if(entry) {
            *link=entry->next;
            free(entry);
        }
    } else {
        if(!entry) {
            if(count==DOLLY_PREFS_MAX)return 0;
            entry=malloc(sizeof(*entry));
            if(!entry)return 0;
            entry->device=*device;
            entry->next=NULL;
            *link=entry;
        }
        entry->hints=hints;
    }
    return 1;
}
int dolly_amiga_io_entry(unsigned index,DollyPhysicalEntry *device,DollyIoHints *hints) {
    Override *entry;
    for(entry=overrides;entry;entry=entry->next) {
        if(!entry->hints.present)continue;
        if(index--==0) {
            *device=entry->device;
            *hints=entry->hints;
            return 1;
        }
    }
    return 0;
}
void dolly_amiga_io_settings_clear(void) {
    while(overrides) {
        Override *next=overrides->next;
        free(overrides);
        overrides=next;
    }
    legacy_override=0;
    verify_writes=0;
    suppress_same_unit_warning=0;
    allow_outside_range=0;
    mount_destination_default=0;
    center_intuition_requesters=1;
    dolly_amiga_set_retry_limit(DOLLY_RETRY_DEFAULT);
    dolly_amiga_set_continue_on_error(0);
}
static int number(const char *text,uint32_t *out) {
    uint32_t value=0,base=10,digit;
    if(text[0]=='0' && (text[1]=='x' || text[1]=='X')) {
        text+=2;
        base=16;
    }
    if(!*text)return 0;
    for(;*text;++text) {
        if(*text>='0' && *text<='9')digit=(uint32_t)(*text-'0');
        else if(*text>='a' && *text<='f')digit=(uint32_t)(*text-'a')+10u;
        else if(*text>='A' && *text<='F')digit=(uint32_t)(*text-'A')+10u;
        else return 0;
        if(digit>=base || value>(UINT32_MAX-digit)/base)return 0;
        value=value*base+digit;
    }
    *out=value;
    return 1;
}
static const char *const field_labels[]={"Mask","BufMemType","MaxTransfer"};
static const DollyMessage check_labels[]={
    DOLLY_MSG_DIALOG_BYPASS_4G,
    DOLLY_MSG_DIALOG_VERIFY_WRITES,
    DOLLY_MSG_DIALOG_HIDE_SPEED,
    DOLLY_MSG_DIALOG_ALLOW_RANGE,
    DOLLY_MSG_DIALOG_MOUNT_DEFAULT
};
static const DollyMessage button_labels[]={DOLLY_MSG_DIALOG_SAVE,DOLLY_MSG_DIALOG_RESET_AUTO,DOLLY_MSG_CANCEL};
static const DollyMessage help_text[]={
    DOLLY_MSG_DIALOG_HELP_MASK,
    DOLLY_MSG_DIALOG_HELP_BUF,
    DOLLY_MSG_DIALOG_HELP_MAX,
    DOLLY_MSG_DIALOG_HELP_64,
    DOLLY_MSG_DIALOG_HELP_VERIFY,
    DOLLY_MSG_DIALOG_HELP_SPEED,
    DOLLY_MSG_DIALOG_HELP_RANGE,
    DOLLY_MSG_DIALOG_HELP_MOUNT,
    DOLLY_MSG_DIALOG_HELP_SAVE,
    DOLLY_MSG_DIALOG_HELP_RESET,
    DOLLY_MSG_DIALOG_HELP_CLOSE,
    DOLLY_MSG_DIALOG_HELP_CENTER,
    DOLLY_MSG_DIALOG_HELP_RETRY,
    DOLLY_MSG_DIALOG_HELP_CONTINUE_ERROR
};
typedef struct SettingsHelpArea {
    WORD left,top,right,bottom;
} SettingsHelpArea;

static LONG text_width(struct Screen *screen,struct TextFont *font,const char *text) {
    struct RastPort rp=screen->RastPort;
    SetFont(&rp,font);
    return TextLength(&rp,(STRPTR)text,(ULONG)strlen(text));
}
static LONG widest(struct Screen *screen,struct TextFont *font,const char *const *items,unsigned count) {
    unsigned i;
    LONG width=0;
    for(i=0;i<count;++i) {
        LONG value=text_width(screen,font,items[i]);
        if(value>width)width=value;
    }
    return width;
}
enum { SETTINGS_IO, SETTINGS_OPTIONS, SETTINGS_GUI, SETTINGS_PAGE_COUNT,
       SETTINGS_STATUS=SETTINGS_PAGE_COUNT, SETTINGS_CENTER_ID=34, SETTINGS_RETRY_ID=35, SETTINGS_CONTINUE_ID=36, SETTINGS_CYCLE_ID=40 };
static const DollyMessage settings_pages[]={DOLLY_MSG_DIALOG_PAGE_IO,DOLLY_MSG_DIALOG_OPTIONS,DOLLY_MSG_DIALOG_GUI,0};

enum { SETTINGS_GUI_HELP=11, SETTINGS_RETRY_HELP=12, SETTINGS_CONTINUE_HELP=13 };
#define center_label DOLLY_TEXT(DIALOG_CENTER)

static const char *settings_help(const SettingsHelpArea *areas,unsigned page,WORD x,WORD y) {
    unsigned i;
    for(i=0;i<sizeof(help_text)/sizeof(help_text[0]);++i)
        if((i<3 || i==SETTINGS_RETRY_HELP || i==SETTINGS_CONTINUE_HELP? page==SETTINGS_IO:
            (i<3+sizeof(check_labels)/sizeof(check_labels[0])?page==SETTINGS_OPTIONS:
             (i==SETTINGS_GUI_HELP?page==SETTINGS_GUI:1))) &&
           x>=areas[i].left && x<areas[i].right &&
           y>=areas[i].top && y<areas[i].bottom)return dolly_amiga_text(help_text[i]);
    return NULL;
}

static const DollyMessage default_font_labels[]={DOLLY_MSG_DIALOG_SCREEN_FONT,DOLLY_MSG_DIALOG_SYSTEM_FONT};

static void format_font(char *label,size_t size,const DollyFontChoice *font,int log_view) {
    if(font->name[0])snprintf(label,size,"%.*s / %u",DOLLY_FONT_NAME_BYTES-1,font->name,(unsigned)font->size);
    else snprintf(label,size,"%s",dolly_amiga_text(default_font_labels[log_view]));
}

static void draw_groups(struct Window *window,const struct DrawInfo *info,
                        const DollyAmigaGroupFrame *frames,unsigned page) {
    dolly_amiga_group_frame(window->RPort,info,&frames[page]);
    dolly_amiga_group_frame(window->RPort,info,&frames[SETTINGS_STATUS]);
}

static void switch_settings_page(struct Window *window,const struct DrawInfo *info,
                                 const DollyAmigaGroupFrame *frames,
                                 struct Gadget *const *pages,unsigned old,unsigned page) {
    struct RastPort *rp=window->RPort;
    const DollyAmigaGroupFrame *area=&frames[page];
    /* Each page owns a separate list. Only the visible list is attached,
     * so in-progress edits survive without exposing hidden hit targets. */
    RemoveGList(window,pages[old],-1);
    const UBYTE pen=rp->FgPen,mode=rp->DrawMode;
    SetDrMd(rp,JAM1);
    SetAPen(rp,info->dri_Pens[BACKGROUNDPEN]);
    RectFill(rp,area->left,area->title_top,area->right,area->bottom);
    SetAPen(rp,pen);
    SetDrMd(rp,mode);
    dolly_amiga_group_frame(rp,info,area);
    AddGList(window,pages[page],(ULONG)-1,-1,NULL);
    RefreshGList(pages[page],window,NULL,-1);
    GT_RefreshWindow(window,NULL);
}

void dolly_amiga_io_settings(struct Screen *screen,const DollyEndpoint *endpoint) {
    static const unsigned bits[]={DOLLY_IO_MASK,DOLLY_IO_BUF_MEM,DOLLY_IO_MAX_TRANSFER};
    struct Gadget *gadgets=NULL,*pages[SETTINGS_PAGE_COUNT]={NULL};
    struct Gadget *last,*cycle,*fields[3],*status,*font_display[2],*io_legend,*retry_field;
    struct Window *window=NULL;
    struct DrawInfo *pens=NULL;
    enum { IO_FIELDS=3, IO_ROWS=IO_FIELDS+3, BEHAVIOR_ROWS=sizeof(check_labels)/sizeof(check_labels[0]),
           FONT_ROWS=2, STATUS_ROWS=2, TOP_GAP=2, BUTTON_GAP=6, ROW_GAP=4 };
    DollyAmigaGroupFrame frames[SETTINGS_PAGE_COUNT+1];
    unsigned page=SETTINGS_IO;
    struct NewGadget ng={0};
    DollyPhysicalEntry device={0};
    DollyIoHints current;
    uint64_t start,length;
    ULONG sector;
    LONG left,y,client_width,client_height,row_height,field_x,field_width,button_width;
    LONG label_width,content_width,check_width;
    SettingsHelpArea areas[sizeof(help_text)/sizeof(help_text[0])];
    const char *legend;
    APTR visual=NULL;
    unsigned i;
    char title[94],initial[3][11],font_label[2][DOLLY_FONT_NAME_BYTES+20];
    DollyFontChoice fonts[]={dolly_amiga_font_choice,dolly_amiga_log_font_choice};
    const char *const font_buttons[]={DOLLY_TEXT(DIALOG_INTERFACE_FONT), DOLLY_TEXT(DIALOG_LOG_FONT)};
    const char *reset_font_label=DOLLY_TEXT(DIALOG_FONT_DEFAULT);
    const char *check_text[sizeof(check_labels)/sizeof(check_labels[0])];
    const char *button_text[sizeof(button_labels)/sizeof(button_labels[0])];
    const char *help_labels[sizeof(help_text)/sizeof(help_text[0])];
    const char *page_labels[SETTINGS_PAGE_COUNT+1];
    for(i=0;i<sizeof(check_text)/sizeof(check_text[0]);++i)check_text[i]=dolly_amiga_text(check_labels[i]);
    for(i=0;i<sizeof(button_text)/sizeof(button_text[0]);++i)button_text[i]=dolly_amiga_text(button_labels[i]);
    for(i=0;i<sizeof(help_labels)/sizeof(help_labels[0]);++i)help_labels[i]=dolly_amiga_text(help_text[i]);
    for(i=0;i<SETTINGS_PAGE_COUNT;++i)page_labels[i]=dolly_amiga_text(settings_pages[i]);
    page_labels[SETTINGS_PAGE_COUNT]=NULL;
    uint32_t values[3];
    int done=0,has_device=0,legacy=legacy_override,page_attached=0;
    int verify=verify_writes,suppress_warning=suppress_same_unit_warning;
    int outside_range=allow_outside_range,mount_default=mount_destination_default;
    int center_requests=center_intuition_requesters,continue_errors=dolly_amiga_continue_on_error();
    char retry_text[12];
    snprintf(retry_text,sizeof(retry_text),"%u",dolly_amiga_retry_limit());
    const char *hover=NULL;
    const char *help_default=DOLLY_TEXT(DIALOG_HELP_DEFAULT);
    if(endpoint->kind==DOLLY_ENDPOINT_LOGICAL)
        has_device=dolly_logical_extent(endpoint->path,&device,&start,&length,&sector,NULL);
    else if(endpoint->kind==DOLLY_ENDPOINT_UNIT || endpoint->kind==DOLLY_ENDPOINT_PARTITION)
        has_device=dolly_amiga_parse_unit(endpoint->path,device.driver,sizeof(device.driver),
                                         &device.unit)!=NULL;
    current=dolly_amiga_io_override(&device);
    values[0]=current.mask;values[1]=current.buffer_memory;values[2]=current.max_transfer;
    if(has_device)
        snprintf(title,sizeof(title),DOLLY_FORMAT(DIALOG_SETTINGS_UNIT, "Dolly Settings - %s / Unit %lu"),device.driver,
                 (unsigned long)device.unit);
    else strcpy(title,DOLLY_TEXT(DIALOG_SETTINGS_TITLE));
    legend=has_device?DOLLY_TEXT(DIALOG_LEGEND_AUTO):DOLLY_TEXT(DIALOG_LEGEND_SOURCE);
    struct TextFont *font=dolly_amiga_font(0);
    DollyWindowFit fit={0};
    int use_topaz=0,report_error=0;
    pens=GetScreenDrawInfo(screen);
    if(!pens){report_error=1;goto cleanup;}
measure_settings:
    ;
    const LONG font_button_width=widest(screen,font,font_buttons,2)+18;
    const LONG reset_font_width=text_width(screen,font,reset_font_label)+18;
    label_width=widest(screen,font,field_labels,3);
    const LONG retry_width=text_width(screen,font,DOLLY_TEXT(VIEW_RETRIES));
    if(label_width<retry_width)label_width=retry_width;
    field_width=text_width(screen,font,"0x00000000")+14;
    button_width=widest(screen,font,button_text,3)+18;
    check_width=28+widest(screen,font,check_text,sizeof(check_labels)/sizeof(check_labels[0]));
    const LONG center_width=28+text_width(screen,font,center_label);
    const LONG font_row_width=font_button_width+reset_font_width+22+widest(screen,font,(const char *const[]){dolly_amiga_text(default_font_labels[0]),dolly_amiga_text(default_font_labels[1])},2);
    const LONG cycle_width=widest(screen,font,page_labels,SETTINGS_PAGE_COUNT)+38;
    LONG minimum_content_width=font_row_width;
    if(minimum_content_width<label_width+12+field_width)minimum_content_width=label_width+12+field_width;
    if(minimum_content_width<center_width)minimum_content_width=center_width;
    if(minimum_content_width<check_width)minimum_content_width=check_width;
    const LONG continue_width=28+text_width(screen,font,DOLLY_TEXT(DIALOG_CONTINUE_ERROR));
    if(minimum_content_width<continue_width)minimum_content_width=continue_width;
    if(minimum_content_width<3*button_width+2*BUTTON_GAP)
        minimum_content_width=3*button_width+2*BUTTON_GAP;
    content_width=widest(screen,font,help_labels,sizeof(help_text)/sizeof(help_text[0]))+12;
    if(content_width<text_width(screen,font,legend))content_width=text_width(screen,font,legend);
    if(content_width<minimum_content_width)content_width=minimum_content_width;
    for(i=0;i<2;++i)format_font(font_label[i],sizeof(font_label[i]),&fonts[i],i);

    const LONG font_height=font->tf_YSize;
    const LONG window_y=(LONG)screen->BarHeight+1;
    const LONG title_font=screen->Font?screen->Font->ta_YSize:font_height;
    const LONG available=(LONG)screen->Height-window_y-screen->WBorTop-title_font-1-screen->WBorBottom;
    const LONG margin_y=dolly_amiga_group_margin_y(pens);
    const LONG heading=font_height+margin_y;
    const LONG group_tail=2*margin_y+2;
    const LONG group_gap=2*margin_y;
    const LONG bottom_gap=dolly_amiga_group_window_gap_y(pens);
    const LONG side_gap=dolly_amiga_group_window_gap_x(pens);
    const LONG inset=dolly_amiga_group_inset_x(pens);
    row_height=dolly_amiga_group_gadget_height(font);
    const LONG checkbox_height=font_height>CHECKBOX_HEIGHT?font_height:CHECKBOX_HEIGHT;
    const LONG checkbox_step=checkbox_height+1;
    const LONG behavior_height=(BEHAVIOR_ROWS-1)*checkbox_step+checkbox_height;
    const LONG io_height=IO_ROWS*row_height+(IO_ROWS-1)*ROW_GAP;
    const LONG gui_height=FONT_ROWS*(row_height+ROW_GAP)+checkbox_height;
    LONG page_height=io_height>behavior_height?io_height:behavior_height;
    if(page_height<gui_height)page_height=gui_height;
    const LONG status_height=STATUS_ROWS*row_height+(STATUS_ROWS-1)*ROW_GAP;
    const LONG horizontal_padding=2*(side_gap+inset);
    const LONG max_content_width=(LONG)screen->Width-screen->WBorLeft-screen->WBorRight-horizontal_padding;
    if(minimum_content_width<cycle_width-2*inset)minimum_content_width=cycle_width-2*inset;
    if(content_width<minimum_content_width)content_width=minimum_content_width;
    if(content_width>max_content_width)content_width=max_content_width;
    client_width=content_width+horizontal_padding;
    client_height=TOP_GAP+row_height+ROW_GAP+heading+page_height+group_tail+
                  group_gap+heading+status_height+group_tail+bottom_gap;
    const LONG borders=screen->WBorLeft+screen->WBorRight+horizontal_padding;
    const LONG vertical=screen->Height-window_y-available;
    if(!dolly_amiga_window_fits(&fit,minimum_content_width+borders,client_height+vertical,
                              screen->Width,screen->Height-window_y)) {
        if(!use_topaz && dolly_amiga_topaz() && font!=dolly_amiga_topaz()) {
            font=dolly_amiga_topaz();
            use_topaz=1;
            goto measure_settings;
        }
        report_error=1;goto cleanup;
    }
    visual=GetVisualInfo(screen,TAG_DONE);
    if(!visual){report_error=1;goto cleanup;}
    window=OpenWindowTags(NULL,WA_PubScreen,(ULONG)screen,WA_Title,(ULONG)title,
        WA_Top,(ULONG)window_y,WA_InnerWidth,(ULONG)client_width,WA_InnerHeight,(ULONG)client_height,WA_Activate,TRUE,WA_CloseGadget,TRUE,
        WA_DragBar,TRUE,DOLLY_WINDOW_FRAME,WA_SmartRefresh,TRUE,WA_ReportMouse,TRUE,
        WA_IDCMP,IDCMP_GADGETUP|IDCMP_CLOSEWINDOW|IDCMP_REFRESHWINDOW|IDCMP_MOUSEMOVE,TAG_DONE);
    if(!window){report_error=1;goto cleanup;}
    last=CreateContext(&gadgets);
    if(!last)goto cleanup;
    ng.ng_VisualInfo=visual;
    SetFont(window->RPort,font);
    ng.ng_TextAttr=use_topaz?dolly_amiga_topaz_attr():dolly_amiga_text_attr(0);
    left=window->BorderLeft+side_gap+inset;
    y=window->BorderTop+TOP_GAP;
    const LONG frame_left=left-inset,frame_right=left+content_width+inset-1;
    ng.ng_LeftEdge=(WORD)frame_left;ng.ng_TopEdge=(WORD)y;
    ng.ng_Width=(WORD)(frame_right-frame_left+1);ng.ng_Height=(WORD)row_height;
    ng.ng_GadgetID=SETTINGS_CYCLE_ID;
    cycle=last=CreateGadget(CYCLE_KIND,last,&ng,GTCY_Labels,(ULONG)page_labels,
                            GTCY_Active,(ULONG)page,TAG_DONE);
    if(!cycle)goto cleanup;
    y+=row_height+ROW_GAP;
    const LONG page_top=y;
    for(i=0;i<SETTINGS_PAGE_COUNT;++i)
        frames[i]=(DollyAmigaGroupFrame){frame_left,page_top,frame_right,
            page_top+heading+page_height+group_tail-1,NULL};
    const LONG status_top=frames[SETTINGS_IO].bottom+1+group_gap;
    frames[SETTINGS_STATUS]=(DollyAmigaGroupFrame){frame_left,status_top,frame_right,
        status_top+heading+status_height+group_tail-1,DOLLY_TEXT(STATUS)};
    y=page_top+heading;
    field_x=left+label_width+12;
    last=CreateContext(&pages[SETTINGS_IO]);
    if(!last)goto cleanup;
    for(i=0;i<IO_FIELDS;++i) {
        initial[i][0]='\0';
        if(current.present&bits[i])sprintf(initial[i],"0x%08lX",(unsigned long)values[i]);
        ng.ng_LeftEdge=(WORD)field_x;ng.ng_TopEdge=(WORD)y;
        ng.ng_Width=(WORD)field_width;
        ng.ng_GadgetText=(STRPTR)field_labels[i];ng.ng_Flags=PLACETEXT_LEFT;
        ng.ng_GadgetID=(UWORD)(i+1);
        last=CreateGadget(STRING_KIND,last,&ng,GTST_String,(ULONG)initial[i],
                          GTST_MaxChars,11UL,GA_Disabled,(ULONG)!has_device,TAG_DONE);
        if(!last)goto cleanup;
        fields[i]=last;
        areas[i]=(SettingsHelpArea){left,y,field_x+field_width,y+row_height};
        y+=row_height+ROW_GAP;
    }
    ng.ng_LeftEdge=(WORD)left;ng.ng_TopEdge=(WORD)y;ng.ng_Width=(WORD)content_width;
    ng.ng_GadgetText=NULL;ng.ng_Flags=0;ng.ng_GadgetID=0;
    ng.ng_Height=(WORD)row_height;
    io_legend=last=CreateGadget(TEXT_KIND,last,&ng,GTTX_Text,(ULONG)legend,TAG_DONE);
    if(!last)goto cleanup;
    y+=row_height+ROW_GAP;
    ng.ng_LeftEdge=(WORD)field_x;ng.ng_TopEdge=(WORD)y;
    ng.ng_Width=(WORD)field_width;ng.ng_Flags=PLACETEXT_LEFT;
    ng.ng_GadgetText=(STRPTR)DOLLY_TEXT(VIEW_RETRIES);
    ng.ng_GadgetID=SETTINGS_RETRY_ID;
    retry_field=last=CreateGadget(STRING_KIND,last,&ng,GTST_String,(ULONG)retry_text,
                                 GTST_MaxChars,4UL,TAG_DONE);
    if(!last)goto cleanup;
    areas[SETTINGS_RETRY_HELP]=(SettingsHelpArea){left,y,field_x+field_width,y+row_height};
    y+=row_height+ROW_GAP;
    ng.ng_LeftEdge=(WORD)left;ng.ng_TopEdge=(WORD)y;
    ng.ng_Width=22;ng.ng_Flags=PLACETEXT_RIGHT;
    ng.ng_GadgetText=(STRPTR)DOLLY_TEXT(DIALOG_CONTINUE_ERROR);
    ng.ng_GadgetID=SETTINGS_CONTINUE_ID;
    last=CreateGadget(CHECKBOX_KIND,last,&ng,GTCB_Checked,(ULONG)continue_errors,TAG_DONE);
    if(!last)goto cleanup;
    areas[SETTINGS_CONTINUE_HELP]=(SettingsHelpArea){left,y,left+continue_width,y+row_height};
    {
        const int checked[]={legacy,verify,suppress_warning,outside_range,mount_default};
        last=CreateContext(&pages[SETTINGS_OPTIONS]);
        if(!last)goto cleanup;
        y=page_top+heading;
        ng.ng_Height=(WORD)checkbox_height;
        for(i=0;i<sizeof(checked)/sizeof(checked[0]);++i) {
            ng.ng_TopEdge=(WORD)y;ng.ng_Width=22;
            ng.ng_GadgetID=(UWORD)(20+i);
            ng.ng_GadgetText=(STRPTR)check_text[i];ng.ng_Flags=PLACETEXT_RIGHT;
            last=CreateGadget(CHECKBOX_KIND,last,&ng,GTCB_Checked,(ULONG)checked[i],TAG_DONE);
            if(!last)goto cleanup;
            areas[3+i]=(SettingsHelpArea){left,y,left+28+text_width(screen,font,check_text[i]),y+checkbox_height};
            y+=checkbox_step;
        }
    }
    last=CreateContext(&pages[SETTINGS_GUI]);
    if(!last)goto cleanup;
    y=page_top+heading;
    ng.ng_Height=(WORD)row_height;
    ng.ng_TopEdge=(WORD)y;ng.ng_Width=(WORD)content_width;
    ng.ng_GadgetText=NULL;ng.ng_Flags=0;ng.ng_GadgetID=0;
    for(i=0;i<2;++i) {
        ng.ng_TopEdge=(WORD)y;
        ng.ng_LeftEdge=(WORD)left;ng.ng_Width=(WORD)font_button_width;
        ng.ng_GadgetText=(STRPTR)font_buttons[i];ng.ng_GadgetID=(UWORD)(30+2*i);
        last=CreateGadget(BUTTON_KIND,last,&ng,TAG_DONE);
        if(!last)goto cleanup;

        ng.ng_LeftEdge=(WORD)(left+font_button_width+6);
        ng.ng_Width=(WORD)(content_width-font_button_width-reset_font_width-12);
        ng.ng_GadgetText=NULL;ng.ng_GadgetID=0;
        font_display[i]=last=CreateGadget(TEXT_KIND,last,&ng,GTTX_Text,(ULONG)font_label[i],
            GTTX_Border,TRUE,GTTX_Clipped,TRUE,TAG_DONE);
        if(!last)goto cleanup;

        ng.ng_LeftEdge=(WORD)(left+content_width-reset_font_width);
        ng.ng_Width=(WORD)reset_font_width;
        ng.ng_GadgetText=(STRPTR)reset_font_label;ng.ng_GadgetID=(UWORD)(31+2*i);
        last=CreateGadget(BUTTON_KIND,last,&ng,TAG_DONE);
        if(!last)goto cleanup;
        y+=row_height+ROW_GAP;
    }
    ng.ng_LeftEdge=(WORD)left;ng.ng_TopEdge=(WORD)y;
    ng.ng_Width=22;ng.ng_Height=(WORD)checkbox_height;
    ng.ng_GadgetID=SETTINGS_CENTER_ID;
    ng.ng_GadgetText=(STRPTR)center_label;ng.ng_Flags=PLACETEXT_RIGHT;
    last=CreateGadget(CHECKBOX_KIND,last,&ng,GTCB_Checked,(ULONG)center_requests,TAG_DONE);
    if(!last)goto cleanup;
    areas[SETTINGS_GUI_HELP]=(SettingsHelpArea){left,y,left+center_width,y+checkbox_height};

    last=cycle;
    y=status_top+heading;
    ng.ng_Height=(WORD)row_height;
    ng.ng_Flags=0;
    ng.ng_LeftEdge=(WORD)left;ng.ng_TopEdge=(WORD)y;ng.ng_Width=(WORD)content_width;
    ng.ng_GadgetText=NULL;ng.ng_GadgetID=0;
    status=last=CreateGadget(TEXT_KIND,last,&ng,
        GTTX_Text,(ULONG)help_default,GTTX_Border,TRUE,GTTX_Clipped,TRUE,TAG_DONE);
    if(!last)goto cleanup;
    y+=row_height+ROW_GAP;
    /* Equal widths; spread the division remainder into the two gaps
     * so Save and Cancel align exactly with the edges of the status field. */
    button_width=(content_width-2*BUTTON_GAP)/3;
    const LONG free_between=content_width-3*button_width;
    ng.ng_TopEdge=(WORD)y;ng.ng_Width=(WORD)button_width;
    for(i=0;i<3;++i) {
        LONG x=left+(LONG)i*button_width+(LONG)i*free_between/2;
        ng.ng_LeftEdge=(WORD)x;ng.ng_GadgetID=(UWORD)(10+i);
        ng.ng_GadgetText=(STRPTR)button_text[i];
        last=CreateGadget(BUTTON_KIND,last,&ng,GA_Disabled,(ULONG)(i==1 && !has_device),TAG_DONE);
        if(!last)goto cleanup;
        areas[3+sizeof(check_labels)/sizeof(check_labels[0])+i]=(SettingsHelpArea){x,y,x+button_width,y+row_height};
    }
    draw_groups(window,pens,frames,page);
    AddGList(window,gadgets,(ULONG)-1,-1,NULL);
    AddGList(window,pages[page],(ULONG)-1,-1,NULL);
    page_attached=1;
    RefreshGList(gadgets,window,NULL,-1);
    GT_RefreshWindow(window,NULL);
    while(!done) {
        struct IntuiMessage *msg;
        dolly_amiga_frame_wait_port(window->UserPort);
        while(!done && (msg=dolly_amiga_frame_message(window->UserPort))!=NULL) {
            ULONG cls=msg->Class;
            UWORD id=0,code=msg->Code;
            WORD mouse_x=msg->MouseX,mouse_y=msg->MouseY;
            if(cls==IDCMP_GADGETUP && msg->IAddress)
                id=((struct Gadget *)msg->IAddress)->GadgetID;
            if(cls==IDCMP_REFRESHWINDOW) {
                GT_BeginRefresh(window);
                draw_groups(window,pens,frames,page);
                GT_EndRefresh(window,TRUE);
            }
            GT_ReplyIMsg(msg);
            if(cls==IDCMP_CLOSEWINDOW || id==12)done=1;
            else if(cls==IDCMP_MOUSEMOVE) {
                const char *next=settings_help(areas,page,mouse_x,mouse_y);
                if(next!=hover) {
                    hover=next;
                    GT_SetGadgetAttrs(status,window,NULL,GTTX_Text,
                                      (ULONG)(hover?hover:help_default),TAG_DONE);
                }
            }
            else if(id==SETTINGS_CYCLE_ID && code<SETTINGS_PAGE_COUNT && code!=page) {
                switch_settings_page(window,pens,frames,pages,page,code);
                page=code;
                /* Plain text gadgets need an explicit repaint after reattachment. */
                if(page==SETTINGS_IO)
                    GT_SetGadgetAttrs(io_legend,window,NULL,GTTX_Text,(ULONG)legend,TAG_DONE);
                else if(page==SETTINGS_GUI)
                    for(i=0;i<2;++i)
                        GT_SetGadgetAttrs(font_display[i],window,NULL,GTTX_Text,
                                          (ULONG)font_label[i],TAG_DONE);
                hover=NULL;
                GT_SetGadgetAttrs(status,window,NULL,GTTX_Text,(ULONG)help_default,TAG_DONE);
            }
            else if(id==20)legacy=code!=0;
            else if(id==21)verify=code!=0;
            else if(id==22)suppress_warning=code!=0;
            else if(id==23)outside_range=code!=0;
            else if(id==24)mount_default=code!=0;
            else if(id==SETTINGS_CENTER_ID)center_requests=code!=0;
            else if(id==SETTINGS_CONTINUE_ID)continue_errors=code!=0;
            else if(id>=30 && id<=33) {
                const unsigned log_view=(id-30)/2;
                const int reset=(id&1)!=0;
                DollyFontChoice *font=&fonts[log_view];
                if(reset)memset(font,0,sizeof(*font));
                if(reset || dolly_amiga_choose_font(window,font,log_view)) {
                    format_font(font_label[log_view],sizeof(font_label[log_view]),font,log_view);
                    GT_SetGadgetAttrs(font_display[log_view],window,NULL,
                        GTTX_Text,(ULONG)font_label[log_view],TAG_DONE);
                }
            }
            else if(id==11) {
                if(page!=SETTINGS_IO) {
                    switch_settings_page(window,pens,frames,pages,page,SETTINGS_IO);
                    page=SETTINGS_IO;
                    GT_SetGadgetAttrs(io_legend,window,NULL,GTTX_Text,(ULONG)legend,TAG_DONE);
                    GT_SetGadgetAttrs(cycle,window,NULL,GTCY_Active,(ULONG)page,TAG_DONE);
                }
                for(i=0;i<IO_FIELDS;++i)
                    GT_SetGadgetAttrs(fields[i],window,NULL,GTST_String,(ULONG)"",TAG_DONE);
            } else if(id==10) {
                DollyIoHints next={0};
                uint32_t *const fields_out[]={&next.mask,&next.buffer_memory,&next.max_transfer};
                Override *existing=has_device?find(&device):NULL;
                uint32_t next_retry=0;
                int valid=number((const char *)((struct StringInfo *)retry_field->SpecialInfo)->Buffer,&next_retry) && next_retry<=DOLLY_RETRY_MAX;
                if(has_device)for(i=0;i<3;++i) {
                    const char *text=(const char *)((struct StringInfo *)fields[i]->SpecialInfo)->Buffer;
                    if(!*text)continue;
                    next.present|=bits[i];
                    if(!number(text,fields_out[i]))valid=0;
                }
                if(valid && dolly_io_hints_valid(next) &&
                   (!has_device || existing || dolly_amiga_io_store(&device,next))) {
                    DollyFontChoice previous_font=dolly_amiga_font_choice;
                    DollyFontChoice previous_log_font=dolly_amiga_log_font_choice;
                    int previous=legacy_override,previous_verify=verify_writes;
                    int previous_warning=suppress_same_unit_warning;
                    int previous_outside_range=allow_outside_range;
                    int previous_mount_default=mount_destination_default;
                    int previous_center=center_intuition_requesters;
                    unsigned previous_retry=dolly_amiga_retry_limit();
                    int previous_continue=dolly_amiga_continue_on_error();
                    if(existing)existing->hints=next;
                    legacy_override=legacy;
                    verify_writes=verify;
                    suppress_same_unit_warning=suppress_warning;
                    allow_outside_range=outside_range;
                    mount_destination_default=mount_default;
                    center_intuition_requesters=center_requests;
                    dolly_amiga_set_retry_limit(next_retry);
                    dolly_amiga_set_continue_on_error(continue_errors);
                    dolly_amiga_font_choice=fonts[0];
                    dolly_amiga_log_font_choice=fonts[1];
                    if(dolly_amiga_prefs_save()) {
                        if(existing && !next.present)dolly_amiga_io_store(&device,next);
                        done=1;
                    }
                    else {
                        dolly_amiga_font_choice=previous_font;
                        dolly_amiga_log_font_choice=previous_log_font;
                        legacy_override=previous;
                        verify_writes=previous_verify;
                        suppress_same_unit_warning=previous_warning;
                        allow_outside_range=previous_outside_range;
                        mount_destination_default=previous_mount_default;
                        center_intuition_requesters=previous_center;
                        dolly_amiga_set_retry_limit(previous_retry);
                        dolly_amiga_set_continue_on_error(previous_continue);
                        if(existing)existing->hints=current;
                        else if(has_device)dolly_amiga_io_store(&device,current);
                        GT_SetGadgetAttrs(status,window,NULL,
                            GTTX_Text,(ULONG)DOLLY_TEXT(DIALOG_SAVE_PREFS_ERR),TAG_DONE);
                    }
                } else GT_SetGadgetAttrs(status,window,NULL,
                        GTTX_Text,(ULONG)DOLLY_TEXT(DIALOG_IO_ERR),TAG_DONE);
            }
        }
    }
cleanup:
    if(window) {
        /* Detach the page before freeing the common list: Intuition links
         * lists in the window, while FreeGadgets follows those links. */
        if(page_attached)RemoveGList(window,pages[page],-1);
        dolly_amiga_frame_close(window);
    }
    for(i=0;i<SETTINGS_PAGE_COUNT;++i)if(pages[i])FreeGadgets(pages[i]);
    if(gadgets)FreeGadgets(gadgets);
    if(visual)FreeVisualInfo(visual);
    if(pens)FreeScreenDrawInfo(screen,pens);
    if(report_error)dolly_amiga_window_error(NULL,title,&fit,use_topaz);
}
