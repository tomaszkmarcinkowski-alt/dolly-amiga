/* Run beside a disposable Plugins directory. Set DOLLY: to an empty
 * directory so the test cannot fall back to another installation. */
#include "dolly_amiga_operation_plugin.h"
#include <proto/dos.h>
#include <stdio.h>
#include <string.h>

static unsigned notices;
static char captured[512];
static void notice(const char *text) {
    ++notices;
    snprintf(captured,sizeof(captured),"%s",text);
}
int main(int argc,char **argv) {
    if(argc!=2 || (strcmp(argv[1],"current") && strcmp(argv[1],"legacy") &&
                   strcmp(argv[1],"absent") && strcmp(argv[1],"corrupt")))return 20;
    const int good=!strcmp(argv[1],"current");
    dolly_amiga_operation_notifier(notice);
    const char *status=dolly_amiga_operation_status(DOLLY_OPERATION_HFS);
    BPTR segment=0;
    uint32_t offset=0;
    const int quiet=!notices;
    const char *bad=dolly_amiga_operation_open(DOLLY_OPERATION_HFS,&segment,&offset);
    int ok=quiet;
    if(good)ok=ok && !status && !bad && segment && offset && !notices;
    else {
        char legacy[32],required[32];
        snprintf(legacy,sizeof(legacy),"(rev %u)",(unsigned)DOLLY_HFS_OPERATION_REVISION-1u);
        snprintf(required,sizeof(required),"(rev %u or newer)",(unsigned)DOLLY_HFS_OPERATION_REVISION);
        const char *expected=!strcmp(argv[1],"absent")?"not installed":
                             !strcmp(argv[1],"legacy")?legacy:"version not readable";
        ok=ok && status && bad && !segment && !offset && notices==1u &&
            strstr(captured,"hfs.plugin") && strstr(captured,expected) &&
            strstr(captured,required);
    }
    printf("%s %s, quiet status %d, notices %u\n",ok?"PASS":"FAIL",argv[1],quiet,notices);
    if(captured[0])puts(captured);
    if(segment)UnLoadSeg(segment);
    return ok?0:20;
}
