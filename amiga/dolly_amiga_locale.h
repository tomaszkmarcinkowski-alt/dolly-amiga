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
void dolly_amiga_locale_use_catalog(void);
const char *dolly_amiga_text(DollyMessage message);
/* For legacy modules that return only text, match the entire immutable
 * English diagnostic. Return NULL if it is not that exact message. */
const char *dolly_amiga_text_if_english(DollyMessage message, const char *original);

/* Keep the literal argument so GCC/Clang still check the printf call.
 * The selected catalog is not trusted as a variadic format string. */
#if defined(__GNUC__) || defined(__clang__)
__attribute__((format_arg(2)))
#endif
const char *dolly_amiga_format(DollyMessage message, const char *english);

#define DOLLY_TEXT(key) dolly_amiga_text(DOLLY_MSG_##key)
#define DOLLY_FORMAT(key, english) dolly_amiga_format(DOLLY_MSG_##key, (english))

#endif
