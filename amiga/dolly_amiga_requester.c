#include "dolly_amiga_locale.h"
#include "dolly_amiga_frame.h"
#include "dolly_amiga_fonts.h"
#include "dolly_amiga_requester.h"
#include "dolly_amiga_dialog_style.h"
#include "dolly_amiga_group_frame.h"
#include "dolly_gui_minimum.h"
#include "dolly_amiga_warnings.h"
#include "dolly_amiga_io_settings.h"
#include <devices/timer.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <libraries/gadtools.h>
#include <proto/exec.h>
#include <proto/gadtools.h>
#include <proto/graphics.h>
#include <graphics/text.h>
#include <proto/intuition.h>
#include <stdio.h>
#include <ctype.h>
#include <strings.h>
#include <string.h>
#include <stdlib.h>

static void start_second(struct timerequest *timer) {
    timer->tr_node.io_Command=TR_ADDREQUEST;
    timer->tr_time.tv_secs=1;
    timer->tr_time.tv_micro=0;
    SendIO(&timer->tr_node);
}

/* Encode role words as single tokens so wrapping cannot split a badge. */
static int mark_roles(const char *text,char marked[768]) {
    size_t n=0;
    int quoted=0;
    while(*text) {
        size_t word=0;
        if(!quoted && (!strncmp(text,"**Rename**",10) || !strncmp(text,"**Keep**",8))) {
            if(n+1>=768)return 0;
            int rename=text[2]=='R';
            marked[n++]=rename?3:4;
            text+=rename?10:8;
            continue;
        }
        while(isalnum((unsigned char)text[word]) || text[word]=='_')++word;
        if(*text=='"')quoted=!quoted;
        if(!quoted && ((word==6 && !strncasecmp(text,"source",6)) ||
           (word==11 && !strncasecmp(text,"destination",11)) ||
           (word==6 && !strncasecmp(text,"target",6)))) {
            if(n+1>=768)return 0;
            marked[n++]=tolower((unsigned char)*text)=='s'?1:2;
        } else {
            if(!word)word=1;
            if(n+word>=768)return 0;
            memcpy(marked+n,text,word);
            n+=word;
        }
        text+=word;
    }
    marked[n]=0;
    return 1;
}

static LONG role_text(struct RastPort *rp,const char *text,size_t n,int draw) {
    LONG width=0;
    while(n) {
        const char *span=text;
        size_t length=1,used=1;
        static const char *const bold_words[]={
            "** SOURCE **","** DESTINATION **","Rename","Keep"
        };
        unsigned token=(unsigned char)*text;
        int bold=token>=1u && token<=4u;
        if(bold) {
            span=bold_words[token-1u];
            length=strlen(span);
        } else {
            while(used<n && ((unsigned char)text[used]<1u ||
                            (unsigned char)text[used]>4u))++used;
            length=used;
        }
        SetSoftStyle(rp,bold?FSF_BOLD:0,FSF_BOLD);
        if(draw)Text(rp,(STRPTR)span,(ULONG)length);
        else width+=TextLength(rp,(STRPTR)span,(ULONG)length);
        text+=used;
        n-=used;
    }
    SetSoftStyle(rp,0,FSF_BOLD);
    return width;
}

/* Return the next span without copying the line. */
static const char *wrap_segment(struct RastPort *rp,const char *text,LONG width,
                                int roles,size_t *length) {
    size_t limit=strcspn(text,"\n"),n=limit<96?limit:96;
    while(n && (roles?role_text(rp,text,n,0):TextLength(rp,(STRPTR)text,n))>width)--n;
    if(!n && limit)return NULL;
    if(n<limit) {
        size_t word=n;
        while(word && text[word]!=' ')--word;
        if(word)n=word;
    }
    *length=n;
    text+=n;
    while(*text==' ')++text;
    if(*text=='\n')++text;
    return text;
}

static int wrap_lines_at(struct RastPort *rp,const char *body,LONG width,
                         char lines[][97],size_t *offsets,unsigned *count,unsigned max_lines,int roles) {
    char marked[768];
    const char *text=body;
    if(roles) {
        if(!mark_roles(body,marked))return 0;
        text=marked;
    }
    while(*text) {
        size_t n;
        if(*count>=max_lines)return 0;
        const char *next=wrap_segment(rp,text,width,roles,&n);
        if(!next)return 0;
        if(lines) {
            memcpy(lines[*count],text,n);
            lines[*count][n]=0;
        }
        if(offsets)offsets[*count]=(size_t)(text-(roles?marked:body));
        ++*count;
        text=next;
    }
    return 1;
}

static int wrap_lines(struct RastPort *rp,const char *body,LONG width,
                      char lines[][97],unsigned *count,unsigned max_lines,int roles) {
    return wrap_lines_at(rp,body,width,lines,NULL,count,max_lines,roles);
}

static void paint_body(struct Window *w,const struct DrawInfo *info,
                        const char lines[][97],unsigned count,LONG row,int roles) {
    unsigned i;
    SetDrMd(w->RPort,JAM1);
    SetAPen(w->RPort,info->dri_Pens[TEXTPEN]);
    for(i=0;i<count;++i) {
        Move(w->RPort,w->BorderLeft+6,w->BorderTop+4+w->RPort->TxBaseline+(LONG)i*row);
        if(roles)role_text(w->RPort,lines[i],strlen(lines[i]),1);
        else Text(w->RPort,(STRPTR)lines[i],strlen(lines[i]));
    }
}

struct Gadget *dolly_amiga_dialog_button(struct Gadget *last,APTR visual,
                                       LONG x,LONG y,LONG width,LONG height,
                                       UWORD id,const char *label,int disabled) {
    struct NewGadget ng={(WORD)x,(WORD)y,(WORD)width,(WORD)height,(STRPTR)label,
                         dolly_amiga_text_attr(0),id,0,visual,NULL};
    return CreateGadget(BUTTON_KIND,last,&ng,GA_Disabled,(ULONG)disabled,TAG_DONE);
}

void dolly_amiga_dialog_panel(struct Window *window,APTR visual,
                             LONG x,LONG y,LONG width,LONG height) {
    struct TagItem tags[]={
        {GT_VisualInfo,(ULONG)visual},{GTBB_Recessed,TRUE},{TAG_DONE,0}
    };
    DrawBevelBoxA(window->RPort,x,y,width,height,tags);
}

LONG dolly_amiga_dialog_button_width(struct RastPort *rp,const char *label) {
    return TextLength(rp,(STRPTR)label,strlen(label))+20;
}

static LONG position_message(LONG origin,LONG available,LONG size,LONG low,LONG high) {
    LONG position=origin+(available-size)/2;
    if(high<low)low=0;
    if(high<0)return 0;
    if(position<low)return low;
    return position>high?high:position;
}

static LONG message_left(const struct Window *parent,LONG width) {
    return position_message(parent->LeftEdge+parent->BorderLeft,
        parent->Width-parent->BorderLeft-parent->BorderRight,width,
        0,parent->WScreen->Width-width);
}

static LONG message_top(const struct Window *parent,LONG height) {
    return position_message(parent->TopEdge+parent->BorderTop,
        parent->Height-parent->BorderTop-parent->BorderBottom,height,
        parent->WScreen->BarHeight+2L,parent->WScreen->Height-height);
}

static LONG message_outer_height(const struct Screen *screen,LONG inner,int resize) {
    const LONG font_height=screen->Font?screen->Font->ta_YSize:screen->RastPort.TxHeight;
    const LONG bottom=resize && screen->WBorBottom<16?16:screen->WBorBottom;
    return inner+screen->WBorTop+font_height+1L+bottom;
}

static void position_open_message(struct Window *parent,struct Window *message) {
    const LONG left=message_left(parent,message->Width);
    const LONG top=message_top(parent,message->Height);
    if(left!=message->LeftEdge || top!=message->TopEdge)
        MoveWindow(message,(WORD)(left-message->LeftEdge),(WORD)(top-message->TopEdge));
}

