typedef struct DollyVetRepairOverlay {
    DollyBlockSource *source;
    const DollyVetRootChecksumPlan *patches;
    unsigned count;
    const DollyVetRootChecksumPlan *extra;
    int preimage;
    Vet *audit_parent; /* Optional read-only simulation: exact preimages and shared cancellation. */
} DollyVetRepairOverlay;

static DollyBlockReadResult repair_overlay_read(void *context,uint64_t offset,
                                          void *data,size_t bytes) {
    DollyVetRepairOverlay *o=context;
    DollyBlockReadResult r=o->audit_parent?counted_read(o->audit_parent,offset,data,bytes):
                                             dolly_block_read(o->source,offset,data,bytes);
    if(r.status==DOLLY_BLOCK_OK)for(unsigned i=0;i<o->count+(o->extra!=NULL);++i) {
        const DollyVetRootChecksumPlan *p=i==o->count?o->extra:&o->patches[i];
        if(offset>=p->offset+512u || p->offset>=offset+bytes)continue;
        const uint64_t first=offset>p->offset?offset:p->offset;
        const uint64_t end=offset+bytes<p->offset+512u?offset+bytes:p->offset+512u;
        if(o->audit_parent && memcmp((const unsigned char *)data+(size_t)(first-offset),
                                      p->before+(size_t)(first-p->offset),(size_t)(end-first)))
            return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
        memcpy((unsigned char *)data+(size_t)(first-offset),
               (o->preimage?p->before:p->after)+(size_t)(first-p->offset),(size_t)(end-first));
    }
    return r;
}
