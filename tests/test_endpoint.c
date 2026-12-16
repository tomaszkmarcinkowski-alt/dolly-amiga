#include "dolly_endpoint.h"
#include "dolly_plugin_catalog.h"
#include "dolly_operation_plugin.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static void test_smart_copy_selection(void) {
    DollyEndpoint partition={0},logical={0},other={0};
    assert(dolly_endpoint_set_partition(&partition,0,0,0));
    assert(dolly_endpoint_set_logical(&logical,0));
    assert(dolly_smart_copy_can_start(&partition,&logical));
    assert(dolly_smart_copy_can_start(&logical,&partition));
    assert(!dolly_demo_can_start(DOLLY_DEMO_COPY,&partition,&logical));
    assert(!dolly_demo_can_start(DOLLY_DEMO_COPY,&logical,&partition));
    assert(!dolly_smart_copy_can_start(&logical,&logical));
    assert(!dolly_smart_copy_can_start(&partition,&partition));
    assert(!dolly_smart_copy_can_start(&partition,&other));
    assert(dolly_endpoint_set_unit(&other,0,1));
    assert(!dolly_smart_copy_can_start(&other,&partition));
    assert(!dolly_smart_copy_can_start(&logical,&other));
    assert(dolly_endpoint_set_logical(&other,1));
    assert(dolly_smart_copy_can_start(&logical,&other));
}

static void test_apple_physical_copy_route(void) {
    DollyEndpoint disk={0},partition={0};
    assert(dolly_endpoint_set_unit(&disk,0,1));
    assert(dolly_endpoint_set_partition(&partition,0,2,0));
    assert(!dolly_demo_can_start(DOLLY_DEMO_COPY,&disk,&partition));
    partition.selected_rdb_dos_type=UINT32_C(0x48465300);
    assert(dolly_demo_can_start(DOLLY_DEMO_COPY,&disk,&partition));
    assert(!dolly_smart_copy_can_start(&disk,&partition));
    assert(dolly_endpoint_set_unit(&disk,0,2));
    assert(!dolly_demo_can_start(DOLLY_DEMO_COPY,&disk,&partition));
}

static void test_selected_filesystem_capabilities(void) {
    const uint32_t copy=1u<<DOLLY_PLUGIN_COPY_SLOT;
    const uint32_t grow=1u<<DOLLY_PLUGIN_GROW_SLOT;
    const uint32_t shrink=1u<<DOLLY_PLUGIN_SHRINK_SLOT;
    assert(dolly_plugin_copy_slots(0,512,1024)==copy);
    assert(dolly_plugin_copy_slots(1,512,512)==copy);
    assert(dolly_plugin_copy_slots(1,512,1024)==grow);
    assert(dolly_plugin_copy_slots(1,1024,512)==shrink);
    assert(dolly_plugin_copy_slots(1,512,0)==(copy|grow|shrink));
    assert(dolly_plugin_copy_slots(1,0,512)==(copy|grow|shrink));

    DollyEndpoint endpoint={0};
    assert(dolly_endpoint_set_partition(&endpoint,0,0,0));
    endpoint.selected_rdb_dos_type=UINT32_C(0x444f5303);
    assert(dolly_endpoint_set_logical(&endpoint,0));
    assert(!endpoint.selected_rdb_dos_type);
}

static void test_plugin_revision(void) {
    DollyPluginDescriptor descriptor={0};
    assert(dolly_plugin_revision(&descriptor)==0);
    descriptor.descriptor_bytes=DOLLY_PLUGIN_MANIFEST_BYTES;
    memcpy(descriptor.descriptor+16,"\x00\x00\x01\x02",4);
    assert(dolly_plugin_revision(&descriptor)==258);
}

