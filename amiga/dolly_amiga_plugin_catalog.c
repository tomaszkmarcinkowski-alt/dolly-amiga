#include "dolly_amiga_plugin_catalog.h"
#include "dolly_paths.h"
#include <dos/dosextens.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <stdio.h>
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
