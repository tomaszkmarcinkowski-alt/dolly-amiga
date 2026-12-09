#ifndef DOLLY_SCSI_CACHE_REPORT_H
#define DOLLY_SCSI_CACHE_REPORT_H

#include <stddef.h>

enum { DOLLY_SCSI_CACHE_CDB_BYTES=12, DOLLY_SCSI_CACHE_REPORT_BYTES=64 };
typedef enum DollyScsiCacheReport {
    DOLLY_SCSI_CACHE_UNKNOWN=0,
    DOLLY_SCSI_CACHE_NOT_REPORTED,
    DOLLY_SCSI_CACHE_DECLARED_STANDARD,
    DOLLY_SCSI_CACHE_DECLARED_VENDOR
} DollyScsiCacheReport;

/* Read-only MAINTENANCE IN / REPORT SUPPORTED OPERATION CODES.
 * This asks about SYNCHRONIZE CACHE(10); it never sends that command. */
static inline void dolly_scsi_cache_report_cdb(unsigned char cdb[DOLLY_SCSI_CACHE_CDB_BYTES]) {
    const unsigned char request[DOLLY_SCSI_CACHE_CDB_BYTES]={
        0xa3,0x0c,1,0x35,0,0,0,0,0,DOLLY_SCSI_CACHE_REPORT_BYTES,0,0
    };
    for(unsigned i=0;i<DOLLY_SCSI_CACHE_CDB_BYTES;++i)cdb[i]=request[i];
}

static inline DollyScsiCacheReport dolly_scsi_cache_parse_report(const unsigned char *data,
                                                 size_t actual,int io_error,int scsi_status) {
    if(io_error || scsi_status || !data || actual<4u || actual>DOLLY_SCSI_CACHE_REPORT_BYTES)
        return DOLLY_SCSI_CACHE_UNKNOWN;
    const unsigned support=data[1]&7u;
    if(support==1u)return DOLLY_SCSI_CACHE_NOT_REPORTED;
    if((support!=3u && support!=5u) || actual<14u || data[2]!=0 || data[3]!=10 || data[4]!=0x35)
        return DOLLY_SCSI_CACHE_UNKNOWN;
    return support==3u?DOLLY_SCSI_CACHE_DECLARED_STANDARD:DOLLY_SCSI_CACHE_DECLARED_VENDOR;
}

#endif
