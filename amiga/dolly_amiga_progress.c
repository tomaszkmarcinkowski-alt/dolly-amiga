#include "dolly_amiga_progress.h"
#include "dolly_gui_minimum.h"
#include <graphics/rastport.h>
#include <graphics/gfxmacros.h>
#include <intuition/screens.h>
#include <libraries/gadtools.h>
#include <proto/gadtools.h>
#include <proto/graphics.h>
#include <utility/tagitem.h>
#include <string.h>

const char *dolly_amiga_progress_dismiss_label(int active) {
    return active?"Hide":"Close";
}

DollyAmigaProgressFooter dolly_amiga_progress_footer(struct RastPort *rp,
    LONG right,LONG bottom,LONG bar_h,int label_row) {
    DollyAmigaProgressFooter f;
    static const char *const labels[]={
        "Pause","Resume","Stop","RDB...","Save log...","Show Log",
        "Hide","Close","Abort","Undelete"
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

void dolly_amiga_draw_progress(struct RastPort *rp,APTR visual,const UWORD *pens,
                               LONG left,LONG top,LONG right,LONG height,
                               ULONG filled,const char *caption,int frame,int disabled) {
    const LONG span=dolly_amiga_progress_span(left,right);
    if(!span || height<5)return;
    const LONG inner=left+2, bottom=top+height-3;
    const LONG split=inner+(filled<(ULONG)span?(LONG)filled:span);
    SetDrMd(rp,JAM1);
    if(frame) {
        struct TagItem tags[]={
            {GT_VisualInfo,(ULONG)visual},
            {GTBB_Recessed,TRUE},
            {TAG_DONE,0}
        };
        DrawBevelBoxA(rp,left,top,right-left+1,height,tags);
    }
    if(split>inner) {
        SetAPen(rp,pens[FILLPEN]);
        RectFill(rp,inner,top+2,split-1,bottom);
    }
    if(split<inner+span) {
        SetAPen(rp,pens[BACKGROUNDPEN]);
        RectFill(rp,split,top+2,inner+span-1,bottom);
    }

    /* JAM1 preserves the fill between and around the glyphs. Measuring the
     * actual font keeps the caption stationary as the fill crosses its centre. */
    const ULONG length=(ULONG)strlen(caption);
    const LONG width=TextLength(rp,(STRPTR)caption,length);
    if(length && width>0 && width<=span && rp->TxHeight<=height) {
        const LONG x=inner+(LONG)dolly_gui_progress_text_offset((uint32_t)span,(uint32_t)width);
        const LONG baseline=top+(height-rp->TxHeight)/2+rp->TxBaseline;
        SetAPen(rp,pens[TEXTPEN]);
        Move(rp,x,baseline);
        Text(rp,(STRPTR)caption,length);
    }
    if(disabled) {
        /* Ghost the complete control after painting the caption, as GadTools does. */
        static UWORD pattern[]={0xaaaa,0x5555};
        SetAPen(rp,pens[BACKGROUNDPEN]);
        SetAfPt(rp,pattern,1);
        RectFill(rp,left,top,right,top+height-1);
        SetAfPt(rp,NULL,0);
    }
}
