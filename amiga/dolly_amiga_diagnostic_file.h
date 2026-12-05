#ifndef DOLLY_AMIGA_DIAGNOSTIC_FILE_H
#define DOLLY_AMIGA_DIAGNOSTIC_FILE_H
#include "dolly_block_source.h"
#include <dos/dos.h>
#include <exec/ports.h>

/* Borrows a private, already opened read-only file handle. The block
 * source must be closed before disposing the reader or closing the file. */
typedef struct DollyAmigaDiagnosticFile {
    BPTR file;
    struct MsgPort *reply;
    uint64_t position;
    int position_known;
} DollyAmigaDiagnosticFile;

DollyBlockStatus dolly_amiga_diagnostic_open(DollyAmigaDiagnosticFile *reader,
                                           BPTR file,DollyBlockSource **source,
                                           uint64_t *size);
void dolly_amiga_diagnostic_dispose(DollyAmigaDiagnosticFile *reader);
#endif
