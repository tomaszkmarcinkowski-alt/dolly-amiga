#include "dolly_checksum.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
/* Slow bitwise reference, independent of production lookup tables. */
static uint32_t ref_crc32(const unsigned char *p,size_t n) {
    uint32_t crc=UINT32_C(0xffffffff);
    for(size_t i=0;i<n;++i) {
        crc^=p[i];
        for(unsigned b=0;b<8u;++b)
            crc=(crc>>1)^((crc&1u)?UINT32_C(0xedb88320):0u);
    }
    return crc^UINT32_C(0xffffffff);
}
static void compare_reference(void) {
    unsigned char buf[16421];
    uint32_t random=UINT32_C(0x1045ba71);
    for(size_t i=0;i<sizeof(buf);++i) {
        random=random*UINT32_C(1664525)+UINT32_C(1013904223);
        buf[i]=(unsigned char)(random>>24);
    }
    for(unsigned i=0;i<256u;++i)buf[i]=(unsigned char)i;
    DollyChecksum s;
    dolly_checksum_init(&s);
    assert(dolly_checksum_update(&s,buf,sizeof(buf))==0);
    assert(s.bytes==sizeof(buf) && dolly_checksum_final(&s)==ref_crc32(buf,sizeof(buf)));
    dolly_checksum_init(&s);
    for(size_t i=0;i<sizeof(buf);) {
        size_t n=1u+i%107u;
        if(n>sizeof(buf)-i)n=sizeof(buf)-i;
        assert(dolly_checksum_update(&s,buf+i,n)==0);
        i+=n;
    }
    assert(s.bytes==sizeof(buf) && dolly_checksum_final(&s)==ref_crc32(buf,sizeof(buf)));
}
int main(void){
    DollyChecksum s;
    dolly_checksum_init(&s);
    assert(dolly_checksum_final(&s)==0);
    assert(dolly_checksum_update(&s,"123456789",9)==0);
    assert(dolly_checksum_final(&s)==UINT32_C(0xcbf43926));
    dolly_checksum_init(&s);
    assert(dolly_checksum_update(&s,"1234",4)==0);
    assert(dolly_checksum_update(&s,"56789",5)==0);
    assert(s.bytes==9 && dolly_checksum_final(&s)==UINT32_C(0xcbf43926));
    assert(dolly_checksum_update(&s,NULL,1)==-1);
    assert(dolly_checksum_update(&s,NULL,0)==0);
    assert(dolly_checksum_update(NULL,"x",1)==-1);
    s.bytes=UINT64_MAX;
    assert(dolly_checksum_update(&s,"x",1)==-1);
    compare_reference();
    puts("Dolly streaming CRC32 accidental-corruption test passed");
    return 0;
}
