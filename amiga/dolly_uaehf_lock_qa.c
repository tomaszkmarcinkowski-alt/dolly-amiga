/* Private read-only WinUAE diagnostic. Only CMD_READ is sent.
 * Configure one disposable HDF read-only behind uaehf.device or IDE. */
#include <dos/dostags.h>
#include <exec/io.h>
#include <exec/memory.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <stdio.h>
#include <string.h>

enum { BS=512, FIRST=16*BS };
typedef struct Handle {
    struct MsgPort *port;
    struct IOStdReq *request;
    int opened;
} Handle;
static void close_handle(Handle *h) {
    if(h->opened)CloseDevice((struct IORequest *)h->request);
    if(h->request)DeleteIORequest((struct IORequest *)h->request);
    if(h->port)DeleteMsgPort(h->port);
    memset(h,0,sizeof(*h));
}
static int open_handle(Handle *h,unsigned unit,int ide) {
    h->port=CreateMsgPort();
    if(h->port)h->request=(void *)CreateIORequest(h->port,sizeof(*h->request));
    if(!h->request)return 99;
    const int err=OpenDevice(ide?"scsi.device":"uaehf.device",unit,(struct IORequest *)h->request,0);
    h->opened=err==0;
    return err;
}
static int read_signature(Handle *h,unsigned offset,const char sig[4]) {
    unsigned char *buf=AllocMem(BS,MEMF_CHIP|MEMF_CLEAR);
    if(!buf)return 0;
    h->request->io_Command=CMD_READ;
    h->request->io_Offset=offset;
    h->request->io_Data=buf;
    h->request->io_Length=BS;
    h->request->io_Actual=0;
    const int rc=DoIO((struct IORequest *)h->request);
    const int ok=!rc && h->request->io_Actual==BS && !memcmp(buf,sig,4);
    FreeMem(buf,BS);
    return ok;
}
int main(int argc,char **argv) {
    Handle h={0};
    if(argc==4 && !strcmp(argv[1],"CHILD") && strlen(argv[3])==1 &&
       argv[3][0]>='0' && argv[3][0]<='3' && (!strcmp(argv[2],"I") || !strcmp(argv[2],"U"))) {
        const unsigned u=(unsigned)(argv[3][0]-'0');
        const int opened=open_handle(&h,u,argv[2][0]=='I');
        const int read_ok=!opened && read_signature(&h,0,"RDSK") &&
                          read_signature(&h,FIRST,"PFS\1");
        printf("second process: task=%p unit=%u OpenDevice=%d known sectors=%d\n",(void *)FindTask(NULL),u,opened,read_ok);
        close_handle(&h);
        return read_ok?0:20;
    }
    const int ide=argc==2 && !strcmp(argv[1],"IDE");
    if(argc!=1 && !ide)return 20;
    /* Only these four emulator slots; test profile has no real disks. */
    for(unsigned u=0;u<4;++u) {
        const int opened=open_handle(&h,u,ide);
        if(!opened && read_signature(&h,0,"RDSK") && read_signature(&h,FIRST,"PFS\1")) {
            char command[]="DURFTEST:UaeLockQA2 CHILD U 0";
            command[sizeof(command)-4]=ide?'I':'U';
            command[sizeof(command)-2]=(char)('0'+u);
            printf("first process: task=%p unit=%u OpenDevice=0; retaining open handle\n",(void *)FindTask(NULL),u);
            fflush(stdout);
            const LONG result=SystemTags((CONST_STRPTR)command,SYS_Input,(ULONG)Input(),
                SYS_Output,(ULONG)Output(),TAG_DONE);
            const int still_open=read_signature(&h,FIRST,"PFS\1");
            close_handle(&h);
            printf("child process code=%ld; first handle still readable=%d\n",result,still_open);
            if(!result && still_open) {
                puts("NON-EXCLUSIVE: two processes read the same test unit.");
                return 0;
            }
            return 20;
        }
        close_handle(&h);
    }
    puts("No configured read-only PFS fixture matched.");
    return 20;
}
