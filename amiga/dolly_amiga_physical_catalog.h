#ifndef DOLLY_AMIGA_PHYSICAL_CATALOG_H
#define DOLLY_AMIGA_PHYSICAL_CATALOG_H
/* Read-only snapshot of DOS disk tuples and Exec driver candidates.
 * Unit probing is separate and runs after driver selection. */
#include "dolly_dma_policy.h"
#include <exec/types.h>
#include <dos/dos.h>
#include <stdint.h>
#define DOLLY_PHYS_MAX 16u
#define DOLLY_PHYS_DRIVER_LEN 60u
#define DOLLY_UNIT_PROBE_COUNT 10u
typedef struct DollyPhysicalEntry {
    char driver[DOLLY_PHYS_DRIVER_LEN];
    ULONG unit;
    unsigned char unit_registered;
} DollyPhysicalEntry;
typedef struct DollyPhysicalCatalog {
    unsigned count,truncated,available;
    DollyPhysicalEntry entries[DOLLY_PHYS_MAX];
} DollyPhysicalCatalog;
/* Returns 1 for a unique disk, 2 for the registered RAM handler, 0 otherwise. */
/* A disk handler can have an unknown extent, reported as length zero. */
int dolly_physical_from_lock(BPTR lock,DollyPhysicalEntry *device,
                            uint64_t *start,uint64_t *length);
/* Returns 1 for a registered unit and -1 if enumeration is unavailable. */
int dolly_amiga_unit_registered(const char *driver,ULONG unit);
void dolly_physical_catalog_snapshot(DollyPhysicalCatalog *out);
unsigned dolly_physical_probe_units(const char *driver,ULONG units[DOLLY_UNIT_PROBE_COUNT]);
int dolly_logical_extent(const char *name,DollyPhysicalEntry *device,
                         uint64_t *start,uint64_t *length,ULONG *sector_bytes,
                         DollyIoHints *hints);
typedef struct DollyDosFsGeometry {
    ULONG reserved,preallocated,dos_type;
} DollyDosFsGeometry;
int dolly_logical_extent_fs(const char *name,DollyPhysicalEntry *device,
                            uint64_t *start,uint64_t *length,ULONG *sector_bytes,
                            DollyIoHints *hints,DollyDosFsGeometry *fs);
#define DOLLY_MOUNT_MAX 16u
#define DOLLY_MOUNT_NAME 42u
typedef struct DollyMountedVolume {
    char device[DOLLY_MOUNT_NAME],volume[DOLLY_MOUNT_NAME];
    struct DosList *entry; /* Identity only. */
    struct MsgPort *handler; /* Identity only. Never dereference after unlocking. */
    uint64_t start,length;
    ULONG block_bytes,dos_type;
    int suspended,quiet_offline;
} DollyMountedVolume;
typedef struct DollyMountList {
    unsigned count;
    DollyMountedVolume entries[DOLLY_MOUNT_MAX];
} DollyMountList;
/* Report active handlers on the selected unit whose ranges may overlap. */
int dolly_amiga_mounted_extents(const DollyPhysicalEntry *device,uint64_t start,
                               uint64_t bytes,int include_inactive,DollyMountList *out);
typedef enum {
    DOLLY_MOUNT_PENDING=0,
    DOLLY_MOUNT_PUBLISHED=1,
    DOLLY_MOUNT_CHANGED=2
} DollyMountPublication;
/* Bounded observation after release. Does not send packets to the handler,
 * prove readability, or replace a storage interlock. expected must not
 * alias scratch and must be captured before the volume was inhibited. */
DollyMountPublication dolly_amiga_wait_mount_publication(const DollyPhysicalEntry *device,
                                      const DollyMountedVolume *expected,ULONG attempts,
                                      DollyMountList *scratch);
typedef enum {
    DOLLY_MOUNT_HIDE_PENDING,
    DOLLY_MOUNT_HIDDEN,
    DOLLY_MOUNT_HIDE_CHANGED
} DollyMountHidden;
/* Observe a previously named volume after Inhibit. Poll up to roughly
 * ten seconds, without a blocking DOS-list lock. The stable device entry,
 * handler and extent identify the selected partition, not the label alone.
 * Does not send packets, access sectors, or acquire the inhibit itself. */
DollyMountHidden dolly_amiga_wait_mount_hidden(const DollyPhysicalEntry *device,
    const DollyMountedVolume *expected,ULONG attempts,DollyMountList *scratch);

/* dos_error is zero unless Inhibit itself supplies a DOS error. */
int dolly_amiga_inhibit_mount_ex(const DollyMountedVolume *mount,int suspend,LONG *dos_error);
int dolly_amiga_inhibit_mount(const DollyMountedVolume *mount,int suspend);
int dolly_amiga_lock_uses_mount(BPTR lock,const DollyMountedVolume *mount);
int dolly_amiga_file_uses_mount(BPTR file,const DollyMountedVolume *mount);
/* NULL means the device and volume are gone. On failure, return the
 * stage that blocked shutdown. An ACTION_DIE reply is requested once. */
const char *dolly_amiga_unmount_checked(const DollyMountedVolume *mount,LONG *dos_error);
#endif
