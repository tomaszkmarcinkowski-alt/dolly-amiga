#ifndef DOLLY_GUI_MINIMUM_H
#define DOLLY_GUI_MINIMUM_H
/* Portable input contract: every width is an ACTUAL measured pixel width.
 * No text metrics, GadTools or Intuition structures are guessed here.
 */
#include <stdint.h>
typedef enum DollyGuiWindowKind {
    DOLLY_GUI_WINDOW_MAIN=0,
    DOLLY_GUI_WINDOW_SHEEP=1
} DollyGuiWindowKind;
typedef struct DollyGuiMinMetrics {
    uint32_t border_left,border_right,border_top,border_bottom;
    uint32_t padding_x,padding_y;
    uint32_t line_height;
    /* Main-window layout's measured lowest extent (client coordinates). */
    uint32_t main_content_height;
    uint32_t main_build_label_width;
    uint32_t heading_width;
    uint32_t show_button_text_width;
    uint32_t quit_button_text_width;
    uint32_t footer_button_width; /* Includes padding; same for all buttons. */
} DollyGuiMinMetrics;
typedef struct DollyGuiMinimum {
    uint32_t outer_width,outer_height;
    uint8_t valid;
} DollyGuiMinimum;
/* Returns valid=0 for bad/unrepresentable inputs.
 * Optional explanatory text is not a min-size constraint; renderer must
 * suppress/wrap it if it does not fit. All controls remain mandatory.
 */
DollyGuiMinimum dolly_gui_measure_minimum(DollyGuiWindowKind kind,
                                         DollyGuiMinMetrics metrics);
/* Fit three independently measured columns into a span excluding gaps.
 * Preserve the equal-column boundaries wherever their minima allow. */
int dolly_gui_fit_three_columns(uint32_t span,const uint32_t minimum[3],
                               uint32_t widths[3]);
/* Widths include their padding. Preserve at least half the space left
 * after reserving the mandatory percentage for the fill. */
uint32_t dolly_gui_progress_caption_width(uint32_t fill_space,uint32_t full_width,
                                         uint32_t elapsed_width);
/* Shared button width for a measured widest label, including padding. */
uint32_t dolly_gui_progress_button_width(uint32_t widest_label);
/* 0 if all fit on one row, 1 if counter needs its own row, -1 if
 * even separate rows cannot fit their mandatory contents. */
int dolly_gui_vet_counter_separate(uint32_t span,uint32_t buttons,
                                  uint32_t counter,uint32_t gap);
/* Centred offset in a pixel span; 0 when the caption cannot fit. */
uint32_t dolly_gui_progress_text_offset(uint32_t span,uint32_t text_width);
typedef struct DollyWindowFit {
    int32_t required_width,required_height,available_width,available_height;
    unsigned reason; /* Bit 0: width; bit 1: height. */
} DollyWindowFit;
static inline int dolly_amiga_window_fits(DollyWindowFit *fit,
        int32_t rw,int32_t rh,int32_t aw,int32_t ah) {
    fit->required_width=rw;fit->required_height=rh;
    fit->available_width=aw>0?aw:0;fit->available_height=ah>0?ah:0;
    fit->reason=(rw>aw?1u:0u)|(rh>ah?2u:0u);
    return !fit->reason;
}
#endif
