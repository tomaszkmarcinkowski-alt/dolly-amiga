#include "dolly_amiga_retry_settings.h"
static unsigned retry_limit=DOLLY_RETRY_DEFAULT;
static int continue_on_error;
unsigned dolly_amiga_retry_limit(void) { return retry_limit; }
void dolly_amiga_set_retry_limit(unsigned value) {
    if(value<=DOLLY_RETRY_MAX)retry_limit=value;
}
int dolly_amiga_continue_on_error(void) { return continue_on_error; }
void dolly_amiga_set_continue_on_error(int enabled) { continue_on_error=enabled!=0; }
