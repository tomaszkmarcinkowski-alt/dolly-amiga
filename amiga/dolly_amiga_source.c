/* Dolly native AmigaOS device backend — experimental read-only prototype.
 * Host tests use a mock Exec API, not a real AmigaOS compiler or driver.
 */
#include "dolly_amiga_source.h"
#include "dolly_amiga_write.h"
#include "dolly_amiga_read_request.h"
#include "dolly_io_plan.h"
#include "dolly_dma_policy.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifdef DOLLY_AMIGA_MOCK
#include "amiga_mock_exec.h"
#else
#include <exec/types.h>
#include <exec/errors.h>
#include <exec/io.h>
#include <exec/ports.h>
#include <exec/memory.h>
#include <exec/devices.h>
#include <exec/resident.h>
#include <devices/trackdisk.h>
#include <devices/scsidisk.h>
#include <proto/exec.h>
#endif
#ifndef MEMF_CHIP
#define MEMF_CHIP (1UL<<1)
#endif
#ifndef MEMF_PUBLIC
#define MEMF_PUBLIC (1UL<<0)
#endif
#ifndef MEMF_24BITDMA
#define MEMF_24BITDMA (1UL<<9)
#endif
#define DOLLY_NSCMD_DEVICEQUERY 0x4000u
#define DOLLY_NSD_TRACKDISK 5u
#define DOLLY_NSD_COMMAND_LIST_MAX 128u
#define LEGACY_READ_END UINT64_C(0x100000000)
#define UAE_IDE_SECTOR_LIMIT UINT64_C(0x10000000)
#define SCSI_CMD_BYTES 16u
#define SCSI_SENSE_BYTES 32u
struct DollyNsdQuery {
    ULONG DevQueryFormat;
    ULONG SizeAvailable;
    UWORD DeviceType;
    UWORD DeviceSubType;
    UWORD *SupportedCommands;
};
typedef struct DollyAmigaContext {
    struct MsgPort *port;
    struct IOStdReq *request;
    UBYTE *bounce;
    ULONG block_bytes;
    ULONG max_transfer;
    ULONG buffer_bytes;
    int opened;
    int supports_nsd64;
    int scsi10;
    ULONG dma_mask;
    ULONG dma_alignment;
    unsigned retry_limit;
    uint32_t *retry_count;
} DollyAmigaContext;
static void notify_dma(const DollyAmigaDeviceOptions *opt,DollyDmaStatus reason){
    if(opt && opt->report_dma_problem)
        opt->report_dma_problem(reason,dolly_dma_user_message(reason),opt->report_user);
}
static void close_ctx(void *opaque) {
    DollyAmigaContext *ctx=(DollyAmigaContext *)opaque;
    if(!ctx)return;
    if(ctx->opened)CloseDevice((struct IORequest *)ctx->request);
    if(ctx->bounce)FreeMem(ctx->bounce,ctx->buffer_bytes);
    if(ctx->request)DeleteIORequest((struct IORequest *)ctx->request);
    if(ctx->port)DeleteMsgPort(ctx->port);
    free(ctx);
}
static int nsd_has_commands(struct IOStdReq *request,UWORD first,UWORD second) {
    struct DollyNsdQuery q;
    ULONG actual,i;
    LONG err;
    int has_first=0,has_second=second==0;
    memset(&q,0,sizeof(q));
    request->io_Command=DOLLY_NSCMD_DEVICEQUERY;
    request->io_Flags=0;
    request->io_Offset=0;
    request->io_Actual=0;
    request->io_Length=sizeof(q);
    request->io_Data=(APTR)&q;
    err=DoIO((struct IORequest *)request);
    request->io_Data=NULL;
    actual=request->io_Actual;
    if(err || request->io_Error || actual!=sizeof(q) ||
       q.SizeAvailable!=actual || q.DevQueryFormat!=0 ||
       q.DeviceType!=DOLLY_NSD_TRACKDISK || !q.SupportedCommands)return 0;
    for(i=0;i<DOLLY_NSD_COMMAND_LIST_MAX;++i) {
        UWORD command=q.SupportedCommands[i];
        if(!command)break;
        if(command==first)has_first=1;
        if(command==second)has_second=1;
        if(has_first && has_second)return 1;
    }
    return 0;
}