static int run_request(struct Window *parent,const char *title,const char *body,
                       const char *const *buttons,unsigned count,int timed,int destructive,int roles,
                       unsigned long *number) {
    struct MsgPort *port=NULL;
    struct timerequest *timer=NULL;
    struct Window *window=NULL;
    struct Gadget *gadgets=NULL,*last,*choices[3],*clock=NULL,*field=NULL;
    struct NewGadget ng={0};
    struct Screen *screen;
    struct DrawInfo *info=NULL;
    struct RastPort measure;
    APTR visual=NULL;
    int opened=0,pending=0,done=0,result=0;
    unsigned seconds=timed?10u:0u,i,line_count=0,rows;
    LONG row,width,button_width=0,left;
    char (*lines)[97]=NULL,label[40];
    DollyWindowFit fit={0};
    int use_topaz=0,displayed=0;
    struct TextFont *font=dolly_amiga_font(0);
    if(!parent || !body || !*body || !count || count>3)return 0;
    screen=parent->WScreen;
    const LONG outer_x=12+screen->WBorLeft+screen->WBorRight;
    const LONG available_h=(LONG)screen->Height-screen->BarHeight-2;
    width=(LONG)screen->Width-24;
    if(width>screen->Width-outer_x)width=screen->Width-outer_x;
    if(width>580)width=580;
    if(!dolly_amiga_window_fits(&fit,220+outer_x,0,screen->Width,available_h))goto out;
    lines=malloc(18u*sizeof(*lines));
    if(!lines)goto out;
measure_request:
    button_width=0;line_count=0;
    measure=screen->RastPort;
    SetFont(&measure,font);
    row=measure.Font->tf_YSize+4;
    for(i=0;i<count;++i) {
        LONG needed=dolly_amiga_dialog_button_width(&measure,buttons[i]);
        if(needed>button_width)button_width=needed;
    }
    const LONG required_w=(LONG)count*button_width+((LONG)count-1)*6+outer_x;
    int wrapped=wrap_lines(&measure,body,width,lines,&line_count,18,roles);
    if(wrapped && destructive)wrapped=wrap_lines(&measure,DOLLY_TEXT(DIALOG_RISK),
                                            width,lines,&line_count,18,roles);
    rows=line_count+((timed || number)?2u:1u);
    const LONG required_h=message_outer_height(screen,(LONG)rows*row+16,0);
    if(!dolly_amiga_window_fits(&fit,required_w,required_h,screen->Width,available_h) || !wrapped) {
        if(!use_topaz && dolly_amiga_topaz() && font!=dolly_amiga_topaz()) {
            font=dolly_amiga_topaz();
            use_topaz=1;
            goto measure_request;
        }
        goto out;
    }
    if(timed) {
        port=CreateMsgPort();
        if(!port)goto out;
        timer=(struct timerequest *)CreateIORequest(port,sizeof(*timer));
        if(!timer || OpenDevice(TIMERNAME,UNIT_VBLANK,&timer->tr_node,0))goto out;
        opened=1;
    }
    visual=GetVisualInfo(screen,TAG_DONE);
    info=GetScreenDrawInfo(screen);
    if(!visual || !info)goto out;
    window=OpenWindowTags(NULL,WA_PubScreen,(ULONG)screen,
        WA_Title,(ULONG)title,WA_InnerWidth,(ULONG)(width+12),
        WA_InnerHeight,(ULONG)((LONG)rows*row+16),
        WA_Left,(ULONG)message_left(parent,width+12+screen->WBorLeft+screen->WBorRight),
        WA_Top,(ULONG)message_top(parent,message_outer_height(screen,(LONG)rows*row+16,0)),
        WA_Activate,TRUE,WA_CloseGadget,TRUE,WA_DragBar,TRUE,DOLLY_WINDOW_FRAME,WA_SmartRefresh,TRUE,
        WA_IDCMP,IDCMP_GADGETUP|IDCMP_CLOSEWINDOW|IDCMP_RAWKEY|IDCMP_REFRESHWINDOW,TAG_DONE);
    if(!window)goto out;
    position_open_message(parent,window);
    last=CreateContext(&gadgets);
    if(!last)goto out;
    SetFont(window->RPort,font);
    ng.ng_VisualInfo=visual;ng.ng_TextAttr=use_topaz?dolly_amiga_topaz_attr():dolly_amiga_text_attr(0);
    left=window->BorderLeft+6;
    ng.ng_LeftEdge=(WORD)left;ng.ng_Width=(WORD)width;ng.ng_Height=(WORD)row;
    ng.ng_TopEdge=(WORD)(window->BorderTop+7+(LONG)line_count*row);
    if(timed) {
        snprintf(label,sizeof(label),count==3?DOLLY_FORMAT(DIALOG_CHOICES_DELAY, "Choices available in %u s"):DOLLY_FORMAT(DIALOG_PROCEED_DELAY, "Proceed available in %u s"),seconds);
        clock=last=CreateGadget(TEXT_KIND,last,&ng,GTTX_Text,(ULONG)label,TAG_DONE);
        if(!last)goto out;
        ng.ng_TopEdge+=(WORD)(row+2);
    }
    if(number) {
        ng.ng_GadgetID=3;
        field=last=CreateGadget(INTEGER_KIND,last,&ng,GTIN_Number,*number,
                                GTIN_MaxChars,8ul,TAG_DONE);
        if(!last)goto out;
        ng.ng_TopEdge+=(WORD)(row+2);
    }
    ng.ng_Width=(WORD)button_width;
    for(i=0;i<count;++i) {
        ng.ng_LeftEdge=(WORD)(left+(count==1?(width-button_width)/2:
                              (LONG)i*(width-button_width)/(LONG)(count-1)));
        ng.ng_GadgetID=(UWORD)(i+1u);
        ng.ng_GadgetText=(STRPTR)buttons[i];
        choices[i]=last=CreateGadget(BUTTON_KIND,last,&ng,GA_Disabled,(ULONG)(timed && i+1u<count),TAG_DONE);
        if(!last)goto out;
    }
    displayed=1;
    AddGList(window,gadgets,(ULONG)-1,-1,NULL);
    RefreshGList(gadgets,window,NULL,-1);
    GT_RefreshWindow(window,NULL);
    paint_body(window,info,(const char (*)[97])lines,line_count,row,roles);
    if(timed){start_second(timer);pending=1;}
    while(!done) {
        struct IntuiMessage *msg;
        dolly_amiga_frame_wait((1UL<<window->UserPort->mp_SigBit)|(port?(1UL<<port->mp_SigBit):0));
        while((msg=dolly_amiga_frame_message(window->UserPort))!=NULL) {
            ULONG cls=msg->Class;
            UWORD id=cls==IDCMP_GADGETUP && msg->IAddress?
                     ((struct Gadget *)msg->IAddress)->GadgetID:0;
            UWORD code=msg->Code;
            if(cls==IDCMP_REFRESHWINDOW) {
                GT_BeginRefresh(window);
                paint_body(window,info,(const char (*)[97])lines,line_count,row,roles);
                GT_EndRefresh(window,TRUE);
            }
            GT_ReplyIMsg(msg);
            if(done)continue;
            if(cls==IDCMP_CLOSEWINDOW || (cls==IDCMP_RAWKEY && code==0x45))
                done=1;
            else if(id && id<=count && (!seconds || id==count)) {
                result=id==count && count>1?0:id;
                if(result && field) {
                    const struct StringInfo *value=field->SpecialInfo;
                    unsigned long parsed=0;
                    const char *digit=(const char *)value->Buffer;
                    int valid=digit && *digit;
                    for(;valid && *digit;++digit) {
                        if(*digit<'0' || *digit>'9' || parsed>9999999ul)valid=0;
                        else parsed=parsed*10ul+(unsigned long)(*digit-'0');
                    }
                    *number=valid?parsed:0;
                }
                done=1;
            }
        }
        if(!done && pending && CheckIO(&timer->tr_node)) {
            WaitIO(&timer->tr_node);pending=0;
            if(timer->tr_node.io_Error)break;
            --seconds;
            snprintf(label,sizeof(label),count==3?DOLLY_FORMAT(DIALOG_CHOICES_DELAY, "Choices available in %u s"):DOLLY_FORMAT(DIALOG_PROCEED_DELAY, "Proceed available in %u s"),seconds);
            GT_SetGadgetAttrs(clock,window,NULL,GTTX_Text,(ULONG)label,TAG_DONE);
            if(seconds) {
                start_second(timer);pending=1;
            } else for(i=0;i+1u<count;++i)
                GT_SetGadgetAttrs(choices[i],window,NULL,GA_Disabled,FALSE,TAG_DONE);
        }
    }
out:
    if(pending) {
        if(!CheckIO(&timer->tr_node))AbortIO(&timer->tr_node);
        WaitIO(&timer->tr_node);
    }
    if(opened)CloseDevice(&timer->tr_node);
    if(timer)DeleteIORequest(&timer->tr_node);
    if(port)DeleteMsgPort(port);
    if(window)dolly_amiga_frame_close(window);
    if(gadgets)FreeGadgets(gadgets);
    if(info)FreeScreenDrawInfo(screen,info);
    if(visual)FreeVisualInfo(visual);
    free(lines);
    if(!displayed)dolly_amiga_window_error(parent,title,&fit,use_topaz);
    return result;
}

int dolly_amiga_warning_request(struct Window *parent,const char *title,const char *body,
                               const char *const *buttons,unsigned count,int timed,int destructive) {
    return run_request(parent,title,body,buttons,count,timed,destructive,1,NULL);
}

#ifdef DOLLY_QA_SHAPESHIFTER_RESIZE
int dolly_amiga_number_request(struct Window *parent,const char *title,const char *body,
                               unsigned long *number) {
    const char *const buttons[]={DOLLY_TEXT(DIALOG_CONTINUE),DOLLY_TEXT(CANCEL)};
    return number && run_request(parent,title,body,buttons,2u,0,0,0,number);
}
#endif

/* Plain, application-owned messages: fit the copy and the action row to
 * the interface font. Keep Warning and its safety UI on a separate path. */
enum { MSG_PAD_X=10, MSG_PAD_Y=8, MSG_GAP=8, MSG_LIST=10, MSG_RAIL=16, MSG_LIST_EXTRAS=MSG_RAIL+12,
       MSG_INITIAL_ROWS=12 };

static LONG message_button_x(LONG left,LONG inner,LONG w,unsigned count,unsigned i) {
    return left+(LONG)i*w+((LONG)(i+1u)*(inner-(LONG)count*w))/(LONG)(count+1u);
}

static unsigned message_columns(LONG limit,LONG w,unsigned count) {
    while(count && (LONG)count*w+(LONG)(count+1u)*MSG_GAP>limit)--count;
    return count;
}

static void paint_message(struct Window *w,const struct DrawInfo *info,
                          const char lines[][97],unsigned count,LONG row) {
    struct RastPort *rp=w->RPort;
    const LONG top=w->BorderTop+MSG_PAD_Y;
    const LONG left=w->BorderLeft+MSG_PAD_X;
    SetDrMd(rp,JAM1);
    SetAPen(rp,info->dri_Pens[BACKGROUNDPEN]);
    RectFill(rp,left,top,w->Width-w->BorderRight-MSG_PAD_X-1,top+(LONG)count*row-1);
    SetAPen(rp,info->dri_Pens[TEXTPEN]);
    for(unsigned i=0;i<count;++i) {
        const char *line=lines[i];
        Move(rp,left,top+rp->TxBaseline+(LONG)i*row);
        Text(rp,(STRPTR)line,strlen(line));
    }
}

static LONG message_controls_height(unsigned count,unsigned columns,LONG button_height) {
    return 2*MSG_PAD_Y+(LONG)((count+columns-1u)/columns)*(MSG_GAP+button_height);
}

static int message_controls(struct Window *w,APTR visual,struct Gadget **gadgets,
                            struct Gadget **listview,struct List *labels,
                            const char *const *buttons,unsigned count,LONG button_width,
                            LONG button_height,LONG body_height,ULONG list_top,const struct TextAttr *attr) {
    const LONG inner=w->Width-w->BorderLeft-w->BorderRight;
    const unsigned columns=message_columns(inner,button_width,count);
    struct Gadget *g=CreateContext(gadgets);
    if(!g || !columns)return 0;
    LONG y=w->BorderTop+MSG_PAD_Y+body_height+MSG_GAP;
    if(labels) {
        struct NewGadget list={(WORD)(w->BorderLeft+MSG_PAD_X),
            (WORD)(w->BorderTop+MSG_PAD_Y),(WORD)(inner-2*MSG_PAD_X),(WORD)body_height,
            NULL,attr,MSG_LIST,0,visual,NULL};
        *listview=g=CreateGadget(LISTVIEW_KIND,g,&list,
                                 GTLV_Labels,(ULONG)labels,GTLV_ReadOnly,TRUE,
                                 GTLV_ScrollWidth,(ULONG)MSG_RAIL,GTLV_Top,list_top,TAG_DONE);
        if(!g)return 0;
    }
    for(unsigned i=0;i<count;) {
        const unsigned row_count=count-i<columns?count-i:columns;
        for(unsigned j=0;j<row_count;++j,++i) {
            struct NewGadget ng={(WORD)message_button_x(w->BorderLeft,inner,button_width,row_count,j),
                (WORD)y,(WORD)button_width,(WORD)button_height,(STRPTR)buttons[i],attr,(UWORD)(i+1u),0,visual,NULL};
            g=CreateGadget(BUTTON_KIND,g,&ng,TAG_DONE);
            if(!g)return 0;
        }
        y+=button_height+MSG_GAP;
    }
    AddGList(w,*gadgets,(ULONG)-1,-1,NULL);
    RefreshGList(*gadgets,w,NULL,-1);
    GT_RefreshWindow(w,NULL);
    return 1;
}

