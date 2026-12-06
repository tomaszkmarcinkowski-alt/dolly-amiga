#include "dolly_amiga_destructive.h"
#include "dolly_amiga_requester.h"

int dolly_amiga_confirm_destructive(struct Window *parent,const char *reason) {
    const char *buttons[]={"Proceed","Cancel"};
    return dolly_amiga_warning_request(parent,"Confirm destructive operation",reason,buttons,2,1,1);
}
int dolly_amiga_confirm_rdb_image_write(struct Window *parent,const char *reason) {
    const char *buttons[]={"Write RDB","Cancel"};
    return dolly_amiga_warning_request(parent,"Warning - Write RDB to scanned image",reason,buttons,2,1,1);
}
int dolly_amiga_confirm_rdb_disk_write(struct Window *parent,const char *reason) {
    const char *buttons[]={"Write RDB","Cancel"};
    return dolly_amiga_warning_request(parent,"Warning - Write RDB to scanned disk",reason,buttons,2,1,1);
}
int dolly_amiga_confirm_rdb_rollback(struct Window *parent,const char *reason) {
    const char *buttons[]={"Restore copy","Cancel"};
    return dolly_amiga_warning_request(parent,"Warning - Restore RDB recovery copy",reason,buttons,2,1,1);
}
int dolly_amiga_confirm_outside_range(struct Window *parent,const char *reason) {
    const char *buttons[]={"Fill gap with 0s","Use as-is","Cancel"};
    return dolly_amiga_warning_request(parent,"Partition outside driver range",reason,buttons,3,1,0);
}