static void put32(unsigned char *p,uint32_t value) {
    for(unsigned i=0;i<4;i++)p[i]=(unsigned char)(value>>(24u-i*8u));
}
static void test_operation_manifest(void) {
    unsigned char h[64]={0};
    DollyPluginDescriptor d;
    put32(h,1011u);
    put32(h+8,1u);
    put32(h+20,8u);
    put32(h+24,1001u);
    put32(h+28,8u);
    memcpy(h+32,"DOLO",4);
    put32(h+36,DOLLY_OPERATION_MANIFEST_BYTES);
    put32(h+40,DOLLY_OPERATION_ABI);
    put32(h+44,DOLLY_OPERATION_DIAGNOSTICS);
    put32(h+48,1);
    put32(h+52,24);
    assert(dolly_operation_plugin_decode(h,56,DOLLY_OPERATION_DIAGNOSTICS,&d));
    assert(dolly_operation_plugin_offset(&d)==24);
    assert(dolly_plugin_check_loaded(&d,h+32,32));
    assert(!dolly_plugin_check_loaded(&d,h+32,31));
    h[51]^=1;
    assert(!dolly_plugin_check_loaded(&d,h+32,32));
    h[51]^=1;
    assert(!dolly_plugin_decode(h,sizeof(h),&d));
    for(unsigned n=0;n<56;n++)
        assert(!dolly_operation_plugin_decode(h,n,DOLLY_OPERATION_DIAGNOSTICS,&d));
    assert(!dolly_operation_plugin_decode(h,sizeof(h),DOLLY_OPERATION_DIAGNOSTICS+1,&d));
    put32(h+44,DOLLY_OPERATION_SFS_VET);
    assert(!dolly_operation_plugin_decode(h,sizeof(h),DOLLY_OPERATION_SFS_VET,&d));
    assert(!dolly_operation_plugin_decode(h,sizeof(h),DOLLY_OPERATION_DIAGNOSTICS,&d));
    assert(!dolly_operation_plugin_decode(h,sizeof(h),DOLLY_OPERATION_OFS_FFS_VET,&d));
    put32(h+44,DOLLY_OPERATION_OFS_FFS_VET);
    assert(!dolly_operation_plugin_decode(h,sizeof(h),DOLLY_OPERATION_OFS_FFS_VET,&d));
    assert(!dolly_operation_plugin_decode(h,sizeof(h),DOLLY_OPERATION_SFS_VET,&d));
    put32(h+44,DOLLY_OPERATION_DIAGNOSTICS);
    put32(h+40,DOLLY_OPERATION_ABI-1);
    const DollyPluginVersion old=dolly_operation_plugin_version(h,sizeof(h),DOLLY_OPERATION_DIAGNOSTICS);
    assert(old.operation_abi==DOLLY_OPERATION_ABI-1 && old.operation_revision==1 && !old.filesystem_abi);
    for(unsigned n=0;n<56;n++)
        assert(!dolly_operation_plugin_version(h,n,DOLLY_OPERATION_DIAGNOSTICS).operation_abi);
    assert(!dolly_operation_plugin_decode(h,sizeof(h),DOLLY_OPERATION_DIAGNOSTICS,&d));
    put32(h+40,DOLLY_OPERATION_ABI+1);
    assert(!dolly_operation_plugin_decode(h,sizeof(h),DOLLY_OPERATION_DIAGNOSTICS,&d));
    put32(h+40,DOLLY_OPERATION_ABI);
    const unsigned invalid[]={0,22,25,32,UINT32_MAX};
    for(unsigned i=0;i<sizeof(invalid)/sizeof(*invalid);i++) {
        put32(h+52,invalid[i]);
        assert(!dolly_operation_plugin_decode(h,sizeof(h),DOLLY_OPERATION_DIAGNOSTICS,&d));
    }
    put32(h+44,DOLLY_OPERATION_HFS);
    put32(h+48,DOLLY_HFS_OPERATION_REVISION);
    put32(h+52,24u);
    assert(dolly_operation_plugin_decode(h,sizeof(h),DOLLY_OPERATION_HFS,&d));
    assert(dolly_operation_plugin_offset(&d)==24);
    assert(!dolly_plugin_decode(h,sizeof(h),&d));
    assert(!dolly_operation_plugin_decode(h,sizeof(h),DOLLY_OPERATION_DIAGNOSTICS,&d));
    put32(h+40,DOLLY_OPERATION_ABI+1u);
    assert(!dolly_operation_plugin_decode(h,sizeof(h),DOLLY_OPERATION_HFS,&d));
}

static void put_operation(unsigned char *p,uint32_t id,uint32_t offset) {
    memcpy(p,"DOLO",4);
    put32(p+4,DOLLY_OPERATION_MANIFEST_BYTES);
    put32(p+8,DOLLY_OPERATION_ABI);
    put32(p+12,id); put32(p+16,1); put32(p+20,offset);
}

