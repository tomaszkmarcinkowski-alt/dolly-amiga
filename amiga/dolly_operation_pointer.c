#include "dolly_operation_pointer.h"
#include "dolly_amiga_requester.h"
#include "dolly_dlrp.h"
#include "dolly_checksum.h"
#include <intuition/intuition.h>
#include <libraries/asl.h>
#include <proto/asl.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

extern struct Library *AslBase;

static int sink(void *ctx,const void *data,size_t size) {
    return Write(*(BPTR *)ctx,(APTR)data,(LONG)size)==(LONG)size;
}
typedef struct PointerSink {
    BPTR file;
    DollyChecksum checksum;
} PointerSink;

static int checksum_sink(void *ctx,const void *data,size_t size) {
    PointerSink *out=ctx;
    return sink(&out->file,data,size) && dolly_checksum_update(&out->checksum,data,size)==0;
}
static void notice(struct Window *parent,const char *message) {
    dolly_amiga_easy_request(parent,"Dolly - Operation Restore File",message,"OK",NULL,NULL);
}
static int choose_path(struct Window *parent,char path[256],int save) {
    struct FileRequester *request;
    int result=0;
    if(!AslBase)return -1;
    request=(struct FileRequester *)AllocAslRequestTags(ASL_FileRequest,
        ASL_FuncFlags,(ULONG)(save?FILF_SAVE:0),ASLFR_Window,(ULONG)parent,
        ASLFR_TitleText,(ULONG)(save?"Save Operation Restore File":"Open Operation Restore File"),
        ASLFR_InitialFile,(ULONG)"operation.dlrp",TAG_DONE);
    if(!request)return -1;
    if(AslRequest(request,NULL)) {
        const char *drawer=request->fr_Drawer?(const char *)request->fr_Drawer:"";
        const char *file=(const char *)request->fr_File;
        result=-1;
        if(strlen(drawer)<256 && file && *file && !strpbrk(file,":/") &&
           strcmp(file,".") && strcmp(file,"..")) {
            strcpy(path,drawer);
            if(AddPart((STRPTR)path,(STRPTR)file,256))result=1;
        }
    }
    FreeAslRequest(request);
    return result;
}
static int read_pointer(void *ctx,void *data,size_t size) {
    return Read(*(BPTR *)ctx,data,(LONG)size)==(LONG)size;
}
enum { POINTER_OPEN_DETAILS=406 };
typedef struct PointerOpen {
    DollyDlrpImageResume *image;
    DollyDlrpTransferResume *transfer;
    int kind;
} PointerOpen;

/* Only the file is opened here. Source and destination are still checked
 * and confirmed by the operation's own write preflight. */
static const char *check_pointer(PointerOpen *out,const char *path) {
    BPTR file=Open((STRPTR)path,MODE_OLDFILE);
    LONG length;
    int kind=DOLLY_RESUME_IMAGE;
    DollyDlrpStatus status=DOLLY_DLRP_INVALID;
    out->kind=0;
    if(!file)return "Cannot open the selected restore file.";
    if(Seek(file,0,OFFSET_END)>=0 && (length=Seek(file,0,OFFSET_BEGINNING))>0) {
        status=dolly_dlrp_read_image(read_pointer,&file,(uint32_t)length,out->image);
        if(status==DOLLY_DLRP_UNSUPPORTED && Seek(file,0,OFFSET_BEGINNING)>=0) {
            status=dolly_dlrp_read_transfer(read_pointer,&file,(uint32_t)length,out->transfer);
            kind=DOLLY_RESUME_TRANSFER;
        }
    }
    Close(file);
    if(status==DOLLY_DLRP_READY) {
        out->kind=kind;
        return NULL;
    }
    return status==DOLLY_DLRP_UNSUPPORTED?"This checkpoint operation or version is not supported.":
                                        "Could not validate the Operation Restore File.";
}

static void pointer_open_details(char text[POINTER_OPEN_DETAILS],const char *path,const char *error) {
    if(path)snprintf(text,POINTER_OPEN_DETAILS,"File: %.255s\n%s",path,error);
    else snprintf(text,POINTER_OPEN_DETAILS,"%s",error);
}

