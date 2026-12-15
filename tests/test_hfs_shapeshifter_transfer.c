#include "dolly_rdb.h"
#include "../amiga/dolly_amiga_hfs_mdb_commit.h"
#include "dolly_hfs_plugin.h"
#include "dolly_restore_transfer.h"
#include "dolly_shapeshifter_resize.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { SECTOR=512, BATCH=1536, FROM=32*SECTOR, PART=40*SECTOR, OUT=24*SECTOR,
       FIRST=16*SECTOR, DISK=80*SECTOR };

typedef struct Bytes { unsigned char *p; size_t length; } Bytes;

static void no_close(void *ctx){(void)ctx;}
static DollyBlockReadResult read_bytes(void *ctx,uint64_t at,void *buf,size_t n) {
    Bytes *b=ctx;
    if(at>b->length || n>b->length-at)return (DollyBlockReadResult){DOLLY_BLOCK_ERANGE,0};
    memcpy(buf,b->p+(size_t)at,n);
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,n};
}

typedef struct FaultySource { Bytes *backing; int enabled; } FaultySource;
static DollyBlockReadResult fail_data_read(void *ctx,uint64_t at,void *buf,size_t n) {
    FaultySource *fault=ctx;
    const uint64_t payload=9u*SECTOR;
    if(fault->enabled && at<=payload && payload-at<n)
        return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
    return read_bytes(fault->backing,at,buf,n);
}

static DollyBlockStatus write_bytes(void *ctx,uint64_t at,const void *buf,size_t n,size_t *written) {
    Bytes *b=ctx;
    if(at>b->length || n>b->length-at)return DOLLY_BLOCK_ERANGE;
    memcpy(b->p+(size_t)at,buf,n);
    *written=n;
    return DOLLY_BLOCK_OK;
}

static DollyBlockStatus flush_bytes(void *ctx){(void)ctx;return DOLLY_BLOCK_OK;}

static DollyBlockWriteStatus write_batch(void *ctx,uint64_t at,const void *buf,size_t n,int verify) {
    unsigned char scratch[BATCH];
    assert(verify);
    return dolly_block_write_verified(ctx,at,buf,n,scratch,sizeof(scratch));
}

static DollyBlockSource *source(Bytes *b) {
    DollyBlockSource *s=NULL;
    assert(dolly_block_open_backend(b->length,read_bytes,no_close,b,&s)==DOLLY_BLOCK_OK);
    return s;
}

static void w16(unsigned char *p,uint32_t n){p[0]=(unsigned char)(n>>8);p[1]=(unsigned char)n;}
static void w32(unsigned char *p,uint32_t n){w16(p,n>>16);w16(p+2,n);}

static void seal(unsigned char *p) {
    uint32_t sum=0;
    w32(p+4,64);
    for(unsigned i=0;i<256u;i+=4u)
        sum+=((uint32_t)p[i]<<24)|((uint32_t)p[i+1]<<16)|((uint32_t)p[i+2]<<8)|p[i+3];
    w32(p+8,0u-sum);
}

static void part(unsigned char *p,uint32_t next,unsigned first,unsigned last) {
    memset(p,0,SECTOR);
    memcpy(p,"PART",4);
    w32(p+16,next);
    w32(p+20,2); /* No automount in the fixture. */
    p[36]=1;
    p[37]=(unsigned char)('A'+first);
    w32(p+128,17);w32(p+132,128);w32(p+140,1);w32(p+144,1);
    w32(p+148,8);w32(p+164,first);w32(p+168,last);
    seal(p);
}

static void rdb(unsigned char *p) {
    memset(p,0xa5,DISK);
    memset(p,0,SECTOR);
    memcpy(p,"RDSK",4);
    w32(p+16,SECTOR);w32(p+28,1);w32(p+64,10);w32(p+68,8);w32(p+72,1);
    seal(p);
    part(p+SECTOR,2,2,6);
    part(p+2*SECTOR,DOLLY_RDB_END,7,8);
}

static void header(unsigned char *p,int cat) {
    p[8]=1;w16(p+10,3);
    if(cat){w16(p+14,1);w32(p+16,1);w32(p+20,1);w32(p+24,1);w32(p+28,1);}
    w16(p+32,SECTOR);w16(p+34,cat?37:7);w32(p+36,cat?2:1);
    w16(p+510,14);w16(p+508,120);w16(p+506,248);w16(p+504,504);
}

static void hfs(unsigned char *p) {
    memset(p,0,FROM);
    memcpy(p,"BOOT",4);
    unsigned char *mdb=p+2*SECTOR;
    w16(mdb,0x4244);w16(mdb+10,0x100);w16(mdb+14,3);w16(mdb+18,26);
    w32(mdb+20,SECTOR);w16(mdb+28,4);w16(mdb+34,21);w32(mdb+84,1);
    w32(mdb+130,SECTOR);w16(mdb+136,1);
    w32(mdb+146,2*SECTOR);w16(mdb+150,1);w16(mdb+152,2);
    memcpy(p+30*SECTOR,mdb,SECTOR);
    p[3*SECTOR]=0xe4; /* metadata 0,1,2 and a data block 5 */
    p[3*SECTOR+1]=0x40; /* resource fork block 9 */
    header(p+4*SECTOR,0);
    header(p+5*SECTOR,1);
    unsigned char *leaf=p+6*SECTOR;
    leaf[8]=255;leaf[9]=1;w16(leaf+10,1);
    w16(leaf+510,14);w16(leaf+508,124);
    leaf[14]=7;leaf[20]=1;leaf[21]='A';
    unsigned char *file=leaf+22;
    file[0]=2;w32(file+20,16);
    w32(file+26,6);w32(file+30,512);w16(file+74,5);w16(file+76,1);
    w32(file+36,8);w32(file+40,512);w16(file+86,9);w16(file+88,1);
    memcpy(p+9*SECTOR,"A data",6);
    memcpy(p+13*SECTOR,"Resource",8);
}

static void transfer(DollyBlockSource *view,Bytes *target,uint64_t first,uint64_t length) {
    unsigned char buffer[BATCH];
    DollyBlockTarget span={.capacity=target->length,.start=first,.length=length,.sector_bytes=SECTOR,
        .max_transfer=BATCH,.context=target,.write=write_bytes,.flush=flush_bytes,.readback=read_bytes};
    DollyRestoreTransfer job;
    assert(dolly_restore_transfer_init(&job,view,length,SECTOR,BATCH,&span,write_batch,1));
    job.source_check_bytes=length;
    while(job.state==DOLLY_RESTORE_TRANSFERRING)
        (void)dolly_restore_transfer_step(&job,buffer,sizeof(buffer));
    assert(job.state==DOLLY_RESTORE_FINISHED);
    assert(job.processed==length && job.source_checked==length);
}

/* Only test the real module dispatcher here, not the native loader, CRT
 * imports or segment relocation. Algorithms use their normal host services. */
const DollyPluginHost *dolly_plugin_host;
int dolly_plugin_host_compatible(const DollyPluginHost *host) {
    return host && host->size==sizeof(*host);
}
int dolly_hfs_plugin_entry(const DollyOperationHost *,uint32_t,const DollyHfsPluginRequest *);

