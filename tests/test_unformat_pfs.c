#include "dolly_unformat_pfs.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { SECTOR=512, START=16, PART_BLOCKS=128, NEIGHBOR=START+PART_BLOCKS,
       BYTES=(NEIGHBOR+128)*SECTOR };
#define PFS1 UINT32_C(0x50465301)
#define PFS3 UINT32_C(0x50465303)
typedef struct Disk {
    unsigned char bytes[BYTES];
    unsigned writes;
    int bad_write,bad_read,mutate_other;
    struct Disk *other;
} Disk;

static void put(unsigned char *p,unsigned word,uint32_t v) {
    p+=4u*word;p[0]=(unsigned char)(v>>24);p[1]=(unsigned char)(v>>16);
    p[2]=(unsigned char)(v>>8);p[3]=(unsigned char)v;
}

static uint32_t get(const unsigned char *p,unsigned word) {
    p+=4u*word;return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];
}

static void sum(unsigned char *p) {
    put(p,2,0);
    uint32_t acc=0;
    for(unsigned n=0;n<64u;++n)acc+=get(p,n);
    put(p,2,0u-acc);
}

static unsigned char *block(Disk *d,unsigned b) {return d->bytes+b*SECTOR;}

static void part(unsigned char *p,unsigned lo,unsigned hi,unsigned next,uint32_t type,char name) {
    memcpy(p,"PART",4);put(p,1,64);put(p,4,next);
    p[36]=1;p[37]=(unsigned char)name;
    put(p,32,16);put(p,33,128);put(p,35,1);put(p,36,1);put(p,37,16);
    put(p,38,2);put(p,41,lo);put(p,42,hi);put(p,48,type);sum(p);
}

static void fixture(Disk *reference,Disk *current,int super) {
    memset(reference,0,sizeof(*reference));
    unsigned char *h=block(reference,0);
    memcpy(h,"RDSK",4);put(h,1,64);put(h,4,512);put(h,7,1);
    put(h,6,UINT32_MAX);put(h,8,UINT32_MAX);put(h,9,UINT32_MAX);put(h,33,15u);
    put(h,16,BYTES/(16u*SECTOR));put(h,17,16);put(h,18,1);sum(h);
    part(block(reference,1),1u,8u,2u,PFS3,'A');
    part(block(reference,2),9u,16u,UINT32_MAX,UINT32_C(0x444f5301),'B');
    memset(block(reference,NEIGHBOR+1),0xaa,SECTOR); /* Neighbor must match exactly. */
    put(block(reference,START),0,PFS1);
    unsigned char *root=block(reference,START+2),*reserve=block(reference,START+3),
                  *ext=block(reference,START+4);
    const unsigned end=super?20u:12u,width=super?1024u:512u,idx=super?6u:5u,page=super?8u:6u;
    const unsigned ib=super?12u:8u,ab=super?14u:9u,db=super?16u:10u;
    put(root,0,PFS1);put(root,1,1u|16u|32u|(super?128u:0u));
    put(root,13,end-1u);put(root,14,2u);put(root,15,super?1u:2u);
    put(root,16,width<<16|2u);put(root,17,PART_BLOCKS-end-1u);put(root,21,PART_BLOCKS);
    put(root,22,4u);put(root,24,idx);
    memcpy(reserve,"BM",2);
    reserve[12]=super?0u:0x04u;reserve[13]=super?0x80u:0x40u;
    memcpy(ext,"EX",2);
    memcpy(block(reference,START+idx),"MI",2);put(block(reference,START+idx),3,page);
    unsigned char *bitmap=block(reference,START+page);
    memcpy(bitmap,"BM",2);memset(bitmap+12,0xff,width-12u);bitmap[12]=0x7fu;
    if(super) {
        put(ext,16,10u);memcpy(block(reference,START+10),"SB",2);
        put(block(reference,START+10),3,ib);
    } else put(root,29,ib);
    memcpy(block(reference,START+ib),"IB",2);put(block(reference,START+ib),3,ab);
    unsigned char *anode=block(reference,START+ab);
    memcpy(anode,"AB",2);
    put(anode+16+5u*12u,0,1u);put(anode+16+5u*12u,1,db);
    put(anode+16+6u*12u,0,1u);put(anode+16+6u*12u,1,end);
    unsigned char *dir=block(reference,START+db);
    memcpy(dir,"DB",2);put(dir,3,5u);
    unsigned char *entry=dir+20u;
    entry[0]=20u;entry[1]=253u;put(entry+2,0,6u);put(entry+6,0,512u);
    entry[17]=1u;entry[18]='F';
    memset(block(reference,START+end),0x6a,SECTOR);
    memcpy(current,reference,sizeof(*current));
    block(current,START+db)[20]=0;
    block(current,START+page)[12]=0xff;
    put(block(current,START+2),17,PART_BLOCKS-end);
}

