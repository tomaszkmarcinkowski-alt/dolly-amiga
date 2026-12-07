#include "dolly_pfs3_resize.h"

#include <assert.h>
#include <stdlib.h>
#include <string.h>

static unsigned char image[4003u*512u];
static uint64_t last_read_end;

static DollyBlockReadResult read_memory(void *data,uint64_t offset,void *out,size_t bytes) {
    assert(offset<=sizeof(image) && bytes<=sizeof(image)-offset);
    last_read_end=offset+bytes;
    memcpy(out,(unsigned char *)data+offset,bytes);
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,bytes};
}

static void close_memory(void *data) { (void)data; }

typedef struct UnreadableExtent {
    uint64_t start,end;
} UnreadableExtent;

static DollyBlockReadResult read_except_extent(void *context,uint64_t offset,void *out,size_t bytes) {
    const UnreadableExtent *extent=context;
    if(offset<extent->end && offset+bytes>extent->start)
        return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
    return read_memory(image,offset,out,bytes);
}

typedef struct ObservedRanges {
    uint64_t offsets[2], lengths[2];
    unsigned count;
} ObservedRanges;

static int collect_range(void *context,uint64_t offset,uint64_t length) {
    ObservedRanges *ranges=context;
    if(ranges->count>=2u)return 0;
    ranges->offsets[ranges->count]=offset;
    ranges->lengths[ranges->count++]=length;
    return 1;
}

static void put(unsigned char *p,uint32_t value) {
    p[0]=(unsigned char)(value>>24);
    p[1]=(unsigned char)(value>>16);
    p[2]=(unsigned char)(value>>8);
    p[3]=(unsigned char)value;
}

static void test_pfs(DollyBlockSource *source) {
    const uint32_t bs=512,start=1024,blocks=24,type=0x50465303u;
    unsigned char *root=image+start+2u*bs;
    unsigned char *reserved_map=image+start+3u*bs;
    unsigned char *index=image+start+4u*bs;
    unsigned char *bitmap=image+start+6u*bs;
    DollyAllocationReport report;
    char label[32];
    put(image+start,0x50465301u);
    put(root,0x50465301u);
    root[20]=4;
    memcpy(root+21,"Work",4);
    put(root+52,9);
    put(root+56,2);
    put(root+60,1);
    put(root+64,1024u<<16|2u);
    put(root+68,13);
    put(root+84,blocks);
    put(root+96,4);
    memcpy(reserved_map,"BM",2);
    reserved_map[12]=0x10;
    memcpy(index,"MI",2);
    put(index+12,6);
    memcpy(bitmap,"BM",2);
    memset(bitmap+12,255,1024u-12u);
    bitmap[13]&=(unsigned char)~0x40u;
    assert(!dolly_allocation_probe(source,start,(uint64_t)blocks*bs,type,bs,2,18u*bs,&report,NULL));
    assert(report.occupied==11 && report.highest_occupied==19 && report.outside_destination==1);
    assert(report.copy_ranges==2 && report.first_range.first==0 && report.first_range.blocks==10);
    assert(report.last_range.first==19 && report.last_range.blocks==1);
    assert(strstr(dolly_pfs3_mount_info(source,start,blocks*bs,label),"standard file format"));
    assert(!label[0]);
    put(root+4,16u);
    assert(!dolly_pfs3_mount_info(source,start,blocks*bs,label) && !strcmp(label,"Work"));
    assert(dolly_pfs_overwrite_info(source,start,blocks*bs,bs,2,label)==0x50465301u);
    assert(!strcmp(label,"Work"));
    unsigned char original[512];
    memcpy(original,root,bs);
    assert(!dolly_pfs3_rename_volume(root,bs,"Stale","Copy_of_Work"));
    assert(!dolly_pfs3_rename_volume(root,bs,"Work","Invalid:name"));
    assert(!dolly_pfs3_rename_volume(root,bs,"Work","1234567890123456789012345678901"));
    assert(!memcmp(original,root,bs));
    assert(dolly_pfs3_rename_volume(root,bs,"Work","Copy_of_Work"));
    assert(!dolly_pfs3_mount_info(source,start,blocks*bs,label) && !strcmp(label,"Copy_of_Work"));
    assert(!memcmp(original,root,20) && !memcmp(original+52,root+52,bs-52));
    DollyPfs3ResizeReport resize;
    const uint32_t coverage=(1024u-12u)*8u,per_index=(1024u-12u)/4u;
    assert(!dolly_pfs3_resize_preview(source,start,blocks*bs,20u*bs,&resize,NULL));
    assert(!resize.issues && resize.destination_free==9 && resize.destination_blocks==20);
    assert(!dolly_pfs3_resize_preview(source,start,blocks*bs,19u*bs,&resize,NULL));
    assert(resize.issues==DOLLY_PFS3_RESIZE_OCCUPIED_TAIL && resize.allocation.outside_destination==1);
    assert(!dolly_pfs3_resize_preview(source,start,blocks*bs,10u*bs,&resize,NULL));
    assert(resize.issues&DOLLY_PFS3_RESIZE_RESERVED_AREA);
    put(root+72,10);
    assert(!dolly_pfs3_resize_preview(source,start,blocks*bs,20u*bs,&resize,NULL));
    assert(resize.issues==DOLLY_PFS3_RESIZE_FREE_MARGIN);
    put(root+72,0);
    DollyBlockSource *view=NULL;
    put(root+76,1);
    bitmap[13]&=0xfcu;
    bitmap[14]=0;
    memset(image+start+blocks*bs-5u,0x5a,5u);
    memset(image+start+blocks*bs,0xa5,5u);
    assert(!dolly_pfs3_open_resized_source(source,start,blocks*bs,28u*bs,&resize,&view,NULL));
    assert(dolly_block_size(view)==28u*bs && resize.destination_free==17);
    DollyPfs3ResizeReport checked;
    assert(!dolly_pfs3_resize_preview(view,0,28u*bs,28u*bs,&checked,NULL));
    assert(checked.metadata_fingerprint==resize.staged_metadata_fingerprint);
    image[start+10u]=1;
    assert(!dolly_pfs3_resize_preview(source,start,blocks*bs,28u*bs,&checked,NULL));
    assert(checked.destination_free==resize.destination_free);
    assert(checked.metadata_fingerprint!=resize.metadata_fingerprint);
    image[start+10u]=0;
    unsigned char readback[12];
    assert(dolly_block_read(view,6u*bs+13u,readback,2).status==DOLLY_BLOCK_OK);
    assert((readback[0]&3u)==3u && readback[1]==0xc0);
    assert(dolly_block_read(view,blocks*bs-5u,readback,10).status==DOLLY_BLOCK_OK);
    for(unsigned i=0;i<10;++i)assert(readback[i]==(i<5?0x5a:0));
    assert(image[start+blocks*bs]==0xa5);
    assert((bitmap[13]&3u)==0 && !bitmap[14] && root[87]==blocks && root[79]==1);
    dolly_block_close(view);
    assert(!dolly_pfs3_open_resized_source(source,start,blocks*bs,20u*bs,&resize,&view,NULL));
    assert(dolly_block_size(view)==20u*bs);
    assert(dolly_block_read(view,2u*bs+76u,readback,12).status==DOLLY_BLOCK_OK);
    assert(!readback[3] && readback[11]==20);
    dolly_block_close(view);
    put(root+4,16u|4096u);
    assert(!dolly_pfs3_resize_preview(source,start,blocks*bs,20u*bs,&resize,NULL));
    assert(resize.issues==DOLLY_PFS3_RESIZE_STORED_GEOMETRY && resize.index_limit==5u);
    assert(strstr(dolly_pfs3_open_resized_source(source,start,blocks*bs,20u*bs,&resize,&view,NULL),
                  "stored PFS/3 geometry") && !view);
    put(root+4,16u);
    put(root+64,(2048u<<16)|2u);
    assert(strstr(dolly_pfs3_resize_preview(source,start,blocks*bs,20u*bs,&resize,NULL),
                  "reserved metadata blocks larger than 1024 bytes"));
    put(root+64,(1024u<<16)|2u);
    assert(!dolly_pfs3_resize_preview(source,start,blocks*bs,(10u+coverage+1u)*bs,&resize,NULL));
    assert(!resize.issues && resize.source_bitmap_pages==1 && resize.destination_bitmap_pages==2 &&
           resize.destination_index_blocks==1 && resize.additional_reserved_blocks==1);
    assert(!dolly_pfs3_open_resized_source(source,start,blocks*bs,(10u+coverage+1u)*bs,
                                          &resize,&view,NULL));
    assert(dolly_block_read(view,4u*bs+16u,readback,4).status==DOLLY_BLOCK_OK && readback[3]==8);
    assert(dolly_block_read(view,8u*bs,readback,12).status==DOLLY_BLOCK_OK &&
           !memcmp(readback,"BM",2) && readback[11]==1);
    DollyBlockSource *smaller=NULL;
    assert(!dolly_pfs3_open_resized_source(view,0,dolly_block_size(view),20u*bs,&resize,&smaller,NULL));
    assert(resize.released_reserved_blocks==1);
    assert(dolly_block_read(smaller,4u*bs+16u,readback,4).status==DOLLY_BLOCK_OK && !readback[3]);
    assert(dolly_block_read(smaller,3u*bs+12u,readback,1).status==DOLLY_BLOCK_OK && readback[0]==0x10);
    dolly_block_close(smaller);
    dolly_block_close(view);
    put(root+60,0);
    assert(!dolly_pfs3_resize_preview(source,start,blocks*bs,(10u+coverage+1u)*bs,&resize,NULL));
    assert(resize.issues==DOLLY_PFS3_RESIZE_RESERVE_COUNT && resize.bitmap_reserved_free==1);
    reserved_map[12]=0;
    assert(!dolly_pfs3_resize_preview(source,start,blocks*bs,(10u+coverage+1u)*bs,&resize,NULL));
    assert(resize.issues==DOLLY_PFS3_RESIZE_RESERVE_SHORT);
    assert(!dolly_pfs3_resize_preview(source,start,blocks*bs,
                (uint64_t)(10u+5u*per_index*coverage+1u)*bs,&resize,NULL));
    assert((resize.issues&DOLLY_PFS3_RESIZE_INDEX_LIMIT) && resize.destination_index_blocks==6);
    put(index+12,0);
    put(root+68,14);
    assert(!dolly_pfs3_resize_preview(source,start,blocks*bs,20u*bs,&resize,NULL));
    assert(resize.issues==DOLLY_PFS3_RESIZE_SPARSE_BITMAP);
    put(index+12,6);
    reserved_map[12]=0x40;
    assert(strstr(dolly_pfs3_resize_preview(source,start,blocks*bs,20u*bs,&resize,NULL),"bitmap index"));
    assert(!resize.bitmap_reserved_free && !resize.allocation.blocks);
    reserved_map[12]=0;
    assert(dolly_pfs3_resize_preview(source,start,blocks*bs,511u,&resize,NULL));
    assert(!resize.allocation.blocks && !resize.destination_blocks);
    put(root+68,14);
    assert(strstr(dolly_allocation_probe(source,start,blocks*bs,type,bs,2,18u*bs,&report,NULL),"free count"));
    assert(!report.blocks && !report.copy_ranges);
    put(index+12,blocks-1u);
    assert(strstr(dolly_allocation_probe(source,start,blocks*bs,type,bs,2,18u*bs,&report,NULL),"bitmap page"));
    assert(last_read_end==start+6u*bs);
}

static void test_pfs_resize_index_boundary(void) {
    enum { width=512, data_start=160, pages=125, coverage=4000, blocks=data_start+pages*coverage };
    unsigned char *root=image+2u*width,*reserved_map=image+3u*width,*index=image+4u*width;
    DollyBlockSource *source=NULL,*grown=NULL,*shrunk=NULL;
    DollyPfs3ResizeReport plan;
    const uint64_t old_bytes=(uint64_t)blocks*width,new_bytes=old_bytes+width;
    memset(image,0,data_start*width);
    put(image,0x50465301u);
    put(root,0x50465301u);
    put(root+4,16u|1u);
    put(root+52,data_start-1u);
    put(root+56,2);
    put(root+60,30);
    put(root+64,512u<<16|2u);
    put(root+68,blocks-data_start);
    put(root+84,blocks);
    put(root+96,4);
    memcpy(reserved_map,"BM",2);
    memset(reserved_map+28,0xff,3);
    reserved_map[31]=0xfc;
    memcpy(index,"MI",2);
    for(unsigned seq=0;seq<pages;++seq) {
        unsigned char *bitmap=image+(5u+seq)*width;
        memcpy(bitmap,"BM",2);
        put(bitmap+8,seq);
        memset(bitmap+12,0xff,width-12u);
        put(index+12+4u*seq,5u+seq);
    }
    assert(dolly_block_open_backend(old_bytes,read_memory,close_memory,image,&source)==DOLLY_BLOCK_OK);
    put(root+100,4);
    assert(dolly_pfs3_open_resized_source(source,0,old_bytes,new_bytes,&plan,&grown,NULL) && !grown);
    put(root+100,0);
    assert(!dolly_pfs3_open_resized_source(source,0,old_bytes,new_bytes,&plan,&grown,NULL));
    assert(plan.destination_index_blocks==2 && plan.additional_reserved_blocks==2);
    unsigned char out[16];
    assert(dolly_block_read(grown,2u*width+96u,out,8).status==DOLLY_BLOCK_OK && out[7]==130);
    assert(dolly_block_read(grown,130u*width,out,sizeof(out)).status==DOLLY_BLOCK_OK &&
           !memcmp(out,"MI",2) && out[11]==1 && out[15]==131);
    assert(dolly_block_read(grown,131u*width,out,sizeof(out)).status==DOLLY_BLOCK_OK &&
           !memcmp(out,"BM",2) && out[11]==125 && out[12]==255);
    assert(!dolly_pfs3_open_resized_source(grown,0,new_bytes,old_bytes,&plan,&shrunk,NULL));
    assert(plan.released_reserved_blocks==2);
    assert(dolly_block_read(shrunk,2u*width+96u,out,8).status==DOLLY_BLOCK_OK &&
           !memcmp(out,root+96,8));
    assert(dolly_block_read(shrunk,3u*width+28u,out,4).status==DOLLY_BLOCK_OK &&
           !memcmp(out,reserved_map+28,4));
    dolly_block_close(shrunk);
    dolly_block_close(grown);
    dolly_block_close(source);
}

