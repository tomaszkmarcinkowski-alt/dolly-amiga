#include "dolly_amiga_hfs_thread.h"
#include "dolly_amiga_diagnostic_file.h"
#include <dos/dos.h>
#include <dos/dosextens.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef DOLLY_HFTX_REOPEN_QA
extern void dolly_hftx_qa_reopen_gap(void);
#endif
enum { HFTX_BYTES=DOLLY_HFS_THREAD_JOURNAL_BYTES, SECTOR=512 };

typedef struct NativeThreadIo {
    DollyAmigaDiagnosticFile *reader;
    BPTR file,drawer;
    struct MsgPort *target_handler,*journal_handler;
    const char *name;
    uint64_t bytes;
    int lease_live;
    DollyAmigaHfsThreadResult *result;
} NativeThreadIo;

static void message(DollyAmigaHfsThreadResult *r,const char *s) {
    if(s)snprintf(r->error,sizeof(r->error),"%s",s);
}
static int component(const char *s) {
    if(!s || !*s || !strcmp(s,".") || !strcmp(s,"..") || strlen(s)>=108u)return 0;
    while(*s) {
        unsigned char c=(unsigned char)*s++;
        if(c<32u || c==127u || c==':' || c=='/')return 0;
    }
    return 1;
}
static struct MsgPort *task(BPTR lock) {
    return lock?((const struct FileLock *)BADDR(lock))->fl_Task:NULL;
}
static struct MsgPort *handle_task(BPTR file) {
    return file?((const struct FileHandle *)BADDR(file))->fh_Type:NULL;
}
static int dos_sync(struct MsgPort *handler) {
    return handler && DoPkt(handler,ACTION_FLUSH,0,0,0,0,0)!=0;
}
static int separate(BPTR source,BPTR drawer) {
    if(!source || !drawer || !task(source) || !task(drawer) || task(source)==task(drawer) ||
       SameLock(source,drawer)!=LOCK_DIFFERENT)return 0;
    BPTR ram=Lock((STRPTR)"RAM:",ACCESS_READ);
    /* A renamed/assigned RAM: target still shares its handler. Failure
     * to identify RAM: is not permission to publish an unprovable journal. */
    const int ok=ram && task(ram) && task(ram)!=task(drawer) && SameLock(ram,drawer)==LOCK_DIFFERENT;
    if(ram)UnLock(ram);
    return ok;
}
static int inspect(BPTR lock,struct FileInfoBlock *fib,int writable) {
    return lock && fib && Examine(lock,fib) && fib->fib_DirEntryType<0 &&
        (!writable || !(fib->fib_Protection&FIBF_WRITE)) &&
        fib->fib_Size>=8*SECTOR && !(fib->fib_Size%SECTOR) &&
        memchr(fib->fib_FileName,0,sizeof(fib->fib_FileName)) &&
        component((const char *)fib->fib_FileName);
}
static BPTR lock_in(BPTR drawer,const char *name,LONG mode) {
    const BPTR previous=CurrentDir(drawer);
    const BPTR lock=Lock((STRPTR)name,mode);
    const LONG error=IoErr();
    CurrentDir(previous);
    SetIoErr(error);
    return lock;
}
static int same_target(BPTR lock,BPTR drawer,const struct FileInfoBlock *before,
                       struct MsgPort *handler,int compare_date) {
    if(!lock || !handler || task(lock)!=handler)return 0;
    struct FileInfoBlock *after=AllocDosObject(DOS_FIB,NULL);
    BPTR parent=after?ParentDir(lock):0;
    const int ok=parent && SameLock(parent,drawer)==LOCK_SAME && inspect(lock,after,0) &&
        before->fib_DiskKey==after->fib_DiskKey && before->fib_Size==after->fib_Size &&
        !strcmp((const char *)before->fib_FileName,(const char *)after->fib_FileName) &&
        (!compare_date || (before->fib_Date.ds_Days==after->fib_Date.ds_Days &&
                           before->fib_Date.ds_Minute==after->fib_Date.ds_Minute &&
                           before->fib_Date.ds_Tick==after->fib_Date.ds_Tick));
    if(parent)UnLock(parent);
    if(after)FreeDosObject(DOS_FIB,after);
    return ok;
}
static BPTR anchored_reopen(BPTR parent,const struct FileInfoBlock *fib,
                           struct MsgPort *handler,LONG mode,int date) {
    BPTR lock=lock_in(parent,(const char *)fib->fib_FileName,mode);
    if(lock && !same_target(lock,parent,fib,handler,date)) {UnLock(lock);lock=0;}
    return lock;
}
static BPTR consume(BPTR *lock) {
    BPTR file=*lock?OpenFromLock(*lock):0;
    if(file)*lock=0;
    return file;
}
static int load_journal(void *opaque,void *out,size_t n) {
    NativeThreadIo *io=opaque;
    if(n!=HFTX_BYTES || !component(io->name) || !io->drawer || task(io->drawer)!=io->journal_handler)return 0;
    BPTR lock=lock_in(io->drawer,io->name,ACCESS_READ);
    BPTR parent=lock?ParentDir(lock):0;
    struct FileInfoBlock *fib=parent?AllocDosObject(DOS_FIB,NULL):NULL;
    int ok=fib && task(lock)==io->journal_handler && SameLock(parent,io->drawer)==LOCK_SAME &&
        Examine(lock,fib) && fib->fib_DirEntryType<0 && fib->fib_Size==HFTX_BYTES;
    BPTR file=ok?consume(&lock):0;
    unsigned char extra;
    ok=file && handle_task(file)==io->journal_handler &&
       Read(file,out,HFTX_BYTES)==HFTX_BYTES && Read(file,&extra,1)==0;
    if(file && !Close(file))ok=0;
    if(fib)FreeDosObject(DOS_FIB,fib);
    if(parent)UnLock(parent);
    if(lock)UnLock(lock);
    return ok;
}

