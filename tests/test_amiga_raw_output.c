#include <assert.h>
#include <stdlib.h>
static void *output_calloc(size_t count,size_t size);
#define calloc output_calloc
#include "../amiga/dolly_amiga_raw_output.c"
#undef calloc

enum { CHUNK=1024, DRAWER=2, STAGE=3, FILE_HANDLE=4 };
static uint64_t position,size,last_write,wanted;
static BPTR cwd;
static int legacy_seeks,file64_seeks,renamed,cleaned,exists,fail64,bad_end,
           short_write,wrong_extent,bad_read,begin64,closed,alloc_fail,created,protected_volume,fail_reopen,deny_lease,lease_open,ignore_lease;
static LONG last_error;
static unsigned char chunk[CHUNK],disk[CHUNK];
static size_t stored;
static struct MsgPort port;

static void *output_calloc(size_t count,size_t size) {
    return alloc_fail?NULL:calloc(count,size);
}

static void reset(void) {
    position=size=last_write=wanted=0;cwd=DRAWER;
    legacy_seeks=file64_seeks=renamed=cleaned=exists=fail64=bad_end=
        short_write=wrong_extent=bad_read=begin64=closed=alloc_fail=created=protected_volume=fail_reopen=deny_lease=lease_open=ignore_lease=0;
    last_error=ERROR_OBJECT_NOT_FOUND;
    stored=0;memset(chunk,0x6a,sizeof(chunk));
}

BPTR Lock(STRPTR name,LONG mode) {
    last_error=ERROR_OBJECT_NOT_FOUND;
    if(mode==ACCESS_WRITE) {
        assert(cwd==STAGE && !strcmp(name,"image") && closed);
        return deny_lease?0:10u;
    }
    assert(mode==ACCESS_READ);
    if(lease_open && !strcmp(name,"image")) {
        if(ignore_lease)return 9u;
        last_error=ERROR_OBJECT_IN_USE;return 0;
    }
    return exists && !strcmp(name,"test.hdf")?9u:0u;
}
void UnLock(BPTR p) {(void)p;}
BPTR DupLock(BPTR p) {return p;}
BPTR CreateDir(STRPTR name) {assert(!strcmp(name,"test.hdf.part"));++created;return STAGE;}
BPTR CurrentDir(BPTR p) {BPTR old=cwd;cwd=p;return old;}
BPTR Open(STRPTR name,LONG mode) {
    assert(cwd==STAGE && !strcmp(name,"image") && (mode==MODE_READWRITE || mode==MODE_OLDFILE));
    if(mode==MODE_OLDFILE) {
        assert(closed);
        if(fail_reopen)return 0;
        position=0;
    }
    return FILE_HANDLE;
}
LONG IoErr(void) {return last_error;}
LONG Info(BPTR dir,struct InfoData *info) {assert(dir==DRAWER);info->id_DiskState=protected_volume?ID_WRITE_PROTECTED:0;return 1;}
LONG Close(BPTR p) {assert(p==FILE_HANDLE);++closed;lease_open=0;return 1;}
LONG DeleteFile(STRPTR p) {assert(strstr(p,"test.hdf.part"));++cleaned;return 1;}
LONG Rename(STRPTR from,STRPTR to) {
    assert(!strcmp(from,"test.hdf.part/image") && !strcmp(to,"test.hdf") && closed);
    assert(!exists);++renamed;return 1;
}
LONG Flush(BPTR p) {assert(p==FILE_HANDLE);return 1;}
BPTR OpenFromLock(BPTR lock) {
    assert(lock==10 && cwd==STAGE && closed);
    lease_open=1;position=0;return FILE_HANDLE;
}
LONG Write(BPTR p,APTR data,LONG n) {
    assert(p==FILE_HANDLE && n>0 && n<=CHUNK);
    last_write=position;
    stored=(size_t)(short_write?n-1:n);
    memcpy(disk+(position<CHUNK?(size_t)position:0u),data,stored);position+=stored;
    if(position>size)size=position;
    if(bad_end)position&=UINT32_MAX;
    return (LONG)stored;
}
LONG Read(BPTR p,APTR data,LONG n) {
    assert(p==FILE_HANDLE && n>0 && n<=CHUNK);
    if(position<CHUNK) {
        assert((size_t)n<=CHUNK-position && (size_t)n<=size-position);
        memcpy(data,disk+(size_t)position,(size_t)n);
    } else {
        assert(position==last_write && (size_t)n<=stored);
        memcpy(data,disk,(size_t)n);
    }
    if(bad_read)((unsigned char *)data)[0]^=1u;
    position+=(uint64_t)n;return n;
}
LONG Seek(BPTR p,LONG off,LONG mode) {
    assert(p==FILE_HANDLE);++legacy_seeks;
    assert(position<=INT32_MAX);
    const LONG prev=(LONG)position;
    position=mode==OFFSET_END?size+(uint64_t)off:(uint64_t)(mode==OFFSET_BEGINNING?off:prev+off);
    return prev;
}