static void test_pfs_deleted_resize(void) {
    enum { width=512, blocks=32 };
    unsigned char *root=image+2u*width,*reserved_map=image+3u*width;
    unsigned char *index=image+4u*width,*bitmap=image+6u*width;
    unsigned char *extension=image+8u*width,*deleted=image+10u*width;
    unsigned char *anode_index=image+12u*width,*anodes=image+14u*width;
    DollyBlockSource *source=NULL;
    DollyPfs3ResizeReport resize;
    memset(image,0,blocks*width);
    put(image,0x50465301u);
    put(root,0x50465301u);
    put(root+4,16u|1u|2u|8u|32u|256u|512u);
    put(root+52,17);
    put(root+56,2);
    put(root+60,1);
    put(root+64,1024u<<16|2u);
    put(root+68,14);
    put(root+84,blocks);
    put(root+88,8);
    put(root+96,4);
    put(root+116,12);
    memcpy(reserved_map,"BM",2);
    reserved_map[12]=1;
    memcpy(index,"MI",2);
    put(index+12,6);
    memcpy(bitmap,"BM",2);
    memset(bitmap+12,0xff,1024u-12u);
    memcpy(extension,"EX",2);
    extension[49]=7;
    extension[55]=1;
    put(extension+144,10);
    memcpy(deleted,"DD",2);
    put(deleted+32,6);
    put(deleted+36,1300);
    memcpy(anode_index,"IB",2);
    put(anode_index+12,14);
    memcpy(anodes,"AB",2);
    put(anodes+16+6*12,1);
    put(anodes+20+6*12,24);
    put(anodes+24+6*12,7);
    put(anodes+16+7*12,2);
    put(anodes+20+7*12,28);
    assert(dolly_block_open_backend(blocks*width,read_memory,close_memory,image,&source)==DOLLY_BLOCK_OK);
    assert(!dolly_pfs3_resize_preview(source,0,blocks*width,30u*width,&resize,NULL));
    assert(!resize.issues && resize.deleted_entries==1 && !resize.deleted_outside && !resize.deleted_reused);
    /* A reused block in the second extent makes the deleted entry stale.
     * Counting it must leave the live allocation and tail rules intact. */
    bitmap[13]&=(unsigned char)~(128u>>2);
    put(root+68,13);
    assert(!dolly_pfs3_resize_preview(source,0,blocks*width,30u*width,&resize,NULL));
    assert(!resize.issues && resize.deleted_reused==1 && resize.allocation.highest_occupied==28);
    unsigned char *live=image+16u*width;
    reserved_map[12]=0;
    put(root+60,0);
    memcpy(live,"DB",2);
    put(live+12,5);
    put(anodes+16+5*12,1);
    put(anodes+20+5*12,16);
    live[20]=20;
    live[21]=253;
    put(live+22,8);
    put(live+26,1536);
    live[37]=1;
    live[38]='f';
    put(anodes+16+8*12,3);
    put(anodes+20+8*12,27);
    assert(!dolly_pfs3_resize_preview(source,0,blocks*width,30u*width,&resize,NULL));
    assert(!resize.issues && resize.deleted_reused==1 && resize.directory_tree_verified);
    assert(resize.deleted_cleanup_candidates==1 && resize.deleted_cleanup_slots[0]==1u);
    memcpy(deleted+96,deleted+32,32u);
    put(deleted+32,0);
    assert(!dolly_pfs3_resize_preview(source,0,blocks*width,30u*width,&resize,NULL));
    assert(resize.deleted_cleanup_candidates==1 && resize.deleted_cleanup_slots[0]==4u);
    memcpy(deleted+32,deleted+96,32u);
    memset(deleted+96,0,32u);
    assert(!dolly_pfs3_resize_preview(source,0,blocks*width,29u*width,&resize,NULL));
    assert(resize.issues==DOLLY_PFS3_RESIZE_DELETED_TAIL && resize.deleted_outside==1 &&
           resize.deleted_reused==1 && resize.deleted_cleanup_candidates==1);
    DollyBlockSource *cleanup_view=NULL;
    assert(dolly_pfs3_open_resized_source(source,0,blocks*width,29u*width,&resize,&cleanup_view,NULL));
    assert(!cleanup_view);
    put(deleted+64,9);
    put(deleted+68,512);
    put(anodes+16+9*12,1);
    put(anodes+20+9*12,25);
    unsigned char before[blocks*width],cloned[29u*width];
    DollyPfs3ResizeReport reviewed;
    assert(!dolly_pfs3_resize_preview(source,0,blocks*width,sizeof(cloned),&reviewed,NULL));
    deleted[76]^=1u;
    const char *changed=dolly_pfs3_stage_cleanup_resize(source,0,blocks*width,sizeof(cloned),NULL,NULL,
        &reviewed,&resize,&cleanup_view);
    assert(changed && strstr(changed,"plan changed") && !cleanup_view);
    assert(resize.deleted_cleanup_slots[0]==reviewed.deleted_cleanup_slots[0]);
    deleted[76]^=1u;
    memcpy(before,image,sizeof(before));
    DollyPfs3ResizeInput request={.source=source,.length=blocks*width,.target_length=sizeof(cloned)};
    DollyPfs3ResizePlan plan;
    assert(!dolly_pfs3_plan_resize(&request,&plan,NULL));
    assert(plan.write_ready && plan.cleanup && plan.report.deleted_cleanup_candidates==1u);
    deleted[76]^=1u;
    assert(dolly_pfs3_restage_resize(&request,&plan,&cleanup_view) && !cleanup_view);
    deleted[76]^=1u;
    request.target_length+=width;
    assert(dolly_pfs3_restage_resize(&request,&plan,&cleanup_view) && !cleanup_view);
    request.target_length=sizeof(cloned);
    assert(!dolly_pfs3_restage_resize(&request,&plan,&cleanup_view));
    assert(dolly_pfs3_verify_staged_resize(cleanup_view,0,sizeof(cloned),&plan));
    assert(!dolly_pfs3_verify_staged_resize(cleanup_view,0,sizeof(cloned)-width,&plan));
    assert(cleanup_view && !memcmp(before,image,sizeof(before)));
    assert(dolly_block_read(cleanup_view,0,cloned,sizeof(cloned)).status==DOLLY_BLOCK_OK);
    assert(!memcmp(cloned+10u*width+32u,"\0\0\0\0",4u));
    assert(!memcmp(cloned+10u*width+64u,deleted+64u,32u));
    const unsigned char cleared[24]={0};
    assert(!memcmp(cloned+14u*width+16u+6u*12u,cleared,sizeof(cleared)));
    assert(!memcmp(cloned+14u*width+16u+8u*12u,anodes+16u+8u*12u,24u));
    assert(!memcmp(cloned+6u*width,bitmap,1024u));
    dolly_block_close(cleanup_view);
    /* A second DD block contributes the last supported slot. Both
     * candidates have anodes in the same AB block. */
    unsigned char *second_deleted=image+18u*width;
    put(root+52,19);
    put(root+68,11);
    bitmap[13]=127;
    extension[55]=2;
    put(extension+148,18);
    memcpy(second_deleted,"DD",2);
    put(second_deleted+8,1);
    put(second_deleted+32u+30u*32u,10);
    put(second_deleted+36u+30u*32u,512);
    put(anodes+16+10*12,1);
    put(anodes+20+10*12,31);
    image[28u*width]=0x5a;
    memcpy(before,image,sizeof(before));
    assert(!dolly_pfs3_resize_preview(source,0,blocks*width,sizeof(cloned),&reviewed,NULL));
    assert(reviewed.deleted_cleanup_candidates==2 && reviewed.deleted_cleanup_slots[0]==1u &&
           reviewed.deleted_cleanup_slots[1]==(UINT32_C(1)<<30));
    assert(!dolly_pfs3_stage_cleanup_resize(source,0,blocks*width,sizeof(cloned),NULL,NULL,
                                            &reviewed,&resize,&cleanup_view));
    assert(dolly_block_read(cleanup_view,0,cloned,sizeof(cloned)).status==DOLLY_BLOCK_OK);
    assert(!memcmp(cloned+10u*width+32u,cleared,4u));
    assert(!memcmp(cloned+18u*width+32u+30u*32u,cleared,4u));
    assert(!memcmp(cloned+10u*width+64u,deleted+64u,32u));
    assert(!memcmp(cloned+14u*width+16u+6u*12u,cleared,sizeof(cleared)));
    assert(!memcmp(cloned+14u*width+16u+10u*12u,cleared,12u));
    assert(!memcmp(cloned+14u*width+16u+8u*12u,anodes+16u+8u*12u,24u));
    assert(cloned[28u*width]==0x5a && !memcmp(before,image,sizeof(before)));
    dolly_block_close(cleanup_view);
    memset(second_deleted,0,1024u);
    put(extension+148,0);
    extension[55]=1;
    put(root+52,17);
    put(root+68,13);
    bitmap[13]=223;
    unsigned char *cleanup_env=extension+272u;
    root[6]|=0x10u;
    put(cleanup_env,10u);
    put(cleanup_env+4,128u);
    put(cleanup_env+12,2u);
    put(cleanup_env+16,1u);
    put(cleanup_env+20,4u);
    put(cleanup_env+24,2u);
    put(cleanup_env+40,3u);
    const DollyPfs3RdbGeometry cleanup_from={0,2,4,0,3};
    DollyPfs3RdbGeometry cleanup_to={29u*width,1,29,1,1};
    assert(!dolly_pfs3_resize_preview(source,0,blocks*width,sizeof(cloned),&reviewed,NULL));
    memcpy(before,image,sizeof(before));
    assert(dolly_pfs3_stage_cleanup_resize(source,0,blocks*width,sizeof(cloned),NULL,&cleanup_to,
        &reviewed,&resize,&cleanup_view) && !cleanup_view);
    cleanup_to.start_bytes+=width;
    assert(dolly_pfs3_stage_cleanup_resize(source,0,blocks*width,sizeof(cloned),&cleanup_from,&cleanup_to,
        &reviewed,&resize,&cleanup_view) && !cleanup_view);
    cleanup_to.start_bytes-=width;
    assert(!dolly_pfs3_stage_cleanup_resize(source,0,blocks*width,sizeof(cloned),&cleanup_from,&cleanup_to,
        &reviewed,&resize,&cleanup_view));
    assert(dolly_block_read(cleanup_view,0,cloned,sizeof(cloned)).status==DOLLY_BLOCK_OK);
    DollyPfs3ResizeReport cleanup_check;
    assert(!dolly_pfs3_resize_preview(cleanup_view,0,sizeof(cloned),sizeof(cloned),&cleanup_check,NULL));
    assert(cleanup_check.issues==DOLLY_PFS3_RESIZE_STORED_GEOMETRY && cleanup_check.stored_geometry_valid);
    assert(cleanup_check.stored_heads==1 && cleanup_check.stored_blocks_per_track==29 &&
           cleanup_check.stored_low_cyl==1 && cleanup_check.stored_high_cyl==1);
    assert(cleanup_check.deleted_entries==1 && !cleanup_check.deleted_reused);
    assert(!memcmp(cloned+14u*width+16u+6u*12u,cleared,sizeof(cleared)));
    assert(!memcmp(before,image,sizeof(before)));
    dolly_block_close(cleanup_view);
    root[6]&=(unsigned char)~0x10u;
    memset(cleanup_env,0,44u);
    memset(deleted+64,0,32u);
    /* Make room for two more reserved directory blocks. The data bitmap
     * now starts at 22, so the reused block at 28 moves to bit 6. */
    put(root+52,21);
    put(root+68,9);
    bitmap[12]=253;
    bitmap[13]=255;
    unsigned char *child=image+18u*width,*grandchild=image+20u*width;
    memcpy(grandchild,live,1024u);
    put(grandchild+12,10);
    put(grandchild+16,9);
    memcpy(child,"DB",2);
    put(child+12,9);
    put(child+16,5);
    for(unsigned n=0;n<2;++n) {
        unsigned char *dir=n?child:live;
        dir[20]=20;
        dir[21]=2;
        put(dir+22,9u+n);
        put(dir+26,0);
        dir[37]=1;
        dir[38]='d';
        put(anodes+16+(9u+n)*12u,1);
        put(anodes+20+(9u+n)*12u,18u+2u*n);
    }
    assert(!dolly_pfs3_resize_preview(source,0,blocks*width,30u*width,&resize,NULL));
    assert(!resize.issues && resize.directory_tree_verified && resize.deleted_reused==1);
    put(grandchild+16,5); /* The entry points here from the child, not from root. */
    assert(!dolly_pfs3_resize_preview(source,0,blocks*width,30u*width,&resize,NULL));
    assert(!resize.issues && !resize.directory_tree_verified && !resize.deleted_cleanup_candidates &&
           !resize.deleted_cleanup_slots[0]);
    put(grandchild+16,9);
    put(anodes+24+10*12,10); /* A directory continuation cannot revisit its block. */
    assert(!dolly_pfs3_resize_preview(source,0,blocks*width,30u*width,&resize,NULL));
    assert(!resize.issues && !resize.directory_tree_verified);
    put(anodes+24+10*12,0);
    memcpy(live,grandchild,1024u);
    put(live+12,5);
    put(live+16,0);
    memset(child,0,2048u);
    put(root+52,17);
    put(root+68,13);
    bitmap[12]=255;
    bitmap[13]=223;
    put(anodes+24+5*12,6); /* A directory chain cannot point into file data. */
    assert(!dolly_pfs3_resize_preview(source,0,blocks*width,30u*width,&resize,NULL));
    assert(!resize.issues && !resize.directory_tree_verified);
    put(anodes+24+5*12,0);
    put(anodes+16+8*12,1);
    put(anodes+24+8*12,7);
    assert(!dolly_pfs3_resize_preview(source,0,blocks*width,30u*width,&resize,NULL));
    assert(resize.issues==DOLLY_PFS3_RESIZE_LIVE_DELETED_ANODE && !resize.deleted_cleanup_candidates);
    live[21]=240; /* ST_ROLLOVERFILE uses the physical extent chain. */
    assert(!dolly_pfs3_resize_preview(source,0,blocks*width,30u*width,&resize,NULL));
    assert(resize.issues==DOLLY_PFS3_RESIZE_LIVE_DELETED_ANODE);
    live[21]=252; /* ST_LINKFILE has a distinct metadata layout. */
    assert(!dolly_pfs3_resize_preview(source,0,blocks*width,30u*width,&resize,NULL));
    assert(resize.issues==DOLLY_PFS3_RESIZE_DELETED_MAP);
    root[7]|=4u; /* MODE_DIR_EXTENSION */
    live[20]=24;
    put(live+22,11);
    live[41]=8; /* Low word of target anode, flags bit 1. */
    live[43]=2;
    put(anodes+16+11*12,5);
    put(anodes+20+11*12,5);
    assert(!dolly_pfs3_resize_preview(source,0,blocks*width,30u*width,&resize,NULL));
    assert(resize.issues==DOLLY_PFS3_RESIZE_DELETED_MAP); /* Missing target. */
    unsigned char *target_entry=live+44;
    target_entry[0]=24;
    target_entry[1]=253;
    put(target_entry+2,8);
    put(target_entry+6,1536);
    target_entry[17]=1;
    target_entry[18]='t';
    put(anodes+16+8*12,3);
    put(anodes+24+8*12,0);
    assert(!dolly_pfs3_resize_preview(source,0,blocks*width,30u*width,&resize,NULL));
    assert(resize.issues==DOLLY_PFS3_RESIZE_DELETED_MAP); /* Missing backlink. */
    target_entry[21]=11;
    target_entry[23]=2;
    assert(!dolly_pfs3_resize_preview(source,0,blocks*width,30u*width,&resize,NULL));
    assert(!resize.issues && !resize.special_entries_unchecked);
    put(anodes+24+11*12,7); /* A link list reaches a deleted file's tail. */
    assert(!dolly_pfs3_resize_preview(source,0,blocks*width,30u*width,&resize,NULL));
    assert(resize.issues==DOLLY_PFS3_RESIZE_LIVE_DELETED_ANODE);
    put(anodes+24+11*12,0);
    root[7]&=(unsigned char)~4u;
    put(deleted+32,5); /* The root-directory anode cannot belong to a deleted file. */
    memcpy(anodes+16+5*12,anodes+16+6*12,12);
    assert(!dolly_pfs3_resize_preview(source,0,blocks*width,30u*width,&resize,NULL));
    assert(resize.issues==DOLLY_PFS3_RESIZE_DELETED_MAP);
    put(deleted+32,6);
    live[20]=19;
    assert(!dolly_pfs3_resize_preview(source,0,blocks*width,30u*width,&resize,NULL));
    assert(resize.issues==DOLLY_PFS3_RESIZE_DELETED_MAP);
    memset(live,0,1024u);
    reserved_map[12]=1;
    put(root+60,1);
    put(anodes+24+8*12,0);
    assert(!dolly_pfs3_resize_preview(source,0,blocks*width,29u*width,&resize,NULL));
    assert(resize.issues==DOLLY_PFS3_RESIZE_DELETED_TAIL && resize.deleted_reused==1 &&
           resize.deleted_outside==1 && !resize.allocation.outside_destination);
    bitmap[13]=255u;
    put(root+68,14);
    /* Two deleted files may reference the same data but must own separate chains. */
    put(deleted+64,8);
    put(deleted+68,1536);
    put(anodes+16+8*12,3);
    put(anodes+20+8*12,27);
    assert(!dolly_pfs3_resize_preview(source,0,blocks*width,30u*width,&resize,NULL));
    assert(!resize.issues && resize.deleted_entries==2);
    /* Distinct heads can still point to the same final anode. */
    put(anodes+16+8*12,1);
    put(anodes+24+8*12,7);
    assert(!dolly_pfs3_resize_preview(source,0,blocks*width,30u*width,&resize,NULL));
    assert(resize.issues==DOLLY_PFS3_RESIZE_SHARED_DELETED_ANODE && resize.deleted_entries==2);
    DollyBlockSource *shared_view=NULL;
    assert(dolly_pfs3_open_resized_source(source,0,blocks*width,30u*width,&resize,&shared_view,NULL));
    assert(!shared_view);
    put(deleted+64,0);
    unsigned char *env=extension+272u;
    root[6]|=0x10u; /* MODE_STORED_GEOM */
    put(env,10u);
    put(env+4,128u);
    put(env+12,2u);
    put(env+16,1u);
    put(env+20,4u);
    put(env+24,2u);
    put(env+40,3u);
    assert(!dolly_pfs3_resize_preview(source,0,blocks*width,30u*width,&resize,NULL));
    assert(resize.issues==DOLLY_PFS3_RESIZE_STORED_GEOMETRY && resize.stored_geometry_valid);
    assert(resize.stored_heads==2u && resize.stored_blocks_per_track==4u &&
           !resize.stored_low_cyl && resize.stored_high_cyl==3u);
    DollyPfs3RdbGeometry from={0,2,4,0,3},to={6u*width,2,3,1,5};
    DollyBlockSource *geometry_view=NULL;
    DollyPfs3ResizeReport geometry_check;
    const DollyPfs3ResizeInput geometry_input={.source=source,.length=blocks*width,
        .target_length=30u*width,.from=from,.to=to};
    DollyPfs3ResizePlan geometry_plan;
    assert(!dolly_pfs3_plan_resize(&geometry_input,&geometry_plan,NULL));
    assert(geometry_plan.write_ready && !geometry_plan.cleanup);
    assert(!dolly_pfs3_restage_resize(&geometry_input,&geometry_plan,&geometry_view));
    assert(dolly_pfs3_verify_staged_resize(geometry_view,0,30u*width,&geometry_plan));
    assert(!dolly_pfs3_resize_preview(geometry_view,0,30u*width,30u*width,&geometry_check,NULL));
    assert(geometry_check.issues==DOLLY_PFS3_RESIZE_STORED_GEOMETRY && geometry_check.stored_geometry_valid);
    assert(geometry_check.stored_heads==2u && geometry_check.stored_blocks_per_track==3u &&
           geometry_check.stored_low_cyl==1u && geometry_check.stored_high_cyl==5u);
    assert(env[23]==4u && !env[39] && env[43]==3u);
    dolly_block_close(geometry_view);
    const DollyPfs3RdbGeometry flat={0,2,3,0,4};
    assert(!dolly_pfs3_preview_rdb_resize(source,0,blocks*width,30u*width,&from,&flat,&resize,
                                         &geometry_view,NULL));
    assert(!dolly_pfs3_resize_preview(geometry_view,0,30u*width,30u*width,&geometry_check,NULL));
    assert(geometry_check.stored_geometry_valid && !geometry_check.stored_low_cyl &&
           geometry_check.stored_high_cyl==4u);
    dolly_block_close(geometry_view);
    /* The isolated source can be a zero-based view of a partition at a
     * nonzero disk offset. Physical geometry still uses its real LowCyl. */
    put(env+36,2u);
    put(env+40,5u);
    DollyPfs3ResizeInput partition_input=geometry_input;
    partition_input.from=(DollyPfs3RdbGeometry){16u*width,2,4,2,5};
    assert(!dolly_pfs3_plan_resize(&partition_input,&geometry_plan,NULL));
    assert(!dolly_pfs3_restage_resize(&partition_input,&geometry_plan,&geometry_view));
    assert(dolly_pfs3_verify_staged_resize(geometry_view,0,30u*width,&geometry_plan));
    dolly_block_close(geometry_view);
    partition_input.from.start_bytes+=width;
    assert(dolly_pfs3_plan_resize(&partition_input,&geometry_plan,NULL) && !geometry_plan.write_ready);
    {
        const DollyPfs3RdbGeometry copy_from={16u*width,2,4,2,5};
        const DollyPfs3RdbGeometry copy_to={32u*width,4,4,2,3};
        const DollyPfs3RdbGeometry bad_target={32u*width,4,4,2,4};
        DollyAllocationReport copy;
        ObservedRanges ranges={0};
        uint32_t original,staged;
        assert(!dolly_pfs3_copy_plan(source,0,blocks*width,&copy,NULL,collect_range,&ranges,&original));
        assert(ranges.count>=1u && ranges.lengths[0]>=10u*width);
        assert(!dolly_pfs3_copy_geometry(source,&copy_from,&copy_from,&geometry_view,&original));
        assert(!geometry_view);
        assert(dolly_pfs3_copy_geometry(source,&copy_from,&bad_target,&geometry_view,&staged));
        assert(!geometry_view);
        assert(dolly_pfs3_copy_geometry(source,&partition_input.from,&copy_to,&geometry_view,&staged));
        assert(!geometry_view);
        assert(!dolly_pfs3_copy_geometry(source,&copy_from,&copy_to,&geometry_view,&staged));
        assert(geometry_view && staged!=original);
        assert(!dolly_allocation_verify_copy(geometry_view,0,blocks*width,0x50465303u,width,staged));
        assert(dolly_allocation_verify_copy(source,0,blocks*width,0x50465303u,width,staged));
        assert(!dolly_pfs3_resize_preview(geometry_view,0,blocks*width,blocks*width,&geometry_check,NULL));
        assert(geometry_check.stored_geometry_valid && geometry_check.stored_heads==4u &&
               geometry_check.stored_low_cyl==2u && geometry_check.stored_high_cyl==3u);
        assert(env[15]==2u && env[43]==5u);
        dolly_block_close(geometry_view);
        extension[31]=1;
        ranges.count=0;
        assert(dolly_pfs3_copy_plan(source,0,blocks*width,&copy,NULL,collect_range,&ranges,&staged));
        extension[31]=0;
    }
    put(env+36,0u);
    put(env+40,3u);
    ++to.start_bytes;
    assert(strstr(dolly_pfs3_preview_rdb_resize(source,0,blocks*width,30u*width,&from,&to,&resize,
        &geometry_view,NULL),"destination RDB geometry") && !geometry_view);
    assert(strstr(dolly_pfs3_open_resized_source(source,0,blocks*width,30u*width,&resize,&geometry_view,NULL),
        "stored PFS/3 geometry") && !geometry_view);
    put(env+40,4u);
    assert(!dolly_pfs3_resize_preview(source,0,blocks*width,30u*width,&resize,NULL));
    assert(resize.issues==DOLLY_PFS3_RESIZE_STORED_GEOMETRY && !resize.stored_geometry_valid);
    root[6]&=(unsigned char)~0x10u;
    memset(env,0,44u);
    {
        DollyAllocationReport copy;
        ObservedRanges ranges={0};
        uint32_t fingerprint;
        const uint64_t length=(uint64_t)blocks*width;
        assert(!dolly_pfs3_copy_plan(source,0,length,&copy,NULL,collect_range,&ranges,&fingerprint));
        extension[31]=1;
        ranges.count=0;
        assert(strstr(dolly_pfs3_copy_plan(source,0,length,&copy,NULL,collect_range,&ranges,NULL),
                      "pending operation"));
        assert(!ranges.count && !copy.blocks);
        assert(dolly_allocation_verify_copy(source,0,length,0x50465303u,width,fingerprint));
        extension[31]=0;
        extension[49]^=1u;
        assert(strstr(dolly_allocation_verify_copy(source,0,length,0x50465303u,width,fingerprint),
                      "differs"));
        extension[49]^=1u;
        assert(!dolly_allocation_verify_copy(source,0,length,0x50465303u,width,fingerprint));
    }
    DollyBlockSource *view=NULL;
    unsigned char roving[2];
    assert(!dolly_pfs3_open_resized_source(source,0,blocks*width,30u*width,&resize,&view,NULL));
    assert(dolly_block_read(view,8u*width+48u,roving,sizeof(roving)).status==DOLLY_BLOCK_OK);
    assert(!roving[0] && !roving[1] && extension[49]==7);
    dolly_block_close(view);
    assert(!dolly_pfs3_resize_preview(source,0,blocks*width,29u*width,&resize,NULL));
    assert(resize.issues==DOLLY_PFS3_RESIZE_DELETED_TAIL && resize.deleted_outside==1 &&
           !resize.allocation.outside_destination && resize.bitmap_reserved_free==1);
    assert(dolly_pfs3_open_resized_source(source,0,blocks*width,29u*width,&resize,&view,NULL) && !view);
    put(anodes+24+6*12,6);
    assert(!dolly_pfs3_resize_preview(source,0,blocks*width,29u*width,&resize,NULL));
    assert(resize.issues==DOLLY_PFS3_RESIZE_DELETED_MAP && !resize.deleted_outside);
    put(anodes+24+6*12,7);
    put(extension+28,1);
    assert(!dolly_pfs3_resize_preview(source,0,blocks*width,30u*width,&resize,NULL));
    assert(resize.issues==DOLLY_PFS3_RESIZE_PENDING);
    put(root+4,16u|1u|2u|8u);
    put(root+80,10);
    put(root+88,0);
    assert(!dolly_pfs3_resize_preview(source,0,blocks*width,30u*width,&resize,NULL));
    assert(!resize.issues && resize.deleted_entries==1);
    dolly_block_close(source);
}