/* Reserve a private staging drawer atomically. Publish the final name
 * only after file/volume flush. Rename may not replace an existing name;
 * a found or ambiguous destination is always refused before Rename. */
static int publish_journal(NativeThreadIo *io,const void *encoded) {
    if(!io->lease_live || !component(io->name) || !dos_sync(io->journal_handler))return 0;
    BPTR previous=CurrentDir(io->drawer);
    struct DateStamp ds;
    DateStamp(&ds);
    char stage[48],inner[64];
    BPTR scratch=0,guard=0,file=0;
    int ok=0;
    for(unsigned i=0;i<24u && !scratch;++i) {
        snprintf(stage,sizeof(stage),"dolly-hftx-%08lx-%02x",
                 (unsigned long)((ULONG)ds.ds_Tick^(ULONG)FindTask(NULL)),i);
        scratch=CreateDir((STRPTR)stage);
        if(!scratch && IoErr()!=ERROR_OBJECT_EXISTS)goto done;
    }
    if(!scratch || task(scratch)!=io->journal_handler)goto done;
    CurrentDir(scratch);
    file=Open((STRPTR)"journal",MODE_NEWFILE);
    ok=file && handle_task(file)==io->journal_handler &&
       Write(file,(APTR)encoded,HFTX_BYTES)==HFTX_BYTES && Flush(file);
    if(file && !Close(file))ok=0;
    file=0;
    CurrentDir(io->drawer);
    if(!ok || !dos_sync(io->journal_handler)) {ok=0;goto done;}
    /* Re-resolve final name only in the held drawer, never via a path
     * provided by the requester; must not overwrite a restore point. */
    guard=Lock((STRPTR)io->name,ACCESS_READ);
    if(guard || IoErr()!=ERROR_OBJECT_NOT_FOUND) {ok=0;goto done;}
    snprintf(inner,sizeof(inner),"%s/journal",stage);
    /* Release scratch's lock only after closing its file. Holding a
     * directory lock does not block a normal child rename on FFS. */
    ok=Rename((STRPTR)inner,(STRPTR)io->name)!=0;
    if(ok)io->result->journal_published=1;
    if(!ok || !dos_sync(io->journal_handler))ok=0;
done:
    if(guard)UnLock(guard);
    if(scratch) {
        CurrentDir(scratch);
        (void)DeleteFile((STRPTR)"journal");
        CurrentDir(io->drawer);
        UnLock(scratch);
        (void)DeleteFile((STRPTR)stage);
    }
    CurrentDir(previous);
    return ok;
}
static int lease_alive(void *opaque) {
    NativeThreadIo *io=opaque;
    return io->lease_live && io->file && handle_task(io->file)==io->target_handler &&
        io->drawer && task(io->drawer)==io->journal_handler;
}
static int write_sector(void *opaque,uint64_t off,const void *data) {
    NativeThreadIo *io=opaque;
    if(!lease_alive(io) || off%SECTOR || off>io->bytes-SECTOR || off>INT32_MAX)return 0;
    io->reader->position_known=0;
    if(Seek(io->file,(LONG)off,OFFSET_BEGINNING)==-1)return 0;
    io->result->write_attempted=1;
    return Write(io->file,(APTR)data,SECTOR)==SECTOR && Flush(io->file) && dos_sync(io->target_handler);
}