static int message_request(struct Window *parent,const char *title,const char *body,
                           const char *first,const char *second,const char *third) {
    const char *buttons[]={first,second,third};
    const unsigned count=third?3u:second?2u:1u;
    struct Window *w=NULL;
    struct Gadget *gadgets=NULL,*listview=NULL;
    struct List labels={0};
    size_t *offsets=NULL;
    struct Node *nodes=NULL;
    struct DrawInfo *info=NULL;
    APTR visual=NULL;
    char (*lines)[97]=NULL;
    unsigned total=0,visible;
    int done=0,result=0,scroll=0,displayed=0,tried=0;
    DollyWindowFit fit={0};
    struct TextFont *font=dolly_amiga_font(0);
    LONG layout_width=0,layout_height=0;
    size_t anchor=0;
    if(!parent || !body || !*body)return 0;
    struct Screen *screen=parent->WScreen;
    struct RastPort measure=screen->RastPort;
    const LONG outer_x=screen->WBorLeft+screen->WBorRight;
    const LONG top=screen->BarHeight+2L;
    const LONG title_height=screen->Font?screen->Font->ta_YSize:measure.TxHeight;
    const LONG outer_y=screen->WBorTop+title_height+1L+screen->WBorBottom;
    const LONG max_width=screen->Width-outer_x-4L;
    LONG max_height;
    LONG inner=0,title_width=0,button_width=0;
    /* Allow for Close, Depth, and optional Iconify/Zoom in the title bar. */
    if(title)title_width=TextLength(&measure,(STRPTR)title,strlen(title))+96;
measure_long_request:
    button_width=0;total=0;scroll=0;
    max_height=screen->Height-top-outer_y-2L;
    SetFont(&measure,font);
    const LONG row=measure.TxHeight+2L;
    const LONG button_height=dolly_amiga_group_gadget_height(measure.Font);
    unsigned columns;
    for(unsigned i=0;i<count;++i) {
        if(!buttons[i])goto out;
        const LONG needed=dolly_amiga_dialog_button_width(&measure,buttons[i]);
        if(needed>button_width)button_width=needed;
    }
    const LONG min_button=(LONG)dolly_gui_progress_button_width(0);
    if(button_width<min_button)button_width=min_button;
    columns=message_columns(max_width,button_width,count);
    if(!columns) {
        (void)dolly_amiga_window_fits(&fit,button_width+2*MSG_GAP+outer_x+4,0,screen->Width,screen->Height-top);
        goto retry_long_request;
    }
    inner=(LONG)columns*button_width+(LONG)(columns+1u)*MSG_GAP;
    const LONG base_height=message_controls_height(count,columns,button_height);
    if(!dolly_amiga_window_fits(&fit,inner+outer_x,base_height+row+outer_y+2,
                               screen->Width,screen->Height-top))goto retry_long_request;
    if(title_width>inner)inner=title_width;
    for(const char *p=body;*p;) {
        const size_t n=strcspn(p,"\n");
        if(n>255u) {inner=max_width;break;}
        const LONG needed=TextLength(&measure,(STRPTR)p,n)+2*MSG_PAD_X;
        if(needed>inner)inner=needed;
        p+=n+(p[n]=='\n');
    }
    if(inner>max_width)inner=max_width;
    if(inner<=2*MSG_PAD_X)goto out;
    if(!wrap_lines(&measure,body,inner-2*MSG_PAD_X,NULL,&total,768,0))goto out;
    visible=(unsigned)((max_height-base_height)/row);
    if(total>visible) {
        scroll=1;
        inner=inner>max_width-MSG_LIST_EXTRAS?max_width:inner+MSG_LIST_EXTRAS;
        total=0;
        if(!wrap_lines(&measure,body,inner-2*MSG_PAD_X-MSG_LIST_EXTRAS,NULL,&total,768,0))goto out;
    }
    if(scroll) {
        /* Reserve room for the bottom sizing border on first open. After
         * opening, derive all limits and layout from the actual borders. */
        const LONG bottom_reserve=screen->WBorBottom<16?16-screen->WBorBottom:0;
        max_height-=bottom_reserve;
        if(max_height<base_height+row) {
            (void)dolly_amiga_window_fits(&fit,inner+outer_x,base_height+row+outer_y+2+bottom_reserve,
                                         screen->Width,screen->Height-top);
            goto retry_long_request;
        }
        visible=(unsigned)((max_height-base_height)/row);
        if(visible>MSG_INITIAL_ROWS)visible=MSG_INITIAL_ROWS;
    }
    if(visible>total)visible=total;
    if(!total || !visible)goto out;
    const LONG height=base_height+(LONG)visible*row;
    const LONG min_inner=inner<280?inner:280;
    const LONG button_min=(LONG)columns*button_width+(LONG)(columns+1u)*MSG_GAP;
    const LONG min_width=min_inner>button_min?min_inner:button_min;
    info=GetScreenDrawInfo(screen);
    visual=GetVisualInfo(screen,TAG_DONE);
    if(!info || !visual)goto out;
    /* Fix the alternate size at open time: later WindowLimits does not
     * replace the default zoom rectangle Intuition cached while opening. */
    WORD zoom_box[4]={0,(WORD)top,screen->Width,(WORD)(screen->Height-top)};
    w=OpenWindowTags(NULL,WA_PubScreen,(ULONG)screen,
        WA_Title,(ULONG)title,WA_InnerWidth,(ULONG)inner,WA_InnerHeight,(ULONG)height,
        WA_Left,(ULONG)message_left(parent,inner+outer_x),
        WA_Top,(ULONG)message_top(parent,message_outer_height(screen,height,scroll)),
        WA_Activate,TRUE,WA_CloseGadget,TRUE,WA_DragBar,TRUE,DOLLY_WINDOW_FRAME,WA_SmartRefresh,TRUE,
        WA_SizeGadget,(ULONG)scroll,WA_SizeBBottom,(ULONG)scroll,
        scroll?WA_Zoom:TAG_IGNORE,(ULONG)zoom_box,
        WA_IDCMP,(scroll?LISTVIEWIDCMP|IDCMP_NEWSIZE|IDCMP_SIZEVERIFY:BUTTONIDCMP)|
                 IDCMP_CLOSEWINDOW|IDCMP_RAWKEY|IDCMP_REFRESHWINDOW,TAG_DONE);
    if(!w)goto out;
    position_open_message(parent,w);
    SetFont(w->RPort,font);
    if(scroll) {
        const LONG min_body=visible<3?visible:3;
        const LONG min_height=base_height+min_body*row+w->BorderTop+w->BorderBottom;
        if(!WindowLimits(w,min_width+w->BorderLeft+w->BorderRight,min_height,
                         screen->Width,screen->Height-top))goto out;
    }
    int rebuild=1,detached=0;
    while(!done) {
        struct IntuiMessage *msg;
        if(rebuild) {
            ULONG item=0,top_item=0;
            LONG body_height=(LONG)visible*row;
            if(scroll) {
                inner=w->Width-w->BorderLeft-w->BorderRight;
                columns=message_columns(inner,button_width,count);
                if(!columns)goto out;
                body_height=w->Height-w->BorderTop-w->BorderBottom-
                            message_controls_height(count,columns,button_height);
                if(body_height<row)goto out;
                if(!detached && listview && GadToolsBase->lib_Version>=39 &&
                   GT_GetGadgetAttrs(listview,w,NULL,GTLV_Top,(ULONG)&item,TAG_DONE)==1 &&
                   item<total)anchor=offsets[item];
            }
            if(gadgets) {
                if(!detached)RemoveGList(w,gadgets,-1);
                FreeGadgets(gadgets);
                gadgets=NULL;
                listview=NULL;
            }
            free(nodes);nodes=NULL;
            free(lines);lines=NULL;
            free(offsets);offsets=NULL;
            const LONG text_width=inner-2*MSG_PAD_X-(scroll?MSG_LIST_EXTRAS:0);
            total=0;
            if(!wrap_lines(&measure,body,text_width,NULL,&total,768,0) || !total)goto out;
            lines=malloc(total*sizeof(*lines));
            if(!lines)goto out;
            if(scroll) {
                offsets=malloc(total*sizeof(*offsets));
                nodes=calloc(total,sizeof(*nodes));
                if(!offsets || !nodes)goto out;
            }
            unsigned filled=0;
            if(!wrap_lines_at(&measure,body,text_width,lines,offsets,&filled,total,0))goto out;
            if(scroll) {
                memset(&labels,0,sizeof(labels));
                labels.lh_Head=(struct Node *)&labels.lh_Tail;
                labels.lh_TailPred=(struct Node *)&labels.lh_Head;
                for(unsigned i=0;i<total;++i) {
                    nodes[i].ln_Name=lines[i];
                    AddTail(&labels,&nodes[i]);
                    if(offsets[i]<=anchor)top_item=i;
                }
                /* Repaint the frame as well as the resized content area. */
                RefreshWindowFrame(w);
                SetDrMd(w->RPort,JAM1);
                SetAPen(w->RPort,info->dri_Pens[BACKGROUNDPEN]);
                RectFill(w->RPort,w->BorderLeft,w->BorderTop,
                         w->Width-w->BorderRight-1,w->Height-w->BorderBottom-1);
            }
            if(!message_controls(w,visual,&gadgets,&listview,scroll?&labels:NULL,
                                 buttons,count,button_width,button_height,body_height,top_item,
                                 tried?dolly_amiga_topaz_attr():dolly_amiga_text_attr(0)))goto out;
            displayed=1;
            if(!scroll)paint_message(w,info,(const char (*)[97])lines,total,row);
            layout_width=w->Width;
            layout_height=w->Height;
            rebuild=0;
            detached=0;
        }
        dolly_amiga_frame_wait_port(w->UserPort);
        while(!done && (msg=dolly_amiga_frame_message(w->UserPort))!=NULL) {
            const ULONG cls=msg->Class;
            const UWORD code=msg->Code;
            const UWORD id=cls==IDCMP_GADGETUP && msg->IAddress?
                ((struct Gadget *)msg->IAddress)->GadgetID:0;
            if(cls==IDCMP_SIZEVERIFY && scroll && gadgets && !detached) {
                ULONG item=0;
                if(listview && GadToolsBase->lib_Version>=39 &&
                   GT_GetGadgetAttrs(listview,w,NULL,GTLV_Top,(ULONG)&item,TAG_DONE)==1 &&
                   item<total)anchor=offsets[item];
                /* Intuition would otherwise redraw the old-height list over
                 * its new bottom border during interactive shrinking. */
                RemoveGList(w,gadgets,-1);
                detached=1;
            }
            if(cls==IDCMP_REFRESHWINDOW) {
                GT_BeginRefresh(w);
                if(!scroll)paint_message(w,info,(const char (*)[97])lines,total,row);
                GT_EndRefresh(w,TRUE);
            }
            GT_ReplyIMsg(msg);
            if(cls==IDCMP_CLOSEWINDOW || (cls==IDCMP_RAWKEY && code==0x45))done=1;
            else if(cls==IDCMP_NEWSIZE && scroll &&
                    (detached || w->Width!=layout_width || w->Height!=layout_height))rebuild=1;
            else if(!detached && !rebuild && id && id<=count) {
                result=id==count && count>1?0:id;
                done=1;
            }
        }
    }
    goto out;
retry_long_request:
    if(!tried && dolly_amiga_topaz() && font!=dolly_amiga_topaz()) {
        tried=1;
        font=dolly_amiga_topaz();
        goto measure_long_request;
    }
out:
    if(w)dolly_amiga_frame_close(w);
    if(gadgets)FreeGadgets(gadgets);
    if(visual)FreeVisualInfo(visual);
    if(info)FreeScreenDrawInfo(screen,info);
    free(nodes);
    free(lines);
    free(offsets);
    if(!displayed)dolly_amiga_window_error(parent,title,&fit,tried);
    return result;
}

const char dolly_amiga_unformat_write_unavailable[]=
    "Writing Unformat to this disk is disabled. Dolly cannot yet confirm "
    "that the rebuilt filesystem would be safely written before restoring its DosType.";

