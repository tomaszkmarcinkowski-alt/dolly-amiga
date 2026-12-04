#include "dolly_dos_args.h"

static unsigned char fold(unsigned char c) {
    return c>='a' && c<='z'?(unsigned char)(c-'a'+'A'):c;
}

static int key_match(const char *arg,const char *name,const char **equals) {
    while(*name && fold((unsigned char)*arg)==fold((unsigned char)*name)){++arg;++name;}
    if(*name || (*arg && *arg!='='))return 0;
    *equals=*arg?arg+1:NULL;
    return 1;
}

int dolly_dos_equal(const char *a,const char *b) {
    while(*a && fold((unsigned char)*a)==fold((unsigned char)*b)){++a;++b;}
    return !*a && !*b;
}

int dolly_dos_is_help(int argc,char **argv) {
    return argc==1 && (dolly_dos_equal(argv[0],"?") || dolly_dos_equal(argv[0],"--help"));
}

static size_t key_index(const char *arg,const DollyDosArg *spec,size_t n,const char **equals) {
    for(size_t i=0;i<n;++i)if(key_match(arg,spec[i].name,equals))return i;
    return n;
}

int dolly_dos_has_keywords(int argc,char **argv,const DollyDosArg *spec,size_t n) {
    for(int i=0;i<argc;++i) {
        const char *equals;
        if(key_index(argv[i],spec,n,&equals)<n)return 1;
    }
    return 0;
}

const char *dolly_dos_parse(int argc,char **argv,const DollyDosArg *spec,size_t n,
                            const char **values) {
    for(size_t i=0;i<n;++i)values[i]=NULL;
    for(int a=0;a<argc;++a) {
        const char *arg=argv[a],*equals=NULL;
        size_t key=key_index(arg,spec,n,&equals);
        if(key<n) {
            if(values[key])return "Keyword supplied more than once.";
            if(spec[key].flags&DOLLY_ARG_SWITCH) {
                if(equals)return "A switch does not take a value.";
                values[key]="1";continue;
            }
            if(!equals) {
                const char *next_equals;
                if(++a>=argc || key_index(argv[a],spec,n,&next_equals)<n)
                    return "Keyword is missing its value.";
                equals=argv[a];
            }
            if(!*equals)return "Empty argument.";
            values[key]=equals;
        }else{
            for(key=0;key<n;++key)
                if(!values[key] && !(spec[key].flags&(DOLLY_ARG_SWITCH|DOLLY_ARG_KEYWORD)))break;
            if(key==n || !*arg || (arg[0]=='-' && arg[1]=='-'))
                return "Unexpected argument.";
            values[key]=arg;
        }
    }
    for(size_t i=0;i<n;++i)if(!values[i] && (spec[i].flags&DOLLY_ARG_REQUIRED))
        return "Required argument is missing.";
    return NULL;
}
