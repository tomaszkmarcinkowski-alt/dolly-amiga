#ifndef DOLLY_AMIGA_LOCALE_H
#define DOLLY_AMIGA_LOCALE_H

typedef enum DollyMessage {
#define DOLLY_MESSAGE(id, key, english) DOLLY_MSG_##key = (id),
#include "../locale/messages.def"
#undef DOLLY_MESSAGE
    DOLLY_MSG_COUNT
} DollyMessage;

void dolly_amiga_locale_open(void);
void dolly_amiga_locale_close(void);
int dolly_amiga_locale_use_english(void);
const char *dolly_amiga_text(DollyMessage message);

#define DOLLY_TEXT(key) dolly_amiga_text(DOLLY_MSG_##key)

#endif
