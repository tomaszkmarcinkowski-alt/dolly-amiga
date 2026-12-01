#include "dolly_amiga_plugin_catalog.h"
#include <proto/dos.h>
#include <stdio.h>
#include <string.h>

typedef struct Probe { unsigned count; int load,failed; } Probe;

static int report_plugin(void *context,const char *path,const DollyPluginDescriptor *descriptor) {
    Probe *probe=context;
    ++probe->count;
    printf("%s: DOS/3 capabilities %02lx\n",path,
           (unsigned long)dolly_plugin_capabilities(descriptor,0x444f5303u));
    if(probe->load) {
        BPTR segment=dolly_amiga_plugin_open(path,descriptor);
        if(segment)UnLoadSeg(segment);
        else probe->failed=1;
        puts(segment?"Loaded descriptor verified.":"Cannot validate loaded module.");
    }
    return 1;
}

int main(int argc,char **argv) {
    Probe probe={.load=argc==2 && !strcmp(argv[1],"LOAD")};
    if(!dolly_amiga_plugin_scan(report_plugin,&probe)) {
        puts("Cannot complete the scan of DOLLY:Plugins.");
        return RETURN_FAIL;
    }
    printf("%u compatible plugin descriptors.\n",probe.count);
    return probe.failed || (probe.load && !probe.count)?RETURN_FAIL:RETURN_OK;
}
