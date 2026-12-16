#include "../src/dolly_sfs_relocation_preview.h"
#include "dolly_dos_args.h"
#include "dolly_rdb.h"
#include <dos/dosextens.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <exec/tasks.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct PreviewFile { BPTR handle; int stopped; } PreviewFile;
static DollyBlockReadResult preview_read(void *ctx,uint64_t offset,void *data,size_t bytes) {
    PreviewFile *file=ctx;
    if(SetSignal(0,0)&SIGBREAKF_CTRL_C)file->stopped=1;
    if(file->stopped || offset>INT32_MAX || bytes>INT32_MAX ||
       Seek(file->handle,(LONG)offset,OFFSET_BEGINNING)<0)
        return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
    const LONG count=Read(file->handle,data,(LONG)bytes);
    return (DollyBlockReadResult){count<0?DOLLY_BLOCK_EIO:(size_t)count==bytes?
        DOLLY_BLOCK_OK:DOLLY_BLOCK_ESHORT,count<0?0u:(size_t)count};
}
static void leave_open(void *ctx){(void)ctx;}

static int finding(void *context,const char *title,const char *text) {
    (void)context;
    return printf("%s: %s\n",title,text)>=0;
}
static uint32_t blocks_arg(const char *p) {
    uint32_t n=0;
    for(;*p;++p) {
        if(*p<'0' || *p>'9' || n>(UINT32_MAX-(unsigned)(*p-'0'))/10u)return 0;
        n=n*10u+(unsigned)(*p-'0');
    }
    return n;
}
int main(int argc,char **argv) {
    static const char usage[]="FROM/A,BLOCKS/A";
    static const DollyDosArg spec[]={{"FROM",DOLLY_ARG_REQUIRED},{"BLOCKS",DOLLY_ARG_REQUIRED}};
    const char *option[2];
    if(dolly_dos_is_help(argc-1,argv+1)) {
        printf("%s  Read-only preview; one offline RDB HDF with a single SFS partition.\n",usage);
        return RETURN_OK;
    }
    const char *why=dolly_dos_parse(argc-1,argv+1,spec,2,option);
    if(why){printf("%s Template: %s\n",why,usage);return RETURN_ERROR;}
    const uint32_t blocks=blocks_arg(option[1]);
    if(blocks<8u) {puts("BLOCKS requires a positive decimal target size of at least eight.");return RETURN_ERROR;}
    const struct Task *task=FindTask(NULL);
    if(!task || (uintptr_t)task->tc_SPUpper<(uintptr_t)task->tc_SPLower ||
       (uintptr_t)task->tc_SPUpper-(uintptr_t)task->tc_SPLower<32768u) {
        puts("Run Stack 32768 before this preview.");
        return RETURN_ERROR;
    }
    PreviewFile reader={0};
    DollyBlockSource *source=NULL;
    DollyRdb *map=NULL;
    BPTR file=0,lock=Lock((STRPTR)option[0],ACCESS_READ);
    struct FileInfoBlock *info=AllocDosObject(DOS_FIB,NULL);
    enum { PREVIEW_IMAGE_MAX=32u*1024u*1024u };
    why="Could not open a regular offline HDF file.";
    if(!lock || !info || !Examine(lock,info) || info->fib_DirEntryType>=0)goto done;
    why="This native preview demo supports regular HDF files up to 32 MiB.";
    if(info->fib_Size<=0 || (uint32_t)info->fib_Size>PREVIEW_IMAGE_MAX)goto done;
    file=OpenFromLock(lock);
    if(!file)goto done;
    lock=0;
    reader.handle=file;
    if(dolly_block_open_backend((uint32_t)info->fib_Size,preview_read,leave_open,&reader,&source)!=DOLLY_BLOCK_OK)goto done;
    why="This preview expects a known RDB containing exactly one partition.";
    map=calloc(1,sizeof(*map));
    if(!map || dolly_rdb_scan(source,0,512,16,map)!=DOLLY_RDB_OK || map->partition_count!=1u)goto done;
    const DollyPartition *p=&map->partitions[0];
    const uint64_t target_bytes=(uint64_t)blocks*512u;
    why="The SFS partition geometry or requested target size is not supported.";
    if(p->block_size_longwords!=128u || p->sectors_per_block!=1u || target_bytes>=p->length_bytes)goto done;
    const DollyPluginRequest request={.operation=DOLLY_PLUGIN_PREVIEW_SLOT,.phase=DOLLY_PLUGIN_PREVIEW,
        .source=source,.start=p->start_bytes,.length=p->length_bytes,.target_length=target_bytes,
        .source_disk_start=p->start_bytes,.target_disk_start=p->start_bytes,
        .source_sector_bytes=512,.target_sector_bytes=512,.block_bytes=512,
        .reserved=p->reserved_blocks,.dos_type=p->dos_type,
        .source_rdb={.preallocated_blocks=p->preallocated_blocks},
        .target_rdb={.preallocated_blocks=p->preallocated_blocks},.finding=finding};
    DollyPluginResult result;
    why=dolly_sfs_relocation_preview_request(&request,&result);
    if(!why && (result.view || result.plan || result.write_ready || result.write_requirements))
        why="Internal preview result attempted to expose a write path.";
done:
    if(why)printf("%s Nothing written.\n",reader.stopped?"SFS preview stopped.":why);
    free(map);
    dolly_block_close(source);
    if(file)Close(file);
    if(lock)UnLock(lock);
    if(info)FreeDosObject(DOS_FIB,info);
    return why?RETURN_ERROR:RETURN_OK;
}
