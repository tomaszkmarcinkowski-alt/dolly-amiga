#include "dolly_amiga_plugin_catalog.h"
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

static int scan_folder(const char *folder,DollyPluginDiscovered visit,void *context,
                       unsigned *found) {
    BPTR lock=Lock((STRPTR)folder,ACCESS_READ);
    int complete=0;
    if(!lock) {
        const LONG error=IoErr();
        return error==ERROR_OBJECT_NOT_FOUND || error==ERROR_DIR_NOT_FOUND ||
               error==ERROR_DEVICE_NOT_MOUNTED;
    }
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
                if(bytes>=0 && dolly_plugin_decode(prefix,(size_t)bytes,&descriptor)) {
                    ++*found;
                    if(!visit(context,path,&descriptor))break;
                }
            }
        }
        if(info)FreeDosObject(DOS_FIB,info);
        UnLock(lock);
    }
    return complete;
}

int dolly_amiga_plugin_scan(DollyPluginDiscovered visit,void *context) {
    if(!visit)return 0;
    struct Process *process=(struct Process *)FindTask(NULL);
    APTR old_window=process->pr_WindowPtr;
    process->pr_WindowPtr=(APTR)-1;
    unsigned found=0;
    int complete=scan_folder("PROGDIR:Plugins",visit,context,&found);
    /* Pick one catalogue. Do not mix files from different installations,
     * or replace a partial local catalogue with a different release. */
    if(!found) {
        const int fallback=scan_folder("DOLLY:Plugins",visit,context,&found);
        complete=fallback && (found || complete);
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
    unsigned loaded_segments;
} CatalogEntry;
static CatalogEntry entries[CATALOG_MAX];
static unsigned entry_count;

static int remember_plugin(void *unused,const char *path,const DollyPluginDescriptor *descriptor) {
    (void)unused;
    if(entry_count==CATALOG_MAX)return 0;
    CatalogEntry *entry=&entries[entry_count++];
    snprintf(entry->path,sizeof(entry->path),"%s",path);
    entry->descriptor=*descriptor;
    entry->loaded_segments=0;
    return 1;
}

void dolly_amiga_plugin_init(void) {
    entry_count=0;
    if(!dolly_amiga_plugin_scan(remember_plugin,NULL))entry_count=0;
}

int dolly_amiga_plugin_info(unsigned index,DollyAmigaPluginInfo *info) {
    if(index>=entry_count)return 0;
    const CatalogEntry *entry=&entries[index];
    *info=(DollyAmigaPluginInfo){entry->path,dolly_plugin_revision(&entry->descriptor),entry->loaded_segments};
    return 1;
}

static int offers(const CatalogEntry *entry,uint32_t dos_type,unsigned slot) {
    return (dolly_plugin_capabilities(&entry->descriptor,dos_type)&(1u<<slot))!=0;
}

uint32_t dolly_amiga_plugin_capabilities(uint32_t dos_type) {
    uint32_t capabilities=0;
    for(unsigned i=0;i<entry_count;++i)
        capabilities|=dolly_plugin_capabilities(&entries[i].descriptor,dos_type);
    return capabilities;
}

int dolly_amiga_plugin_supports(uint32_t dos_type,unsigned slot) {
    return slot<=DOLLY_PLUGIN_SHRINK_SLOT &&
           (dolly_amiga_plugin_capabilities(dos_type)&(1u<<slot))!=0;
}

const char *dolly_amiga_plugin_missing(uint32_t type) {
    if(!dolly_amiga_plugin_supports(type,DOLLY_PLUGIN_COPY_SLOT)) {
        if((type&UINT32_C(0xfffffff8))==UINT32_C(0x444f5300))
            return "Install a compatible ffs.plugin in Plugins next to Dolly.";
        if(type==UINT32_C(0x50465303))
            return "Install a compatible pfs.plugin in Plugins next to Dolly.";
        if(type==UINT32_C(0x53465300) || type==UINT32_C(0x53465302))
            return "Install a compatible sfs.plugin in Plugins next to Dolly.";
    }
    return "No filesystem plugin offers this operation for the source DosType.";
}

const char *dolly_amiga_plugin_select(uint32_t dos_type,unsigned slot,DollyAmigaPlugin *module) {
    if(slot>DOLLY_PLUGIN_SHRINK_SLOT)
        return "Invalid filesystem plugin operation.";
    CatalogEntry *found=NULL;
    for(unsigned i=0;i<entry_count;++i) {
        CatalogEntry *entry=&entries[i];
        if(!offers(entry,dos_type,slot))continue;
        if(found)return "Multiple plugins offer this filesystem operation.";
        found=entry;
    }
    if(!found)return NULL;
    BPTR segment=dolly_amiga_plugin_open(found->path,&found->descriptor);
    if(!segment)return "Cannot load the installed filesystem plugin.";
    const unsigned char *p=found->descriptor.descriptor+found->descriptor.descriptor_bytes-
                           DOLLY_PLUGIN_TABLE_BYTES+12u+4u*slot;
    uint32_t offset=(uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];
    ++found->loaded_segments;
    *module=(DollyAmigaPlugin){.segment=segment,.offset=offset,.slot=slot,
                              .catalog_index=(unsigned)(found-entries)};
    return NULL;
}

static const DollyPluginHost services={sizeof(DollyPluginHost),
    malloc,calloc,realloc,free,memcpy,memset,qsort,bsearch,
    dolly_block_read,dolly_block_size,dolly_block_open_backend,dolly_block_close,vsnprintf};

const char *dolly_amiga_plugin_call(const DollyAmigaPlugin *module,const DollyPluginRequest *request,
    DollyPluginResult *result) {
    const unsigned char *code=(const unsigned char *)BADDR(module->segment)+sizeof(ULONG);
    DollyPluginEntry entry=(DollyPluginEntry)(uintptr_t)(code+module->offset);
    DollyPluginRequest call=*request;
    call.operation=module->slot;
    call.plan=module->plan;
    if(result)*result=(DollyPluginResult){0};
    return entry(&services,&call,result);
}

void dolly_amiga_plugin_close(DollyAmigaPlugin *module) {
    if(module->segment) {
        if(module->plan) {
            const DollyPluginRequest release={.phase=DOLLY_PLUGIN_RELEASE};
            (void)dolly_amiga_plugin_call(module,&release,NULL);
        }
        UnLoadSeg(module->segment);
        if(module->catalog_index<entry_count && entries[module->catalog_index].loaded_segments)
            --entries[module->catalog_index].loaded_segments;
    }
    *module=(DollyAmigaPlugin){0};
}
