#ifndef MAINTENANCE_FENCE_FIXTURE_MAC_H
#define MAINTENANCE_FENCE_FIXTURE_MAC_H

#include "dolly_sha256.h"
#include <string.h>

/* Fixture HMAC key. A production adapter must use protected credentials
 * independent of the target and ordinary file contents. */
static int fixture_authenticate(void *context,const unsigned char *p,size_t n,unsigned char *out)
{
    const unsigned char key[4]={8,9,10,11};
    unsigned char pad[64], inner[32];DollySha256 sha;
    (void)context;
    memset(pad,0x36,sizeof(pad));
    for(size_t i=0;i<sizeof(key);++i)pad[i]^=key[i];
    dolly_sha256_init(&sha);dolly_sha256_update(&sha,pad,sizeof(pad));dolly_sha256_update(&sha,p,n);
    dolly_sha256_final(&sha,inner);
    memset(pad,0x5c,sizeof(pad));
    for(size_t i=0;i<sizeof(key);++i)pad[i]^=key[i];
    dolly_sha256_init(&sha);dolly_sha256_update(&sha,pad,sizeof(pad));dolly_sha256_update(&sha,inner,sizeof(inner));
    dolly_sha256_final(&sha,out);
    return 1;
}
#endif