static void plugin_lifecycle(void) {
    unsigned char fixture[FROM],before[FROM];
    hfs(fixture);
    w16(fixture+2*SECTOR+34,20);
    memcpy(before,fixture,FROM);
    Bytes bytes={fixture,FROM};
    DollyBlockSource *input=source(&bytes);
    const DollyPluginHost common={.size=sizeof(common)},other={.size=sizeof(other)};
    const DollyOperationHost host={sizeof(host),&common,NULL},alien={sizeof(alien),&other,NULL};
    DollyHfsPluginResult result;
    DollyHfsPluginRequest r={sizeof(r),input,0,FROM,0,NULL,NULL,&result,NULL};

    assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_PROBE,&r));
    assert(result.media==DOLLY_APPLE_HFS && !dolly_plugin_host);
    assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_REPAIR_COPY,&r));
    DollyBlockSource *view=result.view;
    assert(view && result.detail.repair.audit.free_blocks==21 && dolly_plugin_host==&common);
    assert(!dolly_hfs_plugin_entry(&alien,DOLLY_HFS_OP_AUDIT,&r));
    assert(!dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_RESIZE_VIEW,&r));
    r.source=view;
    assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_AUDIT,&r));
    assert(result.audit_status==DOLLY_HFS_AUDIT_OK && result.detail.audit.ownership_scanned);
    assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_MAC_VERSION,&r));
    assert(result.media==DOLLY_APPLE_HFS && dolly_plugin_host==&common);
    r.close_view=input;
    assert(!dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_CLOSE_VIEW,&r));
    r.close_view=view;
    assert(!dolly_hfs_plugin_entry(&alien,DOLLY_HFS_OP_CLOSE_VIEW,&r));
    assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_CLOSE_VIEW,&r));
    assert(!dolly_plugin_host && !memcmp(before,fixture,FROM));

    r.source=input;
    r.close_view=NULL;
    r.start=FROM;
    assert(!dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_AUDIT,&r));
    assert(result.audit_status==DOLLY_HFS_AUDIT_INVALID_SPAN && result.error[0] && !dolly_plugin_host);
    r.start=0;
    w16(fixture+2*SECTOR+34,21);
    r.target_sectors=OUT/SECTOR;
    assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_RESIZE_VIEW,&r));
    r.close_view=result.view;
    assert(r.close_view && dolly_block_size(r.close_view)==OUT);
    assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_CLOSE_VIEW,&r) && !dolly_plugin_host);
    dolly_block_close(input);
}

static void plugin_metadata_repair_lifecycle(void) {
    unsigned char fixture[FROM],clean[FROM],readback[FROM];
    hfs(fixture);
    unsigned char *mdb=fixture+2*SECTOR,*leaf=fixture+6*SECTOR;
    w16(mdb+12,1);w32(mdb+30,17);
    mdb[36]=1;mdb[37]='V';
    memcpy(fixture+30*SECTOR,mdb,SECTOR);
    /* The strict repair proof requires a catalog root and its thread. */
    w32(fixture+5*SECTOR+20,3);
    memmove(leaf+138,leaf+14,110);
    memset(leaf+14,0,124);
    w16(leaf+10,3);w16(leaf+508,92);w16(leaf+506,146);w16(leaf+504,256);
    /* Shift the original file to its exact 146-byte record boundary. */
    memmove(leaf+146,leaf+138,110);
    memset(leaf+138,0,8);
    w32(leaf+148,2);
    leaf[14]=7;w32(leaf+16,1);leaf[20]=1;leaf[21]='V';
    leaf[22]=1;w16(leaf+26,1);w32(leaf+28,2);
    leaf[92]=6;w32(leaf+94,2);
    leaf[100]=3;w32(leaf+110,1);leaf[114]=1;leaf[115]='V';
    memcpy(clean,fixture,FROM);

    Bytes bytes={fixture,FROM};
    DollyBlockSource *input=source(&bytes);
    const DollyPluginHost common={.size=sizeof(common)};
    const DollyOperationHost host={sizeof(host),&common,NULL};
    DollyHfsPluginResult result;
    DollyHfsPluginRequest req={sizeof(req),input,0,FROM,0,NULL,NULL,&result,NULL};
    assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_AUDIT_CATALOG_GRAPH,&req));
    assert(result.audit_status==DOLLY_HFS_AUDIT_OK && !result.bad_cnid && !result.view);
    assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_AUDIT_CATALOG_ORDER,&req));
    assert(result.audit_status==DOLLY_HFS_AUDIT_OK && !result.bad_cnid && !result.view);
    fixture[3*SECTOR]&=(unsigned char)~0x80u;
    assert(!dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_REPAIR_COPY,&req) && !result.view);
    assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_REPAIR_METADATA,&req));
    DollyBlockSource *view=result.view;
    assert(view && result.detail.repair.audit.issues==DOLLY_HFS_BITMAP_REPAIR &&
           result.detail.repair.audit.claimed_free_blocks==1);
    assert(dolly_block_read(view,0,readback,FROM).status==DOLLY_BLOCK_OK &&
           !memcmp(clean,readback,FROM));
    assert(fixture[3*SECTOR]==(clean[3*SECTOR]&~0x80u));
    fixture[3*SECTOR]^=0x40u;
    assert(dolly_block_read(view,3*SECTOR+0u,readback,1).status==DOLLY_BLOCK_EIO);
    fixture[3*SECTOR]^=0x40u;
    req.source=view;
    assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_AUDIT,&req));
    assert(result.audit_status==DOLLY_HFS_AUDIT_OK && result.detail.audit.ownership_scanned);
    req.close_view=view;
    assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_CLOSE_VIEW,&req) && !dolly_plugin_host);

    memcpy(fixture,clean,FROM);
    w32(fixture+6*SECTOR+4,1u); /* The only leaf must have no predecessor. */
    req.source=input;
    req.close_view=NULL;
    assert(!dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_REPAIR_COPY,&req) && !result.view);
    assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_REPAIR_METADATA,&req));
    view=result.view;
    assert(view && result.detail.repair.audit.issues==DOLLY_HFS_LEAF_BACKLINK_REPAIR &&
           result.detail.repair.repair_sector==6u);
    assert(dolly_block_read(view,0,readback,FROM).status==DOLLY_BLOCK_OK &&
           !memcmp(clean,readback,FROM));
    assert(fixture[6*SECTOR+7]==1u);
    req.close_view=view;
    assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_CLOSE_VIEW,&req) && !dolly_plugin_host);

    memcpy(fixture,clean,FROM);
    w32(fixture+6*SECTOR,1u); /* The only leaf must have no successor. */
    req.source=input;
    req.close_view=NULL;
    assert(!dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_REPAIR_COPY,&req) && !result.view);
    assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_REPAIR_METADATA,&req));
    view=result.view;
    assert(view && result.detail.repair.audit.issues==DOLLY_HFS_LEAF_FORWARD_REPAIR &&
           result.detail.repair.repair_sector==6u);
    assert(dolly_block_read(view,0,readback,FROM).status==DOLLY_BLOCK_OK &&
           !memcmp(clean,readback,FROM));
    assert(fixture[6*SECTOR+3]==1u);
    req.close_view=view;
    assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_CLOSE_VIEW,&req) && !dolly_plugin_host);
    memcpy(fixture,clean,FROM);
    const unsigned ext_map=4*SECTOR+DOLLY_HFS_NODE_MAP_START;
    const unsigned cat_map=5*SECTOR+DOLLY_HFS_NODE_MAP_START;
    fixture[ext_map]=clean[ext_map]=0x80u;
    clean[cat_map]=0xc0u;
    fixture[cat_map]=0x80u;
    req.source=input;
    req.close_view=NULL;
    assert(!dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_REPAIR_COPY,&req) && !result.view);
    assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_REPAIR_METADATA,&req));
    view=result.view;
    assert(view && result.detail.repair.audit.issues==DOLLY_HFS_NODE_MAP_REPAIR &&
           result.detail.repair.repair_sector==5u);
    assert(dolly_block_read(view,0,readback,FROM).status==DOLLY_BLOCK_OK &&
           !memcmp(clean,readback,FROM) && fixture[cat_map]==0x80u);
    fixture[cat_map]^=0x40u;
    assert(dolly_block_read(view,cat_map,readback,1).status==DOLLY_BLOCK_EIO);
    fixture[cat_map]^=0x40u;
    req.close_view=view;
    assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_CLOSE_VIEW,&req) && !dolly_plugin_host);
    memcpy(fixture,clean,FROM);
    const unsigned valence=6*SECTOR+26u;
    fixture[valence+1u]=3u;
    req.source=input;
    req.close_view=NULL;
    assert(!dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_REPAIR_COPY,&req) && !result.view);
    assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_REPAIR_METADATA,&req));
    view=result.view;
    assert(view && result.detail.repair.audit.issues==DOLLY_HFS_DIR_VALENCE_REPAIR &&
           result.detail.repair.repair_sector==6u && result.detail.repair.repair_field==26u);
    assert(dolly_block_read(view,0,readback,FROM).status==DOLLY_BLOCK_OK &&
           !memcmp(clean,readback,FROM) && fixture[valence+1u]==3u);
    req.close_view=view;
    assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_CLOSE_VIEW,&req) && !dolly_plugin_host);
    dolly_block_close(input);
}