static void test_pfs_page_boundary(void) {
    const uint32_t bs=512,start=1024,type=0x50465303u;
    const uint32_t coverage=(1024u-12u)*8u,blocks=coverage+14u;
    unsigned char *root=image+start+2u*bs,*index=image+start+4u*bs,*reserve=image+start+3u*bs;
    unsigned char *first=image+start+6u*bs,*second=image+start+8u*bs;
    DollyBlockSource *source=NULL;
    DollyAllocationReport report;
    memset(image,0,sizeof(image));
    put(image+start,0x50465301u);
    put(root,0x50465301u);
    put(root+4,16);
    put(root+52,9);
    put(root+56,2);
    put(root+64,1024u<<16|2u);
    put(root+68,blocks-12u);
    put(root+84,blocks);
    put(root+96,4);
    memcpy(reserve,"BM",2);
    memcpy(index,"MI",2);
    put(index+12,6);
    put(index+16,8);
    memcpy(first,"BM",2);
    memcpy(second,"BM",2);
    put(second+8,1);
    memset(first+12,255,1024u-12u);
    memset(second+12,255,1024u-12u);
    first[1023]=254;
    second[12]=127;
    assert(dolly_block_open_backend(start+(uint64_t)blocks*bs,read_memory,close_memory,image,&source)==DOLLY_BLOCK_OK);
    assert(!dolly_allocation_probe(source,start,(uint64_t)blocks*bs,type,bs,2,(uint64_t)blocks*bs,&report,NULL));
    assert(report.copy_ranges==2 && report.occupied==12 && !report.outside_destination);
    assert(report.first_range.first==0 && report.first_range.blocks==10);
    assert(report.last_range.first==coverage+9u && report.last_range.blocks==2);
    ObservedRanges ranges={0};
    uint32_t fingerprint;
    assert(!dolly_pfs3_copy_plan(source,start,(uint64_t)blocks*bs,&report,NULL,collect_range,&ranges,&fingerprint));
    assert(ranges.count==2 && ranges.offsets[0]==0 && ranges.lengths[0]==10u*bs);
    assert(ranges.offsets[1]==(uint64_t)(coverage+9u)*bs && ranges.lengths[1]==2u*bs);
    assert(!dolly_allocation_verify_copy(source,start,(uint64_t)blocks*bs,type,bs,fingerprint));
    root[21]^=1u;
    assert(strstr(dolly_allocation_verify_copy(source,start,(uint64_t)blocks*bs,type,bs,fingerprint),"differs"));
    root[21]^=1u;
    assert(strstr(dolly_pfs3_copy_plan(source,start,(uint64_t)blocks*bs,&report,NULL,collect_range,&ranges,NULL),
                  "collect"));
    assert(!report.blocks);
    put(root+68,blocks-11u);
    ranges.count=0;
    assert(strstr(dolly_pfs3_copy_plan(source,start,(uint64_t)blocks*bs,&report,NULL,collect_range,&ranges,NULL),
                  "free count"));
    assert(!report.blocks && ranges.count==1);
    /* A missing second page represents free space in compact mode. */
    put(index+16,0);
    ranges.count=0;
    assert(!dolly_pfs3_copy_plan(source,start,(uint64_t)blocks*bs,&report,NULL,collect_range,&ranges,NULL));
    assert(report.occupied==11u && ranges.count==2u && ranges.lengths[1]==bs);
    put(index+16,8);
    put(root+68,blocks-12u);

    put(root+60,1u);
    ranges.count=0;
    assert(strstr(dolly_pfs3_copy_plan(source,start,(uint64_t)blocks*bs,&report,NULL,collect_range,&ranges,NULL),
                  "reserved free count"));
    reserve[12]=0x20; /* The first bitmap page is incorrectly marked free. */
    assert(strstr(dolly_pfs3_copy_plan(source,start,(uint64_t)blocks*bs,&report,NULL,collect_range,&ranges,NULL),
                  "bitmap page"));
    assert(!report.blocks && !ranges.count);
    reserve[12]=0;
    put(root+60,0);
    put(root+88,8u); /* An extension pointer without the corresponding mode flag. */
    assert(strstr(dolly_pfs3_copy_plan(source,start,(uint64_t)blocks*bs,&report,NULL,collect_range,&ranges,NULL),
                  "root extension"));
    put(root+88,0);
    reserve[0]=0;
    ranges.count=0;
    assert(strstr(dolly_pfs3_copy_plan(source,start,(uint64_t)blocks*bs,&report,NULL,collect_range,&ranges,NULL),
                  "reserved bitmap"));
    assert(!report.blocks && !ranges.count);
    dolly_block_close(source);
}

