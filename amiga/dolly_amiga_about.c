#include "dolly_amiga_about.h"
#include "dolly_amiga_plugin_catalog.h"
#include "dolly_amiga_warnings.h"
#include "dolly_version.h"

#include <exec/execbase.h>
#include <exec/memory.h>
#include <proto/exec.h>
#include <stdio.h>
#include <string.h>

static const char *processor_model(void) {
    const UWORD flags=SysBase->AttnFlags;
#ifdef AFF_68060
    if(flags&AFF_68060)return "MC68060";
#endif
    if(flags&AFF_68040)return "MC68040";
    if(flags&AFF_68030)return "MC68030";
    if(flags&AFF_68020)return "MC68020";
    if(flags&AFF_68010)return "MC68010";
    return "MC68000";
}

int dolly_amiga_about(struct Window *parent) {
    DollyWarnings rows={.window_title="Dolly - About",.information_only=1};
    char details[280];
    DollyAmigaPluginInfo info;
    unsigned index=0;
    int success=0;
    const ULONG available=AvailMem(MEMF_ANY),chip=AvailMem(MEMF_CHIP),fast=AvailMem(MEMF_FAST);
    snprintf(details,sizeof(details),"%s\nBuild version: " DOLLY_VERSION_NUMBER
        "\nBuild date: " DOLLY_RELEASE_DATE "\nPlugin ABI: %lu\n"
        "Processor reported by Exec: %s\n"
        "Free memory: %lu KiB total\nChip: %lu KiB. Fast: %lu KiB.",
        DOLLY_WINDOW_TITLE,(unsigned long)DOLLY_PLUGIN_ABI,processor_model(),
        (unsigned long)(available/1024u),(unsigned long)(chip/1024u),(unsigned long)(fast/1024u));
    if(!dolly_warning_add(&rows,"Dolly and system",details,NULL))goto done;
    while(dolly_amiga_plugin_info(index,&info)) {
        const char *name=strrchr(info.path,'/');
        snprintf(details,sizeof(details),"%.127s\nModule revision: %lu\nState: %s",
                 info.path,(unsigned long)info.revision,info.loaded_segments?"Loaded":"Not loaded");
        if(!dolly_warning_add(&rows,name?name+1:info.path,details,NULL))goto done;
        ++index;
    }
    if(!index && !dolly_warning_add(&rows,"Filesystem modules",
            "No compatible filesystem modules were found at startup.",NULL))goto done;
    success=dolly_warnings_review(parent,&rows);
done:
    dolly_warnings_clear(&rows);
    return success;
}
