#include "dolly_amiga_locale.h"
#include "dolly_amiga_requester.h"
#include "dolly_amiga_fonts.h"
#include <exec/libraries.h>
#include <graphics/gfxbase.h>
#include <intuition/intuition.h>
#include <libraries/asl.h>
#include <proto/asl.h>
#include <proto/diskfont.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <string.h>
#include <stdio.h>

extern struct GfxBase *GfxBase;
extern struct Library *AslBase;
struct Library *DiskfontBase;
DollyFontChoice dolly_amiga_font_choice;
DollyFontChoice dolly_amiga_log_font_choice;
static DollyFontChoice applied_choice,applied_log_choice;
static struct TextFont *topaz,*screen_font,*gui_font,*log_font,*opened,*previous;
static struct TextFont *opened_log,*previous_log;
static struct TextAttr gui_attr,log_attr,topaz_attr;

static struct TextAttr font_attr(struct TextFont *font) {
    struct TextAttr attr;
    attr.ta_Name=(STRPTR)font->tf_Message.mn_Node.ln_Name;
    attr.ta_YSize=font->tf_YSize;
    attr.ta_Style=font->tf_Style;
    attr.ta_Flags=font->tf_Flags;
    return attr;
}
static int fixed_width(UBYTE flags) {
    return (flags&FPF_PROPORTIONAL)==0;
}
static struct TextFont *validate_choice(struct TextFont *font,UWORD size,int fixed_only) {
    if(!font || (font->tf_YSize==size && (!fixed_only || fixed_width(font->tf_Flags))))
        return font;
    CloseFont(font);
    return NULL;
}
static struct TextFont *load_choice(const DollyFontChoice *choice,int fixed_only) {
    struct TextAttr attr={(STRPTR)choice->name,choice->size,choice->style,0};
    struct TextFont *font=validate_choice(OpenFont(&attr),choice->size,fixed_only);
    if(!font && DiskfontBase)
        font=validate_choice(OpenDiskFont(&attr),choice->size,fixed_only);
    return font;
}
static void choose_log_default(void) {
    struct TextFont *system=GfxBase->DefaultFont;
    log_font=opened_log?opened_log:
        fixed_width(screen_font->tf_Flags)?screen_font:
        (system && fixed_width(system->tf_Flags))?system:topaz;
    if(log_font)log_attr=font_attr(log_font);
}
int dolly_amiga_fonts_init(struct Screen *screen) {
    struct TextAttr fallback={(STRPTR)"topaz.font",8,FS_NORMAL,FPF_ROMFONT};
    topaz=validate_choice(OpenFont(&fallback),fallback.ta_YSize,1);
    if(topaz)topaz_attr=font_attr(topaz);
    screen_font=screen->RastPort.Font?screen->RastPort.Font:topaz;
    if(!screen_font)return 0;
    DiskfontBase=OpenLibrary("diskfont.library",36);
    dolly_amiga_fonts_apply();
    return gui_font!=NULL && log_font!=NULL;
}
static int differs(const DollyFontChoice *a,const DollyFontChoice *b) {
    return strcmp(a->name,b->name)!=0 || a->size!=b->size || a->style!=b->style;
}
int dolly_amiga_fonts_changed(void) {
    return differs(&dolly_amiga_font_choice,&applied_choice) ||
           differs(&dolly_amiga_log_font_choice,&applied_log_choice);
}
void dolly_amiga_fonts_apply(void) {
    previous=opened;
    previous_log=opened_log;
    opened=dolly_amiga_font_choice.name[0]?load_choice(&dolly_amiga_font_choice,0):NULL;
    opened_log=dolly_amiga_log_font_choice.name[0]?load_choice(&dolly_amiga_log_font_choice,1):NULL;
    /* A version 9 file may still name a proportional font from an older
     * build. Revert to Auto in memory, without rewriting the file. */
    if(!opened_log)memset(&dolly_amiga_log_font_choice,0,sizeof(dolly_amiga_log_font_choice));
    gui_font=opened?opened:screen_font;
    gui_attr=font_attr(gui_font);
    applied_choice=dolly_amiga_font_choice;
    applied_log_choice=dolly_amiga_log_font_choice;
    choose_log_default();
}
struct TextFont *dolly_amiga_topaz(void) {return topaz;}
struct TextAttr *dolly_amiga_topaz_attr(void) {return topaz?&topaz_attr:NULL;}
int dolly_amiga_fonts_use_topaz(void) {
    if(!topaz || gui_font==topaz)return 0;
    gui_font=topaz;
    gui_attr=font_attr(gui_font);
    choose_log_default();
    return 1;
}
void dolly_amiga_fonts_release_previous(void) {
    if(previous)CloseFont(previous);
    previous=NULL;
    if(previous_log)CloseFont(previous_log);
    previous_log=NULL;
}
void dolly_amiga_fonts_close(void) {
    dolly_amiga_fonts_release_previous();
    if(opened_log)CloseFont(opened_log);
    if(opened)CloseFont(opened);
    if(topaz)CloseFont(topaz);
    if(DiskfontBase)CloseLibrary(DiskfontBase);
}
struct TextFont *dolly_amiga_font(int log_view) {
    return log_view?log_font:gui_font;
}
struct TextAttr *dolly_amiga_text_attr(int log_view) {
    return log_view?&log_attr:&gui_attr;
}
void dolly_amiga_window_font(struct Window *window,int log_view) {
    SetFont(window->RPort,dolly_amiga_font(log_view));
}
/* The legacy ASL font hook works with the V36 minimum as well as newer
 * ASL versions. TextAttr is the common prefix of V46+ TTextAttr. */
