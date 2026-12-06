#ifndef DOLLY_AMIGA_DIALOG_STYLE_H
#define DOLLY_AMIGA_DIALOG_STYLE_H

#include <exec/types.h>
struct Gadget;
struct RastPort;
struct Window;

struct Gadget *dolly_amiga_dialog_button(struct Gadget *last,APTR visual,
                                       LONG x,LONG y,LONG width,LONG height,
                                       UWORD id,const char *label,int disabled);
LONG dolly_amiga_dialog_button_width(struct RastPort *rp,const char *label);
void dolly_amiga_dialog_panel(struct Window *window,APTR visual,
                             LONG x,LONG y,LONG width,LONG height);

#endif