static void test_combined_fs_manifests(void) {
    unsigned char h[176]={0};
    DollyPluginDescriptor fs,op;
    put32(h,1011u); put32(h+8,1u); put32(h+20,36u);
    put32(h+24,1001u); put32(h+28,36u);
    unsigned char *code=h+32;
    memcpy(code,"DOLP",4);
    put32(code+4,32u); put32(code+8,DOLLY_PLUGIN_ABI);
    put32(code+12,0x444f5300u); put32(code+16,8); put32(code+20,1);
    put32(code+24,0x444f5301u); put32(code+28,1u<<DOLLY_PLUGIN_COPY_SLOT);
    memcpy(code+32,"DOPT",4);
    put32(code+36,40u); put32(code+40,128u); put32(code+48,130u);
    assert(dolly_plugin_decode(h,sizeof(h),&fs));
    assert(!dolly_operation_plugin_decode(h,sizeof(h),DOLLY_OPERATION_OFS_FFS_VET,&op));
    put_operation(code+72,DOLLY_OPERATION_OFS_FFS_VET,120);
    assert(!dolly_operation_plugin_decode(h,sizeof(h),DOLLY_OPERATION_OFS_FFS_VET,&op));
    put_operation(code+96,DOLLY_OPERATION_UNDELETE,122);
    assert(dolly_plugin_decode(h,sizeof(h),&fs));
    assert(dolly_plugin_capabilities(&fs,0x444f5301u)==1u<<DOLLY_PLUGIN_COPY_SLOT);
    assert(dolly_operation_plugin_decode(h,sizeof(h),DOLLY_OPERATION_OFS_FFS_VET,&op));
    assert(dolly_operation_plugin_offset(&op)==120 && op.ffs_audit_offset==120);
    assert(dolly_operation_plugin_decode(h,sizeof(h),DOLLY_OPERATION_UNDELETE,&op));
    assert(dolly_operation_plugin_offset(&op)==122 && op.ffs_audit_offset==120);
    assert(dolly_plugin_check_loaded(&op,code,144));
    put32(code+8,DOLLY_PLUGIN_ABI-1);
    put32(code+104,DOLLY_OPERATION_ABI-1);
    const DollyPluginVersion old=dolly_operation_plugin_version(h,sizeof(h),DOLLY_OPERATION_UNDELETE);
    assert(old.filesystem_abi==DOLLY_PLUGIN_ABI-1 && old.filesystem_revision==8);
    assert(old.operation_abi==DOLLY_OPERATION_ABI-1 && old.operation_revision==1);
    assert(!dolly_operation_plugin_decode(h,sizeof(h),DOLLY_OPERATION_UNDELETE,&op));
    put32(code+8,DOLLY_PLUGIN_ABI);
    put32(code+104,DOLLY_OPERATION_ABI);
    assert(dolly_operation_plugin_decode(h,sizeof(h),DOLLY_OPERATION_UNDELETE,&op));

    code[115]^=1;
    assert(!dolly_plugin_check_loaded(&op,code,144));
    code[115]^=1;
    assert(!dolly_operation_plugin_decode(h,151,DOLLY_OPERATION_OFS_FFS_VET,&op));
    put32(code+92,118);
    assert(!dolly_operation_plugin_decode(h,sizeof(h),DOLLY_OPERATION_UNDELETE,&op));
    put32(code+92,120);
    put32(code+116,120);
    assert(!dolly_operation_plugin_decode(h,sizeof(h),DOLLY_OPERATION_UNDELETE,&op));
    put32(code+116,122);
    put32(code+48,78);
    assert(!dolly_operation_plugin_decode(h,sizeof(h),DOLLY_OPERATION_OFS_FFS_VET,&op));
    put32(code+48,130);

    const uint32_t ids[]={DOLLY_OPERATION_SFS_VET,DOLLY_OPERATION_PFS_VET};
    const uint32_t types[]={0x53465300u,0x50465300u};
    for(unsigned i=0;i<2;i++) {
        put32(code+12,types[i]); put32(code+24,types[i]);
        put_operation(code+72,ids[i],120);
        assert(dolly_operation_plugin_decode(h,sizeof(h),ids[i],&op));
        assert(dolly_operation_plugin_offset(&op)==120 && !op.ffs_audit_offset);
        assert(!dolly_operation_plugin_decode(h,sizeof(h),ids[1-i],&op));
        put32(code+12,types[1-i]);
        assert(!dolly_operation_plugin_decode(h,sizeof(h),ids[i],&op));
    }
}

