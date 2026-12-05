#define _FILE_OFFSET_BITS 64
#define _POSIX_C_SOURCE 200809L
#include "dolly_rdb.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#define BS 512u
static void wr32(unsigned char *p,unsigned n){p[0]=(unsigned char)(n>>24);p[1]=(unsigned char)(n>>16);p[2]=(unsigned char)(n>>8);p[3]=(unsigned char)n;}
static void finish_sum(unsigned char *b,unsigned longs){unsigned i;unsigned s=0;wr32(b+4,longs);wr32(b+8,0);for(i=0;i<longs;i++){unsigned j=i*4;s+=((unsigned)b[j]<<24)|((unsigned)b[j+1]<<16)|((unsigned)b[j+2]<<8)|b[j+3];}wr32(b+8,0u-s);}
static void make_rdb(unsigned char *p,unsigned next){memset(p,0,BS);memcpy(p,"RDSK",4);wr32(p+16,BS);wr32(p+28,next);wr32(p+64,100);wr32(p+68,16);wr32(p+72,4);finish_sum(p,64);}
static void make_part(unsigned char *p,unsigned next){memset(p,0,BS);memcpy(p,"PART",4);wr32(p+16,next);p[36]=3;memcpy(p+37,"DH0",3);wr32(p+128,17);wr32(p+132,128);wr32(p+140,4);wr32(p+144,1);wr32(p+148,16);wr32(p+164,2);wr32(p+168,5);wr32(p+192,0x444f5301);finish_sum(p,64);}
static void store(FILE *f,unsigned long long where,const unsigned char *b){assert(fseeko(f,(off_t)where,SEEK_SET)==0);assert(fwrite(b,1,BS,f)==BS);}
static DollyRdbStatus run(const char *path,unsigned long long base,DollyRdb *r){DollyBlockSource *src=NULL;DollyRdbStatus status;assert(dolly_block_open_file(path,&src)==DOLLY_BLOCK_OK);status=dolly_rdb_scan(src,base,BS,16,r);dolly_block_close(src);return status;}

static void test_copy_layout(void) {
 unsigned char part[BS],expected[BS];
 DollyRdbCopyPlan plan;
 DollyRdbCopyLayout desired={0x53465300u,BS,2,0,2,0};
 const uint64_t start=2u*4u*16u*BS,length=4u*4u*16u*BS;
 make_part(part,DOLLY_RDB_END);
 wr32(part+20,3);
 wr32(part+152,2);
 wr32(part+188,4);
 finish_sum(part,64);
 assert(!dolly_rdb_plan_copy_layout(part,start,length,&desired,&plan));
 assert(plan.before.dos_type==0x444f5301u && plan.before.sectors_per_block==1u);
 assert(plan.after.dos_type==desired.dos_type && plan.after.sectors_per_block==2u);
 memcpy(expected,part,BS);
 wr32(expected+144,2);
 wr32(expected+192,desired.dos_type);
 finish_sum(expected,64);
 assert(!memcmp(expected,plan.replacement,BS));
 DollyRdbCopyPlan reverse;
 assert(!dolly_rdb_plan_copy_layout(plan.replacement,start,length,&plan.before,&reverse));
 assert(!memcmp(reverse.replacement,part,BS));
 assert(dolly_rdb_plan_copy_layout(part,start+BS,length,&desired,&plan));
 desired.block_bytes=1024u;
 assert(dolly_rdb_plan_copy_layout(part,start,length,&desired,&plan));
 desired.block_bytes=BS;
 desired.reserved_blocks=3;
 assert(dolly_rdb_plan_copy_layout(part,start,length,&desired,&plan));
 desired.reserved_blocks=2;
 wr32(part+148,1);
 wr32(part+140,1);
 wr32(part+164,3);
 finish_sum(part,64);
 assert(dolly_rdb_plan_copy_layout(part,3u*BS,3u*BS,&desired,&plan));
}

