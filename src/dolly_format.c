#include "dolly_format.h"
#include <stdio.h>

void dolly_format_block_amount(char text[40],uint64_t blocks,uint32_t block_bytes) {
    static const char *const units[]={"B","KiB","MiB","GiB"};
    uint64_t bytes=blocks*block_bytes,scale=1u;
    unsigned unit=0,hundredths;
    char count[21],whole[21];
    while(unit<3u && bytes>=scale*1024u) {
        scale*=1024u;
        ++unit;
    }
    dolly_format_decimal(count,blocks);
    hundredths=(unsigned)(((bytes%scale)*100u+scale/2u)/scale);
    dolly_format_decimal(whole,bytes/scale+hundredths/100u);
    if(hundredths%100u)
        snprintf(text,40,"%.10s (%.10s.%02u %s)",count,whole,
                 hundredths%100u,units[unit]);
    else
        snprintf(text,40,"%.10s (%.10s %s)",count,whole,units[unit]);
}
