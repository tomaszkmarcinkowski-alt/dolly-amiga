#include "dolly_amiga_locale.h"
#include "dolly_amiga_frame.h"
#include "dolly_amiga_fonts.h"
#include "dolly_amiga_log_view.h"
#include "dolly_amiga_clipboard.h"
#include "dolly_amiga_diagnostic_file.h"
#include <dos/dos.h>
#include <devices/inputevent.h>
#include <intuition/gadgetclass.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <libraries/asl.h>
#include <libraries/gadtools.h>
#include <proto/asl.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/gadtools.h>
#include <proto/graphics.h>
#include <graphics/text.h>
#include <proto/intuition.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern struct Library *AslBase;
enum { LOG_SCROLL=1, LOG_PREVIOUS, LOG_NEXT, LOG_SAVE, LOG_CLOSE };
enum { LOG_RAIL_WIDTH=16, LOG_ARROW_HEIGHT=8 };

static struct {
    struct Window *window;
    int use_topaz;
    struct Gadget *gadgets,*scroll,*previous,*next;
    struct DrawInfo *draw_info;
    APTR visual;
    const DollySurfaceScan *scan;
    const DollySurfaceLogPage *page;
    const char *outcome;
    char (*lines)[DOLLY_LOG_LINE_SIZE];
    char status_text[96];
    unsigned long page_number;
    ULONG list_top,line_count,visible;
    WORD left,top,width,log_width,log_height,status_y;
    WORD row_height,log_row_height,button_width;
} view;

static struct TextFont *log_window_font(int log_text) {
    return view.use_topaz?dolly_amiga_topaz():dolly_amiga_font(log_text);
}

/* Keep the top row in Dolly, rather than asking a ListView for it via
 * GT_GetGadgetAttrs(), which only exists starting with GadTools V39. */
static ULONG last_top(void) {
    return view.line_count>view.visible?view.line_count-view.visible:0;
}
static ULONG scroll_total(void) {
    return view.line_count>view.visible?view.line_count:view.visible;
}
static void paint_frame(WORD x,WORD y,WORD w,WORD h) {
    struct RastPort *rp=view.window->RPort;
    const UWORD *pen=view.draw_info->dri_Pens;
    SetDrMd(rp,JAM1);
    SetAPen(rp,pen[BACKGROUNDPEN]);
    RectFill(rp,x+1,y+1,x+w-2,y+h-2);
    SetAPen(rp,pen[SHADOWPEN]);
    Move(rp,x,y+h-1);Draw(rp,x,y);Draw(rp,x+w-1,y);
    SetAPen(rp,pen[SHINEPEN]);
    Draw(rp,x+w-1,y+h-1);Draw(rp,x,y+h-1);
}
static void paint_line(WORD x,WORD y,WORD w,const char *line) {
    struct RastPort *rp=view.window->RPort;
    const UWORD *pen=view.draw_info->dri_Pens;
    ULONG n=(ULONG)strlen(line);
    LONG pixels=0;
    while(n && (pixels=TextLength(rp,(STRPTR)line,n))>w)--n;
    if(n) {
        SetAPen(rp,pen[TEXTPEN]);SetBPen(rp,pen[BACKGROUNDPEN]);SetDrMd(rp,JAM2);
        Move(rp,x,y+rp->TxBaseline);Text(rp,(STRPTR)line,n);
    } else pixels=0;
    SetDrMd(rp,JAM1);
    if(pixels<w) {
        SetAPen(rp,pen[BACKGROUNDPEN]);
        RectFill(rp,x+pixels,y,x+w-1,y+rp->TxHeight-1);
    }
}
static void paint_rows(int full) {
    if(full)paint_frame(view.left,view.top,view.log_width,view.log_height);
    SetFont(view.window->RPort,log_window_font(1));
    for(ULONG i=0;i<view.visible;++i) {
        const ULONG row=view.list_top+i;
        paint_line(view.left+3,view.top+3+i*view.log_row_height,view.log_width-6,
                   row<view.line_count?view.lines[row]:"");
    }
    SetFont(view.window->RPort,log_window_font(0));
}
static void paint_status(int full) {
    if(full)paint_frame(view.left,view.status_y,view.width,view.row_height);
    SetFont(view.window->RPort,log_window_font(0));
    paint_line(view.left+3,view.status_y+3,view.width-6,view.status_text);
}
static int clicked_row(WORD x,WORD y) {
    if(x<view.left+1 || x>=view.left+view.log_width-1 ||
       y<view.top+3)return -1;
    const ULONG visible_row=(ULONG)(y-view.top-3)/view.log_row_height;
    const ULONG row=view.list_top+visible_row;
    return visible_row<view.visible && row<view.line_count?(int)row:-1;
}

