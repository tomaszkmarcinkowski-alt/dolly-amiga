/* Shared counted/interruptible reader for the core and audit engine. */
static uint32_t word(const unsigned char *p, uint32_t i) {
    p += 4u*i;
    return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];
}

static void emit(Vet *v,DollyVetLevel level,uint32_t block,const char *s) {
    if(level==DOLLY_VET_ISSUE && v->report.issues<UINT32_MAX)++v->report.issues;
    if(level==DOLLY_VET_LIMIT)v->incomplete=1;
    if(v->hooks && v->hooks->line)v->hooks->line(v->hooks->context,level,block,s);
}

static int poll(Vet *v) {
    if(!v->stopped && v->hooks && v->hooks->poll &&
       !v->hooks->poll(v->hooks->context,v->stage,v->report.bytes_read))v->stopped=1;
    return !v->stopped;
}

static DollyBlockReadResult counted_read(void *ctx,uint64_t offset,void *buf,size_t n) {
    Vet *v=ctx;
    DollyBlockReadResult r={DOLLY_BLOCK_EIO,0};
    if(!poll(v))return r;
    r=dolly_block_read(v->source,offset,buf,n);
    v->last_read_status=r.status;
    v->report.bytes_read+=r.bytes_read;
    return r;
}

static inline void leave_open(void *ctx) { (void)ctx; }

static int read_at(Vet *v,uint64_t offset,void *buf,size_t n,uint32_t block) {
    DollyBlockReadResult r=counted_read(v,offset,buf,n);
    if(v->stopped)return 0;
    if(r.status==DOLLY_BLOCK_OK && r.bytes_read==n)return 1;
    const char *why=r.status==DOLLY_BLOCK_ESHORT?"Short block read; the image may be truncated.":
        r.status==DOLLY_BLOCK_EUNSUPPORTED?"The source does not support this read.":
        r.status==DOLLY_BLOCK_ENOMEM?"Not enough memory to read this block.":
        "I/O error while reading this block.";
    emit(v,DOLLY_VET_LIMIT,block,why);
    return 0;
}

static int read_block(Vet *v,uint32_t block,void *buf) {
    return read_at(v,v->layout.start+(uint64_t)block*v->layout.block_bytes,
                   buf,v->layout.block_bytes,block);
}
