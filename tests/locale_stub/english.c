/* Host tests for native callers run with built-in English only. */
#include "dolly_amiga_locale.h"

const char *dolly_amiga_text(DollyMessage message)
{
    switch(message) {
#define DOLLY_MESSAGE(id, key, english) case DOLLY_MSG_##key: return (english);
#include "../../locale/messages.def"
#undef DOLLY_MESSAGE
    default: return "";
    }
}

const char *dolly_amiga_format(DollyMessage message,const char *fallback)
{
    (void)message;
    return fallback;
}