static void leave_open(void *raw) {(void)raw;}
static DollyBlockReadResult read_at(void *raw,uint64_t at,void *buf,size_t n) {
    Disk *d=raw;
    if(d->bad_read)return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
    memcpy(buf,d->bytes+at,n);
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,n};
}

static int write_at(void *raw,uint64_t at,const void *buf,size_t n) {
    Disk *d=raw;
    ++d->writes;
    if(d->bad_write)return 0;
    if(d->mutate_other && d->writes==1u)block(d->other,NEIGHBOR+1)[123]^=1u;
    memcpy(d->bytes+at,buf,n);
    return 1;
}

static int flush(void *raw) {(void)raw;return 1;}
static int stop_stage(void *raw,DollyUnformatPfsStage stage,uint64_t at,uint64_t total) {
    (void)at;(void)total;return *(const DollyUnformatPfsStage *)raw!=stage;
}

static void output(const char *path,const Disk *d) {
    FILE *f=fopen(path,"wbx");
    assert(f && fwrite(d->bytes,1,sizeof(d->bytes),f)==sizeof(d->bytes) && fclose(f)==0);
}

static void local_fixture(Disk *reference,Disk *current) {
    fixture(reference,current,0);
    unsigned char *root=block(current,START+2u),*reserve=block(current,START+3u);
    put(root,13,19u);put(root,15,10u);put(root,17,PART_BLOCKS-20u);
    reserve[13]=0x7fu;reserve[14]=0xc0u;
    unsigned char *ib=block(current,START+12u),*ab=block(current,START+13u),
                  *db=block(current,START+14u);
    memset(ib,0,SECTOR);memcpy(ib,"IB",2);put(ib,3,13u);
    memcpy(ab,block(reference,START+9u),SECTOR);put(ab+16+5u*12u,1,14u);
    put(ab+16+6u*12u,1,20u);
    memcpy(db,block(reference,START+10u),SECTOR);put(db,1,5u);
    unsigned char *mi=block(current,START+18u),*data_map=block(current,START+19u);
    memcpy(mi,"MI",2);put(mi,3,19u);
    memcpy(data_map,block(reference,START+6u),SECTOR);
    memset(block(current,START+20u),0x6a,SECTOR);
}

static int cancel_preview(void *context,DollyPfsAuditLevel level,uint32_t block,const char *line) {
    (void)context;(void)block;(void)line;
    return level!=DOLLY_PFS_AUDIT_POLL;
}

