#include "dolly_endpoint.h"
#include <string.h>
void dolly_endpoint_clear(DollyEndpoint *e) {
    if(e)memset(e,0,sizeof(*e));
}
int dolly_endpoint_set_unit(DollyEndpoint *e,unsigned d,unsigned u) {
    if(!e || d>UINT8_MAX || u>UINT8_MAX)return 0;
    dolly_endpoint_clear(e);
    e->kind=DOLLY_ENDPOINT_UNIT;
    e->device=(uint8_t)d;
    e->unit=(uint8_t)u;
    return 1;
}
int dolly_endpoint_set_partition(DollyEndpoint *e,unsigned d,
                                 unsigned u,unsigned p) {
    if(p>15u || !dolly_endpoint_set_unit(e,d,u))return 0;
    e->kind=DOLLY_ENDPOINT_PARTITION;
    e->partition=(uint8_t)p;
    return 1;
}
int dolly_endpoint_set_logical(DollyEndpoint *e,unsigned logical) {
    if(!e || logical>23u)return 0;
    dolly_endpoint_clear(e);
    e->kind=DOLLY_ENDPOINT_LOGICAL;
    e->logical=(uint8_t)logical;
    return 1;
}
int dolly_endpoint_set_file(DollyEndpoint *e,const char *path) {
    size_t n;
    if(!e || !path)return 0;
    n=strlen(path);
    if(!n || n>=sizeof(e->path))return 0;
    dolly_endpoint_clear(e);
    e->kind=DOLLY_ENDPOINT_FILE;
    memcpy(e->path,path,n+1u);
    return 1;
}
DollyEndpointMode dolly_endpoint_mode(const DollyEndpoint *e) {
    if(!e)return DOLLY_MODE_PHYSICAL;
    switch(e->kind) {
    case DOLLY_ENDPOINT_LOGICAL:return DOLLY_MODE_LOGICAL;
    case DOLLY_ENDPOINT_PARTITION:return DOLLY_MODE_PARTITION;
    case DOLLY_ENDPOINT_FILE:return DOLLY_MODE_FILE;
    default:return DOLLY_MODE_PHYSICAL;
    }
}
int dolly_mode_allowed(unsigned mask,DollyEndpointMode mode) {
    if((unsigned)mode>3u)return 0;
    return (mask & DOLLY_MODE_BIT(mode))!=0u;
}
unsigned dolly_allowed_modes(DollyDemoOperation op,unsigned role,
                             DollyEndpointKind source_kind,
                             unsigned berserk) {
    const unsigned P=DOLLY_MODE_BIT(DOLLY_MODE_PHYSICAL);
    const unsigned L=DOLLY_MODE_BIT(DOLLY_MODE_LOGICAL);
    const unsigned R=DOLLY_MODE_BIT(DOLLY_MODE_PARTITION);
    const unsigned F=DOLLY_MODE_BIT(DOLLY_MODE_FILE);
    if((unsigned)op>DOLLY_DEMO_RDB_RECOVERY || role>1u)return 0;
    if(role==0u) {
        switch(op) {
        case DOLLY_DEMO_SCAN:return P|L|R;
        case DOLLY_DEMO_INVENTORY:return P|L|R|F;
        case DOLLY_DEMO_COPY:return P|L|R|F;
        case DOLLY_DEMO_RESTORE:return F;
        case DOLLY_DEMO_CREATE_IMAGE:return P|L|R;
        case DOLLY_DEMO_DISK_VET:return P|L|R|F;
        case DOLLY_DEMO_RDB_RECOVERY:return P|F;
        default:return 0;
        }
    }
    switch(op) {
    case DOLLY_DEMO_COPY:
        switch(source_kind) {
        case DOLLY_ENDPOINT_UNIT:return P|(berserk?R:0u);
        case DOLLY_ENDPOINT_PARTITION:return R|(berserk?P:0u);
        case DOLLY_ENDPOINT_LOGICAL:return L|(berserk?(P|R):0u);
        case DOLLY_ENDPOINT_FILE:return F;
        default:return 0; /* choose Source before Destination */
        }
    case DOLLY_DEMO_RESTORE:
        return source_kind==DOLLY_ENDPOINT_FILE ?
               (P|R|(berserk?L:0u)):0;
    case DOLLY_DEMO_CREATE_IMAGE:
        return source_kind!=DOLLY_ENDPOINT_NONE &&
               source_kind!=DOLLY_ENDPOINT_FILE?F:0;
    default:return 0;
    }
}
int dolly_demo_needs_target(DollyDemoOperation op) {
    return op==DOLLY_DEMO_COPY || op==DOLLY_DEMO_RESTORE ||
           op==DOLLY_DEMO_CREATE_IMAGE;
}
/* Physical and partition endpoint paths share a stable
 * "driver.device / Unit N" prefix; the optional third component
 * identifies a partition. Do not confuse unit 1 with unit 10.
 */
