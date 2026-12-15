#ifndef DOLLY_MAC_CATALOG_INTERNAL_H
#define DOLLY_MAC_CATALOG_INTERNAL_H
#include "dolly_block_source.h"
#include "dolly_hfs_plus_catalog.h"
#include "dolly_mac_system.h"

enum { SECTOR=512, MAX_LEAVES=4096, MAX_TREE_SCAN=8*1024*1024 };

typedef struct MacSpan {
    DollyBlockSource *source;
    uint64_t start,bytes,allocation;
    uint32_t block,blocks;
    uint32_t *budget;
} MacSpan;

typedef struct MacFork {
    uint64_t logical;
    uint32_t first[8],length[8];
} MacFork;

static inline uint16_t u16(const unsigned char *p) {
    return (uint16_t)((uint16_t)p[0]<<8|p[1]);
}
static inline uint32_t u32(const unsigned char *p) {
    return (uint32_t)u16(p)<<16|u16(p+2);
}
static inline uint64_t u64(const unsigned char *p) {
    return (uint64_t)u32(p)<<32|u32(p+4);
}
static inline int fits(uint64_t a,uint64_t n,uint64_t limit) {
    return a<=limit && n<=limit-a;
}
typedef int (*MacLeafRecordFn)(void *ctx,const unsigned char *record,unsigned length);
typedef int (*MacCatalogRecordFn)(void *ctx,uint32_t parent,const unsigned char *name,
                                  unsigned namelen,unsigned kind,const unsigned char *record,
                                  unsigned length);

int dolly_mac_span_read(const MacSpan *,uint64_t,void *,size_t);
int dolly_mac_read_fork(const MacSpan *,const MacFork *,uint64_t,void *,size_t);
int dolly_mac_inline_fork(const MacSpan *,MacFork *,int,const unsigned char *,uint64_t);
int dolly_mac_walk_leaves(const MacSpan *,const MacFork *,int,MacLeafRecordFn,void *);
int dolly_mac_walk_catalog(const MacSpan *,const MacFork *,int,MacCatalogRecordFn,void *);
int dolly_mac_locate_resource(const MacSpan *,const MacFork *,const char [4],uint16_t,uint64_t *,uint32_t *);
/* Copies exactly two sectors on success; NULL output performs validation only. */
int dolly_mac_read_system_boot(const MacSpan *,const MacFork *,unsigned char *);
DollyMacSystem dolly_mac_catalog_system(const MacSpan *,const MacFork *,int,uint32_t);
typedef enum MacNameMode {
    MAC_NAME_ASCII, MAC_NAME_CE, MAC_NAME_ROMAN
} MacNameMode;
/* Inventory visitors receive encoded Classic name bytes, not UTF-16. */
const char *dolly_hfs_plus_read_inventory(DollyBlockSource *,uint64_t,uint64_t,int,
                                         DollyHfsPlusCatalogReport *,uint32_t *,DollyHfsPlusLossReview *,
                                         MacCatalogRecordFn,void *,MacNameMode);
#endif
