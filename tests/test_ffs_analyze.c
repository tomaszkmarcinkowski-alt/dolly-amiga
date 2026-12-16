#include "dolly_ofs_ffs.h"
#include "dolly_ffs_findings.h"
#include "dolly_clone_names.h"
#include "dolly_restore_transfer.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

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

typedef struct FlowMedium {
    unsigned char *data;
    uint64_t bytes;
    unsigned writes;
    int bad_readback;
    uint64_t unreadable;
} FlowMedium;
typedef struct FlowWriter {
    DollyBlockTarget target;
    unsigned char readback[2048];
} FlowWriter;
static DollyBlockReadResult flow_read(void *ctx,uint64_t off,void *buf,size_t n) {
    FlowMedium *m=ctx;
    assert(off<=m->bytes && n<=m->bytes-off);
    if(off%512u || n%512u)return (DollyBlockReadResult){DOLLY_BLOCK_EUNSUPPORTED,0};
    if(m->unreadable && m->unreadable>=off && m->unreadable-off<n)
        return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
    memcpy(buf,m->data+off,n);
    if(m->bad_readback && n)((unsigned char *)buf)[0]^=1u;
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,n};
}
static void flow_close(void *ctx) {(void)ctx;}
static DollyBlockStatus flow_write(void *ctx,uint64_t off,const void *buf,size_t n,size_t *written) {
    FlowMedium *m=ctx;
    assert(off<=m->bytes && n<=m->bytes-off);
    memcpy(m->data+off,buf,n);
    ++m->writes;
    *written=n;
    return DOLLY_BLOCK_OK;
}
static DollyBlockStatus flow_flush(void *ctx) {(void)ctx;return DOLLY_BLOCK_OK;}
static DollyBlockWriteStatus flow_batch(void *ctx,uint64_t off,const void *buf,size_t n,int verify) {
    FlowWriter *w=ctx;
    assert(verify);
    return dolly_block_write(&w->target,off,buf,n,verify,w->readback,sizeof(w->readback));
}
static uint32_t flow_get(const unsigned char *b,unsigned slot) {
    b+=slot*4u;
    return (uint32_t)b[0]<<24 | (uint32_t)b[1]<<16 | (uint32_t)b[2]<<8 | b[3];
}
extern void test_ffs_relocation_host_grant(DollyBlockSource *,uint64_t,uint64_t,uint64_t,
                                            uint32_t,uint32_t,uint64_t);
