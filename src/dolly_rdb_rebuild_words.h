#ifndef DOLLY_RDB_REBUILD_WORDS_H
#define DOLLY_RDB_REBUILD_WORDS_H

#include "dolly_rdb_rebuild.h"
enum { BS=DOLLY_RDB_REBUILD_SECTOR, PREFIX=DOLLY_RDB_PLACEMENT_MAX_SECTORS };
static inline uint32_t get(const unsigned char *p,unsigned word) {
    p+=4u*word;
    return (uint32_t)p[0]<<24 | (uint32_t)p[1]<<16 | (uint32_t)p[2]<<8 | p[3];
}
static inline void put(unsigned char *p,unsigned word,uint32_t v) {
    p+=4u*word;
    p[0]=(unsigned char)(v>>24);p[1]=(unsigned char)(v>>16);
    p[2]=(unsigned char)(v>>8);p[3]=(unsigned char)v;
}
static inline uint32_t sum(const unsigned char *p,unsigned words) {
    uint32_t n=0;
    for(unsigned i=0;i<words;++i)n+=get(p,i);
    return n;
}
static inline int blank(const unsigned char *p) {
    for(unsigned i=0;i<BS;++i)if(p[i])return 0;
    return 1;
}

#endif
