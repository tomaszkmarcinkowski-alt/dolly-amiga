#ifndef DOLLY_RDB_REBUILD_H
#define DOLLY_RDB_REBUILD_H
#include "dolly_rdb_survey.h"

#define DOLLY_RDB_REBUILD_MAX_PARTITIONS 16u
#define DOLLY_RDB_REBUILD_SECTOR 512u

typedef struct DollyRdbRebuild {
    uint64_t disk_bytes;
    unsigned sectors, count;
    unsigned slot[DOLLY_RDB_REBUILD_MAX_PARTITIONS+1u]; /* RDSK first */
    unsigned char *original, *replacement;             /* complete RDB prefix */
} DollyRdbRebuild;

/* Build from a prefix captured before the survey. The same prefix must
 * still be present on the image after explicit approval of every row. */
const char *dolly_rdb_rebuild(DollyBlockSource *,const unsigned char *,unsigned,
    const DollyRdbSurveyReport *,const DollyRdbCandidate *,unsigned,DollyRdbRebuild *);
/* The recipe only builds bytes from a reread of the captured prefix.
 * Never pass a recipe result to a writer before host validation. */
const char *dolly_rdb_rebuild_plan(DollyBlockSource *,const unsigned char *,unsigned,
    const DollyRdbSurveyReport *,const DollyRdbCandidate *,unsigned,DollyRdbRebuild *);
int dolly_rdb_rebuild_validate(const DollyRdbRebuild *,DollyBlockSource *,const unsigned char *,
    unsigned,const DollyRdbSurveyReport *,const DollyRdbCandidate *,unsigned);
void dolly_rdb_rebuild_free(DollyRdbRebuild *);

/* Writer is deliberately separated from review. This entry point requires
 * an already qualified, offline target matching the source, explicit
 * approval, and a verified recovery copy published by the adapter. */
typedef struct DollyRdbRebuildIO {
    void *context;
    int (*idle)(void *);
    int (*read)(void *,uint64_t,void *,size_t);
    int (*flush)(void *);
    int (*write_verified)(void *,uint64_t,const void *,size_t);
} DollyRdbRebuildIO;
typedef enum DollyRdbRebuildWrite {
    DOLLY_REBUILD_NO_WRITE,
    DOLLY_REBUILD_WRITTEN,
    DOLLY_REBUILD_KEEP_BACKUP
} DollyRdbRebuildWrite;
DollyRdbRebuildWrite dolly_rdb_rebuild_write(const DollyRdbRebuild *,const DollyRdbRebuildIO *);
/* A rollback is not a generic raw restore. Differences are admissible only
 * in explicitly generated slots and only if their full contents match the
 * generated sector. Offset and length must be sector-aligned. */
int dolly_rdb_rollback_match(const DollyRdbRebuild *,uint64_t,
    const void *original_image,const void *live,size_t);
DollyRdbRebuildWrite dolly_rdb_rollback_write(const DollyRdbRebuild *,const DollyRdbRebuildIO *);
/* Private undo packet for a scanned image, distinct from a raw RDB export. */
size_t dolly_rdb_undo_size(unsigned sectors);
int dolly_rdb_undo_encode(const DollyRdbRebuild *,uint32_t image_crc,void *,size_t);
int dolly_rdb_undo_decode(const void *,size_t,DollyRdbRebuild *,uint32_t *image_crc);
#endif
