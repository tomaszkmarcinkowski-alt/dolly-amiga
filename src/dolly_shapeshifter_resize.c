#include "dolly_shapeshifter_resize.h"
#include "dolly_apple_media.h"

const char *dolly_shapeshifter_resize_source(DollyBlockSource *source,
                                             DollyShapeExtent from,DollyShapeExtent to,
                                             DollyHfsResizePlan *plan,DollyBlockSource **view) {
    if(!view || !plan)return "Missing ShapeShifter resize result.";
    *view=NULL;
    const char *why=dolly_shapeshifter_check_extents(source,from,to);
    if(why)return why;
    if(dolly_apple_media_probe(source,from.start,from.bytes)!=DOLLY_APPLE_HFS)
        return "Resize requires a flat HFS Standard guest volume, not an Apple partition map or HFS Plus.";
    return dolly_hfs_open_resized_view(source,from.start,from.bytes,to.bytes,plan,view);
}
