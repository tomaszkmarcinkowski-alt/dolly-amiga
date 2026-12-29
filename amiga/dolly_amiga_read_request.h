#ifndef DOLLY_AMIGA_READ_REQUEST_H
#define DOLLY_AMIGA_READ_REQUEST_H
#include "dolly_read_retry.h"
#ifdef DOLLY_AMIGA_MOCK
#include "amiga_mock_exec.h"
#else
#include <exec/io.h>
#include <exec/errors.h>
#include <devices/trackdisk.h>
#include <devices/scsidisk.h>
#include <proto/exec.h>
#endif
static inline DollyBlockStatus dolly_amiga_request_error(const struct IOStdReq *request) {
    switch(request->io_Error) {
    case IOERR_NOCMD:
    case TDERR_BadDriveType: return DOLLY_BLOCK_EUNSUPPORTED;
    case IOERR_BADLENGTH:
    case IOERR_BADADDRESS:
    case HFERR_SelfUnit: return DOLLY_BLOCK_EINVAL;
    case TDERR_NoMem: return DOLLY_BLOCK_ENOMEM;
    case IOERR_OPENFAIL:
    case IOERR_ABORTED:
    case IOERR_UNITBUSY:
    case IOERR_SELFTEST:
    case TDERR_WriteProt:
    case TDERR_DiskChanged:
    case TDERR_BadUnitNum:
    case TDERR_DriveInUse:
    case TDERR_PostReset:
    case HFERR_SelTimeout:
    case HFERR_NoBoard: return DOLLY_BLOCK_EDEVICE;
    case TDERR_NoSecHdr:
    case TDERR_BadSecID:
    case TDERR_BadHdrSum:
    case TDERR_BadSecSum:
    case TDERR_TooFewSecs:
    case TDERR_BadSecHdr: return DOLLY_BLOCK_EIO;
    }
    /* DMA, parity, phase, generic status, seek/reset anomalies, unknown
     * controller errors and an unexplained failed DoIO are NOT evidence
     * of an unreadable media sector. Retry, but never synthesize data. */
    return DOLLY_BLOCK_EAMBIGUOUS;
}
/* Reset all input and output fields, including NSD's high offset, every time. */
static inline DollyBlockStatus dolly_amiga_read_request(struct IOStdReq *request,
    UWORD command,uint64_t offset,void *buffer,size_t bytes,unsigned retry_limit,uint32_t *retries) {
    DollyBlockStatus status;
    unsigned attempt=0;
    do {
        request->io_Command=command;
        request->io_Flags=0;
        request->io_Error=0;
        request->io_Offset=(ULONG)offset;
        request->io_Actual=(ULONG)(offset>>32);
        request->io_Data=buffer;
        request->io_Length=(ULONG)bytes;
        status=(DoIO((struct IORequest *)request) || request->io_Error)?
            dolly_amiga_request_error(request):
            request->io_Actual==bytes?DOLLY_BLOCK_OK:DOLLY_BLOCK_EAMBIGUOUS;
    } while(dolly_read_retry_next(status,&attempt,retry_limit,retries));
    return status;
}
#endif
