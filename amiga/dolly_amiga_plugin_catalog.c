#include "dolly_amiga_locale.h"
#include "dolly_amiga_plugin_catalog.h"
#include "dolly_amiga_operation_plugin.h"
#include <dos/dosextens.h>
#include <exec/memory.h>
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

typedef enum PluginLoadResult {
    PLUGIN_LOAD_OK, PLUGIN_LOAD_FAILED, PLUGIN_LOAD_NO_MEMORY, PLUGIN_LOAD_MISMATCH
} PluginLoadResult;

static BPTR open_checked_plugin(const char *path,const DollyPluginDescriptor *descriptor,
                                PluginLoadResult *result) {
    SetIoErr(0);
    BPTR segment=LoadSeg(path);
    if(!segment) {
        const LONG why=IoErr();
        *result=why==ERROR_NO_FREE_STORE ? PLUGIN_LOAD_NO_MEMORY : PLUGIN_LOAD_FAILED;
        return 0;
    }
    const ULONG *link=(const ULONG *)BADDR(segment);
    size_t overhead=2u*sizeof(*link);
    if(link[-1]>=overhead && dolly_plugin_check_loaded(descriptor,link+1,link[-1]-overhead)) {
        *result=PLUGIN_LOAD_OK;
        return segment;
    }
    UnLoadSeg(segment);
    *result=PLUGIN_LOAD_MISMATCH;
    return 0;
}

BPTR dolly_amiga_plugin_open(const char *path,const DollyPluginDescriptor *descriptor) {
    PluginLoadResult result;
    return open_checked_plugin(path,descriptor,&result);
}

enum { CATALOG_MAX=16 };
typedef struct CatalogEntry {
    DollyPluginDescriptor descriptor;
    unsigned loaded_segments;
    char path[];
} CatalogEntry;
static CatalogEntry *entries[CATALOG_MAX];
static unsigned entry_count;
static unsigned char catalog_allocation_failed;

static int remember_plugin(void *unused,const char *path,const DollyPluginDescriptor *descriptor) {
    (void)unused;
    if(entry_count==CATALOG_MAX)return 0;
    const size_t path_bytes=strlen(path)+1u;
    CatalogEntry *entry=AllocVec(sizeof(*entry)+path_bytes,MEMF_PUBLIC);
    if(!entry) {
        catalog_allocation_failed=1;
        return 0;
    }
    entry->descriptor=*descriptor;
    entry->loaded_segments=0;
    memcpy(entry->path,path,path_bytes);
    entries[entry_count++]=entry;
    return 1;
}

void dolly_amiga_plugin_dispose(void) {
    while(entry_count) {
        const unsigned slot=--entry_count;
        FreeVec(entries[slot]);
        entries[slot]=NULL;
    }
}

void dolly_amiga_plugin_init(void) {
    dolly_amiga_plugin_dispose();
    catalog_allocation_failed=0;
    if(!dolly_amiga_plugin_scan(remember_plugin,NULL))dolly_amiga_plugin_dispose();
}

int dolly_amiga_plugin_info(unsigned index,DollyAmigaPluginInfo *info) {
    if(index>=entry_count)return 0;
    const CatalogEntry *entry=entries[index];
    *info=(DollyAmigaPluginInfo){entry->path,dolly_plugin_revision(&entry->descriptor),entry->loaded_segments};
    return 1;
}

static int offers(const CatalogEntry *entry,uint32_t dos_type,unsigned slot) {
    return (dolly_plugin_capabilities(&entry->descriptor,dos_type)&(1u<<slot))!=0;
}

uint32_t dolly_amiga_plugin_capabilities(uint32_t dos_type) {
    uint32_t capabilities=0;
    for(unsigned i=0;i<entry_count;++i)
        capabilities|=dolly_plugin_capabilities(&entries[i]->descriptor,dos_type);
    return capabilities;
}

int dolly_amiga_plugin_supports(uint32_t dos_type,unsigned slot) {
    return slot<=DOLLY_PLUGIN_SHRINK_SLOT &&
           (dolly_amiga_plugin_capabilities(dos_type)&(1u<<slot))!=0;
}

