#include "dolly_scsi_cache_report.h"
#include <assert.h>
#include <string.h>

int main(void) {
    const unsigned char expected[]={0xa3,0x0c,1,0x35,0,0,0,0,0,64,0,0};
    unsigned char cdb[DOLLY_SCSI_CACHE_CDB_BYTES];
    dolly_scsi_cache_report_cdb(cdb);
    assert(!memcmp(cdb,expected,sizeof(expected)));
    unsigned char reply[DOLLY_SCSI_CACHE_REPORT_BYTES]={0,3,0,10,0x35};
    assert(dolly_scsi_cache_parse_report(reply,14,0,0)==DOLLY_SCSI_CACHE_DECLARED_STANDARD);
    for(size_t n=0;n<14;++n)
        assert(dolly_scsi_cache_parse_report(reply,n,0,0)==DOLLY_SCSI_CACHE_UNKNOWN);
    assert(dolly_scsi_cache_parse_report(reply,sizeof(reply)+1u,0,0)==DOLLY_SCSI_CACHE_UNKNOWN);
    assert(dolly_scsi_cache_parse_report(reply,14,-3,0)==DOLLY_SCSI_CACHE_UNKNOWN);
    assert(dolly_scsi_cache_parse_report(reply,14,0,2)==DOLLY_SCSI_CACHE_UNKNOWN);
    assert(dolly_scsi_cache_parse_report(NULL,14,0,0)==DOLLY_SCSI_CACHE_UNKNOWN);
    reply[3]=16;
    assert(dolly_scsi_cache_parse_report(reply,22,0,0)==DOLLY_SCSI_CACHE_UNKNOWN);
    reply[3]=10;reply[4]=0x91;
    assert(dolly_scsi_cache_parse_report(reply,14,0,0)==DOLLY_SCSI_CACHE_UNKNOWN);
    reply[4]=0x35;reply[1]=5;
    assert(dolly_scsi_cache_parse_report(reply,14,0,0)==DOLLY_SCSI_CACHE_DECLARED_VENDOR);
    reply[1]=1;
    assert(dolly_scsi_cache_parse_report(reply,4,0,0)==DOLLY_SCSI_CACHE_NOT_REPORTED);
    for(unsigned support=0;support<=7;support++) {
        if(support==1 || support==3 || support==5)continue;
        reply[1]=(unsigned char)support;
        assert(dolly_scsi_cache_parse_report(reply,14,0,0)==DOLLY_SCSI_CACHE_UNKNOWN);
    }
    return 0;
}
