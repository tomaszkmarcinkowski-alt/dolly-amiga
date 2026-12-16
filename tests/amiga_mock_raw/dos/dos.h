#ifndef TEST_RAW_DOS_H
#define TEST_RAW_DOS_H
#include <stdint.h>
typedef uint32_t BPTR;
typedef int32_t LONG;
typedef char *STRPTR;
typedef void *APTR;
struct InfoData { LONG id_DiskState; };
enum { ACCESS_READ=1, MODE_READWRITE, MODE_OLDFILE, OFFSET_BEGINNING, OFFSET_CURRENT, OFFSET_END,
       ERROR_OBJECT_NOT_FOUND, ID_WRITE_PROTECTED, ACCESS_WRITE, ERROR_OBJECT_IN_USE };
#endif