static Bytes read_fixture(const char *path) {
    FILE *f=fopen(path,"rb");
    assert(f && !fseek(f,0,SEEK_END));
    const long length=ftell(f);
    assert(length>0 && length%SECTOR==0 && !fseek(f,0,SEEK_SET));
    Bytes bytes={malloc((size_t)length),(size_t)length};
    assert(bytes.p && fread(bytes.p,1,bytes.length,f)==bytes.length && !fclose(f));
    return bytes;
}

typedef struct IndexPartitionIo {
    Bytes *partition;
    DollyBlockSource *source;
    uint64_t edit_offset;
    unsigned writes;
    int online,bad_audit;
} IndexPartitionIo;

static int index_partition_safe(void *context,int restoring) {
    IndexPartitionIo *io=context;
    (void)restoring;
    return !io->online;
}

static DollyBlockWriteStatus index_partition_write(void *context,uint64_t at,const unsigned char *data) {
    IndexPartitionIo *io=context;
    if(at!=io->edit_offset || at>io->partition->length || SECTOR>io->partition->length-at)
        return DOLLY_WRITE_REJECTED;
    ++io->writes;
    memcpy(io->partition->p+at,data,SECTOR);
    return DOLLY_WRITE_VERIFIED;
}

static int index_partition_audit(void *context) {
    IndexPartitionIo *io=context;
    DollyHfsAudit audit;
    return !io->bad_audit &&
        dolly_hfs_audit_ownership(io->source,0,io->partition->length,&audit)==DOLLY_HFS_AUDIT_OK &&
        audit.ownership_scanned &&
        dolly_hfs_audit_catalog_order(io->source,0,io->partition->length,NULL)==DOLLY_HFS_GRAPH_OK &&
        dolly_hfs_audit_extent_index(io->source,0,io->partition->length)==DOLLY_HFS_AUDIT_OK &&
        dolly_hfs_verify_node_maps(io->source,io->partition->length);
}

static void test_index_partition(const Bytes *damaged,const Bytes *expected,
                                 const HfsFileMdbEdit edits[2]) {
    const size_t start=3u*SECTOR,size=damaged->length+start+5u*SECTOR;
    unsigned char *disk=malloc(size),*reference=malloc(size);
    assert(disk && reference);
    memset(disk,0x6a,size);
    memcpy(disk+start,damaged->p,damaged->length);
    memcpy(reference,disk,size);
    Bytes partition={disk+start,damaged->length};
    DollyBlockSource *input=source(&partition);
    IndexPartitionIo target={&partition,input,edits[1].offset,0,1,0};
    const DollyHfsMdbIo io={&target,index_partition_safe,index_partition_write,index_partition_audit};
    assert(dolly_hfs_commit_mdb(&io,edits,2u)==DOLLY_HFS_MDB_BLOCKED);
    assert(!target.writes && !memcmp(disk,reference,size));
    target.online=0;target.bad_audit=1;
    assert(dolly_hfs_commit_mdb(&io,edits,2u)==DOLLY_HFS_MDB_ROLLED_BACK);
    assert(target.writes==2u && !memcmp(disk,reference,size));
    target.bad_audit=0;
    assert(dolly_hfs_commit_mdb(&io,edits,2u)==DOLLY_HFS_MDB_VERIFIED);
    memcpy(reference+start,expected->p,expected->length);
    assert(target.writes==3u && !memcmp(disk,reference,size));
    dolly_block_close(input);
    free(reference);
    free(disk);
}

