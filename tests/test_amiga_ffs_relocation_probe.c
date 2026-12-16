#include "dolly_amiga_plugin_catalog.h"
#include <stdio.h>
#include <string.h>
static DollyBlockReadResult input_read(void *ctx,uint64_t off,void *buf,size_t n) {
    FILE *f=ctx;
    if(off>0x7ffffffful || fseek(f,(long)off,SEEK_SET))
        return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
    size_t read=fread(buf,1,n,f);
    return (DollyBlockReadResult){read==n?DOLLY_BLOCK_OK:DOLLY_BLOCK_ESHORT,read};
}
static void input_close(void *ctx){fclose(ctx);}
static DollyBlockSource *input_open(const char *name) {
    FILE *f=fopen(name,"rb");
    long length;
    DollyBlockSource *s=NULL;
    if(!f)return NULL;
    if(fseek(f,0,SEEK_END) || (length=ftell(f))<=0 ||
       dolly_block_open_backend((uint64_t)length,input_read,input_close,f,&s)!=DOLLY_BLOCK_OK)
        fclose(f);
    return s;
}
static int check_one(const char *source_name,const char *target_name,uint32_t dos) {
    DollyBlockSource *source=input_open(source_name),*expected=input_open(target_name),*view=NULL;
    DollyAmigaPlugin module={0};
    DollyPluginResult calculated={0};
    const char *why="Could not open disposable QA fixtures.";
    uint32_t b=0;
    unsigned char a[4096],e[4096];
    if(!source || !expected)goto done;
    why=dolly_amiga_plugin_select(dos,DOLLY_PLUGIN_SHRINK_SLOT,&module);
    if(why || !module.segment) {
        if(!why)why="No FFS plugin found.";
        goto done;
    }
    DollyPluginRequest q={0};
    q.source=source;q.length=dolly_block_size(source);q.target_length=dolly_block_size(expected);
    q.block_bytes=512;q.reserved=2;q.dos_type=dos;
    q.source_sector_bytes=512;q.target_sector_bytes=512;
    q.phase=DOLLY_PLUGIN_PLAN;
    why=dolly_amiga_plugin_call(&module,&q,&calculated);
    module.plan=calculated.plan;
    if(why || !module.plan || calculated.write_ready || calculated.write_requirements) {
        why="An old host was incorrectly offered OFS/FFS relocation.";goto done;
    }
    dolly_amiga_plugin_close(&module);
    why=dolly_amiga_plugin_select(dos,DOLLY_PLUGIN_SHRINK_SLOT,&module);
    if(why || !module.segment) {
        if(!why)why="No FFS plugin found after reopening.";
        goto done;
    }
    q.recovery_choice=DOLLY_PLUGIN_RELOCATION_TARGET_LOCKS;
    why=dolly_amiga_plugin_call(&module,&q,&calculated);
    module.plan=calculated.plan;
    if(why)goto done;
    if(!module.plan || !calculated.write_ready ||
       calculated.write_requirements!=(DOLLY_PLUGIN_REQUIRE_READBACK | DOLLY_PLUGIN_REQUIRE_SOURCE_PRECHECK)) {
        why="The anticipated relocation or safeguards were not recognized.";goto done;
    }
    q.phase=DOLLY_PLUGIN_STAGE;
    q.recovery_choice=0;
    why=dolly_amiga_plugin_call(&module,&q,&calculated);
    if(!why || calculated.view) {
        view=calculated.view;why="OFS/FFS staged after loss of host grant.";goto done;
    }
    q.recovery_choice=DOLLY_PLUGIN_RELOCATION_TARGET_LOCKS;
    why=dolly_amiga_plugin_call(&module,&q,&calculated);
    view=calculated.view;
    if(why)goto done;
    if(!view || dolly_block_size(view)!=q.target_length) {
        why="Projected view absent or wrong size.";goto done;
    }
    for(uint64_t at=0;at<q.target_length;) {
        size_t n=q.target_length-at<sizeof(a)?(size_t)(q.target_length-at):sizeof(a);
        if(dolly_block_read(view,at,a,n).status!=DOLLY_BLOCK_OK ||
           dolly_block_read(expected,at,e,n).status!=DOLLY_BLOCK_OK || memcmp(a,e,n)) {
            why="Native projection differs from independently checked host clone.";goto done;
        }
        at+=n;b+=(uint32_t)n;
    }
    q.phase=DOLLY_PLUGIN_VERIFY;
    q.source=expected;q.length=q.target_length;
    why=dolly_amiga_plugin_call(&module,&q,NULL);
done:
    dolly_block_close(view);
    dolly_amiga_plugin_close(&module);
    dolly_block_close(source);dolly_block_close(expected);
    printf("DOS/%lu: %s (%lu bytes compared)\n",(unsigned long)(dos&7u),why?why:"PASS",(unsigned long)b);
    return !why;
}
int main(void) {
    int ok=1;
    puts("Dolly Alpha 13 native OFS/FFS relocation probe (read only)");
    dolly_amiga_plugin_init();
    ok&=check_one("QA:DOS3-source.hdf","QA:DOS3-clone.hdf",0x444f5303u);
    ok&=check_one("QA:DOS5-source.adf","QA:DOS5-clone.hdf",0x444f5305u);
    ok&=check_one("QA:DOS7-source.adf","QA:DOS7-clone.hdf",0x444f5307u);
    dolly_amiga_plugin_dispose();
    puts(ok?"DOLLY-NATIVE-RELOCATION-PASS":"DOLLY-NATIVE-RELOCATION-FAIL");
    return ok?0:20;
}
