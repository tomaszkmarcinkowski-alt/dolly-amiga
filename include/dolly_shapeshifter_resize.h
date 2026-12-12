#ifndef DOLLY_SHAPESHIFTER_RESIZE_H
#define DOLLY_SHAPESHIFTER_RESIZE_H
#include "dolly_hfs_audit.h"

typedef enum DollyShapeEndpoint {
    DOLLY_SHAPE_FILEDISK,
    DOLLY_SHAPE_DEVICEDISK
} DollyShapeEndpoint;

typedef struct DollyShapeExtent {
    DollyShapeEndpoint kind;
    uint64_t start, bytes;
} DollyShapeExtent;

/* Build a read-only exact-length source for a FileDisk/DeviceDisk copy.
 * The caller resolves the DeviceDisk extent against its RDB and verifies
 * exclusive access, non-overlap and overwrite policy before any write.
 * Targets never derive their start or extent from the Macintosh data. */
const char *dolly_shapeshifter_resize_source(DollyBlockSource *source,
                                             DollyShapeExtent from,DollyShapeExtent to,
                                             DollyHfsResizePlan *plan,DollyBlockSource **view);
#endif