static void test_handlers(const char *path,FILE *f,uint64_t base) {
 unsigned char block[BS];
 DollyBlockSource *source=NULL;
 DollyRdbHandler handler;
 const uint32_t type=0x50465303u,header=(uint32_t)(base/BS);
 make_rdb(block,DOLLY_RDB_END);
 wr32(block+32,header+1u);
 wr32(block+128,header);
 wr32(block+132,header+5u);
 finish_sum(block,64);
 store(f,base,block);
 memset(block,0,BS);
 memcpy(block,"FSHD",4);
 wr32(block+16,header+4u);
 wr32(block+32,type);
 wr32(block+36,0x00130002u);
 wr32(block+72,header+2u);
 finish_sum(block,64);
 store(f,base+BS,block);
 wr32(block+16,DOLLY_RDB_END);
 wr32(block+36,0x00140000u);
 wr32(block+40,0x180u);
 wr32(block+72,header+5u);
 finish_sum(block,64);
 store(f,base+4u*BS,block);
 memset(block,0,BS);
 memcpy(block,"LSEG",4);
 wr32(block+16,header+3u);
 wr32(block+20,1011u);
 finish_sum(block,128);
 store(f,base+2u*BS,block);
 wr32(block+16,DOLLY_RDB_END);
 finish_sum(block,128);
 store(f,base+3u*BS,block);
 store(f,base+5u*BS,block);
 assert(!fflush(f));
 assert(dolly_block_open_file(path,&source)==DOLLY_BLOCK_OK);
 assert(dolly_rdb_find_handler(source,header,type,&handler)==DOLLY_RDB_OK);
 assert(handler.version==0x00140000u && handler.segments==1 && handler.patch_flags==0x180u);
 assert(dolly_rdb_find_handler(source,header,0x444f5307u,&handler)==DOLLY_RDB_NOT_FOUND);
 dolly_block_close(source);
 wr32(block+16,header+2u);
 finish_sum(block,128);
 store(f,base+3u*BS,block);
 assert(!fflush(f));
 assert(dolly_block_open_file(path,&source)==DOLLY_BLOCK_OK);
 assert(dolly_rdb_find_handler(source,header,type,&handler)==DOLLY_RDB_CYCLE);
 dolly_block_close(source);
 wr32(block+16,header+6u);
 finish_sum(block,128);
 store(f,base+3u*BS,block);
 assert(!fflush(f));
 assert(dolly_block_open_file(path,&source)==DOLLY_BLOCK_OK);
 assert(dolly_rdb_find_handler(source,header,type,&handler)==DOLLY_RDB_OUT_OF_RANGE);
 dolly_block_close(source);
}
int main(void){char path[]="/tmp/dolly-rdb-XXXXXX";int fd=mkstemp(path);FILE *f;unsigned char rdb[BS],part[BS];DollyRdb r;unsigned long long base=2048ULL*BS;assert(fd>=0);f=fdopen(fd,"wb+");assert(f);make_rdb(rdb,2);make_part(part,DOLLY_RDB_END);store(f,base+BS,rdb);store(f,base+2*BS,part);assert(fseeko(f,(off_t)(base+500ULL*BS-1),SEEK_SET)==0);assert(fputc(0,f)==0);fflush(f);
 assert(run(path,base,&r)==DOLLY_RDB_OK);assert(r.header_block==1);assert(r.partition_count==1);assert(strcmp(r.partitions[0].name,"DH0")==0);assert(r.partitions[0].start_bytes==base+2ULL*4*16*BS);assert(r.partitions[0].length_bytes==4ULL*4*16*BS);
 /* Correct checksum over too few words must never validate PART fields. */
 make_part(part,DOLLY_RDB_END);finish_sum(part,40);
 store(f,base+2*BS,part);fflush(f);
 assert(run(path,base,&r)==DOLLY_RDB_BAD_CHECKSUM);
 make_part(part,DOLLY_RDB_END);store(f,base+2*BS,part);
 /* RDSK with a checksum stopping before its geometry is also invalid. */
 make_rdb(rdb,2);finish_sum(rdb,8);
 store(f,base+BS,rdb);fflush(f);
 assert(run(path,base,&r)==DOLLY_RDB_BAD_CHECKSUM);
 make_rdb(rdb,2);store(f,base+BS,rdb);fflush(f);
 assert(run(path,0,&r)==DOLLY_RDB_NOT_FOUND);
 /* Synthetic DosEnvec MaxTransfer: index 13 from pb_Environment[0]. */
 make_part(part,DOLLY_RDB_END);wr32(part+128+13*4,0x7fffffffu);
 finish_sum(part,64);store(f,base+2*BS,part);fflush(f);
 assert(run(path,base,&r)==DOLLY_RDB_OK);
 assert(r.partitions[0].max_transfer_present);
 assert(r.partitions[0].max_transfer_bytes==0x7fffffffu);
 assert(r.partitions[0].block_size_longwords==128);
 assert(r.partitions[0].sectors_per_block==1);
 assert(r.partitions[0].reserved_blocks==0);
 assert(r.partitions[0].preallocated_blocks==0);
 assert(r.partitions[0].boot_priority_present);
 assert(r.partitions[0].boot_priority==0);
 assert(r.partitions[0].buffer_count_present);
 assert(r.partitions[0].buffer_memory_type_present);
 assert(r.partitions[0].dma_mask_present);
 assert(r.partitions[0].dma_mask==0);

 /* Historical shorter DosEnvec: fields 13+ absent but geometry readable. */
 make_part(part,DOLLY_RDB_END);wr32(part+128,12);finish_sum(part,64);
 store(f,base+2*BS,part);fflush(f);
 assert(run(path,base,&r)==DOLLY_RDB_OK);
 assert(!r.partitions[0].max_transfer_present);
 assert(r.partitions[0].dos_type==0);
 assert(!r.partitions[0].dos_type_present);
 make_part(part,DOLLY_RDB_END);store(f,base+2*BS,part);fflush(f);

 /* 256 longwords per filesystem block = 1024 bytes, RDB device blocks 512. */
 make_part(part,DOLLY_RDB_END);wr32(part+132,256);finish_sum(part,64);
 store(f,base+2*BS,part);
 assert(fseeko(f,(off_t)(base+1600ULL*BS-1),SEEK_SET)==0);
 assert(fputc(0,f)==0);fflush(f);
 assert(run(path,base,&r)==DOLLY_RDB_OK);
 assert(r.partitions[0].start_bytes==base+2ULL*4*16*1024u);
 assert(r.partitions[0].length_bytes==4ULL*4*16*1024u);
 make_part(part,DOLLY_RDB_END);store(f,base+2*BS,part);fflush(f);

 part[40]^=1;store(f,base+2*BS,part);fflush(f);assert(run(path,base,&r)==DOLLY_RDB_BAD_CHECKSUM);
 make_part(part,2);store(f,base+2*BS,part);fflush(f);assert(run(path,base,&r)==DOLLY_RDB_CYCLE);
 make_part(part,DOLLY_RDB_END);wr32(part+168,300);finish_sum(part,64);store(f,base+2*BS,part);fflush(f);assert(run(path,base,&r)==DOLLY_RDB_OUT_OF_RANGE);
 make_part(part,DOLLY_RDB_END);store(f,base+2*BS,part);rdb[40]^=1;store(f,base+BS,rdb);fflush(f);assert(run(path,base,&r)==DOLLY_RDB_BAD_CHECKSUM);
 /* Valid secondary RDSK takes priority over damaged earlier candidate. */
 make_rdb(rdb,2);store(f,base+3*BS,rdb);fflush(f);
 assert(run(path,base,&r)==DOLLY_RDB_OK&&r.header_block==3);
 test_copy_layout();
 test_handlers(path,f,base);
 assert(fclose(f)==0);assert(unlink(path)==0);puts("RDB tests passed");return 0;}
