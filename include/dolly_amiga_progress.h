#ifndef DOLLY_AMIGA_PROGRESS_H
#define DOLLY_AMIGA_PROGRESS_H

#include <exec/types.h>

struct RastPort;

/* All progress windows use the same recessed well. Coordinates are inclusive
 * horizontally; height is the entire frame, not the height of the text. */
LONG dolly_amiga_progress_span(LONG left,LONG right);
void dolly_amiga_draw_progress(struct RastPort *rp,APTR visual,const UWORD *pens,
                               LONG left,LONG top,LONG right,LONG height,
                               ULONG filled,const char *caption,int frame);
#endif
