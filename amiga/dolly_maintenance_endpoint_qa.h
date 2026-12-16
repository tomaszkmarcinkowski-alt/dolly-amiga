#ifndef DOLLY_MAINTENANCE_ENDPOINT_QA_H
#define DOLLY_MAINTENANCE_ENDPOINT_QA_H
#include <stddef.h>
#include <stdint.h>
/* Private standalone fixture protocol, not an installed device. */
int dolly_qa_endpoint_begin(const unsigned char *, uint64_t, uint64_t, uint64_t, uint64_t);
int dolly_qa_endpoint_read(uint64_t, void *, size_t);
int dolly_qa_endpoint_write(uint64_t, const void *, size_t);
int dolly_qa_endpoint_flush(void);
int dolly_qa_endpoint_compete(void);
int dolly_qa_endpoint_end(void);
#ifdef DOLLY_QA_EXEC_TRANSACTION
int dolly_qa_endpoint_live(void);
#ifdef DOLLY_QA_EXEC_FENCE
int dolly_qa_endpoint_arm(void);
int dolly_qa_endpoint_terminal_boot(const void *,size_t);
#endif
#ifdef DOLLY_QA_EXEC_MOUNTED
void dolly_qa_endpoint_disposition(int);
void dolly_qa_endpoint_park(int);
#endif
#endif
#endif
