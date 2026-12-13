#ifndef DOLLY_HFS_PLUS_CATALOG_H
#define DOLLY_HFS_PLUS_CATALOG_H

#include "dolly_block_source.h"
#include "dolly_sha256.h"

/* Shared with Warning Review so unrelated refusal reasons stay distinct. */
#define DOLLY_HFS_ROMAN_NAME_REFUSAL "Name is outside the verified Macintosh Roman subset."
#define DOLLY_HFS_CE_NAME_REFUSAL "Name is outside the experimental Macintosh Central European subset."

enum { DOLLY_HFS_PLUS_CATALOG_LIMIT=1536, DOLLY_HFS_LAYOUT_SIZE_CLASSES=8 };

typedef struct DollyHfsPlusCatalogReport {
    uint32_t files,folders,files_with_resources,classic_folder;
    uint32_t used_blocks,free_blocks; /* Reported only after a checked allocation map. */
    unsigned ownership_verified;
    uint64_t data_bytes,resource_bytes;
    /* Sum of per-fork rounded allocations at 512 B through 64 KiB. */
    uint64_t target_fork_blocks[DOLLY_HFS_LAYOUT_SIZE_CLASSES];
    char volume_name[28],classic_name[32];
} DollyHfsPlusCatalogReport;

enum { DOLLY_HFS_PLUS_LOSS_LIMIT=32 };
typedef enum DollyHfsPlusLossKind {
    DOLLY_HFS_PLUS_FINDER_TAGS,
    DOLLY_HFS_PLUS_FINDER_COMMENT,
    DOLLY_HFS_PLUS_ACL,
    DOLLY_HFS_PLUS_EXTRA_DATES,
    DOLLY_HFS_PLUS_BSD_PERMS
} DollyHfsPlusLossKind;

typedef struct DollyHfsPlusLoss {
    uint32_t catalog_id,value_bytes;
    DollyHfsPlusLossKind kind;
    char path[256];
    char attribute[128];
    unsigned char value_sha256[DOLLY_SHA256_BYTES];
} DollyHfsPlusLoss;

typedef struct DollyHfsPlusLossReview {
    unsigned count;
    DollyHfsPlusLoss items[DOLLY_HFS_PLUS_LOSS_LIMIT];
} DollyHfsPlusLossReview;

/* After the strict flat HFS+ header preflight, inspect a bounded catalog
 * and its inline forks. Initial conversion subset is printable ASCII.
 * With audit_ownership, account for all volume blocks and refuse nonempty
 * overflow, attributes and startup files. If loss_review is provided,
 * enumerate specifically reviewable inline attributes instead; errors
 * leave the list empty. This neither approves a loss nor writes.
 * A failure leaves out empty and identifies the related catalog ID. */
const char *dolly_hfs_plus_inspect_catalog(DollyBlockSource *source,uint64_t start,uint64_t bytes,
                                          int audit_ownership,DollyHfsPlusCatalogReport *out,
                                          uint32_t *bad_id,DollyHfsPlusLossReview *loss_review);
#endif
