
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
static int ofs_native_poll(void *ctx,DollyVetStage stage,uint64_t at) {
    const OfsNativeImage *q=ctx;(void)stage;(void)at;
    return q->writes<q->stop_at;
}
static int native_ofs_fixture(const char *quick,const char *reference,const char *result,
                              const char *name) {
    const size_t name_bytes=strlen(name);
    assert(name_bytes && name_bytes<=30u && !strchr(name,'/') && !strchr(name,':'));
    char selected_path[35];
    const int written=snprintf(selected_path,sizeof(selected_path),"DIR/%s",name);
    assert(written>0 && (size_t)written<sizeof(selected_path));
    DollyBlockSource *input=NULL,*ref=NULL,*memory=NULL;
    assert(dolly_block_open_file(quick,&input)==DOLLY_BLOCK_OK);
    assert(dolly_block_open_file(reference,&ref)==DOLLY_BLOCK_OK);
    const uint64_t bytes=dolly_block_size(input);
    assert(bytes>=32u*BS && bytes<=16u*1024u*1024u && !(bytes%BS));
    OfsNativeImage q={.size=(size_t)bytes};
    DollyRdb map;
    assert(dolly_rdb_scan(input,0u,BS,16u,&map)==DOLLY_RDB_OK && map.partition_count==2u);
    const DollyPartition *part=map.partitions;
    assert(part->dos_type==DOS0 && part->length_bytes==dolly_block_size(ref) &&
           part->start_bytes>=16u*BS && part->start_bytes<bytes &&
           part->length_bytes<=bytes-part->start_bytes);
    q.first=(size_t)part->start_bytes;q.end=q.first+(size_t)part->length_bytes;
    const DollyVetLayout target={part->start_bytes,part->length_bytes,BS,part->reserved_blocks,DOS0};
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
           header[432]==name_bytes && !memcmp(header+433,name,name_bytes)) {assert(!key);key=n;}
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
    for(unsigned n=1;n<=boundaries;++n)for(unsigned undo=0;undo<2u;++undo) {
        memcpy(q.disk,before,q.size);q.writes=0;q.stop_at=n;
        assert(dolly_unformat_selective_apply_staged_image(&io,bytes,media,ref,&target,iff,len,
               ofs_native_approve,&q,&stop,&offer)==DOLLY_VET_SECTOR_UNCERTAIN && offer &&
               q.writes==n && !memcmp(q.disk+q.first,"ABRT",4u));
        q.writes=0;
        assert(dolly_unformat_selective_restore_staged_image(&io,bytes,ref,iff,len,
               q.approval,q.approval_size,undo?DOLLY_UNFORMAT_SELECTIVE_UNDO:DOLLY_UNFORMAT_SELECTIVE_RESUME,
               NULL)==DOLLY_VET_SECTOR_VERIFIED);
        assert(!memcmp(q.disk,undo?before:fresh,q.size));
    }
    assert(dolly_block_read(input,0,q.disk,q.size).status==DOLLY_BLOCK_OK &&
           !memcmp(q.disk,before,q.size));
    FILE *f=fopen(result,"wbx");assert(f && fwrite(fresh,1,q.size,f)==q.size && !fclose(f));
    printf("Native DOS/0 fixture: header %lu, %u guarded boundaries, Resume and Undo exact.\n",
           (unsigned long)key,boundaries);
    free(q.approval);free(fresh);free(before);free(q.disk);free(iff);
    dolly_block_close(memory);dolly_block_close(ref);dolly_block_close(input);
    return 0;
}

