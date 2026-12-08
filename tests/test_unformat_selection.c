#include "dolly_unformat_selection.h"
#include <assert.h>

#define OK DOLLY_UNFORMAT_REBUILD_ELIGIBLE
#define HOLD DOLLY_UNFORMAT_UNVERIFIED
#define OLD DOLLY_UNFORMAT_EXPORT_ONLY

static void put(unsigned char *p,unsigned n,uint32_t v) {
    p+=4u*n;p[0]=(unsigned char)(v>>24);p[1]=(unsigned char)(v>>16);
    p[2]=(unsigned char)(v>>8);p[3]=(unsigned char)v;
}

static void check_date(void) {
    unsigned char f[512]={0};
    const uint32_t type=UINT32_C(0x444f5304),last=UINT32_MAX-2u,stamp=3642u;
    put(f,0,2);put(f,1,7);put(f,127,last);
    put(f,105,stamp);put(f,106,1080u);put(f,107,2999u);
    put(f,5,0u-(2u+7u+last+stamp+1080u+2999u));
    const DollyUnformatDate d=dolly_unformat_ffs_display_date(f,type,7);
    assert(d.days==3642 && d.minutes==1080 && d.ticks==2999);
    assert(dolly_unformat_ffs_display_date(f,type,8).days<0);
    assert(dolly_unformat_ffs_display_date(f,UINT32_C(0x444f5307),7).days<0);
    f[431]^=1;
    assert(dolly_unformat_ffs_display_date(f,type,7).days<0);
}

int main(void)
{
    const DollyUnformatFile files[]={
        {"Work/Log",214,20,{2000,12,30},OK},
        {"WORK/log",107,21,{2000,12,30},OK},
        {"work/log",11,15,{-1,0,0},HOLD},
        {"Work",12,0,{2000,20,0},OK},
        {"WORK/LOG",179,23,{2001,3,7},OLD},
        {"Other/Log",87,4,{2002,1,1},OK},
        {"work/log.txt",19,12,{2001,1,11},OK},
        {"Work/LOg",1,15,{5000,1500,0},DOLLY_UNFORMAT_OVERWRITTEN},
    };
    DollyUnformatRow rows[8];
    assert(dolly_unformat_review(files,8,1,rows));
    assert(rows[0].input_index==5 && rows[0].versions==1);
    assert(rows[1].input_index==3 && rows[1].versions==1);
    assert(rows[2].input_index==4 && rows[2].version==1 && rows[2].versions==5);
    assert(rows[3].input_index==1 && rows[3].version==2);
    assert(rows[4].input_index==0 && rows[4].version==3);
    assert(rows[5].input_index==7 && rows[5].version==4);
    assert(rows[6].input_index==2 && rows[6].version==5);
    assert(rows[7].input_index==6 && rows[7].versions==1);
    assert(dolly_unformat_choose(rows,8,2,1)==DOLLY_UNFORMAT_SELECT_REFUSED);
    assert(dolly_unformat_preview_choose(rows,8,2,1)==DOLLY_UNFORMAT_SELECT_OK);
    assert(dolly_unformat_preview_choose(rows,8,2,0)==DOLLY_UNFORMAT_SELECT_OK);
    assert(dolly_unformat_choose(rows,8,3,1)==DOLLY_UNFORMAT_SELECT_OK);
    assert(dolly_unformat_choose(rows,8,1,1)==DOLLY_UNFORMAT_SELECT_COLLISION);
    assert(dolly_unformat_choose(rows,8,4,1)==DOLLY_UNFORMAT_SELECT_COLLISION);
    assert(dolly_unformat_choose(rows,8,5,1)==DOLLY_UNFORMAT_SELECT_REFUSED);
    assert(dolly_unformat_choose(rows,8,6,1)==DOLLY_UNFORMAT_SELECT_REFUSED);
    assert(dolly_unformat_choose(rows,8,7,1)==DOLLY_UNFORMAT_SELECT_OK);
    assert(dolly_unformat_choose(rows,8,3,0)==DOLLY_UNFORMAT_SELECT_OK);
    assert(dolly_unformat_choose(rows,8,4,1)==DOLLY_UNFORMAT_SELECT_OK && rows[4].version==3);
    const DollyUnformatFile intl[]={{"\304/x",1,0,{0},OK},{"\344/x",2,0,{0},OK}};
    assert(dolly_unformat_review(intl,2,1,rows) && rows[0].versions==2);
    assert(dolly_unformat_review(intl,2,0,rows) && rows[0].versions==1);
    const DollyUnformatFile invalid[]={{"a/../b",1,0,{0},OK}};
    assert(!dolly_unformat_review(invalid,1,0,rows));
    assert(dolly_unformat_review(0,0,0,0));
    check_date();
    return 0;
}
