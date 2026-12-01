#ifndef DOLLY_PFS3_RESIZE_H
#define DOLLY_PFS3_RESIZE_H
#include "dolly_allocation_probe.h"

typedef struct DollyPfs3ResizeInput {
    DollyBlockSource *source;
    uint64_t start,length,target_length;
    DollyPfs3RdbGeometry from,to;
} DollyPfs3ResizeInput;

typedef struct DollyPfs3ResizePlan {
    DollyPfs3ResizeReport report;
    int write_ready,cleanup;
} DollyPfs3ResizePlan;

typedef int (*DollyPfs3ResizeFinding)(void *context,const char *title,const char *details);

/* Geometry records with zero heads are unavailable. Keep the source
 * isolated through analysis and until any staged view has been closed. */
const char *dolly_pfs3_inspect_resize(const DollyPfs3ResizeInput *input,
    DollyPfs3ResizeReport *report,void (*progress)(unsigned));
const char *dolly_pfs3_plan_resize(const DollyPfs3ResizeInput *input,
    DollyPfs3ResizePlan *plan,void (*progress)(unsigned));
const char *dolly_pfs3_restage_resize(const DollyPfs3ResizeInput *input,
    const DollyPfs3ResizePlan *plan,DollyBlockSource **view);
int dolly_pfs3_verify_staged_resize(DollyBlockSource *target,uint64_t start,uint64_t length,
    const DollyPfs3ResizePlan *plan);
int dolly_pfs3_review_resize_limits(const DollyPfs3ResizeReport *plan,const char *problem,
    DollyPfs3ResizeFinding emit,void *context);
int dolly_pfs3_review_geometry_update(const DollyPfs3ResizePlan *plan,
    const DollyPfs3RdbGeometry *target,DollyPfs3ResizeFinding emit,void *context);
#endif