static int choose_replacement_pointer(DollyWarning *warning,struct Window *parent) {
    PointerOpen *out=warning->context;
    char path[256];
    const int picked=choose_path(parent,path,0);
    if(!picked)return 0;
    const char *error=picked>0?check_pointer(out,path):"Could not select an Operation Restore File.";
    if(!error)return 1;
    pointer_open_details(warning->text,picked>0?path:NULL,error);
    return 0;
}

int dolly_operation_pointer_pick(struct Window *parent,DollyDlrpImageResume *image,
                                  DollyDlrpTransferResume *transfer) {
    PointerOpen out={image,transfer,0};
    char path[256],details[POINTER_OPEN_DETAILS];
    const int picked=choose_path(parent,path,0);
    if(!picked)return 0;
    const char *error=picked>0?check_pointer(&out,path):"Could not select an Operation Restore File.";
    if(!error)return out.kind;

    DollyWarnings review={.window_title="Dolly - Operation Restore File",.resolve_rows=1};
    pointer_open_details(details,picked>0?path:NULL,error);
    DollyWarning *warning=dolly_warning_add(&review,"Restore file rejected",details,"Select file...");
    int result=-1;
    if(warning) {
        char *space=realloc(warning->text,sizeof(details));
        if(space) {
            warning->text=space;
            warning->context=&out;
            warning->window_action=choose_replacement_pointer;
            result=dolly_warnings_review(parent,&review);
        }
    }
    dolly_warnings_clear(&review);
    if(result<0)notice(parent,details);
    return result>0?out.kind:0;
}
static int unused(const char *path) {
    BPTR lock=Lock((STRPTR)path,ACCESS_READ);
    if(lock){UnLock(lock);return 0;}
    return IoErr()==ERROR_OBJECT_NOT_FOUND;
}
static uint32_t string_chunk_size(const char *s) {
    uint32_t n=(uint32_t)strlen(s);
    return 8u+n+(n&1u);
}
static uint32_t anchor(DollySurfaceScan *scan,uint64_t lba,unsigned *flags,unsigned bit) {
    DollyChecksum checksum;
    DollyBlockReadResult read=dolly_block_read(scan->source,lba*scan->sector_bytes,
                                               scan->buffer,scan->sector_bytes);
    if(read.status!=DOLLY_BLOCK_OK || read.bytes_read!=scan->sector_bytes)return 0;
    dolly_checksum_init(&checksum);
    dolly_checksum_update(&checksum,scan->buffer,scan->sector_bytes);
    *flags|=bit;
    return dolly_checksum_final(&checksum);
}

