#ifndef DOLLY_AMIGA_GROUP_FRAME_H
#define DOLLY_AMIGA_GROUP_FRAME_H
#include <exec/types.h>
struct RastPort;
struct DrawInfo;
struct TextFont;

/* Shared full-height GadTools row for the main and settings windows. */
LONG dolly_amiga_group_gadget_height(const struct TextFont *font);

/* Width in pixels of one vertical highlight or shadow stroke. */
LONG dolly_amiga_group_stroke_x(const struct DrawInfo *info);
LONG dolly_amiga_group_inset_x(const struct DrawInfo *info);
LONG dolly_amiga_group_margin_y(const struct DrawInfo *info);
LONG dolly_amiga_group_window_gap_x(const struct DrawInfo *info);
LONG dolly_amiga_group_window_gap_y(const struct DrawInfo *info);

typedef struct DollyAmigaGroupFrame {
    LONG left,title_top,right,bottom;
    const char *caption; /* NULL for an uninterrupted top stroke */
} DollyAmigaGroupFrame;

/* Rectangle enclosing native gadgets. title_top is the text top, not
 * the top stroke: the stroke crosses the middle of the caption. */
void dolly_amiga_group_frame(struct RastPort *rp,const struct DrawInfo *info,
                            const DollyAmigaGroupFrame *frame);
/* Draw only the notched top edge, centered over a section or ListView.
 * Coordinates use an inclusive right edge and the top of the text. */
void dolly_amiga_section_heading(struct RastPort *rp,const struct DrawInfo *info,
                                LONG left,LONG title_top,LONG right,const char *caption);
#endif
