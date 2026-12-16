#ifndef TEST_RAW_DOS_PROTO_H
#define TEST_RAW_DOS_PROTO_H
#include <dos/dos.h>
BPTR Lock(STRPTR,LONG);
void UnLock(BPTR);
BPTR DupLock(BPTR);
BPTR CreateDir(STRPTR);
BPTR CurrentDir(BPTR);
BPTR Open(STRPTR,LONG);
LONG IoErr(void);
LONG Info(BPTR,struct InfoData *);
LONG Close(BPTR);
LONG DeleteFile(STRPTR);
LONG Rename(STRPTR,STRPTR);
LONG Flush(BPTR);
BPTR OpenFromLock(BPTR);
LONG Write(BPTR,APTR,LONG);
LONG Read(BPTR,APTR,LONG);
LONG Seek(BPTR,LONG,LONG);
#endif
