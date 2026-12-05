#include "dolly_ofs_ffs.h"
#include "dolly_ffs_findings.h"
#include "dolly_clone_names.h"
#include <assert.h>
#include <string.h>

static int record_relocation(void *context,const char *title,const char *details) {
    unsigned *count=context;
    assert(!strcmp(title,"FFS bitmap move"));
    assert(strstr(details,"Bitmap pages: 1. Extension blocks: 1."));
    assert(strstr(details,"2 to 3"));
    return ++*count==1u;
}

static int record_preview(void *context,const char *title,const char *details) {
    unsigned *found=context;
    if(!strcmp(title,"FFS bitmap analysis")) {
        assert(strstr(details,"Filesystem block: 512 B."));
        assert(strstr(details,"MiB"));
        *found|=1u;
    } else if(!strcmp(title,"FFS bitmap relocation plan")) {
        assert(strstr(details,"First and last proposed slots: 2 and 3."));
        *found|=2u;
    } else if(!strcmp(title,"FFS shrink metadata preview")) {
        assert(strstr(details,"Boot pointer updated in memory."));
        *found|=4u;
    }
    return 1;
}

enum { BLOCKS=103000, BYTES=512, COVERAGE=4064, PAGES=26 };
static const uint64_t start=UINT64_C(0x100010000);
static int damage;
static int far_extension;
static int far_bitmap_page;
static int full_bitmap;
static int sparse_fixture;
static int root_entries;
static int empty_boot_payload;
static int variant_damage;
static void put(unsigned char *b,unsigned i,uint32_t x) {
    b+=i*4u;
    b[0]=(unsigned char)(x>>24); b[1]=(unsigned char)(x>>16);
    b[2]=(unsigned char)(x>>8); b[3]=(unsigned char)x;
}
static void mark(unsigned char *b,uint32_t page,uint32_t key) {
    uint32_t relative=key-2u;
    if(relative/COVERAGE==page) {
        uint32_t bit=relative%COVERAGE;
        b[4u+(bit/32u)*4u+3u-(bit%32u)/8u]&=
            (unsigned char)~(1u<<(bit%8u));
    }
}
static void seal_block(unsigned char *b,unsigned words,unsigned checksum) {
    uint32_t sum=0;
    unsigned i;
    for(i=0;i<words;++i) {
        const unsigned char *p=b+i*4u;
        sum+=((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];
    }
    put(b,checksum,0u-sum);
}
static void seal(unsigned char *b,unsigned checksum) { seal_block(b,128u,checksum); }
static uint32_t boot_dos_type=0x444f5303;
static DollyBlockReadResult read_fixture(void *context,uint64_t off,void *data,size_t bytes) {
    unsigned char *b=data;
    uint32_t block=(uint32_t)((off-start)/BYTES),i;
    uint32_t extension=far_extension?102900u:(damage==6?51501u:500u);
    uint32_t far_index=far_bitmap_page==2?24u:25u;
    uint32_t last_bitmap=far_bitmap_page==1?102901u:125u;
    (void)context;
    assert(bytes==BYTES && off>=start && (off-start)%BYTES==0);
    memset(b,0,bytes);
    if(block==0) {
        put(b,0,boot_dos_type);
        put(b,2,51500);
    } else if(block==1) {
        if(!empty_boot_payload)b[bytes-1u]=0x34;
    } else if(block==51500) {
        put(b,0,2);put(b,127,1);
        if(root_entries)put(b,6,32u);
        if(root_entries==3)put(b,7,33u);
        put(b,78,damage==1?0:UINT32_MAX);
        for(i=0;i<25;++i)put(b,79+i,far_bitmap_page && i==far_index?102901u:100+i);
        if(damage!=7)put(b,104,extension);
        if(boot_dos_type==0x444f5305u && variant_damage!=1)put(b,126,34u);
        if(boot_dos_type==0x444f5307u) {
            put(b,124,variant_damage==1?0u:boot_dos_type);
            if(variant_damage==2)put(b,117,1u);
        }
        seal(b,5);
    } else if(root_entries && (block==32u || block==33u)) {
        put(b,0,2u);
        put(b,1,block);
        put(b,124,block==32u ? 33u : (root_entries==2 ? 32u : 0u));
        put(b,125,root_entries==4 ? 123u : 51500u);
        put(b,127,block==32u ? 2u : UINT32_MAX-2u);
        if(boot_dos_type==0x444f5307u && block==32u) {
            b[328]=70u;
            memset(b+329,'L',70);
            put(b,110,34u);
        }
        seal(b,5);
    } else if(boot_dos_type==0x444f5305u && (block==34u || block==35u)) {
        put(b,0,33u);
        put(b,1,block);
        put(b,2,variant_damage==2?123u:51500u);
        put(b,3,1u);
        put(b,4,block==34u?35u:variant_damage==3?34u:0u);
        put(b,6,block-2u);
        b[47]=4u;
        memcpy(b+48,"Name",4);
        seal(b,5);
        if(variant_damage==4)b[48]^=1;
    } else if(boot_dos_type==0x444f5307u && block==34u) {
        put(b,0,64u);
        put(b,1,block);
        put(b,2,32u);
        b[24]=7u;
        memcpy(b+25,"comment",7);
        seal(b,5);
    } else if(block==extension) {
        put(b,0,damage==2?100:last_bitmap);
        if(damage==3)put(b,127,500);
    } else if((block>=100 && block<100u+PAGES) || (far_bitmap_page && block==102901u)) {
        uint32_t page=block==102901u ? far_index : block-100u;
        memset(b+4,255,bytes-4);
        if(damage!=4)mark(b,page,51500);
        if(damage!=7)mark(b,page,extension);
        for(i=0;i<(damage==7?25u:PAGES);++i)mark(b,page,far_bitmap_page && i==far_index?102901u:100u+i);
        mark(b,page,32);if(root_entries!=5)mark(b,page,33);
        if(boot_dos_type==0x444f5305u || boot_dos_type==0x444f5307u)mark(b,page,34u);
        if(boot_dos_type==0x444f5305u && variant_damage!=5)mark(b,page,35u);
        if(damage!=8) { mark(b,page,102991);mark(b,page,102999); }
        if(full_bitmap)memset(b+4,0,bytes-4);
        seal(b,0);
        if(damage==5 && page==25)b[31]^=1;
    } else if(!sparse_fixture)return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,bytes};
}
static int is_free(const unsigned char *page,uint32_t index,uint32_t block) {
    uint32_t bit=block-2u-index*COVERAGE;
    assert(bit<COVERAGE);
    return (page[4u+(bit/32u)*4u+3u-(bit%32u)/8u]&(1u<<(bit%8u)))!=0;
}