void dolly_amiga_unformat_refusal_request(struct Window *parent,const char *reason) {
    char body[430];
    if(!parent || !reason || !*reason)return;
    if(reason==dolly_amiga_unformat_write_unavailable)reason=DOLLY_TEXT(DIALOG_UNFORMAT_NO_WRITE);
    snprintf(body,sizeof(body),DOLLY_FORMAT(DIALOG_NO_SECTORS, "%s\n\nNo sectors were written."),reason);
    dolly_amiga_easy_request(parent,DOLLY_TEXT(DIALOG_UNFORMAT_BLOCK),body,"OK",NULL,NULL);
}

int dolly_amiga_easy_request(struct Window *parent,const char *title,const char *body,
                            const char *first,const char *second,const char *third) {
    const char *buttons[]={first,second,third};
    const unsigned count=third?3u:second?2u:1u;
    struct EasyStruct request={sizeof(request),0,(STRPTR)title,(STRPTR)"%s",NULL};
    char labels[128],formatted[768],wrapped[18][97];
    struct TextFont *screen_font=NULL;
    ULONG args[]={(ULONG)formatted};
    unsigned lines=0;
    LONG widest=0;
    size_t used=0;
    if(!parent || !body || !*body)return 0;
    struct Screen *screen=parent->WScreen;
    struct RastPort measure=screen->RastPort;
    if(screen->Font)screen_font=OpenFont(screen->Font);
    if(screen_font)SetFont(&measure,screen_font);
    if(!measure.Font || !wrap_lines(&measure,body,screen->Width-64L,wrapped,&lines,18,0))
        goto fallback;
    if(lines*(measure.TxHeight+4u)+56u>(unsigned)(screen->Height-screen->BarHeight))
        goto fallback;
    for(unsigned i=0;i<lines;++i) {
        const size_t bytes=strlen(wrapped[i]);
        if(used+bytes+2>sizeof(formatted))goto fallback;
        if(i)formatted[used++]='\n';
        memcpy(formatted+used,wrapped[i],bytes);
        used+=bytes;
    }
    formatted[used]=0;
    used=0;
    for(unsigned i=0;i<count;++i) {
        const char *label=buttons[i];
        if(!label || strpbrk(label,"|%\n"))goto fallback;
        const size_t bytes=strlen(label);
        if(used+bytes+2>sizeof(labels))goto fallback;
        if(i)labels[used++]='|';
        memcpy(labels+used,label,bytes);
        used+=bytes;
        const LONG width=dolly_amiga_dialog_button_width(&measure,label);
        if(width>widest)widest=width;
    }
    if(widest*(LONG)count+48L>screen->Width)goto fallback;
    labels[used]=0;
    request.es_GadgetFormat=(STRPTR)labels;
    if(screen_font){CloseFont(screen_font);screen_font=NULL;}
    struct Window *window=BuildEasyRequestArgs(parent,&request,0,args);
    if(!window)goto fallback;
    /* The autodoc allows a boolean instead of a window on failure.
     * Do not interpret that sentinel as approval of a Dolly action. */
    if((ULONG)window==1UL)return 0;
    /* EasyStruct has no position fields. Move the native window once
     * BuildEasyRequestArgs has supplied its actual outer dimensions. */
    if(dolly_amiga_center_intuition_requesters())position_open_message(parent,window);
    LONG result;
    do result=SysReqHandler(window,NULL,TRUE); while(result==-2);
    FreeSysRequest(window);
    /* The sole native OK is numbered zero, but Dolly callers expect one. */
    return result<0?0:count==1u?1:(int)result;
fallback:
    if(screen_font)CloseFont(screen_font);
    /* Oversized native notices use a plain Dolly window, without warning badges. */
    return message_request(parent,title,body,first,second,third);
}

void dolly_warnings_clear(DollyWarnings *warnings) {
    DollyWarning **items=warnings->choices?warnings->choices:warnings->items;
    unsigned i;
    if(warnings->retained_window)dolly_amiga_frame_close(warnings->retained_window);
    warnings->retained_window=NULL;
    for(i=0;i<warnings->count;++i) {
        free(items[i]);
    }
    warnings->count=0;
}

/* Keep the earlier decisions visible, plus just the branch selected here.
 * The review detaches its gadgets before we release the other choice rows. */
int dolly_warnings_choose_and_keep(struct Window *parent,DollyWarnings *review,unsigned first) {
    DollyWarning **items=review->choices?review->choices:review->items;
    for(unsigned i=0;i<first;++i)items[i]->confirmed=1;
    review->action_all=NULL;
    review->alternate_all=NULL;
    review->select_one=1;
    review->keep_window=1;
    int picked=dolly_warnings_review(parent,review);
    if(picked<=(int)first || (unsigned)picked>review->count)return 0;
    DollyWarning *selected=items[picked-1];
    selected->confirmed=1;
    for(unsigned i=first;i<review->count;++i)if(items[i]!=selected) {
        free(items[i]);
    }
    items[first]=selected;
    review->count=first+1u;
    return picked-(int)first;
}

/* Keep the already reviewed choice rows at the front. Destination
 * checks retain their original order and have not yet been approved. */
int dolly_warnings_prepend_kept(DollyWarnings *pending,DollyWarnings *review) {
    DollyWarning **items=review->choices?review->choices:review->items;
    DollyWarning **destination=pending->choices?pending->choices:pending->items;
    const unsigned capacity=pending->choices?pending->choice_capacity:DOLLY_WARNING_MAX;
    if(!review->retained_window)return 1;
    if(pending->retained_window || pending->count>capacity ||
       review->count>capacity-pending->count)return 0;
    memmove(destination+review->count,destination,
            pending->count*sizeof(*destination));
    for(unsigned i=0;i<review->count;++i) {
        items[i]->confirmed=1;
        destination[i]=items[i];
    }
    pending->count+=review->count;
    pending->retained_window=review->retained_window;
    pending->retained_split=review->retained_split;
    review->count=0;
    review->retained_window=NULL;
    return 1;
}

DollyWarning *dolly_warning_add_reserved(DollyWarnings *warnings,const char *title,
                                        const char *details,const char *button,size_t room) {
    DollyWarning **items=warnings->choices?warnings->choices:warnings->items;
    const unsigned capacity=warnings->choices?warnings->choice_capacity:DOLLY_WARNING_MAX;
    if(warnings->count>=capacity)return NULL;
    const size_t bytes=strlen(details)+1u;
    if(room<bytes)room=bytes;
    const size_t title_bytes=strlen(title)+1u;
    if(title_bytes>SIZE_MAX-sizeof(DollyWarning) ||
       room>SIZE_MAX-sizeof(DollyWarning)-title_bytes)return NULL;
    DollyWarning *warning=malloc(sizeof(*warning)+room+title_bytes);
    if(!warning)return NULL;
    *warning=(DollyWarning){0};
    warning->text=(char *)(warning+1);
    memcpy(warning->text,details,bytes);
    warning->title=memcpy(warning->text+room,title,title_bytes);
    warning->node.ln_Name=warning->row;
    warning->button=button;
    items[warnings->count++]=warning;
    return warning;
}

DollyWarning *dolly_warning_add(DollyWarnings *warnings,const char *title,
                               const char *details,const char *button) {
    return dolly_warning_add_reserved(warnings,title,details,button,0);
}

enum { WARN_LIST=1,WARN_ACTION,WARN_SETTINGS,WARN_SCROLL,WARN_CANCEL,WARN_KEEP,WARN_MOUNT, WARN_SAVE_RESTORE,WARN_SELECT_RESTORE,WARN_ALTERNATE_ALL,WARN_ALTERNATE_CYCLE };
enum { WARN_MOUNT_WIDTH=26, WARN_LIST_TEXT_INSET=10, WARN_LIST_SCROLL_WIDTH=16,
       WARN_MARKED_BODY=768, WARN_SPLIT_BAND=6, WARN_SPLIT_AXIS=4, WARN_SCROLL_WIDTH=16, WARN_REVIEW_PAD=5, WARN_FOOTER_ROW_GAP=4,
       WARN_SCROLL_ARROW_HEIGHT=8 };
#define mount_label DOLLY_TEXT(DIALOG_MOUNT)
#define restore_label DOLLY_TEXT(DIALOG_SAVE_RESTORE)
#define restore_pick DOLLY_TEXT(DIALOG_SELECT_FILE)
typedef struct WarningView {
    struct Window *window;
    int use_topaz;
    struct DrawInfo *info;
    struct Gadget *gadgets,*action,*settings,*scroll,*list;
    struct List labels;
    APTR visual;
    LONG x,y,width,height,list_slot_height,row,button_y,list_min,detail_min,body_bottom,footer_min;
    unsigned footer_extras,footer_extras_max;
    unsigned selected,first_line,visible_lines,linked_warnings;
    LONG split_per_mille,drag_x,drag_offset;
    int dragging,guide,retain_top,retain_detail,scroll_held,detached,detached_has_top;
    ULONG detached_top;
    unsigned remaining,alternate_option;
    char timed_label[128];
    int mount_checked,restore_checked;
} WarningView;

static struct Gadget *warning_button(WarningView *v,struct Gadget *last,UWORD id,
                                    LONG x,LONG y,LONG width,const char *label,int disabled) {
    struct NewGadget ng={(WORD)x,(WORD)y,(WORD)width,(WORD)v->row,(STRPTR)label,
        v->use_topaz?dolly_amiga_topaz_attr():dolly_amiga_text_attr(0),id,0,v->visual,NULL};
    return CreateGadget(BUTTON_KIND,last,&ng,GA_Disabled,(ULONG)disabled,TAG_DONE);
}

static LONG warning_cycle_width(struct RastPort *rp,const DollyWarningCycle *cycle) {
    LONG a=TextLength(rp,(STRPTR)cycle->labels[0],strlen(cycle->labels[0]));
    LONG b=TextLength(rp,(STRPTR)cycle->labels[1],strlen(cycle->labels[1]));
    return (a>b?a:b)+34;
}

static LONG warning_cycle_label_width(struct RastPort *rp,const DollyWarningCycle *cycle) {
    return TextLength(rp,(STRPTR)cycle->label,strlen(cycle->label))+10;
}

/* GadTools scroll arrows occupy 16 px. Reserve another 10 px for
 * border, inset and glyph bearing. Match the font used by the list. */
static LONG warning_caption_width(const WarningView *v) {
    return v->x-v->window->BorderLeft-14-WARN_LIST_SCROLL_WIDTH-WARN_LIST_TEXT_INSET;
}

/* Return true if the complete caption must also be shown on the right. */
static int warning_caption(struct RastPort *rp,const DollyWarning *warning,
                           LONG width,char *out) {
    const char *title=warning->title;
    const size_t bytes=strlen(title);
    char caption[sizeof(warning->row)];
    if(bytes<sizeof(caption) && TextLength(rp,(STRPTR)title,bytes)<=width) {
        if(out)memcpy(out,title,bytes+1u);
        return 0;
    }
    size_t n=bytes<sizeof(caption)-4u?bytes:sizeof(caption)-4u;
    memcpy(caption,title,n);
    for(;;) {
        memcpy(caption+n,"...",4);
        if(TextLength(rp,(STRPTR)caption,n+3u)<=width)break;
        if(!n) {
            /* The complete title is still shown in the detail pane. */
            caption[0]=0;
            break;
        }
        --n;
    }
    if(out)memcpy(out,caption,strlen(caption)+1u);
    return 1;
}

