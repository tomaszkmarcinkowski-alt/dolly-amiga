#ifndef DOLLY_SHAPESHIFTER_RESIZE_H
#define DOLLY_SHAPESHIFTER_RESIZE_H
#include "dolly_hfs_audit.h"
#include "dolly_apple_media.h"

typedef enum DollyShapeEndpoint {
    DOLLY_SHAPE_FILEDISK,
    DOLLY_SHAPE_DEVICEDISK
} DollyShapeEndpoint;

typedef struct DollyShapeExtent {
    DollyShapeEndpoint kind;
    uint64_t start, bytes;
} DollyShapeExtent;

/* Transport rules apply identically to the built-in host tool and native
 * operation module caller. They do not interpret filesystem metadata. */
static inline const char *dolly_shapeshifter_check_extents(DollyBlockSource *source,
                                                           DollyShapeExtent from,DollyShapeExtent to) {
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
    return NULL;
}

/* Build a read-only exact-length source for a FileDisk/DeviceDisk copy.
 * The caller resolves the DeviceDisk extent against its RDB and verifies
 * exclusive access, non-overlap and overwrite policy before any write.
 * Targets never derive their start or extent from the Macintosh data. */
const char *dolly_shapeshifter_resize_source(DollyBlockSource *source,
                                             DollyShapeExtent from,DollyShapeExtent to,
                                             DollyHfsResizePlan *plan,DollyBlockSource **view);
#endif