static int write_pointer(BPTR file,const DollyEndpoint *source,
                         const DollyEndpoint *destination,DollySurfaceScan *scan,
                         DollyAmigaImage *image,const char *final,const char *partial,
                         uint32_t output_bytes) {
    unsigned char head[108]={0},geometry[36]={0},state[24]={0},data[20];
    const DollySurfaceLogPage *page;
    unsigned flags=0,i;
    PointerSink out;
    uint32_t body=8u+sizeof(head)+8u+sizeof(geometry)+12u;
    uint32_t first_crc=anchor(scan,scan->first_lba,&flags,1);
    uint32_t last_crc=anchor(scan,scan->first_lba+scan->total-1,&flags,2);
    body+=string_chunk_size(scan->source_path)+string_chunk_size(scan->device.driver)+
          string_chunk_size(scan->device_name);
    if(image)body+=8u+sizeof(state)+string_chunk_size(final)+string_chunk_size(partial);
    for(page=scan->log.first;page;page=page->next) {
        if(page->count>(INT32_MAX-12u-body)/28u)return 0;
        body+=28u*page->count;
    }
    dolly_dlrp_u32(head,1);
    dolly_dlrp_u32(head+4,image?2:1);
    dolly_dlrp_u32(head+8,source->kind);
    dolly_dlrp_u32(head+12,scan->device.unit);
    dolly_dlrp_u32(head+16,scan->sector_bytes);
    dolly_dlrp_u32(head+20,scan->transfer_bytes);
    dolly_dlrp_u64(head+24,scan->first_lba);
    dolly_dlrp_u64(head+32,scan->total);
    dolly_dlrp_u64(head+40,scan->processed);
    dolly_dlrp_u64(head+48,scan->geometry.block_count);
    dolly_dlrp_u32(head+56,scan->errors);
    dolly_dlrp_u32(head+60,scan->retries);
    dolly_dlrp_u32(head+64,scan->fallback);
    dolly_dlrp_u32(head+68,scan->retry_pending);
    dolly_dlrp_u64(head+72,scan->log.omitted);
    dolly_dlrp_u32(head+80,flags);
    dolly_dlrp_u32(head+84,first_crc);
    dolly_dlrp_u32(head+88,last_crc);
    dolly_dlrp_u32(head+92,scan->effective_io.mask);
    dolly_dlrp_u32(head+96,scan->effective_io.buffer_memory);
    dolly_dlrp_u32(head+100,scan->effective_io.max_transfer);
    dolly_dlrp_u32(head+104,source->partition);
    dolly_dlrp_u32(geometry,scan->geometry.capacity_source);
    dolly_dlrp_u32(geometry+4,scan->geometry.cylinders);
    dolly_dlrp_u32(geometry+8,scan->geometry.heads);
    dolly_dlrp_u32(geometry+12,scan->geometry.sectors_per_track);
    dolly_dlrp_u32(geometry+16,scan->effective_io.present);
    dolly_dlrp_u64(geometry+20,source->partition_start_bytes);
    dolly_dlrp_u64(geometry+28,source->partition_length_bytes);
    out.file=file;
    dolly_checksum_init(&out.checksum);
    if(!dolly_dlrp_form(checksum_sink,&out,body) ||
       !dolly_dlrp_chunk(checksum_sink,&out,"HEAD",head,sizeof(head)) ||
       !dolly_dlrp_chunk(checksum_sink,&out,"GEOM",geometry,sizeof(geometry)) ||
       !dolly_dlrp_chunk(checksum_sink,&out,"SRCE",scan->source_path,strlen(scan->source_path)) ||
       !dolly_dlrp_chunk(checksum_sink,&out,"DRVR",scan->device.driver,strlen(scan->device.driver)) ||
       !dolly_dlrp_chunk(checksum_sink,&out,"NAME",scan->device_name,strlen(scan->device_name)))
        return 0;
    if(image) {
        dolly_dlrp_u32(state,destination->image_format);
        dolly_dlrp_u32(state+4,output_bytes);
        dolly_dlrp_u32(state+8,image->dly.compression);
        dolly_dlrp_u32(state+12,image->dly.file_bytes);
        dolly_dlrp_u64(state+16,image->dly.written);
        if(!dolly_dlrp_chunk(checksum_sink,&out,"OUTP",state,sizeof(state)) ||
           !dolly_dlrp_chunk(checksum_sink,&out,"DEST",final,strlen(final)) ||
           !dolly_dlrp_chunk(checksum_sink,&out,"PART",partial,strlen(partial)))return 0;
    }
    for(page=scan->log.first;page;page=page->next)
        for(i=0;i<page->count;++i) {
            const DollySurfaceEvent *event=&page->entries[i];
            dolly_dlrp_u64(data,event->lba);
            dolly_dlrp_u32(data+8,event->sectors);
            dolly_dlrp_u32(data+12,event->kind);
            dolly_dlrp_u32(data+16,event->status);
            if(!dolly_dlrp_chunk(checksum_sink,&out,"EVNT",data,sizeof(data)))return 0;
        }
    dolly_dlrp_u32(data,dolly_checksum_final(&out.checksum));
    return dolly_dlrp_chunk(sink,&file,"CR32",data,4);
}

typedef struct PointerStage {
    char drawer[267],file_path[273];
    BPTR file;
} PointerStage;

static int stage_pointer(PointerStage *stage,const char *path) {
    size_t prefix=(size_t)((const char *)FilePart((STRPTR)path)-path);
    BPTR lock;
    memcpy(stage->drawer,path,prefix);
    strcpy(stage->drawer+prefix,".dolly-dlrp");
    strcpy(stage->file_path,stage->drawer);
    strcat(stage->file_path,"/data");
    lock=CreateDir((STRPTR)stage->drawer);
    if(!lock)return 0;
    UnLock(lock);
    stage->file=Open((STRPTR)stage->file_path,MODE_NEWFILE);
    if(!stage->file)DeleteFile((STRPTR)stage->drawer);
    return stage->file!=0;
}

static int publish_pointer(PointerStage *stage,const char *path,int ok) {
    if(!Close(stage->file))ok=0;
    if(ok)ok=unused(path) && Rename((STRPTR)stage->file_path,(STRPTR)path);
    if(!ok)DeleteFile((STRPTR)stage->file_path);
    DeleteFile((STRPTR)stage->drawer);
    return ok;
}

