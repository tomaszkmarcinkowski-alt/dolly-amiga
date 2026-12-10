
/* Optional integration test using a native-formatted disposable RDB fixture.
 * Inputs are opened read-only; the test writer can address the selected PART
 * only and works in RAM. The caller supplies a new path for the result. */
typedef struct OfsNativeImage {
    unsigned char *disk,*approval;
    size_t size,approval_size,first,end;
    unsigned writes,stop_at;
} OfsNativeImage;
static int ofs_native_idle(void *ctx) {return ctx!=NULL;}
static int ofs_native_read(void *ctx,uint64_t at,void *out,size_t n) {
    OfsNativeImage *q=ctx;
    if(n!=BS || at%BS || at>q->size-BS)return 0;
    memcpy(out,q->disk+(size_t)at,n);return 1;
}
static int ofs_native_write(void *ctx,uint64_t at,const void *in,size_t n) {
    OfsNativeImage *q=ctx;
    if(n!=BS || at%BS || at<q->first || at>q->end-BS)return 0;
    if(at!=q->first)assert(!memcmp(q->disk+q->first,"ABRT",4u));
    memcpy(q->disk+(size_t)at,in,n);++q->writes;return 1;
}
static DollyBlockReadResult ofs_native_block(void *ctx,uint64_t at,void *out,size_t n) {
    OfsNativeImage *q=ctx;
    if(at>q->size || n>q->size-at)return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0u};
    memcpy(out,q->disk+(size_t)at,n);
    return (DollyBlockReadResult){DOLLY_BLOCK_OK,n};
}
static int ofs_native_approve(void *ctx,DollyUnformatSelectiveDurability action,
                               const void *packet,size_t n) {
    OfsNativeImage *q=ctx;
    if(action!=DOLLY_UNFORMAT_SELECTIVE_PERSIST_APPROVED || q->writes)return 0;
    free(q->approval);q->approval=malloc(n);assert(q->approval);
    memcpy(q->approval,packet,n);q->approval_size=n;
    return 1;
}
static int ofs_native_confirm(void *ctx,DollyUnformatSelectiveDurability action,
                               const void *packet,size_t n) {
    const OfsNativeImage *q=ctx;
    return action==DOLLY_UNFORMAT_SELECTIVE_AUTHORIZE_VOLATILE && !q->writes &&
           q->approval_size==n && !memcmp(q->approval,packet,n);
}
static int ofs_native_authenticate(void *ctx,DollyUnformatSelectiveDurability action,
                                    const void *packet,size_t n) {
    const OfsNativeImage *q=ctx;
    return action==DOLLY_UNFORMAT_SELECTIVE_AUTHENTICATE_STORED && !q->writes &&
           q->approval_size==n && !memcmp(q->approval,packet,n);
}
static int ofs_native_poll(void *ctx,DollyVetStage stage,uint64_t at) {
    const OfsNativeImage *q=ctx;(void)stage;(void)at;
    return q->writes<q->stop_at;
}
static int native_ofs_fixture(const char *quick,const char *reference,const char *result,
                              const char *name) {
    const char *base=strrchr(name,'/');
    const char *leaf=base?base+1:name;
    const size_t name_bytes=strlen(leaf);
    assert(name_bytes && name_bytes<=107u && !strchr(name,':'));
    char selected_path[256];
    /* A leading slash requests a root entry; bare names retain the
     * historical synthetic fixture shorthand for DIR/<name>. */
    const int written=snprintf(selected_path,sizeof(selected_path),"%s%s",base?"":"DIR/",
                               base==name?leaf:name);
    assert(written>0 && (size_t)written<sizeof(selected_path));
    DollyBlockSource *input=NULL,*ref=NULL,*memory=NULL;
    assert(dolly_block_open_file(quick,&input)==DOLLY_BLOCK_OK);
    assert(dolly_block_open_file(reference,&ref)==DOLLY_BLOCK_OK);
    const uint64_t bytes=dolly_block_size(input);
    assert(bytes>=32u*BS && bytes<=16u*1024u*1024u && !(bytes%BS));
    OfsNativeImage q={.size=(size_t)bytes};
    DollyRdb map;
    assert(dolly_rdb_scan(input,0u,BS,16u,&map)==DOLLY_RDB_OK && map.partition_count>=1u);
    const DollyPartition *part=map.partitions;
    assert(dolly_unformat_selective_staged_type(part->dos_type) && part->length_bytes==dolly_block_size(ref) &&
           part->start_bytes>=16u*BS && part->start_bytes<bytes &&
           part->length_bytes<=bytes-part->start_bytes);
    const int lnfs=dolly_unformat_selective_long_names(part->dos_type);
    const int cached=dolly_unformat_selective_cached(part->dos_type);
    const unsigned name_offset=lnfs?328u:432u;
    assert(lnfs || name_bytes<=30u);
    q.first=(size_t)part->start_bytes;q.end=q.first+(size_t)part->length_bytes;
    const DollyVetLayout target={part->start_bytes,part->length_bytes,BS,part->reserved_blocks,part->dos_type};
    q.disk=malloc(q.size);unsigned char *before=malloc(q.size),*fresh=malloc(q.size);
    assert(q.disk && before && fresh);
    assert(dolly_block_read(input,0,before,q.size).status==DOLLY_BLOCK_OK);
    memcpy(q.disk,before,q.size);
    assert(dolly_block_open_backend(bytes,ofs_native_block,leave,&q,&memory)==DOLLY_BLOCK_OK);
    unsigned char header[BS];
    uint32_t key=0;
    for(uint32_t n=target.reserved;n<target.length/BS;++n) {
        assert(dolly_block_read(ref,(uint64_t)n*BS,header,BS).status==DOLLY_BLOCK_OK);
        if(word(header,0)==2u && word(header,1)==n && word(header,127)==UINT32_MAX-2u &&
           header[name_offset]==name_bytes && !memcmp(header+name_offset+1u,leaf,name_bytes)) {assert(!key);key=n;}
    }
    assert(key && dolly_block_read(ref,(uint64_t)key*BS,header,BS).status==DOLLY_BLOCK_OK);
    const DollyUnformatFfsSelectedHeader keep={key,header};
    const char *path[]={selected_path};
    void *iff=NULL;size_t len=0u;
    assert(dolly_unformat_selective_review_image(memory,media,1,&target,ref,&keep,path,1,
           NULL,&iff,&len)==DOLLY_UNFORMAT_FFS_READY && len && !memcmp(q.disk,before,q.size));
    const DollyVetSectorIO io={&q,ofs_native_idle,ofs_native_idle,ofs_native_read,ofs_native_write};
    const DollyVetHooks stop={&q,ofs_native_poll,NULL};
    int offer=-1;
    assert(dolly_unformat_selective_apply_staged_image(&io,bytes,media,ref,&target,iff,len,
           ofs_native_approve,&q,NULL,&offer)==DOLLY_VET_SECTOR_VERIFIED && !offer);
    memcpy(fresh,q.disk,q.size);
    assert(!memcmp(fresh,before,q.first) && !memcmp(fresh+q.end,before+q.end,q.size-q.end));
    assert(!memcmp(fresh+q.first,before+q.first,BS));
    const unsigned boundaries=q.writes-1u;
    const int restart_supported=dolly_unformat_selective_type(target.dos_type);
    unsigned first_cache_cut=0,cache_restart_proofs=0;
    if(cached) {
        DollyUnformatResumeIff decoded;
        DollyUnformatSelectiveJournal *plan=malloc(sizeof(*plan));assert(plan);
        assert(dolly_unformat_resume_iff_decode(iff,len,&decoded) &&
               dolly_unformat_selective_journal_decode(decoded.payload,decoded.payload_size,plan));
        for(unsigned i=0;i<plan->plan.count-1u;++i)
            if(word(plan->plan.patch[i].before,0)==33u &&
               word(plan->plan.patch[i].after,0)==33u) {
                first_cache_cut=3u+i; /* ABRT, dirty root, then the body. */
                break;
            }
        free(plan);assert(first_cache_cut && first_cache_cut<boundaries);
        memcpy(q.disk,before,q.size);q.writes=0;
        assert(!dolly_unformat_selective_type(target.dos_type));
        const DollyVetLayout ref_layout={0,target.length,BS,target.reserved,target.dos_type};
        assert(q.approval && q.approval_size==len && !memcmp(q.approval,iff,len));
        /* An independently mismatched approval must stop before ABRT. */
        q.approval[len-1u]^=1u;
        assert(dolly_unformat_selective_apply_native(&io,bytes,media,ref,&ref_layout,
               iff,len,ofs_native_confirm,&q,NULL,&offer)==DOLLY_VET_SECTOR_REFUSED &&
               !q.writes && !offer && !memcmp(q.disk,before,q.size));
        q.approval[len-1u]^=1u;
        assert(dolly_unformat_selective_apply_native(&io,bytes,media,ref,&ref_layout,
               iff,len,ofs_native_confirm,&q,NULL,&offer)==DOLLY_VET_SECTOR_VERIFIED &&
               !offer && !memcmp(q.disk,fresh,q.size));
    }
    if(lnfs) {
        const DollyVetLayout ref_layout={0,target.length,BS,target.reserved,target.dos_type};
        memcpy(q.disk,before,q.size);q.writes=0;
        int eligible=1;
        size_t component=0u;
        for(const char *p=selected_path;;++p) {
            if(*p=='/' || !*p) {
                if(component>DOLLY_UNFORMAT_FFS_NATIVE_LONG_NAME_MAX)eligible=0;
                component=0u;
                if(!*p)break;
            } else ++component;
        }
        assert(dolly_unformat_selective_apply_native(&io,bytes,media,ref,&ref_layout,
               iff,len,ofs_native_confirm,&q,NULL,&offer)==
               (eligible?DOLLY_VET_SECTOR_VERIFIED:DOLLY_VET_SECTOR_REFUSED) && !offer &&
               (eligible?q.writes>0:!q.writes) && !memcmp(q.disk,eligible?fresh:before,q.size));
        memcpy(q.disk,before,q.size);q.writes=0;q.stop_at=3u;
        assert(dolly_unformat_selective_apply_staged_image(&io,bytes,media,ref,&target,iff,len,
               ofs_native_approve,&q,&stop,&offer)==DOLLY_VET_SECTOR_UNCERTAIN && offer && q.writes==3u);
        unsigned char *interrupted=malloc(q.size);assert(interrupted);
        memcpy(interrupted,q.disk,q.size);q.writes=0;
        assert(dolly_unformat_selective_execute_guarded(&io,bytes,media,ref,&ref_layout,iff,len,
               DOLLY_UNFORMAT_SELECTIVE_RESUME,ofs_native_authenticate,&q,NULL,&offer)==
               (eligible?DOLLY_VET_SECTOR_VERIFIED:DOLLY_VET_SECTOR_REFUSED) && !offer &&
               (eligible?q.writes>0:!q.writes) && !memcmp(q.disk,eligible?fresh:interrupted,q.size));
        free(interrupted);
        memcpy(q.disk,before,q.size);q.writes=0;
        printf("Native Apply and IFF Resume: %s.\n",eligible?"byte-exact":"refused without writes");
        if(target.dos_type==DOS0+6u) {
            DollyUnformatResumeIff parsed;
            DollyUnformatSelectiveJournal *j=malloc(sizeof(*j));assert(j);
            assert(dolly_unformat_resume_iff_decode(iff,len,&parsed) &&
                   dolly_unformat_selective_journal_decode(parsed.payload,parsed.payload_size,j));
            unsigned char *root=j->plan.patch[j->plan.count-1u].after;
            const uint32_t used=word(root,117u);
            put(root,117u,UINT32_MAX);check(root,5u,128u);
            assert(!dolly_unformat_selective_journal_size(j));
            /* A valid-looking but wrong count must also refuse. The
             * normal planner, not the receipt, determines allocation. */
            put(root,117u,used-1u);check(root,5u,128u);
            void *payload=malloc(parsed.payload_size),*rewrapped=malloc(len);
            assert(payload && rewrapped &&
                   dolly_unformat_selective_journal_encode(j,payload,parsed.payload_size));
            parsed.payload=payload;
            assert(dolly_unformat_resume_iff_encode(&parsed,rewrapped,len));
            assert(dolly_unformat_selective_apply_staged_image(&io,bytes,media,ref,&target,
                   rewrapped,len,ofs_native_approve,&q,NULL,&offer)==DOLLY_VET_SECTOR_REFUSED &&
                   !q.writes && !offer && !memcmp(q.disk,before,q.size) &&
                   q.approval_size==len && !memcmp(q.approval,iff,len));
            free(rewrapped);free(payload);free(j);
        }
    }
    for(unsigned n=1;n<=boundaries;++n)for(unsigned undo=0;undo<3u;++undo) {
        memcpy(q.disk,before,q.size);q.writes=0;q.stop_at=n;
        assert(dolly_unformat_selective_apply_staged_image(&io,bytes,media,ref,&target,iff,len,
               ofs_native_approve,&q,&stop,&offer)==DOLLY_VET_SECTOR_UNCERTAIN && offer &&
               q.writes==n && !memcmp(q.disk+q.first,"ABRT",4u));
        q.writes=0;
        if(undo==2u) {
            /* The previous IFF is deliberately gone. Derive and approve a
             * new one from the recognized raw prefix and trusted reference. */
            free(q.approval);q.approval=NULL;q.approval_size=0;
            void *proposal=NULL;size_t proposal_n=0;
            const int final_only=n==boundaries;
            const DollyUnformatFfsResult proposed=dolly_unformat_selective_review_restart(
                memory,media,1,&target,ref,&keep,path,1,NULL,&proposal,&proposal_n,final_only);
            if(!restart_supported) {
                assert(proposed==DOLLY_UNFORMAT_FFS_REFUSED && !proposal && !proposal_n &&
                       !q.writes && !memcmp(q.disk+q.first,"ABRT",4u));
                if(!cached)continue; /* DOS/6–7 never use the cache restart proof. */
                unsigned char *disk_snap=malloc(q.size);assert(disk_snap);
                memcpy(disk_snap,q.disk,q.size);
                if(n<=2u) {
                    unsigned char damaged[BS];
                    uint64_t root=0;
                    assert(dolly_vet_root_sector_offset(input,&target,&root));
                    const size_t cache=q.first+(size_t)word(q.disk+root,126u)*BS;
                    assert(cache>q.first && cache<q.end && word(q.disk+cache,0)==33u);
                    memcpy(damaged,q.disk+cache,BS);
                    put(damaged,2,word(damaged,2)+1u);check(damaged,5u,128u);
                    memcpy(q.disk+cache,damaged,BS);
                    assert(dolly_unformat_selective_review_cached_stage_restart(memory,media,1,&target,
                        ref,&keep,path,1,NULL,&proposal,&proposal_n)==DOLLY_UNFORMAT_FFS_REFUSED &&
                        !proposal && !proposal_n && !q.writes && !memcmp(q.disk+cache,damaged,BS));
                    memcpy(q.disk+cache,disk_snap+cache,BS);
                }
                const DollyUnformatFfsResult staged=dolly_unformat_selective_review_cached_stage_restart(
                    memory,media,1,&target,ref,&keep,path,1,NULL,&proposal,&proposal_n);
                assert(!q.writes && !memcmp(q.disk,disk_snap,q.size));
                free(disk_snap);
                if(n>=first_cache_cut) {
                    assert(staged==DOLLY_UNFORMAT_FFS_REFUSED && !proposal && !proposal_n);
                    continue;
                }
                assert(staged==DOLLY_UNFORMAT_FFS_READY && proposal && proposal_n==len &&
                       !memcmp(proposal,iff,len));
                ++cache_restart_proofs;
                /* Two independently retained copies simulate a newly reviewed
                 * approval, not automatic acceptance of the generated proposal. */
                q.approval=malloc(proposal_n);assert(q.approval);
                memcpy(q.approval,proposal,proposal_n);q.approval_size=proposal_n;
                assert(dolly_unformat_selective_restore_staged_image(&io,bytes,ref,proposal,proposal_n,
                       q.approval,q.approval_size,DOLLY_UNFORMAT_SELECTIVE_RESUME,NULL)==
                       DOLLY_VET_SECTOR_VERIFIED && !memcmp(q.disk,fresh,q.size));
                free(proposal);
                continue;
            }
            assert(proposed==DOLLY_UNFORMAT_FFS_READY);
            assert(proposal && proposal_n==len && !memcmp(proposal,iff,len));
            q.approval=malloc(proposal_n);assert(q.approval);
            memcpy(q.approval,proposal,proposal_n);q.approval_size=proposal_n;
            assert(dolly_unformat_selective_restart_native(&io,bytes,media,ref,
                   &(const DollyVetLayout){0,target.length,BS,target.reserved,target.dos_type},
                   proposal,proposal_n,ofs_native_confirm,&q,NULL,&offer,final_only)
                   ==DOLLY_VET_SECTOR_VERIFIED && !offer);
            if(final_only)assert(q.writes==1u);
            free(proposal);
        } else {
            if(!restart_supported) {
                unsigned char *disk_snap=malloc(q.size);assert(disk_snap);
                memcpy(disk_snap,q.disk,q.size);
                q.approval[len-1u]^=1u;
                assert(dolly_unformat_selective_restore_staged_image(&io,bytes,ref,iff,len,
                       q.approval,q.approval_size,DOLLY_UNFORMAT_SELECTIVE_RESUME,NULL)==
                       DOLLY_VET_SECTOR_REFUSED && !q.writes && !memcmp(q.disk,disk_snap,q.size));
                q.approval[len-1u]^=1u;
                free(disk_snap);
            }
            assert(dolly_unformat_selective_restore_staged_image(&io,bytes,ref,iff,len,
                   q.approval,q.approval_size,undo?DOLLY_UNFORMAT_SELECTIVE_UNDO:DOLLY_UNFORMAT_SELECTIVE_RESUME,
                   NULL)==DOLLY_VET_SECTOR_VERIFIED);
        }
        assert(!memcmp(q.disk,undo==1u?before:fresh,q.size));
    }
    assert(dolly_block_read(input,0,q.disk,q.size).status==DOLLY_BLOCK_OK &&
           !memcmp(q.disk,before,q.size));
    FILE *f=fopen(result,"wbx");assert(f && fwrite(fresh,1,q.size,f)==q.size && !fclose(f));
    printf("DOS/%u fixture: header %lu, %u guarded boundaries. Resume and Undo exact; native Start over %s.\n",
           (unsigned)(target.dos_type-DOS0),(unsigned long)key,boundaries,
           restart_supported?"exact":"refused");
    if(cached) {
        assert(cache_restart_proofs==first_cache_cut-1u);
        printf("Cached staged Start over: %u exact fresh proposals, %u later boundaries refused.\n",
               cache_restart_proofs,boundaries-cache_restart_proofs);
    }
    free(q.approval);free(fresh);free(before);free(q.disk);free(iff);
    dolly_block_close(memory);dolly_block_close(ref);dolly_block_close(input);
    return 0;
}

