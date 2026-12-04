#include "dolly_amiga_progress.h"
#include "dolly_gui_minimum.h"
#include <graphics/rastport.h>
#include <intuition/screens.h>
#include <libraries/gadtools.h>
#include <proto/gadtools.h>
#include <proto/graphics.h>
#include <utility/tagitem.h>
#include <string.h>

LONG dolly_amiga_progress_span(LONG left,LONG right) {
    return right-left>3?right-left-3:0;
}

void dolly_amiga_draw_progress(struct RastPort *rp,APTR visual,const UWORD *pens,
                               LONG left,LONG top,LONG right,LONG height,
                               ULONG filled,const char *caption,int frame) {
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
}