static void test_relocated_transfer_envelope(unsigned bytes,unsigned dos) {
    enum { NS=400,NT=200,PRE=11,POST=7,ROOT=200,BITMAP=201,AUX=350,PAY=370 };
    const unsigned words=bytes/4u,body=bytes-((dos&1u)?0u:24u);
    const int cached=dos==4u || dos==5u,long_names=dos>=6u;
    const unsigned file=dos>=4u?340u:20u;
    const unsigned bucket=6u+((13u+65u)%(words-56u));
    const uint32_t type=0x444f5300u+dos;
    const uint64_t si=(uint64_t)PRE*bytes, sl=(uint64_t)NS*bytes;
    const uint64_t ti=(uint64_t)PRE*bytes, tl=(uint64_t)NT*bytes;
    FlowMedium origin={calloc(NS+PRE+POST,bytes),(NS+PRE+POST)*bytes,0,0,0};
    FlowMedium dest={malloc((NT+PRE+POST)*bytes),(NT+PRE+POST)*bytes,0,0,0};
    assert(origin.data && dest.data);
    memset(origin.data,0x33,(size_t)si);memset(origin.data+si+sl,0x44,POST*bytes);
    memset(dest.data,0xd3,(size_t)dest.bytes);
    unsigned char *fs=origin.data+si;
    put(fs,0,type);put(fs,2,ROOT);
    unsigned char *b=fs+ROOT*bytes;
    put(b,0,2);put(b,3,words-56u);put(b,bucket,file);put(b,words-50u,UINT32_MAX);
    put(b,words-49u,BITMAP);put(b,words-1u,1);
    if(cached)put(b,words-2u,AUX);
    if(long_names) {put(b,words-4u,type);put(b,words-11u,5u);}
    seal_block(b,words,5);
    b=fs+BITMAP*bytes;
    for(unsigned i=2;i<NS;++i) {
        if(i!=ROOT && i!=BITMAP && i!=file && i!=PAY && (dos<4u || i!=AUX)) {
            unsigned bit=i-2u,word_slot=1u+bit/32u;
            put(b,word_slot,flow_get(b,word_slot)|(UINT32_C(1)<<(bit%32u)));
        }
    }
    seal_block(b,words,0);
    b=fs+file*bytes;
    put(b,0,2);put(b,1,file);put(b,2,1);put(b,4,PAY);put(b,words-51u,PAY);
    const unsigned name=(words-(long_names?46u:20u))*4u;
    b[name]=1; b[name+1u]=65;
    if(long_names)put(b,words-18u,AUX);
    put(b,words-47u,body);put(b,words-3u,ROOT);put(b,words-1u,UINT32_MAX-2u);seal_block(b,words,5);
    if(dos>=4u) {
        b=fs+AUX*bytes;
        put(b,0,cached?33u:64u);put(b,1,AUX);put(b,2,cached?ROOT:file);
        if(cached) {
            put(b,3,1u);put(b,6,file);put(b,7,body);
            b[46]=253u;b[47]=1u;b[48]=65u;
        } else {
            b[24]=3u;memcpy(b+25,"tag",3u);
        }
        seal_block(b,words,5);
    }
    b=fs+PAY*bytes;
    for(unsigned i=0;i<body;++i)b[i+((dos&1u)?0u:24u)]=(unsigned char)(13u*i+i/17u);
    if(!(dos&1u)) {
        put(b,0,8u);put(b,1,file);put(b,2,1);put(b,3,body);
        seal_block(b,words,5);
    }
    unsigned char *snapshot=malloc((size_t)origin.bytes);
    assert(snapshot);memcpy(snapshot,origin.data,(size_t)origin.bytes);
    DollyBlockSource *input=NULL,*target=NULL,*view=NULL;
    assert(dolly_block_open_backend(origin.bytes,flow_read,flow_close,&origin,&input)==DOLLY_BLOCK_OK);
    DollyFfsReport reviewed,verified;
    const char *why=dolly_ffs_plan_resize(input,si,sl,bytes,2,type,tl,&reviewed,NULL);
    if(why)fprintf(stderr,"DOS/%u block size %u: %s\n",dos,bytes,why);
    assert(!why);
    assert(reviewed.shrink_payload_blocks==1 && dolly_ofs_ffs_resize_ready(&reviewed));
    test_ffs_relocation_host_grant(input,si,sl,tl,bytes,type,sl-2u*bytes);
    if(dos>=4u) {
        /* A checksum-valid out-of-family owner cannot be passed through
         * either the cache or the external comment relocation path. */
        b=fs+AUX*bytes;
        put(b,cached?6u:2u,file+1u);seal_block(b,words,5);
        DollyFfsReport damaged;
        const char *rejected=dolly_ffs_plan_resize(input,si,sl,bytes,2,type,tl,&damaged,NULL);
        assert(rejected || !dolly_ofs_ffs_resize_ready(&damaged));
        assert(dolly_ofs_ffs_stage_resize(input,si,sl,tl,&reviewed,&verified,&view));
        assert(!dest.writes && !view);
        memcpy(origin.data,snapshot,(size_t)origin.bytes);
    }
    /* Preserve valid checksums, type, owners, file length and allocation
     * count, but move the same source payload after the review. The
     * re-derived relocation identity must refuse before exposing a view. */
    memcpy(fs+(PAY+1u)*bytes,fs+PAY*bytes,bytes);
    memset(fs+PAY*bytes,0,bytes);
    b=fs+file*bytes;
    put(b,4,PAY+1u);put(b,words-51u,PAY+1u);put(b,5,0);
    seal_block(b,words,5);
    b=fs+BITMAP*bytes;
    const unsigned old_bit=PAY-2u,new_bit=PAY-1u;
    unsigned slot=1+old_bit/32u;
    put(b,slot,flow_get(b,slot)|(UINT32_C(1)<<(old_bit%32u)));
    slot=1+new_bit/32u;
    put(b,slot,flow_get(b,slot)&~(UINT32_C(1)<<(new_bit%32u)));
    put(b,0,0);seal_block(b,words,0);
    DollyFfsReport changed;
    assert(!dolly_ffs_plan_resize(input,si,sl,bytes,2,type,tl,&changed,NULL));
    assert(changed.shrink_payload_fingerprint!=reviewed.shrink_payload_fingerprint);
    assert(dolly_ofs_ffs_stage_resize(input,si,sl,tl,&reviewed,&verified,&view));
    assert(!view && !dest.writes);
    memcpy(origin.data,snapshot,(size_t)origin.bytes);
    assert(!dolly_ofs_ffs_stage_resize(input,si,sl,tl,&reviewed,&verified,&view));
    FlowWriter writer={{dest.bytes,ti,tl,512,2048,&dest,flow_write,flow_flush,flow_read,0},{0}};
    DollyRestoreTransfer x;
    unsigned char buf[2048];
    assert(dolly_restore_transfer_init(&x,view,tl,512,sizeof(buf),&writer,flow_batch,1));
    x.source_check_bytes=tl;
    origin.unreadable=si+(uint64_t)PAY*bytes;
    do {} while(dolly_restore_transfer_step(&x,buf,sizeof(buf))==DOLLY_RESTORE_TRANSFERRING);
    assert(x.state==DOLLY_RESTORE_READ_FAILED && x.read_status==DOLLY_BLOCK_EIO);
    assert(!x.processed && !dest.writes);
    for(uint64_t i=0;i<dest.bytes;++i)assert(dest.data[i]==0xd3u);
    origin.unreadable=0;
    assert(dolly_restore_transfer_init(&x,view,tl,512,sizeof(buf),&writer,flow_batch,1));
    x.source_check_bytes=tl;
    while(x.source_checked<x.source_check_bytes) {
        assert(dolly_restore_transfer_step(&x,buf,sizeof(buf))==DOLLY_RESTORE_TRANSFERRING);
        assert(!dest.writes && !x.processed);
    }
    do {} while(dolly_restore_transfer_step(&x,buf,sizeof(buf))==DOLLY_RESTORE_TRANSFERRING);
    assert(x.state==DOLLY_RESTORE_FINISHED && dest.writes==tl/sizeof(buf));
    assert(dolly_block_open_backend(dest.bytes,flow_read,flow_close,&dest,&target)==DOLLY_BLOCK_OK);
    assert(dolly_ofs_ffs_verify_resize(target,ti,tl,&verified));
    const unsigned char *root=dest.data+ti+(uint64_t)verified.root_block*bytes;
    const uint32_t new_file=flow_get(root,bucket);
    assert(new_file>=2u && new_file<NT);
    const unsigned char *new_entry=dest.data+ti+(uint64_t)new_file*bytes;
    if(dos>=4u) {
        const uint32_t new_aux=flow_get(cached?root:new_entry,words-(cached?2u:18u));
        assert(new_aux>=2u && new_aux<NT);
        const unsigned char *aux=dest.data+ti+(uint64_t)new_aux*bytes;
        assert(flow_get(aux,1)==new_aux);
        if(cached)assert(flow_get(aux,6)==new_file);
        else assert(flow_get(aux,2)==new_file && aux[24]==3u && !memcmp(aux+25,"tag",3u));
    }
    uint32_t copied=flow_get(new_entry,words-51u);
    assert(copied<NT && copied>=2u);
    const unsigned skip=(dos&1u)?0u:24u;
    assert(!memcmp(dest.data+ti+copied*bytes+skip,fs+PAY*bytes+skip,body));
    if(skip)assert(flow_get(dest.data+ti+copied*bytes,1)==new_file);
    for(unsigned i=0;i<PRE*bytes;++i)assert(dest.data[i]==0xd3u);
    for(unsigned i=0;i<POST*bytes;++i)assert(dest.data[ti+tl+i]==0xd3u);
    assert(!memcmp(origin.data,snapshot,(size_t)origin.bytes));
    dest.bad_readback=1;
    assert(dolly_restore_transfer_init(&x,view,tl,512,sizeof(buf),&writer,flow_batch,1));
    assert(dolly_restore_transfer_step(&x,buf,sizeof(buf))==DOLLY_RESTORE_WRITE_FAILED);
    assert(x.write_status==DOLLY_WRITE_MISMATCH && x.processed==0 && dest.writes==tl/sizeof(buf)+1u);
    dolly_block_close(target);dolly_block_close(view);dolly_block_close(input);
    free(snapshot);free(dest.data);free(origin.data);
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
    for(unsigned bytes=512u;bytes<=4096u;bytes*=2u)
        for(unsigned dos=0;dos<8u;++dos)test_relocated_transfer_envelope(bytes,dos);
    dolly_block_close(source);
    return 0;
}