const char *dolly_amiga_plugin_missing(uint32_t type) {
    if(catalog_allocation_failed)return "Not enough memory for the filesystem plugin catalogue.";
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

static const char *filesystem_load_error(const char *path,PluginLoadResult result) {
    static char message[320];
    const char *name=strrchr(path,'/');
    name=name?name+1:path;
    struct Process *process=(struct Process *)FindTask(NULL);
    APTR old_window=process->pr_WindowPtr;
    process->pr_WindowPtr=(APTR)-1;
    BPTR file=Open((STRPTR)path,MODE_OLDFILE);
    const LONG error=file?0:IoErr();
    DollyPluginVersion version={0};
    if(file) {
        unsigned char prefix[DOLLY_PLUGIN_PREFIX_MAX];
        const LONG bytes=Read(file,prefix,sizeof(prefix));
        Close(file);
        if(bytes>0)version=dolly_operation_plugin_version(prefix,(size_t)bytes,0);
    }
    process->pr_WindowPtr=old_window;
    const char *why=result==PLUGIN_LOAD_NO_MEMORY?"Not enough memory to load the plugin.":
        result==PLUGIN_LOAD_MISMATCH?"The loaded plugin did not match its catalog entry.":
        "Could not load the filesystem plugin.";
    if(version.filesystem_abi)
        snprintf(message,sizeof(message),"%s\n%s: filesystem ABI %lu (rev %lu).\n%s: filesystem ABI %u.\n%s",
                 name,DOLLY_TEXT(DIAG_PLUGIN_FOUND),(unsigned long)version.filesystem_abi,
                 (unsigned long)version.filesystem_revision,DOLLY_TEXT(DIAG_PLUGIN_REQUIRED),
                 (unsigned)DOLLY_PLUGIN_ABI,why);
    else
        snprintf(message,sizeof(message),"%s\n%s: %s.\n%s: filesystem ABI %u.\n%s",
                 name,DOLLY_TEXT(DIAG_PLUGIN_FOUND),error==ERROR_OBJECT_NOT_FOUND || error==ERROR_DIR_NOT_FOUND ||
                      error==ERROR_DEVICE_NOT_MOUNTED?DOLLY_TEXT(DIAG_PLUGIN_ABSENT):DOLLY_TEXT(DIAG_PLUGIN_UNREADABLE),
                 DOLLY_TEXT(DIAG_PLUGIN_REQUIRED),
                 (unsigned)DOLLY_PLUGIN_ABI,why);
    return message;
}

const char *dolly_amiga_plugin_select(uint32_t dos_type,unsigned slot,DollyAmigaPlugin *module) {
    if(slot>DOLLY_PLUGIN_SHRINK_SLOT)
        return "Invalid filesystem plugin operation.";
    unsigned found_index=0;
    CatalogEntry *found=NULL;
    if(catalog_allocation_failed)return "Not enough memory for the filesystem plugin catalogue.";
    for(unsigned i=0;i<entry_count;++i) {
        CatalogEntry *entry=entries[i];
        if(!offers(entry,dos_type,slot))continue;
        if(found)return "Multiple plugins offer this filesystem operation.";
        found=entry;
        found_index=i;
    }
    if(!found)return NULL;
    PluginLoadResult result;
    BPTR segment=open_checked_plugin(found->path,&found->descriptor,&result);
    if(!segment)return filesystem_load_error(found->path,result);
    const unsigned char *p=found->descriptor.descriptor+found->descriptor.descriptor_bytes-
                           DOLLY_PLUGIN_TABLE_BYTES+12u+4u*slot;
    uint32_t offset=(uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];
    ++found->loaded_segments;
    *module=(DollyAmigaPlugin){.segment=segment,.offset=offset,.slot=slot,
                              .catalog_index=found_index};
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
        if(module->catalog_index<entry_count && entries[module->catalog_index]->loaded_segments)
            --entries[module->catalog_index]->loaded_segments;
    }
    *module=(DollyAmigaPlugin){0};
}

static void (*operation_notice)(const char *);

void dolly_amiga_operation_notifier(void (*notify)(const char *)) {
    operation_notice=notify;
}

uint32_t dolly_amiga_vet_plugin_id(uint32_t type) {
    if((type>>8)==UINT32_C(0x444f53) && (type&255u)<8u)return DOLLY_OPERATION_OFS_FFS_VET;
    if(type==UINT32_C(0x53465300) || type==UINT32_C(0x53465302))return DOLLY_OPERATION_SFS_VET;
    if(type==UINT32_C(0x50465303))return DOLLY_OPERATION_PFS_VET;
    return 0;
}

