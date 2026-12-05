#ifndef DOLLY_AMIGA_IMAGE_H
#define DOLLY_AMIGA_IMAGE_H
#include "dolly_amiga_surface_scan.h"
#include "dolly_dly_writer.h"
#include "dolly_dlrp.h"
#include "dolly_block_target.h"

struct DollyImageDrawer;
typedef struct DollyRawOutput DollyRawOutput;

/* The caller keeps the parent lock until open returns. Output owns its
 * own lock, and publishes the new file only after its verified writes. */
BPTR dolly_amiga_lock_image_drawer(const char *path,const char **name);
const char *dolly_amiga_raw_output_open(DollyRawOutput **out,BPTR drawer,const char *name,
                                        uint64_t bytes,uint32_t batch);
DollyBlockWriteStatus dolly_amiga_raw_output_write(void *out,uint64_t offset,
                                                   const void *data,size_t bytes,int verify);
const char *dolly_amiga_raw_output_close(DollyRawOutput **out,int publish);

typedef struct DollyAmigaImage {
    DollySurfaceScan reader;
    DollyDlyWriter dly;
    BPTR drawer,file;
    struct Window *parent;
    struct DollyImageDrawer *drawers;
    int staging,keep_staging,split,format_dly,part_opened;
    uint32_t apple_entry; /* Zero for a complete source extent. */
    int shapeshifter;
    int resuming,resume_dirty,resume_header_dirty;
    void *resume_buffer;
    DollyBlockSource *resume_decoded;
    uint32_t resume_bytes;
    uint64_t resume_until,resume_checked;
    DollyDlyCodec codec;
    uint32_t parts,part_sectors;
    uint64_t part_start,part_end,set_id;
    uint64_t closed_bytes;
    void (*transfer_activity)(int active);
    char part_stem[256];
    char name[256],partial[261],staged_file[528];
    const char *failure;
    char read_failure[64];
} DollyAmigaImage;

/* Initialize to zero. Each step copies one sector-aligned chunk. */
int dolly_image_open(DollyAmigaImage *image,const DollyEndpoint *source,
                     const DollyEndpoint *target,struct Window *parent);
int dolly_image_source_requires_raw(const DollyEndpoint *source,struct Window *parent);
int dolly_image_resume_open(DollyAmigaImage *image,const DollyDlrpImageResume *resume,
                            struct Window *parent);
int dolly_image_resume_confirm(DollyAmigaImage *image,const DollyEndpoint *target);
void dolly_image_step(DollyAmigaImage *image);
void dolly_image_cancel(DollyAmigaImage *image);
#endif
