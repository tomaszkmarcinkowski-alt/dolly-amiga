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