static const struct OperationModule {
    uint32_t id;
    const char *paths[2];
    const char *missing,*unreadable,*invalid;
} modules[]={
    {DOLLY_OPERATION_UNDELETE,{"PROGDIR:Plugins/ffs.plugin","DOLLY:Plugins/ffs.plugin"},
     "Undelete requires a compatible ffs.plugin in Plugins next to Dolly.",
     "Cannot read the installed OFS/FFS plugin.",
     "The installed ffs.plugin does not support this version of Undelete."},
    {DOLLY_OPERATION_HFS,{"PROGDIR:Plugins/hfs.plugin","DOLLY:Plugins/hfs.plugin"},
     "Classic Macintosh filesystem operations require hfs.plugin.",
     "Cannot read the installed HFS plugin.",
     "The installed HFS plugin is invalid or incompatible."},
    {DOLLY_OPERATION_DIAGNOSTICS,{"PROGDIR:Plugins/diagnostics.plugin","DOLLY:Plugins/diagnostics.plugin"},
     "Surface Scan and Information require diagnostics.plugin.",
     "Cannot read the installed Diagnostics plugin.",
     "The installed Diagnostics plugin is invalid or incompatible."},
    {DOLLY_OPERATION_RDB_RECOVERY,{"PROGDIR:Plugins/rdb_recovery.plugin","DOLLY:Plugins/rdb_recovery.plugin"},
     "RDB Recovery requires rdb_recovery.plugin.",
     "Cannot read the installed RDB Recovery plugin.",
     "The installed RDB Recovery plugin is invalid or incompatible."},
    {DOLLY_OPERATION_SFS_VET,{"PROGDIR:Plugins/sfs.plugin","DOLLY:Plugins/sfs.plugin"},
     "SFS checks require a compatible sfs.plugin.",
     "Cannot read the installed SFS audit plugin.",
     "The installed sfs.plugin lacks a compatible Disk Vet audit."},
    {DOLLY_OPERATION_PFS_VET,{"PROGDIR:Plugins/pfs.plugin","DOLLY:Plugins/pfs.plugin"},
     "PFS checks require a compatible pfs.plugin.",
     "Cannot read the installed PFS audit plugin.",
     "The installed pfs.plugin lacks a compatible Disk Vet audit."},
    {DOLLY_OPERATION_OFS_FFS_VET,{"PROGDIR:Plugins/ffs.plugin","DOLLY:Plugins/ffs.plugin"},
     "OFS/FFS checks and Undelete require ffs.plugin in Plugins next to Dolly.",
     "Cannot read the installed OFS/FFS audit plugin.",
     "The installed OFS/FFS audit plugin is invalid or incompatible."}
};
static const struct OperationModule *operation_module(uint32_t id) {
    for(unsigned i=0;i<sizeof(modules)/sizeof(*modules);++i)
        if(id==modules[i].id)return &modules[i];
    return NULL;
}

const char *dolly_amiga_operation_filename(uint32_t id) {
    const struct OperationModule *module=operation_module(id);
    return module?module->paths[0]+sizeof("PROGDIR:Plugins/")-1u:"";
}

static uint32_t minimum_operation_revision(uint32_t id) {
    if(id==DOLLY_OPERATION_UNDELETE)return DOLLY_UNDELETE_REVISION;
    if(id==DOLLY_OPERATION_HFS)return DOLLY_HFS_OPERATION_REVISION;
    if(id==DOLLY_OPERATION_SFS_VET)return DOLLY_SFS_VET_REVISION;
    if(id==DOLLY_OPERATION_OFS_FFS_VET)return DOLLY_OFS_FFS_VET_REVISION;
    return 0;
}

