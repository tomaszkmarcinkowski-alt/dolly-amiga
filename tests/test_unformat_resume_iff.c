#include "dolly_unformat_resume_iff.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

int main(void) {
    unsigned char pre[512]={0x44,0x4f,0x53,0x01};
    unsigned char final[512]={0x44,0x4f,0x53,0x01};
    const unsigned char txn[]={'D','U','F','1',13,10,26,10,9};
    final[20]=1; pre[100]=2;
    DollyUnformatResumeIff v={.start=8192,.length=32768,.original_dos_type=0x444f5301,
            .engine=DOLLY_UNFORMAT_RESUME_DUF1,.original_sector=pre,.final_sector=final,
            .payload=txn,.payload_size=sizeof(txn)}, read;
    const size_t n=dolly_unformat_resume_iff_size(&v);
    assert(n>1096 && !(n&1u));
    unsigned char *p=calloc(1,n+1);
    assert(p && !dolly_unformat_resume_iff_encode(&v,p,n-1));
    assert(dolly_unformat_resume_iff_encode(&v,p,n));
    assert(!memcmp(p,"FORM",4) && !memcmp(p+8,"DURF",4));
    assert(dolly_unformat_resume_iff_decode(p,n,&read));
    assert(read.start==v.start && read.length==v.length &&
           read.original_dos_type==v.original_dos_type && read.engine==v.engine);
    assert(!memcmp(read.original_sector,pre,512) && !memcmp(read.final_sector,final,512));
    assert(read.payload_size==sizeof(txn) && !memcmp(read.payload,txn,sizeof(txn)));
    char proof[DOLLY_UNFORMAT_APPROVAL_BYTES+1u];
    assert(dolly_unformat_resume_approval_encode(p,n,proof));
    assert(proof[64]=='\n');
    assert(dolly_unformat_resume_approval_matches(p,n,proof,65));
    assert(dolly_unformat_resume_approval_matches(p,n,proof,64));
    for(unsigned i=0;i<64;++i)if(proof[i]>='a' && proof[i]<='f')proof[i]-='a'-'A';
    proof[64]='\r';proof[65]='\n';
    assert(dolly_unformat_resume_approval_matches(p,n,proof,66));
    assert(!dolly_unformat_resume_approval_matches(p,n,proof,65));
    assert(!dolly_unformat_resume_approval_matches(p,n,proof,63));
    proof[0]=proof[0]=='A'?'B':'A';
    assert(!dolly_unformat_resume_approval_matches(p,n,proof,66));
    assert(!dolly_unformat_resume_approval_matches(p,n,p,n));
    assert(dolly_unformat_resume_approval_encode(p,n,proof));
    for(size_t i=0;i<n;++i) {
        p[i]^=1;
        assert(!dolly_unformat_resume_iff_decode(p,n,&read));
        assert(!dolly_unformat_resume_approval_matches(p,n,proof,65));
        assert(!read.payload);
        p[i]^=1;
        assert(!dolly_unformat_resume_iff_decode(p,i,&read));
    }
    assert(!dolly_unformat_resume_iff_decode(p,n+1,&read));
    for(unsigned type=4;type<=8;++type) {
        v.original_dos_type=0x444f5300u+type;
        pre[3]=final[3]=(unsigned char)type;
        if(type<=7) {
            assert(dolly_unformat_resume_iff_size(&v)==n &&
                   dolly_unformat_resume_iff_encode(&v,p,n) &&
                   dolly_unformat_resume_iff_decode(p,n,&read) &&
                   read.original_dos_type==v.original_dos_type);
        } else assert(!dolly_unformat_resume_iff_size(&v));
    }
    const unsigned char reference[]={'D','U','R','1',13,10,26,10};
    memcpy(pre,"SFS\0",4); memcpy(final,"SFS\0",4);
    v.original_dos_type=0x53465300; v.engine=DOLLY_UNFORMAT_RESUME_DUR1;
    v.payload=reference; v.payload_size=sizeof(reference);
    const size_t s=dolly_unformat_resume_iff_size(&v);
    assert(s && s<n && dolly_unformat_resume_iff_encode(&v,p,s));
    assert(dolly_unformat_resume_iff_decode(p,s,&read) && read.original_dos_type==0x53465300);
    memcpy(final,"ABRT",4);
    assert(!dolly_unformat_resume_iff_size(&v));
    memcpy(final,"SFS\0",4);
    v.start=UINT64_MAX-511;
    assert(!dolly_unformat_resume_iff_size(&v));
    free(p);
    return 0;
}
