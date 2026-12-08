#include "dolly_sha256.h"
#include <string.h>

/* SHA-256, FIPS 180-4; a digest by itself confers no authenticity. */
static uint32_t get32(const unsigned char *p) {
    return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];
}
static void put32(unsigned char *p,uint32_t v) {
    p[0]=(unsigned char)(v>>24);p[1]=(unsigned char)(v>>16);
    p[2]=(unsigned char)(v>>8);p[3]=(unsigned char)v;
}
static void put64(unsigned char *p,uint64_t v) {
    put32(p,(uint32_t)(v>>32));put32(p+4,(uint32_t)v);
}

static uint32_t rot(uint32_t x,unsigned n) {return (x>>n)|(x<<(32u-n));}
static void sha_block(DollySha256 *s,const unsigned char *p) {
    static const uint32_t k[64]={
        0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
        0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
        0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
        0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
        0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
        0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
        0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
        0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
    uint32_t w[16],a=s->h[0],b=s->h[1],c=s->h[2],d=s->h[3];
    uint32_t e=s->h[4],f=s->h[5],g=s->h[6],h=s->h[7];
    for(unsigned i=0;i<64u;++i) {
        const unsigned n=i&15u;
        if(i<16u)w[n]=get32(p+4u*i);
        else {
            const uint32_t x=w[(i-15u)&15u],y=w[(i-2u)&15u];
            w[n]+=(rot(x,7u)^rot(x,18u)^(x>>3u))+w[(i-7u)&15u]+
                  (rot(y,17u)^rot(y,19u)^(y>>10u));
        }
        const uint32_t t=h+(rot(e,6u)^rot(e,11u)^rot(e,25u))+
                         ((e&f)^(~e&g))+k[i]+w[n];
        const uint32_t u=(rot(a,2u)^rot(a,13u)^rot(a,22u))+((a&b)^(a&c)^(b&c));
        h=g;g=f;f=e;e=d+t;d=c;c=b;b=a;a=t+u;
    }
    s->h[0]+=a;s->h[1]+=b;s->h[2]+=c;s->h[3]+=d;
    s->h[4]+=e;s->h[5]+=f;s->h[6]+=g;s->h[7]+=h;
}
void dolly_sha256_init(DollySha256 *s) {
    *s=(DollySha256){.h={0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,
                  0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19}};
}
void dolly_sha256_update(DollySha256 *s,const void *p,size_t n) {
    const unsigned char *b=p;
    s->bytes+=n;
    while(n) {
        if(!s->used && n>=64u) {
            sha_block(s,b);b+=64u;n-=64u;
        } else {
            const size_t k=n<64u-s->used?n:64u-s->used;
            memcpy(s->block+s->used,b,k);s->used+=(unsigned)k;b+=k;n-=k;
            if(s->used==64u){sha_block(s,s->block);s->used=0;}
        }
    }
}
void dolly_sha256_final(DollySha256 *s,unsigned char out[DOLLY_SHA256_BYTES]) {
    const uint64_t bits=s->bytes*8u;
    s->block[s->used++]=0x80;
    if(s->used>56u) {
        memset(s->block+s->used,0,64u-s->used);
        sha_block(s,s->block);s->used=0;
    }
    memset(s->block+s->used,0,56u-s->used);
    put64(s->block+56,bits);sha_block(s,s->block);
    for(unsigned i=0;i<8u;++i)put32(out+4u*i,s->h[i]);
}
void dolly_sha256_once(const void *p,size_t n,unsigned char out[DOLLY_SHA256_BYTES]) {
    DollySha256 s;dolly_sha256_init(&s);dolly_sha256_update(&s,p,n);dolly_sha256_final(&s,out);
}

