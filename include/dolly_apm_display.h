#ifndef DOLLY_APM_DISPLAY_H
#define DOLLY_APM_DISPLAY_H
#include "dolly_apple_media.h"
#include <stdio.h>
#include <string.h>

enum { DOLLY_HFS_NAME_LIMIT=27, DOLLY_APM_NAME_LIMIT=32 };

/* Keep at least the full Classic HFS name width. A longer APM label
 * expands the column for the entire list, not just for that row. */
static inline unsigned dolly_apm_display_name_width(const DollyAppleMap *map) {
    unsigned width=DOLLY_HFS_NAME_LIMIT;
    for(unsigned i=0;i<map->count;++i) {
        size_t n=strlen(map->volumes[i].name);
        if(n>width)width=(unsigned)n;
    }
    return width>DOLLY_APM_NAME_LIMIT?DOLLY_APM_NAME_LIMIT:width;
}

static inline void dolly_apm_display_row(char *row,size_t size,const DollyAppleVolume *part,
                                        unsigned name_width,const char *capacity) {
    const char *type=part->media==DOLLY_APPLE_HFS?"HFS Standard":
        part->media==DOLLY_APPLE_HFSX?"HFSX":
        dolly_apple_media_is_volume(part->media)?"HFS+":"HFS unverified";
    snprintf(row,size,"#%3lu %-*.*s | %-14s | %.17s",(unsigned long)part->entry,
             (int)name_width,(int)name_width,part->name[0]?part->name:"(unnamed)",type,capacity);
}
#endif
