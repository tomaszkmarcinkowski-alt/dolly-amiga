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

static int wrap_lines_at(struct RastPort *rp,const char *body,LONG width,
                         char lines[][97],size_t *offsets,unsigned *count,unsigned max_lines,int roles) {
    char marked[768];
    const char *text=body;
    if(roles) {
        if(!mark_roles(body,marked))return 0;
        text=marked;
    }
    while(*text) {
        size_t limit=strcspn(text,"\n"),n=limit<96?limit:96,word;
        if(*count>=max_lines)return 0;
        while(n && (roles?role_text(rp,text,n,0):TextLength(rp,(STRPTR)text,n))>width)--n;
        if(!n && limit)return 0;
        if(n<limit) {
            word=n;
            while(word && text[word]!=' ')--word;
            if(word)n=word;
        }
        if(lines) {
            memcpy(lines[*count],text,n);
            lines[*count][n]=0;
        }
        if(offsets)offsets[*count]=(size_t)(text-(roles?marked:body));
        ++*count;
        text+=n;
        while(*text==' ')++text;
        if(*text=='\n')++text;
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
    char (*lines)[97],label[40];
    if(!parent || !body || !*body || !count || count>3)return 0;
    screen=parent->WScreen;
    width=(LONG)screen->Width-24;
    if(width>580)width=580;
    if(width<220)return 0;
    measure=screen->RastPort;
    SetFont(&measure,dolly_amiga_font(0));
    row=measure.Font->tf_YSize+4;
    for(i=0;i<count;++i) {
        LONG needed=dolly_amiga_dialog_button_width(&measure,buttons[i]);
        if(needed>button_width)button_width=needed;
    }
    if((LONG)count*button_width+((LONG)count-1)*6>width)return 0;
    lines=malloc(18u*sizeof(*lines));
    if(!lines)return 0;
    if(!wrap_lines(&measure,body,width,lines,&line_count,18,roles))goto out;
    if(destructive && !wrap_lines(&measure,
        "You are continuing at your own risk.\n"
        "Incorrect use can cause data loss. Back up the destination first.",
        width,lines,&line_count,18,roles))goto out;
    rows=line_count+((timed || number)?2u:1u);
    if((LONG)rows*row+30>screen->Height-screen->BarHeight)goto out;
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
    dolly_amiga_window_font(window,0);
    ng.ng_VisualInfo=visual;ng.ng_TextAttr=dolly_amiga_text_attr(0);
    left=window->BorderLeft+6;
    ng.ng_LeftEdge=(WORD)left;ng.ng_Width=(WORD)width;ng.ng_Height=(WORD)row;
    ng.ng_TopEdge=(WORD)(window->BorderTop+7+(LONG)line_count*row);
    if(timed) {
        strcpy(label,count==3?"Choices available in 10 s":"Proceed available in 10 s");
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
        choices[i]=last=dolly_amiga_dialog_button(last,visual,
            ng.ng_LeftEdge,ng.ng_TopEdge,button_width,row,ng.ng_GadgetID,
            buttons[i],timed && i+1u<count);
        if(!last)goto out;
    }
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
            snprintf(label,sizeof(label),count==3?"Choices available in %u s":"Proceed available in %u s",seconds);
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
    return result;
}

int dolly_amiga_warning_request(struct Window *parent,const char *title,const char *body,
                               const char *const *buttons,unsigned count,int timed,int destructive) {
    return run_request(parent,title,body,buttons,count,timed,destructive,1,NULL);
}

#ifdef DOLLY_QA_SHAPESHIFTER_RESIZE
int dolly_amiga_number_request(struct Window *parent,const char *title,const char *body,
                               unsigned long *number) {
    const char *const buttons[]={"Continue","Cancel"};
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

/* Keep the question and its safety note visible regardless of scroll position. */
static void paint_message_footer(struct Window *w,const struct DrawInfo *info,
                                 const char *question,const char *note,LONG body_height,LONG row) {
    struct RastPort *rp=w->RPort;
    const LONG left=w->BorderLeft+MSG_PAD_X;
    const LONG top=w->BorderTop+MSG_PAD_Y+body_height+MSG_GAP/2;
    SetDrMd(rp,JAM1);
    SetAPen(rp,info->dri_Pens[BACKGROUNDPEN]);
    RectFill(rp,left,top,w->Width-w->BorderRight-MSG_PAD_X-1,top+2*row-1);
    SetAPen(rp,info->dri_Pens[TEXTPEN]);
    Move(rp,left,top+rp->TxBaseline);
    Text(rp,(STRPTR)question,strlen(question));
    Move(rp,left,top+rp->TxBaseline+row);
    Text(rp,(STRPTR)note,strlen(note));
}

static LONG message_controls_height(unsigned count,unsigned columns,LONG button_height) {
    return 2*MSG_PAD_Y+(LONG)((count+columns-1u)/columns)*(MSG_GAP+button_height);
}

static int message_controls(struct Window *w,APTR visual,struct Gadget **gadgets,
                            struct Gadget **listview,struct List *labels,
                            const char *const *buttons,unsigned count,LONG button_width,
                            LONG button_height,LONG body_height,LONG footer_height,ULONG list_top) {
    const LONG inner=w->Width-w->BorderLeft-w->BorderRight;
    const unsigned columns=message_columns(inner,button_width,count);
    struct Gadget *g=CreateContext(gadgets);
    if(!g || !columns)return 0;
    LONG y=w->BorderTop+MSG_PAD_Y+body_height+footer_height+MSG_GAP;
    if(labels) {
        struct NewGadget list={(WORD)(w->BorderLeft+MSG_PAD_X),
            (WORD)(w->BorderTop+MSG_PAD_Y),(WORD)(inner-2*MSG_PAD_X),(WORD)body_height,
            NULL,dolly_amiga_text_attr(0),MSG_LIST,0,visual,NULL};
        *listview=g=CreateGadget(LISTVIEW_KIND,g,&list,
                                 GTLV_Labels,(ULONG)labels,GTLV_ReadOnly,TRUE,
                                 GTLV_ScrollWidth,(ULONG)MSG_RAIL,GTLV_Top,list_top,TAG_DONE);
        if(!g)return 0;
    }
    for(unsigned i=0;i<count;) {
        const unsigned row_count=count-i<columns?count-i:columns;
        for(unsigned j=0;j<row_count;++j,++i) {
            g=dolly_amiga_dialog_button(g,visual,message_button_x(w->BorderLeft,inner,button_width,row_count,j),
                                      y,button_width,button_height,(UWORD)(i+1u),buttons[i],0);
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
                           const char *first,const char *second,const char *third,
                           const char *question,const char *note) {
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
    const int fixed_footer=question && note;
    int done=0,result=0,scroll=fixed_footer;
    LONG layout_width=0,layout_height=0,layout_body_height=0;
    size_t anchor=0;
    if(!parent || !body || !*body)return 0;
    struct Screen *screen=parent->WScreen;
    struct RastPort measure=screen->RastPort;
    const LONG outer_x=screen->WBorLeft+screen->WBorRight;
    const LONG top=screen->BarHeight+2L;
    const LONG title_height=screen->Font?screen->Font->ta_YSize:measure.TxHeight;
    const LONG outer_y=screen->WBorTop+title_height+1L+screen->WBorBottom;
    const LONG max_width=screen->Width-outer_x-4L;
    LONG max_height=screen->Height-top-outer_y-2L;
    LONG inner=0,title_width=0,button_width=0;
    /* Allow for Close, Depth, and optional Iconify/Zoom in the title bar. */
    if(title)title_width=TextLength(&measure,(STRPTR)title,strlen(title))+96;
    SetFont(&measure,dolly_amiga_font(0));
    const LONG row=measure.TxHeight+2L;
    const LONG button_height=dolly_amiga_group_gadget_height(measure.Font);
    const LONG footer_height=fixed_footer?2*row+MSG_GAP/2:0;
    LONG footer_width=0,base_height;
    unsigned columns;
    if(fixed_footer) {
        const LONG a=TextLength(&measure,(STRPTR)question,strlen(question));
        const LONG b=TextLength(&measure,(STRPTR)note,strlen(note));
        footer_width=(a>b?a:b)+2*MSG_PAD_X;
        if(footer_width>max_width)goto out;
    }
    for(unsigned i=0;i<count;++i) {
        if(!buttons[i])goto out;
        const LONG needed=dolly_amiga_dialog_button_width(&measure,buttons[i]);
        if(needed>button_width)button_width=needed;
    }
    const LONG min_button=(LONG)dolly_gui_progress_button_width(0);
    if(button_width<min_button)button_width=min_button;
    columns=message_columns(max_width,button_width,count);
    if(!columns)goto out;
    inner=(LONG)columns*button_width+(LONG)(columns+1u)*MSG_GAP;
    base_height=message_controls_height(count,columns,button_height)+footer_height;
    if(max_height<base_height+row)goto out;
    if(title_width>inner)inner=title_width;
    if(footer_width>inner)inner=footer_width;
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
    if(scroll || total>visible) {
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
        if(max_height<base_height+row)goto out;
        visible=(unsigned)((max_height-base_height)/row);
        const unsigned initial_rows=fixed_footer?7u:MSG_INITIAL_ROWS;
        if(visible>initial_rows)visible=initial_rows;
    }
    if(visible>total)visible=total;
    if(!total || !visible)goto out;
    const LONG height=base_height+(LONG)visible*row;
    const LONG min_inner=inner<280?inner:280;
    const LONG button_min=(LONG)columns*button_width+(LONG)(columns+1u)*MSG_GAP;
    LONG min_width=min_inner>button_min?min_inner:button_min;
    if(footer_width>min_width)min_width=footer_width;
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
    dolly_amiga_window_font(w,0);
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
                            message_controls_height(count,columns,button_height)-footer_height;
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
                                 buttons,count,button_width,button_height,body_height,footer_height,top_item))goto out;
            if(!scroll)paint_message(w,info,(const char (*)[97])lines,total,row);
            if(fixed_footer)paint_message_footer(w,info,question,note,body_height,row);
            layout_body_height=body_height;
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
                if(fixed_footer && !detached && !rebuild)
                    paint_message_footer(w,info,question,note,layout_body_height,row);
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
out:
    if(w)dolly_amiga_frame_close(w);
    if(gadgets)FreeGadgets(gadgets);
    if(visual)FreeVisualInfo(visual);
    if(info)FreeScreenDrawInfo(screen,info);
    free(nodes);
    free(lines);
    free(offsets);
    return result;
}

/* Intuition uses one screen font, so wrap the plain text before handing it
 * over. Dolly Warning retains its badges; an oversized native notice falls
 * back to a plain Dolly window, not a role-marked warning. */
int dolly_amiga_message_request(struct Window *parent,const char *title,const char *body,
                               const char *first,const char *second,const char *third) {
    return message_request(parent,title,body,first,second,third,NULL,NULL);
}

int dolly_amiga_evidence_request(struct Window *parent,const char *title,const char *body,
                                const char *question,const char *note,
                                const char *accept,const char *cancel) {
    if(!question || !note || !accept || !cancel)return 0;
    return message_request(parent,title,body,accept,cancel,NULL,question,note);
}

const char dolly_amiga_unformat_write_unavailable[]=
    "Writing Unformat to this disk is disabled. Dolly cannot yet confirm "
    "that the rebuilt filesystem would be safely written before restoring its DosType.";

void dolly_amiga_unformat_refusal_request(struct Window *parent,const char *reason) {
    char body[340];
    if(!parent || !reason || !*reason)return;
    snprintf(body,sizeof(body),"%s\n\nNo sectors were written.",reason);
    dolly_amiga_easy_request(parent,"Unformat - Cannot continue",body,"OK",NULL,NULL);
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
    return dolly_amiga_message_request(parent,title,body,first,second,third);
}

void dolly_warnings_clear(DollyWarnings *warnings) {
    DollyWarning **items=warnings->choices?warnings->choices:warnings->items;
    unsigned i;
    if(warnings->retained_window)dolly_amiga_frame_close(warnings->retained_window);
    warnings->retained_window=NULL;
    for(i=0;i<warnings->count;++i) {
        free(items[i]->text);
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
        free(items[i]->text);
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
    review->count=0;
    review->retained_window=NULL;
    return 1;
}

DollyWarning *dolly_warning_add(DollyWarnings *warnings,const char *title,
                               const char *details,const char *button) {
    DollyWarning *warning;
    DollyWarning **items=warnings->choices?warnings->choices:warnings->items;
    unsigned capacity=warnings->choices?warnings->choice_capacity:DOLLY_WARNING_MAX;
    if(warnings->count>=capacity)return NULL;
    warning=calloc(1,sizeof(*warning));
    if(!warning)return NULL;
    warning->text=malloc(strlen(details)+1);
    if(!warning->text) {
        free(warning);
        return NULL;
    }
    strcpy(warning->text,details);
    snprintf(warning->row,sizeof(warning->row),"  %s",title);
    warning->node.ln_Name=warning->row;
    warning->button=button;
    items[warnings->count++]=warning;
    return warning;
}

enum { WARN_LIST=1,WARN_ACTION,WARN_SETTINGS,WARN_NEXT,WARN_CANCEL,WARN_KEEP,WARN_MOUNT, WARN_SAVE_RESTORE,WARN_SELECT_RESTORE,WARN_ALTERNATE_ALL,WARN_ALTERNATE_CYCLE };
enum { WARN_MOUNT_WIDTH=26 };
static const char mount_label[]="Mount destination volumes";
static const char restore_label[]="Save restore file";
static const char restore_pick[]="Select file...";
typedef struct WarningView {
    struct Window *window;
    struct DrawInfo *info;
    struct Gadget *gadgets,*action,*settings,*next;
    struct List labels;
    APTR visual;
    LONG x,y,width,height,row,button_y,list_min,detail_min;
    unsigned selected,page,lines_per_page,linked_warnings;
    unsigned remaining,alternate_option;
    char timed_label[40];
    int mount_checked,restore_checked;
} WarningView;

static struct Gadget *warning_button(WarningView *v,struct Gadget *last,UWORD id,
                                    LONG x,LONG y,LONG width,const char *label,int disabled) {
    return dolly_amiga_dialog_button(last,v->visual,x,y,width,v->row,id,label,disabled);
}

static LONG warning_cycle_width(struct RastPort *rp,const DollyWarningCycle *cycle) {
    LONG a=TextLength(rp,(STRPTR)cycle->labels[0],strlen(cycle->labels[0]));
    LONG b=TextLength(rp,(STRPTR)cycle->labels[1],strlen(cycle->labels[1]));
    return (a>b?a:b)+34;
}

static LONG warning_cycle_label_width(struct RastPort *rp,const DollyWarningCycle *cycle) {
    return TextLength(rp,(STRPTR)cycle->label,strlen(cycle->label))+10;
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
    const LONG cycle_extra=cycle?warning_cycle_width(v->window->RPort,cycle)+
                          warning_cycle_label_width(v->window->RPort,cycle)+6:0;
    const char *button=warnings->action_all?warnings->action_all:
                       warning->button?warning->button:"Proceed";
    LONG action_width=information?0:TextLength(v->window->RPort,(STRPTR)button,strlen(button))+14;
    if(!information && (warnings->action_all?warnings->action_all_delay:warning->delay_seconds)) {
        if(remaining) {
            snprintf(v->timed_label,sizeof(v->timed_label),"%.24s (%u)",button,remaining);
            button=v->timed_label;
        }
        char delay[16];
        snprintf(delay,sizeof(delay)," (%u)",warnings->action_all?
                 warnings->action_all_delay:warning->delay_seconds);
        action_width+=TextLength(v->window->RPort,(STRPTR)delay,strlen(delay));
    }
    LONG more_width=TextLength(v->window->RPort,(STRPTR)"More",4)+14;
    const int whole_alternate=warnings->action_all && warnings->alternate_all;
    const char *alternate=information?NULL:whole_alternate?warnings->alternate_all:
        !warnings->action_all && warning->can_keep?"Keep":warning->settings?"Settings":NULL;
    LONG alternate_width=alternate && !warning->confirmed?
                         TextLength(v->window->RPort,(STRPTR)alternate,strlen(alternate))+14:0;
    const char *close_label=information?"Close":"Cancel";
    LONG cancel_width=TextLength(v->window->RPort,(STRPTR)close_label,strlen(close_label))+20;
    if(v->gadgets) {
        RemoveGList(v->window,v->gadgets,-1);
        FreeGadgets(v->gadgets);
        v->gadgets=NULL;
    }
    /* GadTools must release the old list before nodes are appended. */
    while(v->linked_warnings<warnings->count) {
        AddTail(&v->labels,&items[v->linked_warnings]->node);
        ++v->linked_warnings;
    }
    for(i=0;i<warnings->count;++i)
        items[i]->row[0]=items[i]->kept?'-':items[i]->confirmed?'+':' ';
    last=CreateContext(&v->gadgets);
    if(!last || action_width+more_width+alternate_width+cycle_extra+20>v->width)return 0;
    ng.ng_LeftEdge=(WORD)left;
    ng.ng_TopEdge=(WORD)v->y;
    ng.ng_Width=(WORD)(v->x-left-6);
    ng.ng_Height=(WORD)v->height;
    ng.ng_GadgetID=WARN_LIST;
    ng.ng_VisualInfo=v->visual;
    ng.ng_TextAttr=dolly_amiga_text_attr(0);
    last=CreateGadget(LISTVIEW_KIND,last,&ng,GTLV_Labels,(ULONG)&v->labels,
                                GTLV_ShowSelected,0UL,GTLV_Selected,(ULONG)v->selected,
                                GTLV_MakeVisible,(ULONG)v->selected,TAG_DONE);
    if(!last)return 0;
    v->action=NULL;
    v->settings=NULL;
    if(!information) {
        v->action=last=warning_button(v,last,WARN_ACTION,v->x+4,v->button_y,action_width,button,!can_act);
        if(!last)return 0;
    }
    if(alternate_width) {
        v->settings=last=warning_button(v,last,whole_alternate?WARN_ALTERNATE_ALL:
                                       !warnings->action_all && warning->can_keep?WARN_KEEP:WARN_SETTINGS,
                                       v->x+10+action_width,v->button_y,alternate_width,alternate,
                                       !can_act || (cycle && !(cycle->eligible&(1u<<v->alternate_option))));
        if(!last)return 0;
    }
    if(cycle && alternate_width) {
        ng.ng_LeftEdge=(WORD)(v->x+16+action_width+alternate_width+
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
    v->next=last=warning_button(v,last,WARN_NEXT,v->x+v->width-more_width-4,
                               v->button_y,more_width,"More",0);
    if(!last)return 0;
    last=warning_button(v,last,WARN_CANCEL,v->x+v->width-cancel_width,
                         v->y+v->height+5,cancel_width,close_label,0);
    if(!last)return 0;
    if(warnings->mount_destination && warning==warnings->mount_summary) {
        ng.ng_LeftEdge=(WORD)(v->x+6);
        ng.ng_TopEdge=(WORD)(v->button_y-v->row-4);
        ng.ng_Width=WARN_MOUNT_WIDTH;
        ng.ng_Height=(WORD)v->row;
        ng.ng_GadgetID=WARN_MOUNT;
        ng.ng_GadgetText=(STRPTR)mount_label;
        ng.ng_Flags=PLACETEXT_RIGHT;
        last=CreateGadget(CHECKBOX_KIND,last,&ng,GTCB_Checked,(ULONG)v->mount_checked,TAG_DONE);
        if(!last)return 0;
    }
    if(warnings->select_restore_file && warning==warnings->restore_summary) {
        const LONG row=v->button_y-v->row-4;
        ng.ng_LeftEdge=(WORD)(v->x+6);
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
            last=warning_button(v,last,WARN_SELECT_RESTORE,v->x+v->width-width-6,row,width,restore_pick,0);
            if(!last)return 0;
        }
    }
    AddGList(v->window,v->gadgets,(ULONG)-1,-1,NULL);
    return 1;
}

static void paint_warning(WarningView *v,
                          const char lines[][97],unsigned count,int can_act,int keep) {
    struct RastPort *rp=v->window->RPort;
    unsigned i,first=v->page*v->lines_per_page;
    SetDrMd(rp,JAM1);
    SetAPen(rp,v->info->dri_Pens[BACKGROUNDPEN]);
    RectFill(rp,v->window->BorderLeft,v->window->BorderTop,
             v->window->Width-v->window->BorderRight-1,
             v->window->Height-v->window->BorderBottom-1);
    dolly_amiga_dialog_panel(v->window,v->visual,v->x,v->y,v->width,v->height);
    SetAPen(rp,v->info->dri_Pens[TEXTPEN]);
    for(i=0;i<v->lines_per_page && first+i<count;++i) {
        Move(rp,v->x+6,v->y+5+rp->TxBaseline+(LONG)i*v->row);
        role_text(rp,lines[first+i],strlen(lines[first+i]),1);
    }
    RefreshGList(v->gadgets,v->window,NULL,-1);
    GT_RefreshWindow(v->window,NULL);
    if(v->action)GT_SetGadgetAttrs(v->action,v->window,NULL,GA_Disabled,(ULONG)!can_act,TAG_DONE);
    if(keep && v->settings)
        GT_SetGadgetAttrs(v->settings,v->window,NULL,GA_Disabled,(ULONG)!can_act,TAG_DONE);
    GT_SetGadgetAttrs(v->next,v->window,NULL,GA_Disabled,(ULONG)(count<=v->lines_per_page),TAG_DONE);
}

static LONG warning_label_width(struct RastPort *rp,const char *text) {
    return TextLength(rp,(STRPTR)text,strlen(text));
}

static void measure_warning_view(WarningView *v,struct RastPort *rp,
                                 const DollyWarnings *warnings) {
    unsigned i;
    DollyWarning *const *items=warnings->choices?warnings->choices:warnings->items;
    v->row=rp->TxHeight+5;
    v->list_min=warning_label_width(rp,"+ Destination")+24;
    v->detail_min=warning_label_width(rp,"Proceed")+14;
    for(i=0;!warnings->information_only && i<warnings->count;++i) {
        const DollyWarning *warning=items[i];
        LONG width=warning_label_width(rp,warnings->action_all?
                                       warnings->action_all:warning->button?warning->button:"Proceed")+14;
        unsigned delay=warnings->action_all?warnings->action_all_delay:warning->delay_seconds;
        if(delay) {
            char label[16];
            snprintf(label,sizeof(label)," (%u)",delay);
            width+=warning_label_width(rp,label);
        }
        if(warnings->action_all) {
            if(warnings->alternate_all)width+=warning_label_width(rp,warnings->alternate_all)+14;
            else if(warning->settings)width+=warning_label_width(rp,"Settings")+14;
            if(warnings->alternate_cycle)width+=warning_cycle_width(rp,warnings->alternate_cycle)+
                                                warning_cycle_label_width(rp,warnings->alternate_cycle)+6;
            if(width>v->detail_min)v->detail_min=width;
            continue;
        }
        if(warning->can_keep)width+=warning_label_width(rp,"Keep")+14;
        else if(warning->settings)width+=warning_label_width(rp,"Settings")+14;
        if(width>v->detail_min)v->detail_min=width;
    }
    v->detail_min+=warning_label_width(rp,"More")+34;
    if(warnings->mount_destination) {
        LONG width=warning_label_width(rp,mount_label)+WARN_MOUNT_WIDTH+18;
        if(width>v->detail_min)v->detail_min=width;
    }
    if(warnings->select_restore_file) {
        const LONG width=warning_label_width(rp,restore_label)+
                         warning_label_width(rp,restore_pick)+WARN_MOUNT_WIDTH+48;
        if(width>v->detail_min)v->detail_min=width;
    }
    if(v->detail_min<230)v->detail_min=230;
}

static int layout_warning_view(WarningView *v) {
    struct Window *w=v->window;
    LONG width=w->Width-w->BorderLeft-w->BorderRight-18;
    LONG list_width=width/3;
    if(list_width<v->list_min)list_width=v->list_min;
    if(list_width>width-v->detail_min)list_width=width-v->detail_min;
    if(list_width<v->list_min)return 0;
    v->x=w->BorderLeft+12+list_width;
    v->width=width-list_width;
    v->y=w->BorderTop+5;
    v->height=w->Height-w->BorderBottom-v->y-v->row-10;
    v->button_y=v->y+v->height-v->row-4;
    if(v->button_y-v->y<3*v->row+9)return 0;
    return 1;
}

int dolly_warnings_review(struct Window *parent,DollyWarnings *warnings) {
    WarningView v={0};
    struct Screen *screen=parent->WScreen;
    const DollyEndpoint *settings=NULL;
    struct RastPort measure=screen->RastPort;
    LONG inner_width,inner_height,min_width,min_height,max_width,max_height;
    struct MsgPort *timer_port=NULL;
    struct timerequest *timer=NULL;
    unsigned count=0,pending=0,line_capacity=0;
    int timer_open=0,ticking=0;
    int result=(warnings->action_all || warnings->resolve_rows)?-1:0,done=0,rebuild=1;
    char (*lines)[97]=NULL;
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
    SetFont(&measure,dolly_amiga_font(0));
    measure_warning_view(&v,&measure,warnings);
    min_width=v.list_min+v.detail_min+18;
    min_height=5*v.row+28;
    max_width=screen->Width;
    max_height=screen->Height-screen->BarHeight-1;
    inner_width=max_width-22;
    if(inner_width>540)inner_width=540;
    if(inner_width<min_width)inner_width=min_width;
    inner_height=max_height-screen->BarHeight-15;
    if(inner_height>10*v.row+28)inner_height=10*v.row+28;
    if(inner_height<min_height)inner_height=min_height;
    v.window=warnings->retained_window;
    warnings->retained_window=NULL;
    if(v.window) {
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
        WindowToFront(v.window);
        ActivateWindow(v.window);
    } else {
        v.window=OpenWindowTags(NULL,WA_PubScreen,(ULONG)screen,
        WA_Title,(ULONG)(warnings->window_title?warnings->window_title:"Dolly - Review warnings"),
        WA_InnerWidth,(ULONG)inner_width,
        WA_InnerHeight,(ULONG)inner_height,
        WA_Left,(ULONG)message_left(parent,inner_width+screen->WBorLeft+screen->WBorRight),
        WA_Top,(ULONG)message_top(parent,message_outer_height(screen,inner_height,1)),
        WA_MinWidth,120UL,WA_MinHeight,80UL,WA_MaxWidth,(ULONG)max_width,
        WA_MaxHeight,(ULONG)max_height,WA_SizeGadget,TRUE,WA_SizeBBottom,TRUE,
        WA_Activate,TRUE,WA_DragBar,TRUE,DOLLY_WINDOW_FRAME,WA_CloseGadget,TRUE,WA_SmartRefresh,TRUE,
        WA_IDCMP,LISTVIEWIDCMP|BUTTONIDCMP|CYCLEIDCMP|IDCMP_CLOSEWINDOW|IDCMP_REFRESHWINDOW|
                 IDCMP_RAWKEY|IDCMP_NEWSIZE,TAG_DONE);
        if(!v.window)goto out;
        position_open_message(parent,v.window);
        dolly_amiga_window_font(v.window,0);
    }
    if(!layout_warning_view(&v) || !WindowLimits(v.window,
           min_width+v.window->BorderLeft+v.window->BorderRight,
           min_height+v.window->BorderTop+v.window->BorderBottom,
           max_width,max_height))goto out;
    v.visual=GetVisualInfo(screen,TAG_DONE);
    v.info=GetScreenDrawInfo(screen);
    if(!v.visual || !v.info)goto out;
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
        if(rebuild) {
            unsigned needed=0;
            LONG text_bottom=v.button_y;
            if((warnings->mount_destination && warning==warnings->mount_summary) ||
               (warnings->select_restore_file && warning==warnings->restore_summary))
                text_bottom-=v.row;
            v.lines_per_page=(text_bottom-v.y-9)/v.row;
            if(!wrap_lines(v.window->RPort,warning->text,v.width-12,NULL,&needed,768,1))break;
            if(needed>line_capacity) {
                char (*larger)[97]=realloc(lines,needed*sizeof(*lines));
                if(!larger)break;
                lines=larger;
                line_capacity=needed;
            }
            count=0;
            if(!wrap_lines(v.window->RPort,warning->text,v.width-12,lines,&count,line_capacity,1))break;
            const int can_act=can_select && !remaining;
            if(!warning_controls(&v,warnings,warning,remaining,can_act))break;
            paint_warning(&v,(const char (*)[97])lines,count,can_act,warning->can_keep);
            if(result<0)result=0;
            rebuild=0;
        }
        dolly_amiga_frame_wait((1UL<<v.window->UserPort->mp_SigBit) |
             (ticking?(1UL<<timer_port->mp_SigBit):0UL));
        while((msg=dolly_amiga_frame_message(v.window->UserPort))!=NULL) {
            ULONG cls=msg->Class;
            UWORD code=msg->Code,id=0;
            if(cls==IDCMP_GADGETUP && msg->IAddress)id=((struct Gadget *)msg->IAddress)->GadgetID;
            if(cls==IDCMP_REFRESHWINDOW) {
                GT_BeginRefresh(v.window);
                GT_EndRefresh(v.window,TRUE);
            }
            GT_ReplyIMsg(msg);
            if(cls==IDCMP_CLOSEWINDOW || (cls==IDCMP_RAWKEY && code==0x45) || id==WARN_CANCEL) {
                if(warnings->information_only)result=1;
                done=1;
                break;
            }
            if(cls==IDCMP_NEWSIZE) {
                if(!layout_warning_view(&v))done=1;
                v.page=0;
                rebuild=1;
                continue;
            }
            if(id==WARN_MOUNT)v.mount_checked=code!=0;
            if(done || rebuild)continue;
            if(cls==IDCMP_REFRESHWINDOW)
                paint_warning(&v,(const char (*)[97])lines,count,can_select && !remaining,warning->can_keep);
            else if(id==WARN_LIST && code<warnings->count) {
                v.selected=code;
                v.page=0;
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
                    v.page=0;
                    rebuild=1;
                }
            } else if(id==WARN_ALTERNATE_CYCLE && warnings->alternate_cycle &&
                      warnings->alternate_cycle->eligible==3u && code<2u) {
                v.alternate_option=code;
            } else if(id==WARN_NEXT) {
                if(++v.page*v.lines_per_page>=count)v.page=0;
                paint_warning(&v,(const char (*)[97])lines,count,can_select && !remaining,warning->can_keep);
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
                        if(warnings->count>before)v.selected=before;
                        v.page=0;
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
                v.page=0;
                rebuild=1;
            }
        }
        if(!done && ticking && CheckIO(&timer->tr_node)) {
            WaitIO(&timer->tr_node);
            ticking=0;
            if(timer->tr_node.io_Error)break;
            --v.remaining;
            if(warnings->action_all || v.selected==timed_item)rebuild=1;
            if(v.remaining) {
                start_second(timer);
                ticking=1;
            }
        }
    }
out:
    if(ticking) {
        if(!CheckIO(&timer->tr_node))AbortIO(&timer->tr_node);
        WaitIO(&timer->tr_node);
    }
    if(timer_open)CloseDevice(&timer->tr_node);
    if(timer)DeleteIORequest(&timer->tr_node);
    if(timer_port)DeleteMsgPort(timer_port);
    if(v.window && !warnings->information_only && warnings->keep_window && result>0) {
        struct RastPort *rp=v.window->RPort;
        const char *preparing=warnings->keep_text?warnings->keep_text:"Preparing transfer...";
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
    } else if(v.window)dolly_amiga_frame_close(v.window);
    if(v.gadgets)FreeGadgets(v.gadgets);
    if(v.visual)FreeVisualInfo(v.visual);
    if(v.info)FreeScreenDrawInfo(screen,v.info);
    free(lines);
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
        (!has_detail || dolly_warning_add(&review,"Details",detail,NULL)) &&
        (!has_extra || dolly_warning_add(&review,extra_row,extra,NULL)) &&
        dolly_warnings_review(parent,&review)>0;
    dolly_warnings_clear(&review);
    if(shown)return;
    const size_t room=strlen(result)+(has_detail?strlen(detail)+12u:0u)+
                                    (has_extra?strlen(extra_row)+strlen(extra)+5u:0u)+1u;
    char *combined=(has_detail || has_extra)?malloc(room):NULL;
    if(combined)
        snprintf(combined,room,"%s%s%s%s%s%s%s",result,has_detail?"\n\nDetails:\n":"",
                 has_detail?detail:"",has_extra?"\n\n":"",has_extra?extra_row:"",
                 has_extra?":\n":"",has_extra?extra:"");
    dolly_amiga_easy_request(parent,title,combined?combined:result,"OK",NULL,NULL);
    free(combined);
}

void dolly_warnings_blocked(struct Window *parent,const char *title,const char *reason) {
    dolly_warnings_note(parent,title,"Operation blocked",reason,NULL,NULL,NULL);
}
