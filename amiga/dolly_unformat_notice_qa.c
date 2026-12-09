/* Private visible Intuition smoke using the same function as the GUI.
 * No disk mapping, receipt, repair, or device operation is performed. */
#include "dolly_amiga_requester.h"
#include "dolly_maintenance_ata_rdb.h"
#include <graphics/gfxbase.h>
#include <intuition/intuition.h>
#include <libraries/gadtools.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <stdio.h>
#include <string.h>

struct IntuitionBase *IntuitionBase;
struct GfxBase *GfxBase;
struct Library *GadToolsBase;

int main(int argc,char **argv)
{
    if(argc!=2)return 20;
    const char *why=0;
    if(!strcmp(argv[1],"DRIVER"))why=dolly_amiga_unformat_write_unavailable;
    else if(!strcmp(argv[1],"WWN"))
        why=dolly_maintenance_ata_rdb_reason(DOLLY_ATA_RDB_WWN_DIFFERENT);
    else if(!strcmp(argv[1],"RANGE"))
        why=dolly_maintenance_ata_rdb_reason(DOLLY_ATA_RDB_PARTITION_DIFFERENT);
    if(!why)return 20;

    int rc=20;
    IntuitionBase=(struct IntuitionBase *)OpenLibrary("intuition.library",37);
    GfxBase=(struct GfxBase *)OpenLibrary("graphics.library",37);
    GadToolsBase=OpenLibrary("gadtools.library",37);
    if(IntuitionBase && GfxBase && GadToolsBase) {
        struct Window *w=OpenWindowTags(NULL,WA_Title,(ULONG)"Dolly - Unformat QA parent",
            WA_Left,36,WA_Top,30,WA_Width,392,WA_Height,156,
            WA_Flags,WFLG_ACTIVATE|WFLG_DRAGBAR|WFLG_DEPTHGADGET,TAG_DONE);
        if(w) {
            printf("intuition.library %u.%u / %s\n",IntuitionBase->LibNode.lib_Version,
                   IntuitionBase->LibNode.lib_Revision,argv[1]);
            fflush(stdout);
            dolly_amiga_unformat_refusal_request(w,why);
            WindowToFront(w);
            ActivateWindow(w);
            puts("Unformat QA parent restored");
            fflush(stdout);
            Delay(150);
            CloseWindow(w);
            rc=0;
        }
    }
    if(GadToolsBase)CloseLibrary(GadToolsBase);
    if(GfxBase)CloseLibrary((struct Library *)GfxBase);
    if(IntuitionBase)CloseLibrary((struct Library *)IntuitionBase);
    return rc;
}
