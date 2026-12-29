#ifndef DOLLY_AMIGA_MOCK_EXEC_H
#define DOLLY_AMIGA_MOCK_EXEC_H
#include <stddef.h>
#include <stdint.h>
typedef uint32_t ULONG;typedef uint16_t UWORD;typedef uint8_t UBYTE;
typedef int32_t LONG;typedef void *APTR;typedef const char *CONST_STRPTR;
struct MsgPort {int token;};
struct IOStdReq {
 UWORD io_Command;UBYTE io_Flags;int8_t io_Error;
 ULONG io_Actual,io_Offset,io_Length;APTR io_Data;
};
struct IORequest {UWORD io_Command;UBYTE io_Flags;int8_t io_Error;
 ULONG io_Actual,io_Offset,io_Length;APTR io_Data;};
/* Signed Exec and positive NDK trackdisk/scsidisk ABI error values. */
#define IOERR_OPENFAIL (-1)
#define IOERR_ABORTED (-2)
#define IOERR_NOCMD (-3)
#define IOERR_BADLENGTH (-4)
#define IOERR_BADADDRESS (-5)
#define IOERR_UNITBUSY (-6)
#define IOERR_SELFTEST (-7)
#define TDERR_NotSpecified 20
#define TDERR_NoSecHdr 21
#define TDERR_BadSecPreamble 22
#define TDERR_BadSecID 23
#define TDERR_BadHdrSum 24
#define TDERR_BadSecSum 25
#define TDERR_TooFewSecs 26
#define TDERR_BadSecHdr 27
#define TDERR_WriteProt 28
#define TDERR_DiskChanged 29
#define TDERR_SeekError 30
#define TDERR_NoMem 31
#define TDERR_BadUnitNum 32
#define TDERR_BadDriveType 33
#define TDERR_DriveInUse 34
#define TDERR_PostReset 35
#define HFERR_SelfUnit 40
#define HFERR_DMA 41
#define HFERR_Phase 42
#define HFERR_Parity 43
#define HFERR_SelTimeout 44
#define HFERR_BadStatus 45
#define HFERR_NoBoard 50
#define CMD_READ 2u
#define CMD_WRITE 3u
#define CMD_UPDATE 4u
#define HD_SCSICMD 28u
#define SCSIF_READ 1u
#define SCSIF_AUTOSENSE 2u
struct SCSICmd {
 UWORD *scsi_Data;
 ULONG scsi_Length,scsi_Actual;
 UBYTE *scsi_Command;
 UWORD scsi_CmdLength;
 UBYTE scsi_Flags,scsi_Status;
 UBYTE *scsi_SenseData;
 UWORD scsi_SenseLength,scsi_SenseActual;
};
struct MsgPort *CreateMsgPort(void);
void DeleteMsgPort(struct MsgPort *port);
struct IORequest *CreateIORequest(struct MsgPort *port,ULONG size);
void DeleteIORequest(struct IORequest *req);
LONG OpenDevice(CONST_STRPTR name,ULONG unit,struct IORequest *req,ULONG flags);
void CloseDevice(struct IORequest *req);
LONG DoIO(struct IORequest *req);
APTR AllocMem(ULONG bytes,ULONG flags);
void FreeMem(APTR p,ULONG bytes);
unsigned dolly_mock_rom_scsi_version(void);
void dolly_mock_set_rom_scsi_version(unsigned version);
void dolly_mock_set_nsd(int enabled);
int dolly_mock_last_read64(void);
uint32_t dolly_mock_last_scsi_lba(void);
uint64_t dolly_mock_dma_address(void);
void dolly_mock_set_dma_address(uint64_t address);
ULONG dolly_mock_last_alloc_flags(void);
/* Fault injection: fail read operation number N (1-based).
 * mode: 0 disabled, 1 short transfer, 2 I/O error,
 * 3 SCSI illegal request, 4 SCSI medium error, 5 SCSI hardware error, 6 medium sense + DMA error,
 * 7 medium sense + HFERR_BadStatus, 8 deferred medium sense. */
void dolly_mock_read_fault(int operation_number,int mode);
/* A negative operation number faults every read from its absolute value. */
void dolly_mock_read_error_at(uint64_t offset,int code);
int dolly_mock_read_count(void);
uint64_t dolly_mock_last_offset(void);
#endif