static int warning_controls(WarningView *v,DollyWarnings *warnings,const DollyWarning *warning,
                            unsigned remaining,int can_act) {
    unsigned i;
    DollyWarning **items=warnings->choices?warnings->choices:warnings->items;
    struct Gadget *last;
    struct NewGadget ng={0};
    LONG left=v->window->BorderLeft+6;
    const int information=warnings->information_only;
    const DollyWarningCycle *cycle=!information?warnings->alternate_cycle:NULL;
    const char *button=warnings->action_all?warnings->action_all:
                       warning->button?warning->button:DOLLY_TEXT(DIALOG_PROCEED);
    LONG action_width=information?0:TextLength(v->window->RPort,(STRPTR)button,strlen(button))+14;
    if(!information && (warnings->action_all?warnings->action_all_delay:warning->delay_seconds)) {
        if(remaining) {
            snprintf(v->timed_label,sizeof(v->timed_label),"%s (%u)",button,remaining);
            button=v->timed_label;
        }
        char delay[16];
        snprintf(delay,sizeof(delay)," (%u)",warnings->action_all?
                 warnings->action_all_delay:warning->delay_seconds);
        action_width+=TextLength(v->window->RPort,(STRPTR)delay,strlen(delay));
    }
    const int whole_alternate=warnings->action_all && warnings->alternate_all;
    const char *alternate=information?NULL:whole_alternate?warnings->alternate_all:
        !warnings->action_all && warning->can_keep?DOLLY_TEXT(DIALOG_KEEP):warning->settings?DOLLY_TEXT(SETTINGS):NULL;
    LONG alternate_width=alternate && !warning->confirmed?
                         TextLength(v->window->RPort,(STRPTR)alternate,strlen(alternate))+14:0;
    const LONG cycle_extra=cycle && alternate_width?warning_cycle_width(v->window->RPort,cycle)+
                          warning_cycle_label_width(v->window->RPort,cycle)+6:0;
    const char *close_label=information?DOLLY_TEXT(DIALOG_CLOSE):DOLLY_TEXT(CANCEL);
    LONG cancel_width=TextLength(v->window->RPort,(STRPTR)close_label,strlen(close_label))+20;
    ULONG list_top=v->detached?v->detached_top:0;
    int use_top=v->retain_top && (v->detached?v->detached_has_top:
        v->list && GadToolsBase->lib_Version>=39 &&
        GT_GetGadgetAttrs(v->list,v->window,NULL,GTLV_Top,(ULONG)&list_top,TAG_DONE)==1);
    v->retain_top=0;
    v->list=NULL;
    if(v->gadgets) {
        if(!v->detached)RemoveGList(v->window,v->gadgets,-1);
        FreeGadgets(v->gadgets);
        v->gadgets=NULL;
    }
    if(v->detached) {
        RefreshWindowFrame(v->window);
        v->detached=v->detached_has_top=0;
    }
    /* GadTools must release the old list before nodes are appended. */
    while(v->linked_warnings<warnings->count) {
        AddTail(&v->labels,&items[v->linked_warnings]->node);
        ++v->linked_warnings;
    }
    for(i=0;i<warnings->count;++i)
        (void)warning_caption(v->window->RPort,items[i],warning_caption_width(v),items[i]->row);
    last=CreateContext(&v->gadgets);
    const LONG cancel_x=v->x+v->width-cancel_width;
    if(!last || left+action_width+alternate_width+cycle_extra+
        (alternate_width?6:0)+8>cancel_x)return 0;
    ng.ng_LeftEdge=(WORD)left;
    ng.ng_TopEdge=(WORD)v->y;
    ng.ng_Width=(WORD)(v->x-left-WARN_SPLIT_BAND);
    /* Optional footer rows belong only to the selected warning. Recover
     * their space for the text when the row has no extra controls. */
    v->footer_extras=(unsigned)(warnings->mount_destination && warning==warnings->mount_summary)+
                     (unsigned)(warnings->select_restore_file && warning==warnings->restore_summary);
    v->list_slot_height=v->button_y-v->y-WARN_REVIEW_PAD-
                  (LONG)v->footer_extras*(v->row+WARN_FOOTER_ROW_GAP);
    ng.ng_Height=(WORD)v->list_slot_height;
    ng.ng_GadgetID=WARN_LIST;
    ng.ng_VisualInfo=v->visual;
    ng.ng_TextAttr=v->use_topaz?dolly_amiga_topaz_attr():dolly_amiga_text_attr(0);
    v->list=last=CreateGadget(LISTVIEW_KIND,last,&ng,GTLV_Labels,(ULONG)&v->labels,
                                GTLV_ShowSelected,0UL,GTLV_Selected,(ULONG)v->selected,
                                use_top?GTLV_Top:GTLV_MakeVisible,
                                use_top?list_top:(ULONG)v->selected,TAG_DONE);
    if(!last)return 0;
    /* GadTools rounds a ListView down to complete font rows. Use the
     * bottom of its generated gadget group, including the scroll rail,
     * rather than guessing the library's row and border sizes. */
    LONG drawn_height=0;
    for(const struct Gadget *g=v->gadgets->NextGadget;g;g=g->NextGadget) {
        const LONG bottom=(LONG)g->TopEdge+g->Height-v->y;
        if(bottom>drawn_height && bottom<=v->list_slot_height)drawn_height=bottom;
    }
    v->height=drawn_height?drawn_height:v->list_slot_height;
    const LONG extra_y=v->button_y-(LONG)v->footer_extras*(v->row+WARN_FOOTER_ROW_GAP);
    v->action=NULL;
    v->settings=NULL;
    if(!information) {
        v->action=last=warning_button(v,last,WARN_ACTION,left,v->button_y,action_width,button,!can_act);
        if(!last)return 0;
    }
    if(alternate_width) {
        v->settings=last=warning_button(v,last,whole_alternate?WARN_ALTERNATE_ALL:
                                       !warnings->action_all && warning->can_keep?WARN_KEEP:WARN_SETTINGS,
                                       left+6+action_width,v->button_y,alternate_width,alternate,
                                       !can_act || (cycle && !(cycle->eligible&(1u<<v->alternate_option))));
        if(!last)return 0;
    }
    if(cycle && alternate_width) {
        ng.ng_LeftEdge=(WORD)(left+12+action_width+alternate_width+
                               warning_cycle_label_width(v->window->RPort,cycle));
        ng.ng_TopEdge=(WORD)v->button_y;
        ng.ng_Width=(WORD)warning_cycle_width(v->window->RPort,cycle);
        ng.ng_Height=(WORD)v->row;
        ng.ng_GadgetID=WARN_ALTERNATE_CYCLE;
        ng.ng_GadgetText=(STRPTR)cycle->label;
        ng.ng_Flags=PLACETEXT_LEFT;
        last=CreateGadget(CYCLE_KIND,last,&ng,GTCY_Labels,(ULONG)cycle->labels,
                          GTCY_Active,(ULONG)v->alternate_option,
                          GA_Disabled,(ULONG)(!can_act || cycle->eligible!=3u),TAG_DONE);
        if(!last)return 0;
    }
    last=warning_button(v,last,WARN_CANCEL,cancel_x,
                         v->button_y,cancel_width,close_label,0);
    if(!last)return 0;
    if(warnings->mount_destination && warning==warnings->mount_summary) {
        ng.ng_LeftEdge=(WORD)(left+2);
        ng.ng_TopEdge=(WORD)extra_y;
        ng.ng_Width=WARN_MOUNT_WIDTH;
        ng.ng_Height=(WORD)v->row;
        ng.ng_GadgetID=WARN_MOUNT;
        ng.ng_GadgetText=(STRPTR)mount_label;
        ng.ng_Flags=PLACETEXT_RIGHT;
        last=CreateGadget(CHECKBOX_KIND,last,&ng,GTCB_Checked,(ULONG)v->mount_checked,TAG_DONE);
        if(!last)return 0;
    }
    if(warnings->select_restore_file && warning==warnings->restore_summary) {
        const LONG row=extra_y+((warnings->mount_destination && warning==warnings->mount_summary)?
                                 v->row+WARN_FOOTER_ROW_GAP:0);
        ng.ng_LeftEdge=(WORD)(left+2);
        ng.ng_TopEdge=(WORD)row;
        ng.ng_Width=WARN_MOUNT_WIDTH;
        ng.ng_Height=(WORD)v->row;
        ng.ng_GadgetID=WARN_SAVE_RESTORE;
        ng.ng_GadgetText=(STRPTR)restore_label;
        ng.ng_Flags=PLACETEXT_RIGHT;
        last=CreateGadget(CHECKBOX_KIND,last,&ng,GTCB_Checked,(ULONG)v->restore_checked,TAG_DONE);
        if(!last)return 0;
        if(v->restore_checked) {
            const LONG width=TextLength(v->window->RPort,(STRPTR)restore_pick,strlen(restore_pick))+14;
            last=warning_button(v,last,WARN_SELECT_RESTORE,
                                v->x+v->width-width,row,width,restore_pick,0);
            if(!last)return 0;
        }
    }
    v->body_bottom=v->y+v->height-3;
    if(v->body_bottom-v->y-6<v->row)return 0;
    v->visible_lines=(unsigned)((v->body_bottom-v->y-6)/v->row);
    /* Join a native rail to the outside of the detail frame, like LISTVIEW.
     * The fixed action footer is outside the scrolling frame. */
    ng.ng_LeftEdge=(WORD)(v->x+v->width-WARN_SCROLL_WIDTH);
    ng.ng_TopEdge=(WORD)v->y;
    ng.ng_Width=WARN_SCROLL_WIDTH;
    ng.ng_Height=(WORD)v->height;
    /* Keep at least six pixels for the thumb track even in a short view. */
    const LONG arrow_room=(ng.ng_Height-6)/2;
    const ULONG arrows=(ULONG)(arrow_room<WARN_SCROLL_ARROW_HEIGHT?arrow_room:WARN_SCROLL_ARROW_HEIGHT);
    ng.ng_GadgetID=WARN_SCROLL;
    ng.ng_GadgetText=NULL;
    ng.ng_Flags=0;
    v->scroll=CreateGadget(SCROLLER_KIND,last,&ng,PGA_Freedom,LORIENT_VERT,
                           GTSC_Arrows,arrows,
                           GA_Immediate,TRUE,GA_RelVerify,TRUE,
                           GTSC_Total,(ULONG)v->visible_lines,GTSC_Visible,(ULONG)v->visible_lines,
                           GTSC_Top,0UL,TAG_DONE);
    if(!v->scroll)return 0;
    AddGList(v->window,v->gadgets,(ULONG)-1,-1,NULL);
    return 1;
}

typedef struct WarningSpan {
    UWORD offset,length;
} WarningSpan;

