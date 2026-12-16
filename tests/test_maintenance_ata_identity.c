#include "dolly_maintenance_ata_identity.h"

#include <assert.h>
#include <string.h>

static void checksum(uint16_t *w)
{
    unsigned sum=0;
    w[255]=0xa5;
    for(size_t i=0;i<256;++i) sum+=(w[i]>>8)+(w[i]&0xffu);
    w[255]|=(uint16_t)(((0u-sum)&0xffu)<<8);
}

int main(void)
{
    static const uint64_t wwn=UINT64_C(0x500123456789abcd);
    static const unsigned char expected[DOLLY_MAINTENANCE_ID_BYTES] = {
        'D','O','L','L','Y','-','A','T','A','-','W','W','N','1',0,0,
        0,0,0,0,0,0,0,0, 0x50,0x01,0x23,0x45,0x67,0x89,0xab,0xcd
    };
    uint16_t a[256]={0}, b[256]={0};
    unsigned char id[sizeof(expected)]={0}, before[sizeof(id)];
    a[0]=0x0040; a[84]=a[87]=0x4100;
    a[108]=0x5001; a[109]=0x2345; a[110]=0x6789; a[111]=0xabcd;
    assert(dolly_ata_identify_wwn(a,256)==wwn);
    memcpy(b,a,sizeof(a));
    checksum(b);
    assert(dolly_maintenance_match_ata_identity(wwn,a,256,b,256,id));
    assert(!memcmp(id,expected,sizeof(id)));
    memset(id,0x65,sizeof(id));
    memcpy(before,id,sizeof(id));

    /* A second label on a different medium cannot become the first one's
     * identity; model strings and capacity are unchanged in these tests. */
    b[111]^=1;
    assert(!dolly_ata_identify_wwn(b,256)); /* bad checksum */
    checksum(b);
    assert(dolly_ata_identify_wwn(b,256)==(wwn^1));
    assert(!dolly_maintenance_match_ata_identity(wwn,a,256,b,256,id));
    assert(!memcmp(id,before,sizeof(id)));
    memcpy(b,a,sizeof(a));
    assert(!dolly_maintenance_match_ata_identity(0,a,256,b,256,id));
    assert(!dolly_maintenance_match_ata_identity(wwn^1,a,256,b,256,id));
    assert(!dolly_maintenance_match_ata_identity(wwn,a,256,a,256,id));
    assert(!dolly_maintenance_match_ata_identity(wwn,a,256,b,255,id));
    assert(!dolly_maintenance_match_ata_identity(wwn,a,257,b,256,id));
    assert(!dolly_maintenance_match_ata_identity(wwn,a,256,NULL,256,id));
    assert(!memcmp(id,before,sizeof(id)));

#define REFUSE(word, value) do { \
    memcpy(b,a,sizeof(a)); b[word]=(value); \
    assert(!dolly_ata_identify_wwn(b,256)); \
} while(0)
    REFUSE(0,0x8000); /* ATAPI */
    REFUSE(0,0x0044); /* incomplete page */
    REFUSE(84,0x0100); /* no validity marker */
    REFUSE(84,0x4000); /* no WWN */
    REFUSE(87,0x4000); /* contradictory WWN support */
    REFUSE(87,0xffff);
    REFUSE(108,0x6001); /* different format */
    REFUSE(108,0x0150); /* accidental byte swap */
    memset(b,0,sizeof(b));
    assert(!dolly_ata_identify_wwn(b,256));
    memcpy(b,a,sizeof(a)); b[108]=0x5000; b[109]&=0xf;
    assert(!dolly_ata_identify_wwn(b,256)); /* zero OUI */
    b[108]=0x5fff; b[109]|=0xfff0;
    assert(!dolly_ata_identify_wwn(b,256)); /* reserved-looking OUI */
    memcpy(b,a,sizeof(a)); b[0]=0x848a;
    assert(dolly_ata_identify_wwn(b,256)==wwn); /* CFA explicit signature */
    return 0;
}
