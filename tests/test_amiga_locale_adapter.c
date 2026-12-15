#include "dolly_amiga_diagnostic_locale.h"
#include "dolly_amiga_hfs_locale.h"
#include "stub.h"
#include <assert.h>
#include <string.h>

enum { NO_LIB, NO_CATALOG, FOUND_CATALOG };
static unsigned scenario, libraries_closed, catalogs_closed, lookups;
static struct Process process;
static int window;
static struct LocaleBase locale = {{38}};
static struct Catalog catalog;

struct Process *FindTask(void *task)
{
    assert(!task);
    return &process;
}
struct Library *OpenLibrary(const char *name, unsigned version)
{
    assert(!strcmp(name,"locale.library") && version==38);
    assert(process.pr_WindowPtr==(APTR)-1);
    return scenario == NO_LIB ? NULL : &locale.library;
}
struct Catalog *OpenCatalogA(void *selected, STRPTR name, struct TagItem *tags)
{
    /* The library, not the application, chooses from the preference list. */
    assert(!selected && !strcmp((const char *)name,"Dolly.catalog"));
    assert(process.pr_WindowPtr==(APTR)-1);
    assert(tags[0].ti_Tag==OC_BuiltInLanguage);
    assert(!strcmp((const char *)tags[0].ti_Data,"english"));
    assert(tags[1].ti_Tag==OC_Version && tags[1].ti_Data==1);
    assert(tags[2].ti_Tag==TAG_DONE); /* No forced-language tag. */
    return scenario==FOUND_CATALOG ? &catalog : NULL;
}
STRPTR GetCatalogStr(struct Catalog *selected, LONG id, STRPTR fallback)
{
    assert(selected==&catalog && process.pr_WindowPtr==&window);
    ++lookups;
    if(id==DOLLY_MSG_DIAG_SHORT)return (STRPTR)"Niepelny odczyt";
    if(id==DOLLY_MSG_DIAG_DOLY_PART)return (STRPTR)"Unexpected %n.";
    if(id==DOLLY_MSG_HFS_DIAG_GRAPH_ORDER_INCOMPLETE)return (STRPTR)"Niepelna kontrola kolejnosci kluczy.";
    if(id==DOLLY_MSG_HFS_DIAG_EXT_INDEX_INVALID)return (STRPTR)"Nieprawidlowy indeks.";
    if(id==DOLLY_MSG_HFTXP_VOLUME_DRIFT)return (STRPTR)"Wolumen nie odpowiada dziennikowi.";
    if(id==DOLLY_MSG_SETTINGS)return (STRPTR)"Ustawienia";
    if(id==DOLLY_MSG_STOP)return (STRPTR)"";
    if(id==DOLLY_MSG_MAIN_SCAN_COMPLETE)return (STRPTR)"Skan: %lu.";
    if(id==DOLLY_MSG_MAIN_SCAN_STOPPED)return (STRPTR)"Unexpected %n.";
    if(id==DOLLY_MSG_MAIN_AVERAGE)return (STRPTR)"Invalid %s %s.";
    return fallback;
}
void CloseCatalog(struct Catalog *selected)
{
    assert(selected==&catalog && libraries_closed==1);
    ++catalogs_closed;
}
void CloseLibrary(struct Library *library)
{
    assert(library==&locale.library);
    ++libraries_closed;
}
int main(void)
{
    process.pr_WindowPtr=&window;
    for(scenario=NO_LIB;scenario<=FOUND_CATALOG;++scenario) {
        DollyHfsPluginResult hfs={.audit_status=DOLLY_HFS_AUDIT_INVALID_SPAN};
        dolly_amiga_locale_open();
        assert(process.pr_WindowPtr==&window);
        assert(!dolly_amiga_hfs_audit_refusal(DOLLY_HFS_OP_AUDIT_CATALOG_ORDER,&hfs));
        hfs.detail.catalog_graph_status=DOLLY_HFS_GRAPH_ORDER_INCOMPLETE;
        assert(!dolly_amiga_hfs_audit_refusal(DOLLY_HFS_OP_REPAIR_TREE_HEADER,&hfs));
        assert(!strcmp(dolly_amiga_hfs_audit_refusal(DOLLY_HFS_OP_AUDIT_CATALOG_ORDER,&hfs),
            scenario==FOUND_CATALOG?"Niepelna kontrola kolejnosci kluczy.":
                "HFS catalog key order not fully checked: name collation outside the verified subset."));
        hfs.audit_status=DOLLY_HFS_AUDIT_ISSUES;
        assert(!dolly_amiga_hfs_audit_refusal(DOLLY_HFS_OP_AUDIT_CATALOG_ORDER,&hfs));
        hfs.detail.catalog_graph_status=DOLLY_HFS_GRAPH_BAD_PARENT;
        assert(!strcmp(dolly_amiga_hfs_audit_refusal(DOLLY_HFS_OP_AUDIT_CATALOG_GRAPH,&hfs),
                       "HFS catalog parent is missing or is not a directory."));
        assert(!strcmp(dolly_amiga_hfs_audit_refusal(DOLLY_HFS_OP_AUDIT_EXTENT_INDEX,&hfs),
            scenario==FOUND_CATALOG?"Nieprawidlowy indeks.":"HFS Extents Overflow index or key order is invalid."));
        hfs.detail.catalog_graph_status=255u;
        assert(!dolly_amiga_hfs_audit_refusal(DOLLY_HFS_OP_AUDIT_CATALOG_GRAPH,&hfs));
        hfs.audit_status=DOLLY_HFS_AUDIT_INVALID_SPAN;
        assert(!dolly_amiga_hfs_audit_refusal(DOLLY_HFS_OP_AUDIT_EXTENT_INDEX,&hfs));
        const char *legacy="The rest of the selected HFS volume does not match the journal.";
        const char *expected=scenario==FOUND_CATALOG?"Wolumen nie odpowiada dziennikowi.":legacy;
        assert(!strcmp(dolly_amiga_hfs_thread_diagnostic(DOLLY_HFS_OP_THREAD_ADMIT,legacy),expected));
        assert(!strcmp(dolly_amiga_hfs_thread_diagnostic(DOLLY_HFS_OP_THREAD_REPLAY,legacy),expected));
        assert(!dolly_amiga_hfs_thread_diagnostic(DOLLY_HFS_OP_THREAD_DECODE,legacy));
        assert(!dolly_amiga_hfs_thread_diagnostic(DOLLY_HFS_OP_THREAD_ADMIT,
                    "The rest of the selected HFS volume does not match the journal. Keep the image."));
        if(scenario==FOUND_CATALOG) {
            assert(!strcmp(DOLLY_TEXT(SETTINGS),"Ustawienia"));
            assert(!strcmp(dolly_amiga_block_diagnostic(DOLLY_BLOCK_ESHORT),"Niepelny odczyt"));
            assert(!strcmp(dolly_amiga_block_diagnostic(DOLLY_BLOCK_EIO),"I/O error"));
            assert(!strcmp(DOLLY_FORMAT(DIAG_DOLY_PART,
                "IFF DOLY part %lu/%lu failed validation. No sectors were written."),
                "IFF DOLY part %lu/%lu failed validation. No sectors were written."));
            assert(lookups==DOLLY_MSG_COUNT-1);
            assert(!strcmp(DOLLY_TEXT(STOP),"Stop"));
            assert(!strcmp(DOLLY_TEXT(PAUSE),"Pause"));
            assert(!strcmp(DOLLY_FORMAT(MAIN_SCAN_COMPLETE,"Scan complete: %lu unreadable sectors."),"Skan: %lu."));
            assert(!strcmp(DOLLY_FORMAT(MAIN_SCAN_STOPPED,"Scan stopped: %lu unreadable sectors."),
                           "Scan stopped: %lu unreadable sectors."));
            assert(!strcmp(DOLLY_FORMAT(MAIN_AVERAGE,"\nAverage payload rate: %s."),
                           "\nAverage payload rate: %s."));
            assert(!strcmp(DOLLY_FORMAT(MAIN_SCAN_COMPLETE,"Wrong ID: %lu"),"Wrong ID: %lu"));
            assert(dolly_amiga_locale_use_english());
        } else {
            assert(lookups==0);
            assert(!dolly_amiga_locale_use_english());
        }
        assert(!strcmp(DOLLY_TEXT(SETTINGS),"Settings"));
        assert(!strcmp(dolly_amiga_block_diagnostic(DOLLY_BLOCK_ESHORT),"Short read"));
        assert(!strcmp(dolly_amiga_block_diagnostic((DollyBlockStatus)255),"Unknown error"));
        assert(!*dolly_amiga_text((DollyMessage)-1));
        dolly_amiga_locale_close();
        dolly_amiga_locale_close();
        assert(libraries_closed==scenario);
    }
    assert(catalogs_closed==1);
    assert(!strcmp(DOLLY_TEXT(SETTINGS),"Settings"));
    return 0;
}