int main(void) {
    test_operation_manifest();
    test_combined_fs_manifests();
    test_smart_copy_selection();
    test_apple_physical_copy_route();
    test_selected_filesystem_capabilities();
    test_plugin_revision();
    assert(dolly_unit_relation(0,1024,512,512)==DOLLY_UNIT_RANGE_OVERLAP);
    assert(dolly_unit_relation(512,512,0,1024)==DOLLY_UNIT_RANGE_OVERLAP);
    assert(dolly_unit_relation(0,512,512,512)==DOLLY_UNIT_RANGE_DISJOINT);
    assert(dolly_unit_relation(0,0,512,512)==DOLLY_UNIT_RANGE_UNKNOWN);
    assert(dolly_unit_relation(UINT64_MAX,512,0,512)==DOLLY_UNIT_RANGE_UNKNOWN);

    DollyEndpoint src={0},dst={0};
    assert(!dolly_demo_can_start(DOLLY_DEMO_SCAN,&src,&dst));
    assert(dolly_endpoint_set_unit(&src,16,26));
    assert(src.device==16 && src.unit==26);
    assert(!dolly_endpoint_set_unit(&src,256,0));
    assert(!dolly_endpoint_set_unit(&src,0,256));
    assert(dolly_endpoint_set_unit(&src,0,0));
    assert(dolly_demo_can_start(DOLLY_DEMO_SCAN,&src,&dst));
    assert(!dolly_demo_can_start(DOLLY_DEMO_COPY,&src,&dst));
    assert(dolly_endpoint_set_unit(&dst,1,0));
    assert(dolly_demo_can_start(DOLLY_DEMO_COPY,&src,&dst));
    assert(!dolly_demo_can_start(DOLLY_DEMO_RESTORE,&src,&dst));
    assert(dolly_endpoint_set_unit(&dst,0,0));
    assert(!dolly_demo_can_start(DOLLY_DEMO_COPY,&src,&dst));
    assert(dolly_endpoint_set_partition(&src,0,0,9));
    assert(src.kind==DOLLY_ENDPOINT_PARTITION);
    assert(dolly_endpoint_set_partition(&src,0,0,0));
    assert(dolly_endpoint_set_partition(&dst,0,0,1));
    assert(dolly_endpoint_set_partition(&dst,0,0,15));
    assert(!dolly_endpoint_set_partition(&dst,0,0,16));
    assert(dolly_endpoint_set_partition(&dst,0,0,1));
    assert(dolly_demo_can_start(DOLLY_DEMO_COPY,&src,&dst));
    assert(dolly_endpoint_set_file(&src,"RAM:test.img"));
    assert(dolly_endpoint_set_file(&dst,"RAM:test.img"));
    assert(!dolly_demo_can_start(DOLLY_DEMO_COPY,&src,&dst));
    assert(dolly_endpoint_set_file(&dst,"RAM:other.img"));
    assert(dolly_demo_can_start(DOLLY_DEMO_COPY,&src,&dst));
    assert(!dolly_demo_can_start(DOLLY_DEMO_RESTORE,&src,&dst));
    assert(dolly_endpoint_mode(&src)==DOLLY_MODE_FILE);
    assert(dolly_demo_needs_target(DOLLY_DEMO_CREATE_IMAGE));
    assert(!dolly_demo_can_start(DOLLY_DEMO_CREATE_IMAGE,&src,&dst));
    assert(dolly_endpoint_set_unit(&dst,1,0));
    assert(dolly_demo_can_start(DOLLY_DEMO_RESTORE,&src,&dst));
    assert(!dolly_demo_can_start(DOLLY_DEMO_CREATE_IMAGE,&src,&dst));
    assert(dolly_endpoint_set_file(&dst,"RAM:created.img"));
    assert(dst.image_format==DOLLY_IMAGE_RAW);
    dst.image_format=DOLLY_IMAGE_IFF_DOLY;
    assert(dst.kind==DOLLY_ENDPOINT_FILE);
    assert(dst.image_format==DOLLY_IMAGE_IFF_DOLY);
    assert(!dolly_demo_can_start(DOLLY_DEMO_CREATE_IMAGE,&src,&dst));
    assert(dolly_endpoint_set_logical(&src,0));
    assert(dolly_endpoint_mode(&src)==DOLLY_MODE_LOGICAL);
    assert(dolly_demo_can_start(DOLLY_DEMO_CREATE_IMAGE,&src,&dst));
    assert(dolly_endpoint_set_logical(&dst,0));
    assert(!dolly_demo_can_start(DOLLY_DEMO_COPY,&src,&dst));
    assert(dolly_endpoint_set_logical(&dst,1));
    assert(dolly_demo_can_start(DOLLY_DEMO_COPY,&src,&dst));
    assert(dolly_endpoint_set_logical(&src,23));
    assert(!dolly_endpoint_set_logical(&src,24));
    assert(dolly_endpoint_set_logical(&src,0));
    assert(dolly_endpoint_set_logical(&dst,1));
    strcpy(src.path,"DH0:");
    strcpy(dst.path,"DH0:");
    assert(!dolly_demo_can_start(DOLLY_DEMO_COPY,&src,&dst));
    strcpy(dst.path,"DH1:");
    assert(dolly_demo_can_start(DOLLY_DEMO_COPY,&src,&dst));
    assert(!dolly_endpoint_set_file(&dst,""));
    assert(dolly_endpoint_set_unit(&dst,2,0));
    assert(dolly_endpoint_set_unit(&src,0,0));
    assert(dolly_endpoint_set_unit(&dst,1,0));
    strcpy(src.path,"scsi.device / Unit 0");
    strcpy(dst.path,"scsi.device / Unit 0");
    assert(!dolly_demo_can_start(DOLLY_DEMO_COPY,&src,&dst));
    strcpy(dst.path,"uaehf.device / Unit 0");
    assert(dolly_demo_can_start(DOLLY_DEMO_COPY,&src,&dst));
    assert(dolly_endpoint_set_partition(&dst,1,0,2));
    strcpy(dst.path,"scsi.device / Unit 0 / DH0");
    assert(!dolly_demo_can_start(DOLLY_DEMO_COPY,&src,&dst));
    strcpy(dst.path,"scsi.device / Unit 1 / DH0");
    assert(!dolly_demo_can_start(DOLLY_DEMO_COPY,&src,&dst));
    strcpy(dst.path,"scsi.device / Unit 10 / DH0");
    assert(!dolly_demo_can_start(DOLLY_DEMO_COPY,&src,&dst));
    assert(dolly_endpoint_set_unit(&dst,1,0));
    strcpy(dst.path,"scsi.device / Unit 10");
    assert(dolly_demo_can_start(DOLLY_DEMO_COPY,&src,&dst));
    assert(dolly_demo_needs_target(DOLLY_DEMO_COPY));
    assert(!dolly_demo_needs_target(DOLLY_DEMO_SCAN));
    /* Operation drives the available Source/Destination picker pages.
     * Cycle indices change, but stable DollyEndpointMode IDs do not.
     */
    {
        unsigned m;
        m=dolly_allowed_modes(DOLLY_DEMO_RESTORE,0,
                              DOLLY_ENDPOINT_NONE,0);
        assert(m==DOLLY_MODE_BIT(DOLLY_MODE_FILE));
        m=dolly_allowed_modes(DOLLY_DEMO_RESTORE,1,
                              DOLLY_ENDPOINT_FILE,0);
        assert(dolly_mode_allowed(m,DOLLY_MODE_PHYSICAL));
        assert(dolly_mode_allowed(m,DOLLY_MODE_PARTITION));
        assert(!dolly_mode_allowed(m,DOLLY_MODE_FILE));
        m=dolly_allowed_modes(DOLLY_DEMO_COPY,1,
                              DOLLY_ENDPOINT_UNIT,0);
        assert(m==DOLLY_MODE_BIT(DOLLY_MODE_PHYSICAL));
        m=dolly_allowed_modes(DOLLY_DEMO_COPY,1,
                              DOLLY_ENDPOINT_UNIT,1);
        assert(dolly_mode_allowed(m,DOLLY_MODE_PARTITION));
        m=dolly_allowed_modes(DOLLY_DEMO_COPY,1,
                              DOLLY_ENDPOINT_FILE,0);
        assert(m==DOLLY_MODE_BIT(DOLLY_MODE_FILE));
        m=dolly_allowed_modes(DOLLY_DEMO_COPY,1,
                              DOLLY_ENDPOINT_NONE,0);
        assert(m==0);
        m=dolly_allowed_modes(DOLLY_DEMO_CREATE_IMAGE,1,
                              DOLLY_ENDPOINT_LOGICAL,0);
        assert(m==DOLLY_MODE_BIT(DOLLY_MODE_FILE));
        m=dolly_allowed_modes(DOLLY_DEMO_DISK_VET,0,
                              DOLLY_ENDPOINT_NONE,0);
        assert(m==(DOLLY_MODE_BIT(DOLLY_MODE_FILE)|DOLLY_MODE_BIT(DOLLY_MODE_PHYSICAL)|
                   DOLLY_MODE_BIT(DOLLY_MODE_LOGICAL)|DOLLY_MODE_BIT(DOLLY_MODE_PARTITION)));
        assert(dolly_allowed_modes(DOLLY_DEMO_DISK_VET,1,
                                   DOLLY_ENDPOINT_PARTITION,0)==0);
        assert(!dolly_demo_needs_target(DOLLY_DEMO_DISK_VET));
        assert(dolly_allowed_modes(DOLLY_DEMO_RDB_RECOVERY,0,DOLLY_ENDPOINT_NONE,0)==
               (DOLLY_MODE_BIT(DOLLY_MODE_FILE)|DOLLY_MODE_BIT(DOLLY_MODE_PHYSICAL)));
        assert(dolly_allowed_modes(DOLLY_DEMO_RDB_RECOVERY,1,DOLLY_ENDPOINT_FILE,1)==0);
        assert(!dolly_demo_needs_target(DOLLY_DEMO_RDB_RECOVERY));
        assert(!dolly_mode_allowed(0,(DollyEndpointMode)4));
    }
    assert(dolly_endpoint_set_partition(&src,0,0,0));
    assert(!dolly_demo_can_start(DOLLY_DEMO_DISK_VET,&src,&dst));
    assert(!dolly_demo_can_start(DOLLY_DEMO_RDB_RECOVERY,&src,&dst));
    dolly_endpoint_clear(&src);
    src.kind=DOLLY_ENDPOINT_UNIT;
    assert(!dolly_demo_can_start(DOLLY_DEMO_RDB_RECOVERY,&src,NULL));
    strcpy(src.path,"scsi.device / Unit 1");
    assert(dolly_demo_can_start(DOLLY_DEMO_RDB_RECOVERY,&src,NULL));
    assert(dolly_demo_can_start(DOLLY_DEMO_DISK_VET,&src,NULL));
    assert(dolly_endpoint_set_partition(&src,0,0,0));
    strcpy(src.path,"scsi.device / Unit 1 / DH1");
    assert(dolly_demo_can_start(DOLLY_DEMO_DISK_VET,&src,NULL));
    assert(!dolly_demo_can_start(DOLLY_DEMO_RDB_RECOVERY,&src,NULL));
    assert(dolly_endpoint_set_logical(&src,0));
    strcpy(src.path,"DH1:");
    assert(dolly_demo_can_start(DOLLY_DEMO_DISK_VET,&src,NULL));
    assert(!dolly_demo_can_start(DOLLY_DEMO_RDB_RECOVERY,&src,NULL));
    assert(dolly_endpoint_set_file(&src,"RAM:from.hdf"));
    assert(dolly_endpoint_set_file(&dst,"RAM:to.hdf"));
    assert(dolly_demo_can_start(DOLLY_DEMO_COPY,&src,&dst));
    assert(dolly_demo_can_start(DOLLY_DEMO_DISK_VET,&src,&dst));
    assert(dolly_demo_can_start(DOLLY_DEMO_RDB_RECOVERY,&src,NULL));
    src.image_format=DOLLY_IMAGE_IFF_DOLY;
    assert(!dolly_demo_can_start(DOLLY_DEMO_RDB_RECOVERY,&src,NULL));
    assert(!dolly_demo_can_start(DOLLY_DEMO_CREATE_IMAGE,&src,&dst));
    assert(!dolly_demo_can_start(DOLLY_DEMO_RESTORE,&src,&dst));
    puts("endpoint selection: PASS");
    return 0;
}
