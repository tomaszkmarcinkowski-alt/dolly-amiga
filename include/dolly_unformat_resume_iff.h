#ifndef DOLLY_UNFORMAT_RESUME_IFF_H
#define DOLLY_UNFORMAT_RESUME_IFF_H
#include <stddef.h>
#include <stdint.h>

enum { DOLLY_UNFORMAT_RESUME_IFF_SECTOR = 512,
       DOLLY_UNFORMAT_RESUME_IFF_MAX_PAYLOAD = 128 * 1024,
       DOLLY_UNFORMAT_RESUME_IFF_MAX_BYTES = DOLLY_UNFORMAT_RESUME_IFF_MAX_PAYLOAD +
                                           2 * DOLLY_UNFORMAT_RESUME_IFF_SECTOR + 128 };
typedef enum DollyUnformatResumeEngine {
    DOLLY_UNFORMAT_RESUME_DUF1 = 1,
    DOLLY_UNFORMAT_RESUME_DUR1 = 2
} DollyUnformatResumeEngine;

/* Views borrow their buffers. Decode validates structure and accidental
 * corruption only; the engine still authenticates approval and the actual
 * bound medium before any write. The original DosType is stored explicitly. */
typedef struct DollyUnformatResumeIff {
    uint64_t start, length;
    uint32_t original_dos_type;
    DollyUnformatResumeEngine engine;
    const unsigned char *original_sector, *final_sector, *payload;
    size_t payload_size;
} DollyUnformatResumeIff;

size_t dolly_unformat_resume_iff_size(const DollyUnformatResumeIff *);
/* Output memory may not overlap the input view or buffers. */
int dolly_unformat_resume_iff_encode(const DollyUnformatResumeIff *, void *, size_t);
int dolly_unformat_resume_iff_decode(const void *, size_t, DollyUnformatResumeIff *);

#endif
