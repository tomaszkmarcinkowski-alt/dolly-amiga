#include "dolly_sha256.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void check(const unsigned char *digest,const char *expected) {
    char actual[2u*DOLLY_SHA256_BYTES+1u];
    for(unsigned n=0;n<DOLLY_SHA256_BYTES;++n)
        snprintf(actual+2u*n,3u,"%02x",(unsigned)digest[n]);
    assert(!strcmp(actual,expected));
}
int main(void) {
    unsigned char digest[DOLLY_SHA256_BYTES],block[1000];
    dolly_sha256_once("",0,digest);
    check(digest,"e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    dolly_sha256_once("abc",3,digest);
    check(digest,"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    const char multi[]="abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    DollySha256 sha;dolly_sha256_init(&sha);
    for(size_t n=0;n<sizeof(multi)-1u;++n)dolly_sha256_update(&sha,multi+n,1u);
    dolly_sha256_final(&sha,digest);
    check(digest,"248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    dolly_sha256_init(&sha);
    memset(block,'a',sizeof(block));
    for(unsigned n=0;n<1000u;++n)dolly_sha256_update(&sha,block,sizeof(block));
    dolly_sha256_final(&sha,digest);
    check(digest,"cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    return 0;
}
