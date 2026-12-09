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

static int identify(const DollyAtaReadProbe *p,uint16_t *words,uint64_t enrolled)
{
    memset(words,0,DOLLY_ATA_IDENTIFY_WORDS*sizeof(*words));
    const size_t n=p->identify(p->context,words,DOLLY_ATA_IDENTIFY_WORDS);
    return n == DOLLY_ATA_IDENTIFY_WORDS && dolly_ata_identify_wwn(words,n)==enrolled;
}

static int read_sector(const DollyAtaReadProbe *p,size_t offset,void *out)
{
    const DollyBlockReadResult r=p->read(p->context,offset,out,SECTOR);
    return r.status==DOLLY_BLOCK_OK && r.bytes_read==SECTOR;
}

static int checked_part(DollyAtaRdbScratch *s,const DollyAtaRdbExpected *e)
{
    /* Do not pick a preferred header when a second RDSK signature exists. */
    unsigned headers=0;
    for (size_t i=0;i<META;i+=SECTOR)
        if (!memcmp(s->metadata+i,"RDSK",4)) ++headers;
    if (headers!=1) return 0;
    DollyBlockSource *r=NULL;
    if (dolly_block_open_backend(e->unit.bytes,snapshot_read,snapshot_close,
                                 s->metadata,&r)!=DOLLY_BLOCK_OK) return 0;
    DollyRdbStatus status=dolly_rdb_scan(r,0,SECTOR,META/SECTOR,&s->parsed);
    dolly_block_close(r);
    if(status!=DOLLY_RDB_OK) return 0;

    const DollyPartition *found=NULL;
    for(unsigned i=0;i<s->parsed.partition_count;++i) {
        const DollyPartition *part=&s->parsed.partitions[i];
        if(part->descriptor_block==e->part_block) found=part;
        else if(part->start_bytes < e->first+e->length &&
                e->first < part->start_bytes+part->length_bytes) return 0;
    }
    return found && found->dos_type_present && found->dos_type==UINT32_C(0x444f5301) &&
           found->block_size_longwords==128 && found->sectors_per_block==1 &&
           !found->sector_origin && found->start_bytes==e->first &&
           found->length_bytes==e->length;
}

int dolly_maintenance_probe_ata_rdb(const DollyAtaReadProbe *p,
        const DollyAtaRdbExpected *e,DollyAtaRdbScratch *s,DollyMaintenanceOffer *out)
{
    if(!p || !e || !s || !out || !p->view || !p->identify || !p->read ||
       !e->enrolled_wwn || !e->unit.epoch || e->unit.sector!=SECTOR ||
       e->unit.bytes%SECTOR || e->first<META || e->first>e->unit.bytes ||
       !e->length || e->length>e->unit.bytes-e->first ||
       e->first%SECTOR || e->length%SECTOR || e->part_block>=META/SECTOR)
        return 0;

    DollyAtaControllerView begin={0}, end={0};
    if(!p->view(p->context,&begin) || !matching_view(&e->unit,&begin) ||
       !identify(p,s->identify[0],e->enrolled_wwn)) return 0;
    for(size_t i=0;i<META;i+=SECTOR)
        if(!read_sector(p,i,s->metadata+i)) return 0;
    if(!checked_part(s,e)) return 0;
    for(size_t i=0;i<META;i+=SECTOR)
        if(!read_sector(p,i,s->sector) || memcmp(s->sector,s->metadata+i,SECTOR))
            return 0;
    if(!identify(p,s->identify[1],e->enrolled_wwn) ||
       !p->view(p->context,&end) || !matching_view(&begin,&end)) return 0;

    DollyMaintenanceOffer offer={0};
    if(!dolly_maintenance_match_ata_identity(e->enrolled_wwn,
              s->identify[0],DOLLY_ATA_IDENTIFY_WORDS,
              s->identify[1],DOLLY_ATA_IDENTIFY_WORDS,offer.target.extent.id)) return 0;
    offer.target.epoch=begin.epoch;
    offer.target.extent.bytes=begin.bytes;
    offer.target.extent.first=e->first;
    offer.target.extent.length=e->length;
    offer.target.extent.sector=begin.sector;
    offer.abi=DOLLY_MAINTENANCE_CONTRACT_V1;
    offer.capabilities=DOLLY_MAINTENANCE_MEDIA_ID;
    *out=offer;
    return 1;
}
