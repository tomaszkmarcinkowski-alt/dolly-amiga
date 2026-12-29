#include "dolly_surface_log.h"
#include "dolly_scan_range.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    {
        DollyMediaGeometry device={.capacity_valid=1,.block_bytes=512,.physical_sector_bytes=512};
        assert(dolly_media_supports_512(&device));
        device.physical_sector_bytes=4096;
        assert(!dolly_media_supports_512(&device));
        device.block_bytes=4096;
        assert(!dolly_media_supports_512(&device));
        device.block_bytes=512;
        device.physical_sector_bytes=0;
        assert(dolly_media_supports_512(&device));
        device.sector_size_conflict=1;
        assert(!dolly_media_supports_512(&device));
        assert(dolly_ata_physical_sector_bytes(0x4000u,0)==512u);
        assert(dolly_ata_physical_sector_bytes(0x6003u,0)==4096u);
        assert(dolly_ata_physical_sector_bytes(0x5000u,2048u)==4096u);
        assert(!dolly_ata_physical_sector_bytes(0xffffu,0));
    }
    {
        DollyMediaGeometry geometry={.cylinders=100,.heads=4,.sectors_per_track=16};
        uint64_t lba;
        assert(dolly_scan_position("4294967297",&geometry,&lba) && lba==UINT64_C(4294967297));
        assert(dolly_scan_position("1/2/3",&geometry,&lba) && lba==98);
        assert(!dolly_scan_position("1/2/0",&geometry,&lba));
        assert(!dolly_scan_position("100/0/1",&geometry,&lba));
        assert(!dolly_scan_position("1/4/1",&geometry,&lba));
        assert(!dolly_scan_position("18446744073709551616",&geometry,&lba));
    }

    DollySurfaceLog log={0};
    DollyMediaGeometry geometry={0};
    DollySurfaceEvent error={0,1,DOLLY_SURFACE_UNREADABLE,DOLLY_BLOCK_EIO};
    const DollySurfaceLogPage *page;
    char line[DOLLY_LOG_LINE_SIZE];
    unsigned i;
    for(i=0;i<DOLLY_LOG_PAGE_SIZE+1u;++i)
        dolly_surface_log_add(&log,DOLLY_SURFACE_RETRY,UINT64_MAX-i,1,DOLLY_BLOCK_EIO);
    assert(log.first && log.first->count==DOLLY_LOG_PAGE_SIZE);
    assert(log.last && log.last!=log.first && log.last->count==1);
    assert(log.last->previous==log.first && log.first->next==log.last);
    assert(log.last->entries[0].lba==UINT64_MAX-DOLLY_LOG_PAGE_SIZE);
    page=log.first;
    dolly_surface_log_line(line,&page->entries[0],&geometry);
    assert(strstr(line,"18446744073709551615") && strstr(line,"Retry"));
    dolly_surface_log_clear(&log);
    assert(!log.first && !log.last && !log.omitted);
    dolly_surface_log_add(&log,DOLLY_SURFACE_BATCH_FAILED,0,32,DOLLY_BLOCK_ESHORT);
    dolly_surface_log_line(line,&log.first->entries[0],&geometry);
    assert(strstr(line,"LBA 0 +32 sectors") && strstr(line,"Batch failed"));
    dolly_surface_log_clear(&log);
    assert(strstr(line,"CHS unavailable"));
    geometry.cylinders=10;
    geometry.heads=2;
    geometry.sectors_per_track=40;
    geometry.block_count=810;
    dolly_surface_log_geometry(line,&geometry);
    assert(strstr(line,"10 cylinders / 2 heads / 40 sectors per track"));
    dolly_surface_log_line(line,&error,&geometry);
    assert(strstr(line,"LBA 0  CHS 0/0/1"));
    error.lba=79;
    dolly_surface_log_line(line,&error,&geometry);
    assert(strstr(line,"LBA 79  CHS 0/1/40"));
    error.lba=80;
    dolly_surface_log_line(line,&error,&geometry);
    assert(strstr(line,"LBA 80  CHS 1/0/1"));
    error.lba=799;
    dolly_surface_log_line(line,&error,&geometry);
    assert(strstr(line,"LBA 799  CHS 9/1/40"));
    error.lba=800;
    dolly_surface_log_line(line,&error,&geometry);
    assert(strstr(line,"CHS unavailable"));
    geometry.sectors_per_track=0;
    error.lba=1;
    dolly_surface_log_line(line,&error,&geometry);
    assert(strstr(line,"CHS unavailable"));
    dolly_surface_log_add(&log,DOLLY_SURFACE_ZERO_FILLED,100,1,DOLLY_BLOCK_EIO);
    dolly_surface_log_add(&log,DOLLY_SURFACE_ZERO_FILLED,101,1,DOLLY_BLOCK_EIO);
    dolly_surface_log_add(&log,DOLLY_SURFACE_ZERO_FILLED,102,1,DOLLY_BLOCK_EIO);
    dolly_surface_log_add(&log,DOLLY_SURFACE_ZERO_FILLED,200,1,DOLLY_BLOCK_ESHORT);
    assert(log.first->count==2 && log.first->entries[0].sectors==3);
    dolly_surface_log_discard_from(&log,102);
    assert(log.first->count==1 && log.first->entries[0].sectors==2);
    dolly_surface_log_line(line,&log.first->entries[0],&geometry);
    assert(strstr(line,"LBA 100 +2 sectors") && strstr(line,"Zero-filled"));
    dolly_surface_log_discard_from(&log,100);
    assert(!log.first && !log.last);
    puts("Surface Scan log: PASS");
    return 0;
}