static int wrap_warning(struct RastPort *rp,const char *body,const char *caption,LONG width,
                        char **marked,size_t *marked_capacity,WarningSpan **lines,
                        unsigned *capacity,unsigned *count) {
    const size_t title_bytes=caption?strlen(caption):0u;
    const size_t prefix=caption?title_bytes+2u:0u;
    if(!body || prefix>65535u-WARN_MARKED_BODY)return 0;
    if(*marked_capacity<prefix+WARN_MARKED_BODY) {
        char *larger=realloc(*marked,prefix+WARN_MARKED_BODY);
        if(!larger)return 0;
        *marked=larger;
        *marked_capacity=prefix+WARN_MARKED_BODY;
    }
    if(!mark_roles(body,*marked+prefix))return 0;
    if(caption) {
        for(size_t i=0;i<title_bytes;++i)
            (*marked)[i]=(unsigned char)caption[i]<32u?' ':caption[i];
        (*marked)[title_bytes]=(*marked)[title_bytes+1u]='\n';
    }
    *count=0;
    const char *text=*marked;
    while(*text) {
        size_t length;
        const char *next=wrap_segment(rp,text,width,1,&length);
        if(!next)return 0;
        if(*count==*capacity) {
            unsigned room=*capacity?2u*(*capacity):16u;
            WarningSpan *larger=realloc(*lines,room*sizeof(*larger));
            if(!larger)return 0;
            *lines=larger;
            *capacity=room;
        }
        (*lines)[(*count)++]=(WarningSpan){(UWORD)(text-*marked),(UWORD)length};
        text=next;
    }
    return 1;
}

static unsigned warning_max_top(const WarningView *v,unsigned count) {
    return count>v->visible_lines?count-v->visible_lines:0;
}

static void paint_warning_body(WarningView *v,const char *marked,
                               const WarningSpan *lines,unsigned count) {
    struct RastPort *rp=v->window->RPort;
    SetDrMd(rp,JAM1);
    SetAPen(rp,v->info->dri_Pens[BACKGROUNDPEN]);
    RectFill(rp,v->x+2,v->y+2,v->x+v->width-WARN_SCROLL_WIDTH-3,v->body_bottom-1);
    SetAPen(rp,v->info->dri_Pens[TEXTPEN]);
    for(unsigned i=0;i<v->visible_lines && v->first_line+i<count;++i) {
        Move(rp,v->x+6,v->y+5+rp->TxBaseline+(LONG)i*v->row);
        const WarningSpan *line=&lines[v->first_line+i];
        role_text(rp,marked+line->offset,line->length,1);
    }
}

static void paint_warning(WarningView *v,const char *marked,
                          const WarningSpan *lines,unsigned count,int can_act,int keep) {
    struct RastPort *rp=v->window->RPort;
    SetDrMd(rp,JAM1);
    SetAPen(rp,v->info->dri_Pens[BACKGROUNDPEN]);
    RectFill(rp,v->window->BorderLeft,v->window->BorderTop,
             v->window->Width-v->window->BorderRight-1,
             v->window->Height-v->window->BorderBottom-1);
    /* The full allocated gutter remains the hit target; only the three
     * centered dots are drawn. Keep the adjacent scroll rail untouched. */
    const LONG grip_x=v->x-WARN_SPLIT_BAND/2-1;
    const LONG grip_center=v->y+v->height/2;
    const LONG grip_step=(rp->TxHeight+2)/3;
    for(LONG dot=-1;dot<=1;++dot) {
        const LONG y=grip_center+dot*grip_step;
        SetAPen(rp,v->info->dri_Pens[SHADOWPEN]);
        RectFill(rp,grip_x,y,grip_x+1,y+1);
        SetAPen(rp,v->info->dri_Pens[SHINEPEN]);
        WritePixel(rp,grip_x,y);
    }
    dolly_amiga_dialog_panel(v->window,v->visual,v->x,v->y,
                             v->width-WARN_SCROLL_WIDTH,v->height);
    paint_warning_body(v,marked,lines,count);
    RefreshGList(v->gadgets,v->window,NULL,-1);
    GT_RefreshWindow(v->window,NULL);
    if(v->action)GT_SetGadgetAttrs(v->action,v->window,NULL,GA_Disabled,(ULONG)!can_act,TAG_DONE);
    if(keep && v->settings)
        GT_SetGadgetAttrs(v->settings,v->window,NULL,GA_Disabled,(ULONG)!can_act,TAG_DONE);

}

static LONG warning_label_width(struct RastPort *rp,const char *text) {
    return TextLength(rp,(STRPTR)text,strlen(text));
}

static void measure_warning_view(WarningView *v,struct RastPort *rp,
                                 const DollyWarnings *warnings) {
    unsigned i;
    DollyWarning *const *items=warnings->choices?warnings->choices:warnings->items;
    v->row=rp->TxHeight+5;
    /* Warning captions ellipsize and expose their full text in the detail
     * pane. Reserve eight readable glyphs and the omission marker, not a
     * full translated destination caption, plus the native list rail. */
    v->list_min=warning_label_width(rp,"WWWWWWWW...")+
                WARN_LIST_SCROLL_WIDTH+WARN_LIST_TEXT_INSET+4;
    const LONG cancel_width=warning_label_width(rp,warnings->information_only?
                            DOLLY_TEXT(DIALOG_CLOSE):DOLLY_TEXT(CANCEL))+20;
    /* Keep a useful reading column at the minimum width. The list and
     * detail each have a native scroll rail; it is not text space. */
    v->detail_min=warning_label_width(rp,"00000000000000000000000000000000")+
                  WARN_SCROLL_WIDTH+12;
    if(v->detail_min<230)v->detail_min=230;
    v->footer_min=cancel_width+8;
    v->footer_extras_max=0;
    for(i=0;i<warnings->count;++i) {
        const DollyWarning *warning=items[i];
        const int mounts=warnings->mount_destination && warning==warnings->mount_summary;
        const int restores=warnings->select_restore_file && warning==warnings->restore_summary;
        const unsigned extras=(unsigned)mounts+(unsigned)restores;
        if(extras>v->footer_extras_max)v->footer_extras_max=extras;
        if(warnings->information_only)continue;
        const char *button=warnings->action_all?warnings->action_all:
                           warning->button?warning->button:DOLLY_TEXT(DIALOG_PROCEED);
        const char *alternate=warnings->action_all && warnings->alternate_all?warnings->alternate_all:
            !warnings->action_all && warning->can_keep?DOLLY_TEXT(DIALOG_KEEP):
            warning->settings?DOLLY_TEXT(SETTINGS):NULL;
        LONG width=warning_label_width(rp,button)+14+cancel_width+8;
        unsigned delay=warnings->action_all?warnings->action_all_delay:warning->delay_seconds;
        if(delay) {
            char label[16];
            snprintf(label,sizeof(label)," (%u)",delay);
            width+=warning_label_width(rp,label);
        }
        if(alternate) {
            width+=warning_label_width(rp,alternate)+20;
            if(warnings->alternate_cycle)width+=warning_cycle_width(rp,warnings->alternate_cycle)+
                                                warning_cycle_label_width(rp,warnings->alternate_cycle)+6;
        }
        if(width>v->footer_min)v->footer_min=width;
    }
    if(warnings->mount_destination) {
        const LONG width=warning_label_width(rp,mount_label)+WARN_MOUNT_WIDTH+18;
        if(width>v->footer_min)v->footer_min=width;
    }
    if(warnings->select_restore_file) {
        const LONG width=warning_label_width(rp,restore_label)+
                         warning_label_width(rp,restore_pick)+WARN_MOUNT_WIDTH+48;
        if(width>v->footer_min)v->footer_min=width;
    }
}

/* Keep the same constraints for the initial requester and continuations. */
static void warning_view_minimum(const WarningView *v,LONG *width,LONG *height) {
    *width=v->list_min+v->detail_min+18;
    const LONG footer_width=v->footer_min+18-WARN_SPLIT_BAND;
    if(*width<footer_width)*width=footer_width;
    *height=7*v->row+28+(LONG)v->footer_extras_max*(v->row+WARN_FOOTER_ROW_GAP);
}

/* Only the rubber-band line is drawn during pointer movement. The real
 * gadgets retain their geometry, selection and ownership until release. */
static void warning_split_guide(WarningView *v) {
    struct RastPort *rp=v->window->RPort;
    SetDrMd(rp,COMPLEMENT);
    Move(rp,v->drag_x,v->y);
    Draw(rp,v->drag_x,v->y+v->height-1);
    SetDrMd(rp,JAM1);
    v->guide=!v->guide;
}

static LONG warning_split_width(const WarningView *v) {
    return v->window->Width-v->window->BorderLeft-v->window->BorderRight-18;
}

static LONG warning_split_clamp(const WarningView *v,LONG list_width) {
    const LONG limit=warning_split_width(v)-v->detail_min;
    if(list_width<v->list_min)list_width=v->list_min;
    if(list_width>limit)list_width=limit;
    return list_width;
}

static int layout_warning_view(WarningView *v) {
    struct Window *w=v->window;
    LONG width=warning_split_width(v);
    LONG list_width=warning_split_clamp(v,width*v->split_per_mille/1000);
    if(list_width<v->list_min || width+WARN_SPLIT_BAND<v->footer_min)return 0;
    v->x=w->BorderLeft+12+list_width;
    v->width=width-list_width;
    v->y=w->BorderTop+WARN_REVIEW_PAD;
    v->button_y=w->Height-w->BorderBottom-v->row-WARN_REVIEW_PAD;
    /* Worst case for the current review, independent of the selected row. */
    if(v->button_y-v->y-WARN_REVIEW_PAD-
       (LONG)v->footer_extras_max*(v->row+WARN_FOOTER_ROW_GAP)<5*v->row+9)return 0;
    return 1;
}

