#ifndef DOLLY_AMIGA_RETRY_SETTINGS_H
#define DOLLY_AMIGA_RETRY_SETTINGS_H
#include "dolly_read_retry.h"
unsigned dolly_amiga_retry_limit(void);
void dolly_amiga_set_retry_limit(unsigned retry_limit);
int dolly_amiga_continue_on_error(void);
void dolly_amiga_set_continue_on_error(int enabled);
#endif
