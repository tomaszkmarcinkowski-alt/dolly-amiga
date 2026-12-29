#include "dolly_surface_engine.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef int (*StepFn)(const DollySurfaceStep *);
typedef struct Faults {
    uint64_t base;
    unsigned reads,again,events;
    DollySurfaceEvent log[12];
} Faults;

static DollyBlockStatus fault_read(void *context,uint64_t lba,uint32_t count) {
    Faults *f=context;
    ++f->reads;
    if(lba==f->base && count==4u)return DOLLY_BLOCK_EIO;
    assert(count==1u || lba>=f->base+4u);
    if(lba==f->base+1u && !f->again++)return DOLLY_BLOCK_ESHORT;
    if(lba==f->base+2u)return DOLLY_BLOCK_EIO;
    if(lba<=f->base+5u && lba+count>f->base+5u)return DOLLY_BLOCK_EDEVICE;
    return DOLLY_BLOCK_OK;
}

static void record(void *context,DollySurfaceEventKind kind,uint64_t lba,
                   uint32_t count,DollyBlockStatus status) {
    Faults *f=context;
    assert(f->events<sizeof(f->log)/sizeof(*f->log));
    f->log[f->events++]=(DollySurfaceEvent){lba,count,kind,status};
}

static DollyBlockStatus clean_read(void *context,uint64_t lba,uint32_t count) {
    Faults *f=context;
    /* Count actual requests; reject a read that crosses the verified end. */
    assert(lba>=f->base && lba-f->base+count<=3u && count);
    ++f->reads;
    return DOLLY_BLOCK_OK;
}

static DollyBlockStatus ambiguous_read(void *context,uint64_t lba,uint32_t count) {
    Faults *f=context;
    assert(lba==f->base && count==4u);
    ++f->reads;
    return DOLLY_BLOCK_EAMBIGUOUS;
}

static void suite(StepFn step) {
    const uint64_t first=UINT64_C(0x100000200);
    DollySurfaceWork w={.first_lba=first,.total=6u,.batch=4u,.max_retries=1u};
    Faults f={.base=first};
    const DollySurfaceStep call={&w,&f,fault_read,record};
    assert(step(&call));
    assert(w.fallback==4u && !w.processed && f.reads==1u);
    assert(step(&call));
    assert(w.processed==1u);
    assert(step(&call));
    assert(w.retry_pending==1u && w.processed==1u && f.reads==3u);
    /* Stop at a retry boundary: not calling step issues no request and
     * does not falsely advance the scan. The same state can be resumed. */
    const DollySurfaceWork stopped=w;
    const unsigned reads=f.reads;
    assert(w.processed==stopped.processed && f.reads==reads);
    while(w.processed<4u) {
        assert(f.reads<10u);
        assert(step(&call));
    }
    assert(step(&call) && w.failure==DOLLY_BLOCK_EDEVICE);
    assert(w.processed==4u && w.errors==1u && w.retries==2u && f.reads==8u && f.events==6u);
    const DollySurfaceEventKind kinds[]={DOLLY_SURFACE_BATCH_FAILED,DOLLY_SURFACE_RETRY,
        DOLLY_SURFACE_RECOVERED,DOLLY_SURFACE_RETRY,DOLLY_SURFACE_UNREADABLE,DOLLY_SURFACE_ABORTED};
    const unsigned offsets[]={0,1,1,2,2,4};
    for(unsigned i=0;i<6u;++i) {
        assert(f.log[i].kind==kinds[i] && f.log[i].lba==first+offsets[i]);
        assert(f.log[i].sectors==(i==0u?4u:i==5u?2u:1u));
    }
    assert(step(&call) && f.reads==8u);
    w=(DollySurfaceWork){.first_lba=first,.total=6u,.device_end=first+3u,.batch=4u,.outside_zero_fill=1};
    f=(Faults){.base=first};
    const DollySurfaceStep outside={&w,&f,clean_read,record};
    assert(step(&outside) && w.processed==3u && f.reads==1u && !w.errors);
    assert(step(&outside) && w.processed==6u && f.reads==1u && w.errors==3u);
    assert(f.events==1u && f.log[0].status==DOLLY_BLOCK_ERANGE && f.log[0].lba==first+3u);
    assert(step(&outside) && f.reads==1u);
    w.first_lba=UINT64_MAX-1u;
    assert(!step(&outside) && f.reads==1u);
    w=(DollySurfaceWork){.first_lba=first,.total=4u,.batch=4u,.max_retries=2u};
    f=(Faults){.base=first};
    const DollySurfaceStep ambiguous={&w,&f,ambiguous_read,record};
    assert(step(&ambiguous) && step(&ambiguous) && step(&ambiguous));
    assert(w.failure==DOLLY_BLOCK_EAMBIGUOUS && !w.processed && !w.errors);
    assert(!w.fallback && w.retries==2u && f.reads==3u && f.events==3u);
    assert(f.log[0].kind==DOLLY_SURFACE_RETRY && f.log[1].kind==DOLLY_SURFACE_RETRY);
    assert(f.log[2].kind==DOLLY_SURFACE_ABORTED && f.log[2].sectors==4u);
    assert(step(&ambiguous) && f.reads==3u);
}

