#include "dolly_shapeshifter_resize.h"
#include "dolly_apple_media.h"

const char *dolly_shapeshifter_resize_source(DollyBlockSource *source,
                                             DollyShapeExtent from,DollyShapeExtent to,
                                             DollyHfsResizePlan *plan,DollyBlockSource **view) {
    if(!view || !plan)return "Missing ShapeShifter resize result.";
    *view=NULL;
    if((from.kind!=DOLLY_SHAPE_FILEDISK && from.kind!=DOLLY_SHAPE_DEVICEDISK) ||
       (to.kind!=DOLLY_SHAPE_FILEDISK && to.kind!=DOLLY_SHAPE_DEVICEDISK) ||
       from.kind==to.kind)return "Select one FileDisk and one DeviceDisk.";
    if(!dolly_shapeshifter_file_fits(from.bytes) || !dolly_shapeshifter_file_fits(to.bytes))
        return "Each ShapeShifter guest volume must be smaller than 2 GiB and sector aligned.";
    uint64_t size=dolly_block_size(source);
    if(from.kind==DOLLY_SHAPE_FILEDISK && (from.start || from.bytes!=size))
        return "The FileDisk source must be one complete flat file.";
    if(to.kind==DOLLY_SHAPE_FILEDISK && to.start)
        return "The FileDisk destination must start at byte zero.";
    const DollyShapeExtent device=from.kind==DOLLY_SHAPE_DEVICEDISK?from:to;
    if(!dolly_shapeshifter_partition_fits(device.start,device.bytes))
        return "The DeviceDisk extent must fit within the first 4 GiB.";
    if(dolly_apple_media_probe(source,from.start,from.bytes)!=DOLLY_APPLE_HFS)
        return "Resize requires a flat HFS Standard guest volume, not an Apple partition map or HFS Plus.";
    return dolly_hfs_open_resized_view(source,from.start,from.bytes,to.bytes,plan,view);
}