static void test_pfs_super_index(void) {
    const uint32_t type=0x50465303u,sector=512u,width=1024u,index_slots=253u,coverage=8096u;
    const uint32_t pages=index_slots*5u+1u,reserved_end=2600u;
    const uint32_t last=reserved_end+(pages-1u)*coverage,blocks=last+1u;
    const uint64_t length=(uint64_t)blocks*sector;
    DollyBlockSource *source=NULL;
    DollyAllocationReport report;
    DollyPfs3ResizeReport resize;
    ObservedRanges ranges={0};
    uint32_t fingerprint;
    unsigned char *root=image+2u*sector,*reserve=root+sector,*extension=root+width;
    memset(image,0,sizeof(image));
    put(image,0x50465301u);
    put(root,0x50465301u);
    put(root+4,16u|32u|128u);
    root[20]=5;
    memcpy(root+21,"Large",5);
    put(root+52,reserved_end-1u);
    put(root+56,2);
    put(root+64,width<<16|2u);
    put(root+68,blocks-reserved_end-1u);
    put(root+84,blocks);
    put(root+88,4);
    memcpy(reserve,"BM",2);
    memcpy(extension,"EX",2);
    for(uint32_t group=0;group<6u;++group) {
        uint32_t address=6u+2u*group;
        put(root+96u+4u*group,address);
        unsigned char *index=image+address*sector;
        memcpy(index,"MI",2);
        put(index+8,group);
        uint32_t first=group*index_slots;
        for(uint32_t n=first;n<pages && n-first<index_slots;++n) {
            uint32_t position=18u+2u*n;
            put(index+12u+4u*(n-first),position);
            unsigned char *page=image+position*sector;
            memcpy(page,"BM",2);
            put(page+8,n);
            memset(page+12,0xff,width-12u);
            if(n==pages-1u)page[12]&=0x7fu;
        }
    }
    /* The reader only touches the reserved-area metadata within image.
     * Its logical volume length includes the sixth index, beyond 4 GiB. */
    assert(dolly_block_open_backend(length,read_memory,close_memory,image,&source)==DOLLY_BLOCK_OK);
    assert((uint64_t)last*sector>UINT32_MAX);
    assert(!dolly_pfs3_copy_plan(source,0,length,&report,NULL,collect_range,&ranges,&fingerprint));
    assert(ranges.count==2u && ranges.offsets[0]==0 && ranges.lengths[0]==reserved_end*sector);
    assert(ranges.offsets[1]==(uint64_t)last*sector && ranges.lengths[1]==sector);
    assert(!dolly_allocation_verify_copy(source,0,length,type,sector,fingerprint));
    char label[32];
    assert(!dolly_pfs3_mount_info(source,0,length,label) && !strcmp(label,"Large"));
    DollyBlockSource *staged=NULL;
    assert(!dolly_pfs3_open_resized_source(source,0,length,length+sector,&resize,&staged,NULL));
    assert(staged && resize.destination_index_blocks==6u && resize.index_limit==104u &&
           resize.destination_free==blocks-reserved_end);
    dolly_block_close(staged);

    unsigned char *sixth=image+16u*sector;
    put(sixth+12,0);
    assert(strstr(dolly_allocation_verify_copy(source,0,length,type,sector,fingerprint),"bitmap page"));
    put(sixth+12,18u+2u*(pages-1u));
    put(root+116,0);
    assert(strstr(dolly_allocation_verify_copy(source,0,length,type,sector,fingerprint),"bitmap index"));
    put(root+116,16);
    put(extension+28,1u);
    assert(strstr(dolly_allocation_verify_copy(source,0,length,type,sector,fingerprint),"pending operation"));
    put(extension+28,0);
    reserve[12]|=1u; /* Reserved slot 7 contains the sixth bitmap index. */
    put(root+60,1);
    assert(strstr(dolly_allocation_verify_copy(source,0,length,type,sector,fingerprint),"bitmap index"));
    reserve[12]=0;
    put(root+60,0);

    /* Delete-directory entries reference anodes via EX -> SB -> IB -> AB.
     * Their referenced sectors can be free in the main allocation bitmap. */
    image[(18u+2u*(pages-1u))*sector+12]=0xff;
    put(root+68,blocks-reserved_end);
    put(root+4,1u|2u|8u|16u|32u|128u);
    put(root+80,2552);
    put(extension+64,2554);
    unsigned char *deleted=image+2552u*sector,*super=image+2554u*sector;
    unsigned char *anode_index=image+2556u*sector,*anodes=image+2558u*sector;
    memcpy(deleted,"DD",2);
    put(deleted+32,6);
    put(deleted+36,sector);
    memcpy(super,"SB",2);
    put(super+12,2556);
    memcpy(anode_index,"IB",2);
    put(anode_index+12,2558);
    memcpy(anodes,"AB",2);
    put(anodes+16+6u*12u,1);
    put(anodes+20+6u*12u,last);
    assert(!dolly_pfs3_resize_preview(source,0,length,length-sector,&resize,NULL));
    assert(resize.issues==DOLLY_PFS3_RESIZE_DELETED_TAIL && resize.deleted_outside==1u);
    put(super+8,1u);
    assert(!dolly_pfs3_resize_preview(source,0,length,length-sector,&resize,NULL));
    assert(resize.issues==DOLLY_PFS3_RESIZE_DELETED_MAP && !resize.deleted_outside);
    put(deleted+32,0);
    assert(!dolly_pfs3_open_resized_source(source,0,length,length-sector,&resize,&staged,NULL));
    assert(staged && resize.destination_index_blocks==5u && resize.released_reserved_blocks==2u);
    dolly_block_close(staged);
    dolly_block_close(source);
}

static void sign(unsigned char *p,uint32_t bytes,uint32_t type,uint32_t self) {
    put(p,type);
    put(p+4,0);
    put(p+8,self);
    uint32_t sum=1;
    for(uint32_t i=0;i<bytes;i+=4u)
        sum+=(uint32_t)p[i]<<24 | (uint32_t)p[i+1]<<16 | (uint32_t)p[i+2]<<8 | p[i+3];
    put(p+4,0u-sum);
}

static void sign_sfs2(unsigned char *p,uint32_t width,uint32_t type,uint32_t self) {
    sign(p,width,type,self);
    uint32_t checksum=(uint32_t)p[4]<<24 | (uint32_t)p[5]<<16 | (uint32_t)p[6]<<8 | p[7];
    put(p+4,checksum-1u);
}

typedef struct SfsCopyCheck {
    unsigned index;
    uint32_t width;
    DollyBlockSource *relocated;
    unsigned char *target;
} SfsCopyCheck;

static int check_sfs_range(void *context,uint64_t offset,uint64_t length) {
    static const unsigned first[]={0,2,5,8,17,20},count[]={1,2,2,1,1,1};
    SfsCopyCheck *check=context;
    unsigned index=check->index++;
    assert(index<sizeof(first)/sizeof(*first));
    assert(offset==first[index]*check->width && length==count[index]*check->width);
    if(check->target)
        assert(dolly_block_read(check->relocated,offset,check->target+(size_t)offset,
                                (size_t)length).status==DOLLY_BLOCK_OK);
    return 1;
}

static void check_sfs_root_audit(DollyBlockSource *source,uint32_t start,uint32_t blocks,
    uint32_t type,uint32_t bs) {
    unsigned char *first=image+start,*last=first+(blocks-1u)*bs,*detached=first+bs;
    unsigned char original[4096];
    void (*seal)(unsigned char *,uint32_t,uint32_t,uint32_t)=
        type==0x53465302u?sign_sfs2:sign;
    DollySfsRootAudit audit;
    assert(!dolly_sfs_audit_roots(source,start,blocks*bs,start,type,bs,&audit));
    assert(audit.first==DOLLY_SFS_ROOT_CANDIDATE && audit.last==DOLLY_SFS_ROOT_CANDIDATE);
    assert(audit.anchors_agree && audit.allocation_checked && !audit.allocation_problem);
    assert(audit.last_block==blocks-1u);

    /* A detached, checksum-valid signature cannot replace the first root. */
    memcpy(original,detached,bs);
    memcpy(detached,first,bs);
    seal(detached,bs,type,1);
    first[4]^=1u;
    assert(!dolly_sfs_audit_roots(source,start,blocks*bs,start,type,bs,&audit));
    assert(audit.first==DOLLY_SFS_ROOT_BAD_CHECKSUM && audit.last==DOLLY_SFS_ROOT_CANDIDATE);
    assert(!audit.anchors_agree && !audit.allocation_checked);
    first[4]^=1u;
    memcpy(detached,original,bs);

    /* Equally plausible geometry isn't permission to choose either tree. */
    memcpy(original,last,bs);
    put(last+112,7);
    seal(last,bs,type,blocks-1u);
    assert(!dolly_sfs_audit_roots(source,start,blocks*bs,start,type,bs,&audit));
    assert(audit.first==DOLLY_SFS_ROOT_CANDIDATE && audit.last==DOLLY_SFS_ROOT_CANDIDATE);
    assert(!audit.anchors_agree && !audit.allocation_checked);
    memcpy(last,original,bs);

    unsigned char *transaction=first+5u*bs;
    memcpy(original,transaction,bs);
    seal(transaction,bs,0x54524641u,5);
    assert(!dolly_sfs_audit_roots(source,start,blocks*bs,start,type,bs,&audit));
    assert(audit.anchors_agree && !audit.allocation_checked && audit.allocation_problem);
    assert(strstr(audit.allocation_problem,"pending transaction"));
    memcpy(transaction,original,bs);

    assert(!dolly_sfs_audit_roots(source,start,blocks*bs,start+bs,type,bs,&audit));
    assert(audit.first==DOLLY_SFS_ROOT_WRONG_GEOMETRY && audit.last==DOLLY_SFS_ROOT_WRONG_GEOMETRY);
    assert(!audit.allocation_checked);
}

