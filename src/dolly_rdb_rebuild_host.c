#include "dolly_rdb_rebuild.h"

/* In-process builds use the same split and validation as the native host. */
const char *dolly_rdb_rebuild(DollyBlockSource *live,const unsigned char *snapshot,unsigned captured,
    const DollyRdbSurveyReport *report,const DollyRdbCandidate *rows,unsigned n,DollyRdbRebuild *out) {
    const char *why=dolly_rdb_rebuild_plan(live,snapshot,captured,report,rows,n,out);
    if(why)return why;
    if(dolly_rdb_rebuild_validate(out,live,snapshot,captured,report,rows,n))return NULL;
    dolly_rdb_rebuild_free(out);
    return "Independent reread rejected the reconstructed RDB.";
}
