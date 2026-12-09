#include "dolly_maintenance_fence_store.h"
#include "dolly_sha256.h"

#include <assert.h>
#include <string.h>

typedef struct {
    unsigned char frame[2][DOLLY_FENCE_FRAME_BYTES];
    DollyFenceAnchor anchor;
    unsigned call, fail, short_frame, writes, fail_flush;
} Mock;

static int healthy(Mock *m) {return ++m->call!=m->fail;}
static int read_frame(void *c,unsigned i,unsigned char *out)
{
    Mock *m=c;
    if(!healthy(m))return 0;
    memcpy(out,m->frame[i],DOLLY_FENCE_FRAME_BYTES);
    return 1;
}
static int persist_frame(void *c,unsigned i,const unsigned char *in)
{
    Mock *m=c;
    if(!healthy(m)){
        if(m->short_frame)memcpy(m->frame[i],in,64);
        return 0;
    }
    memcpy(m->frame[i],in,DOLLY_FENCE_FRAME_BYTES);
    return 1;
}
static int read_anchor(void *c,DollyFenceAnchor *a)
{
    Mock *m=c;
    if(!healthy(m))return 0;
    *a=m->anchor;
    return 1;
}
static int advance_anchor(void *c,const DollyFenceAnchor *old,const DollyFenceAnchor *next)
{
    Mock *m=c;
    if(!healthy(m) || old->generation!=m->anchor.generation ||
       memcmp(old->tag,m->anchor.tag,sizeof(old->tag)))return 0;
    m->anchor=*next;
    return 1;
}
/* Fixture HMAC key. A production adapter must use protected credentials
 * independent of the target and ordinary file contents. */