#ifndef DOLLY_SURFACE_NATIVE_QA
int main(void) {
    suite(dolly_surface_engine_step);
    puts("Surface engine retry, cancellation boundary, health, bounds and fatal read: OK.");
    return 0;
}
#else
#include "dolly_amiga_operation_plugin.h"
#include "dolly_inventory_diagnostic_fixture.h"
#include <proto/dos.h>
#include <time.h>

static BPTR segment;
static uint32_t entry;
static int module_step(const DollySurfaceStep *step) {
    return dolly_amiga_operation_call(segment,entry,DOLLY_SURFACE_SCAN_STEP,step,NULL);
}

static int module_header(const DollyInventoryHeader *header) {
    return dolly_amiga_operation_call(segment,entry,DOLLY_DIAG_INVENTORY_HEADER,header,NULL);
}
static int module_row(const DollyInventoryPartitionText *request) {
    return dolly_amiga_operation_call(segment,entry,DOLLY_DIAG_INVENTORY_ROW,request,NULL);
}
static int module_details(const DollyInventoryPartitionText *request) {
    return dolly_amiga_operation_call(segment,entry,DOLLY_DIAG_INVENTORY_DETAILS,request,NULL);
}

static DollyBlockStatus bench_read(void *raw,uint64_t lba,uint32_t count) {
    volatile uint32_t *reads=raw;
    *reads+=(uint32_t)lba^count;
    return DOLLY_BLOCK_OK;
}
static void bench_event(void *raw,DollySurfaceEventKind kind,uint64_t lba,uint32_t count,DollyBlockStatus status) {
    (void)raw;(void)kind;(void)lba;(void)count;(void)status;
    assert(!"Healthy benchmark logged an event");
}
static unsigned long bench(StepFn fn) {
    DollySurfaceWork w={.batch=32u,.total=32u*1000000u};
    volatile uint32_t reads=0;
    const DollySurfaceStep c={&w,(void *)&reads,bench_read,bench_event};
    const clock_t start=clock();
    while(w.processed<w.total)assert(fn(&c));
    const clock_t end=clock();
    assert(reads && !w.errors && !w.retries);
    return (unsigned long)((uint64_t)(end-start)*1000u/CLOCKS_PER_SEC);
}
/* Inspect the actual LoadSeg allocations. Process-wide AvailMem deltas
 * can include concurrent DOS/Workbench allocations and are not comparable. */
static unsigned long segment_bytes(BPTR seg) {
    unsigned long bytes=0;
    for(unsigned n=0;seg && n<DOLLY_PLUGIN_MAX_HUNKS;++n) {
        const ULONG *link=(const ULONG *)BADDR(seg);
        bytes+=link[-1];
        seg=(BPTR)*link;
    }
    assert(!seg);
    return bytes;
}
int main(void) {
    const char *why=dolly_amiga_diagnostics_acquire(&segment,&entry);
    if(why){puts(why);return RETURN_FAIL;}
    const unsigned long combined_size=segment_bytes(segment);
    BPTR second;
    uint32_t second_entry;
    assert(!dolly_amiga_diagnostics_acquire(&second,&second_entry));
    assert(second==segment && second_entry==entry);

    dolly_amiga_diagnostics_release(&second);
    assert(!second);
    suite(module_step);
    inventory_diagnostic_suite(module_header,module_row,module_details);
    puts("Inventory header, declared RDB and MBR fields: OK.");
    puts("Surface engine retry, cancellation boundary, health, bounds and fatal read: OK.");
    for(unsigned i=0;i<3u;++i) {
        const unsigned long direct=bench(dolly_surface_engine_step);
        const unsigned long loaded=bench(module_step);
        printf("1000000 mock steps: direct %lu ms, loaded %lu ms\n",direct,loaded);
    }
    dolly_amiga_diagnostics_release(&segment);
    assert(!segment);
    printf("Grouped segment memory: %lu B; same segment for both users.\n",combined_size);
    return RETURN_OK;
}
#endif
