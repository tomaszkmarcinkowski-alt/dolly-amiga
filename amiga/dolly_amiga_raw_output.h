#ifndef DOLLY_AMIGA_RAW_OUTPUT_H
#define DOLLY_AMIGA_RAW_OUTPUT_H
#include "dolly_block_source.h"
#include "dolly_block_target.h"
#include <dos/dos.h>

typedef struct DollyRawOutput DollyRawOutput;
/* Open an exclusive staging drawer. The caller must close even after
 * an open error if the output pointer was initialized. */
const char *dolly_amiga_raw_output_open(DollyRawOutput **out,BPTR drawer,const char *name,
                                        uint64_t bytes,uint32_t batch);
/* For adaptive SFS bitmap copies: memory_shortage is set only when
 * allocating the verification buffer failed before staging was created. */
const char *dolly_amiga_raw_output_open_sfs_copy(DollyRawOutput **out,BPTR drawer,
    const char *name,uint64_t bytes,uint32_t batch,int *memory_shortage);
/* Opt-in for repaired PFS copies only. Never opens an existing file. */
const char *dolly_amiga_raw_output_open_pfs_copy(DollyRawOutput **out,BPTR drawer,
    const char *name,uint64_t bytes,uint32_t batch);
DollyBlockWriteStatus dolly_amiga_raw_output_write(void *out,uint64_t offset,
                                                   const void *data,size_t bytes,int verify);
/* Read already verified, staged bytes before publication. */
DollyBlockReadResult dolly_amiga_raw_output_read(void *out,uint64_t offset,
                                                void *buffer,size_t bytes);
/* Flush, close and reopen a complete (<2 GiB) private stage read-only. */
int dolly_amiga_raw_output_reopen_readonly(DollyRawOutput *);
const char *dolly_amiga_raw_output_close(DollyRawOutput **out,int publish);
/* Private <2 GiB stage only, never opens or changes an existing target. */
int dolly_amiga_raw_output_sector_lease(DollyRawOutput *);
int dolly_amiga_raw_output_sector_idle(void *);
int dolly_amiga_raw_output_sector_flush(void *);
int dolly_amiga_raw_output_sector_read(void *,uint64_t,void *,size_t);
int dolly_amiga_raw_output_sector_write(void *,uint64_t,const void *,size_t);
#endif
