#ifndef DOLLY_AMIGA_DIAGNOSTIC_LOCALE_H
#define DOLLY_AMIGA_DIAGNOSTIC_LOCALE_H

#include "dolly_amiga_locale.h"
#include "dolly_block_source.h"

/* Localize at the GUI boundary, not in the portable status/report API. */
static inline const char *dolly_amiga_block_diagnostic(DollyBlockStatus status)
{
    switch(status) {
    case DOLLY_BLOCK_OK: return "OK";
    case DOLLY_BLOCK_EINVAL: return DOLLY_TEXT(DIAG_INVALID);
    case DOLLY_BLOCK_ERANGE: return DOLLY_TEXT(DIAG_RANGE);
    case DOLLY_BLOCK_ESHORT: return DOLLY_TEXT(DIAG_SHORT);
    case DOLLY_BLOCK_EIO: return DOLLY_TEXT(DIAG_IO);
    case DOLLY_BLOCK_ENOMEM: return DOLLY_TEXT(DIAG_MEMORY);
    case DOLLY_BLOCK_EUNSUPPORTED: return DOLLY_TEXT(DIAG_UNSUPPORTED);
    case DOLLY_BLOCK_EAMBIGUOUS:
    case DOLLY_BLOCK_EDEVICE: return DOLLY_TEXT(DIAG_DEVICE);
    default: return DOLLY_TEXT(DIAG_UNKNOWN);
    }
}

#endif
