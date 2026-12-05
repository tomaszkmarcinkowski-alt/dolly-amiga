#ifndef DOLLY_FORMAT_H
#define DOLLY_FORMAT_H
#include <stdint.h>

static inline void dolly_format_decimal(char out[21],uint64_t value) {
    char digits[20];
    unsigned count=0,i;
    do {
        digits[count++]=(char)('0'+value%10u);
        value/=10u;
    } while(value);
    for(i=0;i<count;++i)out[i]=digits[count-i-1u];
    out[count]='\0';
}

void dolly_format_block_amount(char text[40],uint64_t blocks,uint32_t block_bytes);
#endif
