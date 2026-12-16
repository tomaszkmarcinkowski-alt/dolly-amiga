#include "dolly_amiga_locale.h"
#include "dolly_amiga_frame.h"
#include "dolly_amiga_fonts.h"
#include "dolly_amiga_dialog_style.h"
#include "dolly_amiga_surface_scan.h"
#include "dolly_scan_range.h"
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <libraries/gadtools.h>
#include <proto/exec.h>
#include <proto/gadtools.h>
#include <proto/graphics.h>
#include <graphics/text.h>
#include <proto/intuition.h>
#include <string.h>

static struct Gadget *scan_button(struct Gadget *last,APTR visual,
                                 const struct TextAttr *attr,LONG x,LONG y,LONG width,LONG height,
                                 UWORD id,const char *label) {
    struct NewGadget ng={(WORD)x,(WORD)y,(WORD)width,(WORD)height,
                         (STRPTR)label,attr,id,0,visual,NULL};
    return CreateGadget(BUTTON_KIND,last,&ng,TAG_DONE);
}

int dolly_amiga_scan_options(DollySurfaceScan *scan,struct Window *parent,
                            const DollyMediaGeometry *geometry) {
    const char *const labels[]={DOLLY_TEXT(VIEW_FIRST_SECTOR),DOLLY_TEXT(VIEW_LAST_SECTOR),DOLLY_TEXT(VIEW_RETRIES)};
    struct Window *window=NULL;
    struct Gadget *list=NULL,*last,*fields[3],*status;
    struct NewGadget ng={0};
    struct Screen *screen;
    APTR visual;
    char defaults[3][21];
    uint64_t lower[]={scan->first_lba,scan->first_lba,0};
    uint64_t upper[]={scan->first_lba+scan->total-1u,
                      scan->first_lba+scan->total-1u,255};
    int done=0,accepted=0;
    unsigned i;
    LONG row,field_x,field_w,content,left,y,hint_width,footer,button_w,adjust_w;
    const char *hint=DOLLY_TEXT(VIEW_SCAN_HINT);
    if(!parent)return 0;
    screen=parent->WScreen;
    struct RastPort measure=screen->RastPort;
    struct TextFont *font=dolly_amiga_font(0);
    DollyWindowFit fit;
    int use_topaz=0;
    const char *title=DOLLY_TEXT(VIEW_SCAN_PARAMS);
measure_scan:
    SetFont(&measure,font);
    row=font->tf_YSize+7;
    field_x=0;
    for(i=0;i<3;++i) {
        LONG width=TextLength(&measure,(STRPTR)labels[i],strlen(labels[i]));
        if(width>field_x)field_x=width;
    }
    field_x+=24;
    field_w=TextLength(&measure,(STRPTR)"00000000000000000000",20)+18;
    hint_width=TextLength(&measure,(STRPTR)hint,strlen(hint))+24;
    adjust_w=dolly_amiga_dialog_button_width(&measure,"+");
    if(adjust_w<28)adjust_w=28;
    content=field_x+field_w+2*adjust_w+21;
    if(content<hint_width)content=hint_width;
    button_w=dolly_amiga_dialog_button_width(&measure,DOLLY_TEXT(CANCEL));
    const LONG start_w=dolly_amiga_dialog_button_width(&measure,DOLLY_TEXT(START));
    if(button_w<start_w)button_w=start_w;
    if(content<2*button_w+22)content=2*button_w+22;
    const LONG title_height=screen->Font?screen->Font->ta_YSize:8;
    const LONG outer_height=5*row+28+screen->WBorTop+screen->WBorBottom+title_height+1;
    if(!dolly_amiga_window_fits(&fit,content+screen->WBorLeft+screen->WBorRight,
                              outer_height,screen->Width,screen->Height-screen->BarHeight-1)) {
        if(!use_topaz && dolly_amiga_topaz() && font!=dolly_amiga_topaz()) {
            font=dolly_amiga_topaz();
            use_topaz=1;
            goto measure_scan;
        }
        dolly_amiga_window_error(parent,title,&fit,use_topaz);
        return 0;
    }
    visual=GetVisualInfo(screen,TAG_DONE);
    if(!visual){dolly_amiga_window_error(parent,title,&fit,use_topaz);return 0;}
    dolly_surface_log_decimal(defaults[0],lower[0]);
    dolly_surface_log_decimal(defaults[1],upper[1]);
    dolly_surface_log_decimal(defaults[2],scan->max_retries);
    window=OpenWindowTags(NULL,WA_PubScreen,(ULONG)screen,
         WA_Title,(ULONG)title,WA_Top,(ULONG)screen->BarHeight+1,WA_InnerWidth,(ULONG)content,WA_InnerHeight,(ULONG)(5*row+28),
         WA_Activate,TRUE,WA_CloseGadget,TRUE,WA_DragBar,TRUE,DOLLY_WINDOW_FRAME,WA_SmartRefresh,TRUE,
         WA_IDCMP,IDCMP_GADGETUP|IDCMP_CLOSEWINDOW|IDCMP_REFRESHWINDOW,TAG_DONE);
    if(!window){dolly_amiga_window_error(parent,title,&fit,use_topaz);goto out;}
    last=CreateContext(&list);
    if(!last)goto out;
    SetFont(window->RPort,font);
    ng.ng_VisualInfo=visual;ng.ng_TextAttr=use_topaz?dolly_amiga_topaz_attr():dolly_amiga_text_attr(0);ng.ng_Height=(WORD)row;
    left=window->BorderLeft;
    y=window->BorderTop+8;
    for(i=0;i<3;++i) {
        unsigned button;
        ng.ng_LeftEdge=(WORD)(left+field_x);ng.ng_Width=(WORD)field_w;
        ng.ng_TopEdge=(WORD)(y+(row+3)*i);
        ng.ng_GadgetText=(STRPTR)labels[i];ng.ng_Flags=PLACETEXT_LEFT;
        ng.ng_GadgetID=(UWORD)(i+1u);
        fields[i]=last=CreateGadget(STRING_KIND,last,&ng,
                  GTST_String,(ULONG)defaults[i],GTST_MaxChars,34UL,TAG_DONE);
        if(!last)goto out;
        ng.ng_Flags=0;ng.ng_LeftEdge=(WORD)(left+field_x+field_w+5);
        for(button=0;button<2;++button) {
            last=scan_button(last,visual,ng.ng_TextAttr,ng.ng_LeftEdge,ng.ng_TopEdge,
                adjust_w,row,(UWORD)(20+2*i+button),button?"+":"-");
            if(!last)goto out;
            ng.ng_LeftEdge+=(WORD)(adjust_w+5);
        }
    }
    ng.ng_LeftEdge=(WORD)(left+12);ng.ng_Width=(WORD)(content-24);
    ng.ng_TopEdge=(WORD)(y+3*(row+3)+2);
    ng.ng_GadgetText=NULL;
    ng.ng_GadgetID=0;
    status=last=CreateGadget(TEXT_KIND,last,&ng,
       GTTX_Text,(ULONG)hint,TAG_DONE);
    if(!last)goto out;
    footer=ng.ng_TopEdge+row+8;
    for(i=0;i<2;++i) {
        const LONG x=left+content-8-(2-i)*button_w-(1-i)*6;
        last=scan_button(last,visual,ng.ng_TextAttr,x,footer,button_w,row,
                                     (UWORD)(10+i),i?DOLLY_TEXT(CANCEL):DOLLY_TEXT(START));
        if(!last)goto out;
    }
    dolly_amiga_dialog_panel(window,visual,left+5,y-4,content-10,footer-y+1);
    AddGList(window,list,(ULONG)-1,-1,NULL);
    RefreshGList(list,window,NULL,-1);
    GT_RefreshWindow(window,NULL);
    while(!done) {
        struct IntuiMessage *msg;
        dolly_amiga_frame_wait_port(window->UserPort);
        while(!done && (msg=dolly_amiga_frame_message(window->UserPort))!=NULL) {
            ULONG cls=msg->Class;
            UWORD id=cls==IDCMP_GADGETUP && msg->IAddress?
                    ((struct Gadget *)msg->IAddress)->GadgetID:0;
            if(cls==IDCMP_REFRESHWINDOW) {
                GT_BeginRefresh(window);GT_EndRefresh(window,TRUE);
            }
            GT_ReplyIMsg(msg);
            if(cls==IDCMP_CLOSEWINDOW || id==11)done=1;
            else if(id==10 || (id>=20 && id<=25)) {
                uint64_t values[3];
                unsigned first=id==10?0u:(id-20u)/2u;
                unsigned count=id==10?3u:1u;
                int valid=1;
                for(i=first;i<first+count;++i) {
                    const struct StringInfo *info=(const struct StringInfo *)fields[i]->SpecialInfo;
                    static const DollyMediaGeometry decimal_only={0};
                    if(!dolly_scan_position((const char *)info->Buffer,
                                             i==2?&decimal_only:geometry,&values[i]) ||
                       values[i]<lower[i] || values[i]>upper[i]) {
                        valid=0;
                        break;
                    }
                }
                if(valid && id==10 && values[0]<=values[1]) {
                    scan->first_lba=values[0];
                    scan->total=values[1]-values[0]+1u;
                    scan->max_retries=(unsigned)values[2];
                    done=accepted=1;
                } else if(valid && id!=10) {
                    char number[21];
                    uint64_t value=values[first];
                    if(id&1u) { if(value<upper[first])++value; }
                    else if(value>lower[first])--value;
                    dolly_surface_log_decimal(number,value);
                    GT_SetGadgetAttrs(fields[first],window,NULL,GTST_String,(ULONG)number,TAG_DONE);
                } else GT_SetGadgetAttrs(status,window,NULL,
                         GTTX_Text,(ULONG)DOLLY_TEXT(VIEW_SCAN_BAD_INPUT),TAG_DONE);
            }
        }
    }
out:
    if(window)dolly_amiga_frame_close(window);
    if(list)FreeGadgets(list);
    FreeVisualInfo(visual);
    return accepted;
}
