#include "dolly_amiga_locale.h"
#include "dolly_amiga_transfer_guard.h"
#include "dolly_amiga_requester.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dolly_amiga_io_settings.h"
#include "dolly_endpoint.h"
#include <strings.h>

int dolly_amiga_warn_same_unit(DollyWarnings *warnings) {
    static const char details[]="Source and destination are on the same device unit.\n"
                                "Copying between them may be slower.";
    if(dolly_amiga_suppress_same_unit_warning())return 1;
    for(unsigned i=0;i<warnings->count;++i)
        if(!strcmp(warnings->items[i]->text,details))return 1;
    return dolly_warning_add(warnings,DOLLY_TEXT(XFER_SAME_UNIT),details,"OK")!=NULL;
}

const char *dolly_amiga_guard_file_transfer(DollyWarnings *warnings,BPTR file_lock,
                         const DollyPhysicalEntry *raw_device,
                         uint64_t raw_start,uint64_t raw_length) {
    DollyPhysicalEntry file_device;
    uint64_t first,length;
    DollyUnitRelation relation;
    int kind=dolly_physical_from_lock(file_lock,&file_device,&first,&length);
    if(kind==2)return NULL;
    if(kind!=1)
        return dolly_warning_add(warnings,DOLLY_TEXT(XFER_UNKNOWN_VOLUME),
            "Dolly could not identify the image volume's device.\n"
            "Continuing could overwrite data on the source volume. Proceed at your own risk.",
            "Proceed")?NULL:"Cannot collect image-volume warning.";
    if(raw_device->unit!=file_device.unit ||
       strcasecmp(raw_device->driver,file_device.driver)!=0)return NULL;
    relation=dolly_unit_relation(raw_start,raw_length,first,length);
    if(relation==DOLLY_UNIT_RANGE_OVERLAP)
        return "The image volume overlaps the selected raw range.";
    if(relation!=DOLLY_UNIT_RANGE_DISJOINT)
        return "Dolly cannot verify that the ranges on this unit are separate.";
    return dolly_amiga_warn_same_unit(warnings)?NULL:"Cannot collect same-unit warning.";
}

struct DollyReadGuard {
    DollyPhysicalEntry device;
    uint64_t start,length;
    DollyMountList pending,live;
    struct Window *parent;
};

static const DollyMountedVolume *read_mount_match(const DollyMountList *list,
                                                    const DollyMountedVolume *mount) {
    unsigned i;
    for(i=0;i<list->count;++i) {
        const DollyMountedVolume *candidate=&list->entries[i];
        if(candidate->entry==mount->entry && candidate->handler==mount->handler &&
           !strcasecmp(candidate->device,mount->device) &&
           candidate->start==mount->start && candidate->length==mount->length &&
           candidate->block_bytes==mount->block_bytes && candidate->dos_type==mount->dos_type)
            return candidate;
    }
    return NULL;
}

