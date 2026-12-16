#include "dolly_amiga_raw_output.h"
#include "dolly_amiga_diagnostic_file.h"
#include "dolly_disk_vet.h"
#include <proto/dos.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int unused_name(const char *name) {
    BPTR lock=Lock((STRPTR)name,ACCESS_READ);
    if(lock) {
        UnLock(lock);
        return 0;
    }
    return IoErr()==ERROR_OBJECT_NOT_FOUND;
}

struct DollyRawOutput {
    BPTR drawer,staging,file;
    uint64_t size,written;
    uint32_t batch;
    int wide,failed,created_file,sector_lease,read_only;
    DollyAmigaDiagnosticFile position;
    char name[256],partial[261],staged_file[267];
    unsigned char readback[];
};

const char *dolly_amiga_raw_output_close(DollyRawOutput **out,int publish) {
    DollyRawOutput *output=*out;
    const char *error=NULL;
    *out=NULL;
    if(!output)return NULL;
    if(publish && (!output->file || output->failed || output->sector_lease || output->written!=output->size ||
         (output->wide && (!Flush(output->file) ||
          !dolly_amiga_file64_extent_is(&output->position,output->size)))))
        error="Cannot verify the exact length of the working image.";
    dolly_amiga_diagnostic_dispose(&output->position);
    if(output->file && !Close(output->file))error="Cannot close the working image.";
    if(output->staging) {
        BPTR previous=CurrentDir(output->drawer);
        if(publish && !error &&
           (output->written!=output->size || !unused_name(output->name) ||
            !Rename((STRPTR)output->staged_file,(STRPTR)output->name)))
            error="Cannot publish the working image. The final name may be in use.";
        if(!publish || error) {
            if(output->created_file && !DeleteFile((STRPTR)output->staged_file))
                error="Incomplete working image remains in its .part drawer.";
        }
        UnLock(output->staging);
        if(!DeleteFile((STRPTR)output->partial) && (!publish || error))
            error="Incomplete working image remains in its .part drawer.";
        CurrentDir(previous);
    }
    if(output->drawer)UnLock(output->drawer);
    free(output);
    return error;
}

static const char *raw_output_open(DollyRawOutput **out,BPTR drawer,const char *name,
                                  uint64_t bytes,uint32_t batch,int allow64,
                                  int *memory_shortage) {
    if(memory_shortage)*memory_shortage=0;
    if(!bytes || !batch || batch>INT32_MAX || (bytes>INT32_MAX && !allow64))
        return "The working image must fit in one file smaller than 2 GiB.";
    if(allow64 && bytes>DOLLY_VET_PFS_COPY_MAX_BYTES)
        return "The PFS repair copy exceeds the supported 8 GiB limit.";
    struct InfoData info={0};
    if(Info(drawer,&info) && info.id_DiskState==ID_WRITE_PROTECTED)
        return "The working image volume is write protected.";
    DollyRawOutput *output=calloc(1,sizeof(*output)+batch);
    if(!output) {
        if(memory_shortage)*memory_shortage=1;
        return "Not enough memory to verify the working image.";
    }
    *out=output;
    output->size=bytes;
    output->batch=batch;
    output->wide=bytes>INT32_MAX;
    strcpy(output->name,name);
    snprintf(output->partial,sizeof(output->partial),"%s.part",name);
    snprintf(output->staged_file,sizeof(output->staged_file),"%s/image",output->partial);
    output->drawer=DupLock(drawer);
    if(!output->drawer)return "Cannot keep the working image drawer open.";
    BPTR previous=CurrentDir(output->drawer);
    if(unused_name(name))output->staging=CreateDir((STRPTR)output->partial);
    if(output->staging) {
        CurrentDir(output->staging);
        if(unused_name("image"))output->file=Open((STRPTR)"image",MODE_READWRITE);
    }
    CurrentDir(previous);
    if(!output->file)return "The working image or its .part drawer already exists or cannot be created.";
    output->created_file=1;
    if(output->wide && dolly_amiga_file64_begin_empty(&output->position,output->file)!=DOLLY_BLOCK_OK) {
        output->failed=1;
        return "The destination file handler cannot verify 64-bit positions and file sizes.";
    }
    return NULL;
}

const char *dolly_amiga_raw_output_open(DollyRawOutput **out,BPTR drawer,const char *name,
                                        uint64_t bytes,uint32_t batch) {
    return raw_output_open(out,drawer,name,bytes,batch,0,NULL);
}

const char *dolly_amiga_raw_output_open_sfs_copy(DollyRawOutput **out,BPTR drawer,
    const char *name,uint64_t bytes,uint32_t batch,int *memory_shortage) {
    return raw_output_open(out,drawer,name,bytes,batch,0,memory_shortage);
}

const char *dolly_amiga_raw_output_open_pfs_copy(DollyRawOutput **out,BPTR drawer,const char *name,
                                                uint64_t bytes,uint32_t batch) {
    return raw_output_open(out,drawer,name,bytes,batch,1,NULL);
}

