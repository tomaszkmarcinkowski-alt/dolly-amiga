#include "dolly_amiga_hfs_locale.h"
#include "dolly_amiga_hfs.h"
#include <proto/dos.h>
#include <string.h>

static const char *call(DollyAmigaHfs *h,uint32_t action,DollyBlockSource *source,
                                 uint64_t start,uint64_t bytes,uint64_t sectors,DollyHfsPluginResult *out,
                                 DollyHfsPlusLossReview *review,DollyMacSystemFolders *folders) {
    memset(out,0,sizeof(*out));
    out->audit_status=DOLLY_HFS_AUDIT_INVALID_SPAN;
    if(!h->segment) {
        const char *why=dolly_amiga_operation_open(DOLLY_OPERATION_HFS,&h->segment,&h->entry);
        if(why)return why;
    }
    const DollyHfsPluginRequest req={sizeof(req),source,start,bytes,sectors,NULL,review,out,folders};
    if(!dolly_amiga_operation_call(h->segment,h->entry,action,&req,NULL)) {
        if(!out->error[0])return DOLLY_TEXT(DIAG_HFS_REFUSED);
        memcpy(h->error,out->error,sizeof(h->error));
        h->error[sizeof(h->error)-1u]=0;
        const char *localized=dolly_amiga_hfs_audit_refusal(action,out);
        return localized?localized:h->error;
    }
    if(out->view)h->view=out->view;
    return NULL;
}

const char *dolly_amiga_hfs_call_review(DollyAmigaHfs *h,uint32_t action,DollyBlockSource *source,
                                 uint64_t start,uint64_t bytes,uint64_t sectors,DollyHfsPluginResult *out,
                                 DollyHfsPlusLossReview *review) {
    return call(h,action,source,start,bytes,sectors,out,review,NULL);
}


const char *dolly_amiga_hfs_call(DollyAmigaHfs *h,uint32_t action,DollyBlockSource *source,
                                 uint64_t start,uint64_t bytes,uint64_t sectors,DollyHfsPluginResult *out) {
    return dolly_amiga_hfs_call_review(h,action,source,start,bytes,sectors,out,NULL);
}

const char *dolly_amiga_hfs_inventory(DollyAmigaHfs *h,DollyBlockSource *source,
                                      uint64_t start,uint64_t bytes,DollyMacSystemFolders *rows) {
    DollyHfsPluginResult out;
    return call(h,DOLLY_HFS_OP_SYSTEM_INVENTORY,source,start,bytes,0,&out,NULL,rows);
}

void dolly_amiga_hfs_close(DollyAmigaHfs *h) {
    if(!h->segment)return;
    if(h->view) {
        DollyHfsPluginResult out;
        const DollyHfsPluginRequest req={sizeof(req),NULL,0,0,0,h->view,NULL,&out,NULL};
        if(!dolly_amiga_operation_call(h->segment,h->entry,DOLLY_HFS_OP_CLOSE_VIEW,&req,NULL))
            dolly_block_close(h->view); /* Still loaded; no view can outlive it. */
    }
    UnLoadSeg(h->segment);
    h->segment=0;
    h->entry=0;
    h->view=NULL;
}

const char *dolly_amiga_hfs_thread(DollyAmigaHfs *h,uint32_t action,DollyHfsPluginThreadRequest *r) {
    if(!h || !r || h->view)return DOLLY_TEXT(DIAG_HFS_OPEN_VIEW);
    if(!h->segment) {
        const char *why=dolly_amiga_operation_open(DOLLY_OPERATION_HFS,&h->segment,&h->entry);
        if(why)return why;
    }
    r->size=sizeof(*r);
    r->error[0]=0;
    if(dolly_amiga_operation_call(h->segment,h->entry,action,r,NULL))return NULL;
    r->error[sizeof(r->error)-1u]=0;
    if(!r->error[0])return DOLLY_TEXT(DIAG_HFS_JOURNAL);
    const char *localized=dolly_amiga_hfs_thread_diagnostic(action,r->error);
    return localized?localized:r->error;
}
