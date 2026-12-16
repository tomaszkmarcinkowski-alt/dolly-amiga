#include "dolly_maintenance_ata_rdb.h"

#include <string.h>

enum { SECTOR = 512, META = 16*SECTOR };

static int matching_view(const DollyAtaControllerView *expected,
                         const DollyAtaControllerView *actual)
{
    return actual->epoch && actual->epoch == expected->epoch &&
           actual->unit == expected->unit && actual->bytes == expected->bytes &&
           actual->sector == expected->sector;
}

static DollyBlockReadResult snapshot_read(void *ctx,uint64_t at,void *out,size_t n)
{
    /* The RDB parser sees the full device capacity for bounds calculations,
     * but no read is delegated outside the captured metadata. */
    if (at >= META || n > META-at)
        return (DollyBlockReadResult){DOLLY_BLOCK_ERANGE,0};
    memcpy(out,(const unsigned char *)ctx+(size_t)at,n);
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,n};
}

static void snapshot_close(void *ctx) { (void)ctx; }

static DollyAtaRdbStatus identify(const DollyAtaReadProbe *p,uint16_t *words,uint64_t enrolled)
{
    memset(words,0,DOLLY_ATA_IDENTIFY_WORDS*sizeof(*words));
    const size_t n=p->identify(p->context,words,DOLLY_ATA_IDENTIFY_WORDS);
    if(n!=DOLLY_ATA_IDENTIFY_WORDS) return DOLLY_ATA_RDB_IDENTIFY_READ_FAILED;
    const uint64_t wwn=dolly_ata_identify_wwn(words,n);
    if(!wwn) return DOLLY_ATA_RDB_WWN_UNVERIFIABLE;
    return wwn==enrolled ? DOLLY_ATA_RDB_OK : DOLLY_ATA_RDB_WWN_DIFFERENT;
}

static int read_sector(const DollyAtaReadProbe *p,size_t offset,void *out)
{
    const DollyBlockReadResult r=p->read(p->context,offset,out,SECTOR);
    return r.status==DOLLY_BLOCK_OK && r.bytes_read==SECTOR;
}

static DollyAtaRdbStatus checked_part(DollyAtaRdbScratch *s,const DollyAtaRdbExpected *e)
{
    /* Do not pick a preferred header when a second RDSK signature exists. */
    unsigned headers=0;
    for (size_t i=0;i<META;i+=SECTOR)
        if (!memcmp(s->metadata+i,"RDSK",4)) ++headers;
    if (headers!=1) return DOLLY_ATA_RDB_INVALID_RDB;
    DollyBlockSource *r=NULL;
    if (dolly_block_open_backend(e->unit.bytes,snapshot_read,snapshot_close,
                                 s->metadata,&r)!=DOLLY_BLOCK_OK) return DOLLY_ATA_RDB_METADATA_READ_FAILED;
    DollyRdbStatus status=dolly_rdb_scan(r,0,SECTOR,META/SECTOR,&s->parsed);
    dolly_block_close(r);
    if(status!=DOLLY_RDB_OK) return DOLLY_ATA_RDB_INVALID_RDB;

    const DollyPartition *found=NULL;
    for(unsigned i=0;i<s->parsed.partition_count;++i) {
        const DollyPartition *part=&s->parsed.partitions[i];
        if(part->descriptor_block==e->part_block) found=part;
        else if(part->start_bytes < e->first+e->length &&
                e->first < part->start_bytes+part->length_bytes) return DOLLY_ATA_RDB_OVERLAPPING;
    }
    return found && found->dos_type_present && found->dos_type==UINT32_C(0x444f5301) &&
           found->block_size_longwords==128 && found->sectors_per_block==1 &&
           !found->sector_origin && found->start_bytes==e->first &&
           found->length_bytes==e->length ? DOLLY_ATA_RDB_OK : DOLLY_ATA_RDB_PARTITION_DIFFERENT;
}