int dolly_amiga_hfs_thread_preview(BPTR target,BPTR drawer,const char *name,
    DollyHfsThreadJournal *reviewed,int restore,DollyAmigaHfsThreadResult *out) {
    if(!out)return 0;
    memset(out,0,sizeof(*out));out->replay=DOLLY_HFS_THREAD_REFUSED;
    DollyAmigaHfs hfs={0};
    DollyAmigaDiagnosticFile reader={0};
    DollyBlockSource *source=NULL;
    uint64_t length=0;
    BPTR lock=target?DupLock(target):0;
    BPTR file=consume(&lock);
    unsigned char *encoded=NULL;
    int ok=0;
    const char *why="Could not open the detached Classic HFS FileDisk.";
    if(!reviewed || !file || dolly_amiga_diagnostic_open(&reader,file,&source,&length)!=DOLLY_BLOCK_OK)
        goto done;
    if(restore) {
        NativeThreadIo io={.drawer=drawer,.journal_handler=task(drawer),.name=name};
        encoded=malloc(HFTX_BYTES);
        why="Select a valid HFS restore file on a separate non-RAM volume.";
        if(!encoded || !separate(target,drawer) || !load_journal(&io,encoded,HFTX_BYTES))goto done;
        DollyHfsPluginThreadRequest req={.journal=reviewed,.encoded=encoded,.encoded_bytes=HFTX_BYTES};
        why=dolly_amiga_hfs_thread(&hfs,DOLLY_HFS_OP_THREAD_DECODE,&req);
        if(why){message(out,why);goto cleanup;}
    }
    DollyHfsPluginThreadRequest req={.source=source,.journal=reviewed};
    why=dolly_amiga_hfs_thread(&hfs,restore?DOLLY_HFS_OP_THREAD_ADMIT:DOLLY_HFS_OP_THREAD_PREPARE,&req);
    out->applied=req.mask;
    ok=!why;
    message(out,why);
    goto cleanup;
done:
    message(out,why);
cleanup:
    free(encoded);
    dolly_amiga_hfs_close(&hfs);
    dolly_block_close(source);
    dolly_amiga_diagnostic_dispose(&reader);
    if(file)Close(file);
    if(lock)UnLock(lock);
    return ok;
}