static ULONG fixed_font_filter(ULONG kind,const struct TextAttr *font,
                                      const struct FontRequester *request) {
    (void)request;
    return kind==FONF_DOWILDFUNC && font && fixed_width(font->ta_Flags);
}
int dolly_amiga_choose_font(struct Window *parent,DollyFontChoice *choice,int log_view) {
    struct FontRequester *request;
    DollyFontChoice selected={0};
    const struct TextAttr *initial=dolly_amiga_text_attr(log_view);
    int ok=0;
    LONG max_height=((LONG)parent->WScreen->Height-parent->WScreen->BarHeight-
                    parent->BorderTop-parent->BorderBottom-41)/12-5;
    if(log_view)max_height=24; /* The log needs only two visible rows. */
    if(max_height>16 && !log_view)max_height=16;
    if(max_height<6)return 0;
    if(!AslBase)return 0;
    request=AllocAslRequestTags(ASL_FontRequest,ASLFO_Window,(ULONG)parent,
        ASLFO_TitleText,(ULONG)(log_view?DOLLY_TEXT(DIALOG_LOG_FONT_TITLE):DOLLY_TEXT(DIALOG_GUI_FONT_TITLE)),
        ASLFO_InitialName,(ULONG)(choice->name[0]?(STRPTR)choice->name:initial->ta_Name),
        ASLFO_InitialSize,(ULONG)(choice->name[0]?choice->size:initial->ta_YSize),
        ASLFO_MinHeight,6UL,ASLFO_MaxHeight,(ULONG)max_height,
        log_view?ASLFO_Flags:TAG_IGNORE,(ULONG)FONF_DOWILDFUNC,
        log_view?ASLFO_HookFunc:TAG_IGNORE,(ULONG)fixed_font_filter,TAG_DONE);
    if(!request)return 0;
    if(AslRequest(request,NULL) && request->fo_Attr.ta_Name &&
       strlen((const char *)request->fo_Attr.ta_Name)<sizeof(selected.name) &&
       request->fo_Attr.ta_YSize>=6u && request->fo_Attr.ta_YSize<=(ULONG)max_height) {
        struct TextFont *font;
        strcpy(selected.name,(const char *)request->fo_Attr.ta_Name);
        selected.size=request->fo_Attr.ta_YSize;
        selected.style=request->fo_Attr.ta_Style;
        /* Validate the real font even if a name was typed manually. */
        font=load_choice(&selected,log_view);
        if(font) {
            CloseFont(font);
            *choice=selected;
            ok=1;
        } else if(log_view) {
            dolly_amiga_easy_request(parent,DOLLY_TEXT(DIALOG_FONT_TITLE),
                DOLLY_TEXT(DIALOG_NEED_FIXED),"OK",NULL,NULL);
        }
    }
    FreeAslRequest(request);
    return ok;
}


void dolly_amiga_window_error(struct Window *parent,const char *name,
                             const DollyWindowFit *fit,int retry) {
    char body[448];
    const char *why=fit->reason==1?DOLLY_TEXT(WIN_GEOMETRY_WIDTH):
                    fit->reason==2?DOLLY_TEXT(WIN_GEOMETRY_HEIGHT):
                    DOLLY_TEXT(WIN_GEOMETRY_BOTH);
    if(!fit->reason)
        snprintf(body,sizeof(body),DOLLY_FORMAT(WIN_OPEN_FAILED,"%s: the window could not be opened."),name);
    else
        snprintf(body,sizeof(body),DOLLY_FORMAT(WIN_GEOMETRY_FAILED,
            "%s: %s.\nRequired: %ld x %ld. Available: %ld x %ld."),name,why,
                 (long)fit->required_width,(long)fit->required_height,
                 (long)fit->available_width,(long)fit->available_height);
    if(retry) {
        size_t used=strlen(body);
        snprintf(body+used,sizeof(body)-used,"\n%s",DOLLY_TEXT(WIN_TOPAZ_TRIED));
    }
    /* Use the system requester, independent of Dolly's window measurements. */
    struct EasyStruct msg={sizeof(msg),0,(STRPTR)"Dolly",(STRPTR)"%s",(STRPTR)"OK"};
    ULONG args[]={(ULONG)body};
    if(!EasyRequestArgs(parent,&msg,NULL,args))puts(body);
}