static void plugin_catalog_copy(const char *path,const char *reference,int mode) {
    const int index=mode==1,file=mode==2;
    Bytes bytes=read_fixture(path),expected=read_fixture(reference);
    assert(bytes.length==expected.length);
    DollyBlockSource *input=source(&bytes);
    const DollyPluginHost common={.size=sizeof(common)};
    const DollyOperationHost host={sizeof(host),&common,NULL};
    DollyHfsPluginResult result;
    DollyHfsPluginRequest req={sizeof(req),input,0,bytes.length,0,NULL,NULL,&result,NULL};
    assert(!dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_REPAIR_COPY,&req) && !result.view);
    if(index)assert(!dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_REPAIR_METADATA,&req) && !result.view);
    if(file) {
        const unsigned old[]={DOLLY_HFS_OP_REPAIR_METADATA,DOLLY_HFS_OP_REPAIR_CATALOG_INDEX,
            DOLLY_HFS_OP_REPAIR_EXTENT_INDEX,DOLLY_HFS_OP_REPAIR_LEAF_COUNT,DOLLY_HFS_OP_REPAIR_LEAF_HEADER};
        for(unsigned i=0;i<sizeof(old)/sizeof(*old);++i)
            assert(!dolly_hfs_plugin_entry(&host,old[i],&req) && !result.view && !dolly_plugin_host);
    }
    assert(dolly_hfs_plugin_entry(&host,file?DOLLY_HFS_OP_REPAIR_CATALOG_THREAD:
                                            DOLLY_HFS_OP_REPAIR_CATALOG_INDEX,&req));
    DollyBlockSource *view=result.view;
    assert(view && result.detail.repair.audit.issues==
           (index?DOLLY_HFS_INDEX_COPY_REPAIR:file?DOLLY_HFS_FILE_THREAD_COPY_REPAIR:DOLLY_HFS_DIR_THREAD_COPY_REPAIR));
    unsigned char *actual=malloc(bytes.length);
    assert(actual && dolly_block_read(view,0,actual,bytes.length).status==DOLLY_BLOCK_OK &&
           !memcmp(expected.p,actual,bytes.length));
    const unsigned char *mdb=bytes.p+2u*SECTOR;
    const unsigned first=(unsigned)mdb[28]*256u+mdb[29];
    const unsigned allocation=(unsigned)mdb[20]<<24|(unsigned)mdb[21]<<16|(unsigned)mdb[22]<<8|mdb[23];
    const unsigned extent=(unsigned)mdb[150]*256u+mdb[151];
    const uint64_t header=(uint64_t)first*SECTOR+(uint64_t)extent*allocation;
    const uint64_t leaf=(uint64_t)result.detail.repair.repair_sector*SECTOR;
    const unsigned field=result.detail.repair.repair_field;
    assert(header!=leaf && header+SECTOR<=bytes.length && leaf+SECTOR<=bytes.length);
    const uint32_t main_sector=result.detail.repair.repair_sector;
    const uint32_t auxiliary=result.detail.repair.repair_aux_sector;
    assert(index?auxiliary==0u:auxiliary==header/SECTOR);
    HfsFileMdbEdit reviewed_copy[2],fresh_copy[2];
    assert(dolly_hfs_copy_snapshot(input,view,bytes.length,main_sector,auxiliary,reviewed_copy)==(index?1u:2u));
    assert(!reviewed_copy[0].first && !reviewed_copy[0].limit &&
           !reviewed_copy[1].first && !reviewed_copy[1].limit);
    assert(dolly_hfs_copy_snapshot(input,view,bytes.length,main_sector,auxiliary,fresh_copy));
    assert(dolly_hfs_same_edits(reviewed_copy,fresh_copy));
    assert(!dolly_hfs_copy_snapshot(input,view,bytes.length,main_sector,main_sector,fresh_copy));
    assert(!dolly_hfs_copy_snapshot(input,view,bytes.length,2,auxiliary,fresh_copy));
    if(!index) {
        bytes.p[header+20u]^=1u;
        assert(dolly_block_read(view,header,actual,SECTOR).status==DOLLY_BLOCK_EIO);
        assert(!dolly_hfs_copy_snapshot(input,view,bytes.length,main_sector,auxiliary,fresh_copy));
        bytes.p[header+20u]^=1u;
    }
    bytes.p[leaf+14u]^=1u;
    assert(dolly_block_read(view,leaf,actual,SECTOR).status==DOLLY_BLOCK_EIO);
    assert(!dolly_hfs_copy_snapshot(input,view,bytes.length,main_sector,auxiliary,fresh_copy));
    bytes.p[leaf+14u]^=1u;
    req.source=view;
    assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_AUDIT_CATALOG_ORDER,&req));
    assert(result.audit_status==DOLLY_HFS_AUDIT_OK);
    req.close_view=view;
    assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_CLOSE_VIEW,&req) && !dolly_plugin_host);
    if(index) {
        HfsFileMdbEdit edit={.offset=leaf};
        memcpy(edit.before,bytes.p+leaf,SECTOR);
        memcpy(edit.after,expected.p+leaf,SECTOR);
        assert(dolly_hfs_inline_index_edit(mdb,bytes.length/SECTOR,&edit,field));
        assert(edit.first==field && edit.limit>field && edit.limit<SECTOR);
        assert(!dolly_hfs_inline_index_edit(mdb,bytes.length/SECTOR,&edit,field+1u));
        edit.after[edit.limit]^=1u; /* Immediately outside meaningful key bytes. */
        assert(!dolly_hfs_inline_index_edit(mdb,bytes.length/SECTOR,&edit,field));
        edit.after[edit.limit]^=1u;
        edit.after[field+4u]^=1u; /* Don't resize a name. */
        assert(!dolly_hfs_inline_index_edit(mdb,bytes.length/SECTOR,&edit,field));
        edit.after[field+4u]^=1u;
        const unsigned end=(unsigned)edit.before[508]*256u+edit.before[509];
        edit.after[end-1u]^=1u; /* No child pointer edits. */
        assert(!dolly_hfs_inline_index_edit(mdb,bytes.length/SECTOR,&edit,field));
        edit.after[end-1u]^=1u;
        unsigned char disjoint_mdb[SECTOR];
        memcpy(disjoint_mdb,mdb,SECTOR);
        memset(disjoint_mdb+150u,0,12u);
        assert(!dolly_hfs_inline_index_edit(disjoint_mdb,bytes.length/SECTOR,&edit,field));
        assert(dolly_hfs_inline_index_edit(mdb,bytes.length/SECTOR,&edit,field));
        HfsFileMdbEdit reviewed[2]={{0},edit},current[2]={{0},edit};
        assert(dolly_hfs_same_edits(reviewed,current));
        current[1].before[field]^=1u;
        assert(!dolly_hfs_same_edits(reviewed,current));
        current[1]=edit;
        current[1].offset+=SECTOR;
        assert(!dolly_hfs_same_edits(reviewed,current));
        current[1]=edit;
        current[0].before[34]^=1u;
        assert(!dolly_hfs_same_edits(reviewed,current));
        test_index_partition(&bytes,&expected,reviewed);
        /* Apply only the native write envelope and re-audit the actual bytes. */
        memcpy(bytes.p+leaf+edit.first,edit.after+edit.first,edit.limit-edit.first);
        assert(!memcmp(bytes.p,expected.p,bytes.length));
        req.source=input;
        assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_AUDIT_CATALOG_ORDER,&req));
        assert(result.audit_status==DOLLY_HFS_AUDIT_OK);
    }
    free(actual);
    dolly_block_close(input);
    free(bytes.p);
    free(expected.p);
}

