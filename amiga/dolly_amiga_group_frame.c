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

typedef struct DollyCaptionNotch {
    LONG x,left,right;
    ULONG chars;
} DollyCaptionNotch;

static int caption_notch(struct RastPort *rp,LONG left,LONG right,LONG side,
                          const char *caption,int fit,DollyCaptionNotch *notch) {
    *notch=(DollyCaptionNotch){0};
    notch->chars=caption?(ULONG)strlen(caption):0;
    if(!notch->chars)return 1;
    LONG pad=TextLength(rp,(STRPTR)" ",1);
    if(pad<2)pad=2;
    while(notch->chars) {
        const LONG width=TextLength(rp,(STRPTR)caption,notch->chars);
        notch->x=left+(right-left+1-width)/2;
        notch->left=notch->x-pad-1;
        notch->right=notch->x+width+pad;
        if(notch->left>=left+2*side+1 && notch->right<=right-2*side-1)return 1;
        if(!fit)return 0;
        --notch->chars;
    }
    return 0;
}

static void caption_draw(struct RastPort *rp,UWORD pen,LONG top,
                          const char *caption,const DollyCaptionNotch *notch) {
    if(!notch->chars)return;
    SetAPen(rp,pen);
    Move(rp,notch->x,top+rp->TxBaseline);
    Text(rp,(STRPTR)caption,notch->chars);
}

void dolly_amiga_section_heading(struct RastPort *rp,const struct DrawInfo *info,
                                LONG left,LONG title_top,LONG right,const char *caption) {
    DollyCaptionNotch notch;
    if(!rp || right<=left || !caption_notch(rp,left,right,dolly_amiga_group_stroke_x(info),
                                            caption,1,&notch))return;
    const LONG y=title_top+(rp->TxHeight-1)/2;
    const UBYTE pen=rp->FgPen,mode=rp->DrawMode;
    SetDrMd(rp,JAM1);
    if(info) {
        const UWORD *pens=info->dri_Pens;
        SetAPen(rp,pens[SHADOWPEN]);
        stroke(rp,left,y,notch.chars?notch.left:right,y);
        if(notch.chars)stroke(rp,notch.right,y,right,y);
        SetAPen(rp,pens[SHINEPEN]);
        stroke(rp,left,y+1,notch.chars?notch.left:right,y+1);
        if(notch.chars)stroke(rp,notch.right,y+1,right,y+1);
    }
    caption_draw(rp,info?info->dri_Pens[TEXTPEN]:pen,title_top,caption,&notch);
    SetAPen(rp,pen);
    SetDrMd(rp,mode);
}

void dolly_amiga_group_frame(struct RastPort *rp,const struct DrawInfo *info,
                            const DollyAmigaGroupFrame *f) {
    const UWORD *pens=info->dri_Pens;
    const LONG side=dolly_amiga_group_stroke_x(info);
    const LONG x=f->left,r=f->right,b=f->bottom;
    const LONG y=f->title_top+(rp->TxHeight-1)/2;
    DollyCaptionNotch notch;
    if(r-x<4*side || b<=y+3 ||
       !caption_notch(rp,x,r,side,f->caption,0,&notch))return;
    const UBYTE pen=rp->FgPen,mode=rp->DrawMode;
    SetDrMd(rp,JAM1);
    /* Leave a real notch in both strokes; nothing is cleared behind the
     * heading or inside the frame, so redraw cannot erase a gadget. */
    SetAPen(rp,pens[SHADOWPEN]);
    for(LONG i=0;i<side;++i) {
        stroke(rp,x+i,b-1,x+i,y);
        stroke(rp,r-side-i,y+2,r-side-i,b-1);
    }
    stroke(rp,x,y,notch.chars?notch.left:r-side,y);
    if(notch.chars)stroke(rp,notch.right,y,r-side,y);
    stroke(rp,x+2*side,b-1,r-side,b-1);
    SetAPen(rp,pens[SHINEPEN]);
    for(LONG i=0;i<side;++i) {
        stroke(rp,x+side+i,b,x+side+i,y+1);
        stroke(rp,r-i,y+1,r-i,b);
    }
    stroke(rp,x+side,y+1,notch.chars?notch.left:r,y+1);
    if(notch.chars)stroke(rp,notch.right,y+1,r,y+1);
    stroke(rp,r,b,x+side,b);

    caption_draw(rp,pens[TEXTPEN],f->title_top,f->caption,&notch);
    SetAPen(rp,pen);
    SetDrMd(rp,mode);
}