DollyAtaRdbStatus dolly_maintenance_probe_ata_rdb(const DollyAtaReadProbe *p,
        const DollyAtaRdbExpected *e,DollyAtaRdbScratch *s,DollyMaintenanceOffer *out)
{
    if(!p || !e || !s || !out || !p->view || !p->identify || !p->read ||
       !e->enrolled_wwn || !e->unit.epoch || e->unit.sector!=SECTOR ||
       e->unit.bytes%SECTOR || e->first<META || e->first>e->unit.bytes ||
       !e->length || e->length>e->unit.bytes-e->first ||
       e->first%SECTOR || e->length%SECTOR || e->part_block>=META/SECTOR)
        return DOLLY_ATA_RDB_INVALID_SELECTION;

    DollyAtaControllerView begin={0}, end={0};
    if(!p->view(p->context,&begin)) return DOLLY_ATA_RDB_CONTROLLER_UNAVAILABLE;
    if(!matching_view(&e->unit,&begin)) return DOLLY_ATA_RDB_SESSION_CHANGED;
    DollyAtaRdbStatus status=identify(p,s->identify[0],e->enrolled_wwn);
    if(status!=DOLLY_ATA_RDB_OK) return status;
    for(size_t i=0;i<META;i+=SECTOR)
        if(!read_sector(p,i,s->metadata+i)) return DOLLY_ATA_RDB_METADATA_READ_FAILED;
    status=checked_part(s,e);
    if(status!=DOLLY_ATA_RDB_OK) return status;
    for(size_t i=0;i<META;i+=SECTOR) {
        if(!read_sector(p,i,s->sector)) return DOLLY_ATA_RDB_METADATA_READ_FAILED;
        if(memcmp(s->sector,s->metadata+i,SECTOR)) return DOLLY_ATA_RDB_METADATA_CHANGED;
    }
    status=identify(p,s->identify[1],e->enrolled_wwn);
    if(status!=DOLLY_ATA_RDB_OK) return status;
    if(!p->view(p->context,&end)) return DOLLY_ATA_RDB_CONTROLLER_UNAVAILABLE;
    if(!matching_view(&begin,&end)) return DOLLY_ATA_RDB_SESSION_CHANGED;

    DollyMaintenanceOffer offer={0};
    if(!dolly_maintenance_match_ata_identity(e->enrolled_wwn,
              s->identify[0],DOLLY_ATA_IDENTIFY_WORDS,
              s->identify[1],DOLLY_ATA_IDENTIFY_WORDS,offer.target.extent.id)) return DOLLY_ATA_RDB_WWN_UNVERIFIABLE;
    offer.target.epoch=begin.epoch;
    offer.target.extent.bytes=begin.bytes;
    offer.target.extent.first=e->first;
    offer.target.extent.length=e->length;
    offer.target.extent.sector=begin.sector;
    offer.abi=DOLLY_MAINTENANCE_CONTRACT_V1;
    offer.capabilities=DOLLY_MAINTENANCE_MEDIA_ID;
    *out=offer;
    return DOLLY_ATA_RDB_OK;
}

const char *dolly_maintenance_ata_rdb_reason(DollyAtaRdbStatus status)
{
    switch(status) {
    case DOLLY_ATA_RDB_OK: return NULL;
    case DOLLY_ATA_RDB_INVALID_SELECTION: return "The selected disk or partition is not supported by this check.";
    case DOLLY_ATA_RDB_CONTROLLER_UNAVAILABLE: return "Dolly could not confirm that the controller is still available.";
    case DOLLY_ATA_RDB_SESSION_CHANGED: return "The controller session, disk unit or disk geometry changed.";
    case DOLLY_ATA_RDB_IDENTIFY_READ_FAILED: return "The drive did not return a complete ATA identification reply.";
    case DOLLY_ATA_RDB_WWN_UNVERIFIABLE: return "The drive did not provide a valid WWN.";
    case DOLLY_ATA_RDB_WWN_DIFFERENT: return "The drive's WWN does not match the approved disk.";
    case DOLLY_ATA_RDB_METADATA_READ_FAILED: return "Dolly could not read the disk's partition metadata.";
    case DOLLY_ATA_RDB_METADATA_CHANGED: return "The disk's partition metadata changed during verification.";
    case DOLLY_ATA_RDB_INVALID_RDB: return "No single valid RDB and partition list could be verified.";
    case DOLLY_ATA_RDB_OVERLAPPING: return "Another partition overlaps the selected range.";
    case DOLLY_ATA_RDB_PARTITION_DIFFERENT: return "The partition range or filesystem does not match the approved selection.";
    }
    return "Dolly could not verify the selected disk and partition.";
}