static int same_physical_unit(const DollyEndpoint *a,
                              const DollyEndpoint *b) {
    const char *ua,*ub,*enda,*endb;
    size_t len_a,len_b;
    if(a->path[0] && b->path[0]) {
        ua=strstr(a->path," / Unit ");
        ub=strstr(b->path," / Unit ");
        if(!ua || !ub)return 0;
        ua+=8;ub+=8;
        if(*ua<'0' || *ua>'9' || *ub<'0' || *ub>'9')
            return 0;
        enda=ua;
        while(*enda>='0' && *enda<='9')++enda;
        endb=ub;
        while(*endb>='0' && *endb<='9')++endb;
        if(*enda && strncmp(enda," / ",3)!=0)return 0;
        if(*endb && strncmp(endb," / ",3)!=0)return 0;
        len_a=(size_t)(enda-a->path);
        len_b=(size_t)(endb-b->path);
        return len_a==len_b && strncmp(a->path,b->path,len_a)==0;
    }
    return a->device==b->device && a->unit==b->unit;
}
int dolly_demo_can_start(DollyDemoOperation op,
                         const DollyEndpoint *source,
                         const DollyEndpoint *target) {
    DollyEndpointMode source_mode,target_mode;
    unsigned allowed;
    if((unsigned)op>DOLLY_DEMO_RDB_RECOVERY || !source ||
       source->kind==DOLLY_ENDPOINT_NONE)return 0;
    if(op==DOLLY_DEMO_RDB_RECOVERY && source->kind==DOLLY_ENDPOINT_UNIT)
        return source->path[0]!=0;
    if(op==DOLLY_DEMO_DISK_VET)
        return source->path[0] &&
               dolly_mode_allowed(dolly_allowed_modes(op,0,DOLLY_ENDPOINT_NONE,0),
                                  dolly_endpoint_mode(source)) &&
               (source->kind==DOLLY_ENDPOINT_UNIT || source->kind==DOLLY_ENDPOINT_PARTITION ||
                source->kind==DOLLY_ENDPOINT_LOGICAL || source->kind==DOLLY_ENDPOINT_FILE);
    if(op==DOLLY_DEMO_RDB_RECOVERY)
        return source->kind==DOLLY_ENDPOINT_FILE && source->path[0] &&
               (unsigned)source->image_format<=DOLLY_IMAGE_ADF;
    source_mode=dolly_endpoint_mode(source);
    allowed=dolly_allowed_modes(op,0u,DOLLY_ENDPOINT_NONE,0u);
    if(!dolly_mode_allowed(allowed,source_mode))return 0;
    if(!dolly_demo_needs_target(op))return 1;
    if(!target || target->kind==DOLLY_ENDPOINT_NONE)return 0;
    target_mode=dolly_endpoint_mode(target);
    allowed=dolly_allowed_modes(op,1u,source->kind,0u);
    if(!dolly_mode_allowed(allowed,target_mode) &&
       !(op==DOLLY_DEMO_COPY &&
         ((source->kind==DOLLY_ENDPOINT_UNIT && target->kind==DOLLY_ENDPOINT_PARTITION &&
           target->selected_rdb_dos_type==UINT32_C(0x48465300)) ||
          (source->kind==DOLLY_ENDPOINT_PARTITION && target->kind==DOLLY_ENDPOINT_UNIT &&
           source->selected_rdb_dos_type==UINT32_C(0x48465300)))))return 0;
    if(source->kind==DOLLY_ENDPOINT_FILE &&
       target->kind==DOLLY_ENDPOINT_FILE &&
       strcmp(source->path,target->path)==0)return 0;
    if(source->kind==DOLLY_ENDPOINT_LOGICAL &&
       target->kind==DOLLY_ENDPOINT_LOGICAL &&
       ((source->path[0] && target->path[0] &&
          strcmp(source->path,target->path)==0) ||
        ((!source->path[0] || !target->path[0]) &&
         source->logical==target->logical)))return 0;
    if((source->kind==DOLLY_ENDPOINT_UNIT ||
        source->kind==DOLLY_ENDPOINT_PARTITION) &&
       (target->kind==DOLLY_ENDPOINT_UNIT ||
        target->kind==DOLLY_ENDPOINT_PARTITION) &&
       same_physical_unit(source,target) &&
       (source->kind==DOLLY_ENDPOINT_UNIT ||
        target->kind==DOLLY_ENDPOINT_UNIT ||
        source->partition==target->partition))
        return 0;
    /* Logical-vs-physical aliasing remains unknown in this demo.
     * These checks NEVER authorize future hardware writes.
     */
    return 1;
}

unsigned dolly_smart_copy_modes(void) {
    return DOLLY_MODE_BIT(DOLLY_MODE_PARTITION)|DOLLY_MODE_BIT(DOLLY_MODE_LOGICAL);
}

int dolly_smart_copy_can_start(const DollyEndpoint *source,const DollyEndpoint *target) {
    unsigned modes=dolly_smart_copy_modes();
    if(!dolly_mode_allowed(modes,dolly_endpoint_mode(source)) ||
       !dolly_mode_allowed(modes,dolly_endpoint_mode(target)))return 0;
    return source->kind!=target->kind || dolly_demo_can_start(DOLLY_DEMO_COPY,source,target);
}

DollyUnitRelation dolly_unit_relation(uint64_t first,uint64_t first_length,
                                    uint64_t second,uint64_t second_length) {
    if(!first_length || !second_length ||
       first_length>UINT64_MAX-first || second_length>UINT64_MAX-second)
        return DOLLY_UNIT_RANGE_UNKNOWN;
    return first<second+second_length && second<first+first_length?
           DOLLY_UNIT_RANGE_OVERLAP:DOLLY_UNIT_RANGE_DISJOINT;
}
