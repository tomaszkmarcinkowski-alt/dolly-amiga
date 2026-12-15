#include "dolly_amiga_destructive.h"
#include "dolly_amiga_requester.h"
#include "dolly_amiga_locale.h"

int dolly_amiga_confirm_destructive(struct Window *parent,const char *reason) {
    const char *buttons[]={DOLLY_TEXT(DIALOG_PROCEED),DOLLY_TEXT(CANCEL)};
    return dolly_amiga_warning_request(parent,DOLLY_TEXT(RDBW_CONFIRM),reason,buttons,2,1,1);
}
int dolly_amiga_confirm_rdb_image_write(struct Window *parent,const char *reason) {
    const char *buttons[]={DOLLY_TEXT(RDBW_WRITE),DOLLY_TEXT(CANCEL)};
    return dolly_amiga_warning_request(parent,DOLLY_TEXT(RDBW_IMAGE_TITLE),reason,buttons,2,1,1);
}
int dolly_amiga_confirm_rdb_disk_write(struct Window *parent,const char *reason) {
    const char *buttons[]={DOLLY_TEXT(RDBW_WRITE),DOLLY_TEXT(CANCEL)};
    return dolly_amiga_warning_request(parent,DOLLY_TEXT(RDBW_DISK_TITLE),reason,buttons,2,1,1);
}
int dolly_amiga_confirm_rdb_rollback(struct Window *parent,const char *reason) {
    const char *buttons[]={DOLLY_TEXT(RDBW_RESTORE),DOLLY_TEXT(CANCEL)};
    return dolly_amiga_warning_request(parent,DOLLY_TEXT(RDBW_UNDO_TITLE),reason,buttons,2,1,1);
}
int dolly_amiga_confirm_outside_range(struct Window *parent,const char *reason) {
    const char *buttons[]={DOLLY_TEXT(RDBW_FILL),DOLLY_TEXT(RDBW_AS_IS),DOLLY_TEXT(CANCEL)};
    return dolly_amiga_warning_request(parent,DOLLY_TEXT(RDBW_OUTSIDE_TITLE),reason,buttons,3,1,0);
}
