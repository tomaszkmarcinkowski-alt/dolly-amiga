#include "dolly_read_salvage.h"
#include <string.h>
DollyBlockReadResult dolly_read_salvage(DollyBlockReadFn read,void *context,
    uint64_t offset,void *buffer,size_t bytes,size_t sector,DollyReadZeroFn zeroed) {
    if(!read || !buffer || !zeroed || !sector || !bytes || bytes%sector ||
       offset%sector || bytes>UINT64_MAX-offset)
        return (DollyBlockReadResult){DOLLY_BLOCK_EINVAL,0};
    DollyBlockReadResult r=read(context,offset,buffer,bytes);
    if(r.status==DOLLY_BLOCK_OK && r.bytes_read==bytes)return r;
    if(r.bytes_read>bytes)return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
    if(r.status==DOLLY_BLOCK_OK)r.status=DOLLY_BLOCK_ESHORT;
    if(!dolly_read_salvageable(r.status))return r;
    if(r.bytes_read==bytes)return (DollyBlockReadResult){r.status,0};
    size_t done=r.bytes_read-r.bytes_read%sector;
    unsigned char *out=buffer;
    if(bytes==sector) {
        memset(out,0,sector);
        zeroed(context,offset,r.status);
        return (DollyBlockReadResult){DOLLY_BLOCK_OK,sector};
    }
    while(done<bytes) {
        r=read(context,offset+done,out+done,sector);
        if(r.status==DOLLY_BLOCK_OK && r.bytes_read==sector) {
            done+=sector;
            continue;
        }
        if(r.bytes_read>sector)return (DollyBlockReadResult){DOLLY_BLOCK_EIO,done};
        if(r.status==DOLLY_BLOCK_OK)r.status=DOLLY_BLOCK_ESHORT;
        if(!dolly_read_salvageable(r.status))return (DollyBlockReadResult){r.status,done};
        memset(out+done,0,sector);
        zeroed(context,offset+done,r.status);
        done+=sector;
    }
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,done};
}
