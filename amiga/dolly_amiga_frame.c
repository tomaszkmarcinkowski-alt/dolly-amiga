#include "dolly_amiga_frame.h"
#include <intuition/intuitionbase.h>
#include <proto/exec.h>
#include <proto/gadtools.h>
#include <proto/icon.h>
#include <proto/intuition.h>
#include <proto/wb.h>
#include <workbench/workbench.h>
#include <stdlib.h>

struct Library *WorkbenchBase;
static struct Library *app_icon_base;
static struct MsgPort *app_port;
static ULONG next_id;

typedef struct DollyWindowIcon {
    struct DollyWindowIcon *next;
    struct Window *window;
    struct AppIcon *icon;
    struct DiskObject *image;
    ULONG id;
} DollyWindowIcon;
static DollyWindowIcon *icons;

ULONG dolly_amiga_iconify_tag(void) {
    if(!IntuitionBase || IntuitionBase->LibNode.lib_Version<46)return TAG_IGNORE;
    /* V46 is optional on 3.1.4. Only offer this button if there is a
     * Workbench to host the restore icon. */
    struct Screen *wb=LockPubScreen((STRPTR)"Workbench");
    if(!wb)return TAG_IGNORE;
    UnlockPubScreen((STRPTR)"Workbench",wb);
    if(!WorkbenchBase)WorkbenchBase=OpenLibrary("workbench.library",36);
    if(!app_icon_base)app_icon_base=OpenLibrary("icon.library",36);
    if(!app_port && WorkbenchBase && app_icon_base)app_port=CreateMsgPort();
    return app_port?WA_IconifyGadget:TAG_IGNORE;
}

static void remove_icon(DollyWindowIcon **link) {
    DollyWindowIcon *item=*link;
    *link=item->next;
    RemoveAppIcon(item->icon);
    __FreeDiskObject_base(app_icon_base,item->image);
    free(item);
}

static DollyWindowIcon **window_icon(struct Window *window) {
    DollyWindowIcon **link=&icons;
    while(*link && (*link)->window!=window)link=&(*link)->next;
    return link;
}

static void iconify(struct Window *window) {
    if(!app_port || *window_icon(window))return;
    DollyWindowIcon *item=calloc(1,sizeof(*item));
    if(!item)goto fail;
    item->image=__GetDiskObject_base(app_icon_base,(STRPTR)"PROGDIR:Dolly");
    if(!item->image)item->image=__GetDefDiskObject_base(app_icon_base,WBTOOL);
    if(!item->image)goto fail;
    item->image->do_CurrentX=NO_ICON_POSITION;
    item->image->do_CurrentY=NO_ICON_POSITION;
    item->id=++next_id;
    item->icon=AddAppIconA(item->id,0,window->Title?window->Title:(STRPTR)"Dolly",
                           app_port,0,item->image,NULL);
    if(!item->icon)goto fail;
    item->window=window;
    item->next=icons;
    icons=item;
    /* The V46 calls queue the change for Intuition's next input cycle. */
    (void)HideWindow(window);
    struct Screen *wb=LockPubScreen((STRPTR)"Workbench");
    if(wb) {
        ScreenToFront(wb);
        UnlockPubScreen((STRPTR)"Workbench",wb);
    }
    return;
fail:
    if(item) {
        if(item->image)__FreeDiskObject_base(app_icon_base,item->image);
        free(item);
    }
    /* A failed iconification must not fall through to the close action. */
    DisplayBeep(window->WScreen);
}

static void app_pump(void) {
    struct AppMessage *message;
    if(!app_port)return;
    while((message=(struct AppMessage *)GetMsg(app_port))!=NULL) {
        ULONG id=message->am_ID;
        const int open=message->am_Type==AMTYPE_APPICON && !message->am_NumArgs &&
                       message->am_Class==AMCLASSICON_Open;
        ReplyMsg(&message->am_Message);
        if(open) {
            DollyWindowIcon **link=&icons;
            while(*link && (*link)->id!=id)link=&(*link)->next;
            if(*link)dolly_amiga_frame_front((*link)->window);
        }
    }
}

struct IntuiMessage *dolly_amiga_frame_message(struct MsgPort *port) {
    struct IntuiMessage *msg;
    app_pump();
    while((msg=GT_GetIMsg(port))!=NULL) {
        if(msg->Class!=IDCMP_CLOSEWINDOW || msg->Code!=1 || !app_port)
            return msg;
        struct Window *window=msg->IDCMPWindow;
        GT_ReplyIMsg(msg);
        iconify(window);
    }
    return NULL;
}

void dolly_amiga_frame_wait(ULONG signals) {
    const ULONG app_signal=app_port?1UL<<app_port->mp_SigBit:0;
    Wait(signals|app_signal);
    app_pump();
}

void dolly_amiga_frame_wait_port(struct MsgPort *port) {
    if(IsListEmpty(&port->mp_MsgList))
        dolly_amiga_frame_wait(1UL<<port->mp_SigBit);
    else app_pump();
}

void dolly_amiga_frame_close(struct Window *window) {
    DollyWindowIcon **link=window_icon(window);
    if(*link)remove_icon(link);
    CloseWindow(window);
}

void dolly_amiga_frame_front(struct Window *window) {
    DollyWindowIcon **link=window_icon(window);
    if(*link) {
        (void)ShowWindow(window,WINDOW_FRONTMOST);
        remove_icon(link);
    } else WindowToFront(window);
    ScreenToFront(window->WScreen);
    ActivateWindow(window);
}

void dolly_amiga_frame_dispose(void) {
    while(icons)remove_icon(&icons);
    if(app_port) {
        struct Message *message;
        while((message=GetMsg(app_port))!=NULL)ReplyMsg(message);
        DeleteMsgPort(app_port);
        app_port=NULL;
    }
    if(app_icon_base) {
        CloseLibrary(app_icon_base);
        app_icon_base=NULL;
    }
    if(WorkbenchBase) {
        CloseLibrary(WorkbenchBase);
        WorkbenchBase=NULL;
    }
}