static void test_root_children(DollyBlockSource *source,uint64_t length) {
    DollyFfsReport report;
    static const char *const errors[]={"Cyclic", "Duplicate", "Invalid", "free block"};
    root_entries=1;
    assert(!dolly_ffs_analyze(source,start,length,BYTES,2,0x444f5303,length*2u,&report));
    assert(report.grow_root_children==2u);
    assert(report.grow_boot_payload==DOLLY_FFS_BOOT_NONZERO);
    empty_boot_payload=1;
    assert(!dolly_ffs_analyze(source,start,length,BYTES,2,0x444f5303,length*2u,&report));
    assert(report.grow_boot_payload==DOLLY_FFS_BOOT_EMPTY);
    empty_boot_payload=0;
    for(root_entries=2;root_entries<=5;++root_entries) {
        const char *error=dolly_ffs_analyze(source,start,length,BYTES,2,0x444f5303,
                                           length*2u,&report);
        assert(error && strstr(error,errors[root_entries-2]));
    }
    root_entries=0;
}

static void test_boot_growth(void) {
    DollyFfsReport report={
        .blocks=100u,.target_blocks=200u,.grow_root_block=100u,
        .grow_root_placement=DOLLY_FFS_ROOT_NEW_SPACE,
        .block_bytes=512u,.reserved_blocks=2u,.dos_type=0x444f5303u
    };
    unsigned char boot[1024]={0},preview[1024];
    put(boot,0,report.dos_type);
    put(boot,2,50u);
    put(boot,255,0xffffffffu);
    put(boot,1,0xbbb0acca); /* Complement of DOS/3 + 50 with end-around carry. */
    assert(dolly_ffs_grow_boot_preview(&report,boot,preview));
    put(boot,2,100u);
    put(boot,1,0xbbb0ac98);
    assert(!memcmp(boot,preview,sizeof(boot)));

    put(boot,1,0);
    put(boot,2,50u);
    assert(dolly_ffs_grow_boot_preview(&report,boot,boot));
    assert(!memcmp(boot+4,"\0\0\0\0\0\0\0\144",8));
    assert(boot[1023]==0xffu);
    report.grow_root_block=200u;
    assert(!dolly_ffs_grow_boot_preview(&report,boot,preview));
}

