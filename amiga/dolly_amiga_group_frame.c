#include "dolly_amiga_group_frame.h"
#include <intuition/screens.h>
#include <graphics/rastport.h>
#include <graphics/text.h>
#include <proto/graphics.h>
#include <string.h>

static void stroke(struct RastPort *rp,LONG x,LONG y,LONG xx,LONG yy) {
    Move(rp,x,y);
    Draw(rp,xx,yy);
}

LONG dolly_amiga_group_gadget_height(const struct TextFont *font) {
    const LONG height=font->tf_YSize+4;
    return height>15?height:15;
}

LONG dolly_amiga_group_stroke_x(const struct DrawInfo *info) {
    return info && info->dri_Resolution.X!=info->dri_Resolution.Y?2:1;
}

LONG dolly_amiga_group_inset_x(const struct DrawInfo *info) {
    const LONG side=dolly_amiga_group_stroke_x(info);
    return 2*side+(2+side); /* bevel plus horizontal padding */
}

LONG dolly_amiga_group_margin_y(const struct DrawInfo *info) {
    return dolly_amiga_group_stroke_x(info)==1?2:1;
}

LONG dolly_amiga_group_window_gap_x(const struct DrawInfo *info) {
    return 2*dolly_amiga_group_stroke_x(info);
}

LONG dolly_amiga_group_window_gap_y(const struct DrawInfo *info) {
    if(!info || !info->dri_Resolution.X || !info->dri_Resolution.Y)return 2;
    const LONG x=info->dri_Resolution.X,y=info->dri_Resolution.Y;
    /* Match the physical size of the side gaps, rounded to the nearest row. */
    const LONG rows=(dolly_amiga_group_window_gap_x(info)*x+y/2)/y;
    return rows>0?rows:1;
}

void dolly_amiga_group_frame(struct RastPort *rp,const struct DrawInfo *info,
                            const DollyAmigaGroupFrame *f) {
    const UWORD *pens=info->dri_Pens;
    const LONG side=dolly_amiga_group_stroke_x(info);
    const LONG x=f->left,r=f->right,b=f->bottom;
    const LONG y=f->title_top+(rp->TxHeight-1)/2;
    const ULONG chars=f->caption?(ULONG)strlen(f->caption):0;
    LONG text=0,split_left=0,split_right=0;
    if(r-x<4*side || b<=y+3)return;
    if(chars) {
        LONG pad=TextLength(rp,(STRPTR)" ",1);
        if(pad<2)pad=2;
        const LONG width=TextLength(rp,(STRPTR)f->caption,chars);
        text=x+(r-x+1-width)/2;
        split_left=text-pad-1;
        split_right=text+width+pad;
        if(split_left<x+2*side+1 || split_right>r-2*side-1)return;
    }

    const UBYTE pen=rp->FgPen,mode=rp->DrawMode;
    SetDrMd(rp,JAM1);
    /* Leave a real notch in both strokes; nothing is cleared behind the
     * heading or inside the frame, so redraw cannot erase a gadget. */
    SetAPen(rp,pens[SHADOWPEN]);
    for(LONG i=0;i<side;++i) {
        stroke(rp,x+i,b-1,x+i,y);
        stroke(rp,r-side-i,y+2,r-side-i,b-1);
    }
    stroke(rp,x,y,chars?split_left:r-side,y);
    if(chars)stroke(rp,split_right,y,r-side,y);
    stroke(rp,x+2*side,b-1,r-side,b-1);
    SetAPen(rp,pens[SHINEPEN]);
    for(LONG i=0;i<side;++i) {
        stroke(rp,x+side+i,b,x+side+i,y+1);
        stroke(rp,r-i,y+1,r-i,b);
    }
    stroke(rp,x+side,y+1,chars?split_left:r,y+1);
    if(chars)stroke(rp,split_right,y+1,r,y+1);
    stroke(rp,r,b,x+side,b);

    if(chars) {
        SetAPen(rp,pens[TEXTPEN]);
        Move(rp,text,f->title_top+rp->TxBaseline);
        Text(rp,(STRPTR)f->caption,chars);
    }
    SetAPen(rp,pen);
    SetDrMd(rp,mode);
}
