#ifndef DOLLY_UNFORMAT_SNAPSHOT_H
#define DOLLY_UNFORMAT_SNAPSHOT_H
#include "dolly_disk_vet.h"

/* Flat DOS/0–3, 512-byte blocks, two reserved blocks. The caller
 * must keep the volume stable. Neither operation has a disk write handle. */
enum { DOLLY_SNAPSHOT_CONSTRAINED_ENTRIES=384, DOLLY_SNAPSHOT_CONSTRAINED_BYTES=60*1024 };
int dolly_unformat_snapshot_make_with_hooks(DollyBlockSource *,uint64_t,
                                  unsigned char **,size_t *,unsigned,const DollyVetHooks *);
int dolly_unformat_snapshot_preview_with_hooks(DollyBlockSource *,const void *,size_t,
                                     DollyBlockSource **,uint64_t *,unsigned,const DollyVetHooks *);
int dolly_unformat_snapshot_make(DollyBlockSource *,uint64_t,
                                  unsigned char **,size_t *);
/* Admit only an empty clean quick-format scaffold. On a match, return a
 * virtual old volume composed of the current data + verified old root/map
 * metadata. Keep source open and isolated for the lifetime of the view.
 * The snapshot is user-supplied historical evidence, not authentication. */
int dolly_unformat_snapshot_preview(DollyBlockSource *,const void *,size_t,
                                     DollyBlockSource **,uint64_t *);
/* Compare the complete independently reopened output with the final
 * revalidated recovery projection, not merely allocated extent digests. */
int dolly_unformat_snapshot_exact_copy(DollyBlockSource *,DollyBlockSource *,
                                      const DollyVetHooks *);
#endif