DollyBlockWriteStatus dolly_amiga_raw_output_write(void *context,uint64_t offset,
                                                   const void *data,size_t bytes,int verify) {
    DollyRawOutput *output=context;
    (void)verify;
    if(!output || output->failed || offset!=output->written || !bytes ||
       bytes>output->batch || bytes>output->size-offset)return DOLLY_WRITE_REJECTED;
    LONG chunk=(LONG)bytes;
    if(output->wide && !dolly_amiga_file64_position_is(&output->position,offset)) {
        output->failed=1;return DOLLY_WRITE_VERIFY_FAILED;
    }
    if(Write(output->file,(APTR)data,chunk)!=chunk) {
        output->failed=1;return DOLLY_WRITE_FAILED;
    }
    if(!Flush(output->file)) {
        output->failed=1;return DOLLY_WRITE_FLUSH_FAILED;
    }
    const uint64_t end=offset+bytes;
    if((output->wide ?
       (!dolly_amiga_file64_position_is(&output->position,end) ||
        !dolly_amiga_file64_seek(&output->position,offset)) :
       Seek(output->file,-chunk,OFFSET_CURRENT)==-1) ||
       Read(output->file,output->readback,chunk)!=chunk || memcmp(data,output->readback,bytes) ||
       (output->wide && !dolly_amiga_file64_position_is(&output->position,end))) {
        output->failed=1;return DOLLY_WRITE_VERIFY_FAILED;
    }
    output->written=end;
    return DOLLY_WRITE_VERIFIED;
}

DollyBlockReadResult dolly_amiga_raw_output_read(void *context,uint64_t offset,
                                                void *buffer,size_t bytes) {
    DollyRawOutput *output=context;
    if(!output || output->failed || output->written!=output->size ||
       offset>output->written || bytes>INT32_MAX || bytes>output->written-offset)
        return (DollyBlockReadResult){DOLLY_BLOCK_ERANGE,0};
    if(output->wide ?
       (!dolly_amiga_file64_position_is(&output->position,offset) &&
        !dolly_amiga_file64_seek(&output->position,offset)) :
       Seek(output->file,(LONG)offset,OFFSET_BEGINNING)==-1) {
        output->failed=1;return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
    }
    const LONG read=Read(output->file,buffer,(LONG)bytes);
    if(read<0 || (size_t)read>bytes ||
       (output->wide && !dolly_amiga_file64_position_is(&output->position,offset+(uint64_t)read))) {
        output->failed=1;return (DollyBlockReadResult){DOLLY_BLOCK_EIO,0};
    }
    if((size_t)read!=bytes)output->failed=1;
    return (DollyBlockReadResult){(size_t)read==bytes?DOLLY_BLOCK_OK:DOLLY_BLOCK_ESHORT,
                                  (size_t)read};
}


/* Only a newly created, completely staged image can obtain this lease.
 * No open-existing API and no controller/partition I/O is involved. */
int dolly_amiga_raw_output_sector_lease(DollyRawOutput *out) {
    if(!out || out->wide || out->failed || out->read_only || out->sector_lease ||
       !out->file || !out->created_file || !out->staging ||
       out->written!=out->size || out->size%512u)return 0;
    /* Lock a fresh staging file, not any user-selected existing image.
     * The transaction re-proves all of its bytes through the new handle. */
    const int flushed=Flush(out->file)!=0;
    const int closed=Close(out->file)!=0;
    out->file=0;
    if(!flushed || !closed){out->failed=1;return 0;}
    const BPTR initial=CurrentDir(out->staging);
    const BPTR lock=Lock((STRPTR)"image",ACCESS_WRITE);
    if(lock) {
        out->file=OpenFromLock(lock);
        if(!out->file)UnLock(lock);
    }
    const BPTR competing=out->file?Lock((STRPTR)"image",ACCESS_READ):0;
    const int refused=out->file && !competing && IoErr()==ERROR_OBJECT_IN_USE;
    if(competing)UnLock(competing);
    CurrentDir(initial);
    if(!refused || Seek(out->file,0,OFFSET_END)==-1 ||
       Seek(out->file,0,OFFSET_BEGINNING)!=(LONG)out->size) {
        out->failed=1;return 0;
    }
    out->sector_lease=1;
    return 1;
}

int dolly_amiga_raw_output_sector_idle(void *context) {
    const DollyRawOutput *out=context;
    return out && out->file && out->sector_lease && !out->failed;
}

int dolly_amiga_raw_output_sector_flush(void *context) {
    DollyRawOutput *out=context;
    if(!dolly_amiga_raw_output_sector_idle(out))return 0;
    if(Flush(out->file))return 1;
    out->failed=1;
    return 0;
}

int dolly_amiga_raw_output_sector_read(void *context,uint64_t at,void *data,size_t bytes) {
    return dolly_amiga_raw_output_sector_idle(context) && bytes==512u && !(at%512u) &&
           dolly_amiga_raw_output_read(context,at,data,bytes).status==DOLLY_BLOCK_OK;
}

int dolly_amiga_raw_output_sector_write(void *context,uint64_t at,const void *data,size_t bytes) {
    DollyRawOutput *out=context;
    if(!dolly_amiga_raw_output_sector_idle(out) || bytes!=512u || at%512u ||
       at>out->size || bytes>out->size-at)return 0;
    if(Seek(out->file,(LONG)at,OFFSET_BEGINNING)!=-1 &&
       Write(out->file,(APTR)data,512L)==512L)return 1;
    out->failed=1;
    return 0;
}

int dolly_amiga_raw_output_reopen_readonly(DollyRawOutput *output) {
    if(!output || output->wide || output->failed || !output->file ||
       output->written!=output->size || !output->staging)return 0;
    output->sector_lease=0;output->read_only=1;
    const int flushed=Flush(output->file)!=0;
    const int closed=Close(output->file)!=0;
    output->file=0;
    if(flushed && closed) {
        const BPTR initial=CurrentDir(output->staging);
        output->file=Open((STRPTR)"image",MODE_OLDFILE);
        CurrentDir(initial);
        if(output->file && Seek(output->file,0,OFFSET_END)!=-1 &&
           Seek(output->file,0,OFFSET_BEGINNING)==(LONG)output->size)return 1;
    }
    output->failed=1;
    return 0;
}
