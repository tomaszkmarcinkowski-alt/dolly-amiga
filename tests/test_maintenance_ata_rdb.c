#include "dolly_maintenance_ata_rdb.h"
#include <assert.h>
#include <string.h>

enum { BS=512, META=16*BS };
typedef struct {
    unsigned char meta[META];
    DollyAtaControllerView view;
    unsigned views, ids, reads;
    unsigned mode;
} Fixture;
enum { NORMAL, NEW_UNIT, EPOCH_CHANGED, ID_CHANGED, CHANGED_RDB,
       READ_FAIL, SHORT_ID, CHANGED_SIZE, NO_FINAL_VIEW, SHORT_BLOCK, MISSING_WWN };

static void be32(unsigned char *p,uint32_t v)
{
    p[0]=(unsigned char)(v>>24);p[1]=(unsigned char)(v>>16);
    p[2]=(unsigned char)(v>>8);p[3]=(unsigned char)v;
}

static void seal(unsigned char *p)
{
    uint32_t sum=0;
    be32(p+4,64);be32(p+8,0);
    for(unsigned i=0;i<256;i+=4)
        sum+=((uint32_t)p[i]<<24)|((uint32_t)p[i+1]<<16)|((uint32_t)p[i+2]<<8)|p[i+3];
    be32(p+8,0u-sum);
}

static void make_part(unsigned char *p,unsigned first,unsigned last)
{
    memcpy(p,"PART",4);
    be32(p+16,DOLLY_RDB_END);be32(p+128,17);be32(p+132,128);be32(p+140,1);
    be32(p+144,1);be32(p+148,16);be32(p+164,first);be32(p+168,last);
    be32(p+192,UINT32_C(0x444f5301));seal(p);
}

static void reset(Fixture *f,unsigned mode)
{
    memset(f,0,sizeof(*f));f->mode=mode;
    f->view=(DollyAtaControllerView){9,256*BS,2,BS};
    memcpy(f->meta,"RDSK",4);be32(f->meta+16,BS);be32(f->meta+28,1);
    seal(f->meta);
    make_part(f->meta+BS,1,2);
}

static int view(void *c,DollyAtaControllerView *out)
{
    Fixture *f=c;
    *out=f->view;
    if(++f->views==2) {
        if(f->mode==EPOCH_CHANGED)++out->epoch;
        if(f->mode==NEW_UNIT)++out->unit;
        if(f->mode==CHANGED_SIZE)out->bytes-=BS;
        if(f->mode==NO_FINAL_VIEW)return 0;
    }
    return 1;
}

static size_t id_read(void *c,uint16_t *w,size_t n)
{
    Fixture *f=c;
    assert(n==256);
    ++f->ids;
    w[0]=0x0040; w[84]=w[87]=0x4100;
    w[108]=0x5001;w[109]=0x2345;w[110]=0x6789;w[111]=0xabcd;
    if(f->ids==2 && f->mode==ID_CHANGED)w[111]^=1;
    if(f->mode==MISSING_WWN)w[84]=0;
    return f->ids==2 && f->mode==SHORT_ID ? 255 : 256;
}

static DollyBlockReadResult rd(void *c,uint64_t at,void *out,size_t n)
{
    Fixture *f=c;
    assert(n==BS && at+n<=META && at%BS==0);
    ++f->reads;
    if(f->mode==READ_FAIL && f->reads==3)return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
    memcpy(out,f->meta+(size_t)at,n);
    if(f->mode==CHANGED_RDB && f->reads==18)((unsigned char *)out)[7]^=1;
    if(f->mode==SHORT_BLOCK && f->reads==18)return (DollyBlockReadResult){DOLLY_BLOCK_OK,n-1};
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,n};
}

