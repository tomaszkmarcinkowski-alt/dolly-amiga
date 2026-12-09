#include "dolly_maintenance_admission.h"

#include <assert.h>

int main(void)
{
    const DollyMaintenanceTarget target = {
        {{0x12}, UINT64_C(0x200000000), UINT64_C(0x100000000), 4096, 512}, 7
    };
    const DollyMaintenanceOffer good = {
        target, DOLLY_MAINTENANCE_CONTRACT_V1, DOLLY_MAINTENANCE_REQUIRED
    };
    DollyMaintenanceOffer offer = good;
    DollyMaintenanceTarget wrong = target;
#define CHECK(qualification, expected, proposal, result) \
    assert(dolly_maintenance_check_offer(DOLLY_MAINTENANCE_##qualification, \
           (expected), (proposal)) == DOLLY_MAINTENANCE_ADMIT_##result)
    CHECK(QUALIFIED, &target, &good, OK);
    CHECK(QUALIFIED, &target, 0, UNSUPPORTED);
    CHECK(UNQUALIFIED, &target, &good, UNQUALIFIED);
    CHECK(FIXTURE, &target, &good, UNQUALIFIED);
    CHECK(QUALIFIED, 0, &good, TARGET);
    offer.abi = 0;
    CHECK(QUALIFIED, &target, &offer, ABI);
    offer.abi = DOLLY_MAINTENANCE_CONTRACT_V1 + 1;
    CHECK(QUALIFIED, &target, &offer, ABI);
    for (unsigned bit = 1; bit <= DOLLY_MAINTENANCE_REQUIRED; bit <<= 1) {
        offer = good;
        offer.capabilities &= ~bit;
        CHECK(QUALIFIED, &target, &offer, CAPABILITIES);
    }
    offer = good;
    offer.capabilities |= 1u << 12;
    CHECK(QUALIFIED, &target, &offer, OK);

#define WRONG(field, value) \
    offer = good; \
    offer.target.field = (value); \
    CHECK(QUALIFIED, &target, &offer, TARGET); \
    wrong = offer.target; \
    CHECK(QUALIFIED, &wrong, &good, TARGET)
    WRONG(epoch, 8);
    WRONG(epoch, 0);
    WRONG(extent.id[0], 0);
    WRONG(extent.id[31], 1);
    WRONG(extent.bytes, 0);
    WRONG(extent.bytes, target.extent.bytes - 512);
    WRONG(extent.sector, 0);
    WRONG(extent.sector, 1024);
    WRONG(extent.first, target.extent.first + 512);
    WRONG(extent.length, target.extent.length - 512);
    WRONG(extent.length, 0);
    /* Self-consistency alone does not make invalid geometry acceptable. */
    offer = good;
    offer.target.extent.length = UINT64_MAX - 511;
    wrong = offer.target;
    CHECK(QUALIFIED, &wrong, &offer, TARGET);
    offer.target.extent.length = 511;
    wrong = offer.target;
    CHECK(QUALIFIED, &wrong, &offer, TARGET);
    return 0;
}
