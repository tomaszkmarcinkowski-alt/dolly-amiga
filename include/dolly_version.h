#ifndef DOLLY_VERSION_H
#define DOLLY_VERSION_H
#define DOLLY_VERSION_NUMBER "13.3"
#define DOLLY_RELEASE_DATE "29.12.2026"
#define DOLLY_WINDOW_TITLE "Dolly Alpha 13 - I/O Test"

/* Standard AmigaDOS $VER: identification string, separate from CRC32. */
extern const char dolly_version_tag[];
const char *dolly_version_text(void);
#endif
