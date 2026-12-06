#ifndef DOLLY_AMIGA_PROGRESS_H
#define DOLLY_AMIGA_PROGRESS_H

#include <exec/types.h>

struct RastPort;

typedef struct DollyAmigaProgressFooter {
    LONG action_x,log_x,hide_x,button_w,controls_y,controls_h,bar_y;
} DollyAmigaProgressFooter;
const char *dolly_amiga_progress_dismiss_label(int active);
DollyAmigaProgressFooter dolly_amiga_progress_footer(struct RastPort *rp,
    LONG right,LONG bottom,LONG bar_h,int label_row);

/* All progress windows use the same recessed well. Coordinates are inclusive
 * horizontally; height is the entire frame, not the height of the text. */
void dolly_amiga_progress_release(void);
LONG dolly_amiga_progress_span(LONG left,LONG right);
void dolly_amiga_draw_progress(struct RastPort *rp,APTR visual,const UWORD *pens,
                               LONG left,LONG top,LONG right,LONG height,
                               ULONG filled,const char *caption,int frame,int disabled);
#endif