static void test_extension_growth(DollyBlockSource *source,uint64_t length) {
    DollyFfsReport r;
    unsigned char original[BYTES],preview[BYTES],expected[BYTES]={0};
    uint64_t position;
    unsigned i;
    assert(!dolly_ffs_analyze(source,start,length,BYTES,2,0x444f5303,
                              (UINT64_C(152)*COVERAGE+3u)*BYTES,&r));
    assert(r.grow_preview_bitmap_pages==1u+r.grow_bitmap_pages);
    assert(r.grow_preview_used==r.used+129u);
    assert(r.grow_preview_free+r.grow_preview_used==r.target_blocks);
    uint32_t root_page=(uint32_t)((r.grow_root_block-2u)/COVERAGE);
    assert(root_page>25u && root_page<151u);
    assert(dolly_ffs_grow_bitmap_page(&r,root_page,NULL,preview));
    assert(!is_free(preview,root_page,(uint32_t)r.grow_root_block));
    assert(is_free(preview,root_page,(uint32_t)r.grow_root_block+1u));
    assert(dolly_block_read(source,start+500u*BYTES,original,BYTES).status==DOLLY_BLOCK_OK);
    put(expected,0,125);
    for(i=1;i<127u;++i) {
        assert(dolly_ffs_grow_metadata_block(&r,0,i-1u,&position));
        put(expected,i,(uint32_t)position);
    }
    assert(dolly_ffs_grow_metadata_block(&r,1,0,&position));
    put(expected,127,(uint32_t)position);
    assert(dolly_ffs_grow_extension_preview(&r,0,original,original));
    assert(!memcmp(original,expected,BYTES));
    memset(expected,0,sizeof(expected));
    assert(dolly_ffs_grow_metadata_block(&r,0,126,&position));
    put(expected,0,(uint32_t)position);
    assert(dolly_ffs_grow_extension_preview(&r,1,NULL,preview));
    assert(!memcmp(preview,expected,BYTES));
    assert(!dolly_ffs_grow_extension_preview(&r,0,NULL,preview));
    assert(!dolly_ffs_grow_extension_preview(&r,2,NULL,preview));
    /* Exercise two new extension links, including one between new blocks. */
    assert(!dolly_ffs_analyze(source,start,length,BYTES,2,0x444f5303,
                              (UINT64_C(279)*COVERAGE+3u)*BYTES,&r));
    assert(r.grow_bitmap_extensions==2u);
    assert(dolly_ffs_grow_extension_preview(&r,1,NULL,preview));
    assert(dolly_ffs_grow_metadata_block(&r,1,1,&position));
    put(expected,127,(uint32_t)position);
    assert(!memcmp(preview+127u*4u,expected+127u*4u,4));
    assert(dolly_ffs_grow_extension_preview(&r,2,NULL,preview));
}

static void test_bitmap_growth(DollyBlockSource *source,uint64_t length) {
    DollyFfsReport r;
    unsigned char original[BYTES],page[BYTES],checksum[BYTES];
    uint64_t last_metadata;
    uint32_t page_index;
    assert(!dolly_ffs_analyze(source,start,length,BYTES,2,0x444f5303,length*2u,&r));
    assert(dolly_block_read(source,start+125u*BYTES,original,BYTES).status==DOLLY_BLOCK_OK);
    assert(dolly_ffs_grow_bitmap_page(&r,25,original,page));
    assert(!is_free(page,25,102999) && !is_free(page,25,103000) &&
           !is_free(page,25,103001));
    assert(dolly_ffs_grow_metadata_block(&r,0,r.grow_bitmap_pages-1u,&last_metadata));
    assert(is_free(page,25,(uint32_t)last_metadata+1u));
    memcpy(checksum,page,sizeof(checksum));
    put(checksum,0,0);
    seal(checksum,0);
    assert(!memcmp(checksum,page,sizeof(page)));
    assert(dolly_ffs_grow_bitmap_page(&r,25,original,original));
    assert(!memcmp(original,page,sizeof(page)));

    assert(dolly_block_read(source,start+r.root_block*BYTES,original,BYTES).status==DOLLY_BLOCK_OK);
    assert(dolly_ffs_grow_root_preview(&r,original,page));
    assert(!memcmp(page+79u*4u,original+79u*4u,26u*4u));
    assert(!memcmp(page+78u*4u,"\0\0\0\0",4));
    memcpy(checksum,page,sizeof(checksum));
    put(checksum,5,0);
    seal(checksum,5);
    assert(!memcmp(checksum,page,sizeof(page)));
    assert(dolly_ffs_grow_root_preview(&r,original,original));
    assert(!memcmp(original,page,sizeof(page)));

    page_index=(uint32_t)((r.target_blocks-3u)/COVERAGE);
    assert(dolly_ffs_grow_bitmap_page(&r,page_index,NULL,page));
    assert(is_free(page,page_index,(uint32_t)r.target_blocks-1u));
    assert(!is_free(page,page_index,(uint32_t)r.target_blocks));
    assert(!dolly_ffs_grow_bitmap_page(&r,page_index+1u,NULL,page));

    assert(!dolly_ffs_analyze(source,start,length,BYTES,2,0x444f5303,length+BYTES,&r));
    page_index=(uint32_t)((r.grow_root_block-2u)/COVERAGE);
    assert(dolly_block_read(source,start+(100u+page_index)*BYTES,original,BYTES).status==DOLLY_BLOCK_OK);
    assert(is_free(original,page_index,(uint32_t)r.grow_root_block));
    assert(dolly_ffs_grow_bitmap_page(&r,page_index,original,page));
    assert(!is_free(page,page_index,(uint32_t)r.grow_root_block));
    assert(!is_free(page,page_index,(uint32_t)r.root_block));
    original[0]^=1;
    assert(!dolly_ffs_grow_bitmap_page(&r,page_index,original,page));
}

static void keep(void *context) {(void)context;}
static unsigned progress_calls,last_percent;
static void record_progress(unsigned percent) {
    assert(progress_calls ? percent>last_percent : percent==0);
    assert(percent<=100);
    last_percent=percent;
    ++progress_calls;
}

