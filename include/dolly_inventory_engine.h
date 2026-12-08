#ifndef DOLLY_INVENTORY_ENGINE_H
#define DOLLY_INVENTORY_ENGINE_H

#include "dolly_media_geometry.h"
#include "dolly_native_partition.h"

#define DOLLY_INVENTORY_DETAILS 10u
#define DOLLY_INVENTORY_DETAIL_BYTES 96u
#define DOLLY_INVENTORY_HEADER_ROWS 5u
#define DOLLY_INVENTORY_HEADER_BYTES 176u

typedef void (*DollyInventoryLine)(void *,const char *);

typedef struct DollyInventoryHeader {
    const char *driver,*device,*size,*ata;
    uint32_t unit;
    const DollyMediaGeometry *geometry; /* NULL when not verified */
    DollyInventoryLine emit;
    void *context;
} DollyInventoryHeader;

typedef struct DollyInventoryPartitionText {
    const DollyNativePartition *partition;
    unsigned number; /* one-based */
    DollyInventoryLine emit;
    void *context;
} DollyInventoryPartitionText;

int dolly_inventory_diagnostic_header(const DollyInventoryHeader *);
int dolly_inventory_diagnostic_row(const DollyInventoryPartitionText *);
int dolly_inventory_diagnostic_details(const DollyInventoryPartitionText *);

#endif