typedef struct PointerOffer {
    DollyWarnings *review;
    DollyWarning *status;
    const DollyEndpoint *source,*destination;
    DollyAmigaImage *image;
    const DollyAmigaTransfer *transfer;
} PointerOffer;

static int save_image_pointer(const char *path,PointerOffer *offer) {
    DollyAmigaImage *image=offer->image;
    DollySurfaceScan *scan=&image->reader;
    const DollyEndpoint *source=offer->source,*destination=offer->destination;
    char final[256],partial[256];
    PointerStage stage;
    LONG output;
    int ok;
    {
        if(!NameFromLock(image->drawer,final,sizeof(final)))goto failed;
        strcpy(partial,final);
        if(!AddPart((STRPTR)final,(STRPTR)image->name,sizeof(final)) ||
           !AddPart((STRPTR)partial,(STRPTR)image->staged_file,sizeof(partial)))goto failed;
        if(Seek(image->file,0,OFFSET_END)<0)goto failed;
        output=Seek(image->file,0,OFFSET_CURRENT);
        uint64_t committed=image->dly.file_bytes?image->dly.emitted:
                           scan->processed*scan->sector_bytes;
        if(output<0 || (uint64_t)output<committed || committed>INT32_MAX)goto failed;
        if((uint64_t)output>committed &&
           SetFileSize(image->file,(LONG)committed,OFFSET_BEGINNING)!=(LONG)committed)
            goto failed;
        if(image->dly.compression && image->dly.failed &&
           image->dly.written==image->dly.sectors) {
            unsigned char length[4];
            /* An interrupted final FORM-length update may have moved
             * the handle back to the header and partially changed it. */
            dolly_dlrp_u32(length,image->dly.file_bytes-8u);
            if(Seek(image->file,4,OFFSET_BEGINNING)<0 ||
               !sink(&image->file,length,sizeof(length)))goto failed;
        }
        output=(LONG)committed;
    }
    if(!stage_pointer(&stage,path))goto failed;
    ok=Close(image->file)!=0;
    image->file=0;
    if(ok)ok=write_pointer(stage.file,source,destination,scan,image,final,partial,(uint32_t)output);
    if(!publish_pointer(&stage,path,ok))goto failed;
    image->keep_staging=1;
    return 1;
failed:
    return 0;
}

