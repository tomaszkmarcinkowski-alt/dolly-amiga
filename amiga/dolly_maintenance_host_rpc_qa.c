#include "dolly_maintenance_host_rpc_qa.h"
#include "dolly_sha256.h"
#include <dos/dos.h>
#include <proto/dos.h>
#include <stdio.h>
#include <string.h>

enum { SESSION=64, BODY=48, PACKET=80 };
static unsigned counter;

static int load_exact(const char *path,unsigned char *block,LONG len)
{
    BPTR h=Open(path,MODE_OLDFILE);
    if(!h)return 0;
    unsigned char extra;
    const int read_ok=Read(h,block,len)==len && Read(h,&extra,1)==0;
    return Close(h)!=0 && read_ok;
}
static void mac(const unsigned char *key,const unsigned char *body,unsigned char *tag)
{
    DollySha256 h;
    unsigned char pad[64],inner[32];
    memset(pad,0x36,sizeof(pad));
    for(unsigned i=0;i<32;++i)pad[i]^=key[i];
    dolly_sha256_init(&h);
    dolly_sha256_update(&h,pad,sizeof(pad));
    dolly_sha256_update(&h,body,BODY);
    dolly_sha256_final(&h,inner);
    memset(pad,0x5c,sizeof(pad));
    for(unsigned i=0;i<32;++i)pad[i]^=key[i];
    dolly_sha256_init(&h);
    dolly_sha256_update(&h,pad,sizeof(pad));
    dolly_sha256_update(&h,inner,sizeof(inner));
    dolly_sha256_final(&h,tag);
}
int dolly_qa_host_fence_exchange(unsigned operation)
{
    unsigned char session[SESSION],req[PACKET]={0},resp[PACKET],tag[32];
    char path[44],reply[44],temp[44];
    if(operation>DOLLY_QA_HOST_CLEAR || counter>=128 ||
       !load_exact("QAHOST:session.bin",session,sizeof(session)))return 0;
    const unsigned seq=++counter;
    snprintf(path,sizeof(path),"QAHOST:req-%03u.bin",seq);
    snprintf(reply,sizeof(reply),"QAHOST:res-%03u.bin",seq);
    snprintf(temp,sizeof(temp),"QAHOST:tmp-%03u.bin",seq);
    memcpy(req,"DQREQ001",8);
    memcpy(req+8,session,32);
    req[43]=(unsigned char)seq;
    req[44]=(unsigned char)operation;
    mac(session+32,req,req+BODY);
    BPTR h=Open(temp,MODE_NEWFILE);
    if(!h)return 0;
    const int written=Write(h,req,sizeof(req))==(LONG)sizeof(req) && Flush(h)!=0;
    if(!Close(h) || !written || !Rename(temp,path))return 0;
    for(unsigned attempt=0;attempt<120;++attempt) {
        if(load_exact(reply,resp,sizeof(resp))) {
            if(memcmp(resp,"DQRES001",8) || memcmp(resp+8,req+8,37) ||
               resp[45]>2 || resp[46] || resp[47])return 0;
            mac(session+32,resp,tag);
            unsigned char diff=0;
            for(unsigned i=0;i<sizeof(tag);++i)diff|=tag[i]^resp[BODY+i];
            return diff?0:resp[45];
        }
        Delay(5);
    }
    return 0;
}