static int authenticate(void *context,const unsigned char *p,size_t n,unsigned char *out)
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
static DollyFenceStore store(Mock *m) {
    DollyFenceStore s={.context=m,.read_frame=read_frame,.persist_frame=persist_frame,
        .read_anchor=read_anchor,.advance_anchor=advance_anchor,.authenticate=authenticate,
        .domain={0x42},.medium={.id={0x19},.bytes=131072,.sector=512}};
    return s;
}
static DollyMaintenanceFence active(const DollyFenceStore *s) {
    DollyMaintenanceFence f=s->medium;f.first=8192;f.length=65536;return f;
}
static void provision(Mock *m,const DollyFenceStore *s,DollyFenceState state,uint64_t gen)
{
    const DollyMaintenanceFence f=state==DOLLY_FENCE_EMPTY?s->medium:active(s);
    assert(dolly_fence_store_encode(s,state,&f,gen,m->frame[0],&m->anchor));
    memcpy(m->frame[1],m->frame[0],sizeof(m->frame[0]));
}
static int target(void *c,DollyMaintenanceOp op,uint64_t offset,uint64_t bytes,void *buf)
{
    Mock *m=c;
    (void)offset;
    if(op==DOLLY_MAINTENANCE_WRITE){++m->writes;return 1;}
    if(op==DOLLY_MAINTENANCE_FLUSH)return !m->fail_flush;
    memset(buf,0,(size_t)bytes);memcpy(buf,"DOS\001",4);return 1;
}
int main(void)
{
    Mock m={0};
    DollyFenceStore s=store(&m);
    DollyMaintenanceFence f=active(&s), seen;
    assert(dolly_fence_store_load(&s,&seen)==DOLLY_FENCE_UNCERTAIN);
    assert(!dolly_fence_store_persist(&s,DOLLY_FENCE_SET,&f));
    provision(&m,&s,DOLLY_FENCE_EMPTY,1);
    const Mock pristine=m;
    assert(dolly_fence_store_load(&s,&seen)==DOLLY_FENCE_EMPTY);
    assert(dolly_fence_store_persist(&s,DOLLY_FENCE_SET,&f));
    assert(dolly_fence_store_load(&s,&seen)==DOLLY_FENCE_ACTIVE && seen.first==f.first && seen.length==f.length);
    const Mock armed=m;
    DollyMaintenanceFence wrong=f;wrong.length-=512;
    assert(!dolly_fence_store_persist(&s,DOLLY_FENCE_CLEAR,&wrong));
    assert(dolly_fence_store_persist(&s,DOLLY_FENCE_CLEAR,&f));
    assert(dolly_fence_store_load(&s,&seen)==DOLLY_FENCE_EMPTY);
    memcpy(m.frame,pristine.frame,sizeof(m.frame));
    assert(dolly_fence_store_load(&s,&seen)==DOLLY_FENCE_UNCERTAIN); /* stale valid tag and generation */
    m=armed;
    DollyFenceStore wrong_domain=s;wrong_domain.domain[0]^=1;
    assert(dolly_fence_store_load(&wrong_domain,&seen)==DOLLY_FENCE_UNCERTAIN);
    DollyFenceStore wrong_id=s;wrong_id.medium.id[0]^=1;
    assert(dolly_fence_store_load(&wrong_id,&seen)==DOLLY_FENCE_UNCERTAIN);
    DollyFenceStore wrong_geometry=s;wrong_geometry.medium.bytes+=512;
    assert(dolly_fence_store_load(&wrong_geometry,&seen)==DOLLY_FENCE_UNCERTAIN);
    DollyFenceAnchor bogus;
    assert(dolly_fence_store_encode(&s,DOLLY_FENCE_EMPTY,&s.medium,m.anchor.generation,m.frame[0],&bogus));
    memcpy(m.frame[1],m.frame[0],sizeof(m.frame[0])); /* valid alternate tag with same generation */
    assert(dolly_fence_store_load(&s,&seen)==DOLLY_FENCE_UNCERTAIN);
    m=armed;m.frame[0][127]^=1;
    assert(dolly_fence_store_load(&s,&seen)==DOLLY_FENCE_UNCERTAIN);
    memset(&m,0,sizeof(m));provision(&m,&s,DOLLY_FENCE_EMPTY,UINT64_MAX);
    assert(!dolly_fence_store_persist(&s,DOLLY_FENCE_SET,&f));
    wrong=f;wrong.length=UINT64_MAX-511;
    assert(!dolly_fence_store_encode(&s,DOLLY_FENCE_ACTIVE,&wrong,2,m.frame[0],&bogus));
    wrong=f;wrong.first=0;
    assert(!dolly_fence_store_encode(&s,DOLLY_FENCE_ACTIVE,&wrong,2,m.frame[0],&bogus));

    /* At each boundary inject unavailable I/O, and tear either mirror
     * during its failed write. A subsequent cold reopen cannot infer EMPTY
     * from an older valid record once the change has begun. */
    for(unsigned change=0;change<=1;++change){
        for(unsigned fail=1;fail<=13;++fail){
            for(unsigned tear=0;tear<=1;++tear){
                m=change==0?pristine:armed;
                s=store(&m);m.call=0;m.fail=fail;m.short_frame=tear;
                const int result=dolly_fence_store_persist(&s,change==0?DOLLY_FENCE_SET:DOLLY_FENCE_CLEAR,&f);
                m.fail=0;
                if(!result && s.failed)assert(dolly_fence_store_load(&s,&seen)==DOLLY_FENCE_UNCERTAIN);
                const DollyFenceState cold=dolly_fence_store_load(&(DollyFenceStore){
                    .context=&m,.read_frame=read_frame,.read_anchor=read_anchor,
                    .authenticate=authenticate,.domain={0x42},.medium=s.medium},&seen);
                if(fail<=4 || (fail==5 && !tear))
                    assert(cold==(change==0?DOLLY_FENCE_EMPTY:DOLLY_FENCE_ACTIVE) && !result);
                else if(fail<=9)
                    assert(cold==DOLLY_FENCE_UNCERTAIN && !result);
                else
                    assert(cold==(change==0?DOLLY_FENCE_ACTIVE:DOLLY_FENCE_EMPTY) && !result);
            }
        }
    }

    /* Integrate with the controller gate: no target write until the external
     * state is armed, then even a valid terminal boot cannot clear it when
     * target flush fails. A cold instance reloads the persistent fence. */
    m=pristine;s=store(&m);
    DollyMaintenanceLease lease;
    unsigned char boot[512]={0};memcpy(boot,"DOS\001",4);
    wrong=f;wrong.id[31]=1;
    assert(!dolly_fence_store_open(&s,&lease,wrong.id,f.bytes,512,1,target,&m));
    assert(!dolly_fence_store_open(&s,&lease,f.id,f.bytes-512,512,1,target,&m));
    assert(dolly_fence_store_open(&s,&lease,f.id,f.bytes,512,1,target,&m));
    assert(dolly_maintenance_acquire_stable_disk(&lease,9,1,f.id,f.bytes,f.first,f.length));
    assert(!dolly_maintenance_dispatch(&lease,9,1,1,DOLLY_MAINTENANCE_WRITE,f.first,512,boot));
    assert(!m.writes);
    assert(dolly_maintenance_arm(&lease,9,1));
    m.fail_flush=1;
    assert(!dolly_maintenance_finish_verified(&lease,9,1,boot,sizeof(boot)));
    assert(dolly_fence_store_load(&s,&seen)==DOLLY_FENCE_ACTIVE);
    DollyMaintenanceLease cold;
    assert(dolly_fence_store_open(&s,&cold,f.id,f.bytes,512,2,target,&m));
    assert(!dolly_maintenance_dispatch(&cold,6,2,0,DOLLY_MAINTENANCE_READ,f.first,512,boot));
    assert(!dolly_maintenance_dispatch(&cold,6,2,0,DOLLY_MAINTENANCE_WRITE,f.first,512,boot));
    assert(dolly_maintenance_dispatch(&cold,6,2,0,DOLLY_MAINTENANCE_READ,f.first+f.length,512,boot));
    assert(dolly_maintenance_acquire_stable_disk(&cold,9,2,f.id,f.bytes,f.first,f.length));
    m.fail_flush=0;
    assert(dolly_maintenance_finish_verified(&cold,9,2,boot,sizeof(boot)));
    assert(dolly_fence_store_load(&s,&seen)==DOLLY_FENCE_EMPTY);
    assert(!m.writes);
    return 0;
}
