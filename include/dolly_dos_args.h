#ifndef DOLLY_DOS_ARGS_H
#define DOLLY_DOS_ARGS_H

#include <stddef.h>

enum { DOLLY_ARG_REQUIRED=1u, DOLLY_ARG_KEYWORD=2u, DOLLY_ARG_SWITCH=4u };

typedef struct DollyDosArg {
    const char *name;
    unsigned flags;
} DollyDosArg;

int dolly_dos_equal(const char *,const char *);
int dolly_dos_is_help(int argc,char **argv); /* just ? or --help */
int dolly_dos_has_keywords(int argc,char **argv,const DollyDosArg *,size_t);

/* argv is the arguments only (no executable or verb). A switch sets its
 * slot to a non-NULL value. All value pointers borrow the caller's argv. */
const char *dolly_dos_parse(int argc,char **argv,const DollyDosArg *,size_t,
                            const char **values);
#endif
