#include "dolly_amiga_locale.h"
#include "dolly_amiga_image_convert.h"
#include "dolly_amiga_image.h"
#include "dolly_amiga_restore_source.h"
#include "dolly_dly_writer.h"
#include "dolly_image_convert_plan.h"
#include <proto/dos.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

typedef struct DollyAmigaImageConvertJob {
    DollyAmigaRestoreSource source;
    DollyRawOutput *output;
    DollyDlyWriter writer;
    uint64_t expected,written;
    unsigned char *batch;
    int output_dly;
} DollyAmigaImageConvertJob;

static const char *input_failure(DollyBlockStatus status,int dly) {
    switch(status) {
    case DOLLY_BLOCK_ERANGE:
        return DOLLY_TEXT(XFER_CONV_TOO_LARGE);
    case DOLLY_BLOCK_ENOMEM:
        return DOLLY_TEXT(XFER_CONV_READ_MEM);
    case DOLLY_BLOCK_EUNSUPPORTED:
        return dly?DOLLY_TEXT(XFER_CONV_UNSUPPORTED_DOLY):
                    DOLLY_TEXT(XFER_CONV_DOS_LIMIT);
    case DOLLY_BLOCK_EINVAL:
    case DOLLY_BLOCK_ESHORT:
        return dly?DOLLY_TEXT(XFER_CONV_BAD_DOLY):
                    DOLLY_TEXT(XFER_CONV_NONEMPTY);
    default:
        return DOLLY_TEXT(XFER_CONV_READ_SOURCE);
    }
}

int dolly_amiga_convert_probe(const DollyEndpoint *source,DollyImageFormat *detected,
                             const char **failure) {
    int dly=0;
    const DollyBlockStatus status=dolly_amiga_conversion_source_probe(source,&dly);
    if(failure)*failure=status==DOLLY_BLOCK_OK?NULL:input_failure(status,dly);
    if(status!=DOLLY_BLOCK_OK)return 0;
    if(detected)*detected=dly?DOLLY_IMAGE_IFF_DOLY:DOLLY_IMAGE_RAW;
    return 1;
}

static const char *release_job(DollyAmigaImageConvert *conversion,int publish) {
    DollyAmigaImageConvertJob *job=conversion->internal;
    if(!job)return NULL;
    const char *error=dolly_amiga_raw_output_close(&job->output,publish);
    dolly_amiga_restore_source_close(&job->source);
    free(job->batch);
    free(job);
    conversion->internal=NULL;
    return error;
}

void dolly_amiga_convert_cancel(DollyAmigaImageConvert *conversion) {
    const char *error=release_job(conversion,0);
    if(error)conversion->failure=error;
}

static int sink(void *context,const void *data,size_t bytes) {
    DollyAmigaImageConvertJob *job=context;
    if(dolly_amiga_raw_output_write(job->output,job->written,data,bytes,1)!=DOLLY_WRITE_VERIFIED)
        return 0;
    job->written+=bytes;
    return 1;
}