static void test_sfs(DollyBlockSource *source,uint32_t bs) {
    const uint32_t start=2048,blocks=21,type=0x53465300u;
    unsigned char *root=image+start,*end=root+(blocks-1u)*bs,*map=root+8u*bs,*object=root+3u*bs;
    unsigned char *transaction=root+5u*bs;
    DollyAllocationReport report;
    DollySfsResizeReport resized;
    memset(image,0,sizeof(image));
    root[13]=3;
    put(root+36,start);
    put(root+44,start+blocks*bs);
    put(root+48,blocks);
    put(root+52,bs);
    put(root+96,8);
    put(root+100,2);
    put(root+104,3);
    put(root+108,17);
    put(root+112,6);
    memcpy(end,root,bs);
    end[15]=3;
    sign(root,bs,type,0);
    sign(end,bs,type,blocks-1u);
    put(object+28,1);
    object[48]=128;
    memcpy(object+49,"Test SFS\0Root comment",sizeof("Test SFS\0Root comment"));
    put(object+bs-28u,13);
    sign(object,bs,0x4f424a43u,3);
    map[12]=0x49u;
    map[13]=0x7fu;
    map[14]=0xb0u;
    sign(map,bs,0x42544d50u,8);
    assert(!dolly_allocation_probe(source,start,blocks*bs,type,bs,2,16u*bs,&report,NULL));
    assert(report.occupied==8 && report.highest_occupied==20 && report.outside_destination==2 && report.end_root_outside);
    assert(report.copy_ranges==6 && report.first_range.first==0 && report.first_range.blocks==1);
    assert(report.last_range.first==20 && report.last_range.blocks==1);
    DollyBlockSource *relative=NULL,*relocated=NULL;
    assert(dolly_block_open_backend(blocks*bs,read_memory,close_memory,root,&relative)==DOLLY_BLOCK_OK);
    const uint64_t moved=UINT64_C(0x100020000);
    SfsCopyCheck check={.width=bs};
    DollySfsVolume volume;
    char overwrite_label[32];
    put(transaction+12,7);
    sign(transaction,bs,0x54524641u,5);
    assert(dolly_sfs_overwrite_info(source,start,blocks*bs,type,bs,overwrite_label));
    assert(!strcmp(overwrite_label,"Test SFS") && last_read_end==start+4u*bs);
    ++root[4];
    assert(dolly_sfs_overwrite_info(source,start,blocks*bs,type,bs,overwrite_label));
    assert(!strcmp(overwrite_label,"Test SFS"));
    ++end[4];
    assert(!dolly_sfs_overwrite_info(source,start,blocks*bs,type,bs,overwrite_label));
    assert(!overwrite_label[0]);
    --end[4];
    --root[4];
    assert(!dolly_sfs_overwrite_info(source,start,(blocks-1u)*bs,type,bs,overwrite_label));
    assert(strstr(dolly_sfs_copy_plan(relative,start,0x53465300u,bs,&report,NULL,check_sfs_range,&check,NULL),
                  "pending transaction"));
    assert(strstr(dolly_sfs_volume_info(source,start,blocks*bs,type,bs,&volume),"pending transaction"));
    assert(strstr(dolly_sfs_open_resized_source(source,start,blocks*bs,start,moved,23u*bs,type,bs,
                                                &relocated,&resized,NULL),"pending transaction"));
    assert(!relocated);
    assert(!volume.object_block && !volume.label[0]);
    assert(!report.blocks && !check.index);
    put(transaction+12,0);
    sign(transaction,bs,0x54524f4bu,5);
    ++transaction[4];
    assert(strstr(dolly_sfs_copy_plan(relative,start,0x53465300u,bs,&report,NULL,check_sfs_range,&check,NULL),
                  "transaction marker"));
    assert(!report.blocks && !check.index);
    --transaction[4];
    map[12]|=0x04u;
    sign(map,bs,0x42544d50u,8);
    assert(strstr(dolly_sfs_copy_plan(relative,start,0x53465300u,bs,&report,NULL,check_sfs_range,&check,NULL),
                  "metadata as free"));
    assert(!report.blocks && !check.index);
    map[12]&=0xfbu;
    sign(map,bs,0x42544d50u,8);
    assert(!dolly_sfs_volume_info(source,start,blocks*bs,type,bs,&volume));
    assert(volume.object_block==3 && !strcmp(volume.label,"Test SFS"));
    check_sfs_root_audit(source,start,blocks,type,bs);
    object[49]=':';
    sign(object,bs,0x4f424a43u,3);
    assert(dolly_sfs_overwrite_info(source,start,blocks*bs,type,bs,overwrite_label));
    assert(!overwrite_label[0]);
    assert(strstr(dolly_sfs_volume_info(source,start,blocks*bs,type,bs,&volume),"volume label"));
    assert(!volume.object_block && !volume.label[0]);
    object[49]='T';
    sign(object,bs,0x4f424a43u,3);
    unsigned char original[4096];
    memcpy(original,object,bs);
    assert(!dolly_sfs_rename_volume(object,type,bs,4,"Test SFS","Copy_of_Test SFS"));
    assert(!dolly_sfs_rename_volume(object,type,bs,3,"Other","Copy_of_Test SFS"));
    assert(!dolly_sfs_rename_volume(object,type,bs,3,"Test SFS","Invalid:label"));
    assert(!memcmp(original,object,bs));
    assert(dolly_sfs_rename_volume(object,type,bs,3,"Test SFS","Copy_of_Test SFS"));
    assert(!memcmp(object+49,"Copy_of_Test SFS\0Root comment",sizeof("Copy_of_Test SFS\0Root comment")));
    assert(!memcmp(original+8,object+8,41));
    assert(!memcmp(original+bs-36,object+bs-36,36));
    assert(!dolly_sfs_volume_info(source,start,blocks*bs,type,bs,&volume));
    assert(!strcmp(volume.label,"Copy_of_Test SFS"));
    assert(dolly_sfs_rename_volume(object,type,bs,3,"Copy_of_Test SFS","Test SFS"));
    assert(!memcmp(original,object,bs));
    object[49+sizeof("Test SFS\0Root comment")]=0x80;
    sign(object,bs,0x4f424a43u,3);
    memcpy(original,object,bs);
    assert(!dolly_sfs_rename_volume(object,type,bs,3,"Test SFS","Copy_of_Test SFS"));
    assert(!memcmp(original,object,bs));
    object[49+sizeof("Test SFS\0Root comment")]=0;
    sign(object,bs,0x4f424a43u,3);
    uint32_t fingerprint;
    assert(!dolly_sfs_copy_plan(relative,start,0x53465300u,bs,&report,NULL,check_sfs_range,&check,&fingerprint));
    assert(!dolly_allocation_verify_copy(source,start,blocks*bs,type,bs,fingerprint));
    assert(dolly_sfs_rename_volume(object,type,bs,3,"Test SFS","Copy_of_Test SFS"));
    assert(strstr(dolly_allocation_verify_copy(source,start,blocks*bs,type,bs,fingerprint),"differs"));
    assert(dolly_sfs_rename_volume(object,type,bs,3,"Copy_of_Test SFS","Test SFS"));
    assert(check.index==6);
    assert(!dolly_sfs_open_relocated_source(source,start,blocks*bs,start,moved,0x53465300u,bs,&relocated));
    static unsigned char copied[21u*4096u];
    memset(copied,0xa5,sizeof(copied));
    check=(SfsCopyCheck){.width=bs,.relocated=relocated,.target=copied};
    assert(!dolly_sfs_copy_plan(relocated,moved,0x53465300u,bs,&report,NULL,check_sfs_range,&check,NULL));
    assert(report.occupied==8 && report.copy_ranges==6);
    assert(check.index==6);
    DollyBlockSource *target=NULL;
    assert(dolly_block_open_backend(blocks*bs,read_memory,close_memory,copied,&target)==DOLLY_BLOCK_OK);
    assert(!dolly_sfs_copy_plan(target,moved,0x53465300u,bs,&report,NULL,NULL,NULL,NULL));
    assert(report.occupied==8);
    for(unsigned n=0;n<blocks;++n) {
        if(n==0 || n==blocks-1u)continue;
        unsigned char *data=copied+n*bs;
        if(map[12u+n/8u] & (128u>>(n%8u))) {
            for(unsigned i=0;i<bs;++i)assert(data[i]==0xa5u);
        } else assert(!memcmp(data,root+n*bs,bs));
    }
    dolly_block_close(target);
    assert(strstr(dolly_sfs_copy_plan(relocated,start,0x53465300u,bs,&report,NULL,NULL,NULL,NULL),"absolute positions"));
    unsigned char probe[64];
    assert(dolly_block_read(relocated,bs-16u,probe,sizeof(probe)).status==DOLLY_BLOCK_OK);
    assert(!memcmp(probe,root+bs-16u,sizeof(probe)));
    assert(dolly_block_read(relocated,(blocks-1u)*bs-16u,probe,sizeof(probe)).status==DOLLY_BLOCK_OK);
    assert(!memcmp(probe,end-16u,16));
    assert(probe[16+35]==1u && probe[16+39]==0u && probe[16+38]==0u && probe[16+37]==2u);
    dolly_block_close(relocated);
    assert(strstr(dolly_sfs_open_relocated_source(relative,0,blocks*bs,start,UINT64_MAX-511u,0x53465300u,bs,&relocated),"extent"));
    assert(!relocated);
    assert(!dolly_sfs_copy_plan(relative,start,0x53465300u,bs,&report,NULL,NULL,NULL,NULL));
    DollyBlockSource *grown=NULL,*shrunk=NULL;
    assert(!dolly_sfs_open_resized_source(source,start,blocks*bs,start,moved,23u*bs,type,bs,&grown,&resized,NULL));
    assert(resized.allocation.blocks==23 && resized.allocation.occupied==8 && resized.allocation.highest_occupied==22);
    unsigned char cleared[4096];
    assert(dolly_block_read(grown,22u*bs+14u,cleared,2).status==DOLLY_BLOCK_OK);
    assert(!cleared[0] && cleared[1]==3);
    assert(dolly_block_read(grown,(blocks-1u)*bs,cleared,bs).status==DOLLY_BLOCK_OK);
    for(size_t i=0;i<bs;++i)assert(!cleared[i]);
    assert(dolly_block_read(grown,blocks*bs,cleared,bs).status==DOLLY_BLOCK_OK);
    for(size_t i=0;i<bs;++i)assert(!cleared[i]);
    assert(!dolly_sfs_open_resized_source(grown,0,23u*bs,moved,start,19u*bs,type,bs,&shrunk,&resized,NULL));
    assert(resized.allocation.blocks==19 && resized.allocation.occupied==8 && resized.allocation.highest_occupied==18);
    static unsigned char written[2048+19*4096u];
    DollyBlockSource *verified_target=NULL;
    assert(dolly_block_read(shrunk,0,written+start,19u*bs).status==DOLLY_BLOCK_OK);
    assert(dolly_block_open_backend(sizeof(written),read_memory,close_memory,written,&verified_target)==DOLLY_BLOCK_OK);
    assert(!dolly_sfs_verify_resize(verified_target,start,19u*bs,type,&resized));
    unsigned char *written_end=written+start+18u*bs;
    ++written_end[15];
    sign(written_end,bs,type,18u);
    assert(strstr(dolly_sfs_verify_resize(verified_target,start,19u*bs,type,&resized),"differs"));
    dolly_block_close(verified_target);
    dolly_block_close(shrunk);
    dolly_block_close(grown);
    const uint32_t new_page_blocks=(bs-12u)*8u+1u;
    assert(!dolly_sfs_open_resized_source(source,start,blocks*bs,start,moved,(uint64_t)new_page_blocks*bs,
                                           type,bs,&grown,&resized,NULL));
    assert(resized.allocation.blocks==new_page_blocks && resized.allocation.occupied==9);
    assert(resized.source_bitmap_pages==1 && resized.destination_bitmap_pages==2);
    dolly_block_close(grown);
    assert(strstr(dolly_sfs_open_resized_source(source,start,blocks*bs,start,moved,18u*bs,type,bs,&shrunk,
                                                &resized,NULL),"occupied blocks"));
    assert(!shrunk && !resized.allocation.blocks);
    put(object+bs-32u,1);
    sign(object,bs,0x4f424a43u,3);
    assert(strstr(dolly_sfs_open_resized_source(source,start,blocks*bs,start,moved,19u*bs,type,bs,&shrunk,
                                                &resized,NULL),"recycle bin"));
    assert(!shrunk);
    root[20]=end[20]=0x40;
    sign(root,bs,type,0);
    sign(end,bs,type,blocks-1u);
    put(object+bs-36u,1);
    sign(object,bs,0x4f424a43u,3);
    assert(!dolly_sfs_open_resized_source(source,start,blocks*bs,start,moved,19u*bs,type,bs,&shrunk,
                                          &resized,NULL));
    assert(resized.recycled_files==1 && resized.recycled_blocks==1);
    assert(dolly_block_read(shrunk,4u*bs-36u,cleared,8).status==DOLLY_BLOCK_OK);
    assert(cleared[3]==1u && cleared[7]==1u);
    dolly_block_close(shrunk);
    assert(strstr(dolly_sfs_open_resized_source(source,start,blocks*bs,start,moved,18u*bs,type,bs,&shrunk,
                                                &resized,NULL),"occupied blocks"));
    assert(!shrunk);

    /* SFS/0 uses 14-byte extents and 32-bit file sizes for all tested block sizes. */
    unsigned char *directory=root+9u*bs,*bin=root+10u*bs,*tree=root+17u*bs,*index=root+6u*bs;
    put(object+40,9u);
    put(object+bs-28u,10u);
    put(directory+12,1u);
    put(directory+28,2u);
    put(directory+40,10u);
    directory[48]=128u;
    memcpy(directory+49,".recycled",sizeof(".recycled"));
    put(bin+12,2u);
    put(bin+28,4u);
    put(bin+36,18u);
    put(bin+40,bs);
    memcpy(bin+49,"Removed",sizeof("Removed"));
    put(index+12,1u);
    put(index+16,1u);
    put(index+20,3u);
    put(index+30,9u);
    put(index+50,10u);
    tree[13]=tree[14]=1u;
    tree[15]=14u;
    put(tree+16,18u);
    put(tree+24,UINT32_C(0x80000004));
    tree[29]=1u;
    map[13]&=(unsigned char)~0x60u;
    map[14]&=(unsigned char)~0x20u;
    sign(object,bs,0x4f424a43u,3);
    sign(directory,bs,0x4f424a43u,9);
    sign(bin,bs,0x4f424a43u,10);
    sign(tree,bs,0x424e4443u,17);
    sign(index,bs,0x4e444320u,6);
    sign(map,bs,0x42544d50u,8);
    assert(strstr(dolly_sfs_open_resized_source(source,start,blocks*bs,start,moved,19u*bs,type,bs,
                                                &shrunk,&resized,NULL),"occupied blocks"));
    assert(!shrunk && resized.recycled_tail_verified && resized.recycled_tail_blocks==1u);
    assert(resized.placement_minimum==20u && resized.placement_minimum_without_recycled==19u);
    assert(dolly_sfs_resize_can_try_recycle(&resized,19u*bs,bs));
    assert(!dolly_sfs_resize_can_try_recycle(&resized,18u*bs,bs));
    DollySfsResizeReport mixed_tail=resized;
    ++mixed_tail.shrink_tail_occupied;
    assert(!dolly_sfs_resize_can_try_recycle(&mixed_tail,19u*bs,bs));

    unsigned char *admin=root+2u*bs;
    admin[20]=32u;
    put(admin+24,2u);
    put(admin+28,UINT32_C(0xff800000));
    sign(admin,bs,0x41444d43u,2u);
    memset(root+18u*bs,0xa5,bs);
    uint32_t direct_released=0;
    UnreadableExtent unreadable={start+18u*bs,start+19u*bs};
    DollyBlockSource *source_with_bad_recycled=NULL;
    assert(dolly_block_open_backend(sizeof(image),read_except_extent,close_memory,&unreadable,
                                    &source_with_bad_recycled)==DOLLY_BLOCK_OK);
    assert(!dolly_sfs_open_without_recycled(source_with_bad_recycled,start,blocks*bs,start,moved,20u*bs,type,bs,
                                            &resized,&direct_released,&shrunk));
    assert(direct_released==1u && resized.allocation.blocks==20u);
    assert(dolly_block_read(shrunk,18u*bs,cleared,bs).status==DOLLY_BLOCK_OK);
    for(unsigned i=0;i<bs;++i)assert(!cleared[i] && root[18u*bs+i]==0xa5);
    assert(dolly_block_read(shrunk,9u*bs+40u,cleared,4).status==DOLLY_BLOCK_OK && !cleared[3]);
    assert(dolly_block_read(shrunk,6u*bs+50u,cleared,4).status==DOLLY_BLOCK_OK && !cleared[3]);
    assert(dolly_block_read(shrunk,17u*bs+12u,cleared,2).status==DOLLY_BLOCK_OK && !cleared[1]);
    assert(directory[43]==10u && index[53]==10u && tree[13]==1u);
    dolly_block_close(shrunk);
    dolly_block_close(source_with_bad_recycled);
    assert(!dolly_sfs_open_without_recycled(source,start,blocks*bs,start,moved,19u*bs,type,bs,
                                            &resized,&direct_released,&shrunk));
    assert(direct_released==1u && resized.allocation.blocks==19u);
    dolly_block_close(shrunk);
    put(admin+28,UINT32_C(0xff000000));
    sign(admin,bs,0x41444d43u,2u);
    assert(strstr(dolly_sfs_open_without_recycled(source,start,blocks*bs,start,moved,19u*bs,type,bs,
                  &resized,&direct_released,&shrunk),"administrative map"));
    assert(!shrunk && !direct_released);
    put(admin+28,UINT32_C(0xff800000));
    sign(admin,bs,0x41444d43u,2u);

    /* A handler-cleared working copy of this volume and a changed retained block. */
    unsigned char *purged=malloc(start+blocks*bs);
    assert(purged);
    memcpy(purged,image,start+blocks*bs);
    unsigned char *p=purged+start;
    put(p+4u*bs-36u,0);
    put(p+4u*bs-32u,0);
    put(p+4u*bs-28u,11u);
    put(p+9u*bs+40u,0);
    put(p+6u*bs+50u,0);
    p[17u*bs+13u]=0;
    p[8u*bs+14u]|=0x20u;
    sign(p+3u*bs,bs,0x4f424a43u,3u);
    sign(p+9u*bs,bs,0x4f424a43u,9u);
    sign(p+6u*bs,bs,0x4e444320u,6u);
    sign(p+17u*bs,bs,0x424e4443u,17u);
    sign(p+8u*bs,bs,0x42544d50u,8u);
    DollyBlockSource *working=NULL;
    uint32_t released=0;
    assert(dolly_block_open_backend(start+blocks*bs,read_memory,close_memory,purged,&working)==DOLLY_BLOCK_OK);
    assert(!dolly_sfs_check_purged_copy(source,working,start,blocks*bs,19u*bs,type,bs,&resized,&released));
    assert(released==1u && resized.allocation.blocks==19u);
    uint32_t expected_fingerprint=resized.staged_fingerprint;
    DollyBlockSource *flat_purged=NULL;
    assert(!dolly_sfs_open_relocated_source(working,start,blocks*bs,start,0,type,bs,&flat_purged));
    assert(!dolly_sfs_check_purged_copy(source,flat_purged,start,blocks*bs,19u*bs,type,bs,&resized,&released));
    assert(released==1u && resized.staged_fingerprint==expected_fingerprint);
    dolly_block_close(flat_purged);
    put(p+6u*bs+60u,10u);
    sign(p+6u*bs,bs,0x4e444320u,6u);
    assert(strstr(dolly_sfs_check_purged_copy(source,working,start,blocks*bs,19u*bs,type,bs,&resized,&released),
                  "unrelated object-index"));
    assert(!released);
    put(p+6u*bs+60u,0);
    sign(p+6u*bs,bs,0x4e444320u,6u);
    p[8u*bs+13u]|=0x20u;
    p[8u*bs+14u]&=(unsigned char)~0x20u;
    sign(p+8u*bs,bs,0x42544d50u,8u);
    assert(strstr(dolly_sfs_check_purged_copy(source,working,start,blocks*bs,19u*bs,type,bs,&resized,&released),
                  "allocation changes"));
    assert(!released);
    p[8u*bs+13u]&=(unsigned char)~0x20u;
    p[8u*bs+14u]|=0x20u;
    sign(p+8u*bs,bs,0x42544d50u,8u);
    p[10u*bs+100u]^=1u;
    assert(strstr(dolly_sfs_check_purged_copy(source,working,start,blocks*bs,19u*bs,type,bs,&resized,&released),
                  "retained block"));
    assert(!released);
    p[10u*bs+100u]^=1u;
    sign(p+5u*bs,bs,0x54525354u,5u);
    assert(strstr(dolly_sfs_check_purged_copy(source,working,start,blocks*bs,19u*bs,type,bs,&resized,&released),
                  "stored transaction"));
    assert(!released);
    dolly_block_close(working);
    free(purged);

    /* Recycle an object in an NDC tree with two branch levels. */
    const uint32_t slots=(bs-20u)/10u,branches=(bs-20u)/4u,units=bs/32u;
    const uint32_t recycled_id=2u*slots,recycled_record=20u+(slots-1u)*10u;
    unsigned char *branch=root+11u*bs,*live_leaf=root+12u*bs,*recycled_leaf=root+13u*bs;
    memcpy(live_leaf,index,bs);
    put(live_leaf+50,0);
    memset(index+20,0,bs-20u);
    put(index+16,slots*branches);
    put(index+20,11u*units+1u);
    put(branch+12,1u);
    put(branch+16,slots);
    put(branch+20,12u*units);
    put(branch+24,13u*units+1u);
    put(recycled_leaf+12,slots+1u);
    put(recycled_leaf+16,1u);
    put(recycled_leaf+recycled_record,10u);
    put(bin+28,recycled_id);
    put(tree+24,(UINT32_C(0x80000000)|recycled_id));
    map[13]&=(unsigned char)~0x1cu;
    put(admin+28,UINT32_C(0xfff00000));
    put(object+bs-28u,7u);
    sign(index,bs,0x4e444320u,6);
    sign(branch,bs,0x4e444320u,11);
    sign(live_leaf,bs,0x4e444320u,12);
    sign(recycled_leaf,bs,0x4e444320u,13);
    sign(bin,bs,0x4f424a43u,10);
    sign(tree,bs,0x424e4443u,17);
    sign(map,bs,0x42544d50u,8);
    sign(admin,bs,0x41444d43u,2);
    sign(object,bs,0x4f424a43u,3);
    assert(!dolly_sfs_open_without_recycled(source,start,blocks*bs,start,moved,19u*bs,type,bs,
                                            &resized,&direct_released,&shrunk));
    assert(direct_released==1u && resized.allocation.blocks==19u);
    unsigned char branch_pointer[4];
    put(branch_pointer,11u*units);
    assert(dolly_block_read(shrunk,6u*bs+20u,cleared,4).status==DOLLY_BLOCK_OK && !memcmp(cleared,branch_pointer,4));
    put(branch_pointer,13u*units);
    assert(dolly_block_read(shrunk,11u*bs+24u,cleared,4).status==DOLLY_BLOCK_OK && !memcmp(cleared,branch_pointer,4));
    assert(dolly_block_read(shrunk,12u*bs,cleared,bs).status==DOLLY_BLOCK_OK && !memcmp(cleared,live_leaf,bs));
    assert(dolly_block_read(shrunk,13u*bs+recycled_record,cleared,10).status==DOLLY_BLOCK_OK);
    for(unsigned i=0;i<10u;++i)assert(!cleared[i]);
    assert((index[23]&1u) && (branch[27]&1u) && recycled_leaf[recycled_record+3u]==10u);
    dolly_block_close(shrunk);
    put(live_leaf+24,recycled_id);
    sign(live_leaf,bs,0x4e444320u,12);
    assert(strstr(dolly_sfs_open_without_recycled(source,start,blocks*bs,start,moved,19u*bs,type,bs,
                  &resized,&direct_released,&shrunk),"live object links to a recycled entry"));
    assert(!shrunk && !direct_released);

    put(object+40,0);
    put(object+bs-28u,13u);
    map[13]=0x7fu;
    map[14]=0xb0u;
    sign(map,bs,0x42544d50u,8);

    put(object+bs-36u,blocks);
    sign(object,bs,0x4f424a43u,3);
    assert(strstr(dolly_sfs_open_resized_source(source,start,blocks*bs,start,moved,19u*bs,type,bs,&shrunk,
                                                &resized,NULL),"recycle bin"));
    assert(!shrunk);
    put(object+bs-36u,0);
    put(object+bs-32u,0);
    sign(object,bs,0x4f424a43u,3);
    assert(!dolly_sfs_copy_plan(relative,start,0x53465300u,bs,&report,NULL,NULL,NULL,NULL));
    map[14]|=0x08u;
    sign(map,bs,0x42544d50u,8);
    assert(strstr(dolly_allocation_probe(source,start,blocks*bs,type,bs,2,16u*bs,&report,NULL),"metadata as free"));
    put(root+36,start+bs);
    sign(root,bs,type,0);
    assert(strstr(dolly_allocation_probe(source,start,blocks*bs,type,bs,2,16u*bs,&report,NULL),"absolute positions"));
    put(root+36,start);
    sign(root,bs,type,0);
    ++end[4];
    assert(strstr(dolly_sfs_open_relocated_source(relative,0,blocks*bs,start,moved,0x53465300u,bs,&relocated),"end root"));
    assert(!relocated);
    assert(strstr(dolly_allocation_probe(source,start,blocks*bs,type,bs,2,16u*bs,&report,NULL),"end root"));
    assert(strstr(dolly_allocation_probe(source,start+512,blocks*bs,type,bs,2,16u*bs,&report,NULL),"start root"));
    assert(strstr(dolly_allocation_probe(source,start,blocks*bs,type+1u,bs,2,16u*bs,&report,NULL),"separate root"));
    assert(!report.blocks);

    const uint32_t sfs2=type+2u;
    root[13]=end[13]=4;
    sign_sfs2(root,bs,sfs2,0);
    sign_sfs2(end,bs,sfs2,blocks-1u);
    memset(object+48,0,32);
    object[50]=128;
    memcpy(object+51,"SFS2",sizeof("SFS2"));
    sign_sfs2(object,bs,0x4f424a43u,3);
    map[14]&=(unsigned char)~0x08u;
    sign_sfs2(map,bs,0x42544d50u,8);
    sign_sfs2(transaction,bs,0x54524f4bu,5);
    assert(!dolly_allocation_probe(source,start,blocks*bs,sfs2,bs,2,16u*bs,&report,NULL));
    check_sfs_root_audit(source,start,blocks,sfs2,bs);
    assert(report.occupied==8 && report.outside_destination==2 && report.copy_ranges==6);
    assert(strstr(dolly_sfs_copy_plan(relative,start,0x53465300u,bs,&report,NULL,NULL,NULL,NULL),"start root"));
    sign_sfs2(transaction,bs,0x54524641u,5);
    assert(strstr(dolly_allocation_probe(source,start,blocks*bs,sfs2,bs,2,16u*bs,&report,NULL),
                  "pending transaction"));
    sign_sfs2(transaction,bs,0x54524f4bu,5);
    sign(map,bs,0x42544d50u,8);
    assert(strstr(dolly_allocation_probe(source,start,blocks*bs,sfs2,bs,2,16u*bs,&report,NULL),
                  "bitmap page"));
    assert(dolly_sfs_overwrite_info(source,start,blocks*bs,sfs2,bs,overwrite_label));
    assert(!strcmp(overwrite_label,"SFS2") && last_read_end==start+4u*bs);
    assert(!report.blocks);
    sign_sfs2(map,bs,0x42544d50u,8);
    uint32_t sfs2_fingerprint;
    assert(!dolly_sfs_copy_plan(relative,start,sfs2,bs,&report,NULL,NULL,NULL,&sfs2_fingerprint));
    assert(!dolly_allocation_verify_copy(source,start,blocks*bs,sfs2,bs,sfs2_fingerprint));
    for(unsigned size=19u;size<=23u;size+=4u) {
        assert(!dolly_sfs_open_resized_source(relative,0,blocks*bs,start,0,size*bs,sfs2,bs,
                                            &relocated,&resized,NULL));
        assert(resized.allocation.blocks==size);
        assert(!dolly_sfs_verify_resize(relocated,0,size*bs,sfs2,&resized));
        dolly_block_close(relocated);
    }
    dolly_block_close(relative);
}

