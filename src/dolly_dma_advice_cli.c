#include "dolly_dos_args.h"
/* Standalone, read-only DMA problem help for host and classic AmigaOS. */
#include "dolly_dma_advice.h"
#include <stdio.h>
#include <string.h>
static int decode(const char *s,DollyDmaStatus *status){
    unsigned i;
    for(i=0;i<=DOLLY_DMA_NO_COMPATIBLE_MEMORY;i++){
        DollyDmaAdvice a=dolly_dma_get_advice((DollyDmaStatus)i,DOLLY_DMA_ADVICE_EN);
        if(dolly_dos_equal(s,a.code)){*status=(DollyDmaStatus)i;return 1;}
    }
    return 0;
}
int main(int argc,char **argv){
    DollyDmaStatus status;
    DollyDmaAdvice a;
    DollyDmaAdviceLanguage lang=DOLLY_DMA_ADVICE_EN;
    unsigned i;
    static const DollyDosArg spec[]={{"CODE",DOLLY_ARG_REQUIRED},{"LANGUAGE",0}};
    const char *args[2];
    if(dolly_dos_is_help(argc-1,argv+1)){puts("CODE/A,LANGUAGE");return 0;}
    const char *problem=dolly_dos_parse(argc-1,argv+1,spec,2,args);
    if(problem || !decode(args[0],&status) ||
       (args[1] && !dolly_dos_equal(args[1],"PL") && !dolly_dos_equal(args[1],"EN"))){
        printf("%s Template: CODE/A,LANGUAGE\n",problem?problem:"Invalid code or language.");
        puts("Codes: DMA_PROFILE_UNKNOWN DMA_ADDRESS_MASK DMA_ALIGNMENT");
        puts("       DMA_ADDRESS_OVERFLOW DMA_MEMORY_UNAVAILABLE DMA_OK");
        return 20;
    }
    if(args[1] && dolly_dos_equal(args[1],"PL"))lang=DOLLY_DMA_ADVICE_PL_ASCII;
    a=dolly_dma_get_advice(status,lang);
    printf("[%s] %s\n%s\n",a.code,a.title,a.reason);
    if(a.operation_blocked)
        puts(lang==DOLLY_DMA_ADVICE_PL_ASCII?
             "Operacja zatrzymana. Brak automatycznych zmian ustawien.":
             "Operation stopped. No settings were changed automatically.");
    for(i=0;i<a.action_count;i++)printf("%u. %s\n",i+1,a.action[i]);
    return status==DOLLY_DMA_OK?0:10; /* exit code reflects blocking problem */
}
