#include "dolly_rdb_rebuild_words.h"
#include "dolly_rdb.h"
#include <stdlib.h>
#include <string.h>

/* This file contributes the read-only recipe, not writer/rollback symbols. */
static void seal(unsigned char *p,unsigned words) {
    put(p,2,0);put(p,2,0u-sum(p,words));
}
static int part_matches(const unsigned char *p,const DollyRdbCandidate *c) {
    const uint32_t words=get(p,1),env=get(p,32);
    const DollyRdbPartEvidence *e=&c->part;
    return !memcmp(p,"PART",4) && env>=16 && env<96 && words>=33u+env &&
        words<=128 && !sum(p,words) && p[36]>0 && p[36]<=31 &&
        get(p,33)==128 && !get(p,34) && get(p,36)==1 && get(p,38)==2 && !get(p,39) &&
        get(p,35)==e->heads && get(p,37)==e->blocks_per_track &&
        get(p,41)==e->low_cylinder && get(p,42)==e->high_cylinder && get(p,48)==c->dos_type;
}

const char *dolly_rdb_rebuild_plan(DollyBlockSource *live,const unsigned char *snapshot,unsigned captured,
    const DollyRdbSurveyReport *report,const DollyRdbCandidate *rows,unsigned n,DollyRdbRebuild *out) {
    const char *why="Recovery requires a complete plan with blank metadata slots.";
    if(!out)return why;
    memset(out,0,sizeof(*out));
    if(!live || !snapshot || !report || !rows || !n || n>DOLLY_RDB_REBUILD_MAX_PARTITIONS ||
       report->status!=DOLLY_SURVEY_COMPLETE || !report->relationships_checked ||
       report->plan.flags || n!=report->plan.exact_entries)return why;
    const DollyRdbSurveyPlan *p=&report->plan;
    const DollyRdbPlacement *m=&p->placement;
    const uint64_t bytes=dolly_block_size(live),cylinder=(uint64_t)p->heads*p->blocks_per_track;
    if(m->flags || m->required!=n+1u || m->count!=n+1u || m->prefix_sectors<16u ||
       m->prefix_sectors>captured || captured>PREFIX || m->sector[0]>=16u ||
       bytes%BS || report->sectors_scanned!=bytes/BS || !cylinder || cylinder>UINT32_MAX ||
       !p->image_cylinders || bytes/BS/cylinder!=p->image_cylinders ||
       bytes/BS%cylinder || m->prefix_sectors>cylinder)return why;
    unsigned char block[BS];
    for(unsigned i=0;i<captured;++i) {
        const DollyBlockReadResult r=dolly_block_read(live,(uint64_t)i*BS,block,BS);
        if(r.status!=DOLLY_BLOCK_OK || r.bytes_read!=BS ||
           memcmp(block,snapshot+i*BS,BS))return "The source metadata changed during review.";
    }
    for(unsigned i=0;i<m->count;++i) {
        if(m->sector[i]>=m->prefix_sectors || !blank(snapshot+m->sector[i]*BS))return why;
        for(unsigned j=0;j<i;++j)if(m->sector[j]==m->sector[i])return why;
    }
    for(unsigned i=0;i<n;++i) {
        const DollyRdbCandidate *c=&rows[i];
        const DollyRdbPartEvidence *e=&c->part;
        if(!dolly_rdb_candidate_plan_member(c) || e->settings_conflict ||
           e->descriptor_lba>=captured || e->descriptor_lba>=c->start_lba ||
           e->heads!=p->heads || e->blocks_per_track!=p->blocks_per_track ||
           e->low_cylinder<1 || e->high_cylinder<e->low_cylinder ||
           e->high_cylinder>=p->image_cylinders ||
           c->start_lba!=(uint64_t)e->low_cylinder*cylinder ||
           c->start_lba<m->prefix_sectors ||
           e->blocks!=((uint64_t)e->high_cylinder-e->low_cylinder+1u)*cylinder ||
           (i && c->start_lba<rows[i-1u].start_lba+rows[i-1u].part.blocks) ||
           !part_matches(snapshot+e->descriptor_lba*BS,c))return why;
        /* Avoid publishing a draft with ambiguous DOS device names. */
        const unsigned char *name=snapshot+e->descriptor_lba*BS+36;
        for(unsigned k=1;k<=name[0];++k)
            if(name[k]<33 || name[k]>126 || name[k]==':' || name[k]=='/')return why;
        for(unsigned j=0;j<i;++j) {
            const unsigned char *old=snapshot+rows[j].part.descriptor_lba*BS+36;
            if(old[0]!=name[0])continue;
            unsigned k;
            for(k=1;k<=name[0];++k) {
                unsigned a=name[k],b=old[k];
                if(a>='A' && a<='Z')a+='a'-'A';
                if(b>='A' && b<='Z')b+='a'-'A';
                if(a!=b)break;
            }
            if(k>name[0])return "Reconstructed PART device names are not unique.";
        }
    }
    const size_t size=(size_t)m->prefix_sectors*BS;
    out->original=malloc(size);out->replacement=malloc(size);
    why="Not enough memory to build the RDB.";
    if(!out->original || !out->replacement)goto fail;
    memcpy(out->original,snapshot,size);memcpy(out->replacement,snapshot,size);
    out->sectors=m->prefix_sectors;out->disk_bytes=bytes;out->count=m->count;
    unsigned high=0;
    for(unsigned i=0;i<out->count;++i) {
        out->slot[i]=m->sector[i];
        if(high<out->slot[i])high=out->slot[i];
    }
    unsigned char *header=out->replacement+out->slot[0]*BS;
    memcpy(header,"RDSK",4);
    put(header,1,64);put(header,3,rows[0].part.settings.host_id);put(header,4,BS);
    for(unsigned i=6;i<16;++i)put(header,i,DOLLY_RDB_END);
    put(header,7,out->slot[1]);
    put(header,16,p->image_cylinders);put(header,17,p->blocks_per_track);
    put(header,18,p->heads);put(header,19,1);put(header,20,p->image_cylinders);
    put(header,24,p->image_cylinders);put(header,25,p->image_cylinders);
    for(unsigned i=21;i<=23;++i)put(header,i,DOLLY_RDB_END);
    for(unsigned i=27;i<32;++i)put(header,i,DOLLY_RDB_END);
    put(header,33,out->sectors-1u);put(header,34,1);put(header,35,p->image_cylinders-1u);
    put(header,36,(uint32_t)cylinder);put(header,38,high);
    seal(header,64);
    for(unsigned i=0;i<n;++i) {
        unsigned char *part=out->replacement+out->slot[i+1u]*BS;
        memcpy(part,snapshot+rows[i].part.descriptor_lba*BS,BS);
        put(part,4,i+1u<n?out->slot[i+2u]:DOLLY_RDB_END);
        /* Never auto-mount or boot a filesystem recovered from evidence. */
        put(part,5,(get(part,5)&~UINT32_C(1))|UINT32_C(2));
        seal(part,get(part,1));
    }
    return NULL;
fail:
    free(out->original);free(out->replacement);memset(out,0,sizeof(*out));
    return why;
}