static int check_range(void *context,uint64_t offset,uint64_t length) {
    static const uint32_t blocks[][2]={
        {0,2},{32,2},{100,26},{500,1},{51500,1},{102991,1},{102999,1}
    };
    unsigned *index=context;
    assert(*index<sizeof(blocks)/sizeof(blocks[0]));
    assert(offset==(uint64_t)blocks[*index][0]*BYTES);
    assert(length==(uint64_t)blocks[*index][1]*BYTES);
    ++*index;
    return 1;
}

static void test_clone_names(void) {
    unsigned char block[BYTES],before[BYTES];
    char name[32];
    memset(block,0,sizeof(block));
    memcpy(block,"PART",4);
    put(block,1,128);
    put(block,32,16);
    memcpy(block+36,"\3DH0",4);
    seal(block,2);
    memcpy(before,block,sizeof(block));
    assert(dolly_clone_read_name(DOLLY_CLONE_PART_NAME,block,BYTES,name));
    assert(!strcmp(name,"DH0"));
    assert(!dolly_clone_rename(DOLLY_CLONE_PART_NAME,block,BYTES,"DH1","DH0_0"));
    assert(!memcmp(block,before,sizeof(block)));
    assert(dolly_clone_rename(DOLLY_CLONE_PART_NAME,block,BYTES,"DH0","DH0_0"));
    assert(dolly_clone_read_name(DOLLY_CLONE_PART_NAME,block,BYTES,name));
    assert(!strcmp(name,"DH0_0"));
    assert(!memcmp(block+68,before+68,BYTES-68));

    memset(block,0,sizeof(block));
    put(block,0,2);
    put(block,78,UINT32_MAX);
    put(block,127,1);
    memcpy(block+432,"\4Work",5);
    seal(block,5);
    memcpy(before,block,sizeof(block));
    assert(dolly_clone_rename(DOLLY_CLONE_VOLUME_NAME,block,BYTES,"Work","Copy_of_Work"));
    assert(dolly_clone_read_name(DOLLY_CLONE_VOLUME_NAME,block,BYTES,name));
    assert(!strcmp(name,"Copy_of_Work"));
    assert(!memcmp(block+24,before+24,432-24));
    assert(!memcmp(block+463,before+463,BYTES-463));
    block[38]=1;
    assert(!dolly_clone_read_name(DOLLY_CLONE_VOLUME_NAME,block,BYTES,name));
    memset(block,0,sizeof(block));
    assert(!dolly_clone_read_name(DOLLY_CLONE_VOLUME_NAME,block,BYTES,name));
}

static void test_newer_resize_variants(DollyBlockSource *source,uint64_t length) {
    const uint64_t targets[]={100000u*BYTES, 120000u*BYTES, 102500u*BYTES};
    DollyFfsReport reviewed,verified;
    DollyBlockSource *view=NULL;
    unsigned char before[BYTES],after[BYTES],original[BYTES];
    root_entries=1;
    empty_boot_payload=1;
    sparse_fixture=1;
    damage=8;
    for(unsigned variant=5;variant<=7;variant+=2) {
        boot_dos_type=0x444f5300u+variant;
        for(unsigned i=0;i<sizeof(targets)/sizeof(targets[0]);++i) {
            const uint64_t target=targets[i],root=target/BYTES/2u;
            far_extension=far_bitmap_page=i==2u;
            assert(!dolly_ffs_analyze(source,start,length,BYTES,2,boot_dos_type,target,&reviewed));
            assert(dolly_ofs_ffs_resize_ready(&reviewed));
            assert(!dolly_ofs_ffs_stage_resize(source,start,length,target,&reviewed,&verified,&view));
            assert(verified.root_block==root && dolly_ofs_ffs_verify_resize(view,0,target,&verified));
            if(i==2u)assert(reviewed.shrink_relocation_bitmap_ready);
            assert(dolly_block_read(source,start+32u*BYTES,before,BYTES).status==DOLLY_BLOCK_OK);
            assert(dolly_block_read(view,32u*BYTES,after,BYTES).status==DOLLY_BLOCK_OK);
            put(before,125,(uint32_t)root);
            put(before,5,0);
            seal(before,5);
            assert(!memcmp(before,after,BYTES));
            for(unsigned block=34u;block<=(variant==5u?35u:34u);++block) {
                assert(dolly_block_read(source,start+block*BYTES,original,BYTES).status==DOLLY_BLOCK_OK);
                assert(dolly_block_read(view,block*BYTES,after,BYTES).status==DOLLY_BLOCK_OK);
                memcpy(before,original,BYTES);
                if(variant==5u) {
                    put(before,2,(uint32_t)root);
                    put(before,5,0);
                    seal(before,5);
                } else assert(verified.lnfs_used_blocks==verified.used-2u);
                assert(!memcmp(before,after,BYTES));
                assert(dolly_block_read(source,start+block*BYTES,after,BYTES).status==DOLLY_BLOCK_OK);
                assert(!memcmp(original,after,BYTES));
            }
            dolly_block_close(view);
        }
        for(variant_damage=1;variant_damage<=(variant==5u?5:2);++variant_damage) {
            assert(dolly_ffs_analyze(source,start,length,BYTES,2,boot_dos_type,targets[0],&reviewed));
            assert(dolly_ffs_open_resized_source(source,start,length,BYTES,2,targets[0],1,&reviewed,&view));
            assert(!view);
        }
        variant_damage=0;
    }
    boot_dos_type=0x444f5303u;
    far_extension=far_bitmap_page=root_entries=empty_boot_payload=sparse_fixture=damage=0;
}

