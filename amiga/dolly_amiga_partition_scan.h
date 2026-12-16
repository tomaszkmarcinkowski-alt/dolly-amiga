#ifndef DOLLY_AMIGA_PARTITION_SCAN_H
#define DOLLY_AMIGA_PARTITION_SCAN_H
#include "dolly_amiga_device_query.h"
#include "dolly_dma_policy.h"
#include "dolly_rdb.h"
#include <dos/dos.h>
#include "dolly_native_partition.h"
/* Called ONLY after Query verified the specific driver/unit and geometry.
 * Reads at most 16 RDB discovery sectors and a bounded chain of 16
 * PART blocks, or an MBR boot sector; never writes a disk.
 * A structurally valid RDB can include flagged, unusable extents beyond
 * the reported capacity. Callers must check outside_media before use.
 */
int dolly_amiga_partition_scan(const char *driver,ULONG unit,
          const DollyMediaGeometry *geometry,DollyNativePartitionMap *out);
/* Read-only inventory may include container entries, without walking them. */
int dolly_amiga_inventory_scan(const char *driver,ULONG unit,
          const DollyMediaGeometry *geometry,DollyNativePartitionMap *out);
/* Revalidate the selected export size. Return the complete sectors staged. */
int dolly_amiga_partition_backup(const char *driver,ULONG unit,
          const DollyMediaGeometry *geometry,DollyNativePartitionFormat format,
          ULONG blocks,BPTR file,ULONG *exported);
#define DOLLY_RDB_RESTORE_MAX_BLOCKS 128u
struct Window;
typedef struct DollyRdbRestoreResult {
    ULONG compared,identical,written_verified,final_verified;
    int recovery_saved,final_check_started;
} DollyRdbRestoreResult;
/* A successful recovery sink publishes a durable copy before writes begin. */
typedef int (*DollyRdbRecoverySink)(void *context,const void *data,ULONG bytes);
/* Returns NULL on success, or a literal diagnostic on failure. */
const char *dolly_amiga_restore_rdb(struct Window *parent,const char *driver,ULONG unit,
          const DollyMediaGeometry *geometry,ULONG backup_blocks,BPTR backup,
          BPTR image_lock,BPTR recovery_lock,DollyRdbRecoverySink save_recovery,void *context,
          DollyRdbRestoreResult *result);
typedef struct DollyNativeRdbEdit {
    ULONG header_block,descriptor_block;
    DollyRdbCopyPlan plan;
    const UBYTE *snapshot;
    ULONG snapshot_bytes;
} DollyNativeRdbEdit;
DollyRdbStatus dolly_amiga_rdb_snapshot_handler(DollyBlockSource *live,const DollyNativeRdbEdit *edit,
                                                DollyRdbHandler *handler);
/* Apply an explicitly authorized plan. Uses the same recovery path as Restore RDB. */
const char *dolly_amiga_apply_rdb_layout(struct Window *parent,const char *driver,ULONG unit,
          const DollyMediaGeometry *geometry,ULONG blocks,const DollyNativeRdbEdit *edit,
          BPTR recovery_lock,DollyRdbRecoverySink save_recovery,void *context,
          DollyRdbRestoreResult *result);
int dolly_amiga_pick_rdb_file(struct Window *window,int save,char path[256]);
BPTR dolly_amiga_lock_rdb_drawer(const char *path);
typedef struct DollyRdbRecoveryFile {
    BPTR drawer;
    const char *path;
} DollyRdbRecoveryFile;
int dolly_amiga_save_rdb_recovery(void *context,const void *data,ULONG bytes);
struct DollyRdbRebuild;
const char *dolly_amiga_write_rebuilt_rdb(struct Window *,const char *,ULONG,
    DollyBlockSource *,uint32_t,const struct DollyRdbRebuild *,BPTR,
    DollyRdbRecoverySink,void *,int (*)(void *,uint64_t),void *,int *);
/* A physical survey borrows a read-only facade over the retained request.
 * Close the facade before closing the session; writes use only that session. */
typedef struct DollyScannedRdbDisk DollyScannedRdbDisk;
struct DollyRdbRebuildIO;
const char *dolly_amiga_open_scanned_rdb_disk(const char *driver,ULONG unit,
    DollyScannedRdbDisk **session,DollyBlockSource **source);
/* Disk Vet uses media/geometry/offline checks, not a driver-name allowlist.
 * This session doesn't grant RDB write authority. */
const char *dolly_amiga_open_scanned_vet_disk(const char *driver,ULONG unit,
    DollyScannedRdbDisk **session,DollyBlockSource **source);
#ifdef DOLLY_QA_STOCK_TRANSACTION
const char *dolly_qa_open_inhibited_vet_disk(const char *,ULONG,int (*)(void),
    DollyScannedRdbDisk **,DollyBlockSource **);
#endif
void dolly_amiga_close_scanned_rdb_disk(DollyScannedRdbDisk *session);
int dolly_amiga_recheck_scanned_rdb_disk(DollyScannedRdbDisk *session);
void dolly_amiga_scanned_rdb_io(DollyScannedRdbDisk *session,struct DollyRdbRebuildIO *io);
struct DollyVetSectorIO;
void dolly_amiga_scanned_vet_io(DollyScannedRdbDisk *,uint64_t,struct DollyVetSectorIO *);
struct DollyVetBitmapJournal;
void dolly_amiga_scanned_bitmap_io(DollyScannedRdbDisk *,const struct DollyVetBitmapJournal *,
                                  struct DollyVetSectorIO *);
int dolly_amiga_save_durable_vet_journal(const DollyRdbRecoveryFile *,const void *,ULONG);

int dolly_amiga_pick_undo_file(struct Window *,int,char path[256]);
int dolly_amiga_pick_named_backup_open(struct Window *,const char *,const char *,char path[256]);
int dolly_amiga_pick_named_rdb_save(struct Window *,const char *,const char *,char path[256]);
#endif
