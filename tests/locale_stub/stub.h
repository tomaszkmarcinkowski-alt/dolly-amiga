#ifndef DOLLY_LOCALE_STUB_H
#define DOLLY_LOCALE_STUB_H
#include <stddef.h>
#include <stdint.h>
typedef uintptr_t ULONG;
typedef long LONG;
typedef void *APTR;
typedef unsigned char *STRPTR;
struct Library { unsigned version; };
struct LocaleBase { struct Library library; };
struct Catalog { unsigned language; };
struct Process { APTR pr_WindowPtr; };
struct TagItem { ULONG ti_Tag,ti_Data; };
enum { TAG_DONE, OC_BuiltInLanguage, OC_Version };
struct Process *FindTask(void *);
struct Library *OpenLibrary(const char *, unsigned);
void CloseLibrary(struct Library *);
struct Catalog *OpenCatalogA(void *, STRPTR, struct TagItem *);
void CloseCatalog(struct Catalog *);
STRPTR GetCatalogStr(struct Catalog *, LONG, STRPTR);
#endif