static void status(const char *message) {
    snprintf(view.status_text,sizeof(view.status_text),"%s",message);
    paint_status(0);
}
static int write_log(BPTR file,void *context) {
    (void)context;
    const DollySurfaceScan *scan=view.scan;
    const DollySurfaceLogPage *page;
    char summary[384],first[21],total[21],processed[21],lost[21],blocks[21],bytes[21];
    char line[DOLLY_LOG_LINE_SIZE];
    unsigned i;
    dolly_surface_log_decimal(first,scan->first_lba);
    dolly_surface_log_decimal(total,scan->total);
    dolly_surface_log_decimal(processed,scan->processed);
    dolly_surface_log_decimal(lost,scan->log.omitted);
    snprintf(summary,sizeof(summary),"Source: %s",scan->source_path);
    if(!dolly_amiga_report_line(file,scan->salvage_enabled?"Dolly I/O recovery log":"Dolly Surface Scan log") || !dolly_amiga_report_line(file,summary))
        return 0;
    snprintf(summary,sizeof(summary),"Device Name: %s",scan->device_name);
    if(!dolly_amiga_report_line(file,summary))return 0;
    snprintf(summary,sizeof(summary),"ATA IDENTIFY: %s",scan->ata_identify);
    if(!dolly_amiga_report_line(file,summary))return 0;
    if(scan->salvage_enabled && !dolly_amiga_report_line(file,"Unreadable sectors were replaced with zeros; not a complete recovery."))return 0;
    if(scan->outside_range==DOLLY_RANGE_ZERO_FILL &&
       !dolly_amiga_report_line(file,"Outside driver range: reported as unreadable, not scanned"))return 0;
    if(scan->outside_range==DOLLY_RANGE_AS_IS &&
       !dolly_amiga_report_line(file,"Outside driver range: attempted reads after timed approval"))return 0;
    dolly_surface_log_geometry(line,&scan->geometry);
    if(!dolly_amiga_report_line(file,line))return 0;
    dolly_surface_log_decimal(blocks,scan->geometry.block_count);
    dolly_surface_log_decimal(bytes,scan->geometry.block_count*scan->geometry.block_bytes);
    snprintf(summary,sizeof(summary),"Device capacity: %s sectors / %s bytes (%s)\n"
             "CHS numbering: cylinder and head start at 0, sector starts at 1",
             blocks,bytes,scan->geometry.capacity_source==DOLLY_GEOMETRY_TRACKDISK?
             "TD_GETGEOMETRY":"SCSI READ CAPACITY(10)");
    if(!dolly_amiga_report_line(file,summary))return 0;
    snprintf(summary,sizeof(summary),
             "Result: %s\nFirst LBA: %s\nSector size: %lu bytes\n"
             "Sectors examined: %s / %s\nRetries: %lu\nUnreadable sectors: %lu",
             view.outcome,first,(unsigned long)scan->sector_bytes,processed,total,
             (unsigned long)scan->retries,(unsigned long)scan->errors);
    if(!dolly_amiga_report_line(file,summary))return 0;
    if(scan->log.omitted) {
        snprintf(summary,sizeof(summary),"Incomplete log: %s events omitted (out of memory)",lost);
        if(!dolly_amiga_report_line(file,summary))return 0;
    }
    if(!dolly_amiga_report_line(file,""))return 0;
    if(!scan->log.first && !scan->log.omitted)
        return dolly_amiga_report_line(file,"No retry or read error events.");
    for(page=scan->log.first;page;page=page->next) {
        for(i=0;i<page->count;++i) {
            dolly_surface_log_line(line,&page->entries[i],&scan->geometry);
            if(!dolly_amiga_report_line(file,line))return 0;
        }
    }
    return 1;
}
static void save_log_file(const char *path) {
    const DollyDiagnosticReportResult result=dolly_amiga_save_diagnostic_report(path,write_log,NULL);
    switch(result) {
    case DOLLY_REPORT_SAVED:status(DOLLY_TEXT(VIEW_LOG_SAVED));break;
    case DOLLY_REPORT_TARGET_UNAVAILABLE:status(DOLLY_TEXT(VIEW_LOG_UNAVAILABLE));break;
    case DOLLY_REPORT_STAGE_UNAVAILABLE:status(DOLLY_TEXT(VIEW_LOG_STAGE_FAIL));break;
    case DOLLY_REPORT_STAGE_REMAINS:status(DOLLY_TEXT(VIEW_LOG_STAGE_REMAINS));break;
    default:status(DOLLY_TEXT(VIEW_LOG_SAVE_FAIL));break;
    }
}
static void save_log(void) {
    struct FileRequester *request;
    char path[256];
    const char *drawer,*file;
    int ok;
    request=(struct FileRequester *)AllocAslRequestTags(ASL_FileRequest,
        ASL_FuncFlags,(ULONG)FILF_SAVE,ASLFR_Window,(ULONG)view.window,
        ASLFR_TitleText,(ULONG)DOLLY_TEXT(VIEW_LOG_SAVE_TITLE),
        ASLFR_InitialFile,(ULONG)"dolly-surface-scan.txt",TAG_DONE);
    if(!request) {
        status(DOLLY_TEXT(VIEW_LOG_SAVE_REQUEST_FAIL));
        return;
    }
    if(!AslRequest(request,NULL)) {
        FreeAslRequest(request);
        return;
    }
    drawer=request->fr_Drawer?(const char *)request->fr_Drawer:"";
    file=(const char *)request->fr_File;
    ok=strlen(drawer)<sizeof(path) && file && *file && !strpbrk(file,":/");
    if(ok) {
        strcpy(path,drawer);
        ok=AddPart((STRPTR)path,(STRPTR)file,sizeof(path));
    }
    FreeAslRequest(request);
    if(!ok) {
        status(DOLLY_TEXT(VIEW_LOG_BAD_FILENAME));
        return;
    }
    save_log_file(path);
}

