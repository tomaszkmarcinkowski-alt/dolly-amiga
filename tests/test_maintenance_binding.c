#include "dolly_maintenance_binding.h"

#include <assert.h>
#include <string.h>

int main(void)
{
    const DollyMaintenanceTarget target = {
        {{0x12, 0x34}, UINT64_C(0x200000000), UINT64_C(0x100000000), 4096, 512}, 7
    };
    const DollyMaintenanceOffer good = {
        target, DOLLY_MAINTENANCE_CONTRACT_V1, DOLLY_MAINTENANCE_REQUIRED
    };
    const uint64_t echo = UINT64_C(0x1020304050607080);
    const unsigned char golden[DOLLY_MAINTENANCE_BINDING_BYTES] = {
        'D','M','B','1',0,0,0,1,0,0,0,31,0,0,0,0,
        0x10,0x20,0x30,0x40,0x50,0x60,0x70,0x80,
        0,0,0,0,0,0,0,7, 0,0,0,2,0,0,0,0, 0,0,0,1,0,0,0,0,
        0,0,0,0,0,0,0x10,0, 0,0,2,0,0,0,0,0, 0x12,0x34
    };
    unsigned char frame[sizeof(golden) + 1] = {0}, changed[sizeof(golden)];
    DollyMaintenanceOffer decoded = {0};
    assert(dolly_maintenance_report_binding(frame,sizeof(golden),echo,&good));
    assert(!memcmp(frame,golden,sizeof(golden)));
    assert(dolly_maintenance_parse_binding(&decoded,frame,sizeof(golden),echo,&target));
    assert(dolly_maintenance_targets_match(&decoded.target,&target));
    assert(decoded.abi == good.abi && decoded.capabilities == good.capabilities);
    assert(dolly_maintenance_check_offer(DOLLY_MAINTENANCE_UNQUALIFIED,&target,&decoded)
           == DOLLY_MAINTENANCE_ADMIT_UNQUALIFIED);
    assert(dolly_maintenance_check_offer(DOLLY_MAINTENANCE_FIXTURE,&target,&decoded)
           == DOLLY_MAINTENANCE_ADMIT_UNQUALIFIED);

    /* Each single-byte perturbation outside ordinary known capability bits
     * is rejected, including a self-declared qualification in either reserve. */
    for (size_t i = 0; i < sizeof(golden); ++i) {
        if (i == 11) continue;
        memcpy(changed,golden,sizeof(changed));
        changed[i] ^= 1;
        decoded.abi = 99;
        assert(!dolly_maintenance_parse_binding(&decoded,changed,sizeof(changed),echo,&target));
        assert(decoded.abi == 99);
    }
    for (size_t n = 0; n < sizeof(golden); ++n)
        assert(!dolly_maintenance_parse_binding(&decoded,frame,n,echo,&target));
    assert(!dolly_maintenance_parse_binding(&decoded,frame,sizeof(frame),echo,&target));
    assert(!dolly_maintenance_parse_binding(&decoded,frame,sizeof(golden),0,&target));
    assert(!dolly_maintenance_parse_binding(&decoded,frame,sizeof(golden),echo+1,&target));
    assert(!dolly_maintenance_parse_binding(&decoded,frame,sizeof(golden),echo,NULL));

    DollyMaintenanceOffer proposed = good;
    proposed.capabilities = DOLLY_MAINTENANCE_MEDIA_ID;
    assert(dolly_maintenance_report_binding(frame,sizeof(golden),echo,&proposed));
    assert(dolly_maintenance_parse_binding(&decoded,frame,sizeof(golden),echo,&target));
    assert(dolly_maintenance_check_offer(DOLLY_MAINTENANCE_QUALIFIED,&target,&decoded)
           == DOLLY_MAINTENANCE_ADMIT_CAPABILITIES);
    frame[11] |= 0x80;
    assert(!dolly_maintenance_parse_binding(&decoded,frame,sizeof(golden),echo,&target));
    frame[11] = 0;
    assert(!dolly_maintenance_parse_binding(&decoded,frame,sizeof(golden),echo,&target));

    /* Do not accept requests when the live binding isn't established. */
    memset(frame,0,sizeof(frame));
    proposed = good;
    proposed.target.epoch = 0;
    assert(!dolly_maintenance_report_binding(frame,sizeof(golden),echo,&proposed));
    proposed = good;
    memset(proposed.target.extent.id,0,sizeof(proposed.target.extent.id));
    assert(!dolly_maintenance_report_binding(frame,sizeof(golden),echo,&proposed));
    proposed = good;
    proposed.target.extent.length = UINT64_MAX;
    assert(!dolly_maintenance_report_binding(frame,sizeof(golden),echo,&proposed));
    proposed = good;
    proposed.target.extent.first++;
    assert(!dolly_maintenance_report_binding(frame,sizeof(golden),echo,&proposed));
    proposed = good;
    proposed.capabilities |= 0x20;
    assert(!dolly_maintenance_report_binding(frame,sizeof(golden),echo,&proposed));
    assert(!dolly_maintenance_report_binding(frame,sizeof(golden),0,&good));
    assert(!dolly_maintenance_report_binding(frame,sizeof(frame),echo,&good));
    for (size_t i = 0; i < sizeof(frame); ++i) assert(!frame[i]);
    return 0;
}
