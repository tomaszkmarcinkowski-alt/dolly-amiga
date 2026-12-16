#include "dolly_unformat_snapshot.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

static int stop_second_batch(void *ctx,DollyVetStage stage,uint64_t at) {
    (void)ctx;
    assert(stage==DOLLY_VET_HISTORY);
    return at<4096u;
}

int main(int argc,char **argv) {
    DollyBlockSource *baseline=NULL,*mutated=NULL;
    unsigned char *a=NULL,*b=NULL;
    size_t an=0,bn=0;
    const DollyVetHooks stop={NULL,stop_second_batch,NULL};
    assert(argc==3);
    assert(dolly_block_open_file(argv[1],&baseline)==DOLLY_BLOCK_OK);
    assert(dolly_block_open_file(argv[2],&mutated)==DOLLY_BLOCK_OK);
    assert(dolly_unformat_snapshot_make(baseline,1,&a,&an));
    assert(dolly_unformat_snapshot_make(mutated,1,&b,&bn));
    /* Mutated free/slack bytes are outside all snapshot evidence. */
    assert(an==bn && !memcmp(a,b,an));
    assert(dolly_unformat_snapshot_exact_copy(baseline,baseline,NULL));
    assert(!dolly_unformat_snapshot_exact_copy(baseline,mutated,NULL));
    assert(!dolly_unformat_snapshot_exact_copy(baseline,baseline,&stop));
    dolly_block_close(mutated);dolly_block_close(baseline);
    free(b);free(a);
    return 0;
}
