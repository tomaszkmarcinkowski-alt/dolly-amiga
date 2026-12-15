#include "dolly_gui_minimum.h"
#include <limits.h>
static uint32_t max_u32(uint32_t a,uint32_t b){return a>b?a:b;}

int dolly_gui_fit_three_columns(uint32_t span,const uint32_t minimum[3],
                               uint32_t widths[3]) {
    uint32_t free_space=span,remaining,previous=0;
    unsigned i;
    for(i=0;i<3u;++i) {
        if(minimum[i]>free_space)return 0;
        free_space-=minimum[i];
    }
    remaining=span-free_space;
    for(i=0;i<2u;++i) {
        const uint32_t lower=previous+minimum[i];
        const uint32_t n=i+1u;
        uint32_t end=(span/3u)*n+(span%3u)*n/3u;
        remaining-=minimum[i];
        if(end<lower)end=lower;
        if(end>span-remaining)end=span-remaining;
        widths[i]=end-previous;
        previous=end;
    }
    widths[2]=span-previous;
    return 1;
}

uint32_t dolly_gui_progress_caption_width(uint32_t fill_space,uint32_t full_width,
                                         uint32_t elapsed_width) {
    uint32_t budget=fill_space/2u;
    if(full_width && full_width<=budget)return full_width;
    return elapsed_width<=budget?elapsed_width:0;
}

uint32_t dolly_gui_progress_text_offset(uint32_t span,uint32_t text_width) {
    return text_width<=span?(span-text_width)/2u:0;
}

DollyGuiMinimum dolly_gui_measure_minimum(DollyGuiWindowKind kind,
                                         DollyGuiMinMetrics m) {
    DollyGuiMinimum out={0,0,0};
    uint32_t client_w,client_h,w,h;
    if((kind!=DOLLY_GUI_WINDOW_MAIN && kind!=DOLLY_GUI_WINDOW_SHEEP) ||
       m.line_height<6 || m.line_height>64 ||
       m.padding_x>64 || m.padding_y>64 ||
       m.heading_width>8192 ||
       m.main_content_height>8192 ||
       m.main_build_label_width>8192 ||
       m.show_button_text_width>8192 ||
       m.quit_button_text_width>8192 ||
       m.footer_button_width>8192 ||
       m.border_left>128 || m.border_right>128 ||
       m.border_top>128 || m.border_bottom>128)
        return out;
    if(kind==DOLLY_GUI_WINDOW_MAIN) {
        /* Two GadTools buttons on one row; 12px text padding per button.
         * Main explanatory sentence is optional at very narrow widths.
         */
        /* Both buttons share an equal-width row in the current layout. */
        client_w=max_u32(m.heading_width,
                 2u*max_u32(m.show_button_text_width+12u,
                            m.quit_button_text_width+12u)+8u);
        /* Main shell: source/target BUTTON+TEXT, operation and medium Cycle gadgets,
         * description, two action rows, blocks, bottom status strip.
         * Minimum vertical client area follows the actual last control.
         */
        /* Progress at x=86, 66px well, build label with 6px
         * clearance at each side, 70px Stop/Quit with 6px gap. */
        client_w=max_u32(client_w,86u+66u+12u+
                         m.main_build_label_width+90u*2u+6u);
        /* The caller derives the bottommost extent from actual GUI
         * positions and widget sizes, not a historical fixed height. */
        client_h=max_u32(m.main_content_height,
                         m.line_height+4u);
    } else {
        /* The native caller also checks tile size against the pixel aspect. */
        client_w=max_u32(m.heading_width,24u*10u+8u);
        client_w=max_u32(client_w,80u+6u+80u+6u+
                         3u*max_u32(76u,m.footer_button_width)+12u);
        client_w=max_u32(client_w,120u+7u+46u);
        /* Fits current geometry: header, grid, bevel/bar and control row.
         * The grid formula has min cell_h=9 and requires ~140px.
         */
        client_h=max_u32(140u,m.line_height+11u+8u*9u+48u);
    }
    if(client_w>UINT32_MAX-m.padding_x*2u ||
       client_h>UINT32_MAX-m.padding_y*2u)
        return out;
    w=client_w+m.padding_x*2u;
    h=client_h+m.padding_y*2u;
    if(w>UINT32_MAX-m.border_left-m.border_right ||
       h>UINT32_MAX-m.border_top-m.border_bottom)
        return out;
    out.outer_width=w+m.border_left+m.border_right;
    out.outer_height=h+m.border_top+m.border_bottom;
    if(out.outer_width>32767u || out.outer_height>32767u)
        return out;
    out.valid=1;
    return out;
}

uint32_t dolly_gui_progress_button_width(uint32_t widest_label) {
    return widest_label>UINT32_MAX-12u?UINT32_MAX:max_u32(76u,widest_label+12u);
}

int dolly_gui_vet_counter_separate(uint32_t span,uint32_t buttons,
                                  uint32_t counter,uint32_t gap) {
    if (buttons>span || counter>span) return -1;
    const uint32_t free_span=span-buttons;
    return !(gap<=free_span && counter<=free_span-gap);
}
