#include "dolly_amiga_locale.h"
#include <dos/dosextens.h>
#include <libraries/locale.h>
#include <proto/exec.h>
#include <proto/locale.h>
#include <utility/tagitem.h>
#include <string.h>

struct LocaleBase *LocaleBase;
static struct Catalog *dolly_catalog;
static const char *const english[DOLLY_MSG_COUNT] = {
#define DOLLY_MESSAGE(id, key, fallback) [DOLLY_MSG_##key] = (fallback),
#include "../locale/messages.def"
#undef DOLLY_MESSAGE
};
static const char *translated[DOLLY_MSG_COUNT];

void dolly_amiga_locale_open(void)
{
    if (LocaleBase) return;
    struct TagItem tags[] = {
        {OC_BuiltInLanguage, (ULONG)"english"},
        {OC_Version, 1},
        {TAG_DONE, 0}
    };
    struct Process *process = (struct Process *)FindTask(NULL);
    APTR old_window = process->pr_WindowPtr;
    /* An optional catalog must not stop launch with a DOS disk requester. */
    process->pr_WindowPtr = (APTR)-1;
    LocaleBase = (struct LocaleBase *)OpenLibrary("locale.library", 38);
    /* NULL selects the system preference list. Do not set OC_Language. */
    if (LocaleBase)
        dolly_catalog = OpenCatalogA(NULL, (STRPTR)"Dolly.catalog", tags);
    process->pr_WindowPtr = old_window;
    if (!LocaleBase) return;
    if (!dolly_catalog) {
        CloseLibrary((struct Library *)LocaleBase);
        LocaleBase = NULL;
        return;
    }
    dolly_amiga_locale_use_catalog();
}

void dolly_amiga_locale_use_catalog(void)
{
    if (!dolly_catalog) return;
    for (unsigned id = 1; id < DOLLY_MSG_COUNT; ++id) {
        if (english[id])
            translated[id] = (const char *)GetCatalogStr(dolly_catalog, (LONG)id, (STRPTR)english[id]);
    }
}

const char *dolly_amiga_text(DollyMessage message)
{
    const unsigned id = (unsigned)message;
    if (id >= DOLLY_MSG_COUNT || !english[id]) return "";
    const char *value = translated[id];
    return value && *value ? value : english[id];
}

const char *dolly_amiga_text_if_english(DollyMessage message, const char *original)
{
    const unsigned id = (unsigned)message;
    if(!original || id>=DOLLY_MSG_COUNT || !english[id] || strcmp(english[id],original))
        return NULL;
    return dolly_amiga_text(message);
}

/* Deliberately keep ordering, widths and the complete directive byte for
 * byte. This also covers '*' arguments and literal '%%'. Reject %n,
 * positional arguments and any unknown directive, even in a third-party
 * catalog that bypassed the Python validation. */
static const char *directive_end(const char *p)
{
    if (*++p == '%') return p + 1;
    while (*p && strchr("-+ #0", (unsigned char)*p)) ++p;
    if (*p == '*') ++p;
    else while (*p >= '0' && *p <= '9') ++p;
    if (*p == '.') {
        ++p;
        if (*p == '*') ++p;
        else while (*p >= '0' && *p <= '9') ++p;
    }
    if (*p == 'h' || *p == 'l') {
        const char length = *p++;
        if (*p == length) ++p;
    } else if (*p && strchr("jztL", (unsigned char)*p)) ++p;
    return *p && strchr("diouxXfFeEgGaAcsp", (unsigned char)*p) ? p + 1 : NULL;
}

static int same_directives(const char *original, const char *translated_format)
{
    for (;;) {
        const char *a = strchr(original, '%');
        const char *b = strchr(translated_format, '%');
        if (!a || !b) return a == b;
        const char *end_a = directive_end(a);
        const char *end_b = directive_end(b);
        if (!end_a || !end_b || end_a-a != end_b-b ||
            memcmp(a, b, (size_t)(end_a-a))) return 0;
        original = end_a;
        translated_format = end_b;
    }
}

const char *dolly_amiga_format(DollyMessage message, const char *fallback)
{
    const unsigned id = (unsigned)message;
    if (id >= DOLLY_MSG_COUNT || !english[id] || strcmp(english[id], fallback))
        return fallback;
    const char *candidate = translated[id];
    if (!candidate || !*candidate || candidate == english[id]) return fallback;
    return same_directives(fallback, candidate) ? candidate : fallback;
}

int dolly_amiga_locale_use_english(void)
{
    if (!dolly_catalog) return 0;
    for (unsigned id = 1; id < DOLLY_MSG_COUNT; ++id) translated[id] = NULL;
    return 1;
}

void dolly_amiga_locale_close(void)
{
    /* GadTools text and cycle arrays borrow catalog pointers. Close only
     * after all Dolly views and menus have released them. */
    if (!LocaleBase) return;
    if (dolly_catalog) {
        (void)dolly_amiga_locale_use_english();
        CloseCatalog(dolly_catalog);
        dolly_catalog = NULL;
    }
    CloseLibrary((struct Library *)LocaleBase);
    LocaleBase = NULL;
}
