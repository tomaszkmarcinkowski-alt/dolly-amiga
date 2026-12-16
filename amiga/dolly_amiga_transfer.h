#ifndef DOLLY_AMIGA_TRANSFER_H
#define DOLLY_AMIGA_TRANSFER_H
#include "dolly_allocation_probe.h"
#include "dolly_amiga_surface_scan.h"
#include "dolly_amiga_restore_source.h"
#include "dolly_amiga_write.h"
#include "dolly_restore_transfer.h"
#include "dolly_dlrp.h"
#include "dolly_amiga_plugin_catalog.h"
#include "dolly_amiga_hfs.h"
struct MsgPort;
struct DollyRawOutput;

enum { DOLLY_HFS_PROJECTION_NONE, DOLLY_HFS_PROJECTION_RESIZE, DOLLY_HFS_PROJECTION_CONVERT };

typedef struct DollyAmigaTransfer {
    DollySurfaceScan reader;
    DollyAmigaRestoreSource image;
    DollyRestoreTransfer job;
    DollyAmigaWriteTarget target;
    DollyPhysicalEntry device;
    DollyMediaGeometry geometry;
    DollyIoHints io;
    char device_name[112];
    struct MsgPort *port;
    struct IOStdReq *request;
    DollyBlockSource *copy_extent,*resized_extent,*sfs_working;
    DollyAppleVolume apple_selection;
    DollyBlockSource *apm_original,*apm_extent;
    BPTR sfs_working_parent;
    struct DollyRawOutput *sfs_export;
    char sfs_export_path[256];
    DollyAmigaPlugin fs_plugin;
    DollyAmigaHfs hfs;
    DollyPluginRdbGeometry target_rdb;
    void *buffer;
    void *resume_scratch;
    DollyTransferRange *smart_ranges;
    size_t smart_range_count,smart_range_capacity;
    uint32_t source_first_crc,source_last_crc,target_first_crc,target_last_crc;
    uint32_t target_partition_dos_type;
    DollyMountList target_mounts,observed_mounts;
    struct Window *parent;
    unsigned minimum_opens,expected_opens;
    int check_target_mounts,may_have_written,whole_apple,shapeshifter_320;
    int opened,restoring,resizing,hfs_projection,destination_reload_needed,mount_destination;
    int switch_to_smart_copy,destination_reselect;
    DollyAllocationFamily allocation_family;
    unsigned mounted_count,mount_skipped;
    const char *failure;
    char validation_failure[160];
} DollyAmigaTransfer;

int dolly_amiga_transfer_open(DollyAmigaTransfer *transfer,struct Window *parent,
                     const DollyEndpoint *source,const DollyEndpoint *destination,int restore,unsigned copy_mode,
                     DollyPluginProgress smart_progress,void (*show_status)(const char *));
int dolly_amiga_transfer_resume(DollyAmigaTransfer *transfer,struct Window *parent,
                     const DollyDlrpTransferResume *resume,void (*show_status)(const char *));
/* Offer optional name changes after a completed copy or restore, while
 * the destination is still held and its filesystems remain offline. */
void dolly_amiga_transfer_review_names(DollyAmigaTransfer *transfer,
                                      const DollyEndpoint *destination,
                                      const char *summary,
                                      void (*show_status)(const char *));
void dolly_amiga_transfer_step(DollyAmigaTransfer *transfer);
void dolly_amiga_transfer_close(DollyAmigaTransfer *transfer);
int dolly_amiga_prepare_rdb_unmount(struct Window *parent,const char *driver,ULONG unit,
                uint64_t capacity,BPTR image_lock,BPTR recovery_drawer);
#endif
