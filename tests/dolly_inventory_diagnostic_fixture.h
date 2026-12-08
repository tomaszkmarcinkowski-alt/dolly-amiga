#ifndef DOLLY_INVENTORY_DIAGNOSTIC_FIXTURE_H
#define DOLLY_INVENTORY_DIAGNOSTIC_FIXTURE_H

#include "dolly_inventory_engine.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef int (*InventoryHeaderTest)(const DollyInventoryHeader *);
typedef int (*InventoryPartitionTest)(const DollyInventoryPartitionText *);

typedef struct InventoryCapture {
    unsigned used;
    char text[12][DOLLY_INVENTORY_HEADER_BYTES];
} InventoryCapture;

static void collect_inventory_text(void *context,const char *line) {
    InventoryCapture *c=context;
    assert(c->used<12u && strlen(line)<DOLLY_INVENTORY_HEADER_BYTES);
    snprintf(c->text[c->used++],sizeof(c->text[0]),"%s",line);
}

static void inventory_diagnostic_suite(InventoryHeaderTest header,InventoryPartitionTest row,
                                       InventoryPartitionTest details) {
    InventoryCapture c={0};
    DollyMediaGeometry g={.block_bytes=512,.block_count=32768,.cylinders=2048,.heads=1,
                          .sectors_per_track=16,.physical_sector_bytes=4096,
                          .capacity_source=DOLLY_GEOMETRY_SCSI_CAPACITY10};
    DollyInventoryHeader h={"scsi.device","UAE-IDE Sample","16 MiB","Unavailable",0,&g,
                             collect_inventory_text,&c};
    assert(header(&h) && c.used==5);
    assert(!strcmp(c.text[0],"Driver: scsi.device  |  Unit 0"));
    assert(!strcmp(c.text[1],"Device Name: UAE-IDE Sample"));
    assert(!strcmp(c.text[2],"Geometry: Cyl: 2048 | Heads: 1 | SPT: 16 (SCSI)"));
    assert(!strcmp(c.text[3],"Capacity: 16 MiB | 512 B/sector | 32768 sectors (SCSI) | 4096 B physical"));
    assert(!strcmp(c.text[4],"ATA IDENTIFY: Unavailable"));
    c.used=0;h.geometry=NULL;h.driver="";
    assert(header(&h) && c.used==5);
    assert(!strcmp(c.text[0],"Driver: Unavailable"));
    assert(!strcmp(c.text[2],"Geometry: CHS not reported"));
    assert(!strcmp(c.text[3],"Capacity: Not queried"));

    DollyNativePartition p={.label="DH0",.is_rdb=1,.length_bytes=512u*4096u,.start_bytes=8192,
        .dos_type=0x444f5307u,.dos_type_present=1,.boot_priority_present=1,.boot_priority=-5,
        .rdb_bootable=1,.max_transfer_present=1,.max_transfer=0x1fe00u,
        .dma_mask_present=1,.dma_mask=0x7ffffffeu,.fs_block_bytes=512,.sectors_per_block=1,
        .low_cyl=1,.high_cyl=256};
    DollyInventoryPartitionText r={&p,1,collect_inventory_text,&c};
    c.used=0;
    assert(row(&r) && c.used==1 && !strcmp(c.text[0],"1: DH0"));
    c.used=0;
    assert(details(&r) && c.used==10u);
    assert(!strcmp(c.text[1],"DosType: 0x444f5307  DOS\\7"));
    assert(!strcmp(c.text[2],"FastFileSystem (long filenames)"));
    assert(!strcmp(c.text[3],"BootPri: -5"));
    assert(!strcmp(c.text[4],"Bootable: Yes | Automount: No"));
    assert(!strcmp(c.text[9],"Size: 2 MiB"));

    c.used=0;p.outside_media=1;
    assert(row(&r) && !strcmp(c.text[0],"1: ! DH0"));
    c.used=0;
    assert(details(&r) && !strcmp(c.text[1],"Outside capacity reported by driver"));
    assert(!strcmp(c.text[2],"Last LBA: 4111"));

    c.used=0;
    p=(DollyNativePartition){.label="Entry",.mbr_type=0x76,.mbr_container=1,.mbr_slot=3,
                             .start_bytes=16u*512u,.length_bytes=32u*512u,.mbr_active=1};
    assert(row(&r) && !strcmp(c.text[0],"MBR Partition (RDB) 3"));
    c.used=0;
    assert(details(&r) && c.used==8u);
    assert(!strcmp(c.text[1],"Role: RDB container | Active: Yes"));
    assert(!strcmp(c.text[2],"Type 0x76: Amiga RDB container"));
    assert(!strcmp(c.text[4],"Last LBA: 47"));
    assert(!strcmp(c.text[6],"Contents not scanned"));
}

#endif