static void load_page(void) {
    view.line_count=view.page?view.page->count:0;
    if(view.line_count) {
        for(ULONG i=0;i<view.line_count;++i)
            dolly_surface_log_line(view.lines[i],&view.page->entries[i],&view.scan->geometry);
    } else {
        snprintf(view.lines[0],sizeof(view.lines[0]),"%s",view.scan->log.omitted?
                 DOLLY_TEXT(VIEW_LOG_EMPTY) : DOLLY_TEXT(VIEW_LOG_NO_ERRORS));
        view.line_count=1;
    }
    snprintf(view.status_text,sizeof(view.status_text),DOLLY_FORMAT(VIEW_LOG_PAGE, "Page %lu  |  %s"),
             view.page_number,view.scan->log.omitted?DOLLY_TEXT(VIEW_LOG_INCOMPLETE):view.outcome);
}
static void show_page(void) {
    load_page();
    view.list_top=0;
    GT_SetGadgetAttrs(view.scroll,view.window,NULL,
        GTSC_Total,scroll_total(),GTSC_Top,view.list_top,TAG_DONE);
    GT_SetGadgetAttrs(view.previous,view.window,NULL,
        GA_Disabled,(ULONG)(!view.page || !view.page->previous),TAG_DONE);
    GT_SetGadgetAttrs(view.next,view.window,NULL,
        GA_Disabled,(ULONG)(!view.page || !view.page->next),TAG_DONE);
    paint_rows(0);
    paint_status(0);
}
static struct Gadget *button(struct Gadget *previous,struct NewGadget *ng,
                             WORD x,UWORD id,const char *label,int disabled) {
    ng->ng_LeftEdge=x;
    ng->ng_GadgetID=id;
    ng->ng_GadgetText=(STRPTR)label;
    return CreateGadget(BUTTON_KIND,previous,ng,GA_Disabled,(ULONG)disabled,TAG_DONE);
}
void dolly_amiga_log_view_close(void) {
    if(view.draw_info)FreeScreenDrawInfo(view.window->WScreen,view.draw_info);
    if(view.window)dolly_amiga_frame_close(view.window);
    if(view.gadgets)FreeGadgets(view.gadgets);
    if(view.visual)FreeVisualInfo(view.visual);
    free(view.lines);
    memset(&view,0,sizeof(view));
}
static WORD minimum_list_height(void) {
    const WORD text_height=2*view.log_row_height+6;
    const WORD rail_height=2*LOG_ARROW_HEIGHT+10;
    return text_height>rail_height?text_height:rail_height;
}
static int layout(void) {
    struct Window *w=view.window;
    struct NewGadget ng={0};
    struct Gadget *last;
    const WORD left=w->BorderLeft+4,top=w->BorderTop+4;
    const WORD width=w->Width-w->BorderRight-4-left;
    const WORD height=w->Height-w->BorderBottom-4-top;
    const WORD row=view.row_height,button_width=view.button_width;
    if(4*button_width+18>width || height-2*row-8<minimum_list_height())return 0;
    if(view.gadgets) {
        RemoveGList(w,view.gadgets,-1);
        FreeGadgets(view.gadgets);
    }
    view.gadgets=view.scroll=view.previous=view.next=NULL;
    view.left=left;view.top=top;view.width=width;
    view.log_width=width-LOG_RAIL_WIDTH-2;
    view.log_height=height-2*row-8;
    view.status_y=top+height-2*row-4;
    view.visible=(ULONG)(view.log_height-6)/view.log_row_height;
    if(view.list_top>last_top())view.list_top=last_top();
    last=CreateContext(&view.gadgets);
    if(!last)return 0;
    ng.ng_VisualInfo=view.visual;
    ng.ng_TextAttr=(view.use_topaz?dolly_amiga_topaz_attr():dolly_amiga_text_attr(0));
    SetFont(w->RPort,log_window_font(0));
    ng.ng_LeftEdge=left+width-LOG_RAIL_WIDTH;
    ng.ng_TopEdge=top;
    ng.ng_Width=LOG_RAIL_WIDTH;
    ng.ng_Height=view.log_height;
    ng.ng_GadgetID=LOG_SCROLL;
    last=CreateGadget(SCROLLER_KIND,last,&ng,PGA_Freedom,LORIENT_VERT,
        GTSC_Arrows,(ULONG)LOG_ARROW_HEIGHT,GA_Immediate,TRUE,GA_RelVerify,TRUE,
        GTSC_Total,scroll_total(),GTSC_Visible,view.visible,GTSC_Top,view.list_top,TAG_DONE);
    if(!last)return 0;
    view.scroll=last;
    ng.ng_TopEdge=top+height-row;
    ng.ng_Height=row;
    ng.ng_Width=button_width;
    last=button(last,&ng,left,LOG_PREVIOUS,DOLLY_TEXT(VIEW_LOG_PREVIOUS),!view.page || !view.page->previous);
    if(!last)return 0;
    view.previous=last;
    last=button(last,&ng,left+button_width+6,LOG_NEXT,DOLLY_TEXT(VIEW_LOG_NEXT),!view.page || !view.page->next);
    if(!last)return 0;
    view.next=last;
    last=button(last,&ng,left+2*(button_width+6),LOG_SAVE,DOLLY_TEXT(VIEW_LOG_SAVE),!AslBase);
    if(!last)return 0;
    last=button(last,&ng,left+width-button_width,LOG_CLOSE,DOLLY_TEXT(VIEW_CLOSE),0);
    if(!last)return 0;
    /* Intuition can retain pixels from the old client in a shrunken border. */
    RefreshWindowFrame(w);
    EraseRect(w->RPort,w->BorderLeft,w->BorderTop,
              w->Width-w->BorderRight-1,w->Height-w->BorderBottom-1);
    AddGList(view.window,view.gadgets,(ULONG)-1,-1,NULL);
    RefreshGList(view.gadgets,view.window,NULL,-1);
    GT_RefreshWindow(view.window,NULL);
    paint_rows(1);
    paint_status(1);
    return 1;
}
int dolly_amiga_log_view_open(struct Screen *screen,const DollySurfaceScan *scan,
                              const char *outcome) {
    const char *const labels[]={DOLLY_TEXT(VIEW_LOG_PREVIOUS),DOLLY_TEXT(VIEW_LOG_NEXT),DOLLY_TEXT(VIEW_LOG_SAVE),DOLLY_TEXT(VIEW_CLOSE)};
    WORD min_w,min_h;
    DollyWindowFit fit={0};
    int use_room=0,use_topaz=0;
    if(!scan)return 0;
    const char *title=scan->salvage_enabled?DOLLY_TEXT(VIEW_SALVAGE_LOG):DOLLY_TEXT(VIEW_LOG_TITLE);
    const WORD max_h=screen->Height-screen->BarHeight-2;
    if(view.window) {
        dolly_amiga_frame_front(view.window);
        return 1;
    }
retry_log_window:
    view.use_topaz=use_topaz;
    view.lines=malloc(DOLLY_LOG_PAGE_SIZE*sizeof(*view.lines));
    if(!view.lines)goto fail;
    view.scan=scan;
    view.outcome=outcome;
    view.page=scan->log.first;
    view.page_number=1;
    view.visual=GetVisualInfo(screen,TAG_DONE);
    if(!view.visual)goto fail;
    view.window=OpenWindowTags(NULL,WA_PubScreen,(ULONG)screen,
        WA_Title,(ULONG)title,
        WA_Top,(ULONG)screen->BarHeight+2,
        WA_Width,(ULONG)(!use_room && screen->Width>600?600:screen->Width),
        WA_Height,(ULONG)(!use_room && max_h>190?190:max_h),
        WA_MinWidth,100UL,WA_MinHeight,80UL,
        WA_MaxWidth,(ULONG)screen->Width,WA_MaxHeight,(ULONG)max_h,
        WA_DragBar,TRUE,DOLLY_WINDOW_FRAME,WA_CloseGadget,TRUE,
        WA_SizeGadget,TRUE,WA_SizeBBottom,TRUE,
        WA_SmartRefresh,TRUE,WA_Activate,TRUE,
        WA_IDCMP,IDCMP_CLOSEWINDOW|IDCMP_REFRESHWINDOW|SCROLLERIDCMP|
                 IDCMP_NEWSIZE|IDCMP_MOUSEBUTTONS,TAG_DONE);
    if(!view.window)goto fail;
    view.draw_info=GetScreenDrawInfo(view.window->WScreen);
    if(!view.draw_info)goto fail;
    view.log_row_height=log_window_font(1)->tf_YSize;
    if(!view.log_row_height)goto fail;
    SetFont(view.window->RPort,log_window_font(0));
    view.row_height=(WORD)(log_window_font(0)->tf_YSize+6);
    view.button_width=76;
    for(unsigned i=0;i<sizeof(labels)/sizeof(labels[0]);++i) {
        const WORD width=TextLength(view.window->RPort,(STRPTR)labels[i],strlen(labels[i]))+20;
        if(width>view.button_width)view.button_width=width;
    }
    min_w=view.window->BorderLeft+view.window->BorderRight+26+4*view.button_width;
    min_h=view.window->BorderTop+view.window->BorderBottom+
          16+2*view.row_height+minimum_list_height();
    if(!dolly_amiga_window_fits(&fit,min_w,min_h,view.window->Width,view.window->Height)) {
        const int room=dolly_amiga_window_fits(&fit,min_w,min_h,screen->Width,max_h);
        if(room && !use_room) {
            use_room=1;
            dolly_amiga_log_view_close();
            goto retry_log_window;
        }
        if(!room && !use_topaz && dolly_amiga_topaz()) {
            use_topaz=use_room=1;
            dolly_amiga_log_view_close();
            goto retry_log_window;
        }
        goto fail;
    }
    if(!WindowLimits(view.window,min_w,min_h,screen->Width,max_h))goto fail;
    load_page();
    if(!layout())goto fail;
    return 1;
fail:
    dolly_amiga_log_view_close();
    dolly_amiga_window_error(NULL,title,&fit,use_topaz);
    return 0;
}
ULONG dolly_amiga_log_view_signal(void) {
    return view.window && view.window->UserPort ? 1UL<<view.window->UserPort->mp_SigBit : 0;
}

