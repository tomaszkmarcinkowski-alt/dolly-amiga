#include "dolly_amiga_diagnostic_file.h"
#include "dolly_amiga_restore_source.h"
#include <proto/dos.h>
#include <proto/exec.h>

#include <stddef.h>
#include <string.h>

/* Extended FileSysBox/OS4-layout DOS packets, as implemented by the
 * WinUAE directory handler (filesys.cpp, action_*64). These are file
 * handler packets, not NSD/TD64 commands for block devices. */
enum { CHANGE_POSITION64=8001, GET_POSITION64=8002, GET_SIZE64=8004,
       PACKET64_REPLY=-3 };

typedef struct PositionPacket {
    struct Message *link;
    struct MsgPort *port;
    LONG type, res0, res2;
    ULONG pad0;
    int64_t res1;
    LONG id;
    ULONG pad1;
    int64_t offset;
    LONG mode;
    ULONG arg4;
    int64_t arg5;
} PositionPacket;
typedef char PacketABI[(sizeof(PositionPacket)==64 &&
    offsetof(PositionPacket,res0)==12 && offsetof(PositionPacket,res1)==24 &&
    offsetof(PositionPacket,id)==32 && offsetof(PositionPacket,offset)==40 &&
    offsetof(PositionPacket,mode)==48)?1:-1];

static DollyBlockStatus request(DollyAmigaDiagnosticFile *r,LONG action,
                               uint64_t offset,LONG mode,uint64_t *value) {
    const struct FileHandle *fh=(const struct FileHandle *)BADDR(r->file);
    PositionPacket packet __attribute__((aligned(4)))={0};
    struct Message message={0};
    if(!fh->fh_Type || offset>INT64_MAX)return DOLLY_BLOCK_EIO;
    message.mn_Node.ln_Name=(char *)&packet;
    message.mn_ReplyPort=r->reply;
    message.mn_Length=(UWORD)sizeof(message);
    packet.link=&message;
    packet.port=r->reply;
    packet.type=action;
    packet.id=fh->fh_Arg1;
    packet.offset=(int64_t)offset;
    packet.mode=mode;
    packet.res1=INT64_MIN;
    PutMsg(fh->fh_Type,&message);
    /* The outstanding packet must remain alive until its handler replies. */
    WaitPort(r->reply);
    if(GetMsg(r->reply)!=&message)return DOLLY_BLOCK_EIO;
    if(packet.res0!=PACKET64_REPLY)
        return packet.res2==ERROR_ACTION_NOT_KNOWN?DOLLY_BLOCK_EUNSUPPORTED:
                                                    DOLLY_BLOCK_EIO;
    if(packet.res2 ||
       (action==CHANGE_POSITION64?(packet.res1!=1 && packet.res1!=-1):packet.res1<0))
        return DOLLY_BLOCK_EIO;
    *value=(uint64_t)packet.res1;
    return DOLLY_BLOCK_OK;
}

static int position_is(DollyAmigaDiagnosticFile *r,uint64_t want) {
    uint64_t actual;
    return request(r,GET_POSITION64,0,0,&actual)==DOLLY_BLOCK_OK && actual==want;
}

static int seek64(DollyAmigaDiagnosticFile *r,uint64_t offset,LONG mode,uint64_t want) {
    uint64_t ignored;
    return request(r,CHANGE_POSITION64,offset,mode,&ignored)==DOLLY_BLOCK_OK &&
           position_is(r,want);
}

static DollyBlockStatus verify_size64(DollyAmigaDiagnosticFile *r,uint64_t *size) {
    unsigned char extra;
    DollyBlockStatus status=request(r,GET_SIZE64,0,0,size);
    if(status!=DOLLY_BLOCK_OK)return status;
    if(!seek64(r,0,OFFSET_END,*size))return DOLLY_BLOCK_EIO;
    if(*size && (!seek64(r,*size-1,OFFSET_BEGINNING,*size-1) ||
                 Read(r->file,&extra,1)!=1 || !position_is(r,*size)))
        return DOLLY_BLOCK_EIO;
    if(Read(r->file,&extra,1)!=0 || !seek64(r,0,OFFSET_BEGINNING,0))
        return DOLLY_BLOCK_EIO;
    return DOLLY_BLOCK_OK;
}

DollyBlockStatus dolly_amiga_file64_begin_empty(DollyAmigaDiagnosticFile *r,BPTR file) {
    r->file=file;
    r->reply=CreateMsgPort();
    if(!r->reply)return DOLLY_BLOCK_ENOMEM;
    uint64_t size;
    const DollyBlockStatus status=verify_size64(r,&size);
    return status==DOLLY_BLOCK_OK && size!=0?DOLLY_BLOCK_EIO:status;
}