int dolly_amiga_device_advertises_write(struct IOStdReq *request) {
    return nsd_has_commands(request,CMD_WRITE,CMD_UPDATE);
}
int dolly_amiga_device_advertises_nsd64_write(struct IOStdReq *request) {
    return nsd_has_commands(request,DOLLY_NSCMD_TD_READ64,DOLLY_NSCMD_TD_WRITE64);
}

static DollyBlockStatus read_scsi10(DollyAmigaContext *ctx,uint64_t off,
                                   ULONG length) {
    struct SCSICmd sc;
    struct IOStdReq *request=ctx->request;
    UBYTE *cdb=ctx->bounce+ctx->max_transfer;
    UBYTE *sense=cdb+SCSI_CMD_BYTES;
    uint64_t lba=off/ctx->block_bytes;
    ULONG blocks=length/ctx->block_bytes;
    LONG result;
    if(lba+blocks>UAE_IDE_SECTOR_LIMIT)return DOLLY_BLOCK_EUNSUPPORTED;
    memset(&sc,0,sizeof(sc));
    memset(cdb,0,SCSI_CMD_BYTES+SCSI_SENSE_BYTES);
    cdb[0]=0x28u;
    cdb[2]=(UBYTE)(lba>>24);
    cdb[3]=(UBYTE)(lba>>16);
    cdb[4]=(UBYTE)(lba>>8);
    cdb[5]=(UBYTE)lba;
    cdb[7]=(UBYTE)(blocks>>8);
    cdb[8]=(UBYTE)blocks;
    sc.scsi_Data=(UWORD *)ctx->bounce;
    sc.scsi_Length=length;
    sc.scsi_Command=cdb;
    sc.scsi_CmdLength=10;
    sc.scsi_Flags=SCSIF_READ|SCSIF_AUTOSENSE;
    sc.scsi_SenseData=sense;
    sc.scsi_SenseLength=SCSI_SENSE_BYTES;
    request->io_Command=HD_SCSICMD;
    request->io_Flags=0;
    request->io_Error=0;
    request->io_Offset=0;
    request->io_Actual=0;
    request->io_Data=&sc;
    request->io_Length=sizeof(sc);
    result=DoIO((struct IORequest *)request);
    /* Only a genuine CHECK CONDITION, with no transport failure, can
     * establish a media error. HFERR_BadStatus is the usual carrier. */
    if((result || request->io_Error) && request->io_Error!=HFERR_BadStatus) {
        DollyBlockStatus status=dolly_amiga_request_error(request);
        return status==DOLLY_BLOCK_EIO?DOLLY_BLOCK_EAMBIGUOUS:status;
    }
    if(sc.scsi_Status==2) {
        unsigned response=sense[0]&0x7fu;
        unsigned key=0;
        /* Deferred sense may describe an earlier command, not this LBA. */
        if(response==0x71u || response==0x73u)return DOLLY_BLOCK_EAMBIGUOUS;
        if(sc.scsi_SenseActual>=3 && response==0x70u)
            key=sense[2]&15u;
        if(sc.scsi_SenseActual>=2 && response==0x72u)
            key=sense[1]&15u;
        if(key==5u)return DOLLY_BLOCK_EUNSUPPORTED;
        if(key==3u)return DOLLY_BLOCK_EIO;
        if(key==4u || !key)return DOLLY_BLOCK_EAMBIGUOUS;
        return DOLLY_BLOCK_EDEVICE;
    }
    if(result || request->io_Error)return dolly_amiga_request_error(request);
    if(sc.scsi_Status)return DOLLY_BLOCK_EAMBIGUOUS;
    return sc.scsi_Actual==length?DOLLY_BLOCK_OK:DOLLY_BLOCK_EAMBIGUOUS;
}
static DollyBlockReadResult read_device(void *opaque,uint64_t off,
                                       void *dst,size_t length){
    DollyAmigaContext *ctx=(DollyAmigaContext *)opaque;
    DollyBlockReadResult r={DOLLY_BLOCK_OK,0};
    UBYTE *bytes=(UBYTE *)dst;
    while(length){
        DollyIoReadPlan plan;
        DollyBlockStatus status=dolly_io_plan_read(off,length,
                              (uint32_t)ctx->block_bytes,
                              (uint32_t)ctx->max_transfer,
                              ctx->supports_nsd64 || ctx->scsi10,&plan);
        if(status!=DOLLY_BLOCK_OK){r.status=status;return r;}
        if(ctx->scsi10 && plan.command==DOLLY_NSCMD_TD_READ64) {
            unsigned attempt=0;
            do {
                status=read_scsi10(ctx,off,plan.byte_count);
            } while(dolly_read_retry_next(status,&attempt,ctx->retry_limit,ctx->retry_count));
        } else {
            status=dolly_amiga_read_request(ctx->request,(UWORD)plan.command,
                     off,ctx->bounce,plan.byte_count,ctx->retry_limit,ctx->retry_count);
        }
        if(status!=DOLLY_BLOCK_OK){r.status=status;return r;}
        memcpy(bytes,ctx->bounce,plan.byte_count);
        bytes+=plan.byte_count;off+=plan.byte_count;
        length-=plan.byte_count;r.bytes_read+=plan.byte_count;
    }
    return r;
}
#ifndef DOLLY_AMIGA_MOCK
static int in_kickstart(uintptr_t address) {
    /* The stock 256/512 KiB Kickstart images occupy this 24-bit window. */
    return address>=0x00f80000ul && address<0x01000000ul;
}
static unsigned rom_scsi_version(const struct IORequest *request) {
    const struct Resident *resident=FindResident((STRPTR)"scsi.device");
    const struct Library *library;
    const UBYTE *begin;
    ULONG address;
    if(!request->io_Device)return 0;
    library=&request->io_Device->dd_Library;
    if(!in_kickstart((uintptr_t)resident) || resident->rt_Type!=NT_DEVICE ||
       resident->rt_MatchWord!=RTC_MATCHWORD || resident->rt_MatchTag!=resident ||
       !in_kickstart((uintptr_t)resident->rt_IdString) ||
       library->lib_IdString!=(APTR)resident->rt_IdString ||
       library->lib_Version!=resident->rt_Version || library->lib_NegSize<30u)
        return 0;
    /* Exec's BeginIO vector is six bytes: JMP absolute long. Require
     * it to lead back into Kickstart so RAM replacements stay excluded. */
    begin=(const UBYTE *)library-30;
    if(begin[0]!=0x4e || begin[1]!=0xf9)return 0;
    address=((ULONG)begin[2]<<24)|((ULONG)begin[3]<<16)|
            ((ULONG)begin[4]<<8)|begin[5];
    return in_kickstart(address)?library->lib_Version:0;
}
#else
static unsigned rom_scsi_version(const struct IORequest *request) {
    (void)request;
    return dolly_mock_rom_scsi_version();
}
#endif
int dolly_amiga_is_rom_scsi_request(const struct IORequest *request) {
    return rom_scsi_version(request)!=0;
}

