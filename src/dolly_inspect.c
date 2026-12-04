#include "dolly_dos_args.h"
#include "dolly_probe.h"
#include <inttypes.h>
#include <stdio.h>
int main(int argc, char **argv) {
    DollyProbeResult result;
    DollyProbeError error;
    FILE *file;
    static const DollyDosArg spec[]={{"FROM",DOLLY_ARG_REQUIRED}};
    const char *args[1];
    if(dolly_dos_is_help(argc-1,argv+1)){puts("FROM/A");return 0;}
    const char *problem=dolly_dos_parse(argc-1,argv+1,spec,1,args);
    if(problem){fprintf(stderr,"%s Template: FROM/A\n",problem);return 20;}
    file = fopen(args[0], "rb");
    if (!file) { perror(args[0]); return 20; }
    error = dolly_probe_stream(file, &result);
    if (fclose(file) != 0) { perror("close"); return 20; }
    if (error != DOLLY_PROBE_OK) {
        fprintf(stderr, "Dolly: %s\n", dolly_probe_error_name(error));
        return 10;
    }
    printf("Dolly M0 Inspector (read-only)\n");
    printf("Kind: %s\n", dolly_kind_name(result.kind));
    printf("Bytes: %" PRIu64 "\n", result.file_size);
    if (result.looks_like_iff) printf("IFF FORM size: %" PRIu32 "\n", result.iff_form_size);
    printf("Note: %s\n", result.note);
    return result.kind == DOLLY_IMAGE_UNKNOWN ? 5 : 0;
}