int dolly_amiga_guard_read(DollyReadGuard **guard,struct Window *parent,
                           const DollyPhysicalEntry *device,uint64_t start,uint64_t length,
                           BPTR required_file_lock) {
    DollyReadGuard *g;
    unsigned i;
    char why[150]="Cannot verify mounted source filesystems.";
    if(*guard || !length || start>UINT64_MAX-length)return 0;
    g=calloc(1,sizeof(*g));
    if(!g)return 0;
    *guard=g;
    g->device=*device;
    g->start=start;
    g->length=length;
    g->parent=parent;
    if(!dolly_amiga_mounted_extents(device,start,length,0,&g->pending))goto blocked;
    /* Check file dependencies before sending the first packet. */
    for(i=0;i<g->pending.count;++i)
        if(dolly_amiga_lock_uses_mount(required_file_lock,&g->pending.entries[i])) {
            strcpy(why,"The operation needs a file on a filesystem that must be inhibited.");
            goto blocked;
        }
    for(i=0;i<g->pending.count;++i) {
        DollyMountedVolume *mount=&g->pending.entries[i];
        const DollyMountedVolume *live;
        if(!dolly_amiga_mounted_extents(device,start,length,0,&g->live))goto blocked;
        live=read_mount_match(&g->live,mount);
        if(!live || strcmp(live->volume,mount->volume))goto blocked;
        /* An empty registration may already be inhibited by someone else.
         * Observe it throughout the read, but never claim or release it. */
        if(!mount->volume[0])continue;
        LONG dos_error;
        if(!dolly_amiga_inhibit_mount_ex(mount,1,&dos_error)) {
            if(dos_error==ERROR_OBJECT_IN_USE)
                snprintf(why,sizeof(why),
                    "%.41s is in use. Close any open files, then try again.",mount->device);
            else if(dos_error)
                snprintf(why,sizeof(why),
                    "Cannot inhibit %.41s (DOS error %ld). The operation did not start.",
                    mount->device,(long)dos_error);
            else
                snprintf(why,sizeof(why),
                    "Cannot inhibit %.41s. The operation did not start.",mount->device);
            goto blocked;
        }
        mount->suspended=1;
        const DollyMountHidden hidden=dolly_amiga_wait_mount_hidden(&g->device,mount,101,&g->live);
        if(hidden!=DOLLY_MOUNT_HIDDEN) {
            snprintf(why,sizeof(why),hidden==DOLLY_MOUNT_HIDE_PENDING?
                "The volume on %.41s did not disappear after Inhibit.":
                "The DOS device %.41s changed while checking Inhibit.",mount->device);
            goto blocked;
        }
    }
    if(dolly_amiga_read_guard_check(g))return 1;
    strcpy(why,"The source filesystem did not go offline or its registration changed.");
blocked:
    dolly_amiga_read_guard_close(guard);
    dolly_amiga_easy_request(parent,DOLLY_TEXT(XFER_SOURCE_ISOLATION),why,"OK",NULL,NULL);
    return 0;
}

int dolly_amiga_read_guard_has_mount(const DollyReadGuard *guard,
                                    const DollyMountedVolume *mount) {
    if(guard)for(unsigned i=0;i<guard->pending.count;++i) {
        const DollyMountedVolume *source=&guard->pending.entries[i];
        if(source->entry==mount->entry ||
           (source->handler && source->handler==mount->handler) ||
           !strcasecmp(source->device,mount->device))return 1;
    }
    return 0;
}

int dolly_amiga_read_guard_allows_lock(const DollyReadGuard *guard,BPTR lock) {
    unsigned i;
    if(guard)for(i=0;i<guard->pending.count;++i)
        if(dolly_amiga_lock_uses_mount(lock,&guard->pending.entries[i]))return 0;
    return 1;
}

int dolly_amiga_read_guard_check(DollyReadGuard *guard) {
    unsigned i;
    if(!guard)return 1;
    if(!dolly_amiga_mounted_extents(&guard->device,guard->start,guard->length,0,&guard->live))return 0;
    for(i=0;i<guard->live.count;++i) {
        const DollyMountedVolume *current=&guard->live.entries[i];
        const DollyMountedVolume *prior=read_mount_match(&guard->pending,current);
        if(!prior || current->volume[0] || (prior->volume[0] && !prior->suspended))
            return 0;
    }
    return 1;
}

void dolly_amiga_read_guard_close(DollyReadGuard **guard) {
    DollyReadGuard *g=*guard;
    unsigned i;
    if(!g)return;
    for(i=0;i<g->pending.count;++i) {
        const DollyMountedVolume *mount=&g->pending.entries[i];
        if(mount->suspended && !dolly_amiga_inhibit_mount(mount,0)) {
            char reason[120];
            snprintf(reason,sizeof(reason),"Could not resume access to \"%s\".",mount->device);
            dolly_amiga_easy_request(g->parent,DOLLY_TEXT(XFER_FILESYSTEM_INHIBITED),reason,"OK",NULL,NULL);
        }
    }
    free(g);
    *guard=NULL;
}
