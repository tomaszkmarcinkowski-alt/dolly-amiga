#include "dolly_gui_minimum.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    DollyGuiMinMetrics m={0};
    DollyGuiMinimum a,b,c;
    m.border_left=4;m.border_right=4;
    m.border_top=12;m.border_bottom=4;
    m.padding_x=4;m.padding_y=2;
    m.line_height=8;
    m.heading_width=190;
    m.show_button_text_width=104;
    m.quit_button_text_width=80;
    m.footer_button_width=dolly_gui_progress_button_width(32);
    a=dolly_gui_measure_minimum(DOLLY_GUI_WINDOW_MAIN,m);
    b=dolly_gui_measure_minimum(DOLLY_GUI_WINDOW_SHEEP,m);
    assert(a.valid && b.valid);
    /* Equal-width buttons must each fit the longer 104px caption. */
    assert(a.outer_width>=2*(104+12)+6+8+8);
    assert(b.outer_width>=24*10+8+8+8);
    assert(b.outer_height>=140+4+12+4);
    /* Blocks, Errors, Pause, Show Log and Hide must all fit on the footer. */
    assert(b.outer_width>=80+6+80+6+76+6+76+6+76+8+8);
    m.footer_button_width=dolly_gui_progress_button_width(96);
    c=dolly_gui_measure_minimum(DOLLY_GUI_WINDOW_SHEEP,m);
    assert(c.valid && c.outer_width==b.outer_width+96);
    m.footer_button_width=0;
    /* A longer heading that still fits within the control-imposed
     * 320px client minimum must not enlarge the window.
     */
    m.heading_width=290;
    c=dolly_gui_measure_minimum(DOLLY_GUI_WINDOW_MAIN,m);
    assert(c.valid && c.outer_width==a.outer_width);
    /* Once measured text exceeds that minimum, the window must grow. */
    m.heading_width=400;
    c=dolly_gui_measure_minimum(DOLLY_GUI_WINDOW_MAIN,m);
    assert(c.valid && c.outer_width>a.outer_width);
    assert(c.outer_width>=400+2*m.padding_x+
                          m.border_left+m.border_right);
    m.heading_width=190;
    m.padding_x=2;
    c=dolly_gui_measure_minimum(DOLLY_GUI_WINDOW_SHEEP,m);
    assert(c.valid && c.outer_width<b.outer_width);
    m.line_height=0;
    assert(!dolly_gui_measure_minimum(DOLLY_GUI_WINDOW_MAIN,m).valid);
    assert(dolly_gui_progress_text_offset(121,32)==44);
    assert(dolly_gui_progress_text_offset(120,32)==44);
    assert(dolly_gui_progress_text_offset(120,120)==0);
    assert(dolly_gui_progress_text_offset(120,121)==0);
    assert(dolly_gui_progress_caption_width(300,150,56)==150);
    assert(dolly_gui_progress_caption_width(299,150,56)==56);
    assert(dolly_gui_progress_caption_width(112,150,56)==56);
    assert(dolly_gui_progress_caption_width(111,150,56)==0);
    assert(dolly_gui_progress_caption_width(0,150,56)==0);
    assert(dolly_gui_progress_button_width(48)==76);
    assert(dolly_gui_progress_button_width(88)==100);
    assert(dolly_gui_progress_button_width(132)==144);
    {
        uint32_t minimum[3]={180,120,190},widths[3];
        assert(dolly_gui_fit_three_columns(580,minimum,widths));
        assert(widths[0]==193 && widths[1]==193 && widths[2]==194);
        minimum[0]=210;minimum[2]=200;
        assert(dolly_gui_fit_three_columns(580,minimum,widths));
        assert(widths[0]==210 && widths[1]==170 && widths[2]==200);
        assert(dolly_gui_fit_three_columns(530,minimum,widths));
        assert(widths[0]==210 && widths[1]==120 && widths[2]==200);
        assert(!dolly_gui_fit_three_columns(529,minimum,widths));
        minimum[0]=UINT32_MAX;
        assert(!dolly_gui_fit_three_columns(UINT32_MAX,minimum,widths));
        minimum[1]=minimum[2]=0;
        assert(dolly_gui_fit_three_columns(UINT32_MAX,minimum,widths));
        assert(widths[0]==UINT32_MAX && widths[1]==0 && widths[2]==0);
    }
    assert(dolly_gui_vet_counter_separate(624,386,184,4)==0);
    assert(dolly_gui_vet_counter_separate(624,496,188,4)==1);
    assert(dolly_gui_vet_counter_separate(624,625,188,4)==-1);
    assert(dolly_gui_vet_counter_separate(624,496,625,4)==-1);
    assert(dolly_gui_vet_counter_separate(624,496,124,4)==0);
    assert(dolly_gui_vet_counter_separate(623,496,124,4)==1);
    assert(dolly_gui_vet_counter_separate(UINT32_MAX,UINT32_MAX,1u,UINT32_MAX)==1);
    {
        DollyWindowFit fit;
        assert(dolly_amiga_window_fits(&fit,628,238,628,238));
        assert(!dolly_amiga_window_fits(&fit,650,210,628,238) && fit.reason==1);
        assert(!dolly_amiga_window_fits(&fit,612,251,628,238) && fit.reason==2);
        assert(!dolly_amiga_window_fits(&fit,650,251,628,238) && fit.reason==3);
        assert(fit.required_width==650 && fit.required_height==251);
        assert(fit.available_width==628 && fit.available_height==238);
        assert(!dolly_amiga_window_fits(&fit,620,180,630,-2) && fit.available_height==0);
    }
    puts("GUI content-derived minimum: PASS");
    return 0;
}
