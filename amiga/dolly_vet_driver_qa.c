/* Private WinUAE dry-run: exercise the exact production Disk Vet admission
 * path. Use only a synthetic read-only fixture; no write APIs are called. */
#include "dolly_amiga_partition_scan.h"
#include "dolly_amiga_physical_catalog.h"
#include "dolly_block_source.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int read_tag(DollyBlockSource *disk,uint64_t lba,const char tag[4]) {
    unsigned char bytes[512]={0};
    DollyBlockReadResult r=dolly_block_read(disk,lba*512u,bytes,sizeof(bytes));
    const int tag_ok=!memcmp(bytes,tag,4);
    printf("LBA %lu: status=%d bytes=%lu tag=%s\n",(unsigned long)lba,
           (int)r.status,(unsigned long)r.bytes_read,tag_ok?"matched":"mismatch");
    return r.status==DOLLY_BLOCK_OK && r.bytes_read==sizeof(bytes) && tag_ok;
}

int main(int argc,char **argv) {
    DollyScannedRdbDisk *session=NULL;
    DollyBlockSource *disk=NULL;
    char driver[DOLLY_PHYS_DRIVER_LEN];
    if(argc!=4 || strlen(argv[1])>=sizeof(driver) || strlen(argv[2])!=1 ||
       argv[2][0]<'0' || argv[2][0]>'6' ||
       (strcmp(argv[3],"offline") && strcmp(argv[3],"registered")))return 20;
    strcpy(driver,argv[1]);
    const ULONG unit=(ULONG)(argv[2][0]-'0');
    const int mounted=!strcmp(argv[3],"registered");
    const int registered=dolly_amiga_unit_registered(driver,unit);
    const char *why=dolly_amiga_open_scanned_vet_disk(driver,unit,&session,&disk);
    printf("%s unit=%lu registered=%d Disk Vet: %s\n",driver,unit,registered,
           why?why:"accepted");
    /* Make sure the live session owns the name instead of borrowing the
     * selector's stack buffer. Use the same geometry/reprobe as real Vet. */
    memset(driver,0,sizeof(driver));
    int ok=mounted && registered==1 && why && !session && !disk;
    if(!mounted && registered==0 && !why && session && disk) {
        const uint64_t size=dolly_block_size(disk);
        const int rdb=read_tag(disk,0,"RDSK");
        const int fs=read_tag(disk,16,"DOS\1");
        const int idle=dolly_amiga_recheck_scanned_rdb_disk(session);
        printf("reported bytes=%lu; retained session verified=%d\n",(unsigned long)size,idle);
        DollyRdb *map=malloc(sizeof(*map));
        if(map) {
            const DollyRdbStatus result=dolly_rdb_scan(disk,0,512,16,map);
            printf("RDB within reported capacity: %s\n",dolly_rdb_status_name(result));
            /* The fixture includes a second partition ending at LBA 272.
             * An IDE geometry clipped below that must not produce a usable
             * RDB layout, even though its first partition can be read. */
            const int cap_ok=size>=139264u?
                (result==DOLLY_RDB_OK && map->partition_count==2):
                result==DOLLY_RDB_OUT_OF_RANGE;
            ok=rdb && fs && idle && cap_ok;
            free(map);
        }
    }
    if(disk)dolly_block_close(disk);
    dolly_amiga_close_scanned_rdb_disk(session);
    if(strcmp(argv[1],"scsi.device") && !mounted) {
        why=dolly_amiga_open_scanned_rdb_disk(argv[1],unit,&session,&disk);
        ok=ok && why && !session && !disk;
        printf("Separate RDB policy: %s\n",why?why:"unexpected acceptance");
        if(disk)dolly_block_close(disk);
        dolly_amiga_close_scanned_rdb_disk(session);
    }
    puts(ok?"VET_DRIVER_QA PASS":"VET_DRIVER_QA FAIL");
    return ok?0:20;
}
