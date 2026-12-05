#ifndef DOLLY_VERSION_H
#define DOLLY_VERSION_H
#define DOLLY_VERSION_NUMBER "5.0"
#define DOLLY_RELEASE_DATE "05.12.2026"
#define DOLLY_WINDOW_TITLE "Dolly Alpha 5"

/* Standard AmigaDOS $VER: identification string, separate from CRC32. */
extern const char dolly_version_tag[];
const char *dolly_version_text(void);
#endif
