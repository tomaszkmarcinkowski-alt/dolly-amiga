#ifndef DOLLY_MAC_SYSTEM_H
#define DOLLY_MAC_SYSTEM_H

#include "dolly_apple_media.h"

typedef enum DollyMacSystemStatus {
    DOLLY_MAC_SYSTEM_UNKNOWN,
    DOLLY_MAC_SYSTEM_NO_BLESSED_FOLDER,
    DOLLY_MAC_SYSTEM_VERSION_FOUND
} DollyMacSystemStatus;

typedef struct DollyMacSystem {
    DollyMacSystemStatus status;
    unsigned major,minor,patch;
} DollyMacSystem;

enum { DOLLY_MAC_SYSTEM_FOLDER_LIMIT=32, DOLLY_MAC_SYSTEM_PATH_CAP=192 };
typedef struct DollyMacSystemFolder {
    uint32_t cnid;
    DollyMacSystem version;
    char path[DOLLY_MAC_SYSTEM_PATH_CAP];
} DollyMacSystemFolder;
typedef struct DollyMacSystemFolders {
    uint32_t current_cnid;
    unsigned count;
    uint64_t volume_start,volume_bytes,free_bytes,header_offset;
    DollyAppleMedia media;
    uint32_t volume_entry;
    unsigned free_verified;
    char volume_name[28];
    char scan_error[100];
    DollyMacSystemFolder folders[DOLLY_MAC_SYSTEM_FOLDER_LIMIT];
} DollyMacSystemFolders;

/* Discover complete typed pairs on a bounded, clean Classic HFS volume.
 * Paths contain Classic name bytes; the folder CNID is the selection key. */
const char *dolly_mac_system_folders(DollyBlockSource *,uint64_t,uint64_t,DollyMacSystemFolders *);
/* Read the System resource fork from a corroborated, blessed Classic
 * directory. Unknown is not evidence that the volume is bootable. On
 * an Apple map, return the highest version actually verified. */
DollyMacSystem dolly_mac_system_probe(DollyBlockSource *source,uint64_t start,uint64_t bytes,
                                      DollyAppleMedia media);
/* Advisory only. 1 = Roman, 2 = Central European, 0 = inconclusive. */
unsigned dolly_mac_hfs_plus_script_hint(DollyBlockSource *,uint64_t,uint64_t);
static inline int dolly_mac_system_newer_than_81(DollyMacSystem version) {
    return version.status==DOLLY_MAC_SYSTEM_VERSION_FOUND &&
           (version.major*100u+version.minor*10u+version.patch)>810u;
}
#endif