int dolly_amiga_file64_position_is(DollyAmigaDiagnosticFile *r,uint64_t want) {
    return r->reply && position_is(r,want);
}

int dolly_amiga_file64_seek(DollyAmigaDiagnosticFile *r,uint64_t want) {
    return r->reply && seek64(r,want,OFFSET_BEGINNING,want);
}

int dolly_amiga_file64_extent_is(DollyAmigaDiagnosticFile *r,uint64_t want) {
    uint64_t size;
    return r->reply && verify_size64(r,&size)==DOLLY_BLOCK_OK && size==want;
}

static DollyBlockReadResult read_file(void *ctx,uint64_t offset,void *buf,size_t n) {
    DollyAmigaDiagnosticFile *r=ctx;
    DollyBlockReadResult out={DOLLY_BLOCK_EIO,0u};
    if(n>INT32_MAX)return out;
    /* Only the legacy path uses signed 32-bit Seek. Its capacity has
     * already passed the legacy EOF checks. Keep its positioning unchanged. */
    if(r->reply) {
        if((!r->position_known || r->position!=offset) &&
           !seek64(r,offset,OFFSET_BEGINNING,offset)) {
            r->position_known=0;
            return out;
        }
    } else if(offset>INT32_MAX || Seek(r->file,(LONG)offset,OFFSET_BEGINNING)==-1) {
        return out;
    }
    const LONG actual=Read(r->file,buf,(LONG)n);
    if(actual<0 || (size_t)actual>n) {
        r->position_known=0;
        return out;
    }
    r->position=offset+(uint64_t)actual;
    r->position_known=1;
    out.bytes_read=(size_t)actual;
    out.status=out.bytes_read==n?DOLLY_BLOCK_OK:DOLLY_BLOCK_ESHORT;
    return out;
}

static void leave_open(void *ctx) {(void)ctx;}

DollyBlockStatus dolly_amiga_diagnostic_open(DollyAmigaDiagnosticFile *r,
                                           BPTR file,DollyBlockSource **source,
                                           uint64_t *size) {
    r->file=file;
    *source=NULL;
    *size=0;
    r->reply=CreateMsgPort();
    if(!r->reply)return DOLLY_BLOCK_ENOMEM;
    DollyBlockStatus status=verify_size64(r,size);
    if(status==DOLLY_BLOCK_EUNSUPPORTED) {
        DeleteMsgPort(r->reply);
        r->reply=NULL;
        status=dolly_amiga_image_file_size(file,size);
    }
    if(status==DOLLY_BLOCK_OK) {
        r->position=0;
        r->position_known=1;
        status=dolly_block_open_backend(*size,read_file,leave_open,r,source);
    }
    return status;
}

void dolly_amiga_diagnostic_dispose(DollyAmigaDiagnosticFile *r) {
    if(r->reply)DeleteMsgPort(r->reply);
    r->reply=NULL;
}

int dolly_amiga_path_unused(const char *path) {
    BPTR lock=Lock((STRPTR)path,ACCESS_READ);
    if(lock){UnLock(lock);return 0;}
    return IoErr()==ERROR_OBJECT_NOT_FOUND;
}

DollyDiagnosticReportResult dolly_amiga_save_diagnostic_report(const char *path,
                    DollyDiagnosticReportWriter write_report,void *context) {
    static const char suffix[]=".part";
    char partial[256+sizeof(suffix)-1u];
    const size_t length=strlen(path);
    if(!length || length>=256u || !dolly_amiga_path_unused(path))
        return DOLLY_REPORT_TARGET_UNAVAILABLE;
    memcpy(partial,path,length);
    memcpy(partial+length,suffix,sizeof(suffix));
    if(!dolly_amiga_path_unused(partial))return DOLLY_REPORT_STAGE_UNAVAILABLE;
    BPTR file=Open((STRPTR)partial,MODE_NEWFILE);
    if(!file)return DOLLY_REPORT_STAGE_UNAVAILABLE;
    int ok=write_report(file,context);
    if(!Close(file))ok=0;
    if(ok && dolly_amiga_path_unused(path) && Rename((STRPTR)partial,(STRPTR)path))
        return DOLLY_REPORT_SAVED;
    return DeleteFile((STRPTR)partial)?DOLLY_REPORT_WRITE_FAILED:DOLLY_REPORT_STAGE_REMAINS;
}

int dolly_amiga_report_line(BPTR file,const char *line) {
    const LONG count=(LONG)strlen(line);
    return Write(file,(APTR)line,count)==count && Write(file,(APTR)"\n",1)==1;
}