static void plugin_conversion(const char *path,const char *reference,int approve) {
    Bytes bytes=read_fixture(path);
    DollyBlockSource *input=source(&bytes);
    const DollyPluginHost common={.size=sizeof(common)};
    const DollyOperationHost host={sizeof(host),&common,NULL};
    DollyHfsPluginResult result;
    DollyHfsPluginRequest req={sizeof(req),input,0,bytes.length,1600,NULL,NULL,&result,NULL};
    if(!strcmp(reference,"reject") || !strcmp(reference,"reject-unsafe")) {
        assert(!dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_CONVERT_VIEW,&req));
        assert(!result.view && !dolly_plugin_host && result.error[0]);
        if(!strcmp(reference,"reject-unsafe")) {
            DollyHfsPlusLossReview *review=calloc(1,sizeof(*review));
            assert(review);
            req.omissions=review;
            assert(!dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_PLAN_OMISSIONS,&req));
            assert(!review->count && !result.view && !dolly_plugin_host);
            review->count=1; /* A fabricated approval cannot bypass ownership or payload checks. */
            assert(!dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_CONVERT_APPROVED,&req));
            assert(!result.view && !dolly_plugin_host);
            free(review);
        }
    } else {
        Bytes expected=read_fixture(reference);
        const uint32_t action=approve==-2?DOLLY_HFS_OP_CONVERT_MACROMAN:
                              approve==-1?DOLLY_HFS_OP_CONVERT_MACCE:
                              approve?DOLLY_HFS_OP_CONVERT_APPROVED:DOLLY_HFS_OP_CONVERT_VIEW;
        req.target_sectors=expected.length/SECTOR;
        DollyHfsPlusLossReview *review=NULL;
        if(approve<0) {
            assert(!dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_CONVERT_VIEW,&req));
            assert(!result.view && !dolly_plugin_host);
            review=calloc(1,sizeof(*review));
            assert(review);
            req.omissions=review;
            assert(!dolly_hfs_plugin_entry(&host,action,&req) && !result.view);
            assert(strstr(result.error,"does not apply omissions"));
            req.omissions=NULL;
            req.start=SECTOR;
            req.bytes-=SECTOR;
            assert(!dolly_hfs_plugin_entry(&host,action,&req) && !result.view);
            req.start=0;
            req.bytes=bytes.length;
        }
        if(approve>0) {
            assert(!dolly_hfs_plugin_entry(&host,action,&req) && !result.view);
            review=calloc(1,sizeof(*review));
            assert(review);
            req.omissions=review;
            assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_PLAN_OMISSIONS,&req));
            assert(review->count==(unsigned)(approve>=2?4:3) && !result.view && !dolly_plugin_host);
            const unsigned count=review->count;
            --review->count;
            assert(!dolly_hfs_plugin_entry(&host,action,&req) && !result.view);
            assert(strstr(result.error,"no longer match"));
            review->count=count;
            review->items[1].value_sha256[0]^=1;
            assert(!dolly_hfs_plugin_entry(&host,action,&req) && !result.view);
            assert(strstr(result.error,"no longer match"));
            review->items[1].value_sha256[0]^=1;

            if(approve>=2) {
                unsigned char *reviewed_value=NULL;
                const unsigned char dates[]={0xd0,0x12,0x34,0x56,0xd0,0x9a,0xbc,0xde};
                const unsigned char bsd_ids[]={0,0,0x12,0x34,0,0,0x56,0x78};
                const unsigned char *marker=approve==2?dates:bsd_ids;
                for(size_t i=0;i+sizeof(dates)<=bytes.length;++i) {
                    if(memcmp(bytes.p+i,marker,sizeof(dates)))continue;
                    assert(!reviewed_value);
                    reviewed_value=bytes.p+i;
                }
                assert(reviewed_value && review->items[3].kind==
                       (approve==2?DOLLY_HFS_PLUS_EXTRA_DATES:DOLLY_HFS_PLUS_BSD_PERMS));
                reviewed_value[7]^=1;
                assert(!dolly_hfs_plugin_entry(&host,action,&req) && !result.view);
                assert(!dolly_plugin_host && strstr(result.error,"no longer match"));
                reviewed_value[7]^=1;
            }

            /* Change a real on-disk value after review without altering the
             * source's size, header, catalog owner, name or attribute length. */
            unsigned char *tag_value=NULL;
            for(size_t i=0;i+4u<=bytes.length;++i) {
                if(memcmp(bytes.p+i,"tags",4u))continue;
                assert(!tag_value);
                tag_value=bytes.p+i;
            }
            assert(tag_value);
            *tag_value='T';
            assert(!dolly_hfs_plugin_entry(&host,action,&req) && !result.view);
            assert(!dolly_plugin_host && strstr(result.error,"no longer match"));
            assert(*tag_value=='T');
            assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_PLAN_OMISSIONS,&req));
            assert(review->count==(unsigned)(approve>=2?4:3) && !result.view && !dolly_plugin_host);
            /* The refreshed approval must not apply if the source changes back. */
            *tag_value='t';
            assert(!dolly_hfs_plugin_entry(&host,action,&req) && !result.view);
            assert(!dolly_plugin_host && strstr(result.error,"no longer match"));
            assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_PLAN_OMISSIONS,&req));
            assert(review->count==(unsigned)(approve>=2?4:3) && !result.view && !dolly_plugin_host);
        }
        assert(dolly_hfs_plugin_entry(&host,action,&req));
        DollyBlockSource *view=result.view;
        assert(view && dolly_block_size(view)==expected.length && dolly_plugin_host==&common);
        assert(result.bad_cnid==80);
        free(review);
        req.omissions=NULL;
        req.source=view;
        req.bytes=expected.length;
        assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_AUDIT,&req));
        assert(result.audit_status==DOLLY_HFS_AUDIT_OK && result.detail.audit.ownership_scanned);
        unsigned char buffer[4096];
        for(size_t offset=0;offset<expected.length;) {
            const size_t left=expected.length-offset;
            const size_t n=left<sizeof(buffer)?left:sizeof(buffer);
            assert(dolly_block_read(view,offset,buffer,n).status==DOLLY_BLOCK_OK);
            assert(!memcmp(expected.p+offset,buffer,n));
            offset+=n;
        }
        /* Read overlapping byte slices around the bitmap start and
         * its first sector break, not only transfer-sized buffers. */
        const size_t probes[]={3u*SECTOR-5u,3u*SECTOR+1u,4u*SECTOR-7u,4u*SECTOR+3u};
        for(unsigned i=0;i<sizeof(probes)/sizeof(*probes);++i) {
            assert(dolly_block_read(view,probes[i],buffer,37u).status==DOLLY_BLOCK_OK);
            assert(!memcmp(expected.p+probes[i],buffer,37u));
        }
        req.close_view=view;
        assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_CLOSE_VIEW,&req) && !dolly_plugin_host);
        free(expected.p);
    }
    dolly_block_close(input);
    free(bytes.p);
}

