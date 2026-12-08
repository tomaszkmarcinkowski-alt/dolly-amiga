#ifndef DOLLY_AMIGA_OPERATION_PLUGIN_H
#define DOLLY_AMIGA_OPERATION_PLUGIN_H
#include "dolly_operation_plugin.h"
#include <dos/dos.h>

uint32_t dolly_amiga_vet_plugin_id(uint32_t dos_type);
const char *dolly_amiga_operation_filename(uint32_t id);
void dolly_amiga_operation_notifier(void (*notify)(const char *));
/* Explicit invocation blocked before loading; status checks never notify. */
void dolly_amiga_operation_warn(uint32_t id);
/* NULL on success; close all calls before unloading. */
const char *dolly_amiga_operation_status(uint32_t);
const char *dolly_amiga_operation_open(uint32_t, BPTR *, uint32_t *);
int dolly_amiga_operation_call(BPTR, uint32_t, uint32_t, const void *,const DollyUndeleteAuditServices *);
/* -1 outside Undelete, otherwise the result from its already loaded FFS module. */
int dolly_amiga_undelete_audit(void *);
const char *dolly_amiga_diagnostics_acquire(BPTR *,uint32_t *);
void dolly_amiga_diagnostics_release(BPTR *);
#endif
