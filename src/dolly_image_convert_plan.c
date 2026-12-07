#include "dolly_image_convert_plan.h"
#include "dolly_dly_writer.h"

int dolly_image_convert_plan(uint64_t bytes,int output_dly,uint64_t *encoded_bytes) {
    DollyDlyWriter writer;
    if(encoded_bytes)*encoded_bytes=0;
    if(!bytes || bytes>INT32_MAX || bytes%512u)return 0;
    if(output_dly && !dolly_dly_init(&writer,0,bytes/512u,512u,DOLLY_IMAGE_CONVERT_BATCH))
        return 0;
    if(encoded_bytes)*encoded_bytes=output_dly?writer.file_bytes:bytes;
    return 1;
}
