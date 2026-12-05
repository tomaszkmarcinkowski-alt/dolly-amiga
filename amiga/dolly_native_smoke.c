#include "dolly_dos_args.h"
/* Dolly native 68000 smoke test. No device commands or disk writes.
 * Build with an AmigaOS C99-capable cross compiler and SDK.
 * The same program can be run on a POSIX host to test its logic.
 */
#include "dolly_block_source.h"
#include "dolly_rdb.h"
#include "dolly_rdb_audit.h"
#include "dolly_inventory.h"
#include "dolly_io_plan.h"
#include "dolly_maxtransfer.h"
#include "dolly_dma_policy.h"
#include "dolly_paths.h"
#include "dolly_version.h"
#include "dolly_selfcheck.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef DOLLY_AMIGAOS_MEMORY_PROFILING
#include <exec/memory.h>
#include <proto/exec.h>

/* Checkpoint samples, not a peak-usage profiler. No heap allocation. */
typedef struct {
    const char *name;
    unsigned long chip;
    unsigned long fast;
    unsigned long total;
    unsigned long largest;
} DollyMemorySample;
static DollyMemorySample memory_samples[4];
static unsigned memory_sample_count;

static void record_memory(const char *name) {
    DollyMemorySample *sample;
    if (memory_sample_count >= 4) return;
    sample = &memory_samples[memory_sample_count++];
    sample->name = name;
    sample->chip = (unsigned long)AvailMem(MEMF_CHIP);
    sample->fast = (unsigned long)AvailMem(MEMF_FAST);
    sample->total = (unsigned long)AvailMem(MEMF_ANY);
    sample->largest = (unsigned long)AvailMem(MEMF_ANY | MEMF_LARGEST);
}
static void print_memory_samples(void) {
    unsigned i;
    for (i = 0; i < memory_sample_count; ++i) {
        const DollyMemorySample *s = &memory_samples[i];
        printf("MEM %-12s chip=%lu fast=%lu total=%lu largest=%lu\n",
               s->name, s->chip, s->fast, s->total, s->largest);
    }
}
/* Synthetic planar display allocation only: no screens, DMA or disk I/O.
 * 320x256 at 2, 3 or 4 bitplanes (40 bytes/row/plane).
 * A fixed 64 KiB unallocated cushion is deliberately conservative.
 * These are capacity probes, NOT GUI memory requirements.
 */
static int run_chip_budget(void) {
    static const unsigned planes[] = {2u, 3u, 4u};
    const unsigned long plane_size = 40ul * 256ul;
    const unsigned long reserve = 65536ul;
    unsigned i;
    int failed = 0;
    printf("CHIP budget: synthetic 320x256 bitplanes; reserve=%lu\n", reserve);
    for (i = 0; i < sizeof(planes)/sizeof(planes[0]); ++i) {
        unsigned long bytes = plane_size * planes[i];
        unsigned long before = (unsigned long)AvailMem(MEMF_CHIP);
        unsigned long largest = (unsigned long)AvailMem(MEMF_CHIP | MEMF_LARGEST);
        unsigned long after;
        unsigned long restored;
        unsigned char *p;
        if (bytes > largest || before < bytes ||
            before - bytes < reserve || largest - bytes < reserve) {
            printf("CHIP %u planes bytes=%lu status=SKIP free=%lu largest=%lu\n",
                   planes[i], bytes, before, largest);
            continue;
        }
        p = (unsigned char *)AllocMem(bytes, MEMF_CHIP);
        if (!p) {
            printf("CHIP %u planes bytes=%lu status=FAIL alloc\n", planes[i], bytes);
            failed = 1;
            continue;
        }
        p[0] = 0x55u;
        p[bytes-1] = 0xaau;
        after = (unsigned long)AvailMem(MEMF_CHIP);
        {
            int intact = p[0] == 0x55u && p[bytes-1] == 0xaau;
            FreeMem(p, bytes);
            restored = (unsigned long)AvailMem(MEMF_CHIP);
            printf("CHIP %u planes bytes=%lu status=%s free_before=%lu free_during=%lu free_after=%lu\n",
                   planes[i], bytes,
                   (intact && restored == before) ? "PASS" : "FAIL",
                   before, after, restored);
            if (!intact || restored != before) failed = 1;
        }
    }
    return failed ? 10 : 0;
}
#else
#define record_memory(name) ((void)0)
#define print_memory_samples() ((void)0)
#endif

