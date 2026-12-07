#include "dolly_image_convert_plan.h"
#include "dolly_dly_writer.h"
#include <assert.h>

int main(void) {
    const uint64_t raw_max=(uint64_t)INT32_MAX/512u*512u;
    uint64_t encoded;
    assert(!dolly_image_convert_plan(0,0,&encoded) && !encoded);
    assert(!dolly_image_convert_plan(511,1,&encoded) && !encoded);
    assert(!dolly_image_convert_plan(513,0,&encoded) && !encoded);
    assert(dolly_image_convert_plan(raw_max,0,&encoded) && encoded==raw_max);
    assert(!dolly_image_convert_plan(raw_max+512u,0,&encoded) && !encoded);
    assert(!dolly_image_convert_plan(UINT64_MAX,0,&encoded) && !encoded);
    assert(!dolly_image_convert_plan(raw_max,1,&encoded) && !encoded);
    assert(dolly_image_convert_plan(DOLLY_IMAGE_CONVERT_BATCH+512u,1,&encoded));
    assert(encoded==DOLLY_IMAGE_CONVERT_BATCH+512u+dolly_dly_overhead(2,1,0));
    uint64_t lo=1,hi=raw_max/512u;
    while(lo+1<hi) {
        const uint64_t mid=(lo+hi)/2;
        if(dolly_image_convert_plan(mid*512u,1,0))lo=mid;
        else hi=mid;
    }
    assert(dolly_image_convert_plan(lo*512u,1,&encoded) && encoded<=INT32_MAX);
    assert(!dolly_image_convert_plan(hi*512u,1,&encoded) && !encoded);
    return 0;
}
