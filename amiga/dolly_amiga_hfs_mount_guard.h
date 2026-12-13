#ifndef DOLLY_AMIGA_HFS_MOUNT_GUARD_H
#define DOLLY_AMIGA_HFS_MOUNT_GUARD_H
#include "dolly_amiga_mount_snapshot.h"

typedef enum DollyHfsMountGuard {
    DOLLY_HFS_MOUNT_READY,
    DOLLY_HFS_MOUNT_UNCERTAIN,
    DOLLY_HFS_MOUNT_INHIBIT_REFUSED,
    DOLLY_HFS_MOUNT_STILL_VISIBLE
} DollyHfsMountGuard;

/* A DOS registration without a mounted volume is not ours to inhibit or
 * release. If a volume was mounted, retain the exact handler identity. */
static inline DollyHfsMountGuard dolly_hfs_acquire_mount(
    const DollyPhysicalEntry *device,uint64_t start,uint64_t length,
    const DollyMountList *before,DollyMountList *scratch,int *locked) {
    *locked=0;
    if(!before->count)return DOLLY_HFS_MOUNT_READY;
    if(before->count!=1)return DOLLY_HFS_MOUNT_UNCERTAIN;
    const DollyMountedVolume *m=&before->entries[0];
    if(m->start!=start || m->length!=length || !m->entry)
        return DOLLY_HFS_MOUNT_UNCERTAIN;
    if(!m->volume[0])return DOLLY_HFS_MOUNT_READY;
    if(!m->handler || !dolly_amiga_inhibit_mount(m,1))
        return DOLLY_HFS_MOUNT_INHIBIT_REFUSED;
    *locked=1;
    return dolly_amiga_wait_mount_hidden(device,m,101,scratch)==DOLLY_MOUNT_HIDDEN?
        DOLLY_HFS_MOUNT_READY:DOLLY_HFS_MOUNT_STILL_VISIBLE;
}

static inline int dolly_hfs_mount_still_offline(const DollyMountList *before,
                                                const DollyMountList *now) {
    return now->count==before->count && (!now->count ||
           (now->count==1 &&
            dolly_amiga_classify_mount_hidden(&before->entries[0],now)==DOLLY_MOUNT_HIDDEN));
}
#endif
