/* Private WinUAE transport probe. Does not open any disk fixture or mutate
 * authority state. Run against a distinct mailbox with a fresh session. */
#include "dolly_maintenance_host_rpc_qa.h"
#include <stdio.h>
int main(void)
{
    const int state=dolly_qa_host_fence_exchange(DOLLY_QA_HOST_READ);
    printf("HOSTPROBE state=%d stage=%u\n",state,dolly_qa_host_fence_stage());
    return state?0:20;
}