static void test_sfs_512_page_boundary(void) {
    enum { width=512, coverage=(width-12)*8, blocks=coverage+3 };
    const uint64_t start=UINT64_C(0x100020000);
    const uint64_t length=(uint64_t)blocks*width;
    const uint32_t type=0x53465300u;
    unsigned char *root=image,*end=image+(blocks-1u)*width;
    unsigned char *object=image+3u*width,*transaction=image+5u*width;
    unsigned char *first=image+7u*width,*second=image+8u*width;
    DollyBlockSource *source=NULL;
    DollyAllocationReport report;
    DollySfsResizeReport resized;
    memset(image,0,sizeof(image));
    root[13]=3;
    put(root+32,(uint32_t)(start>>32));
    put(root+36,(uint32_t)start);
    put(root+40,(uint32_t)((start+length)>>32));
    put(root+44,(uint32_t)(start+length));
    put(root+48,blocks);
    put(root+52,width);
    put(root+96,7);
    put(root+100,2);
    put(root+104,3);
    put(root+108,6);
    put(root+112,1);
    memcpy(end,root,width);
    sign(root,width,type,0);
    sign(end,width,type,blocks-1u);
    put(object+28,1);
    object[48]=128;
    memcpy(object+49,"Boundary",sizeof("Boundary"));
    put(object+width-28u,blocks-13u);
    sign(object,width,0x4f424a43u,3);
    sign(transaction,width,0x54524f4bu,5);
    memset(first+12,0xff,width-12u);
    memset(second+12,0xff,width-12u);
    first[12]=0;
    first[13]=0x7f;
    first[width-1u]=0xfe;
    second[12]=0x1f;
    sign(first,width,0x42544d50u,7);
    sign(second,width,0x42544d50u,8);

    ObservedRanges ranges={0};
    assert(dolly_block_open_backend(length,read_memory,close_memory,image,&source)==DOLLY_BLOCK_OK);
    assert(!dolly_sfs_copy_plan(source,start,0x53465300u,width,&report,NULL,collect_range,&ranges,NULL));
    assert(report.occupied==13 && report.copy_ranges==2 && ranges.count==2);
    assert(ranges.offsets[0]==0 && ranges.lengths[0]==9u*width);
    assert(ranges.offsets[1]==(uint64_t)(coverage-1u)*width && ranges.lengths[1]==4u*width);
    DollyBlockSource *staged=NULL;
    assert(strstr(dolly_sfs_open_resized_source(source,0,length,start,start,
                  (uint64_t)coverage*width,type,width,&staged,&resized,NULL),"occupied blocks"));
    assert(!staged);
    assert(!dolly_sfs_open_resized_source(source,0,length,start,start,
                  length+width,type,width,&staged,&resized,NULL));
    assert(resized.allocation.blocks==blocks+1u && resized.allocation.occupied==13);
    dolly_block_close(staged);

    /* Remove the live tail data while retaining the old root and both bitmaps. */
    first[width-1u]=0xff;
    second[12]=0xdf;
    put(object+width-28u,blocks-10u);
    sign(object,width,0x4f424a43u,3);
    sign(first,width,0x42544d50u,7);
    sign(second,width,0x42544d50u,8);
    DollyBlockSource *reduced=NULL;
    assert(strstr(dolly_sfs_open_resized_source(source,0,length,start,start,
                  8u*width,type,width,&reduced,&resized,NULL),"no run of free blocks"));
    assert(!reduced);
    assert(!dolly_sfs_open_resized_source(source,0,length,start,start,
                  (uint64_t)coverage*width,type,width,&reduced,&resized,NULL));
    assert(resized.source_bitmap_pages==2 && resized.destination_bitmap_pages==1);
    assert(resized.allocation.occupied==9 && resized.allocation.blocks==coverage);
    unsigned char bits;
    assert(dolly_block_read(reduced,7u*width+13u,&bits,1).status==DOLLY_BLOCK_OK && bits==0xff);
    assert(!dolly_sfs_open_resized_source(reduced,0,(uint64_t)coverage*width,start,start,
                  (uint64_t)(2u*coverage+7u)*width,type,width,&staged,&resized,NULL));
    assert(resized.source_bitmap_pages==1 && resized.destination_bitmap_pages==3);
    assert(resized.allocation.occupied==11 && resized.allocation.blocks==2u*coverage+7u);
    dolly_block_close(staged);
    dolly_block_close(reduced);

    /* The next bitmap slot is now occupied by source data. */
    first[13]&=(unsigned char)~0x40u;
    image[9u*width+12u]=0x52;
    put(object+width-28u,blocks-11u);
    sign(object,width,0x4f424a43u,3);
    sign(first,width,0x42544d50u,7);
    const uint64_t expanded=(uint64_t)(2u*coverage+7u)*width;
    assert(!dolly_sfs_open_resized_source(source,0,length,start,start,expanded,type,width,&staged,&resized,NULL));
    assert(resized.source_bitmap_block==7 && resized.destination_bitmap_block==blocks);
    assert(resized.source_bitmap_pages==2 && resized.destination_bitmap_pages==3);
    assert(resized.allocation.occupied==12);
    assert(dolly_block_read(staged,(uint64_t)blocks*width+13u,&bits,1).status==DOLLY_BLOCK_OK && bits==0xbf);
    assert(dolly_block_read(staged,9u*width+12u,&bits,1).status==DOLLY_BLOCK_OK && bits==image[9u*width+12u]);
    assert(!dolly_sfs_open_resized_source(staged,0,expanded,start,start,
                  (uint64_t)(2u*coverage)*width,type,width,&reduced,&resized,NULL));
    assert(resized.source_bitmap_block==blocks && resized.destination_bitmap_block==blocks);
    assert(resized.source_bitmap_pages==3 && resized.destination_bitmap_pages==2);
    dolly_block_close(reduced);
    assert(!dolly_sfs_open_resized_source(staged,0,expanded,start,start,
                  (uint64_t)coverage*width,type,width,&reduced,&resized,NULL));
    assert(resized.source_bitmap_block==blocks && resized.destination_bitmap_block==7);
    assert(resized.source_bitmap_pages==3 && resized.destination_bitmap_pages==1);
    assert(resized.allocation.blocks==coverage && resized.allocation.occupied==10);
    assert(dolly_block_read(reduced,7u*width+13u,&bits,1).status==DOLLY_BLOCK_OK && bits==0xbf);
    assert(dolly_block_read(reduced,9u*width+12u,&bits,1).status==DOLLY_BLOCK_OK && bits==0x52);
    dolly_block_close(reduced);
    dolly_block_close(staged);

    const uint64_t near_boundary=(uint64_t)(2u*coverage)*width;
    assert(!dolly_sfs_open_resized_source(source,0,length,start,start,near_boundary,type,width,&reduced,&resized,NULL));
    assert(strstr(dolly_sfs_open_resized_source(reduced,0,near_boundary,start,start,
                  near_boundary+width,type,width,&staged,&resized,NULL),"more space in the added area"));
    assert(!staged);
    dolly_block_close(reduced);
    ++second[4];
    assert(strstr(dolly_sfs_copy_plan(source,start,0x53465300u,width,&report,NULL,NULL,NULL,NULL),"bitmap page"));
    assert(!report.blocks);
    root[13]=end[13]=4;
    sign_sfs2(root,width,type+2u,0);
    sign_sfs2(end,width,type+2u,blocks-1u);
    memset(object+48,0,32);
    object[50]=128;
    memcpy(object+51,"Boundary",sizeof("Boundary"));
    sign_sfs2(object,width,0x4f424a43u,3);
    sign_sfs2(transaction,width,0x54524f4bu,5);
    sign_sfs2(first,width,0x42544d50u,7);
    sign_sfs2(second,width,0x42544d50u,8);
    uint32_t original_fingerprint,staged_fingerprint;
    assert(!dolly_sfs_copy_plan(source,start,type+2u,width,&report,NULL,NULL,NULL,&original_fingerprint));
    assert(!dolly_sfs_open_relocated_source(source,0,length,start,0,type+2u,width,&staged));
    assert(!dolly_sfs_copy_plan(staged,0,type+2u,width,&report,NULL,NULL,NULL,&staged_fingerprint));
    assert(report.occupied==11 && staged_fingerprint!=original_fingerprint);
    assert(!dolly_allocation_verify_copy(staged,0,length,type+2u,width,staged_fingerprint));
    DollySfsVolume volume;
    assert(!dolly_sfs_volume_info(staged,0,length,type+2u,width,&volume));
    assert(volume.object_block==3 && !strcmp(volume.label,"Boundary"));
    assert(strstr(dolly_allocation_verify_copy(staged,0,length,type+2u,width,original_fingerprint),"differs"));
    dolly_block_close(staged);

    memcpy(object+60,"Root comment",sizeof("Root comment"));
    sign_sfs2(object,width,0x4f424a43u,3);
    unsigned char saved[512];
    memcpy(saved,object,sizeof(saved));
    assert(!dolly_sfs_rename_volume(object,type,width,3,"Boundary","Copy_of_Boundary"));
    assert(!dolly_sfs_rename_volume(object,type+2u,width,3,"Other","Copy_of_Boundary"));
    assert(!dolly_sfs_rename_volume(object,type+2u,width,3,"Boundary","Bad:name"));
    assert(!memcmp(object,saved,sizeof(saved)));
    assert(dolly_sfs_rename_volume(object,type+2u,width,3,"Boundary","Copy_of_Boundary"));
    assert(!strcmp((char *)object+68,"Root comment"));
    assert(!memcmp(object+8,saved+8,43));
    assert(!memcmp(object+width-36,saved+width-36,36));
    assert(!dolly_sfs_open_relocated_source(source,0,length,start,0,type+2u,width,&staged));
    assert(!dolly_sfs_volume_info(staged,0,length,type+2u,width,&volume));
    assert(!strcmp(volume.label,"Copy_of_Boundary"));
    assert(dolly_sfs_rename_volume(object,type+2u,width,3,"Copy_of_Boundary","Boundary"));
    assert(!memcmp(object,saved,sizeof(saved)));
    dolly_block_close(staged);

    const uint64_t growth=(uint64_t)(2u*coverage+7u)*width;
    assert(!dolly_sfs_open_resized_source(source,0,length,start,0,growth,type+2u,width,
                                        &staged,&resized,NULL));
    assert(resized.source_bitmap_pages==2 && resized.destination_bitmap_pages==3);
    assert(resized.destination_bitmap_block==blocks);
    assert(resized.allocation.blocks==2u*coverage+7u && resized.allocation.occupied==12);
    assert(!dolly_sfs_verify_resize(staged,0,growth,type+2u,&resized));
    assert(!dolly_sfs_open_resized_source(staged,0,growth,0,0,length,type+2u,width,
                                        &reduced,&resized,NULL));
    assert(resized.source_bitmap_block==blocks && resized.destination_bitmap_block<blocks-1u);
    assert(resized.destination_bitmap_pages==2 && resized.allocation.occupied==11);
    assert(resized.shrink_tail_checked && !resized.shrink_tail_occupied);
    assert(!dolly_sfs_verify_resize(reduced,0,length,type+2u,&resized));
    dolly_block_close(reduced);
    dolly_block_close(staged);

    /* An occupied block at the proposed new end root prevents the shrink. */
    assert(first[width-1u]&1u);
    first[width-1u]&=(unsigned char)~1u;
    root[20]=end[20]=64u;
    put(object+width-36u,2u);
    put(object+width-32u,1u);
    put(object+width-28u,blocks-12u);
    sign_sfs2(root,width,type+2u,0);
    sign_sfs2(end,width,type+2u,blocks-1u);
    sign_sfs2(first,width,0x42544d50u,7);
    sign_sfs2(object,width,0x4f424a43u,3);
    assert(strstr(dolly_sfs_open_resized_source(source,0,length,start,0,(uint64_t)coverage*width,
                                               type+2u,width,&staged,&resized,NULL),"occupied blocks"));
    assert(!staged);
    assert(resized.shrink_tail_checked && resized.shrink_tail_occupied==1u);
    assert(resized.recycled_files==1u && resized.recycled_blocks==2u);
    assert(!resized.recycled_tail_verified);

    unsigned char *tree=image+6u*width,*index=image+width;
    unsigned char *directory=image+10u*width,*bin=image+11u*width;
    put(object+40,10u);
    put(object+width-28u,blocks-15u);
    put(directory+12,1u);
    put(directory+28,2u);
    put(directory+40,11u);
    directory[50]=128u;
    memcpy(directory+51,".recycled",sizeof(".recycled"));
    put(bin+12,2u);
    put(bin+28,4u);
    put(bin+36,coverage-1u);
    bin[44]=4u; /* SFS/2 file size is 48 bits, here 1024 bytes. */
    memcpy(bin+51,"Removed",sizeof("Removed"));
    put(index+12,1u);
    put(index+16,1u);
    put(index+20,3u);
    put(index+30,10u);
    put(index+50,11u);
    tree[13]=tree[14]=1u;
    tree[15]=16u;
    put(tree+16,coverage-1u);
    put(tree+24,UINT32_C(0x80000004));
    put(tree+28,2u);
    first[13]&=(unsigned char)~0x30u;
    second[12]&=(unsigned char)~0x80u;
    sign_sfs2(object,width,0x4f424a43u,3);
    sign_sfs2(directory,width,0x4f424a43u,10);
    sign_sfs2(bin,width,0x4f424a43u,11);
    sign_sfs2(tree,width,0x424e4443u,6);
    sign_sfs2(index,width,0x4e444320u,1);
    sign_sfs2(first,width,0x42544d50u,7);
    sign_sfs2(second,width,0x42544d50u,8);
    assert(strstr(dolly_sfs_open_resized_source(source,0,length,start,0,(uint64_t)coverage*width,
                                               type+2u,width,&staged,&resized,NULL),"occupied blocks"));
    assert(!staged && resized.recycled_tail_verified && resized.recycled_tail_blocks==2u);
    assert(resized.placement_minimum==coverage+2u && resized.placement_minimum_without_recycled==13u);

    /* The .recycled entry and its data file can both live in later containers. */
    unsigned char *directory_next=image+12u*width,*bin_next=image+13u*width;
    memcpy(directory_next,directory,width);
    memcpy(bin_next,bin,width);
    memset(directory+24,0,width-24u);
    memset(bin+24,0,width-24u);
    put(directory+16,12u);
    put(directory+28,6u);
    memcpy(directory+51,"Other",sizeof("Other"));
    put(directory_next+20,10u);
    put(bin+16,13u);
    put(bin+28,5u);
    memcpy(bin+51,"Empty",sizeof("Empty"));
    put(bin_next+20,11u);
    put(index+30,12u);
    put(index+50,13u);
    put(index+60,11u);
    put(index+70,10u);
    put(object+width-32u,2u);
    put(object+width-28u,blocks-17u);
    first[13]&=(unsigned char)~0x0cu;
    sign_sfs2(object,width,0x4f424a43u,3);
    sign_sfs2(directory,width,0x4f424a43u,10);
    sign_sfs2(bin,width,0x4f424a43u,11);
    sign_sfs2(directory_next,width,0x4f424a43u,12);
    sign_sfs2(bin_next,width,0x4f424a43u,13);
    sign_sfs2(index,width,0x4e444320u,1);
    sign_sfs2(first,width,0x42544d50u,7);
    assert(strstr(dolly_sfs_open_resized_source(source,0,length,start,0,(uint64_t)coverage*width,
                                               type+2u,width,&staged,&resized,NULL),"occupied blocks"));
    assert(!staged && resized.recycled_tail_verified && resized.recycled_tail_blocks==2u);
    assert(resized.placement_minimum_without_recycled==15u);
    put(bin_next+20,0);
    sign_sfs2(bin_next,width,0x4f424a43u,13);
    assert(strstr(dolly_sfs_open_resized_source(source,0,length,start,0,(uint64_t)coverage*width,
                                               type+2u,width,&staged,&resized,NULL),"occupied blocks"));
    assert(!staged && !resized.recycled_tail_verified);
    put(bin_next+20,11u);
    put(bin_next+16,11u);
    sign_sfs2(bin_next,width,0x4f424a43u,13);
    assert(strstr(dolly_sfs_open_resized_source(source,0,length,start,0,(uint64_t)coverage*width,
                                               type+2u,width,&staged,&resized,NULL),"occupied blocks"));
    assert(!staged && !resized.recycled_tail_verified);
    put(bin_next+16,0);
    sign_sfs2(bin_next,width,0x4f424a43u,13);
    put(index+50,11u);
    sign_sfs2(index,width,0x4e444320u,1);
    assert(strstr(dolly_sfs_open_resized_source(source,0,length,start,0,(uint64_t)coverage*width,
                                               type+2u,width,&staged,&resized,NULL),"occupied blocks"));
    assert(!staged && !resized.recycled_tail_verified);
    put(index+50,13u);
    sign_sfs2(index,width,0x4e444320u,1);
    put(tree+24,UINT32_C(0x80000005));
    sign_sfs2(tree,width,0x424e4443u,6);
    assert(strstr(dolly_sfs_open_resized_source(source,0,length,start,0,(uint64_t)coverage*width,
                                               type+2u,width,&staged,&resized,NULL),"occupied blocks"));
    assert(!staged && !resized.recycled_tail_verified && resized.shrink_tail_occupied==2u);
    assert(!resized.placement_minimum && !resized.placement_minimum_without_recycled);

    /* Follow recycled extents across two leaves, with a live extent in the left leaf. */
    unsigned char *left=image+14u*width,*right=image+15u*width;
    memset(tree+12,0,width-12u);
    tree[13]=2u;
    tree[15]=8u;
    put(tree+20,14u);
    put(tree+24,coverage);
    put(tree+28,15u);
    left[13]=2u;
    left[14]=1u;
    left[15]=16u;
    put(left+16,16u);
    put(left+28,1u);
    put(left+32,coverage-1u);
    put(left+36,coverage);
    put(left+40,UINT32_C(0x80000004));
    put(left+44,1u);
    right[13]=right[14]=1u;
    right[15]=16u;
    put(right+16,coverage);
    put(right+24,coverage-1u);
    put(right+28,1u);
    first[13]&=(unsigned char)~3u;
    first[14]&=(unsigned char)~128u;
    put(object+width-28u,blocks-20u);
    sign_sfs2(object,width,0x4f424a43u,3);
    sign_sfs2(first,width,0x42544d50u,7);
    sign_sfs2(left,width,0x424e4443u,14);
    sign_sfs2(right,width,0x424e4443u,15);
    sign_sfs2(tree,width,0x424e4443u,6);
    assert(strstr(dolly_sfs_open_resized_source(source,0,length,start,0,(uint64_t)coverage*width,
                                               type+2u,width,&staged,&resized,NULL),"occupied blocks"));
    assert(!staged && resized.recycled_tail_verified && resized.recycled_tail_blocks==2u);
    assert(resized.placement_minimum==coverage+2u && resized.placement_minimum_without_recycled==18u);
    unsigned char *admin=image+2u*width,rebuilt[512],expected[4];
    const uint64_t target=(uint64_t)coverage*width;
    uint32_t released;
    admin[20]=32u;
    put(admin+24,2u);
    put(admin+28,UINT32_C(0xfff80000)); /* Child block 15 is missing. */
    sign_sfs2(admin,width,0x41444d43u,2);
    assert(strstr(dolly_sfs_open_without_recycled(source,0,length,start,0,target,type+2u,width,
        &resized,&released,&staged),"administrative map"));
    assert(!staged && !released);
    put(admin+28,UINT32_C(0xfffc0000));
    sign_sfs2(admin,width,0x41444d43u,2);
    assert(!dolly_sfs_open_without_recycled(source,0,length,start,0,target,type+2u,width,
        &resized,&released,&staged));
    assert(released==2u && resized.allocation.blocks==coverage);
    assert(dolly_block_read(staged,6u*width,rebuilt,width).status==DOLLY_BLOCK_OK);
    assert(rebuilt[13]==1u && rebuilt[14]==1u && rebuilt[15]==16u);
    assert(!memcmp(rebuilt+16,left+16,16u));
    assert(dolly_block_read(staged,2u*width+28u,rebuilt,4).status==DOLLY_BLOCK_OK);
    put(expected,UINT32_C(0xffa00000)); /* Return both old leaves and both bin blocks to ADMC. */
    assert(!memcmp(rebuilt,expected,4u));
    assert(tree[13]==2u && !tree[14] && admin[29]==0xfcu);
    dolly_block_close(staged);

    /* Keep enough extents for two leaves and replace the branch separator. */
    unsigned char original_left[512],original_right[512],original_map[512];
    memcpy(original_left,left,width);
    memcpy(original_right,right,width);
    memcpy(original_map,first,width);
    memset(left+16,0,width-16u);
    memset(right+16,0,width-16u);
    left[13]=25u;
    right[13]=17u;
    put(tree+24,125u);
    first[14]|=128u;
    for(unsigned i=0;i<40u;++i) {
        unsigned char *record=(i<25u?left+16u+i*16u:right+16u+(i-25u)*16u);
        uint32_t block=100u+i;
        put(record,block);
        put(record+4,i+1u<40u?block+1u:0);
        put(record+8,i?block-1u:UINT32_C(0x80000006));
        put(record+12,1u);
        first[12u+block/8u]&=(unsigned char)~(128u>>(block%8u));
    }
    memcpy(right+16u+15u*16u,original_left+32u,16u);
    memcpy(right+16u+16u*16u,original_right+16u,16u);
    put(object+width-28u,blocks-59u); /* 39 added live blocks. */
    sign_sfs2(tree,width,0x424e4443u,6);
    sign_sfs2(left,width,0x424e4443u,14);
    sign_sfs2(right,width,0x424e4443u,15);
    sign_sfs2(first,width,0x42544d50u,7);
    sign_sfs2(object,width,0x4f424a43u,3);
    assert(!dolly_sfs_open_without_recycled(source,0,length,start,0,target,type+2u,width,
        &resized,&released,&staged));
    assert(released==2u);
    assert(dolly_block_read(staged,6u*width,rebuilt,width).status==DOLLY_BLOCK_OK);
    assert(rebuilt[13]==2u && !rebuilt[14] && rebuilt[23]==14u && rebuilt[27]==120u && rebuilt[31]==15u);
    assert(dolly_block_read(staged,14u*width,rebuilt,width).status==DOLLY_BLOCK_OK);
    assert(rebuilt[13]==20u && !memcmp(rebuilt+16,left+16,20u*16u));
    assert(dolly_block_read(staged,15u*width,rebuilt,width).status==DOLLY_BLOCK_OK);
    assert(rebuilt[13]==20u && !memcmp(rebuilt+16,left+16u+20u*16u,5u*16u));
    assert(!memcmp(rebuilt+16u+5u*16u,right+16u,15u*16u));
    dolly_block_close(staged);

    /* Move the second recycle container into a different administrative area.
     * A third map should survive byte for byte. */
    unsigned char *map_a=image+34u*width,*map_b=image+35u*width;
    unsigned char *admin_next=image+224u*width,*moved_bin=image+225u*width;
    unsigned char *admin_last=image+256u*width;
    put(root+96,34u);
    put(end+96,34u);
    sign_sfs2(root,width,type+2u,0);
    sign_sfs2(end,width,type+2u,blocks-1u);
    memcpy(map_a,first,width);
    memcpy(map_b,second,width);
    for(unsigned block=2u;block<36u;++block)
        map_a[12u+block/8u]&=(unsigned char)~(128u>>(block%8u));
    memset(map_a+12u+224u/8u,0,64u/8u);
    sign_sfs2(map_a,width,0x42544d50u,34);
    sign_sfs2(map_b,width,0x42544d50u,35);
    unsigned free_count=0;
    for(unsigned block=0;block<blocks;++block) {
        const unsigned char *page=block<coverage?map_a:map_b;
        unsigned bit=block%coverage;
        if(page[12u+bit/8u]&(128u>>(bit%8u)))++free_count;
    }
    put(object+width-28u,free_count);
    sign_sfs2(object,width,0x4f424a43u,3);
    put(admin+12,224u);
    put(admin+28,UINT32_C(0xffec0000)); /* Bin block 13 was moved. */
    sign_sfs2(admin,width,0x41444d43u,2);
    put(admin_next+12,256u);
    put(admin_next+16,2u);
    admin_next[20]=32u;
    put(admin_next+24,224u);
    put(admin_next+28,UINT32_C(0xc0000000));
    sign_sfs2(admin_next,width,0x41444d43u,224);
    put(admin_last+16,224u);
    admin_last[20]=32u;
    put(admin_last+24,256u);
    put(admin_last+28,UINT32_C(0x80000000));
    sign_sfs2(admin_last,width,0x41444d43u,256);
    memcpy(moved_bin,bin_next,width);
    sign_sfs2(moved_bin,width,0x4f424a43u,225);
    put(bin+16,225u);
    sign_sfs2(bin,width,0x4f424a43u,11);
    put(index+50,225u);
    sign_sfs2(index,width,0x4e444320u,1);
    assert(!dolly_sfs_open_without_recycled(source,0,length,start,0,target,type+2u,width,
        &resized,&released,&staged));
    assert(released==2u);
    assert(dolly_block_read(staged,2u*width+28u,rebuilt,4u).status==DOLLY_BLOCK_OK);
    put(expected,UINT32_C(0xffac0000));
    assert(!memcmp(rebuilt,expected,4u));
    assert(dolly_block_read(staged,224u*width,rebuilt,width).status==DOLLY_BLOCK_OK);
    assert(rebuilt[14]==1u && rebuilt[15]==0u && rebuilt[19]==2u && rebuilt[28]==0x80u);
    assert(dolly_block_read(staged,256u*width,rebuilt,width).status==DOLLY_BLOCK_OK);
    assert(!memcmp(rebuilt,admin_last,width) && admin_next[28]==0xc0u && admin[29]==0xecu);
    dolly_block_close(staged);
    unsigned char *hash=image+226u*width;
    put(admin_next+28,UINT32_C(0xe0000000));
    sign_sfs2(admin_next,width,0x41444d43u,224);
    put(directory_next+36,226u);
    sign_sfs2(directory_next,width,0x4f424a43u,12);
    put(hash+12,2u);
    put(hash+16,4u);
    sign_sfs2(hash,width,0x48544142u,226);
    put(index+54,5u);
    sign_sfs2(index,width,0x4e444320u,1);
    assert(!dolly_sfs_open_without_recycled(source,0,length,start,0,target,type+2u,width,
        &resized,&released,&staged));
    assert(dolly_block_read(staged,226u*width,rebuilt,width).status==DOLLY_BLOCK_OK);
    for(unsigned at=16u;at<width;++at)assert(!rebuilt[at]);
    assert(rebuilt[15]==2u && hash[19]==4u);
    assert(dolly_block_read(staged,224u*width+28u,rebuilt,4u).status==DOLLY_BLOCK_OK && rebuilt[0]==0xa0u);
    dolly_block_close(staged);
    put(index+54,6u);
    sign_sfs2(index,width,0x4e444320u,1);
    assert(strstr(dolly_sfs_open_without_recycled(source,0,length,start,0,target,type+2u,width,
        &resized,&released,&staged),"unrelated or duplicate object"));
    assert(!staged && !released);
    put(index+54,0);
    sign_sfs2(index,width,0x4e444320u,1);
    put(directory_next+36,0);
    sign_sfs2(directory_next,width,0x4f424a43u,12);
    put(admin_next+16,256u);
    sign_sfs2(admin_next,width,0x41444d43u,224);
    assert(strstr(dolly_sfs_open_without_recycled(source,0,length,start,0,target,type+2u,width,
        &resized,&released,&staged),"chain link"));
    assert(!staged && !released);
    put(admin_next+16,2u);
    sign_sfs2(admin_next,width,0x41444d43u,224);
    put(admin_last+32,230u);
    sign_sfs2(admin_last,width,0x41444d43u,256);
    assert(strstr(dolly_sfs_open_without_recycled(source,0,length,start,0,target,type+2u,width,
        &resized,&released,&staged),"overlapping reserved areas"));
    assert(!staged && !released);
    put(admin_last+32,100u);
    sign_sfs2(admin_last,width,0x41444d43u,256);
    assert(strstr(dolly_sfs_open_without_recycled(source,0,length,start,0,target,type+2u,width,
        &resized,&released,&staged),"file extent overlaps a reserved administrative area"));
    assert(!staged && !released);
    put(root+96,7u);
    put(end+96,7u);
    sign_sfs2(root,width,type+2u,0);
    sign_sfs2(end,width,type+2u,blocks-1u);
    put(bin+16,13u);
    sign_sfs2(bin,width,0x4f424a43u,11);
    put(index+50,13u);
    sign_sfs2(index,width,0x4e444320u,1);
    put(admin+12,0);
    put(admin+28,UINT32_C(0xfffc0000));
    sign_sfs2(admin,width,0x41444d43u,2);
    memcpy(left,original_left,width);
    memcpy(right,original_right,width);
    memcpy(first,original_map,width);
    put(object+width-28u,blocks-20u);
    sign_sfs2(object,width,0x4f424a43u,3);
    put(tree+24,coverage+1u);
    sign_sfs2(tree,width,0x424e4443u,6);
    assert(strstr(dolly_sfs_open_resized_source(source,0,length,start,0,(uint64_t)coverage*width,
                                               type+2u,width,&staged,&resized,NULL),"occupied blocks"));
    assert(!staged && !resized.recycled_tail_verified);
    put(tree+24,coverage);
    put(tree+28,6u);
    sign_sfs2(tree,width,0x424e4443u,6);
    assert(strstr(dolly_sfs_open_resized_source(source,0,length,start,0,(uint64_t)coverage*width,
                                               type+2u,width,&staged,&resized,NULL),"occupied blocks"));
    assert(!staged && !resized.recycled_tail_verified);

    /* Object 52 is in a second NDC leaf. The first child carries the full flag. */
    unsigned char *object_left=image+17u*width,*object_right=image+18u*width;
    put(tree+28,15u);
    sign_sfs2(tree,width,0x424e4443u,6);
    put(left+40,UINT32_C(0x80000034));
    sign_sfs2(left,width,0x424e4443u,14);
    put(bin_next+28,52u);
    sign_sfs2(bin_next,width,0x4f424a43u,13);
    put(index+50,0);
    memcpy(object_left,index,width);
    memset(index+20,0,width-20u);
    put(index+16,49u);
    put(index+20,17u*16u+1u);
    put(index+24,18u*16u);
    put(object_right+12,50u);
    put(object_right+16,1u);
    put(object_right+40,13u);
    first[14]&=(unsigned char)~0x60u;
    put(object+width-28u,blocks-22u);
    sign_sfs2(first,width,0x42544d50u,7);
    sign_sfs2(object,width,0x4f424a43u,3);
    sign_sfs2(index,width,0x4e444320u,1);
    sign_sfs2(object_left,width,0x4e444320u,17);
    sign_sfs2(object_right,width,0x4e444320u,18);
    assert(strstr(dolly_sfs_open_resized_source(source,0,length,start,0,(uint64_t)coverage*width,
                                               type+2u,width,&staged,&resized,NULL),"occupied blocks"));
    assert(!staged && resized.recycled_tail_verified && resized.recycled_tail_blocks==2u);
    assert(resized.placement_minimum_without_recycled==20u);
    unsigned char *object_branch=image+19u*width;
    memcpy(object_branch,index,width);
    put(index+16,49u*123u);
    put(index+20,19u*16u);
    put(index+24,0);
    first[14]&=(unsigned char)~0x10u;
    put(object+width-28u,blocks-23u);
    sign_sfs2(index,width,0x4e444320u,1);
    sign_sfs2(object_branch,width,0x4e444320u,19);
    sign_sfs2(first,width,0x42544d50u,7);
    sign_sfs2(object,width,0x4f424a43u,3);
    assert(strstr(dolly_sfs_open_resized_source(source,0,length,start,0,(uint64_t)coverage*width,
                                               type+2u,width,&staged,&resized,NULL),"occupied blocks"));
    assert(!staged && resized.recycled_tail_verified && resized.recycled_tail_blocks==2u);
    assert(resized.placement_minimum_without_recycled==21u);
    put(object_right+12,51u);
    sign_sfs2(object_right,width,0x4e444320u,18);
    assert(strstr(dolly_sfs_open_resized_source(source,0,length,start,0,(uint64_t)coverage*width,
                                               type+2u,width,&staged,&resized,NULL),"occupied blocks"));
    assert(!staged && !resized.recycled_tail_verified);
    put(object_right+12,50u);
    sign_sfs2(object_right,width,0x4e444320u,18);
    put(object_branch+24,17u*16u);
    sign_sfs2(object_branch,width,0x4e444320u,19);
    assert(strstr(dolly_sfs_open_resized_source(source,0,length,start,0,(uint64_t)coverage*width,
                                               type+2u,width,&staged,&resized,NULL),"occupied blocks"));
    assert(!staged && !resized.recycled_tail_verified);
    sign_sfs2(transaction,width,0x54525354u,5);
    assert(strstr(dolly_sfs_open_resized_source(source,0,length,start,0,(uint64_t)coverage*width,
                                               type+2u,width,&staged,&resized,NULL),"stored transaction (TRST)"));
    assert(!staged && !resized.shrink_tail_checked);
    dolly_block_close(source);
}

