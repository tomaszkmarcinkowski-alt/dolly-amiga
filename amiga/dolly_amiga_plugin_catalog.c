#include "dolly_amiga_plugin_catalog.h"
#include "dolly_paths.h"
#include <dos/dosextens.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int plugin_filename(const char *name) {
    size_t length=strlen(name);
    if(length<=7u || strcasecmp(name+length-7u,".plugin"))return 0;
    for(size_t i=0;i<length-7u;++i) {
        char c=name[i];
        if(!((c>='a' && c<='z') || (c>='A' && c<='Z') ||
             (c>='0' && c<='9') || c=='-' || c=='_'))return 0;
    }
    return 1;
}

int dolly_amiga_plugin_scan(DollyPluginDiscovered visit,void *context) {
    char folder[64];
    if(!visit || dolly_path_resource("Plugins",folder,sizeof(folder))!=DOLLY_PATH_OK)return 0;
    struct Process *process=(struct Process *)FindTask(NULL);
    APTR old_window=process->pr_WindowPtr;
    process->pr_WindowPtr=(APTR)-1;
    BPTR lock=Lock(folder,ACCESS_READ);
    int complete=0;
    if(lock) {
        struct FileInfoBlock *info=AllocDosObject(DOS_FIB,NULL);
        if(info && Examine(lock,info) && info->fib_DirEntryType>0) {
            unsigned inspected=0;
            while(inspected<=256u) {
                if(!ExNext(lock,info)) {
                    complete=IoErr()==ERROR_NO_MORE_ENTRIES;
                    break;
                }
                if(++inspected>256u)break;
                const char *name=(const char *)info->fib_FileName;
                if(info->fib_DirEntryType!=ST_FILE || !plugin_filename(name))continue;
                char path[128];
                int length=snprintf(path,sizeof(path),"%s/%s",folder,name);
                if(length<0 || (size_t)length>=sizeof(path))continue;
                unsigned char prefix[DOLLY_PLUGIN_PREFIX_MAX];
                BPTR file=Open(path,MODE_OLDFILE);
                if(!file)continue;
                LONG bytes=Read(file,prefix,sizeof(prefix));
                Close(file);
                DollyPluginDescriptor descriptor;
                if(bytes>=0 && dolly_plugin_decode(prefix,(size_t)bytes,&descriptor) &&
                   !visit(context,path,&descriptor))break;
            }
        }
        if(info)FreeDosObject(DOS_FIB,info);
        UnLock(lock);
    }
    process->pr_WindowPtr=old_window;
    return complete;
}

BPTR dolly_amiga_plugin_open(const char *path,const DollyPluginDescriptor *descriptor) {
    BPTR segment=LoadSeg(path);
    if(!segment)return 0;
    const ULONG *link=(const ULONG *)BADDR(segment);
    size_t overhead=2u*sizeof(*link);
    if(link[-1]>=overhead && dolly_plugin_check_loaded(descriptor,link+1,link[-1]-overhead))
        return segment;
    UnLoadSeg(segment);
    return 0;
}

enum { CATALOG_MAX=16 };
typedef struct CatalogEntry {
    char path[128];
    DollyPluginDescriptor descriptor;
} CatalogEntry;
static CatalogEntry entries[CATALOG_MAX];
static unsigned entry_count;

static int remember_plugin(void *unused,const char *path,const DollyPluginDescriptor *descriptor) {
    (void)unused;
    if(entry_count==CATALOG_MAX)return 0;
    CatalogEntry *entry=&entries[entry_count++];
    snprintf(entry->path,sizeof(entry->path),"%s",path);
    entry->descriptor=*descriptor;
    return 1;
}

void dolly_amiga_plugin_init(void) {
    entry_count=0;
    if(!dolly_amiga_plugin_scan(remember_plugin,NULL))entry_count=0;
}

const char *dolly_amiga_ffs_module_open(uint32_t dos_type,unsigned slot,DollyFfsModule *module) {
    if(slot<DOLLY_PLUGIN_COPY_SLOT || slot>DOLLY_PLUGIN_SHRINK_SLOT)
        return "Invalid OFS/FFS plugin operation.";
    const CatalogEntry *found=NULL;
    for(unsigned i=0;i<entry_count;++i) {
        const CatalogEntry *entry=&entries[i];
        if(!(dolly_plugin_capabilities(&entry->descriptor,dos_type)&(1u<<slot)))continue;
        if(found)return "Multiple plugins offer this OFS/FFS operation.";
        found=entry;
    }
    if(!found)return NULL;
    BPTR segment=dolly_amiga_plugin_open(found->path,&found->descriptor);
    if(!segment)return "Cannot load the installed OFS/FFS plugin.";
    const unsigned char *p=found->descriptor.descriptor+found->descriptor.descriptor_bytes-
                           DOLLY_PLUGIN_TABLE_BYTES+12u+4u*slot;
    uint32_t offset=(uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];
    *module=(DollyFfsModule){segment,offset};
    return NULL;
}

void dolly_amiga_ffs_module_close(DollyFfsModule *module) {
    if(module->segment)UnLoadSeg(module->segment);
    *module=(DollyFfsModule){0};
}

static const DollyFfsPluginHost services={sizeof(DollyFfsPluginHost),
    malloc,calloc,realloc,free,memcpy,memset,qsort,bsearch,
    dolly_block_read,dolly_block_size,dolly_block_open_backend,dolly_block_close,vsnprintf};

const char *dolly_amiga_ffs_module_copy(const DollyFfsModule *module,
    const DollyFfsPluginRequest *request,DollyFfsReport *report) {
    typedef const char *(*Entry)(const DollyFfsPluginHost *,const DollyFfsPluginRequest *,DollyFfsReport *);
    const unsigned char *code=(const unsigned char *)BADDR(module->segment)+sizeof(ULONG);
    Entry entry=(Entry)(uintptr_t)(code+module->offset);
    return entry(&services,request,report);
}

const char *dolly_amiga_ffs_module_resize(const DollyFfsModule *module,
    const DollyFfsPluginRequest *request,uint32_t phase,DollyFfsReport *report,DollyBlockSource **view) {
    typedef const char *(*Entry)(const DollyFfsPluginHost *,const DollyFfsPluginRequest *,uint32_t,
                                DollyFfsReport *,DollyBlockSource **);
    const unsigned char *code=(const unsigned char *)BADDR(module->segment)+sizeof(ULONG);
    Entry entry=(Entry)(uintptr_t)(code+module->offset);
    return entry(&services,request,phase,report,view);
}