static int mixed_selection(const char *quick,const char *full) {
    enum { BASE=512, SIZE=8650752, LENGTH=8388608, ROOT=514, AB=538, DB=546, BM=548 };
    DollyBlockSource *input=NULL,*oracle=NULL,*view=NULL;
    assert(dolly_block_open_file(quick,&input)==DOLLY_BLOCK_OK &&
           dolly_block_open_file(full,&oracle)==DOLLY_BLOCK_OK &&
           dolly_block_size(input)==SIZE && dolly_block_size(oracle)==SIZE);
    DollyPfsUnformatReview *r=malloc(sizeof(*r));
    assert(r);
    const char *path[]={"Ref/ZeroBin","Ref/Ref.bin"};
    const uint32_t node[]={9u,7u};
    assert(!dolly_pfs3_unformat_preview_omit(input,BASE*SECTOR,LENGTH,node[0],"ZeroBin",
            NULL,NULL,&view,r) && !view && !r->count);
    assert(!dolly_pfs3_unformat_preview_omit(input,BASE*SECTOR,LENGTH,node[1]+1u,path[1],
            NULL,NULL,&view,r) && !view && !r->count);
    assert(!dolly_pfs3_unformat_preview_omit(input,BASE*SECTOR,LENGTH,node[0],path[0],
            cancel_preview,NULL,&view,r) && !view && !r->count);
    for(unsigned omit=0;omit<2u;++omit) {
        assert(dolly_pfs3_unformat_preview_omit(input,BASE*SECTOR,LENGTH,node[omit],path[omit],
               NULL,NULL,&view,r) && view && r->count==2u && !r->omitted);
        assert(!strcmp(r->rows[0].path,"Ref") && r->rows[0].kind==DOLLY_PFS_UNFORMAT_DRAWER &&
               !strcmp(r->rows[1].path,path[1u-omit]) &&
               r->rows[1].bytes==(omit?0u:24576u));
        for(unsigned b=0;b<SIZE/SECTOR;++b) {
            unsigned char have[SECTOR],want[SECTOR];
            assert(dolly_block_read(view,b*SECTOR,have,SECTOR).status==DOLLY_BLOCK_OK &&
                   dolly_block_read(oracle,b*SECTOR,want,SECTOR).status==DOLLY_BLOCK_OK);
            if(b==AB) {
                memset(want+16u+12u*node[omit],0,12u);
                if(omit)memset(want+16u+12u*8u,0,12u);
            } else if(b==DB) {
                const unsigned ofs=omit?20u:48u;
                assert(want[ofs]==28u);
                if(omit)memcpy(want+20u,want+48u,28u);
                memset(want+48u,0,28u);
            } else if(omit && b==ROOT)put(want,17u,get(want,17u)+48u);
            else if(omit && b==BM) {
                const unsigned start[]={0u,1250u-898u};
                for(unsigned run=0;run<2u;++run)
                    for(unsigned k=start[run];k<start[run]+24u;++k) {
                        assert(!(want[12u+k/8u]&(128u>>(k%8u))));
                        want[12u+k/8u]|=(unsigned char)(128u>>(k%8u));
                    }
            }
            assert(!memcmp(have,want,sizeof(want)));
        }
        dolly_block_close(view);view=NULL;
    }
    free(r);dolly_block_close(oracle);dolly_block_close(input);
    puts("PFS/3 selective preview: empty or fragmented file omitted, exact metadata, no writes.");
    return 0;
}

static int multiple_selection(const char *quick,const char *expected) {
    enum { START=512*SECTOR, LENGTH=8388608 };
    DollyBlockSource *input=NULL,*oracle=NULL,*view=NULL;
    assert(dolly_block_open_file(quick,&input)==DOLLY_BLOCK_OK &&
           dolly_block_open_file(expected,&oracle)==DOLLY_BLOCK_OK);
    DollyPfsUnformatReview *r=malloc(sizeof(*r));
    assert(r);
    const DollyPfsUnformatOmission omit[]={{7u,"Ref/Ref.bin"},{9u,"Ref/ZeroBin"},{10u,"Ref/KeepBin"}};
    const DollyPfsUnformatOmission reversed[]={omit[1],omit[0]};
    const DollyPfsUnformatOmission duplicate[]={omit[0],omit[0]};
    const DollyPfsUnformatOmission bad[]={omit[0],{9u,"Ref/KeepBin"}};
    assert(!dolly_pfs3_unformat_preview_omit_many(input,START,LENGTH,duplicate,2u,
            NULL,NULL,&view,r) && !view && !r->count);
    assert(!dolly_pfs3_unformat_preview_omit_many(input,START,LENGTH,bad,2u,
            NULL,NULL,&view,r) && !view && !r->count);
    assert(!dolly_pfs3_unformat_preview_omit_many(input,START,LENGTH,omit,3u,
            NULL,NULL,&view,r) && !view && !r->count);
    assert(!dolly_pfs3_unformat_preview_omit_many(input,START,LENGTH,omit,2u,
            cancel_preview,NULL,&view,r) && !view && !r->count);
    for(unsigned i=0;i<2u;++i) {
        assert(dolly_pfs3_unformat_preview_omit_many(input,START,LENGTH,i?reversed:omit,2u,
                NULL,NULL,&view,r) && view && r->count==2u && !r->omitted);
        assert(r->rows[0].kind==DOLLY_PFS_UNFORMAT_DRAWER &&
               !strcmp(r->rows[1].path,omit[2].path) && !r->rows[1].bytes);
        const uint64_t bytes=dolly_block_size(input);
        assert(bytes==dolly_block_size(oracle));
        for(uint64_t at=0;at<bytes;at+=SECTOR) {
            unsigned char have[SECTOR],want[SECTOR];
            assert(dolly_block_read(view,at,have,sizeof(have)).status==DOLLY_BLOCK_OK &&
                   dolly_block_read(oracle,at,want,sizeof(want)).status==DOLLY_BLOCK_OK &&
                   !memcmp(have,want,sizeof(have)));
        }
        dolly_block_close(view);view=NULL;
    }
    free(r);dolly_block_close(oracle);dolly_block_close(input);
    puts("PFS/3 multi-omit: either order yields the exact same audited overlay.");
    return 0;
}

