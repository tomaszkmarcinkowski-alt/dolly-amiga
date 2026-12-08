#include "dolly_unformat_selection.h"
#include <assert.h>
#include <string.h>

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
    /* Old date bytes are part of the name in LNFS. Even a plausible
     * DateStamp there must not affect its display ordering. */
    put(f,113,1999u);put(f,114,12u);put(f,115,543u);
    put(f,5,0u-(2u+7u+last+stamp+1080u+2999u+1999u+12u+543u));
    for(uint32_t ln=UINT32_C(0x444f5306);ln<=UINT32_C(0x444f5307);++ln) {
        const DollyUnformatDate l=dolly_unformat_ffs_display_date(f,ln,7);
        assert(l.days==1999 && l.minutes==12 && l.ticks==543);
    }
    assert(dolly_unformat_ffs_display_date(f,UINT32_C(0x444f5308),7).days<0);
    f[431]^=1;
    assert(dolly_unformat_ffs_display_date(f,UINT32_C(0x444f5306),7).days<0);
    assert(dolly_unformat_ffs_display_date(f,type,7).days<0);
}

typedef struct DraftTest { unsigned i; } DraftTest;
static int draft_node(void *ctx,const char *path,size_t len,const DollyUnformatFile *file)
{
    static const char *names[]={"Dir","Dir/A","dir/Deep","dir/Deep/B","DIR/Z","top"};
    static const uint32_t keys[]={0,7,0,8,11,45};
    DraftTest *d=ctx;
    assert(d->i<sizeof(keys)/sizeof(*keys));
    assert(strlen(names[d->i])==len && !memcmp(path,names[d->i],len));
    assert((file?file->source_block:0)==keys[d->i++]);
    return 1;
}

static void check_draft(void)
{
    DollyUnformatFile files[]={
        {"top",45,2,{0},OK}, {"Dir/A",4,9,{0},OK}, {"Dir/A",7,1,{5,0,0},OLD},
        {"dir/Deep/B",8,5,{0},OK}, {"DIR/Z",11,2,{0},OK}, {"not-picked",12,3,{0},OK}
    };
    DollyUnformatRow rows[6];
    DraftTest draft={0};
    assert(dolly_unformat_review(files,6,1,rows));
    assert(dolly_unformat_preview_choose(rows,6,0,1)==DOLLY_UNFORMAT_SELECT_OK);
    assert(dolly_unformat_choose(rows,6,2,1)==DOLLY_UNFORMAT_SELECT_OK);
    assert(dolly_unformat_choose(rows,6,3,1)==DOLLY_UNFORMAT_SELECT_OK);
    assert(dolly_unformat_choose(rows,6,5,1)==DOLLY_UNFORMAT_SELECT_OK);
    assert(dolly_unformat_draft(rows,6,draft_node,&draft) && draft.i==6);
    /* Tampered duplicate rows and duplicate sector identities fail before
     * even a read-only visitor sees any nodes. */
    draft.i=0;
    rows[1].selected=1;
    assert(!dolly_unformat_draft(rows,6,draft_node,&draft) && draft.i==0);
    rows[1].selected=0;
    files[3].source_block=7;
    assert(!dolly_unformat_draft(rows,6,draft_node,&draft) && draft.i==0);
    files[3].source_block=8;
    files[2].eligibility=HOLD;
    assert(!dolly_unformat_draft(rows,6,draft_node,&draft) && draft.i==0);
}

static void check_numbered_dirs(void)
{
    const DollyUnformatNameKind dir=DOLLY_UNFORMAT_NAME_DIRECTORY,file=DOLLY_UNFORMAT_NAME_FILE;
    DollyUnformatName n[]={
        {"Work",SIZE_MAX,64,{3000,0,0},dir,0},
        {"WORK",SIZE_MAX,65,{4000,0,0},dir,0},
        {"Work_001",SIZE_MAX,66,{0},file,0},
        {"Log",0,70,{0},dir,0},
        {"Log",1,71,{0},dir,0},
        {"Doc",3,80,{0},file,0},
        {"Doc",4,81,{0},file,0},
        {"Work",SIZE_MAX,98,{-1,0,0},dir,0},
        {"Log",1,72,{0},dir,0},
        {"Doc",4,82,{23,0,0},file,0}
    };
    assert(dolly_unformat_number_names(n,sizeof(n)/sizeof(*n),1,30));
    assert(n[1].number==2 && n[0].number==3 && n[7].number==4);
    assert(n[3].number==0 && n[4].number==1 && n[8].number==2);
    assert(!n[5].number && n[6].number==2 && n[9].number==1);
    n[6].parent=6;
    assert(!dolly_unformat_number_names(n,sizeof(n)/sizeof(*n),1,30));

    const char *x="ABCDEFGHIJKLMNOPQRSTUVWXYZ1234",*y="abcdefghijklmnopqrstuvwxyz5678";
    DollyUnformatName cut[]={
        {x,SIZE_MAX,1,{2,0,0},dir,0},{x,SIZE_MAX,2,{3,0,0},dir,0},
        {y,SIZE_MAX,3,{1,0,0},dir,0},{y,SIZE_MAX,4,{4,0,0},dir,0},
        {"abcdefghijklmnopqrstuvwxyz_001",SIZE_MAX,5,{0},file,0}
    };
    assert(dolly_unformat_number_names(cut,sizeof(cut)/sizeof(*cut),1,30));
    assert(cut[1].number==2 && cut[0].number==3);
    assert(cut[3].number==4 && cut[2].number==5);
    char alias[DOLLY_UNFORMAT_NAME_MAX+1],ln[DOLLY_UNFORMAT_NAME_MAX+1];
    memset(ln,'a',DOLLY_UNFORMAT_NAME_MAX);ln[DOLLY_UNFORMAT_NAME_MAX]=0;
    assert(dolly_unformat_ffs_name_limit(UINT32_C(0x444f5305))==30);
    assert(dolly_unformat_ffs_name_limit(UINT32_C(0x444f5307))==107);
    assert(dolly_unformat_version_name(alias,sizeof(alias),x,2,30)==30);
    assert(!strcmp(alias,"ABCDEFGHIJKLMNOPQRSTUVWXYZ_002"));
    assert(dolly_unformat_version_name(alias,sizeof(alias),ln,1000,107)==107);
    assert(!strcmp(alias+102,"_1000"));
    assert(dolly_unformat_version_name(alias,30,x,2,30)<0);
    assert(dolly_unformat_version_name(alias,sizeof(alias),ln,0,30)<0);

    unsigned char f[512]={0};
    put(f,0,2);put(f,1,7);put(f,127,2);put(f,113,4000);
    put(f,5,0u-(2u+7u+2u+4000u));
    assert(dolly_unformat_ffs_display_date(f,UINT32_C(0x444f5307),7).days<0);
    assert(dolly_unformat_ffs_directory_date(f,UINT32_C(0x444f5307),7).days==4000);
    assert(dolly_unformat_ffs_directory_date(f,UINT32_C(0x444f5307),8).days<0);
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
    check_draft();
    check_numbered_dirs();
    return 0;
}
