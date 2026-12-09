#ifndef DOLLY_UNFORMAT_DEVICE_TXN_H
#define DOLLY_UNFORMAT_DEVICE_TXN_H

#include "dolly_maintenance_admission.h"
#include "dolly_unformat_selective_txn.h"

/* Driver-side worker glue for a cooperating, locally qualified backend.
 * Only call from the serialized controller that owns all access paths.
 * No callback may re-enter this worker or change the supplied request.
 * None of these calls discover, qualify or open an Amiga device. */
typedef struct {
    DollyMaintenanceLease *lease;
    DollyMaintenanceTarget target;
    uint64_t owner;
} DollyUnformatDeviceTxn;

/* Zero-initialize txn before use. The cookie is minted by the controller,
 * never supplied by a caller or an IFF. Ordinary I/O must use the same gate. */
int dolly_unformat_device_claim(DollyUnformatDeviceTxn *,DollyMaintenanceLease *,
    uint64_t,DollyMaintenanceQualification,const DollyMaintenanceTarget *,const DollyMaintenanceOffer *);

/* Execute DOS/1 Unformat without lifting the controller fence. The
 * independent store callback authenticates or persists the approved
 * packet; it does not arm/clear the controller itself. The caller must
 * retain the trusted reference and IFF, and park/release on all exits.
 * Only offer a Stop IFF to the user after a successful detach/park. */
DollyVetSectorResult dolly_unformat_device_execute(DollyUnformatDeviceTxn *,
    DollyBlockSource *,const DollyVetLayout *,const void *,size_t,
    DollyUnformatSelectiveMode,DollyUnformatSelectiveDurable,void *,const DollyVetHooks *,int *);

/* Full terminal audit followed by a durable boot readback and fence clear.
 * expected is RESUME or UNDO. No write other than the external fence clear.
 * REFUSED leaves the session available to park; UNCERTAIN must stay offline. */
DollyVetSectorResult dolly_unformat_device_seal(DollyUnformatDeviceTxn *,
    DollyBlockSource *,const DollyVetLayout *,const void *,size_t,
    DollyUnformatSelectiveMode,DollyUnformatSelectiveDurable,void *,const DollyVetHooks *);

/* Retire the claim. If armed, keep the persistent fence through restart.
 * A failed cleanup of this session quarantines its current incarnation. */
int dolly_unformat_device_detach(DollyUnformatDeviceTxn *);

#endif