int main(int argc,char **argv) {
    if(argc==4 && !strcmp(argv[1],"--preview-omit-many"))return multiple_selection(argv[2],argv[3]);
    if(argc==4 && !strcmp(argv[1],"--preview-omit"))return mixed_selection(argv[2],argv[3]);
    Disk *current=calloc(1,sizeof(*current)),*reference=calloc(1,sizeof(*reference)),
         *staged=calloc(1,sizeof(*staged));
    assert(current && reference && staged);
    if(argc==3) {
        fixture(reference,current,0);output(argv[1],current);output(argv[2],reference);
        free(current);free(reference);free(staged);return 0;
    }
    if(argc==4 && !strcmp(argv[1],"--local")) {
        local_fixture(reference,current);
        /* Independent oracle: rebuild the two sectors for this exact fixture. */
        memcpy(staged->bytes,current->bytes,BYTES);
        unsigned char *root=block(staged,START+2u),*map=block(staged,START+3u);
        put(root,2,6u);put(root,15,10u);put(root,17,107u);put(root,24,18u);put(root,29,12u);
        /* Used slots in the replacement: 0,1 (root), 2 (EX), 10–12, 16,17. */
        map[12]=0x1fu;map[13]=0xc7u;map[14]=0u;
        output(argv[2],current);output(argv[3],staged);
        free(current);free(reference);free(staged);return 0;
    }
    assert(argc==1);
    DollyBlockSource *live=NULL,*ref=NULL;
    assert(dolly_block_open_backend(BYTES,read_at,leave_open,current,&live)==DOLLY_BLOCK_OK);
    assert(dolly_block_open_backend(BYTES,read_at,leave_open,reference,&ref)==DOLLY_BLOCK_OK);
    const DollyUnformatPfsScratch scratch={staged,write_at,flush,read_at};
    for(int super=0;super<=1;++super) {
        fixture(reference,current,super);
        DollyUnformatPfsPlan p,other;
        assert(dolly_unformat_pfs_probe(live,ref,0u,NULL,NULL,&p)==DOLLY_UNFORMAT_PFS_REFUSED);
        assert(dolly_unformat_pfs_probe(live,ref,2u,NULL,NULL,&p)==DOLLY_UNFORMAT_PFS_REFUSED);
        assert(dolly_unformat_pfs_probe(live,ref,1u,NULL,NULL,&p)==DOLLY_UNFORMAT_PFS_READY);
        assert(p.scope.changed_metadata==3u && p.scope.reference_entries==1u);
        assert(dolly_unformat_pfs_stage(live,ref,&p,&scratch,NULL,NULL)==DOLLY_UNFORMAT_PFS_READY);
        assert(!memcmp(staged->bytes,reference->bytes,BYTES) &&
               !memcmp(staged->bytes+NEIGHBOR*SECTOR,current->bytes+NEIGHBOR*SECTOR,
                       BYTES-NEIGHBOR*SECTOR));
        block(current,NEIGHBOR+1)[1]^=1u;
        assert(dolly_unformat_pfs_probe(live,ref,1u,NULL,NULL,&other)==DOLLY_UNFORMAT_PFS_REFUSED);
        block(current,NEIGHBOR+1)[1]^=1u;
        block(current,START+(super?20u:12u))[1]^=1u;
        assert(dolly_unformat_pfs_probe(live,ref,1u,NULL,NULL,&other)==DOLLY_UNFORMAT_PFS_REFUSED);
        block(current,START+(super?20u:12u))[1]^=1u;
        block(current,START)[4]^=1u;
        assert(dolly_unformat_pfs_probe(live,ref,1u,NULL,NULL,&other)==DOLLY_UNFORMAT_PFS_REFUSED);
        block(current,START)[4]^=1u;
        block(current,1)[37]='X';sum(block(current,1)); /* RDB changed */
        assert(dolly_unformat_pfs_probe(live,ref,1u,NULL,NULL,&other)==DOLLY_UNFORMAT_PFS_REFUSED);
        block(current,1)[37]='A';sum(block(current,1));

        staged->writes=0;other=p;other.reference_crc^=1u;
        assert(dolly_unformat_pfs_stage(live,ref,&other,&scratch,NULL,NULL)==DOLLY_UNFORMAT_PFS_REFUSED);
        assert(!staged->writes);
        DollyUnformatPfsStage cancel=DOLLY_UNFORMAT_PFS_COPY;
        assert(dolly_unformat_pfs_stage(live,ref,&p,&scratch,stop_stage,&cancel)==DOLLY_UNFORMAT_PFS_STOPPED);
        assert(!staged->writes);
        staged->bad_write=1;
        assert(dolly_unformat_pfs_stage(live,ref,&p,&scratch,NULL,NULL)==DOLLY_UNFORMAT_PFS_STAGE_ERROR);
        staged->bad_write=0;staged->bad_read=1;
        assert(dolly_unformat_pfs_stage(live,ref,&p,&scratch,NULL,NULL)==DOLLY_UNFORMAT_PFS_STAGE_ERROR);
        staged->bad_read=0;staged->mutate_other=1;staged->other=current;staged->writes=0;
        assert(dolly_unformat_pfs_stage(live,ref,&p,&scratch,NULL,NULL)==DOLLY_UNFORMAT_PFS_STAGE_ERROR);
        staged->mutate_other=0;block(current,NEIGHBOR+1)[123]^=1u;
        assert(dolly_unformat_pfs_probe(live,ref,1u,NULL,NULL,&other)==DOLLY_UNFORMAT_PFS_READY &&
               other.current_crc==p.current_crc && other.reference_crc==p.reference_crc);
    }
    /* Model a new empty root whose free reserved area still contains an
     * independent, detached IB -> AB -> nonempty DB chain. */
    fixture(reference,current,0);
    unsigned char *root=block(current,START+2u),*reserve=block(current,START+3u);
    put(root,13,19u);put(root,15,10u);put(root,17,PART_BLOCKS-20u);
    reserve[13]=0x7fu;reserve[14]=0xc0u;
    unsigned char *ib=block(current,START+12u),*ab=block(current,START+13u),
                  *db=block(current,START+14u);
    memset(ib,0,SECTOR);memcpy(ib,"IB",2);put(ib,3,13u);
    memcpy(ab,block(reference,START+9u),SECTOR);put(ab+16+5u*12u,1,14u);
    memcpy(db,block(reference,START+10u),SECTOR);put(db,1,5u);
    DollyPfsUnformatSurvey survey;
    unsigned selected=0;
    assert(dolly_unformat_pfs_survey(live,0u,NULL,NULL,&selected,&survey)==DOLLY_UNFORMAT_PFS_REFUSED);
    assert(dolly_unformat_pfs_survey(live,2u,NULL,NULL,&selected,&survey)==DOLLY_UNFORMAT_PFS_REFUSED);
    assert(dolly_unformat_pfs_survey(ref,1u,NULL,NULL,&selected,&survey)==DOLLY_UNFORMAT_PFS_REFUSED);
    assert(dolly_unformat_pfs_survey(live,1u,NULL,NULL,&selected,&survey)==DOLLY_UNFORMAT_PFS_READY);
    assert(selected==1u && survey.detached_roots==1u && survey.indexed_roots==1u &&
           survey.broken_root_indexes==0u && survey.index_sector==12u &&
           survey.anode_sector==13u && survey.root_sector==14u && survey.root_datestamp==5u);
    put(ab+16+6u*12u,1,20u);
    unsigned char *mi=block(current,START+18u),*data_map=block(current,START+19u);
    memcpy(mi,"MI",2);put(mi,3,19u);
    memcpy(data_map,block(reference,START+6u),SECTOR);
    assert(dolly_unformat_pfs_survey(live,1u,NULL,NULL,&selected,&survey)==DOLLY_UNFORMAT_PFS_READY);
    assert(survey.candidate_bitmaps==1u && survey.matching_bitmaps==1u &&
           survey.corroborated_entries==1u && survey.bitmap_sector==18u);
    DollyBlockSource *projected=NULL;
    memcpy(staged->bytes,current->bytes,BYTES);
    assert(dolly_unformat_pfs_open_candidate(live,0u,NULL,NULL,&selected,&projected)==
           DOLLY_UNFORMAT_PFS_REFUSED && !projected);
    assert(dolly_unformat_pfs_open_candidate(live,1u,NULL,NULL,&selected,&projected)==
           DOLLY_UNFORMAT_PFS_READY && projected && selected==1u);
    assert(dolly_block_size(projected)==BYTES && !memcmp(current->bytes,staged->bytes,BYTES));
    assert(dolly_pfs3_audit(projected,START*SECTOR,PART_BLOCKS*SECTOR,NULL,NULL));
    unsigned char cross[3u*SECTOR+2u];
    const unsigned at=(START+2u)*SECTOR-1u;
    assert(dolly_block_read(projected,at,cross,sizeof(cross)).status==DOLLY_BLOCK_OK);
    assert(cross[0]==current->bytes[at] && cross[3u*SECTOR+1u]==current->bytes[at+3u*SECTOR+1u] &&
           get(cross+1u,24)==18u && get(cross+1u,29)==12u &&
           get(cross+1u,17)==PART_BLOCKS-21u && get(cross+1u,2)>5u);
    for(unsigned b=0;b<BYTES/SECTOR;++b) {
        if(b==START+2u || b==START+3u)continue;
        assert(dolly_block_read(projected,b*SECTOR,cross,SECTOR).status==DOLLY_BLOCK_OK &&
               !memcmp(cross,block(current,b),SECTOR));
    }
    dolly_block_close(projected);projected=NULL;
    data_map[12]=0xff; /* A live file extent cannot be marked free in this bitmap. */
    assert(dolly_unformat_pfs_survey(live,1u,NULL,NULL,&selected,&survey)==DOLLY_UNFORMAT_PFS_READY);
    assert(survey.candidate_bitmaps==1u && !survey.matching_bitmaps);
    data_map[12]=0x3f; /* Unknown allocated blocks must not be silently accepted. */
    assert(dolly_unformat_pfs_survey(live,1u,NULL,NULL,&selected,&survey)==DOLLY_UNFORMAT_PFS_READY);
    assert(!survey.matching_bitmaps);
    data_map[12]=0x7f;
    memcpy(block(current,START+11u),mi,SECTOR); /* Two equally compatible indexes. */
    assert(dolly_unformat_pfs_survey(live,1u,NULL,NULL,&selected,&survey)==DOLLY_UNFORMAT_PFS_READY);
    assert(survey.matching_bitmaps==2u && !survey.bitmap_sector && !survey.corroborated_entries);
    assert(dolly_unformat_pfs_open_candidate(live,1u,NULL,NULL,&selected,&projected)==
           DOLLY_UNFORMAT_PFS_REFUSED && !projected);
    memset(block(current,START+11u),0,SECTOR);
    memcpy(ab,"EX",2);
    assert(dolly_unformat_pfs_survey(live,1u,NULL,NULL,&selected,&survey)==DOLLY_UNFORMAT_PFS_READY);
    assert(survey.detached_roots==1u && !survey.indexed_roots && survey.broken_root_indexes==1u);
    memcpy(ab,"AB",2);
    memcpy(block(current,START+15u),ab,SECTOR);put(block(current,START+15u)+16+5u*12u,1,17u);
    memcpy(block(current,START+16u),ib,SECTOR);put(block(current,START+16u),3,15u);
    memcpy(block(current,START+17u),db,SECTOR);put(block(current,START+17u),1,9000u);
    assert(dolly_unformat_pfs_survey(live,1u,NULL,NULL,&selected,&survey)==DOLLY_UNFORMAT_PFS_READY);
    assert(survey.detached_roots==2u && survey.indexed_roots==2u &&
           !survey.root_sector && !survey.root_datestamp);
    const DollyUnformatPfsStage stopped_at=DOLLY_UNFORMAT_PFS_PROVE;
    assert(dolly_unformat_pfs_survey(live,1u,stop_stage,(void *)&stopped_at,&selected,&survey)==
           DOLLY_UNFORMAT_PFS_STOPPED);
    assert(!selected && !survey.indexed_roots && !current->writes);
    dolly_block_close(live);dolly_block_close(ref);free(current);free(reference);free(staged);
    puts("PFS/3 Unformat staging proof and refusal cases passed.");
    return 0;
}