static int write_transfer_pointer(BPTR file,const DollyEndpoint *source,
                          const DollyEndpoint *destination,const DollyAmigaTransfer *t) {
    unsigned char head[56]={0},src[76]={0},dst[76]={0},crc[4];
    const DollySurfaceScan *r=&t->reader;
    char resolved[256];
    const char *source_path=source->path;
    const char *driver=t->restoring?"":r->device.driver;
    const char *name=t->restoring?"":r->device_name;
    uint64_t uncertain=0;
    PointerSink out;
    uint32_t body;
    if(t->restoring && t->image.lock && NameFromLock(t->image.lock,resolved,sizeof(resolved)))
        source_path=resolved;
    body=8+sizeof(head)+8+sizeof(src)+8+sizeof(dst)+12+
                  string_chunk_size(source_path)+string_chunk_size(destination->path)+
                  string_chunk_size(driver)+string_chunk_size(t->device.driver)+
                  string_chunk_size(name)+string_chunk_size(t->device_name);
    if(t->job.state==DOLLY_RESTORE_WRITE_FAILED &&
       t->job.write_status!=DOLLY_WRITE_REJECTED) {
        uncertain=t->job.bytes-t->job.processed;
        if(uncertain>t->job.batch_bytes)uncertain=t->job.batch_bytes;
    }
    dolly_dlrp_u32(head,2);
    dolly_dlrp_u32(head+4,t->restoring?4:3);
    dolly_dlrp_u32(head+8,t->target.sector_bytes);
    dolly_dlrp_u32(head+12,t->job.batch_bytes);
    dolly_dlrp_u32(head+16,t->job.verify!=0);
    dolly_dlrp_u32(head+20,t->job.state);
    dolly_dlrp_u64(head+24,t->job.processed);
    dolly_dlrp_u64(head+32,uncertain);
    dolly_dlrp_u64(head+40,t->job.bytes);
    dolly_dlrp_u32(head+48,t->job.read_status);
    dolly_dlrp_u32(head+52,t->job.write_status);
    dolly_dlrp_u32(src,source->kind);
    dolly_dlrp_u32(src+4,r->device.unit);
    dolly_dlrp_u32(src+8,source->partition);
    dolly_dlrp_u32(src+12,r->effective_io.mask);
    dolly_dlrp_u64(src+16,r->first_lba*r->sector_bytes);
    dolly_dlrp_u64(src+24,dolly_block_size(t->job.source));
    dolly_dlrp_u64(src+32,t->restoring?dolly_block_size(t->job.source):
                                      r->geometry.block_count*r->sector_bytes);
    dolly_dlrp_u32(src+40,r->effective_io.buffer_memory);
    dolly_dlrp_u32(src+44,r->effective_io.max_transfer);
    dolly_dlrp_u32(src+48,t->restoring && t->image.is_dly?DOLLY_IMAGE_IFF_DOLY:
                                                       source->image_format);
    dolly_dlrp_u32(src+52,t->source_first_crc);
    dolly_dlrp_u32(src+56,t->source_last_crc);
    dolly_dlrp_u32(src+60,r->geometry.capacity_source);
    dolly_dlrp_u32(src+64,r->geometry.cylinders);
    dolly_dlrp_u32(src+68,r->geometry.heads);
    dolly_dlrp_u32(src+72,r->geometry.sectors_per_track);
    dolly_dlrp_u32(dst,destination->kind);
    dolly_dlrp_u32(dst+4,t->device.unit);
    dolly_dlrp_u32(dst+8,destination->partition);
    dolly_dlrp_u32(dst+12,t->io.mask);
    dolly_dlrp_u64(dst+16,t->target.start);
    dolly_dlrp_u64(dst+24,t->target.length);
    dolly_dlrp_u64(dst+32,t->target.capacity);
    dolly_dlrp_u32(dst+40,t->io.buffer_memory);
    dolly_dlrp_u32(dst+44,t->io.max_transfer);
    dolly_dlrp_u32(dst+52,t->target_first_crc);
    dolly_dlrp_u32(dst+56,t->target_last_crc);
    dolly_dlrp_u32(dst+60,t->geometry.capacity_source);
    dolly_dlrp_u32(dst+64,t->geometry.cylinders);
    dolly_dlrp_u32(dst+68,t->geometry.heads);
    dolly_dlrp_u32(dst+72,t->geometry.sectors_per_track);
    out.file=file;
    dolly_checksum_init(&out.checksum);
    if(!dolly_dlrp_form(checksum_sink,&out,body) ||
       !dolly_dlrp_chunk(checksum_sink,&out,"HEAD",head,sizeof(head)) ||
       !dolly_dlrp_chunk(checksum_sink,&out,"SRC2",src,sizeof(src)) ||
       !dolly_dlrp_chunk(checksum_sink,&out,"DST2",dst,sizeof(dst)) ||
       !dolly_dlrp_chunk(checksum_sink,&out,"SRCE",source_path,strlen(source_path)) ||
       !dolly_dlrp_chunk(checksum_sink,&out,"DEST",destination->path,strlen(destination->path)) ||
       !dolly_dlrp_chunk(checksum_sink,&out,"DRVR",driver,strlen(driver)) ||
       !dolly_dlrp_chunk(checksum_sink,&out,"TDRV",t->device.driver,strlen(t->device.driver)) ||
       !dolly_dlrp_chunk(checksum_sink,&out,"NAME",name,strlen(name)) ||
       !dolly_dlrp_chunk(checksum_sink,&out,"TNAM",t->device_name,strlen(t->device_name)))return 0;
    dolly_dlrp_u32(crc,dolly_checksum_final(&out.checksum));
    return dolly_dlrp_chunk(sink,&file,"CR32",crc,sizeof(crc));
}

static int checkpoint_drawer_safe(const char *path,const DollyAmigaTransfer *t) {
    char drawer[256];
    size_t prefix=(size_t)((const char *)FilePart((STRPTR)path)-path);
    BPTR lock;
    DollyPhysicalEntry device;
    uint64_t start,length;
    int kind;
    memcpy(drawer,path,prefix);
    drawer[prefix]=0;
    lock=Lock((STRPTR)drawer,ACCESS_READ);
    if(!lock)return 0;
    kind=dolly_physical_from_lock(lock,&device,&start,&length);
    UnLock(lock);
    return kind==2 || (kind==1 && (device.unit!=t->device.unit ||
                                  strcasecmp(device.driver,t->device.driver)));
}

