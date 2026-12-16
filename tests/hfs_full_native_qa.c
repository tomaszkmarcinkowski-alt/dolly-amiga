/* Local disposable test harness, not a shipping command. */
#include "dolly_hfs_audit.h"
#include "dolly_hfs_standard_writer.h"
#include <stdio.h>
#include <limits.h>
#include <stdlib.h>
#include <proto/dos.h>
#define INPUT "MACDISK:full-source-plus.hfv"
#define OUTPUT "MACDISK:full-result.hfv"

static DollyBlockReadResult read_at(void *ctx,uint64_t offset,void *buf,size_t n) {
    FILE *f=ctx;
    if(offset>LONG_MAX || fseek(f,(long)offset,SEEK_SET))
        return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
    size_t read=fread(buf,1,n,f);
    return (DollyBlockReadResult){read==n?DOLLY_BLOCK_OK:DOLLY_BLOCK_EIO,read};
}
static void close_file(void *ctx){fclose(ctx);}
int main(void) {
    int result=20;
    DollyBlockSource *input=NULL,*view=NULL;
    unsigned char *buf=NULL;
    FILE *out=NULL,*f=fopen(INPUT,"rb");
    long length;
    BPTR existing=Lock(OUTPUT,ACCESS_READ);
    if(existing){UnLock(existing);puts("Refusing to overwrite an existing QA result.");goto done;}
    if(!f || fseek(f,0,SEEK_END) || (length=ftell(f))<3072 ||
       dolly_block_open_backend((uint64_t)length,read_at,close_file,f,&input)!=DOLLY_BLOCK_OK) {
        puts("Cannot open local QA HFS+ source.");goto done;
    }
    f=NULL;
    DollyHfsStandardLayout plan;
    uint32_t blessing;
    puts("Projecting HFS Standard (Macintosh Roman).");
    const char *why=dolly_hfs_open_standard_conversion_macroman(input,0,&plan,&view,&blessing);
    if(why){puts(why);goto done;}
    DollyHfsAudit audit;
    uint64_t bytes=dolly_block_size(view);
    DollyHfsAuditStatus status=dolly_hfs_audit_ownership(view,0,bytes,&audit);
    printf("Projection: %lu sectors, blessing %lu, files %lu, issues 0x%lx, audited %u.\n",
       (unsigned long)(bytes/512u),(unsigned long)blessing,(unsigned long)audit.catalog_files,
       (unsigned long)audit.issues,audit.ownership_scanned);
    if(status!=DOLLY_HFS_AUDIT_OK || audit.issues || !audit.ownership_scanned)goto done;
    buf=malloc(65536u);
    if(!buf || !(out=fopen(OUTPUT,"wb")))goto done;
    for(uint64_t at=0;at<bytes;) {
        size_t n=bytes-at>65536u?65536u:(size_t)(bytes-at);
        if(dolly_block_read(view,at,buf,n).status!=DOLLY_BLOCK_OK || fwrite(buf,1,n,out)!=n)goto done;
        at+=n;
    }
    if(fclose(out)){out=NULL;goto done;}
    out=NULL;
    puts("QA conversion completed.");
    result=0;
done:
    if(out)fclose(out);
    if(f)fclose(f);
    free(buf);
    dolly_block_close(view);
    dolly_block_close(input);
    return result;
}