int main(int argc,char **argv) {
    if(argc==4 && (!strcmp(argv[3],"thread-copy") || !strcmp(argv[3],"index-copy") ||
                   !strcmp(argv[3],"file-thread-copy"))) {
        plugin_catalog_copy(argv[1],argv[2],!strcmp(argv[3],"file-thread-copy")?2:!strcmp(argv[3],"index-copy"));
        return 0;
    }
    if(argc==4 && (!strcmp(argv[3],"continued-index") || !strcmp(argv[3],"index-length"))) {
        const int continued=!strcmp(argv[3],"continued-index");
        Bytes bytes=read_fixture(argv[1]),expected=read_fixture(argv[2]);
        assert(bytes.length==expected.length);
        DollyBlockSource *input=source(&bytes);
        const DollyPluginHost common={.size=sizeof(common)};
        const DollyOperationHost host={sizeof(host),&common,NULL};
        DollyHfsPluginResult result;
        DollyHfsPluginRequest req={sizeof(req),input,0,bytes.length,0,NULL,NULL,&result,NULL};
        assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_REPAIR_TREE_HEADER,&req));
        assert(result.detail.repair.audit.issues==DOLLY_HFS_INDEX_COPY_REPAIR);
        DollyHfsFreeCountRepair plan=result.detail.repair;
        req.close_view=result.view;
        assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_CLOSE_VIEW,&req));
        HfsFileMdbEdit reviewed[2]={0};
        HfsFileMdbEdit *e=&reviewed[1];
        e->offset=(uint64_t)plan.repair_sector*SECTOR;
        memcpy(e->before,bytes.p+e->offset,SECTOR);
        memcpy(e->after,expected.p+e->offset,SECTOR);
        const unsigned char *mdb=bytes.p+2u*SECTOR;
        const uint64_t span=bytes.length/SECTOR;
        const unsigned k=plan.repair_field,n=plan.repair_key_length;
        assert(!dolly_hfs_inline_index_edit(mdb,span,e,k));
        if(continued) {
            assert(plan.repair_aux_sector && plan.repair_logical_sector && !n);
            const uint32_t witness=plan.repair_aux_sector,logical=plan.repair_logical_sector;
            memcpy(e->witness,bytes.p+(size_t)witness*SECTOR,SECTOR);
            assert(dolly_hfs_continued_catalog_index_edit(mdb,span,e,k,n,witness,logical));
            assert(!dolly_hfs_continued_catalog_index_edit(mdb,span,e,k,n,witness,logical+1u));
            assert(!dolly_hfs_continued_catalog_index_edit(mdb,span,e,k,n,plan.repair_sector,logical));
            HfsFileMdbEdit fresh[2];
            memcpy(fresh,reviewed,sizeof(fresh));
            fresh[1].witness[220]^=1u;
            assert(!dolly_hfs_same_edits(reviewed,fresh));
            fresh[1]=*e;
            fresh[1].witness[21]^=1u; /* Wrong logical continuation start. */
            assert(!dolly_hfs_continued_catalog_index_edit(mdb,span,&fresh[1],k,n,witness,logical));
        } else {
            assert(n && !plan.repair_aux_sector);
            assert(dolly_hfs_inline_index_edit_reviewed(mdb,span,e,k,n));
            assert(!dolly_hfs_inline_index_edit_reviewed(mdb,span,e,k,n+1u));
        }
        dolly_block_close(input);
        free(expected.p);free(bytes.p);
        return 0;
    }
    if(argc==4 && !strcmp(argv[3],"extent-index-copy")) {
        Bytes bytes=read_fixture(argv[1]),expected=read_fixture(argv[2]);
        assert(bytes.length==expected.length);
        DollyBlockSource *input=source(&bytes),*good=source(&expected);
        const DollyPluginHost common={.size=sizeof(common)};
        const DollyOperationHost host={sizeof(host),&common,NULL};
        DollyHfsPluginResult result;
        DollyHfsPluginRequest req={sizeof(req),input,0,bytes.length,0,NULL,NULL,&result,NULL};
        const unsigned legacy[]={DOLLY_HFS_OP_REPAIR_COPY,DOLLY_HFS_OP_REPAIR_METADATA,
                                 DOLLY_HFS_OP_REPAIR_CATALOG_INDEX};
        for(unsigned i=0;i<sizeof(legacy)/sizeof(*legacy);++i) {
            assert(!dolly_hfs_plugin_entry(&host,legacy[i],&req));
            assert(!result.view && !dolly_plugin_host);
        }
        assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_REPAIR_EXTENT_INDEX,&req));
        assert(result.detail.repair.audit.issues==DOLLY_HFS_EXTENT_INDEX_COPY_REPAIR && result.view);
        DollyBlockSource *view=result.view;
        const size_t at=(size_t)result.detail.repair.repair_sector*SECTOR;
        const unsigned field=result.detail.repair.repair_field;
        for(size_t off=0;off<bytes.length;off+=SECTOR) {
            unsigned char emitted[SECTOR];
            assert(dolly_block_read(view,off,emitted,SECTOR).status==DOLLY_BLOCK_OK);
            assert(!memcmp(expected.p+off,emitted,SECTOR));
        }
        req.source=good;
        assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_AUDIT_EXTENT_INDEX,&req));
        bytes.p[at+100]^=1; /* Unrelated byte in the source preimage changed. */
        unsigned char blocked[SECTOR];
        assert(dolly_block_read(view,at,blocked,SECTOR).status==DOLLY_BLOCK_EIO);
        bytes.p[at+100]^=1;
        req.close_view=view;
        assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_CLOSE_VIEW,&req) && !dolly_plugin_host);
        HfsFileMdbEdit reviewed[2]={{0},{.offset=at}},fresh[2];
        HfsFileMdbEdit *edit=&reviewed[1];
        const unsigned char *mdb=bytes.p+2u*SECTOR;
        reviewed[0].offset=2u*SECTOR;
        memcpy(reviewed[0].before,mdb,SECTOR);
        memcpy(reviewed[0].after,mdb,SECTOR);
        memcpy(edit->before,bytes.p+at,SECTOR);
        memcpy(edit->after,expected.p+at,SECTOR);
        assert(dolly_hfs_inline_extent_index_edit(mdb,bytes.length/SECTOR,edit,field));
        assert(edit->first==field && edit->limit==field+7u);
        assert(!dolly_hfs_inline_index_edit(mdb,bytes.length/SECTOR,edit,field));
        assert(!dolly_hfs_inline_extent_index_edit(mdb,bytes.length/SECTOR,edit,field+1u));
        for(unsigned i=0;i<SECTOR;++i) {
            if(i>=field && i<field+7u)continue;
            edit->after[i]^=1u;
            assert(!dolly_hfs_inline_extent_index_edit(mdb,bytes.length/SECTOR,edit,field));
            edit->after[i]^=1u;
        }
        unsigned char disputed[SECTOR];
        memcpy(disputed,mdb,SECTOR);
        disputed[131]=0;disputed[132]=2;disputed[133]=0; /* logical EOF at first node */
        assert(!dolly_hfs_inline_extent_index_edit(disputed,bytes.length/SECTOR,edit,field));
        memcpy(disputed,mdb,SECTOR);
        memcpy(disputed+150u,disputed+134u,4u); /* Catalog claims the same sectors. */
        assert(!dolly_hfs_inline_extent_index_edit(disputed,bytes.length/SECTOR,edit,field));
        memcpy(disputed,mdb,SECTOR);
        disputed[137]=0; /* No inline extent owns the sector. */
        assert(!dolly_hfs_inline_extent_index_edit(disputed,bytes.length/SECTOR,edit,field));
        memcpy(fresh,reviewed,sizeof(fresh));
        fresh[0].before[34]^=1u;
        assert(!dolly_hfs_same_edits(reviewed,fresh));
        memcpy(fresh,reviewed,sizeof(fresh));
        fresh[1].before[150]^=1u;
        assert(!dolly_hfs_same_edits(reviewed,fresh));
        test_index_partition(&bytes,&expected,reviewed);
        memcpy(bytes.p+at+field,edit->after+field,7u);
        assert(!memcmp(expected.p,bytes.p,bytes.length));
        req.source=input;
        assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_AUDIT_EXTENT_INDEX,&req));
        assert(result.audit_status==DOLLY_HFS_AUDIT_OK);
        dolly_block_close(good);dolly_block_close(input);
        free(expected.p);free(bytes.p);
        return 0;
    }
    if(argc==4 && (!strcmp(argv[3],"leaf-count-copy") || !strcmp(argv[3],"leaf-anchor-copy") ||
                   !strcmp(argv[3],"tree-header-copy"))) {
        const int structural=!strcmp(argv[3],"tree-header-copy");
        const int anchor=!strcmp(argv[3],"leaf-anchor-copy");
        Bytes bytes=read_fixture(argv[1]),expected=read_fixture(argv[2]);
        assert(bytes.length==expected.length);
        DollyBlockSource *input=source(&bytes);
        const DollyPluginHost common={.size=sizeof(common)};
        const DollyOperationHost host={sizeof(host),&common,NULL};
        DollyHfsPluginResult result;
        DollyHfsPluginRequest req={sizeof(req),input,0,bytes.length,0,NULL,NULL,&result,NULL};
        const unsigned legacy[]={DOLLY_HFS_OP_REPAIR_COPY,DOLLY_HFS_OP_REPAIR_METADATA,
                                 DOLLY_HFS_OP_REPAIR_CATALOG_INDEX,DOLLY_HFS_OP_REPAIR_EXTENT_INDEX};
        for(unsigned i=0;i<sizeof(legacy)/sizeof(*legacy);++i) {
            assert(!dolly_hfs_plugin_entry(&host,legacy[i],&req));
            assert(!result.view && !dolly_plugin_host);
        }
        if(anchor) {
            assert(!dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_REPAIR_LEAF_COUNT,&req));
            assert(!result.view && !dolly_plugin_host);
        }
        if(structural) {
            assert(!dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_REPAIR_CATALOG_THREAD,&req));
            assert(!result.view && !dolly_plugin_host);
        }
        assert(dolly_hfs_plugin_entry(&host,structural?DOLLY_HFS_OP_REPAIR_TREE_HEADER:anchor?DOLLY_HFS_OP_REPAIR_LEAF_HEADER:
                                                     DOLLY_HFS_OP_REPAIR_LEAF_COUNT,&req));
        assert(result.detail.repair.audit.issues==(structural?DOLLY_HFS_TREE_HEADER_REPAIR:anchor?DOLLY_HFS_LEAF_ANCHOR_COPY_REPAIR:
                                                          DOLLY_HFS_LEAF_COUNT_COPY_REPAIR) && result.view);
        const unsigned field=result.detail.repair.repair_field;
        assert((structural?(field==16u || field==36u || field==40u):anchor?(field==24u || field==28u):field==20u) && !result.detail.repair.repair_aux_sector);
        DollyBlockSource *view=result.view;
        const size_t at=(size_t)result.detail.repair.repair_sector*SECTOR;
        HfsFileMdbEdit edits[2];
        assert(dolly_hfs_copy_snapshot(input,view,bytes.length,at/SECTOR,0,edits)==1u);
        assert(!edits[0].first && !edits[0].limit);
        for(size_t off=0;off<bytes.length;off+=SECTOR) {
            unsigned char emitted[SECTOR];
            assert(dolly_block_read(view,off,emitted,SECTOR).status==DOLLY_BLOCK_OK);
            assert(!memcmp(expected.p+off,emitted,SECTOR));
        }
        req.source=view;
        assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_VERIFY_NODE_MAPS,&req));
        assert(result.audit_status==DOLLY_HFS_AUDIT_OK);
        bytes.p[at+100]^=1;
        unsigned char blocked[SECTOR];
        assert(dolly_block_read(view,at,blocked,SECTOR).status==DOLLY_BLOCK_EIO);
        assert(!dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_VERIFY_NODE_MAPS,&req));
        assert(!dolly_hfs_copy_snapshot(input,view,bytes.length,at/SECTOR,0,edits));
        bytes.p[at+100]^=1;
        req.close_view=view;
        assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_CLOSE_VIEW,&req) && !dolly_plugin_host);
        memset(edits,0,sizeof(edits));
        const unsigned char *mdb=bytes.p+2u*SECTOR;
        HfsFileMdbEdit *header=&edits[1];
        edits[0].offset=2u*SECTOR;
        memcpy(edits[0].before,mdb,SECTOR);
        memcpy(edits[0].after,mdb,SECTOR);
        header->offset=at;
        memcpy(header->before,bytes.p+at,SECTOR);
        memcpy(header->after,expected.p+at,SECTOR);
        assert(dolly_hfs_inline_leaf_header_edit(mdb,bytes.length/SECTOR,header,field));
        assert(header->first==field && header->limit==field+4u);
        assert(!dolly_hfs_inline_leaf_header_edit(mdb,bytes.length/SECTOR,header,field+1u));
        for(unsigned i=0;i<SECTOR;++i) {
            if(i>=field && i<field+4u)continue;
            header->after[i]^=1u;
            assert(!dolly_hfs_inline_leaf_header_edit(mdb,bytes.length/SECTOR,header,field));
            header->after[i]^=1u;
        }
        if(anchor) {
            unsigned char valid[4];
            memcpy(valid,header->after+field,4u);
            memset(header->after+field,0,4u);
            assert(!dolly_hfs_inline_leaf_header_edit(mdb,bytes.length/SECTOR,header,field));
            memset(header->after+field,0xff,4u);
            assert(!dolly_hfs_inline_leaf_header_edit(mdb,bytes.length/SECTOR,header,field));
            memcpy(header->after+field,valid,4u);
        }
        const unsigned is_catalog=header->before[35]==37u;
        unsigned char disputed[SECTOR];
        memcpy(disputed,mdb,SECTOR);
        const unsigned owner=is_catalog?150u:134u,other=is_catalog?134u:150u;
        memcpy(disputed+other,disputed+owner,4u);
        assert(!dolly_hfs_inline_leaf_header_edit(disputed,bytes.length/SECTOR,header,field));
        memcpy(disputed,mdb,SECTOR);
        ++disputed[owner+1u]; /* Sector no longer maps to node zero. */
        assert(!dolly_hfs_inline_leaf_header_edit(disputed,bytes.length/SECTOR,header,field));
        memcpy(disputed,mdb,SECTOR);
        disputed[(is_catalog?146u:130u)+2u]^=2u; /* MDB tree size contradicts header. */
        assert(!dolly_hfs_inline_leaf_header_edit(disputed,bytes.length/SECTOR,header,field));
        header->before[507]^=1u;header->after[507]^=1u;
        assert(!dolly_hfs_inline_leaf_header_edit(mdb,bytes.length/SECTOR,header,field));
        header->before[507]^=1u;header->after[507]^=1u;
        HfsFileMdbEdit replayed[2];
        memcpy(replayed,edits,sizeof(replayed));
        replayed[0].before[34]^=1u;
        assert(!dolly_hfs_same_edits(edits,replayed));
        memcpy(replayed,edits,sizeof(replayed));
        replayed[1].before[100]^=1u;
        assert(!dolly_hfs_same_edits(edits,replayed));
        test_index_partition(&bytes,&expected,edits);
        memcpy(bytes.p+at+header->first,header->after+header->first,4u);
        assert(!memcmp(bytes.p,expected.p,bytes.length));
        req.source=input;
        assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_VERIFY_NODE_MAPS,&req));
        assert(result.audit_status==DOLLY_HFS_AUDIT_OK);
        dolly_block_close(input);
        free(expected.p);free(bytes.p);
        return 0;
    }
    if(argc==4 && !strcmp(argv[3],"extent-index-candidate")) {
        Bytes bytes=read_fixture(argv[1]),expected=read_fixture(argv[2]);
        assert(bytes.length==expected.length);
        DollyBlockSource *input=source(&bytes);
        const DollyPluginHost common={.size=sizeof(common)};
        const DollyOperationHost host={sizeof(host),&common,NULL};
        DollyHfsPluginResult result;
        DollyHfsPluginRequest req={sizeof(req),input,0,bytes.length,0,NULL,NULL,&result,NULL};
        assert(!dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_AUDIT_EXTENT_INDEX,&req));
        assert(result.audit_status==DOLLY_HFS_AUDIT_ISSUES && !result.view);
        DollyHfsIndexPatch patch;
        assert(dolly_hfs_find_extent_separator(input,bytes.length,&patch));
        assert(patch.length==7u && patch.field==15u && patch.sector+SECTOR<=bytes.length);
        const size_t at=(size_t)patch.sector+patch.field;
        assert(!memcmp(patch.before,bytes.p+at,patch.length));
        bytes.p[at+12u+6u]^=1u; /* Second separator must not be repaired together. */
        DollyHfsIndexPatch another;
        assert(!dolly_hfs_find_extent_separator(input,bytes.length,&another));
        bytes.p[at+12u+6u]^=1u;
        memcpy(bytes.p+at,patch.after,patch.length);
        assert(!memcmp(bytes.p,expected.p,expected.length));
        assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_AUDIT_EXTENT_INDEX,&req));
        assert(result.audit_status==DOLLY_HFS_AUDIT_OK && !result.view);
        dolly_block_close(input);
        free(bytes.p);
        free(expected.p);
        return 0;
    }
    if(argc==4 && !strcmp(argv[3],"hint")) {
        Bytes bytes=read_fixture(argv[1]);
        DollyBlockSource *input=source(&bytes);
        const DollyPluginHost common={.size=sizeof(common)};
        const DollyOperationHost host={sizeof(host),&common,NULL};
        DollyHfsPluginResult result;
        DollyHfsPluginRequest req={sizeof(req),input,0,bytes.length,0,NULL,NULL,&result,NULL};
        assert(dolly_hfs_plugin_entry(&host,DOLLY_HFS_OP_SCRIPT_HINT,&req));
        assert(result.detail.script_hint==(unsigned)atoi(argv[2]));
        assert(!result.view && !dolly_plugin_host);
        dolly_block_close(input);
        free(bytes.p);
        return 0;
    }
    if(argc==3 || argc==4) {
        int approve=0;
        if(argc==4) {
            if(!strcmp(argv[3],"approve"))approve=1;
            else if(!strcmp(argv[3],"approve-dates"))approve=2;
            else if(!strcmp(argv[3],"approve-bsd"))approve=3;
            else if(!strcmp(argv[3],"macce"))approve=-1;
            else if(!strcmp(argv[3],"macroman"))approve=-2;
            else return 1;
        }
        plugin_conversion(argv[1],argv[2],approve);
        return 0;
    }
    assert(argc==1);
    plugin_lifecycle();
    plugin_metadata_repair_lifecycle();
    static unsigned char flat[FROM],disk[DISK],old_disk[DISK],out[OUT],initial[FROM];
    hfs(flat);memcpy(initial,flat,FROM);
    rdb(disk);memcpy(old_disk,disk,DISK);
    Bytes infile={flat,FROM},diskfile={disk,DISK},outfile={out,OUT};
    DollyBlockSource *file=source(&infile),*dev=source(&diskfile),*returned=source(&outfile),*view=NULL;
    DollyRdb map;
    assert(dolly_rdb_scan(dev,0,SECTOR,8,&map)==DOLLY_RDB_OK && map.partition_count==2);
    const DollyShapeExtent in={DOLLY_SHAPE_FILEDISK,0,FROM},
        to={DOLLY_SHAPE_DEVICEDISK,map.partitions[0].start_bytes,map.partitions[0].length_bytes},
        extracted={DOLLY_SHAPE_FILEDISK,0,OUT};
    assert(to.start==FIRST && to.bytes==PART);
    DollyHfsResizePlan plan;
    assert(dolly_shapeshifter_resize_source(file,in,in,&plan,&view) && !view);
    assert(dolly_shapeshifter_resize_source(file,in,
            (DollyShapeExtent){DOLLY_SHAPE_DEVICEDISK,UINT64_C(0x100000000)-SECTOR,PART},&plan,&view) && !view);
    assert(dolly_shapeshifter_resize_source(file,in,
            (DollyShapeExtent){DOLLY_SHAPE_DEVICEDISK,FIRST,UINT64_C(0x80000000)},&plan,&view) && !view);
    FaultySource fault={&infile,0};
    DollyBlockSource *faulty=NULL;
    assert(dolly_block_open_backend(FROM,fail_data_read,no_close,&fault,&faulty)==DOLLY_BLOCK_OK);
    assert(!dolly_shapeshifter_resize_source(faulty,in,to,&plan,&view) && view);
    DollyBlockTarget span={.capacity=DISK,.start=to.start,.length=to.bytes,.sector_bytes=SECTOR,
        .max_transfer=BATCH,.context=&diskfile,.write=write_bytes,.flush=flush_bytes,.readback=read_bytes};
    DollyRestoreTransfer job;
    unsigned char trial[BATCH];
    assert(dolly_restore_transfer_init(&job,view,to.bytes,SECTOR,BATCH,&span,write_batch,1));
    job.source_check_bytes=to.bytes;
    fault.enabled=1;
    while(job.state==DOLLY_RESTORE_TRANSFERRING)
        (void)dolly_restore_transfer_step(&job,trial,sizeof(trial));
    assert(job.state==DOLLY_RESTORE_READ_FAILED && !job.processed);
    assert(!memcmp(old_disk,disk,DISK));
    dolly_block_close(view);
    dolly_block_close(faulty);

    assert(!dolly_shapeshifter_resize_source(file,in,to,&plan,&view) && view);
    transfer(view,&diskfile,to.start,to.bytes);
    dolly_block_close(view);
    assert(!memcmp(flat,initial,FROM));
    assert(!memcmp(old_disk,disk,FIRST));
    assert(!memcmp(old_disk+FIRST+PART,disk+FIRST+PART,DISK-FIRST-PART));
    memcpy(old_disk,disk,DISK);
    assert(!dolly_shapeshifter_resize_source(dev,to,extracted,&plan,&view) && view);
    transfer(view,&outfile,0,OUT);
    dolly_block_close(view);
    assert(!memcmp(old_disk,disk,DISK));
    assert(!memcmp(out+9*SECTOR,"A data",6) && !memcmp(out+13*SECTOR,"Resource",8));
    DollyHfsAudit report;
    assert(dolly_hfs_audit_ownership(returned,0,OUT,&report)==DOLLY_HFS_AUDIT_OK);
    assert(report.ownership_scanned && report.data_blocks==1 && report.resource_blocks==1);
    dolly_block_close(returned);dolly_block_close(dev);dolly_block_close(file);
    return 0;
}