static void test_pfs2_allocation_preview(void) {
    const uint32_t type=0x50465303u,blocks=32u;
    for(uint32_t width=512u;width<=4096u;width*=2u) {
        const uint32_t start=4u*width,length=blocks*width,metadata=width>512u?width:1024u;
        const uint32_t stride=metadata/width,ext_block=2u+stride;
        const uint32_t idx_block=ext_block+stride,page_block=idx_block+stride;
        unsigned char *root=image+start+2u*width,*reserve=root+512u;
        unsigned char *ext=image+start+ext_block*width,*env=ext+272u;
        unsigned char *index=image+start+idx_block*width,*page=image+start+page_block*width;
        memset(image,0,start+length);
        put(image+start,0x50465301u);
        put(root,0x50465302u);
        put(root+4,16u|32u|128u|4096u);
        root[20]=4;
        memcpy(root+21,"Data",4);
        put(root+52,9);
        put(root+56,2);
        put(root+64,metadata<<16|stride);
        put(root+68,21);
        put(root+84,blocks);
        put(root+88,ext_block);
        put(root+96,idx_block);
        memcpy(reserve,"BM",2);
        memcpy(ext,"EX",2);
        put(env,10);
        put(env+4,128);
        put(env+12,2);
        put(env+16,width/512u);
        put(env+20,width/256u);
        put(env+24,2);
        put(env+36,1);
        put(env+40,8);
        memcpy(index,"MI",2);
        put(index+12,page_block);
        memcpy(page,"BM",2);
        memset(page+12,255,metadata-12u);
        page[14]&=0x7fu; /* Occupied logical block 26. */
        DollyBlockSource *source=NULL;
        DollyAllocationReport report;
        char label[32];
        uint32_t root_type;
        assert(dolly_block_open_backend(start+length+512u,read_memory,close_memory,image,&source)==DOLLY_BLOCK_OK);
        assert(dolly_pfs_read_root_type(source,start,length,width,2,&root_type)==DOLLY_BLOCK_OK);
        assert(root_type==DOLLY_PFS2_ROOT_TYPE && last_read_end==start+2u*width+512u);
        assert(dolly_pfs_overwrite_info(source,start,length,width,2,label)==DOLLY_PFS2_ROOT_TYPE);
        assert(!strcmp(label,"Data"));
        root[21]=':';
        assert(dolly_pfs_overwrite_info(source,start,length,width,2,label)==DOLLY_PFS2_ROOT_TYPE);
        assert(!label[0]);
        root[21]='D';
        assert(!dolly_pfs_overwrite_info(source,start,2u*width,width,2,label) && !label[0]);
        image[start]=0;
        assert(!dolly_pfs_overwrite_info(source,start,length,width,2,label) && !label[0]);
        image[start]='P';
        assert(dolly_pfs_read_root_type(source,start,2u*width,width,2,&root_type)==DOLLY_BLOCK_ERANGE);
        assert(!root_type);
        put(root,0x50465301u);
        assert(dolly_pfs_read_root_type(source,start,length,width,2,&root_type)==DOLLY_BLOCK_OK);
        assert(root_type==0x50465301u);
        put(root,DOLLY_PFS2_ROOT_TYPE);
        assert(!dolly_allocation_probe(source,start,length,type,width,2,20u*width,&report,NULL));
        assert(report.pfs_disk_type==DOLLY_PFS2_ROOT_TYPE && report.pfs_reserved_block_bytes==metadata);
        assert(report.copy_ranges==2 && report.occupied==11 && report.highest_occupied==26 &&
               report.outside_destination==1);
        if(width==512u) {
            ObservedRanges ranges={0};
            assert(strstr(dolly_pfs3_copy_plan(source,start,length,&report,NULL,collect_range,&ranges,NULL),
                          "analysis only"));
            assert(!ranges.count);
        }
        put(env+16,16);
        assert(strstr(dolly_allocation_probe(source,start,length,type,width,2,length,&report,NULL),
                      "stored geometry"));
        put(env+16,width/512u);
        reserve[0]=0;
        assert(strstr(dolly_allocation_probe(source,start,length,type,width,2,length,&report,NULL),
                      "reserved bitmap"));
        reserve[0]='B';
        put(index+12,0);
        assert(strstr(dolly_allocation_probe(source,start,length,type,width,2,length,&report,NULL),
                      "bitmap page"));
        assert(dolly_pfs_overwrite_info(source,start,length,width,2,label)==DOLLY_PFS2_ROOT_TYPE);
        dolly_block_close(source);
        const UnreadableExtent failed={start+2u*width,start+2u*width+512u};
        assert(dolly_block_open_backend(start+length,read_except_extent,close_memory,
                                       (void *)&failed,&source)==DOLLY_BLOCK_OK);
        assert(dolly_pfs_read_root_type(source,start,length,width,2,&root_type)==DOLLY_BLOCK_EIO);
        assert(!root_type);
        dolly_block_close(source);
    }
}