int main(void)
{
    static Fixture f;
    static DollyAtaRdbScratch s;
    const DollyAtaReadProbe p={&f,view,id_read,rd};
    DollyAtaRdbExpected e={{9,256*BS,2,BS},UINT64_C(0x500123456789abcd),META,2*META,1};
    DollyMaintenanceOffer offer={0}, before={0};
    before.abi=41;
    reset(&f,NORMAL);
    assert(dolly_maintenance_probe_ata_rdb(&p,&e,&s,&offer)==DOLLY_ATA_RDB_OK);
    assert(f.views==2 && f.ids==2 && f.reads==32);
    assert(offer.target.epoch==9 && offer.target.extent.first==META &&
           offer.target.extent.length==2*META);
    assert(dolly_maintenance_check_offer(DOLLY_MAINTENANCE_QUALIFIED,&offer.target,&offer)
           ==DOLLY_MAINTENANCE_ADMIT_CAPABILITIES);
    assert(!dolly_maintenance_ata_rdb_reason(DOLLY_ATA_RDB_OK));
    for(unsigned i=DOLLY_ATA_RDB_INVALID_SELECTION;i<=DOLLY_ATA_RDB_PARTITION_DIFFERENT;++i)
        assert(*dolly_maintenance_ata_rdb_reason((DollyAtaRdbStatus)i));

    static const DollyAtaRdbStatus controller_failure[] = {
        DOLLY_ATA_RDB_SESSION_CHANGED,DOLLY_ATA_RDB_SESSION_CHANGED,DOLLY_ATA_RDB_WWN_DIFFERENT,
        DOLLY_ATA_RDB_METADATA_CHANGED,DOLLY_ATA_RDB_METADATA_READ_FAILED,DOLLY_ATA_RDB_IDENTIFY_READ_FAILED,
        DOLLY_ATA_RDB_SESSION_CHANGED,DOLLY_ATA_RDB_CONTROLLER_UNAVAILABLE,DOLLY_ATA_RDB_METADATA_READ_FAILED,
        DOLLY_ATA_RDB_WWN_UNVERIFIABLE
    };
    for(unsigned reason=NEW_UNIT;reason<=MISSING_WWN;++reason) {
        reset(&f,reason);offer=before;
        assert(dolly_maintenance_probe_ata_rdb(&p,&e,&s,&offer)==controller_failure[reason-NEW_UNIT]);
        assert(offer.abi==before.abi);
    }
    static const DollyAtaRdbStatus rdb_failure[] = {
        DOLLY_ATA_RDB_INVALID_RDB,DOLLY_ATA_RDB_PARTITION_DIFFERENT,DOLLY_ATA_RDB_PARTITION_DIFFERENT,
        DOLLY_ATA_RDB_INVALID_RDB,DOLLY_ATA_RDB_OVERLAPPING,DOLLY_ATA_RDB_INVALID_RDB
    };
    for(unsigned bad=0;bad<6;++bad) {
        reset(&f,NORMAL);offer=before;
        unsigned char *part=f.meta+BS;
        if(bad==0)part[8]^=0x44;
        if(bad==1)make_part(part,2,3);
        if(bad==2){be32(part+192,UINT32_C(0x444f5303));seal(part);}
        if(bad==3){be32(part+16,16);seal(part);} /* no read beyond metadata */
        if(bad==4){be32(part+16,2);seal(part);make_part(f.meta+2*BS,2,3);}
        if(bad==5)memcpy(f.meta+2*BS,"RDSK",4); /* ambiguous header */
        assert(dolly_maintenance_probe_ata_rdb(&p,&e,&s,&offer)==rdb_failure[bad]);
        assert(offer.abi==before.abi && f.reads==16);
    }
    reset(&f,NORMAL);e.unit.epoch=8;
    assert(dolly_maintenance_probe_ata_rdb(&p,&e,&s,&offer)==DOLLY_ATA_RDB_SESSION_CHANGED);
    assert(f.views==1 && f.ids==0 && f.reads==0);
    reset(&f,NORMAL);e.unit.epoch=9;e.enrolled_wwn^=1;
    assert(dolly_maintenance_probe_ata_rdb(&p,&e,&s,&offer)==DOLLY_ATA_RDB_WWN_DIFFERENT);
    assert(f.ids==1 && f.reads==0);
    reset(&f,NORMAL);e.part_block=16;
    assert(dolly_maintenance_probe_ata_rdb(&p,&e,&s,&offer)==DOLLY_ATA_RDB_INVALID_SELECTION);
    assert(!f.views && !f.ids && !f.reads);
    return 0;
}