int dolly_amiga_hfs_thread_apply(BPTR *slot,BPTR drawer,const char *name,
    const DollyHfsThreadJournal *reviewed,int restore,int undo,DollyAmigaHfsThreadResult *out) {
    if(!out)return 0;
    memset(out,0,sizeof(*out));out->replay=DOLLY_HFS_THREAD_REFUSED;
    BPTR parent=0,file=0;
    struct FileInfoBlock *fib=NULL;
    struct MsgPort *handler=NULL;
    DollyAmigaDiagnosticFile reader={0};
    DollyAmigaHfs hfs={0};
    DollyBlockSource *source=NULL;
    unsigned char *encoded=NULL;
    uint64_t bytes=0;
    int exclusive=0;
    DollyHfsPluginThreadRequest req={0};
    const char *why="Choose a new restore file on a separate non-RAM volume.";
    if(!slot || !*slot || !reviewed || !component(name) || (!restore && undo) || !separate(*slot,drawer))goto done;
    handler=task(*slot);
    why="Could not record the original detached FileDisk identity.";
    parent=ParentDir(*slot);
    fib=AllocDosObject(DOS_FIB,NULL);
    if(!parent || task(parent)!=handler || !inspect(*slot,fib,1) ||
       (uint64_t)fib->fib_Size!=reviewed->bytes)goto done;
    why="Could not obtain an exclusive FileDisk lock. No bytes were changed.";
    if(ChangeMode(CHANGE_LOCK,*slot,EXCLUSIVE_LOCK))exclusive=1;
    else {
        LONG error=IoErr();
        if(error!=ERROR_INVALID_LOCK && error!=ERROR_ACTION_NOT_KNOWN)goto done;
        UnLock(*slot);*slot=0;
#ifdef DOLLY_HFTX_REOPEN_QA
        dolly_hftx_qa_reopen_gap();
#endif
        *slot=anchored_reopen(parent,fib,handler,ACCESS_WRITE,1);
        if(!*slot)goto done;
        exclusive=1;
    }
    file=consume(slot);
    why="Could not reopen and verify the exclusively locked FileDisk.";
    if(!file || handle_task(file)!=handler || !dos_sync(handler) ||
       dolly_amiga_diagnostic_open(&reader,file,&source,&bytes)!=DOLLY_BLOCK_OK || bytes!=reviewed->bytes)goto done;
    DollyHfsThreadJournal *j=(DollyHfsThreadJournal *)reviewed; /* plugin only reads it for these actions */
    req=(DollyHfsPluginThreadRequest){.source=source,.journal=j};
    why=dolly_amiga_hfs_thread(&hfs,DOLLY_HFS_OP_THREAD_ADMIT,&req);
    if(why)goto done;
    NativeThreadIo io={.reader=&reader,.file=file,.drawer=drawer,.target_handler=handler,
        .journal_handler=task(drawer),.name=name,.bytes=bytes,.lease_live=1,.result=out};
    if(!restore) {
        why="The FileDisk changed after review; do not create a restore file for this state.";
        if(req.mask)goto done;
        why="Could not allocate an HFS journal buffer.";
        encoded=malloc(HFTX_BYTES);
        if(!encoded)goto done;
        req.encoded=encoded;req.encoded_bytes=HFTX_BYTES;
        why=dolly_amiga_hfs_thread(&hfs,DOLLY_HFS_OP_THREAD_ENCODE,&req);
        if(why)goto done;
        why="Could not publish and flush a new restore file. No FileDisk bytes were written.";
        if(!publish_journal(&io,encoded))goto done;
    } else if(!dos_sync(io.journal_handler)) {
        why="The restore file volume could not be flushed. No FileDisk bytes were written.";
        goto done;
    }
    const DollyHfsThreadIo callbacks={&io,lease_alive,load_journal,write_sector};
    req.io=&callbacks;req.undo=undo;
    why=dolly_amiga_hfs_thread(&hfs,DOLLY_HFS_OP_THREAD_REPLAY,&req);
    io.lease_live=0;
    out->replay=req.replay;
done:
    message(out,why);
    dolly_amiga_hfs_close(&hfs);
    dolly_block_close(source);
    dolly_amiga_diagnostic_dispose(&reader);
    if(file && !Close(file) && !why) {
        out->replay=DOLLY_HFS_THREAD_UNVERIFIED;
        message(out,"The FileDisk did not close cleanly. Keep the external restore file.");
    }
    if(exclusive && slot && *slot) {UnLock(*slot);*slot=0;}
    if(slot && !*slot && parent && fib) {
        /* Some handlers update DateStamp when an exclusive file handle
         * is closed even when no data write was submitted. Date remains
         * mandatory before opening for write, and when recovering a lock
         * after a failed acquisition. Read-only restoration after a
         * consumed handle still binds parent, handler, name, key and size. */
        *slot=anchored_reopen(parent,fib,handler,ACCESS_READ,!file);
        if(!*slot) {
            if(!out->error[0])message(out,"The FileDisk was verified; reselect it before further work.");
            else {
                size_t used=strlen(out->error);
                snprintf(out->error+used,sizeof(out->error)-used," Reselect the FileDisk.");
            }
        }
    }
    if(parent)UnLock(parent);
    if(fib)FreeDosObject(DOS_FIB,fib);
    free(encoded);
    return out->replay==DOLLY_HFS_THREAD_DONE;
}
