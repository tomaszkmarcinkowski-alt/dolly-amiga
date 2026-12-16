#include "dolly_maintenance_host_rpc_qa.h"
#include "dolly_sha256.h"
#include <dos/dos.h>
#include <proto/dos.h>
#include <string.h>

enum { SESSION=64, BODY=48, PACKET=80 };
static unsigned counter,stage;
unsigned dolly_qa_host_fence_stage(void){return stage;}
static void set_sequence(char *path,unsigned sequence)
{
    path[11]=(char)('0'+sequence/100);
    path[12]=(char)('0'+sequence/10%10);
    path[13]=(char)('0'+sequence%10);
}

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
    char path[]="QAHOST:req-000.bin",reply[]="QAHOST:res-000.bin",temp[]="QAHOST:tmp-000.bin";
    stage=1;
    if(operation>DOLLY_QA_HOST_CLEAR || counter>=128 ||
       !load_exact("QAHOST:session.bin",session,sizeof(session)))return 0;
    const unsigned seq=++counter;
    set_sequence(path,seq);set_sequence(reply,seq);set_sequence(temp,seq);
    memcpy(req,"DQREQ001",8);
    memcpy(req+8,session,32);
    req[43]=(unsigned char)seq;
    req[44]=(unsigned char)operation;
    mac(session+32,req,req+BODY);
    stage=2;
    BPTR h=Open(temp,MODE_NEWFILE);
    if(!h)return 0;
    stage=3;
    const int written=Write(h,req,sizeof(req))==(LONG)sizeof(req);
    const int flushed=written && Flush(h)!=0;
    const int closed=Close(h)!=0;
    if(!written)return 0;
    stage=4;
    if(!flushed)return 0;
    stage=5;
    if(!closed)return 0;
    stage=6;
    if(!Rename(temp,path))return 0;
    stage=7;
    for(unsigned attempt=0;attempt<120;++attempt) {
        if(load_exact(reply,resp,sizeof(resp))) {
            stage=8;
            if(memcmp(resp,"DQRES001",8) || memcmp(resp+8,req+8,37) ||
               resp[45]>2 || resp[46] || resp[47])return 0;
            mac(session+32,resp,tag);
            unsigned char diff=0;
            for(unsigned i=0;i<sizeof(tag);++i)diff|=tag[i]^resp[BODY+i];
            if(diff)return 0;
            stage=9;
            return resp[45];
        }
        Delay(5);
    }
    return 0;
}
