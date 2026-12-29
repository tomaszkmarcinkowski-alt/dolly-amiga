#include "amiga_mock_exec.h"
#include <stdlib.h>
#include <string.h>
static int g_nsd;
static int g_last_read64;
static uint32_t g_last_scsi_lba;
static uint64_t g_dma_address=UINT64_C(0x00100000);
static ULONG g_last_alloc_flags;
static UWORD g_commands[]={2,0xc000,0};
static UWORD g_nsd64_write_commands[]={CMD_READ,CMD_WRITE,CMD_UPDATE,0xc000,0xc001,0};
static UWORD g_legacy_commands[]={2,0};
static UWORD g_write_commands[]={CMD_READ,CMD_WRITE,CMD_UPDATE,0};
static UWORD g_no_flush_commands[]={CMD_READ,CMD_WRITE,0};
static int g_read_count,g_fault_number,g_fault_mode;
static uint64_t g_last_offset,g_error_offset;
static int g_error_at_enabled,g_error_code;
int dolly_mock_read_count(void){return g_read_count;}
uint64_t dolly_mock_last_offset(void){return g_last_offset;}
static int fault_now(void){return g_fault_number>0?g_fault_number==g_read_count:
    g_fault_number<0 && g_read_count>=-g_fault_number;}
struct NSQueryMock {ULONG format,size;UWORD type,subtype;UWORD *cmds;};
void dolly_mock_set_nsd(int enabled){g_nsd=enabled;g_last_read64=0;g_read_count=0;g_last_scsi_lba=0;}
int dolly_mock_last_read64(void){return g_last_read64;}
uint32_t dolly_mock_last_scsi_lba(void){return g_last_scsi_lba;}
uint64_t dolly_mock_dma_address(void){return g_dma_address;}
void dolly_mock_set_dma_address(uint64_t address){g_dma_address=address;}
ULONG dolly_mock_last_alloc_flags(void){return g_last_alloc_flags;}
void dolly_mock_read_fault(int number,int mode){g_fault_number=number;g_fault_mode=mode;g_read_count=0;g_error_at_enabled=0;}
void dolly_mock_read_error_at(uint64_t offset,int code){g_error_at_enabled=1;g_error_offset=offset;g_error_code=code;g_fault_number=0;g_read_count=0;}
struct MsgPort *CreateMsgPort(void){return calloc(1,sizeof(struct MsgPort));}
void DeleteMsgPort(struct MsgPort *p){free(p);}
struct IORequest *CreateIORequest(struct MsgPort *p,ULONG sz){(void)p;(void)sz;return calloc(1,sizeof(struct IOStdReq)+128);}
void DeleteIORequest(struct IORequest *p){free(p);}
LONG OpenDevice(CONST_STRPTR n,ULONG unit,struct IORequest *r,ULONG flags){(void)r;(void)flags;(void)unit;return strcmp(n,"mock.device")==0 || strcmp(n,"scsi.device")==0?0:-1;}
void CloseDevice(struct IORequest *r){(void)r;}
APTR AllocMem(ULONG bytes,ULONG flags){g_last_alloc_flags=flags;return malloc(bytes);}
void FreeMem(APTR p,ULONG bytes){(void)bytes;free(p);}
LONG DoIO(struct IORequest *r){
 ULONG i;uint64_t start;
 if(r->io_Command==0x4000){
  struct NSQueryMock q; if(!g_nsd){r->io_Error=IOERR_NOCMD;return -1;}
  q.format=0;q.size=sizeof(q);q.type=5;q.subtype=0;
  q.cmds=g_nsd==5?g_nsd64_write_commands:g_nsd==4?g_no_flush_commands:g_nsd==3?g_write_commands:
         g_nsd==2?g_legacy_commands:g_commands;
  memcpy(r->io_Data,&q,sizeof(q));r->io_Actual=sizeof(q);r->io_Error=0;return 0;
 }
 if(r->io_Command==HD_SCSICMD) {
  struct SCSICmd *sc=r->io_Data;
  const UBYTE *c=sc->scsi_Command;
  if(sc->scsi_CmdLength!=10 || c[0]!=0x28 ||
     sc->scsi_Length!=512u*((ULONG)c[7]*256u+c[8])){
   r->io_Error=IOERR_NOCMD;return -1;
  }
  g_last_scsi_lba=((ULONG)c[2]<<24)|((ULONG)c[3]<<16)|((ULONG)c[4]<<8)|c[5];
  ++g_read_count;
  if(fault_now() && (g_fault_mode==3 || g_fault_mode==4 || g_fault_mode==5 || g_fault_mode==6 || g_fault_mode==7 || g_fault_mode==8)){
   sc->scsi_Status=2;
   sc->scsi_SenseActual=3;
   sc->scsi_SenseData[0]=g_fault_mode==8?0x71:0x70;
   sc->scsi_SenseData[2]=g_fault_mode==3?5:g_fault_mode==5?4:3;
   if(g_fault_mode==6 || g_fault_mode==7) {
    r->io_Error=g_fault_mode==6?HFERR_DMA:HFERR_BadStatus;
    return -1;
   }
   return 0;
  }
  memset(sc->scsi_Data,0xa5,sc->scsi_Length);
  sc->scsi_Actual=fault_now() && g_fault_mode==1?
                  sc->scsi_Length/2u:sc->scsi_Length;
  r->io_Error=0;
  return 0;
 }
 if(r->io_Command!=2 && r->io_Command!=0xc000){r->io_Error=IOERR_NOCMD;return -1;}
 ++g_read_count;
 g_last_offset=(uint64_t)r->io_Offset | (r->io_Command==0xc000?((uint64_t)r->io_Actual<<32):0);
 if(g_error_at_enabled && g_error_offset>=g_last_offset &&
    g_error_offset-g_last_offset<r->io_Length) {
  memset(r->io_Data,0x99,r->io_Length);
  r->io_Error=g_error_code;r->io_Actual=0;return -1;
 }
 if(fault_now() && g_fault_mode==2){
  r->io_Error=TDERR_BadSecSum;r->io_Actual=0;return -1;
 }
 if(fault_now() && g_fault_mode==1){
  r->io_Error=0;r->io_Actual=r->io_Length/2;return 0;
 }
 g_last_read64=(r->io_Command==0xc000);
 start=(uint64_t)r->io_Offset | (g_last_read64?((uint64_t)r->io_Actual<<32):0);
 for(i=0;i<r->io_Length;i++)((UBYTE *)r->io_Data)[i]=(UBYTE)((start+i)&255u);
 r->io_Actual=r->io_Length;r->io_Error=0;return 0;
}

static unsigned mock_rom_version;
unsigned dolly_mock_rom_scsi_version(void) {return mock_rom_version;}
void dolly_mock_set_rom_scsi_version(unsigned version) {mock_rom_version=version;}
