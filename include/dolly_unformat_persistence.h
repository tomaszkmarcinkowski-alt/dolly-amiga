#ifndef DOLLY_UNFORMAT_PERSISTENCE_H
#define DOLLY_UNFORMAT_PERSISTENCE_H

#include "dolly_disk_vet.h"

/* In-place Unformat needs more than an accepted transport update and a
 * cache-served readback. Only a qualified backend for the same retained
 * endpoint may report MEDIA_SYNCED; success of CMD_UPDATE alone is ACK_ONLY.
 * This adapter is not backend qualification or a power-loss guarantee. */
typedef enum DollyUnformatSyncResult {
    DOLLY_UNFORMAT_SYNC_FAILED=0,
    DOLLY_UNFORMAT_SYNC_ACK_ONLY,
    DOLLY_UNFORMAT_SYNC_MEDIA_SYNCED
} DollyUnformatSyncResult;

typedef struct DollyUnformatPersistence {
    DollyVetSectorIO transport;
    DollyUnformatSyncResult (*sync)(void *);
    int failed;
} DollyUnformatPersistence;

static inline int dolly_unformat_persistence_idle(void *context) {
    DollyUnformatPersistence *p=context;
    return !p->failed && p->transport.idle(p->transport.context);
}

static inline int dolly_unformat_persistence_flush(void *context) {
    DollyUnformatPersistence *p=context;
    void *device=p->transport.context;
    if(dolly_unformat_persistence_idle(p) && p->transport.flush(device) &&
       p->transport.idle(device) && p->sync(device)==DOLLY_UNFORMAT_SYNC_MEDIA_SYNCED &&
       p->transport.idle(device))return 1;
    p->failed=1;
    return 0;
}

static inline int dolly_unformat_persistence_read(void *context,uint64_t at,void *out,size_t n) {
    DollyUnformatPersistence *p=context;
    if(dolly_unformat_persistence_idle(p) && p->transport.read(p->transport.context,at,out,n))
        return 1;
    p->failed=1;
    return 0;
}

static inline int dolly_unformat_persistence_write(void *context,uint64_t at,const void *in,size_t n) {
    DollyUnformatPersistence *p=context;
    if(dolly_unformat_persistence_idle(p) && p->transport.write(p->transport.context,at,in,n))
        return 1;
    p->failed=1;
    return 0;
}

/* Probe the qualified barrier before the first transaction write. Binding
 * needs caller-owned state that outlives io; the output io must not alias
 * transport. Reuse requires a fresh bind
 * after reopening and revalidating the target, not a retry on failure. */
static inline int dolly_unformat_persistence_bind(DollyUnformatPersistence *p,
    const DollyVetSectorIO *transport,DollyUnformatSyncResult (*sync)(void *),
    DollyVetSectorIO *io) {
    if(!io)return 0;
    *io=(DollyVetSectorIO){0};
    if(!p || !transport || !transport->idle || !transport->flush ||
       !transport->read || !transport->write || !sync)return 0;
    *p=(DollyUnformatPersistence){*transport,sync,0};
    if(!dolly_unformat_persistence_flush(p))return 0;
    *io=(DollyVetSectorIO){p,dolly_unformat_persistence_idle,dolly_unformat_persistence_flush,
                          dolly_unformat_persistence_read,dolly_unformat_persistence_write};
    return 1;
}

#endif
