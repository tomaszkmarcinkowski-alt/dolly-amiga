/* Small helpers shared by the read-only walk and core plan validation. */
static inline int valid_checksum(const unsigned char *p,uint32_t words) {
    uint32_t sum=0;
    for(uint32_t i=0;i<words;++i)sum+=word(p,i);
    return sum==0;
}

static inline int ofsffs(uint32_t dos) { return dos>=DOS0 && dos<=DOS0+7u; }

/* A staged image is the only destination for new DOS/2, DOS/4 and DOS/6 bitmap repairs.
 * Keep journal acceptance separate from read-only plan construction. */
static inline int bitmap_repair_type(uint32_t dos) {
    return dos==DOS0 || (ofsffs(dos) && (dos&1u));
}
static inline int bitmap_copy_repair_type(uint32_t dos) {
    return bitmap_repair_type(dos) || dos==DOS0+2u || dos==DOS0+4u || dos==DOS0+6u;
}

static inline void set_word(unsigned char *p,uint32_t index,uint32_t value) {
    for(unsigned i=0;i<4u;++i)p[4u*index+i]=(unsigned char)(value>>(24u-i*8u));
}

static inline void set_sector_checksum(unsigned char *p,unsigned field) {
    uint32_t sum=0;
    for(unsigned i=0;i<128u;++i)if(i!=field)sum+=word(p,i);
    set_word(p,field,0u-sum);
}