int dolly_amiga_convert_open(DollyAmigaImageConvert *conversion,
                             const DollyEndpoint *source,const DollyEndpoint *target,
                             struct Window *parent) {
    const char *cleanup=release_job(conversion,0);
    if(cleanup) {
        conversion->failure=cleanup;
        return 0;
    }
    memset(conversion,0,sizeof(*conversion));
    conversion->failure=DOLLY_TEXT(XFER_CONV_CHOOSE_SOURCE_DEST);
    if(!source || !target || source->kind!=DOLLY_ENDPOINT_FILE ||
       target->kind!=DOLLY_ENDPOINT_FILE || !source->path[0] || !target->path[0])return 0;
    if(!strcasecmp(source->path,target->path)) {
        conversion->failure=DOLLY_TEXT(XFER_CONV_DIFFERENT);
        return 0;
    }
    const int output_dly=target->image_format==DOLLY_IMAGE_IFF_DOLY;
    if(!output_dly && target->image_format!=DOLLY_IMAGE_RAW &&
       target->image_format!=DOLLY_IMAGE_HDF && target->image_format!=DOLLY_IMAGE_ADF) {
        conversion->failure=DOLLY_TEXT(XFER_CONV_OUTPUT_TYPE);
        return 0;
    }
    DollyImageFormat actual;
    if(!dolly_amiga_convert_probe(source,&actual,&conversion->failure))return 0;
    if(output_dly==(actual==DOLLY_IMAGE_IFF_DOLY)) {
        conversion->failure=DOLLY_TEXT(XFER_CONV_ENCODING_DIFF);
        return 0;
    }

    DollyAmigaImageConvertJob *job=calloc(1,sizeof(*job));
    conversion->failure=DOLLY_TEXT(XFER_CONV_MEM);
    if(!job)return 0;
    conversion->internal=job;
    job->output_dly=output_dly;
    DollyBlockStatus status=dolly_amiga_conversion_source_open(&job->source,source,parent);
    if(status!=DOLLY_BLOCK_OK) {
        conversion->failure=job->source.part_review_handled?NULL:input_failure(status,actual==DOLLY_IMAGE_IFF_DOLY);
        goto fail;
    }
    if(output_dly==job->source.is_dly) {
        conversion->failure=DOLLY_TEXT(XFER_CONV_INPUT_CHANGED);
        goto fail;
    }
    const uint64_t bytes=dolly_block_size(job->source.blocks);
    conversion->sector_bytes=512u;
    conversion->total=bytes/512u;
    if(!dolly_image_convert_plan(bytes,output_dly,&job->expected) ||
       (output_dly && (!dolly_dly_init(&job->writer,0,conversion->total,512u,
                                     DOLLY_IMAGE_CONVERT_BATCH) ||
                      job->writer.file_bytes!=job->expected))) {
        conversion->failure=DOLLY_TEXT(XFER_CONV_FITS);
        goto fail;
    }
    job->batch=malloc(DOLLY_IMAGE_CONVERT_BATCH);
    if(!job->batch) {
        conversion->failure=DOLLY_TEXT(XFER_CONV_BUFFER);
        goto fail;
    }

    const char *name=NULL;
    BPTR drawer=dolly_amiga_lock_image_drawer(target->path,&name);
    if(!drawer) {
        conversion->failure=DOLLY_TEXT(XFER_CONV_INVALID_DEST);
        goto fail;
    }
    conversion->failure=dolly_amiga_raw_output_open(&job->output,drawer,name,
                                        job->expected,DOLLY_IMAGE_CONVERT_BATCH);
    UnLock(drawer);
    if(conversion->failure)goto fail;
    if(output_dly && !dolly_dly_begin(&job->writer,sink,job)) {
        conversion->failure=DOLLY_TEXT(XFER_CONV_HEADER);
        goto fail;
    }
    return 1;
fail:
    dolly_amiga_convert_cancel(conversion);
    return 0;
}

int dolly_amiga_convert_step(DollyAmigaImageConvert *conversion) {
    DollyAmigaImageConvertJob *job=conversion->internal;
    if(!job)return -1;
    const uint64_t offset=conversion->processed*conversion->sector_bytes;
    const uint64_t remaining=(conversion->total-conversion->processed)*conversion->sector_bytes;
    const size_t count=remaining>DOLLY_IMAGE_CONVERT_BATCH?DOLLY_IMAGE_CONVERT_BATCH:(size_t)remaining;
    const DollyBlockReadResult read=dolly_block_read(job->source.blocks,offset,job->batch,count);
    if(read.status!=DOLLY_BLOCK_OK || read.bytes_read!=count) {
        uint32_t parts=0;
        const uint32_t part=dolly_amiga_restore_failed_part(&job->source,&parts);
        if(part) {
            snprintf(conversion->failure_detail,sizeof(conversion->failure_detail),
                     DOLLY_FORMAT(XFER_CONV_DECODE_PART,"Cannot decode or verify IFF DOLY part %lu/%lu. No final file was published."),
                     (unsigned long)part,(unsigned long)parts);
            conversion->failure=conversion->failure_detail;
        } else {
            conversion->failure=job->source.is_dly?DOLLY_TEXT(XFER_CONV_PAYLOAD):
                                 DOLLY_TEXT(XFER_CONV_FLAT_INCOMPLETE);
        }
        goto fail;
    }
    if(!(job->output_dly?dolly_dly_append(&job->writer,job->batch,count):
                         sink(job,job->batch,count))) {
        conversion->failure=DOLLY_TEXT(XFER_CONV_STAGED_WRITE);
        goto fail;
    }
    conversion->processed+=count/conversion->sector_bytes;
    if(conversion->processed<conversion->total)return 1;
    if((job->output_dly && !dolly_dly_finish(&job->writer)) || job->written!=job->expected) {
        conversion->failure=DOLLY_TEXT(XFER_CONV_STAGED_INCOMPLETE);
        goto fail;
    }
    const uint64_t complete=job->written;
    conversion->failure=release_job(conversion,1);
    if(conversion->failure)return -1;
    conversion->output_bytes=complete;
    return 0;
fail:
    conversion->cleanup_failure=release_job(conversion,0);
    return -1;
}