static int check_resize_limit_details(void *context,const char *title,const char *details) {
    unsigned *count=context;
    ++*count;
    assert(!strcmp(title,"PFS/3 resize limits"));
    assert(strstr(details,"Projected free blocks: unavailable."));
    assert(strstr(details,"Directory reachability could not be verified."));
    assert(strstr(details,"Stored PFS/3 geometry is missing, unsupported, or disagrees with the source size.\n"
                          "Preview only."));
    return 1;
}

static void test_pfs_resize_limit_details(void) {
    DollyPfs3ResizeReport report={
        .allocation={.blocks=UINT32_MAX,.block_bytes=512},
        .destination_blocks=UINT32_MAX-1u,
        .source_bitmap_pages=UINT32_MAX,.destination_bitmap_pages=UINT32_MAX,
        .destination_index_blocks=UINT32_MAX,.index_limit=UINT32_MAX,
        .additional_reserved_blocks=UINT32_MAX,.released_reserved_blocks=UINT32_MAX,
        .bitmap_reserved_free=UINT32_MAX,.declared_reserved_free=UINT32_MAX,
        .reserved_block_bytes=UINT32_MAX,.deleted_entries=UINT32_MAX,
        .deleted_reused=UINT32_MAX,.deleted_outside=UINT32_MAX,
        .special_entries_unchecked=UINT32_MAX,.deleted_cleanup_candidates=UINT32_MAX,
        .issues=DOLLY_PFS3_RESIZE_RESERVED_AREA|DOLLY_PFS3_RESIZE_OCCUPIED_TAIL|
                DOLLY_PFS3_RESIZE_INDEX_LIMIT|DOLLY_PFS3_RESIZE_RESERVE_SHORT|
                DOLLY_PFS3_RESIZE_SPARSE_BITMAP|DOLLY_PFS3_RESIZE_FREE_MARGIN|
                DOLLY_PFS3_RESIZE_RESERVE_COUNT|DOLLY_PFS3_RESIZE_DELETED_TAIL|
                DOLLY_PFS3_RESIZE_DELETED_MAP|DOLLY_PFS3_RESIZE_PENDING|
                DOLLY_PFS3_RESIZE_STORED_GEOMETRY|DOLLY_PFS3_RESIZE_SHARED_DELETED_ANODE|
                DOLLY_PFS3_RESIZE_LIVE_DELETED_ANODE
    };
    unsigned calls=0;
    assert(dolly_pfs3_review_resize_limits(&report,NULL,check_resize_limit_details,&calls));
    assert(calls==1);
}

int main(void) {
    DollyBlockSource *source=NULL;
    assert(!dolly_sfs_supported_block_size(0x53465300u,8192u));
    assert(!dolly_sfs_supported_block_size(0x53465302u,8192u));
    assert(dolly_block_open_backend(sizeof(image),read_memory,close_memory,image,&source)==DOLLY_BLOCK_OK);
    test_pfs(source);
    for(uint32_t width=512u;width<=4096u;width*=2u)test_sfs(source,width);
    dolly_block_close(source);
    test_pfs_page_boundary();
    test_pfs_super_index();
    test_pfs_resize_index_boundary();
    test_pfs_resize_limit_details();
    test_pfs_deleted_resize();
    test_pfs2_allocation_preview();
    test_sfs_512_page_boundary();
    return 0;
}
