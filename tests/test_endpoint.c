#include "dolly_endpoint.h"
#include "dolly_plugin_catalog.h"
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

int main(void) {
    test_smart_copy_selection();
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
