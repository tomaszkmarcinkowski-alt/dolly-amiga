#ifndef DOLLY_AMIGA_INVENTORY_VIEW_H
#define DOLLY_AMIGA_INVENTORY_VIEW_H
#include "dolly_endpoint.h"
#include <intuition/intuition.h>
#include <intuition/screens.h>
/* One Information window. Its rows and scan state only exist while open. */
int dolly_inventory_view_open(struct Window *parent,struct Screen *screen,
                              const DollyEndpoint *source);
ULONG dolly_inventory_view_signal(void);
void dolly_inventory_view_pump(void);
void dolly_inventory_view_close(void);
void dolly_inventory_view_refresh_font(void);
#endif