static DollyBlockReadResult read_wide_fixture(void *context,uint64_t offset,void *data,size_t bytes) {
    const unsigned char *image=context;
    memcpy(data,image+(size_t)offset,bytes);
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,bytes};
}

static void test_resize_variants_and_block_sizes(void) {
    enum { SOURCE_BLOCKS=64, ROOT=32, BITMAP=33, HEADER=6, PAYLOAD=7 };
    static unsigned char image[SOURCE_BLOCKS*4096u];
    static const unsigned sizes[]={96,48};
    for(unsigned width=512u;width<=4096u;width*=2u) {
        const unsigned words=width/4u;
        const uint64_t length=SOURCE_BLOCKS*width;
        for(unsigned v=0;v<8u;++v) {
            const unsigned type=0x444f5300u+v,cache=41;
            unsigned char *root=image+ROOT*width,*bitmap=image+BITMAP*width;
            unsigned char *header=image+HEADER*width;
            memset(image,0,sizeof(image));
            put(image,0,type);
            put(image,2,ROOT);
            put(root,0,2);
            put(root,6,HEADER);
            put(root,words-50u,UINT32_MAX);
            put(root,words-49u,BITMAP);
            put(root,words-1u,1);
            put(header,0,2);
            put(header,1,HEADER);
            put(header,words-3u,ROOT);
            put(header,words-1u,UINT32_MAX-2u);
            memset(image+PAYLOAD*width,0x5a,width);
            put(bitmap,1,UINT32_MAX & ~(1u<<(HEADER-2u)) & ~(1u<<(PAYLOAD-2u)) &
                ~(1u<<(ROOT-2u)) & ~(1u<<(BITMAP-2u)));
            uint32_t tail=0x3fffffffu;
            if((v&~1u)==4u) {
                unsigned char *entry=image+cache*width;
                put(root,words-2u,cache);
                put(entry,0,33);
                put(entry,1,cache);
                put(entry,2,ROOT);
                seal_block(entry,words,5);
                tail&=~(1u<<(cache-34u));
            } else if((v&~1u)==6u) {
                put(root,words-4u,type);
                put(root,words-11u,4);
            }
            put(bitmap,2,tail);
            seal_block(root,words,5);
            seal_block(bitmap,words,0);
            seal_block(header,words,5);

            DollyBlockSource *source=NULL;
            assert(dolly_block_open_backend(length,read_wide_fixture,keep,image,&source)==DOLLY_BLOCK_OK);
            for(unsigned i=0;i<sizeof(sizes)/sizeof(sizes[0]);++i) {
                const uint64_t target=(uint64_t)sizes[i]*width;
                DollyFfsReport reviewed,verified;
                DollyBlockSource *view=NULL;
                unsigned char content[4096];
                assert(!dolly_ffs_analyze(source,0,length,width,2,type,target,&reviewed));
                assert(dolly_ofs_ffs_resize_ready(&reviewed));
                assert(!dolly_ofs_ffs_stage_resize(source,0,length,target,&reviewed,&verified,&view));
                assert(verified.blocks==sizes[i] && verified.root_block==sizes[i]/2u);
                assert(dolly_ofs_ffs_verify_resize(view,0,target,&verified));
                assert(dolly_block_read(view,HEADER*width,content,width).status==DOLLY_BLOCK_OK);
                assert(content[(words-3u)*4+3u]==sizes[i]/2u);
                assert(dolly_block_read(view,PAYLOAD*width,content,width).status==DOLLY_BLOCK_OK);
                assert(!memcmp(content,image+PAYLOAD*width,width));
                assert(dolly_block_read(view,0,content,width).status==DOLLY_BLOCK_OK);
                assert(content[11]==sizes[i]/2u);
                dolly_block_close(view);

                image[2u*width-1u]=0xa5;
                assert(!dolly_ffs_analyze(source,0,length,width,2,type,target,&reviewed));
                assert(!dolly_ofs_ffs_resize_ready(&reviewed));
                assert(dolly_ofs_ffs_stage_resize(source,0,length,target,&reviewed,&verified,&view));
                assert(!view);
                image[2u*width-1u]=0;
            }
            if(v==4u) {
                unsigned char *entry=image+cache*width;
                DollyFfsReport rejected;
                put(entry,2,HEADER);
                seal_block(entry,words,5);
                assert(dolly_ffs_analyze(source,0,length,width,2,type,
                                        (uint64_t)sizes[0]*width,&rejected));
            } else if(v==6u) {
                DollyFfsReport rejected;
                put(root,words-11u,5);
                seal_block(root,words,5);
                assert(dolly_ffs_analyze(source,0,length,width,2,type,
                                        (uint64_t)sizes[0]*width,&rejected));
            }
            dolly_block_close(source);
        }
    }
}