DollyBlockStatus dolly_amiga_file64_begin_empty(DollyAmigaDiagnosticFile *p,BPTR f) {
    assert(f==FILE_HANDLE && !size && !position);++begin64;
    p->reply=&port;return fail64?DOLLY_BLOCK_EUNSUPPORTED:DOLLY_BLOCK_OK;
}
int dolly_amiga_file64_position_is(DollyAmigaDiagnosticFile *p,uint64_t want) {
    assert(p->reply==&port);return position==want;
}
int dolly_amiga_file64_seek(DollyAmigaDiagnosticFile *p,uint64_t off) {
    assert(p->reply==&port && off<=size);++file64_seeks;position=off;return 1;
}
int dolly_amiga_file64_extent_is(DollyAmigaDiagnosticFile *p,uint64_t end) {
    assert(p->reply==&port);wanted=end;
    return !wrong_extent && size==end;
}
void dolly_amiga_diagnostic_dispose(DollyAmigaDiagnosticFile *p) {p->reply=NULL;}

/* Skip only the already verified prefix. Exercise the real adapter on a
 * chunk spanning the given boundary using 64-bit simulated file state. */
static DollyRawOutput *before_boundary(uint64_t boundary) {
    DollyRawOutput *o=NULL;
    assert(!dolly_amiga_raw_output_open_pfs_copy(&o,DRAWER,"test.hdf",boundary+512u,CHUNK));
    assert(o && begin64==1);
    o->written=size=position=boundary-512u;
    return o;
}

static void successful_boundary(uint64_t boundary) {
    reset();
    DollyRawOutput *o=before_boundary(boundary);
    const uint64_t first=boundary-512u,end=boundary+512u;
    unsigned char res[CHUNK];
    assert(dolly_amiga_raw_output_write(o,first,chunk,sizeof(chunk),1)==DOLLY_WRITE_VERIFIED);
    const DollyBlockReadResult r=dolly_amiga_raw_output_read(o,first,res,sizeof(res));
    assert(r.status==DOLLY_BLOCK_OK && r.bytes_read==sizeof(res) && !memcmp(chunk,res,sizeof(res)));
    assert(file64_seeks==2 && !legacy_seeks && position==end);
    assert(!dolly_amiga_raw_output_close(&o,1) && !o && wanted==end && renamed==1 && cleaned==1);
}

