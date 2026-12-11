#ifndef DOLLY_FFS_EMPTY_HEADER_H
#define DOLLY_FFS_EMPTY_HEADER_H

/* Only the data fields. The caller still verifies the header's type,
 * checksum, identity and directory links. All listed words must be zero. */
static inline int dolly_ffs_empty_data_fields(const unsigned char *header) {
    const unsigned indices[]={2u,4u,81u,126u};
    for(unsigned i=0;i<sizeof(indices)/sizeof(indices[0]);++i) {
        const unsigned char *p=header+4u*indices[i];
        if(p[0] || p[1] || p[2] || p[3])return 0;
    }
    for(unsigned i=6u*4u;i<78u*4u;++i)if(header[i])return 0;
    return 1;
}

#endif
