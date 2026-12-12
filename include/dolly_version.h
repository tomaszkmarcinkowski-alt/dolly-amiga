#ifndef DOLLY_VERSION_H
#define DOLLY_VERSION_H
#define DOLLY_VERSION_NUMBER "11.0"
#define DOLLY_RELEASE_DATE "12.12.2026"
#define DOLLY_WINDOW_TITLE "Dolly Alpha 11"

/* Standard AmigaDOS $VER: identification string, separate from CRC32. */
extern const char dolly_version_tag[];
const char *dolly_version_text(void);
#endif