void dolly_amiga_log_view_pump(void) {
    struct IntuiMessage *msg;
    if(!view.window)return;
    while((msg=dolly_amiga_frame_message(view.window->UserPort))!=NULL) {
        ULONG cls=msg->Class;
        UWORD code=msg->Code,id=0;
        const WORD x=msg->MouseX,y=msg->MouseY;
        if((cls==IDCMP_GADGETDOWN || cls==IDCMP_GADGETUP) && msg->IAddress)
            id=((struct Gadget *)msg->IAddress)->GadgetID;
        else if(cls==IDCMP_MOUSEMOVE && msg->IAddress==view.scroll)
            id=LOG_SCROLL;
        if(cls==IDCMP_REFRESHWINDOW) {
            GT_BeginRefresh(view.window);
            paint_rows(1);
            paint_status(1);
            GT_EndRefresh(view.window,TRUE);
        }
        GT_ReplyIMsg(msg);
        if(cls==IDCMP_NEWSIZE) {
            if(!layout())dolly_amiga_log_view_close();
            return;
        }
        if(cls==IDCMP_CLOSEWINDOW || id==LOG_CLOSE) {
            dolly_amiga_log_view_close();
            return;
        }
        if(id==LOG_SCROLL) {
            const ULONG top=code>last_top()?last_top():code;
            if(top!=view.list_top) {
                view.list_top=top;
                paint_rows(0);
            }
        } else if(cls==IDCMP_GADGETUP && id==LOG_PREVIOUS && view.page && view.page->previous) {
            view.page=view.page->previous;
            --view.page_number;
            show_page();
        } else if(cls==IDCMP_GADGETUP && id==LOG_NEXT && view.page && view.page->next) {
            view.page=view.page->next;
            ++view.page_number;
            show_page();
        } else if(cls==IDCMP_GADGETUP && id==LOG_SAVE && AslBase) {
            save_log();
        } else if(cls==IDCMP_MOUSEBUTTONS && code==SELECTDOWN) {
            const int row=clicked_row(x,y);
            if(row>=0)status(dolly_amiga_copy_text(view.lines[row])?
                             DOLLY_TEXT(VIEW_COPIED):DOLLY_TEXT(VIEW_COPY_FAILED));
        }
    }
}
