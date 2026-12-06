#ifndef DOLLY_AMIGA_FRAME_H
#define DOLLY_AMIGA_FRAME_H

#include <exec/types.h>
#include <intuition/intuition.h>

/* Zoom is provided by Intuition when the window has a size gadget.
 * Deliberately do not request WA_Zoom for fixed-size windows. */
#define DOLLY_WINDOW_FRAME WA_DepthGadget,(ULONG)TRUE,dolly_amiga_iconify_tag(),(ULONG)TRUE

ULONG dolly_amiga_iconify_tag(void);
struct IntuiMessage *dolly_amiga_frame_message(struct MsgPort *port);
void dolly_amiga_frame_wait(ULONG signals);
void dolly_amiga_frame_wait_port(struct MsgPort *port);
void dolly_amiga_frame_close(struct Window *window);
void dolly_amiga_frame_front(struct Window *window);
void dolly_amiga_frame_dispose(void);

#endif
