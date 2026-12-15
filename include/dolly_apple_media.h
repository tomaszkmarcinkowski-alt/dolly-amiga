#ifndef DOLLY_APPLE_MEDIA_H
#define DOLLY_APPLE_MEDIA_H
#include "dolly_block_source.h"

typedef enum DollyAppleMedia {
    DOLLY_APPLE_UNKNOWN,
    DOLLY_APPLE_HFS,
    DOLLY_APPLE_HFS_PLUS,
    DOLLY_APPLE_WRAPPED_HFS_PLUS,
    DOLLY_APPLE_HFSX,
    DOLLY_APPLE_APM,
    DOLLY_APPLE_INVALID,
    DOLLY_APPLE_UNSUPPORTED,
    DOLLY_APPLE_UNREADABLE
} DollyAppleMedia;

enum { DOLLY_APPLE_MAP_LIMIT=128 };

typedef struct DollyAppleVolume {
    uint64_t offset,bytes; /* Relative to the start of the supplied span. */
    uint64_t partition_bytes;
    uint32_t entry;        /* One-based APM entry number. */
    DollyAppleMedia media;
    char name[33];
} DollyAppleVolume;

typedef struct DollyAppleMap {
    unsigned count;
    DollyAppleVolume volumes[DOLLY_APPLE_MAP_LIMIT];
} DollyAppleMap;

/* Inspect a bounded 512-byte-sector span. Recognition validates basic
 * geometry and map extents; it does not check filesystem integrity. */
DollyAppleMedia dolly_apple_media_probe(DollyBlockSource *source,uint64_t start,uint64_t bytes);
/* Only verified HFS-family volumes are listed. A failed map publishes no entries. */
DollyAppleMedia dolly_apple_media_inspect(DollyBlockSource *source,uint64_t start,uint64_t bytes,
                                         DollyAppleMap *map);
/* Copy selection: validate capacity and identity against a fresh map. */
int dolly_apple_volume_fits_filedisk(const DollyAppleVolume *,uint64_t target_bytes);
int dolly_apple_volume_still_selected(DollyBlockSource *,const DollyAppleVolume *);
/* Flat read-only view borrowing the original APM source until close. */
DollyBlockStatus dolly_apple_open_selected_filedisk(DollyBlockSource *,
                                  const DollyAppleVolume *,DollyBlockSource **out);
/* Read-only diagnostics: after validating the entire map, return bounded
 * Apple_HFS candidates even if their volume headers are damaged or unreadable.
 * Unlike media_inspect, this does not recognize flat volumes. A failed
 * map publishes no entries. Candidate offsets are relative to start. */
DollyAppleMedia dolly_apple_map_candidates(DollyBlockSource *,uint64_t start,uint64_t bytes,
                                          DollyAppleMap *map);
typedef struct DollyAppleWholeDisk {
    uint32_t partition_entries, driver_entries, map_fingerprint;
} DollyAppleWholeDisk;
/* Whole-disk operations require a bounded, non-hybrid 512-byte APM.
 * The fingerprint covers the complete map and driver descriptor, not
 * the volume payload. UNKNOWN means the input has no Apple disk marker. */
DollyAppleMedia dolly_apple_whole_disk(DollyBlockSource *,DollyAppleWholeDisk *);
/* Revalidate an APM selection on the exact image being opened. Reject
 * extended filesystems, changed coordinates and overlaps with DDR drivers. */
int dolly_apple_map_classic_target(DollyBlockSource *,uint64_t bytes,unsigned entry,
                                   uint64_t offset,uint64_t data_bytes,uint64_t partition_bytes);
/* Resolve a flat volume or a disk containing exactly one verified Apple_HFS
 * volume. Never choose between multiple candidates. Offsets are absolute. */
DollyAppleMedia dolly_apple_single_volume(DollyBlockSource *,uint64_t,uint64_t,DollyAppleVolume *);
const char *dolly_apple_media_name(DollyAppleMedia media);

int dolly_apple_media_is_volume(DollyAppleMedia media);
int dolly_shapeshifter_file_fits(uint64_t bytes);
int dolly_shapeshifter_partition_fits(uint64_t start,uint64_t bytes);
/* Raw DeviceDisk geometry for the 3.20 fork. Keep both editable sector
 * fields representable as signed Amiga LONGs. No driver claim is made. */
typedef enum DollyShapeDeviceDiskFit {
    DOLLY_SHAPE_DEVICE_INVALID, DOLLY_SHAPE_DEVICE_LEGACY,
    DOLLY_SHAPE_DEVICE_320, DOLLY_SHAPE_DEVICE_320_IO64
} DollyShapeDeviceDiskFit;
DollyShapeDeviceDiskFit dolly_shapeshifter_devicedisk_fit(uint64_t start,uint64_t bytes,
                                                         uint64_t capacity);
/* Classify the medium and check declared APM partition sizes, excluding
 * Apple_Free space. For flat media or a fully validated map, the optional
 * has_extended flag identifies HFS Plus, wrapped Plus, or HFSX. */
DollyAppleMedia dolly_shapeshifter_media_limits(DollyBlockSource *source,uint64_t start,
                                               uint64_t bytes,int *volume_too_large,int *has_extended);

/* Build a read-only disk view from a flat HFS-family volume and a trusted
 * three-entry, 512-byte-sector, non-hybrid APM disk template. The view
 * borrows both inputs until close.
 * NULL means success. The caller owns the returned view. */
const char *dolly_apple_disk_from_filedisk(DollyBlockSource *volume,DollyBlockSource *driver_template,
                                          DollyBlockSource **out);
#endif
