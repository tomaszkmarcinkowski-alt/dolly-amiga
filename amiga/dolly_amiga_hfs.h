#ifndef DOLLY_AMIGA_HFS_H
#define DOLLY_AMIGA_HFS_H
#include "dolly_amiga_operation_plugin.h"
#include "dolly_hfs_plugin.h"

typedef struct DollyAmigaHfs {
    BPTR segment;
    uint32_t entry;
    DollyBlockSource *view;
    char error[sizeof(((DollyHfsPluginResult *)0)->error)];
} DollyAmigaHfs;

/* Zero-initialize before first use. Sources outlive the session and its
 * projection. The returned error is valid until the next call on it. */
const char *dolly_amiga_hfs_call(DollyAmigaHfs *,uint32_t,DollyBlockSource *,
                                uint64_t,uint64_t,uint64_t,DollyHfsPluginResult *);
const char *dolly_amiga_hfs_call_review(DollyAmigaHfs *,uint32_t,DollyBlockSource *,
                                uint64_t,uint64_t,uint64_t,DollyHfsPluginResult *,DollyHfsPlusLossReview *);
const char *dolly_amiga_hfs_list_system_folders(DollyAmigaHfs *,DollyBlockSource *,uint64_t,DollyMacSystemFolders *);
const char *dolly_amiga_hfs_inventory(DollyAmigaHfs *,DollyBlockSource *,uint64_t,uint64_t,DollyMacSystemFolders *);
void dolly_amiga_hfs_close(DollyAmigaHfs *);
#endif