#define SMOKE_BS 512u
#define SMOKE_CAPACITY 4096u
static unsigned char disk_bytes[SMOKE_CAPACITY];
static unsigned smoke_stage;

static void put_be32(unsigned char *b, uint32_t value) {
    b[0]=(unsigned char)(value>>24);
    b[1]=(unsigned char)(value>>16);
    b[2]=(unsigned char)(value>>8);
    b[3]=(unsigned char)value;
}
static uint32_t read_be32(const unsigned char *b) {
    return ((uint32_t)b[0]<<24)|((uint32_t)b[1]<<16)|
           ((uint32_t)b[2]<<8)|(uint32_t)b[3];
}
static void seal_checksum(unsigned char *block, unsigned words) {
    uint32_t total=0;
    unsigned i;
    put_be32(block+4,words);
    put_be32(block+8,0);
    for(i=0;i<words;i++) total+=read_be32(block+4*i);
    put_be32(block+8,UINT32_C(0)-total);
}
static void build_fixture(void) {
    unsigned char *rdb=disk_bytes;
    unsigned char *part=disk_bytes+SMOKE_BS;
    memset(disk_bytes,0,sizeof(disk_bytes));
    memcpy(rdb,"RDSK",4);
    put_be32(rdb+16,SMOKE_BS);
    put_be32(rdb+28,1); /* PART linked-list head */
    put_be32(rdb+64,8); put_be32(rdb+68,1); put_be32(rdb+72,1);
    seal_checksum(rdb,64);
    memcpy(part,"PART",4);
    put_be32(part+16,UINT32_MAX);
    part[36]=3;
    memcpy(part+37,"DH0",3);
    put_be32(part+128,17);
    put_be32(part+132,128); /* longwords per filesystem block */
    put_be32(part+140,1);   /* heads */
    put_be32(part+144,1);   /* sectors per block */
    put_be32(part+148,1);   /* blocks per track */
    put_be32(part+164,4);   /* first cylinder => byte offset 2048 */
    put_be32(part+168,4);
    put_be32(part+128+11*4,30);  /* de_NumBuffers */
    put_be32(part+128+12*4,0);   /* de_BufMemType */
    put_be32(part+128+13*4,0x1fe00); /* de_MaxTransfer */
    put_be32(part+128+14*4,0x00fffffe); /* de_Mask */
    put_be32(part+192,0x444f5301);  /* de_DosType at 128+16*4 */
    seal_checksum(part,64);
}
static DollyBlockReadResult mem_read(void *context,uint64_t offset,
                                    void *destination,size_t length){
    DollyBlockReadResult result;
    const unsigned char *memory=(const unsigned char *)context;
    result.status=DOLLY_BLOCK_EIO;
    result.bytes_read=0;
    if(offset>SMOKE_CAPACITY || length>SMOKE_CAPACITY-(size_t)offset)
        return result;
    memcpy(destination,memory+(size_t)offset,length);
    result.status=DOLLY_BLOCK_OK;
    result.bytes_read=length;
    return result;
}
static void mem_close(void *unused){(void)unused;}
static int field_count(const DollyInventoryField *field,void *context){
    unsigned *count=(unsigned *)context;
    if(!field->key || !field->label)return 1;
    (*count)++;
    return 0;
}
static int run_selftest(void){
    DollyBlockSource *source=0;
    DollyRdb *rdb=0;
    DollyRdbStatus parsed;
    DollyRdbAudit audit;
    DollyIoReadPlan plan;
    DollyBlockStatus status;
    unsigned fields=0;
    char resource_path[80];
    int success=0;
    smoke_stage=7;
    record_memory("start");
    /* Refer to the global record without emitting a second magic string:
     * the post-link stamping tool requires a unique record marker. */
    if(strstr(dolly_version_text(),"$VER: Dolly ")==NULL ||
       ((volatile const unsigned char *)dolly_selfcheck_record)[0]!='D')
        goto cleanup;
    if(dolly_path_resource("Docs/Help.guide",resource_path,sizeof(resource_path))
       !=DOLLY_PATH_OK || strcmp(resource_path,"DOLLY:Docs/Help.guide")!=0)
        goto cleanup;
    if(dolly_path_resource("../SYS:Startup-Sequence",resource_path,
                           sizeof(resource_path))!=DOLLY_PATH_INVALID_RELATIVE)
        goto cleanup;
    smoke_stage=1;
    build_fixture();
    status=dolly_block_open_backend(sizeof(disk_bytes),mem_read,mem_close,
                                    disk_bytes,&source);
    if(status!=DOLLY_BLOCK_OK)goto cleanup;
    /* Allocate RDB result on the heap, never on the Amiga task stack. */
    rdb=(DollyRdb *)malloc(sizeof(*rdb));
    if(!rdb)goto cleanup;
    record_memory("allocated");
    smoke_stage=2;
    parsed=dolly_rdb_scan(source,0,SMOKE_BS,4,rdb);
    if(parsed!=DOLLY_RDB_OK || rdb->partition_count!=1)goto cleanup;
    if(strcmp(rdb->partitions[0].name,"DH0")!=0 ||
       rdb->partitions[0].start_bytes!=2048 ||
       rdb->partitions[0].length_bytes!=512)goto cleanup;
    if(!rdb->partitions[0].max_transfer_present ||
       rdb->partitions[0].max_transfer_bytes!=0x1fe00)goto cleanup;
    record_memory("parsed");
    smoke_stage=3;
    audit=dolly_rdb_audit(rdb,0,SMOKE_CAPACITY);
    if(audit.flags)goto cleanup;
    if(dolly_maxtransfer_classify(rdb->partitions[0].max_transfer_bytes,1)
       !=DOLLY_MT_AT_REFERENCE)goto cleanup;
    smoke_stage=4;
    if(dolly_inventory_partition(&rdb->partitions[0],field_count,&fields)!=0
       || fields<10)goto cleanup;
    smoke_stage=5;
    if(dolly_io_plan_read(UINT64_C(0x100000000),512,512,4096,0,&plan)
       !=DOLLY_BLOCK_EUNSUPPORTED)goto cleanup;
    if(dolly_io_plan_read(UINT64_C(0x100000000),512,512,4096,1,&plan)
       !=DOLLY_BLOCK_OK || plan.offset_high!=1 ||
       plan.command!=DOLLY_NSCMD_TD_READ64)goto cleanup;
    /* Fail closed on intentionally corrupted on-disk metadata. */
    if(dolly_dma_check_buffer(UINT64_C(0x00100000),512,0x00fffffeu,2)
       !=DOLLY_DMA_OK)goto cleanup;
    if(dolly_dma_check_buffer(UINT64_C(0x00ffff00),512,0x00fffffeu,2)
       !=DOLLY_DMA_OUTSIDE_MASK)goto cleanup;
    if(dolly_dma_check_buffer(UINT64_C(0x00000ff0),0x1020,
                              0x00002ffeu,2)!=DOLLY_DMA_OUTSIDE_MASK)
        goto cleanup;
    smoke_stage=6;
    disk_bytes[64]^=1;
    parsed=dolly_rdb_scan(source,0,SMOKE_BS,1,rdb);
    disk_bytes[64]^=1;
    if(parsed!=DOLLY_RDB_BAD_CHECKSUM)goto cleanup;
    disk_bytes[SMOKE_BS+196]^=1; /* PART DosType, covered by checksum */
    parsed=dolly_rdb_scan(source,0,SMOKE_BS,2,rdb);
    disk_bytes[SMOKE_BS+196]^=1;
    if(parsed!=DOLLY_RDB_BAD_CHECKSUM)goto cleanup;
    success=1;
    smoke_stage=0;
cleanup:
    if(rdb)free(rdb);
    if(source)dolly_block_close(source);
    record_memory("released");
    return success;
}
int main(int argc,char **argv){
    if(argc==2 && (strcmp(argv[1],"--version")==0 || dolly_dos_equal(argv[1],"VERSION"))){
        puts(dolly_version_text());return 0;
    }
#ifdef DOLLY_AMIGAOS_MEMORY_PROFILING
    if(argc==2 && (strcmp(argv[1],"--chip-budget")==0 || dolly_dos_equal(argv[1],"CHIPBUDGET")))
        return run_chip_budget();
#endif
    if(argc==2 && (strcmp(argv[1],"--selftest")==0 || dolly_dos_equal(argv[1],"SELFTEST"))){
        int result=run_selftest();
        puts(result?"Dolly native smoke: PASS":"Dolly native smoke: FAIL");
        if(!result)printf("Failed at stage %u\n",smoke_stage);
        printf("RDB result allocation: %lu bytes\n",(unsigned long)sizeof(DollyRdb));
        print_memory_samples();
        return result?0:10;
    }
    puts("VERSION/S,SELFTEST/S,CHIPBUDGET/S (choose one)");
    puts("No physical device is accessed; no disk writes are possible.");
    return argc==1 || dolly_dos_is_help(argc-1,argv+1)?0:20;
}