static void notify_operation(const struct OperationModule *module,const char *error,
                             DollyPluginVersion version,int present) {
    char body[384],found[128];
    const uint32_t id=module->id;
    const int filesystem=id!=DOLLY_OPERATION_DIAGNOSTICS && id!=DOLLY_OPERATION_RDB_RECOVERY && id!=DOLLY_OPERATION_HFS;
    if(!present)snprintf(found,sizeof(found),"%s",DOLLY_TEXT(DIAG_PLUGIN_ABSENT));
    else if(version.operation_abi && filesystem && version.filesystem_abi)
        snprintf(found,sizeof(found),"filesystem ABI %lu (rev %lu), operation ABI %lu (rev %lu)",
            (unsigned long)version.filesystem_abi,(unsigned long)version.filesystem_revision,
            (unsigned long)version.operation_abi,(unsigned long)version.operation_revision);
    else if(version.operation_abi)
        snprintf(found,sizeof(found),"operation ABI %lu (rev %lu)",
            (unsigned long)version.operation_abi,(unsigned long)version.operation_revision);
    else if(version.filesystem_abi)
        snprintf(found,sizeof(found),"filesystem ABI %lu (rev %lu), required operation not advertised",
            (unsigned long)version.filesystem_abi,(unsigned long)version.filesystem_revision);
    else snprintf(found,sizeof(found),"%s",DOLLY_TEXT(DIAG_PLUGIN_UNREADABLE));
    const uint32_t minimum=minimum_operation_revision(id);
    if(minimum && filesystem)
        snprintf(body,sizeof(body),"%s\n%s: %s\n%s: filesystem ABI %u, operation ABI %u (rev %u or newer).\n%s",
                 dolly_amiga_operation_filename(id),DOLLY_TEXT(DIAG_PLUGIN_FOUND),found,
                 DOLLY_TEXT(DIAG_PLUGIN_REQUIRED),(unsigned)DOLLY_PLUGIN_ABI,
                 (unsigned)DOLLY_OPERATION_ABI,(unsigned)minimum,error);
    else if(minimum)
        snprintf(body,sizeof(body),"%s\n%s: %s\n%s: operation ABI %u (rev %u or newer).\n%s",
                 dolly_amiga_operation_filename(id),DOLLY_TEXT(DIAG_PLUGIN_FOUND),found,
                 DOLLY_TEXT(DIAG_PLUGIN_REQUIRED),(unsigned)DOLLY_OPERATION_ABI,
                 (unsigned)minimum,error);
    else if(filesystem)
        snprintf(body,sizeof(body),"%s\n%s: %s\n%s: filesystem ABI %u, operation ABI %u.\n%s",
                 dolly_amiga_operation_filename(id),DOLLY_TEXT(DIAG_PLUGIN_FOUND),found,
                 DOLLY_TEXT(DIAG_PLUGIN_REQUIRED),(unsigned)DOLLY_PLUGIN_ABI,(unsigned)DOLLY_OPERATION_ABI,error);
    else
        snprintf(body,sizeof(body),"%s\n%s: %s\n%s: operation ABI %u.\n%s",
                 dolly_amiga_operation_filename(id),DOLLY_TEXT(DIAG_PLUGIN_FOUND),found,
                 DOLLY_TEXT(DIAG_PLUGIN_REQUIRED),(unsigned)DOLLY_OPERATION_ABI,error);
    operation_notice(body);
}

static const char *resolve_operation(uint32_t id,BPTR *segment,uint32_t *offset,int notify) {
    if(segment)*segment=0;
    if(offset)*offset=0;
    const struct OperationModule *module=operation_module(id);
    if(!module)return "Unknown operation plugin.";
    int present=0;
    DollyPluginVersion version={0};
    static const char no_memory[]="Not enough memory to load the operation plugin.";
    static const char load_failed[]="Could not load the installed operation plugin.";
    const char *error=module->missing;
    struct Process *process=(struct Process *)FindTask(NULL);
    APTR old_window=process->pr_WindowPtr;
    process->pr_WindowPtr=(APTR)-1;
    for(unsigned i=0;i<sizeof(module->paths)/sizeof(module->paths[0]);++i) {
        BPTR file=Open((STRPTR)module->paths[i],MODE_OLDFILE);
        if(!file) {
            const LONG why=IoErr();
            if(why==ERROR_OBJECT_NOT_FOUND || why==ERROR_DIR_NOT_FOUND ||
               why==ERROR_DEVICE_NOT_MOUNTED)continue;
            present=1;
            error=why==ERROR_NO_FREE_STORE ? no_memory : module->unreadable;
            break;
        }
        present=1;
        unsigned char prefix[DOLLY_PLUGIN_PREFIX_MAX];
        const LONG bytes=Read(file,prefix,sizeof(prefix));
        const LONG read_error=bytes<0 ? IoErr() : 0;
        Close(file);
        if(bytes<0) {
            error=read_error==ERROR_NO_FREE_STORE ? no_memory : module->unreadable;
            break;
        }
        DollyPluginDescriptor desc;
        const uint32_t minimum=minimum_operation_revision(id);
        if((notify && operation_notice) || minimum)
            version=dolly_operation_plugin_version(prefix,(size_t)bytes,id);
        error=module->invalid;
        if(!dolly_operation_plugin_decode(prefix,(size_t)bytes,id,&desc) ||
           version.operation_revision<minimum)break;
        if(segment) {
            PluginLoadResult result;
            *segment=open_checked_plugin(module->paths[i],&desc,&result);
            if(!*segment) {
                if(result==PLUGIN_LOAD_NO_MEMORY)error=no_memory;
                else if(result==PLUGIN_LOAD_FAILED)error=load_failed;
                break;
            }
            *offset=dolly_operation_plugin_offset(&desc);
        }
        error=NULL;
        break;
    }
    process->pr_WindowPtr=old_window;
    if(error && notify && operation_notice)notify_operation(module,error,version,present);
    return error;
}