int dolly_amiga_probe_rom_scsi(uint32_t unit) {
    struct MsgPort *port=CreateMsgPort();
    struct IORequest *request;
    int verified=0;
    if(!port)return 0;
    request=CreateIORequest(port,sizeof(struct IOStdReq)+128);
    if(request) {
        if(OpenDevice((CONST_STRPTR)"scsi.device",(ULONG)unit,request,0)==0) {
            verified=rom_scsi_version(request)!=0;
            CloseDevice(request);
        }
        DeleteIORequest(request);
    }
    DeleteMsgPort(port);
    return verified;
}

static DollyBlockStatus open_device(const DollyAmigaDeviceOptions *opt,
    DollyBlockSource **out,DollyAmigaWriteTarget *writer,uint64_t start,uint64_t length) {
    DollyBlockStatus status;
    DollyAmigaContext *ctx;
    uint32_t sector,transfer;
    unsigned version=0;
    if(!out||!opt||!opt->device_name||!*opt->device_name)return DOLLY_BLOCK_EINVAL;
    *out=NULL;
    sector=opt->physical_block_bytes;
    transfer=opt->max_transfer_bytes;
    if(sector!=512u||
       !opt->capacity_bytes || opt->capacity_bytes%sector ||
       transfer<sector||transfer>65536||transfer%sector ||
       opt->required_read_end>opt->capacity_bytes ||
       opt->required_read_end%sector || opt->retry_limit>DOLLY_RETRY_MAX)return DOLLY_BLOCK_EINVAL;
    /* A caller must establish device/controller DMA limitations before
     * raw access. It is not safe to guess from a generic device name. */
    if(opt->dma_profile_verified!=1 ||
       opt->dma_address_mask==0 ||
       opt->dma_alignment<2 || opt->dma_alignment>4096 ||
       (opt->dma_alignment&(opt->dma_alignment-1))!=0 ||
       opt->require_24bit_dma>1 || opt->require_rom_scsi>1 ||
       !dolly_io_hints_valid((DollyIoHints){0,opt->buffer_memory,0,DOLLY_IO_BUF_MEM}) ||
       (opt->require_rom_scsi && (opt->verified_uae_ide ||
        strcmp(opt->device_name,"scsi.device")!=0 ||
        opt->require_24bit_dma!=1 || (opt->dma_address_mask&0xff000000u) ||
        transfer>16384u)) || !opt->report_dma_problem){
        notify_dma(opt,DOLLY_DMA_BAD_PROFILE);
        return DOLLY_BLOCK_EINVAL;
    }
    ctx=(DollyAmigaContext *)calloc(1,sizeof(*ctx));
    if(!ctx)return DOLLY_BLOCK_ENOMEM;
    ctx->block_bytes=sector;ctx->max_transfer=transfer;
    ctx->dma_mask=opt->dma_address_mask;
    ctx->dma_alignment=opt->dma_alignment;
    ctx->retry_limit=opt->retry_limit;
    ctx->retry_count=opt->retry_count;
    ctx->port=CreateMsgPort();
    if(!ctx->port){close_ctx(ctx);return DOLLY_BLOCK_ENOMEM;}
    /* NSD recommends extra packet room for drivers with larger requests. */
    ctx->request=(struct IOStdReq *)CreateIORequest(ctx->port,sizeof(struct IOStdReq)+128);
    if(!ctx->request){close_ctx(ctx);return DOLLY_BLOCK_ENOMEM;}
    if(OpenDevice((CONST_STRPTR)opt->device_name,(ULONG)opt->unit,
                  (struct IORequest *)ctx->request,0)!=0){
        close_ctx(ctx);return DOLLY_BLOCK_EIO;
    }
    ctx->opened=1;
    if(opt->require_rom_scsi) {
        version=rom_scsi_version((struct IORequest *)ctx->request);
        if(!version) {
            close_ctx(ctx);
            return DOLLY_BLOCK_EDEVICE;
        }
    }
#ifndef DOLLY_AMIGA_MOCK
    if(!version && strcmp(opt->device_name,"scsi.device")==0 &&
       ctx->request->io_Device)
        version=ctx->request->io_Device->dd_Library.lib_Version;
#endif
    ctx->supports_nsd64=(!version || version>=43u || opt->verified_uae_ide ||
                         opt->bypass_legacy_scsi_limit) &&
                        nsd_has_commands(ctx->request,DOLLY_NSCMD_TD_READ64,0);
    if(opt->required_read_end>LEGACY_READ_END && !ctx->supports_nsd64) {
        if(opt->verified_uae_ide!=1 ||
           opt->required_read_end/sector>UAE_IDE_SECTOR_LIMIT) {
            close_ctx(ctx);
            return DOLLY_BLOCK_EUNSUPPORTED;
        }
        ctx->scsi10=1;
    }
    ctx->buffer_bytes=transfer+(ctx->scsi10?SCSI_CMD_BYTES+SCSI_SENSE_BYTES:0u);
    ctx->bounce=(UBYTE *)AllocMem(ctx->buffer_bytes,
                  MEMF_PUBLIC | (opt->require_24bit_dma?MEMF_24BITDMA:0) |
                  (opt->require_rom_scsi?MEMF_CHIP:0) | opt->buffer_memory);
    if(!ctx->bounce){
        notify_dma(opt,DOLLY_DMA_NO_COMPATIBLE_MEMORY);
        close_ctx(ctx);return DOLLY_BLOCK_ENOMEM;
    }
    /* This is a necessary address-range check, NOT sufficient proof of
     * bus visibility or cache coherency. Integration still needs real
     * controller testing and OS-specific DMA handling. */
#ifdef DOLLY_AMIGA_MOCK
    {
        uint64_t addr=dolly_mock_dma_address();
#else
    {
        uint64_t addr=(uint64_t)(uintptr_t)ctx->bounce;
#endif
        DollyDmaStatus dma_result=dolly_dma_check_buffer(addr,ctx->buffer_bytes,
                                            ctx->dma_mask,ctx->dma_alignment);
        if(dma_result!=DOLLY_DMA_OK){
            notify_dma(opt,dma_result);
            close_ctx(ctx);return DOLLY_BLOCK_EUNSUPPORTED;
        }
    }
    if(writer && opt->capacity_bytes>UINT64_C(0x100000000) &&
       (!ctx->supports_nsd64 || !dolly_amiga_device_advertises_nsd64_write(ctx->request))) {
        close_ctx(ctx);
        return DOLLY_BLOCK_EUNSUPPORTED;
    }
    status=dolly_block_open_backend(opt->capacity_bytes,read_device,close_ctx,ctx,out);
    if(status!=DOLLY_BLOCK_OK)close_ctx(ctx);
    else if(writer)*writer=(DollyAmigaWriteTarget){ctx->request,ctx->bounce,transfer,
        opt->capacity_bytes,start,length,sector,transfer,ctx->dma_mask,ctx->dma_alignment,
        opt->capacity_bytes>UINT64_C(0x100000000),opt->retry_limit};
    return status;
}

DollyBlockStatus dolly_amiga_open_device(const DollyAmigaDeviceOptions *opt,DollyBlockSource **out) {
    return open_device(opt,out,NULL,0,0);
}

DollyBlockStatus dolly_amiga_open_partition_io(const DollyAmigaDeviceOptions *opt,
        uint64_t start,uint64_t length,DollyBlockSource **out,DollyAmigaWriteTarget *writer) {
    if(out)*out=NULL;
    if(!writer)return DOLLY_BLOCK_EINVAL;
    *writer=(DollyAmigaWriteTarget){0};
    if(!opt || !start || !length || (start%512u) || (length%512u) ||
       start>opt->capacity_bytes || length>opt->capacity_bytes-start ||
       opt->required_read_end!=opt->capacity_bytes)return DOLLY_BLOCK_EINVAL;
    return open_device(opt,out,writer,start,length);
}

DollyBlockStatus dolly_amiga_open_whole_io(const DollyAmigaDeviceOptions *opt,
                      DollyBlockSource **out,DollyAmigaWriteTarget *writer) {
    if(out)*out=NULL;
    if(!writer)return DOLLY_BLOCK_EINVAL;
    *writer=(DollyAmigaWriteTarget){0};
    if(!opt || !opt->capacity_bytes || opt->capacity_bytes%512u ||
       opt->required_read_end!=opt->capacity_bytes)return DOLLY_BLOCK_EINVAL;
    return open_device(opt,out,writer,0,opt->capacity_bytes);
}
