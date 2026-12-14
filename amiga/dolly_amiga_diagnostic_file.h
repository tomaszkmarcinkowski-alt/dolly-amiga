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
/* Shared 64-bit positioning for private staged output, with no legacy
 * fallback. Begin verifies an empty file and its real position. */
DollyBlockStatus dolly_amiga_file64_begin_empty(DollyAmigaDiagnosticFile *,BPTR);
int dolly_amiga_file64_position_is(DollyAmigaDiagnosticFile *,uint64_t);
int dolly_amiga_file64_seek(DollyAmigaDiagnosticFile *,uint64_t);
int dolly_amiga_file64_extent_is(DollyAmigaDiagnosticFile *,uint64_t);
void dolly_amiga_diagnostic_dispose(DollyAmigaDiagnosticFile *reader);

/* True only when the handler reports that the object does not exist. */
int dolly_amiga_path_unused(const char *path);

typedef enum DollyDiagnosticReportResult {
    DOLLY_REPORT_SAVED,
    DOLLY_REPORT_TARGET_UNAVAILABLE,
    DOLLY_REPORT_STAGE_UNAVAILABLE,
    DOLLY_REPORT_WRITE_FAILED,
    DOLLY_REPORT_STAGE_REMAINS
} DollyDiagnosticReportResult;
typedef int (*DollyDiagnosticReportWriter)(BPTR file,void *context);
/* The caller must first admit the destination (e.g. RAM: for a live
 * device audit). Never publish a partial report or replace a target. */
DollyDiagnosticReportResult dolly_amiga_save_diagnostic_report(const char *path,
                    DollyDiagnosticReportWriter write_report,void *context);
int dolly_amiga_report_line(BPTR file,const char *line);
#endif
