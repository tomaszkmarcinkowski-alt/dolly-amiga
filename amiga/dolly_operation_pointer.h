#ifndef DOLLY_OPERATION_POINTER_H
#define DOLLY_OPERATION_POINTER_H

#include "dolly_amiga_image.h"
#include "dolly_amiga_transfer.h"
#include "dolly_dlrp.h"

struct Window;
enum { DOLLY_RESUME_IMAGE=1,DOLLY_RESUME_TRANSFER };
int dolly_operation_pointer_pick(struct Window *parent,DollyDlrpImageResume *image,
                                  DollyDlrpTransferResume *transfer);
/* Return true if a failed operation's summary was shown with an eligible
 * restore-file choice. A successful image save retains its staging drawer;
 * the caller still closes/cancels the operation after the review. */
int dolly_operation_pointer_offer(struct Window *parent,const DollyEndpoint *source,
                         const DollyEndpoint *destination,DollyAmigaImage *image,
                         const char *summary,const char *detail);
int dolly_operation_pointer_offer_transfer(struct Window *parent,const DollyEndpoint *source,
                         const DollyEndpoint *destination,const DollyAmigaTransfer *transfer,
                         const char *summary,const char *detail);
#endif