const char *dolly_amiga_operation_status(uint32_t id) { return resolve_operation(id,NULL,NULL,0); }

const char *dolly_amiga_operation_open(uint32_t id,BPTR *segment,uint32_t *offset) {
    return resolve_operation(id,segment,offset,1);
}

void dolly_amiga_operation_warn(uint32_t id) { (void)resolve_operation(id,NULL,NULL,1); }

static BPTR active_undelete_segment;
static uint32_t active_ffs_audit;

int dolly_amiga_undelete_audit(void *state) {
    if(!active_undelete_segment)return -1;
    return dolly_amiga_operation_call(active_undelete_segment,active_ffs_audit,
                                     DOLLY_VET_OP_OFS_FFS,state,NULL);
}

static uint32_t plugin_word(const unsigned char *p) {
    return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];
}

int dolly_amiga_operation_call(BPTR segment,uint32_t offset,uint32_t action,const void *args,
                              const DollyUndeleteAuditServices *audit) {
    if(!segment)return 0;
    const unsigned char *code=(const unsigned char *)BADDR(segment)+sizeof(ULONG);
    DollyOperationEntry entry=(DollyOperationEntry)(uintptr_t)(code+offset);
    const DollyOperationHost operation_services={sizeof(DollyOperationHost),&services,audit};
    if(!audit)return entry(&operation_services,action,args);
    /* Only Undelete accepts audit callbacks. Borrow the FFS image while
     * those callbacks run; opening it again would double its RAM cost.
     * resolve_operation checked both extensions against the loaded image. */
    if(active_undelete_segment || memcmp(code,"DOLP",4))return 0;
    const unsigned char *first=code+plugin_word(code+4)+DOLLY_PLUGIN_TABLE_BYTES;
    if(plugin_word(first+12)!=DOLLY_OPERATION_OFS_FFS_VET ||
       plugin_word(first+DOLLY_OPERATION_MANIFEST_BYTES+12)!=DOLLY_OPERATION_UNDELETE ||
       plugin_word(first+DOLLY_OPERATION_MANIFEST_BYTES+20)!=offset)return 0;
    active_undelete_segment=segment;
    active_ffs_audit=plugin_word(first+20);
    const int ok=entry(&operation_services,action,args);
    active_undelete_segment=0;
    active_ffs_audit=0;
    return ok;
}


/* One verified segment can serve both views. All calls are synchronous on
 * Dolly's GUI task; the last client releases the segment. */
static BPTR diagnostics_segment;
static uint32_t diagnostics_entry;
static unsigned diagnostics_users;

const char *dolly_amiga_diagnostics_acquire(BPTR *segment,uint32_t *offset) {
    *segment=0;*offset=0;
    if(!diagnostics_users) {
        const char *why=dolly_amiga_operation_open(DOLLY_OPERATION_DIAGNOSTICS,
                                                   &diagnostics_segment,&diagnostics_entry);
        if(why)return why;
    }
    ++diagnostics_users;
    *segment=diagnostics_segment;*offset=diagnostics_entry;
    return NULL;
}

void dolly_amiga_diagnostics_release(BPTR *segment) {
    if(*segment && *segment==diagnostics_segment && diagnostics_users && !--diagnostics_users) {
        UnLoadSeg(diagnostics_segment);
        diagnostics_segment=0;
        diagnostics_entry=0;
    }
    *segment=0;
}
