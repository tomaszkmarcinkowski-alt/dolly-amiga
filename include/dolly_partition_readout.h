#ifndef DOLLY_PARTITION_READOUT_H
#define DOLLY_PARTITION_READOUT_H

#include "dolly_format.h"
#include "dolly_native_partition.h"
#include <stdio.h>

enum { DOLLY_PARTITION_CAPACITY_BYTES=32, DOLLY_PARTITION_READOUT_BYTES=40 };

/* GadTools shows one-based partition numbers; the map uses zero-based indices. */
static inline int dolly_partition_number_parse(const char *text,unsigned count,
                                               unsigned *index) {
    unsigned value=0,digits=0;
    if(!text || !index)return 0;
    for(;*text>='0' && *text<='9' && digits<2u;++text,++digits)
        value=value*10u+(unsigned)(*text-'0');
    if(*text || !value || value>count || value>DOLLY_PART_MAX)return 0;
    *index=value-1u;
    return 1;
}

/* Format a byte count without truncating small volumes to zero MiB. */
static inline void dolly_partition_capacity(char text[DOLLY_PARTITION_CAPACITY_BYTES],
                                            uint64_t bytes) {
    static const char *const units[]={"B","KiB","MiB","GiB","TiB","PiB","EiB"};
    char whole[21];
    uint64_t scale=1u;
    unsigned unit=0,tenth;
    while(unit+1u<sizeof(units)/sizeof(units[0]) && bytes/scale>=1024u) {
        scale*=1024u;
        ++unit;
    }
    dolly_format_decimal(whole,bytes/scale);
    tenth=(unsigned)((bytes%scale)*10u/scale);
    if(tenth)snprintf(text,DOLLY_PARTITION_CAPACITY_BYTES,"%s.%c %.3s",
                      whole,'0'+(int)tenth,units[unit]);
    else snprintf(text,DOLLY_PARTITION_CAPACITY_BYTES,"%s %.3s",whole,units[unit]);
}
/* Keep the stored RDB cylinder endpoints visible. Their difference is
 * the distance between displayed positions, not the partition capacity. */
static inline void dolly_partition_volume_readout(char text[160],
                                                   const DollyNativePartition *part) {
    char amount[DOLLY_PARTITION_CAPACITY_BYTES],offset[21];
    dolly_partition_capacity(amount,part->length_bytes);
    if(part->is_rdb && part->high_cyl>=part->low_cyl) {
        snprintf(text,160,"Volume: %.39s | Size: %s | Position: %lu-%lu (%lu cylinders)",
                 part->label,amount,(unsigned long)part->low_cyl,
                 (unsigned long)part->high_cyl,
                 (unsigned long)(part->high_cyl-part->low_cyl));
    } else {
        dolly_format_decimal(offset,part->start_bytes/512u);
        snprintf(text,160,"Volume: %.39s | Size: %s | Position: sector %s",
                 part->label,amount,offset);
    }
}
static inline void dolly_partition_map_readout(char text[DOLLY_PARTITION_READOUT_BYTES],
                                              DollyNativePartitionFormat format,
                                              const DollyNativePartition *selected) {
    const char *map=format==DOLLY_NATIVE_PARTITION_RDB?"RDB":
                    format==DOLLY_NATIVE_PARTITION_MBR?"MBR":"";
    if(selected && *map) {
        char amount[DOLLY_PARTITION_CAPACITY_BYTES];
        dolly_partition_capacity(amount,selected->length_bytes);
        snprintf(text,DOLLY_PARTITION_READOUT_BYTES,"%s | %s",map,amount);
    } else snprintf(text,DOLLY_PARTITION_READOUT_BYTES,"%s",map);
}
#endif