int dolly_warnings_review(struct Window *parent,DollyWarnings *warnings) {
    WarningView v={.split_per_mille=250};
    struct Screen *screen=parent->WScreen;
    const DollyEndpoint *settings=NULL;
    struct RastPort measure=screen->RastPort;
    DollyWindowFit fit={0};
    const char *title=warnings->window_title?warnings->window_title:DOLLY_TEXT(DIALOG_REVIEW);
    struct TextFont *font=dolly_amiga_font(0);
    int window_failure=0;
    LONG inner_width,inner_height,min_width,min_height,max_width,max_height;
    struct MsgPort *timer_port=NULL;
    struct timerequest *timer=NULL;
    unsigned count=0,pending=0,line_capacity=0;
    int timer_open=0,ticking=0;
    int result=(warnings->action_all || warnings->resolve_rows)?-1:0,done=0,rebuild=1;
    int sizing=0;
    char *marked=NULL;
    size_t marked_capacity=0;
    WarningSpan *lines=NULL;
    size_t body_prefix=0;
    const int choose_one=(warnings->select_one || warnings->choices) && !warnings->action_all && !warnings->resolve_rows;
    DollyWarning **items=warnings->choices?warnings->choices:warnings->items;
    if(!warnings->count)return warnings->action_all?0:!choose_one;
    if(warnings->alternate_cycle) {
        const DollyWarningCycle *cycle=warnings->alternate_cycle;
        if(!warnings->action_all || !warnings->alternate_all || warnings->information_only ||
           !cycle->label || !cycle->labels || !cycle->labels[0] || !cycle->labels[1] ||
           !cycle->selected || cycle->initial>1u || cycle->eligible>3u ||
           (cycle->eligible && !(cycle->eligible&(1u<<cycle->initial))))return 0;
        v.alternate_option=cycle->initial;
    }
    if(!warnings->action_all && !choose_one && !warnings->information_only) {
        while(pending<warnings->count && items[pending]->confirmed)++pending;
        if(pending==warnings->count)goto out;
        v.selected=pending;
    } else if(warnings->retained_window && (choose_one || warnings->information_only)) {
        while(v.selected+1u<warnings->count && items[v.selected]->confirmed)++v.selected;
    }
    if(warnings->action_all && warnings->action_all_summary) {
        for(unsigned i=0;i<warnings->count;++i)
            if(items[i]==warnings->action_all_summary) {v.selected=i;break;}
    }
    for(unsigned i=pending;!warnings->information_only && i<warnings->count;++i)
        if(warnings->action_all?warnings->action_all_delay:items[i]->delay_seconds) {
            timer_port=CreateMsgPort();
            if(!timer_port)goto out;
            timer=(struct timerequest *)CreateIORequest(timer_port,sizeof(*timer));
            if(!timer || OpenDevice(TIMERNAME,UNIT_VBLANK,&timer->tr_node,0))goto out;
            timer_open=1;
            break;
        }
    unsigned timed_item=DOLLY_WARNING_MAX;
    if(warnings->mount_destination)v.mount_checked=*warnings->mount_destination;
    v.window=warnings->retained_window;
    warnings->retained_window=NULL;
    if(v.window) {
        if(warnings->retained_split)v.split_per_mille=warnings->retained_split;
        struct IntuiMessage *msg;
        int cancelled=0;
        /* Ignore old gadget input; a close or Esc during planning
         * still cancels before any destructive action can be shown. */
        while((msg=dolly_amiga_frame_message(v.window->UserPort))!=NULL) {
            if(msg->Class==IDCMP_CLOSEWINDOW ||
               (msg->Class==IDCMP_RAWKEY && msg->Code==0x45))cancelled=1;
            if(msg->Class==IDCMP_REFRESHWINDOW) {
                GT_BeginRefresh(v.window);
                GT_EndRefresh(v.window,TRUE);
            }
            GT_ReplyIMsg(msg);
        }
        if(cancelled)goto out;
        /* A retained review keeps its own actual font and splitter. */
        if(v.window->RPort->Font==dolly_amiga_topaz()) {
            font=dolly_amiga_topaz();
            v.use_topaz=1;
        }
    }
measure_review:
    SetFont(&measure,font);
    measure_warning_view(&v,&measure,warnings);
    warning_view_minimum(&v,&min_width,&min_height);
    max_width=screen->Width;
    max_height=screen->Height-screen->BarHeight-2;
    const LONG border_w=screen->WBorLeft+screen->WBorRight;
    const LONG border_h=message_outer_height(screen,0,1);
    if(!dolly_amiga_window_fits(&fit,min_width+border_w,min_height+border_h,max_width,max_height)) {
        if(!v.use_topaz && dolly_amiga_topaz() && font!=dolly_amiga_topaz()) {
            font=dolly_amiga_topaz();
            v.use_topaz=1;
            if(v.window){dolly_amiga_frame_close(v.window);v.window=NULL;}
            goto measure_review;
        }
        window_failure=1;goto out;
    }
    inner_width=max_width-border_w;
    if(inner_width>540)inner_width=540;
    if(inner_width<min_width)inner_width=min_width;
    inner_height=max_height-border_h;
    if(inner_height>10*v.row+28)inner_height=10*v.row+28;
    if(inner_height<min_height)inner_height=min_height;
    if(v.window && !layout_warning_view(&v)) {
        /* Only replace a retained window when its actual geometry
         * cannot fit newly required controls. No approval is implied. */
        dolly_amiga_frame_close(v.window);
        v.window=NULL;
    }
    if(v.window) {
        WindowToFront(v.window);
        ActivateWindow(v.window);
    } else {
        v.window=OpenWindowTags(NULL,WA_PubScreen,(ULONG)screen,
        WA_Title,(ULONG)title,
        WA_InnerWidth,(ULONG)inner_width,
        WA_InnerHeight,(ULONG)inner_height,
        WA_Left,(ULONG)message_left(parent,inner_width+screen->WBorLeft+screen->WBorRight),
        WA_Top,(ULONG)message_top(parent,message_outer_height(screen,inner_height,1)),
        WA_MinWidth,120UL,WA_MinHeight,80UL,WA_MaxWidth,(ULONG)max_width,
        WA_MaxHeight,(ULONG)max_height,WA_SizeGadget,TRUE,WA_SizeBBottom,TRUE,
        WA_Activate,TRUE,WA_DragBar,TRUE,DOLLY_WINDOW_FRAME,WA_CloseGadget,TRUE,WA_SmartRefresh,TRUE,
        WA_IDCMP,LISTVIEWIDCMP|BUTTONIDCMP|CYCLEIDCMP|SCROLLERIDCMP|IDCMP_CLOSEWINDOW|IDCMP_REFRESHWINDOW|
                 IDCMP_RAWKEY|IDCMP_SIZEVERIFY|IDCMP_NEWSIZE|IDCMP_MOUSEMOVE|IDCMP_MOUSEBUTTONS|IDCMP_INACTIVEWINDOW,TAG_DONE);
        if(!v.window){window_failure=1;goto out;}
        position_open_message(parent,v.window);
        SetFont(v.window->RPort,font);
    }
    if(!layout_warning_view(&v) || !WindowLimits(v.window,
           min_width+v.window->BorderLeft+v.window->BorderRight,
           min_height+v.window->BorderTop+v.window->BorderBottom,
           max_width,max_height)){window_failure=1;goto out;}
    v.visual=GetVisualInfo(screen,TAG_DONE);
    v.info=GetScreenDrawInfo(screen);
    if(!v.visual || !v.info){window_failure=1;goto out;}
    v.labels.lh_Head=(struct Node *)&v.labels.lh_Tail;
    v.labels.lh_TailPred=(struct Node *)&v.labels.lh_Head;
    while(!done) {
        struct IntuiMessage *msg;
        DollyWarning *warning=items[v.selected];
        const int can_select=!warnings->information_only && (warnings->action_all ||
            ((choose_one || warnings->resolve_rows)?!warning->confirmed:v.selected==pending));
        const unsigned delay=warnings->information_only?0:warnings->action_all?
                             warnings->action_all_delay:v.selected==pending?warning->delay_seconds:0;
        const int timed=delay!=0;
        if(timed && timed_item!=pending) {
            timed_item=pending;
            v.remaining=delay;
            start_second(timer);
            ticking=1;
        }
        if(!timed && !ticking)v.remaining=0;
        unsigned remaining=timed?v.remaining:0;
        if(rebuild && !sizing && !v.dragging && !v.scroll_held) {
            const int can_act=can_select && !remaining;
            if(!warning_controls(&v,warnings,warning,remaining,can_act))break;
            const char *body=warnings->row_details?
                warnings->row_details(warning,warnings->row_details_context):warning->text;
            const char *full_caption=warning_caption(v.window->RPort,warning,
                warning_caption_width(&v),NULL)?warning->title:NULL;
            if(full_caption && body) {
                const size_t n=strlen(full_caption);
                /* A summary often already starts with its caption, either
                 * as a heading or as the first words of the explanation. */
                if(strncmp(body,full_caption,n)==0 &&
                   strchr(" \t\n\r:.,;!?",body[n])!=NULL)
                    full_caption=NULL;
            }
            size_t anchor=0;
            if(v.retain_detail && v.first_line<count && lines[v.first_line].offset>body_prefix)
                anchor=lines[v.first_line].offset-body_prefix;
            if(!wrap_warning(v.window->RPort,body,full_caption,v.width-WARN_SCROLL_WIDTH-12,
                             &marked,&marked_capacity,&lines,&line_capacity,&count))break;
            body_prefix=full_caption?strlen(full_caption)+2u:0u;
            if(v.retain_detail) {
                v.first_line=0;
                if(anchor) {
                    const size_t desired=anchor+body_prefix;
                    while(v.first_line+1u<count && lines[v.first_line+1u].offset<=desired)
                        ++v.first_line;
                }
                v.retain_detail=0;
            }
            const unsigned last_top=warning_max_top(&v,count);
            if(v.first_line>last_top)v.first_line=last_top;
            GT_SetGadgetAttrs(v.scroll,v.window,NULL,
                              GTSC_Total,(ULONG)(count>v.visible_lines?count:v.visible_lines),
                              GTSC_Visible,(ULONG)v.visible_lines,GTSC_Top,(ULONG)v.first_line,
                              GA_Disabled,(ULONG)(last_top==0),TAG_DONE);
            paint_warning(&v,marked,lines,count,can_act,warning->can_keep);
            if(result<0)result=0;
            rebuild=0;
        }
        dolly_amiga_frame_wait((1UL<<v.window->UserPort->mp_SigBit) |
             (ticking?(1UL<<timer_port->mp_SigBit):0UL));
        while((msg=dolly_amiga_frame_message(v.window->UserPort))!=NULL) {
            ULONG cls=msg->Class;
            UWORD code=msg->Code,id=0;
            LONG mx=msg->MouseX,my=msg->MouseY;
            if((cls==IDCMP_GADGETUP || cls==IDCMP_GADGETDOWN) && msg->IAddress) {
                const UWORD gadget_id=((struct Gadget *)msg->IAddress)->GadgetID;
                if(cls==IDCMP_GADGETUP || gadget_id==WARN_SCROLL)id=gadget_id;
            } else if(cls==IDCMP_MOUSEMOVE && msg->IAddress==v.scroll)id=WARN_SCROLL;
            if(cls==IDCMP_SIZEVERIFY) {
                /* Detach before replying. Intuition's shrink redraw would
                 * otherwise paint the old list/rail into the size border. */
                if(v.guide)warning_split_guide(&v);
                if(v.dragging)ReportMouse(FALSE,v.window);
                v.dragging=v.scroll_held=0;
                if(v.gadgets && !v.detached) {
                    v.detached_has_top=v.list && GadToolsBase->lib_Version>=39 &&
                        GT_GetGadgetAttrs(v.list,v.window,NULL,GTLV_Top,
                                          (ULONG)&v.detached_top,TAG_DONE)==1;
                    RemoveGList(v.window,v.gadgets,-1);
                    v.detached=1;
                }
                sizing=1;
            }
            if(cls==IDCMP_REFRESHWINDOW) {
                GT_BeginRefresh(v.window);
                GT_EndRefresh(v.window,TRUE);
            }
            GT_ReplyIMsg(msg);
            if(cls==IDCMP_CLOSEWINDOW || (cls==IDCMP_RAWKEY && code==0x45) ||
               (!sizing && !v.detached && !rebuild && id==WARN_CANCEL)) {
                if(warnings->information_only)result=1;
                done=1;
                break;
            }
            if(sizing && cls!=IDCMP_NEWSIZE)continue;
            if(v.dragging) {
                if(cls==IDCMP_MOUSEMOVE || (cls==IDCMP_MOUSEBUTTONS && code==SELECTUP)) {
                    const LONG origin=v.window->BorderLeft+12;
                    const LONG list_width=warning_split_clamp(&v,mx-v.drag_offset+WARN_SPLIT_AXIS-origin);
                    if(v.guide)warning_split_guide(&v);
                    v.drag_x=origin+list_width-WARN_SPLIT_AXIS;
                    if(cls==IDCMP_MOUSEMOVE) {
                        warning_split_guide(&v);
                    } else {
                        ReportMouse(FALSE,v.window);
                        v.dragging=0;
                        if(list_width>=v.list_min && v.drag_x!=v.x-WARN_SPLIT_AXIS) {
                            const LONG available=warning_split_width(&v);
                            v.split_per_mille=(1000*list_width+available-1)/available;
                            if(!layout_warning_view(&v))done=1;
                            v.retain_top=v.retain_detail=1;
                            rebuild=1;
                        }
                    }
                    continue;
                }
                if(cls==IDCMP_REFRESHWINDOW) {
                    v.guide=0;
                    paint_warning(&v,marked,lines,count,can_select && !remaining,warning->can_keep);
                    warning_split_guide(&v);
                    continue;
                }
                if(cls!=IDCMP_NEWSIZE && cls!=IDCMP_INACTIVEWINDOW)continue;
                if(v.guide)warning_split_guide(&v);
                ReportMouse(FALSE,v.window);
                v.dragging=0;
            } else if(!rebuild && cls==IDCMP_MOUSEBUTTONS && code==SELECTDOWN &&
                      mx>=v.x-WARN_SPLIT_BAND && mx<v.x && my>=v.y && my<v.y+v.height &&
                      warning_split_width(&v)>v.list_min+v.detail_min) {
                v.dragging=1;
                v.drag_x=v.x-WARN_SPLIT_AXIS;
                v.drag_offset=mx-v.drag_x;
                ReportMouse(TRUE,v.window);
                warning_split_guide(&v);
                continue;
            }
            if(cls==IDCMP_NEWSIZE) {
                sizing=0;
                v.scroll_held=0;
                if(!layout_warning_view(&v))done=1;
                v.retain_top=v.retain_detail=1;
                rebuild=1;
                continue;
            }
            if(cls==IDCMP_INACTIVEWINDOW)v.scroll_held=0;
            /* Ignore input queued by the old scrollbar during resize.
             * Its wrapped lines and the newly sized viewport disagree. */
            if(rebuild && id==WARN_SCROLL)continue;
            if(id==WARN_SCROLL) {
                if(cls==IDCMP_GADGETDOWN)v.scroll_held=1;
                if(cls==IDCMP_GADGETUP)v.scroll_held=0;
                const unsigned limit=warning_max_top(&v,count);
                const unsigned top=code>limit?limit:code;
                if(top!=v.first_line) {
                    v.first_line=top;
                    paint_warning_body(&v,marked,lines,count);
                }
                continue;
            }
            if(id==WARN_MOUNT)v.mount_checked=code!=0;
            if(done || rebuild)continue;
            if(cls==IDCMP_REFRESHWINDOW)
                paint_warning(&v,marked,lines,count,can_select && !remaining,warning->can_keep);
            else if(id==WARN_LIST && code<warnings->count) {
                v.selected=code;
                v.first_line=0;
                rebuild=1;
            } else if(id==WARN_SAVE_RESTORE && warning==warnings->restore_summary &&
                      warnings->select_restore_file) {
                v.restore_checked=code!=0;
                rebuild=1;
            } else if(id==WARN_SELECT_RESTORE && warning==warnings->restore_summary &&
                      warnings->select_restore_file && v.restore_checked) {
                warnings->restore_feedback=NULL;
                warnings->select_restore_file(v.window,warnings->restore_context);
                if(warnings->restore_feedback) {
                    for(unsigned i=0;i<warnings->count;++i)
                        if(items[i]==warnings->restore_feedback) {v.selected=i;break;}
                    v.first_line=0;
                    rebuild=1;
                }
            } else if(id==WARN_ALTERNATE_CYCLE && warnings->alternate_cycle &&
                      warnings->alternate_cycle->eligible==3u && code<2u) {
                v.alternate_option=code;
            } else if(id==WARN_SETTINGS && warning->settings) {
                settings=warning->settings;
                done=1;
            } else if((id==WARN_ACTION || (id==WARN_KEEP && warning->can_keep) ||
                       (id==WARN_ALTERNATE_ALL && warnings->action_all && warnings->alternate_all)) &&
                      can_select && !remaining) {
                if(warnings->action_all) {
                    const DollyWarningCycle *cycle=warnings->alternate_cycle;
                    if(id==WARN_ALTERNATE_ALL && cycle) {
                        if(!(cycle->eligible&(1u<<v.alternate_option)))continue;
                        *cycle->selected=v.alternate_option;
                    }
                    const int picked=id==WARN_ALTERNATE_ALL?2:1;
                    const unsigned before=warnings->count;
                    const int next=warnings->continue_all?
                        warnings->continue_all(warnings,picked,warnings->continue_context):picked;
                    if(next==0) {
                        if(!warnings->action_all || warnings->count<before) {
                            done=1;result=0;continue;
                        }
                        struct Window *w=v.window;
                        measure_warning_view(&v,&measure,warnings);
                        warning_view_minimum(&v,&min_width,&min_height);
                        if((!dolly_amiga_window_fits(&fit,min_width+w->BorderLeft+w->BorderRight,
                               min_height+w->BorderTop+w->BorderBottom,w->Width,w->Height) ||
                            !layout_warning_view(&v)) && !v.use_topaz &&
                           dolly_amiga_topaz() && font!=dolly_amiga_topaz()) {
                            /* Rebuild these controls in-place; the selected
                             * warning and retained divider do not reset. */
                            font=dolly_amiga_topaz();
                            v.use_topaz=1;
                            SetFont(&measure,font);
                            SetFont(w->RPort,font);
                            measure_warning_view(&v,&measure,warnings);
                            warning_view_minimum(&v,&min_width,&min_height);
                        }
                        if(!dolly_amiga_window_fits(&fit,
                               min_width+w->BorderLeft+w->BorderRight,
                               min_height+w->BorderTop+w->BorderBottom,w->Width,w->Height) ||
                           !layout_warning_view(&v) || !WindowLimits(w,
                               min_width+w->BorderLeft+w->BorderRight,
                               min_height+w->BorderTop+w->BorderBottom,max_width,max_height)) {
                            window_failure=1;done=1;result=0;continue;
                        }
                        if(warnings->count>before)v.selected=before;
                        v.first_line=0;
                        rebuild=1;
                        continue;
                    }
                    done=1;result=next>0?next:0;continue;
                }
                if(choose_one) {
                    done=1;
                    result=(int)v.selected+1;
                    continue;
                }
                int action_result=1;
                if(id==WARN_ACTION && warning->window_action)
                    action_result=warning->window_action(warning,v.window);
                else if(id==WARN_ACTION && warning->action)
                    action_result=warning->action(warning);
                if(action_result<0){done=1;continue;}
                if(action_result>0) {
                    warning->confirmed=1;
                    warning->kept=id==WARN_KEEP;
                    while(pending<warnings->count && items[pending]->confirmed)++pending;
                    if(pending==warnings->count){done=1;result=1;continue;}
                    v.selected=pending;
                }
                v.first_line=0;
                rebuild=1;
            }
        }
        if(!done && ticking && CheckIO(&timer->tr_node)) {
            WaitIO(&timer->tr_node);
            ticking=0;
            if(timer->tr_node.io_Error)break;
            --v.remaining;
            if(warnings->action_all || v.selected==timed_item) {
                v.retain_top=1;
                rebuild=1;
            }
            if(v.remaining) {
                start_second(timer);
                ticking=1;
            }
        }
    }
out:
    if(v.dragging)ReportMouse(FALSE,v.window);
    if(ticking) {
        if(!CheckIO(&timer->tr_node))AbortIO(&timer->tr_node);
        WaitIO(&timer->tr_node);
    }
    if(timer_open)CloseDevice(&timer->tr_node);
    if(timer)DeleteIORequest(&timer->tr_node);
    if(timer_port)DeleteMsgPort(timer_port);
    if(v.window && !warnings->information_only && warnings->keep_window && result>0) {
        struct RastPort *rp=v.window->RPort;
        const char *preparing=warnings->keep_text?warnings->keep_text:DOLLY_TEXT(DIALOG_TRANSFER_PREP);
        if(v.gadgets)RemoveGList(v.window,v.gadgets,-1);
        SetDrMd(rp,JAM1);
        SetAPen(rp,v.info->dri_Pens[BACKGROUNDPEN]);
        RectFill(rp,v.window->BorderLeft,v.window->BorderTop,
                 v.window->Width-v.window->BorderRight-1,
                 v.window->Height-v.window->BorderBottom-1);
        SetAPen(rp,v.info->dri_Pens[TEXTPEN]);
        Move(rp,v.window->BorderLeft+12,v.window->BorderTop+10+rp->TxBaseline);
        role_text(rp,preparing,strlen(preparing),1);
        warnings->retained_window=v.window;
        warnings->retained_split=v.split_per_mille;
    } else if(v.window)dolly_amiga_frame_close(v.window);
    if(v.gadgets)FreeGadgets(v.gadgets);
    if(v.visual)FreeVisualInfo(v.visual);
    if(v.info)FreeScreenDrawInfo(screen,v.info);
    free(lines);
    free(marked);
    if(window_failure)dolly_amiga_window_error(parent,title,&fit,v.use_topaz);
    if(settings)dolly_amiga_io_settings(screen,settings);
    if(result>0 && warnings->mount_destination)*warnings->mount_destination=v.mount_checked;
    if(result<=0)ActivateWindow(parent);
    return result;
}

