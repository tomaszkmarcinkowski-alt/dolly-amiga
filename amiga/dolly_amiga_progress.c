#include "dolly_amiga_locale.h"
#include "dolly_amiga_progress.h"
#include "dolly_gui_minimum.h"
#include <graphics/rastport.h>
#include <graphics/gfx.h>
#include <graphics/gfxbase.h>
#include <graphics/gfxmacros.h>
#include <intuition/screens.h>
#include <libraries/gadtools.h>
#include <proto/gadtools.h>
#include <proto/graphics.h>
#include <utility/tagitem.h>
#include <string.h>

const char *dolly_amiga_progress_dismiss_label(int active) {
    return active?DOLLY_TEXT(MAIN_HIDE):DOLLY_TEXT(MAIN_CLOSE);
}

DollyAmigaProgressFooter dolly_amiga_progress_footer(struct RastPort *rp,
    LONG right,LONG bottom,LONG bar_h,int label_row) {
    DollyAmigaProgressFooter f;
    const char *const labels[]={
        DOLLY_TEXT(PAUSE),DOLLY_TEXT(RESUME),DOLLY_TEXT(STOP),"RDB...",
        DOLLY_TEXT(MAIN_SAVE_LOG),DOLLY_TEXT(MAIN_SHOW_LOG),DOLLY_TEXT(MAIN_HIDE),
        DOLLY_TEXT(MAIN_CLOSE),DOLLY_TEXT(MAIN_ABORT),DOLLY_TEXT(UNDELETE)
    };
    ULONG widest=0;
    for(unsigned i=0;i<sizeof(labels)/sizeof(labels[0]);++i) {
        const ULONG width=(ULONG)TextLength(rp,(STRPTR)labels[i],strlen(labels[i]));
        if(width>widest)widest=width;
    }
    /* Every state, including Hide -> Close and Pause -> RDB..., keeps the
     * same geometry. The installed font, not character count, sets width. */
    f.button_w=(LONG)dolly_gui_progress_button_width(widest);
    f.hide_x=right-f.button_w+1;
    f.log_x=f.hide_x-f.button_w-6;
    f.action_x=f.log_x-f.button_w-6;
    f.controls_h=rp->TxHeight+4;
    if(f.controls_h<15)f.controls_h=15;
    f.controls_y=bottom-f.controls_h+1;
    /* The Sheep Counter has separate labels over its number gadgets.
     * Inline counters do not need that otherwise-empty font-height row. */
    f.bar_y=f.controls_y-8-bar_h-(label_row?rp->TxHeight:0);
    return f;
}

LONG dolly_amiga_progress_span(LONG left,LONG right) {
    return right-left>3?right-left-3:0;
}

/* A single scratch surface, shared by Dolly's GUI task. On 3.x the
 * screen is changed only after the new fill and caption are both ready. */
static struct BitMap *progress_surface,*progress_friend;
static LONG surface_w,surface_h,failed_w,failed_h;
static ULONG surface_depth;

void dolly_amiga_progress_release(void) {
    if(progress_surface) {
        WaitBlit();
        FreeBitMap(progress_surface);
        progress_surface=NULL;
    }
    progress_friend=NULL;
    surface_w=surface_h=failed_w=failed_h=0;
    surface_depth=0;
}

static struct BitMap *progress_bitmap(struct BitMap *friend,LONG w,LONG h) {
    if(!GfxBase || GfxBase->LibNode.lib_Version<39 || !friend ||
       w<=0 || h<=0 || w>2048 || h>64)return NULL;
    const ULONG depth=GetBitMapAttr(friend,BMA_DEPTH);
    if(!depth || depth>32)return NULL;
    if(progress_friend!=friend || surface_depth!=depth) {
        dolly_amiga_progress_release();
        progress_friend=friend;
        surface_depth=depth;
    }
    if(progress_surface && w<=surface_w && h<=surface_h)return progress_surface;
    const LONG next_w=surface_w>w?surface_w:w;
    const LONG next_h=surface_h>h?surface_h:h;
    /* Do not keep trying for the same or a larger rectangle each tick.
     * A smaller window may fit even if the previous allocation failed. */
    if(failed_w && next_w>=failed_w && next_h>=failed_h)return NULL;
    struct BitMap *new_surface=AllocBitMap(next_w,next_h,depth,0,friend);
    if(!new_surface) {
        failed_w=next_w;
        failed_h=next_h;
        return NULL;
    }
    if(progress_surface) {
        WaitBlit();
        FreeBitMap(progress_surface);
    }
    progress_surface=new_surface;
    surface_w=next_w;
    surface_h=next_h;
    failed_w=failed_h=0;
    return progress_surface;
}

static void paint_progress_body(struct RastPort *rp,const UWORD *pens,
                                LONG x,LONG y,LONG span,LONG h,LONG filled,
                                const char *caption) {
    const LONG bottom=y+h-1;
    SetDrMd(rp,JAM1);
    if(filled) {
        SetAPen(rp,pens[FILLPEN]);
        RectFill(rp,x,y,x+filled-1,bottom);
    }
    if(filled<span) {
        SetAPen(rp,pens[BACKGROUNDPEN]);
        RectFill(rp,x+filled,y,x+span-1,bottom);
    }
    const ULONG length=(ULONG)strlen(caption);
    const LONG width=TextLength(rp,(STRPTR)caption,length);
    if(length && width>0 && width<=span && rp->TxHeight<=h+4) {
        const LONG offset=(LONG)dolly_gui_progress_text_offset((uint32_t)span,(uint32_t)width);
        SetAPen(rp,pens[TEXTPEN]);
        Move(rp,x+offset,y+(h+4-rp->TxHeight)/2-2+rp->TxBaseline);
        Text(rp,(STRPTR)caption,length);
    }
}

void dolly_amiga_draw_progress(struct RastPort *rp,APTR visual,const UWORD *pens,
                               LONG left,LONG top,LONG right,LONG height,
                               ULONG filled,const char *caption,int frame,int disabled) {
    const LONG span=dolly_amiga_progress_span(left,right);
    if(!span || height<5)return;
    const LONG inner=left+2,body_h=height-4;
    const LONG shown=filled<(ULONG)span?(LONG)filled:span;
    SetDrMd(rp,JAM1);
    if(frame) {
        struct TagItem tags[]={
            {GT_VisualInfo,(ULONG)visual},
            {GTBB_Recessed,TRUE},
            {TAG_DONE,0}
        };
        DrawBevelBoxA(rp,left,top,right-left+1,height,tags);
    }
    struct BitMap *bitmap=NULL;
    if(!disabled && rp->Font && rp->TxHeight<=body_h)
        bitmap=progress_bitmap(rp->BitMap,span,body_h);
    if(bitmap) {
        struct RastPort buffered;
        InitRastPort(&buffered);
        buffered.BitMap=bitmap;
        SetFont(&buffered,rp->Font);
        paint_progress_body(&buffered,pens,0,0,span,body_h,shown,caption);
        ClipBlit(&buffered,0,0,rp,inner,top+2,span,body_h,0xc0);
    } else {
        /* OS 2.x and low-memory/unsupported screens use the direct path. */
        paint_progress_body(rp,pens,inner,top+2,span,body_h,shown,caption);
    }
    if(disabled) {
        /* Ghost the whole control, including caption and static frame. */
        static UWORD pattern[]={0xaaaa,0x5555};
        SetAPen(rp,pens[BACKGROUNDPEN]);
        SetAfPt(rp,pattern,1);
        RectFill(rp,left,top,right,top+height-1);
        SetAfPt(rp,NULL,0);
    }
}
