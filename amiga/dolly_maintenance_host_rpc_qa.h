#ifndef DOLLY_MAINTENANCE_HOST_RPC_QA_H
#define DOLLY_MAINTENANCE_HOST_RPC_QA_H

/* Private fixture transport. Read from a separate authority; no guest
 * ledger can arm/clear the controller. No production trust implied. */
enum { DOLLY_QA_HOST_READ=0, DOLLY_QA_HOST_ARM=1, DOLLY_QA_HOST_CLEAR=2 };
/* Result: 0 uncertain, 1 empty, 2 active. */
int dolly_qa_host_fence_exchange(unsigned operation);

/* Private diagnostic stage, safe to copy after worker handshake. */
unsigned dolly_qa_host_fence_stage(void);

#endif