void dolly_warnings_note(struct Window *parent,const char *title,const char *row,const char *result,
                         const char *detail,const char *extra_row,const char *extra) {
    DollyWarnings review={.window_title=title,.information_only=1};
    const int has_detail=detail && *detail;
    const int has_extra=extra_row && extra && *extra;
    const int shown=dolly_warning_add(&review,row,result,NULL) &&
        (!has_detail || dolly_warning_add(&review,DOLLY_TEXT(DETAILS),detail,NULL)) &&
        (!has_extra || dolly_warning_add(&review,extra_row,extra,NULL)) &&
        dolly_warnings_review(parent,&review)>0;
    dolly_warnings_clear(&review);
    if(shown)return;
    const size_t room=strlen(result)+(has_detail?strlen(detail)+strlen(DOLLY_TEXT(DIALOG_DETAILS_LINE)):0u)+
                                    (has_extra?strlen(extra_row)+strlen(extra)+5u:0u)+1u;
    char *combined=(has_detail || has_extra)?malloc(room):NULL;
    if(combined)
        snprintf(combined,room,"%s%s%s%s%s%s%s",result,has_detail?DOLLY_TEXT(DIALOG_DETAILS_LINE):"",
                 has_detail?detail:"",has_extra?"\n\n":"",has_extra?extra_row:"",
                 has_extra?":\n":"",has_extra?extra:"");
    /* If both layouts run out of memory, preserve the concrete reason. */
    dolly_amiga_easy_request(parent,title,combined?combined:(has_detail?detail:result),"OK",NULL,NULL);
    free(combined);
}

void dolly_warnings_blocked(struct Window *parent,const char *title,const char *reason) {
    dolly_warnings_note(parent,title,DOLLY_TEXT(DIALOG_BLOCKED),reason,NULL,NULL,NULL);
}
