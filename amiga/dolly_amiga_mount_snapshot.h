#ifndef DOLLY_AMIGA_MOUNT_SNAPSHOT_H
#define DOLLY_AMIGA_MOUNT_SNAPSHOT_H

#include "dolly_amiga_physical_catalog.h"
#include <strings.h>

/* Classify one DOS-list snapshot without packets or sleeps. Key a volume
 * by its backing DOS registration, not by a globally nonunique label. */
static inline DollyMountHidden dolly_amiga_classify_mount_hidden(
    const DollyMountedVolume *expected,const DollyMountList *snapshot) {
    const DollyMountedVolume *match=NULL;
    for(unsigned j=0;j<snapshot->count;++j) {
        const DollyMountedVolume *live=&snapshot->entries[j];
        if(live->entry!=expected->entry && live->handler!=expected->handler &&
           strcasecmp(live->device,expected->device))continue;
        if(match || live->entry!=expected->entry || live->handler!=expected->handler ||
           strcasecmp(live->device,expected->device) ||
           live->start!=expected->start || live->length!=expected->length ||
           live->block_bytes!=expected->block_bytes || live->dos_type!=expected->dos_type)
            return DOLLY_MOUNT_HIDE_CHANGED;
        match=live;
    }
    if(!match)return DOLLY_MOUNT_HIDE_CHANGED;
    if(!match->volume[0])return DOLLY_MOUNT_HIDDEN;
    return strcasecmp(match->volume,expected->volume)?
           DOLLY_MOUNT_HIDE_CHANGED:DOLLY_MOUNT_HIDE_PENDING;
}

#endif