int main(void) {
    const uint64_t big=UINT64_C(1)<<32;
    successful_boundary(UINT64_C(1)<<31);
    successful_boundary(big);
    DollyRawOutput *o=NULL;
    reset();
    assert(dolly_amiga_raw_output_open(&o,DRAWER,"test.hdf",big,CHUNK) && !o && !begin64);
    assert(dolly_amiga_raw_output_open_pfs_copy(&o,DRAWER,"test.hdf",
            DOLLY_VET_PFS_COPY_MAX_BYTES+512u,CHUNK) && !o && !begin64);
    fail64=1;
    assert(dolly_amiga_raw_output_open_pfs_copy(&o,DRAWER,"test.hdf",big,CHUNK) && o);
    assert(dolly_amiga_raw_output_close(&o,1) && !o && !renamed && cleaned==2 && !legacy_seeks);

    reset();o=before_boundary(big);bad_end=1;
    assert(dolly_amiga_raw_output_write(o,big-512u,chunk,CHUNK,1)==DOLLY_WRITE_VERIFY_FAILED);
    assert(dolly_amiga_raw_output_close(&o,1) && !renamed && cleaned==2);
    reset();o=before_boundary(big);short_write=1;
    assert(dolly_amiga_raw_output_write(o,big-512u,chunk,CHUNK,1)==DOLLY_WRITE_FAILED);
    assert(!dolly_amiga_raw_output_close(&o,0) && !renamed && cleaned==2);
    reset();o=before_boundary(big);bad_read=1;
    assert(dolly_amiga_raw_output_write(o,big-512u,chunk,CHUNK,1)==DOLLY_WRITE_VERIFY_FAILED);
    assert(dolly_amiga_raw_output_close(&o,1) && !renamed && cleaned==2);
    reset();o=before_boundary(big);
    assert(dolly_amiga_raw_output_write(o,big-512u,chunk,CHUNK,1)==DOLLY_WRITE_VERIFIED);
    wrong_extent=1;
    assert(dolly_amiga_raw_output_close(&o,1) && !renamed && cleaned==2);
    reset();o=before_boundary(big);
    assert(dolly_amiga_raw_output_write(o,big-512u,chunk,CHUNK,1)==DOLLY_WRITE_VERIFIED);
    exists=1;
    assert(dolly_amiga_raw_output_close(&o,1) && !renamed && cleaned==2);
    reset();
    assert(!dolly_amiga_raw_output_open(&o,DRAWER,"test.hdf",CHUNK,CHUNK));
    assert(dolly_amiga_raw_output_write(o,0,chunk,CHUNK,1)==DOLLY_WRITE_VERIFIED);
    assert(!dolly_amiga_raw_output_close(&o,1) && renamed && legacy_seeks==1 && !begin64);
    reset();
    assert(!dolly_amiga_raw_output_open(&o,DRAWER,"test.hdf",CHUNK,CHUNK));
    assert(!dolly_amiga_raw_output_reopen_readonly(o)); /* Not yet complete. */
    assert(dolly_amiga_raw_output_write(o,0,chunk,CHUNK,1)==DOLLY_WRITE_VERIFIED);
    assert(dolly_amiga_raw_output_reopen_readonly(o) && closed==1);
    unsigned char reopened[CHUNK];
    assert(dolly_amiga_raw_output_read(o,0,reopened,sizeof(reopened)).status==DOLLY_BLOCK_OK);
    assert(!memcmp(reopened,chunk,sizeof(reopened)));
    assert(!dolly_amiga_raw_output_close(&o,1) && renamed && closed==2);
    reset();
    assert(!dolly_amiga_raw_output_open(&o,DRAWER,"test.hdf",CHUNK,CHUNK));
    assert(dolly_amiga_raw_output_write(o,0,chunk,CHUNK,1)==DOLLY_WRITE_VERIFIED);
    fail_reopen=1;
    assert(!dolly_amiga_raw_output_reopen_readonly(o) && closed==1);
    assert(dolly_amiga_raw_output_close(&o,1) && !renamed && cleaned==2);
    reset();
    assert(!dolly_amiga_raw_output_open(&o,DRAWER,"test.hdf",CHUNK,CHUNK));
    assert(!dolly_amiga_raw_output_sector_lease(o));
    assert(dolly_amiga_raw_output_write(o,0,chunk,CHUNK,1)==DOLLY_WRITE_VERIFIED);
    deny_lease=1;
    assert(!dolly_amiga_raw_output_sector_lease(o));
    assert(!dolly_amiga_raw_output_sector_write(o,512,chunk,512));
    assert(!dolly_amiga_raw_output_close(&o,0) && !renamed && cleaned==2);
    reset();
    assert(!dolly_amiga_raw_output_open(&o,DRAWER,"test.hdf",CHUNK,CHUNK));
    assert(dolly_amiga_raw_output_write(o,0,chunk,CHUNK,1)==DOLLY_WRITE_VERIFIED);
    ignore_lease=1;
    assert(!dolly_amiga_raw_output_sector_lease(o));
    assert(!dolly_amiga_raw_output_close(&o,0) && !renamed && cleaned==2);
    reset();
    assert(!dolly_amiga_raw_output_open(&o,DRAWER,"test.hdf",CHUNK,CHUNK));
    assert(dolly_amiga_raw_output_write(o,0,chunk,CHUNK,1)==DOLLY_WRITE_VERIFIED);
    assert(dolly_amiga_raw_output_sector_lease(o));
    unsigned char patch[512]={42};
    assert(!dolly_amiga_raw_output_sector_write(o,513,patch,512));
    assert(!dolly_amiga_raw_output_sector_write(o,1024,patch,512));
    assert(dolly_amiga_raw_output_sector_write(o,512,patch,512));
    assert(dolly_amiga_raw_output_sector_flush(o));
    assert(dolly_amiga_raw_output_sector_read(o,512,reopened,512) && !memcmp(reopened,patch,512));
    assert(dolly_amiga_raw_output_reopen_readonly(o));
    assert(!dolly_amiga_raw_output_sector_lease(o));
    assert(!dolly_amiga_raw_output_sector_write(o,512,chunk,512));
    assert(dolly_amiga_raw_output_read(o,0,reopened,sizeof(reopened)).status==DOLLY_BLOCK_OK);
    assert(!memcmp(reopened,chunk,512) && !memcmp(reopened+512,patch,512));
    assert(!dolly_amiga_raw_output_close(&o,1) && renamed && cleaned==1);
    /* A large allocation failure permits a retry without staging.
     * Target collisions and write protection never permit this retry. */
    reset();
    int memory_shortage=0;
    alloc_fail=1;
    assert(dolly_amiga_raw_output_open_sfs_copy(&o,DRAWER,"test.hdf",
            CHUNK,64u*1024u,&memory_shortage) && memory_shortage && !o && !created);
    alloc_fail=0;
    assert(!dolly_amiga_raw_output_open_sfs_copy(&o,DRAWER,"test.hdf",
            CHUNK,16u*1024u,&memory_shortage) && !memory_shortage && created==1);
    assert(dolly_amiga_raw_output_write(o,0,chunk,CHUNK,1)==DOLLY_WRITE_VERIFIED);
    assert(!dolly_amiga_raw_output_close(&o,1) && renamed && cleaned==1);
    reset();
    exists=1;memory_shortage=1;
    assert(dolly_amiga_raw_output_open_sfs_copy(&o,DRAWER,"test.hdf",
            CHUNK,64u*1024u,&memory_shortage) && !memory_shortage && o && !created);
    assert(!dolly_amiga_raw_output_close(&o,0) && !cleaned);
    protected_volume=1;alloc_fail=1;memory_shortage=1;
    assert(dolly_amiga_raw_output_open_sfs_copy(&o,DRAWER,"test.hdf",
            CHUNK,64u*1024u,&memory_shortage) && !memory_shortage && !o && !created);
    return 0;
}