static const char *save_transfer_pointer(const char *path,const PointerOffer *offer) {
    PointerStage stage;
    if(!checkpoint_drawer_safe(path,offer->transfer))
        return "Save on RAM: or on a verified device other than the write destination.";
    if(!stage_pointer(&stage,path))
        return "Could not stage the restore file.";
    const int ok=write_transfer_pointer(stage.file,offer->source,offer->destination,offer->transfer);
    return publish_pointer(&stage,path,ok)?NULL:"Could not save the restore file.";
}

enum { POINTER_FEEDBACK_BYTES=340 };
static void pointer_feedback(PointerOffer *offer,const char *message) {
    snprintf(offer->status->text,POINTER_FEEDBACK_BYTES,"%s",message);
    offer->review->restore_feedback=offer->status;
}

static void pick_restore_file(struct Window *parent,void *context) {
    PointerOffer *offer=context;
    char path[256],status[POINTER_FEEDBACK_BYTES];
    const int picked=choose_path(parent,path,1);
    if(!picked)return;
    if(picked<0) {
        pointer_feedback(offer,"The save requester or filename is unavailable.");
        return;
    }
    if(!unused(path)) {
        pointer_feedback(offer,"This name is already in use. Select a new file from Operation failed.");
        return;
    }
    const char *error=offer->image?
        (save_image_pointer(path,offer)?NULL:"Could not save the restore file."):
        save_transfer_pointer(path,offer);
    if(error) {
        if(offer->image && !offer->image->file)offer->review->select_restore_file=NULL;
        pointer_feedback(offer,error);
        return;
    }
    offer->review->select_restore_file=NULL;
    snprintf(status,sizeof(status),"Restore file saved:\n%s",path);
    pointer_feedback(offer,status);
}

static int pointer_review(struct Window *parent,PointerOffer *offer,
                          const char *summary,const char *detail) {
    DollyWarnings review={.window_title="Dolly - Operation summary",.information_only=1,
                          .select_restore_file=pick_restore_file,.restore_context=offer};
    offer->review=&review;
    review.restore_summary=dolly_warning_add(&review,"Operation failed",summary,NULL);
    const int built=review.restore_summary &&
                    (!detail || dolly_warning_add(&review,"Details",detail,NULL));
    int shown=0;
    if(built) {
        offer->status=dolly_warning_add(&review,"Restore file","",NULL);
        /* Reserve room for the result, including the path, before saving. */
        char *result=offer->status?malloc(POINTER_FEEDBACK_BYTES):NULL;
        if(result) {
            free(offer->status->text);
            offer->status->text=result;
            snprintf(result,POINTER_FEEDBACK_BYTES,"No restore file has been saved.");
            shown=dolly_warnings_review(parent,&review);
        }
    }
    dolly_warnings_clear(&review);
    return shown;
}

int dolly_operation_pointer_offer(struct Window *parent,const DollyEndpoint *source,
                         const DollyEndpoint *destination,DollyAmigaImage *image,
                         const char *summary,const char *detail) {
    DollySurfaceScan *scan=&image->reader;
    if(!AslBase || image->split || image->apple_entry || image->resuming ||
       !image->failure || !image->file || !scan->source || !scan->total ||
       scan->processed>scan->total || scan->outside_range!=DOLLY_RANGE_STRICT)return 0;
    PointerOffer offer={.source=source,.destination=destination,.image=image};
    return pointer_review(parent,&offer,summary,detail);
}

int dolly_operation_pointer_offer_transfer(struct Window *parent,const DollyEndpoint *source,
                         const DollyEndpoint *destination,const DollyAmigaTransfer *transfer,
                         const char *summary,const char *detail) {
    if(!AslBase || !transfer->failure || transfer->image.apple_template ||
       transfer->hfs_projection || transfer->job.ranges || transfer->resizing ||
       (transfer->job.state!=DOLLY_RESTORE_READ_FAILED && transfer->job.state!=DOLLY_RESTORE_WRITE_FAILED) ||
       transfer->job.processed>=transfer->job.bytes ||
       (transfer->job.resume_read && transfer->job.processed==transfer->job.resume_committed))return 0;
    PointerOffer offer={.source=source,.destination=destination,.transfer=transfer};
    return pointer_review(parent,&offer,summary,detail);
}