int main(void) {
    DollyBlockSource *source=NULL;
    DollyFfsReport r;
    unsigned ranges=0;
    uint64_t length=(uint64_t)BLOCKS*BYTES,placement;
    test_clone_names();
    assert(dolly_block_open_backend(start+length,read_fixture,keep,NULL,&source)==DOLLY_BLOCK_OK);
    assert(!dolly_ffs_analyze_with_progress(source,start,length,BYTES,2,0x444f5303,
                                             102992u*512u,&r,record_progress));
    assert(progress_calls>1 && last_percent==100);
    assert(!dolly_ffs_copy_plan(source,start,length,BYTES,2,0x444f5303,
                                &r,NULL,check_range,&ranges));
    assert(ranges==7 && r.copy_runs==ranges);
    boot_dos_type=0x444f5300;
    ranges=0;
    assert(!dolly_ffs_copy_plan(source,start,length,BYTES,2,boot_dos_type,
                                &r,NULL,check_range,&ranges));
    assert(ranges==7 && r.dos_type==boot_dos_type);
    boot_dos_type=0x444f5303;
    assert(!dolly_ffs_analyze(source,start,length,BYTES,2,0x444f5303,102992u*512u,&r));
    assert(r.blocks==BLOCKS && r.used==34 && r.copy_runs==7 && r.root_block==51500);
    /* Blocks 32 and 33 form one range across a bitmap word boundary. */
    assert(r.highest_used==102999 && r.minimum_blocks==103000);
    assert(r.used_outside_target==1 && r.first_outside_target==102999);
    assert(!dolly_ffs_analyze(source,start,length,BYTES,2,0x444f5303,102991u*512u,&r));
    assert(r.used_outside_target==2 && r.first_outside_target==102991);
    assert(!dolly_ffs_analyze(source,start,length,BYTES,2,0x444f5303,length,&r));
    assert(!r.used_outside_target && !r.grow_added_blocks);
    assert(!dolly_ffs_analyze(source,start,length,BYTES,2,0x444f5303,
                              (uint64_t)(BLOCKS+1u)*BYTES,&r));
    assert(r.grow_added_blocks==1 && r.grow_root_block==51501 &&
           r.grow_root_placement==DOLLY_FFS_ROOT_FREE && !r.grow_bitmap_pages);
    assert(r.grow_preview_used==r.used+1u && r.grow_preview_free==r.blocks-r.used);
    assert(!dolly_ffs_analyze(source,start,length,BYTES,2,0x444f5303,
                              UINT64_C(205981)*BYTES,&r));
    assert(r.grow_root_block==102991 && r.grow_root_placement==DOLLY_FFS_ROOT_OCCUPIED);
    assert(!dolly_ffs_analyze(source,start,length,BYTES,2,0x444f5303,
                              ((uint64_t)152*COVERAGE+3u)*BYTES,&r));
    assert(r.grow_root_placement==DOLLY_FFS_ROOT_NEW_SPACE &&
           r.grow_bitmap_pages==127 && r.grow_bitmap_extensions==1);
    assert(dolly_ffs_grow_metadata_block(&r,0,0,&placement) && placement==BLOCKS);
    assert(dolly_ffs_grow_metadata_block(&r,0,126,&placement) && placement==BLOCKS+126u);
    assert(dolly_ffs_grow_metadata_block(&r,1,0,&placement) && placement==BLOCKS+127u);
    assert(!dolly_ffs_grow_metadata_block(&r,1,1,&placement));
    assert(!dolly_ffs_analyze(source,start,length,BYTES,2,0x444f5303,
                              (uint64_t)BLOCKS*BYTES*2u,&r));
    assert(r.grow_root_block==BLOCKS && r.grow_tail_available==BLOCKS-1u);
    assert(dolly_ffs_grow_metadata_block(&r,0,0,&placement) && placement==BLOCKS+1u);
    assert(dolly_ffs_analyze(source,start,length,BYTES,2,0x444f5303,
                             (UINT64_C(0x100000000))*BYTES,&r));
    assert(dolly_ffs_analyze(source,start,length,BYTES,2,0x444f5301,length,&r));
    test_bitmap_growth(source,length);
    test_extension_growth(source,length);
    for(damage=1;damage<=5;++damage)
        assert(dolly_ffs_analyze(source,start,length,BYTES,2,0x444f5303,length,&r));
    damage=5;
    progress_calls=0;
    assert(dolly_ffs_analyze_with_progress(source,start,length,BYTES,2,0x444f5303,
                                            length,&r,record_progress));
    assert(progress_calls>1 && last_percent<100);
    damage=6;
    assert(!dolly_ffs_analyze(source,start,length,BYTES,2,0x444f5303,
                              (uint64_t)(BLOCKS+1u)*BYTES,&r));
    assert(r.grow_root_placement==DOLLY_FFS_ROOT_METADATA);
    damage=7;
    {
        uint64_t exact_coverage=(UINT64_C(25)*COVERAGE+2u)*BYTES;
        assert(!dolly_ffs_analyze(source,start,exact_coverage,BYTES,2,0x444f5303,
                                  exact_coverage+BYTES,&r));
        assert(r.grow_bitmap_pages==1 && r.grow_bitmap_extensions==1 &&
               r.grow_tail_available==1);
        {
            unsigned char root[BYTES],preview[BYTES];
            assert(dolly_block_read(source,start+r.root_block*BYTES,root,BYTES).status==DOLLY_BLOCK_OK);
            assert(!dolly_ffs_grow_root_preview(&r,root,preview));
        }
        assert(!dolly_ffs_grow_metadata_block(&r,0,0,&placement));
        assert(!dolly_ffs_grow_metadata_block(&r,1,0,&placement));
        {
            unsigned char root[BYTES],preview[BYTES];
            assert(!dolly_ffs_analyze(source,start,exact_coverage,BYTES,2,0x444f5303,
                                      exact_coverage+3u*BYTES,&r));
            assert(dolly_block_read(source,start+r.root_block*BYTES,root,BYTES).status==DOLLY_BLOCK_OK);
            assert(dolly_ffs_grow_root_preview(&r,root,preview));
            assert(dolly_ffs_grow_metadata_block(&r,1,0,&placement));
            put(root,104,(uint32_t)placement);
            put(root,78,0);
            put(root,5,0);
            seal(root,5);
            assert(!memcmp(root,preview,BYTES));
        }
    }
    damage=8;
    root_entries=1;
    assert(!dolly_ffs_analyze(source,start,length,BYTES,2,0x444f5303,80000u*BYTES,&r));
    assert(!r.used_outside_target && r.shrink_root_block==40000u &&
           r.shrink_root_placement==DOLLY_FFS_ROOT_FREE &&
           r.shrink_bitmap_pages==20u && !r.shrink_bitmap_extensions &&
           r.shrink_bitmap_preview_ready);
    assert(r.shrink_reclaimed_blocks==7u && r.shrink_preview_free==80000u-r.used+6u);
    assert(r.shrink_root_children==2u && r.shrink_boot_payload==DOLLY_FFS_BOOT_NONZERO);
    assert(!dolly_ffs_analyze(source,start,length,BYTES,2,0x444f5303,50000u*BYTES,&r));
    assert(r.used_outside_target==1u && r.shrink_root_outside &&
           r.shrink_root_block==25000u && r.shrink_root_children==2u &&
           r.shrink_bitmap_preview_ready && r.shrink_reclaimed_blocks==14u &&
           r.shrink_preview_free==50000u-r.used+14u);
    root_entries=4;
    assert(dolly_ffs_analyze(source,start,length,BYTES,2,0x444f5303,80000u*BYTES,&r));
    assert(dolly_ffs_analyze(source,start,length,BYTES,2,0x444f5303,50000u*BYTES,&r));
    root_entries=0;
    assert(!dolly_ffs_analyze(source,start,length,BYTES,2,0x444f5303,102500u*BYTES,&r));
    assert(r.shrink_bitmap_extensions==1u && r.shrink_bitmap_preview_ready);
    assert(!r.shrink_reclaimed_blocks && r.shrink_preview_free==102500u-r.used-1u);
    assert(!dolly_ffs_analyze(source,start,length,BYTES,2,0x444f5303,102999u*BYTES,&r));
    assert(r.shrink_root_placement==DOLLY_FFS_ROOT_UNCHANGED && r.shrink_bitmap_preview_ready);
    assert(r.shrink_preview_free==102999u-r.used);
    assert(!dolly_ffs_analyze(source,start,length,BYTES,2,0x444f5303,199u*BYTES,&r));
    assert(r.used_outside_target && r.shrink_root_block==100u &&
           r.shrink_root_placement==DOLLY_FFS_ROOT_METADATA && !r.shrink_bitmap_preview_ready);
    assert(!r.shrink_root_reuses_bitmap);
    assert(!dolly_ffs_analyze(source,start,length,BYTES,2,0x444f5303,999u*BYTES,&r));
    assert(r.shrink_root_block==500u && r.shrink_root_reuses_bitmap &&
           r.shrink_bitmap_preview_ready && r.shrink_reclaimed_blocks==25u &&
           r.shrink_preview_free==999u-r.used+26u);
    assert(!dolly_ffs_analyze(source,start,length,BYTES,2,0x444f5303,249u*BYTES,&r));
    assert(r.shrink_root_block==125u && r.shrink_root_reuses_bitmap &&
           r.shrink_bitmap_preview_ready && r.shrink_reclaimed_blocks==24u &&
           r.shrink_preview_free==249u-r.used+26u);
    far_extension=1;
    assert(!dolly_ffs_analyze(source,start,length,BYTES,2,0x444f5303,80000u*BYTES,&r));
    assert(r.used_outside_target==1u && r.shrink_discarded_outside==1u &&
           r.shrink_bitmap_preview_ready && r.shrink_reclaimed_blocks==6u &&
           r.shrink_preview_free==80000u-r.used+6u);
    assert(!dolly_ffs_analyze(source,start,length,BYTES,2,0x444f5303,102500u*BYTES,&r));
    assert(r.used_outside_target==1u && !r.shrink_discarded_outside &&
           r.shrink_bitmap_extensions==1u && !r.shrink_bitmap_preview_ready);
    assert(!r.shrink_required_pages_outside && r.shrink_required_extensions_outside==1u &&
           r.shrink_first_required_bitmap_outside==102900u);
    damage=0;
    assert(!dolly_ffs_analyze(source,start,length,BYTES,2,0x444f5303,80000u*BYTES,&r));
    assert(r.used_outside_target==3u && r.shrink_discarded_outside==1u &&
           !r.shrink_bitmap_preview_ready);
    damage=8;
    far_bitmap_page=1;
    assert(!dolly_ffs_analyze(source,start,length,BYTES,2,0x444f5303,80000u*BYTES,&r));
    assert(r.used_outside_target==2u && r.shrink_discarded_outside==2u &&
           r.shrink_bitmap_preview_ready && r.shrink_reclaimed_blocks==5u &&
           r.shrink_preview_free==80000u-r.used+6u);
    assert(!r.shrink_first_required_bitmap_outside);
    assert(!dolly_ffs_analyze(source,start,length,BYTES,2,0x444f5303,102500u*BYTES,&r));
    assert(r.shrink_required_pages_outside==1u && r.shrink_required_extensions_outside==1u &&
           r.shrink_first_required_bitmap_outside==102900u && !r.shrink_bitmap_preview_ready);
    assert(r.shrink_relocation_slots==2u && r.shrink_first_relocation_slot==2u &&
           r.shrink_last_relocation_slot==3u && r.shrink_relocation_refs_ready &&
           r.shrink_relocation_bitmap_ready);
    unsigned warnings=0;
    assert(dolly_ffs_review_relocation(&r,record_relocation,&warnings));
    assert(!dolly_ffs_review_relocation(&r,record_relocation,&warnings));
    assert(warnings==2u);
    unsigned findings=0;
    assert(dolly_ffs_review_preview(&r,record_preview,&findings));
    assert(findings==7u);
    assert(r.shrink_preview_free==102500u-r.used-1u);
    uint32_t previous_fingerprint=r.shrink_relocation_fingerprint;
    /* Move a page that is neither the boundary nor the root/slot page. */
    far_bitmap_page=2;
    assert(!dolly_ffs_analyze(source,start,length,BYTES,2,0x444f5303,102500u*BYTES,&r));
    assert(r.shrink_relocation_bitmap_ready && r.shrink_preview_free==102500u-r.used-1u);
    assert(r.shrink_relocation_fingerprint!=previous_fingerprint);
    uint32_t preview_fingerprint=r.shrink_relocation_fingerprint;
    empty_boot_payload=1;
    sparse_fixture=1;
    DollyBlockSource *resized=NULL;
    DollyFfsReport verified;
    uint64_t target=102500u*BYTES;
    assert(dolly_ffs_open_resized_source(source,start,length,BYTES,2,target,0,&r,&resized));
    assert(!resized);
    assert(!dolly_ffs_open_resized_source(source,start,length,BYTES,2,target,1,&r,&resized));
    assert(r.shrink_relocation_fingerprint==preview_fingerprint);
    assert(!dolly_ffs_analyze(resized,0,target,BYTES,2,0x444f5303,target,&verified));
    assert(verified.root_block==r.shrink_root_block &&
           verified.blocks-verified.used==r.shrink_preview_free);
    dolly_block_close(resized);
    DollyFfsReport reviewed;
    assert(!dolly_ffs_analyze(source,start,length,BYTES,2,0x444f5303,target,&reviewed));
    assert(dolly_ofs_ffs_resize_ready(&reviewed));
    assert(!dolly_ofs_ffs_stage_resize(source,start,length,target,&reviewed,&verified,&resized));
    assert(dolly_ofs_ffs_verify_resize(resized,0,target,&verified));
    dolly_block_close(resized);
    far_bitmap_page=1;
    assert(dolly_ofs_ffs_stage_resize(source,start,length,target,&reviewed,&verified,&resized));
    assert(!resized);
    far_bitmap_page=2;
    sparse_fixture=0;
    empty_boot_payload=0;
    full_bitmap=1;
    assert(!dolly_ffs_analyze(source,start,length,BYTES,2,0x444f5303,102500u*BYTES,&r));
    assert(r.shrink_required_pages_outside==1u && r.shrink_required_extensions_outside==1u &&
           !r.shrink_relocation_slots && !r.shrink_relocation_refs_ready &&
           !r.shrink_relocation_bitmap_ready &&
           !r.shrink_bitmap_preview_ready);
    full_bitmap=0;
    far_bitmap_page=0;
    far_extension=0;
    damage=0;
    test_root_children(source,(uint64_t)BLOCKS*BYTES);
    test_newer_resize_variants(source,length);
    test_resize_variants_and_block_sizes();
    test_boot_growth();
    dolly_block_close(source);
    return 0;
}
