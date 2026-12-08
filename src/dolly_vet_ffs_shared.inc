/* Small helpers shared by the read-only walk and core plan validation. */
static inline int valid_checksum(const unsigned char *p,uint32_t words) {
    uint32_t sum=0;
    for(uint32_t i=0;i<words;++i)sum+=word(p,i);
    return sum==0;
}

static inline int ofsffs(uint32_t dos) { return dos>=DOS0 && dos<=DOS0+7u; }

/* The newer FFS variants use the ordinary bitmap representation, but carry
 * additional metadata. Audit follows that metadata; don't reclaim any
 * allocation whose ownership it cannot establish. DOS/2, /4 and /6 are
 * their separate OFS counterparts and are not enabled for repair here. */
static inline int bitmap_repair_type(uint32_t dos) {
    return dos==DOS0 || (ofsffs(dos) && (dos&1u));
}

static inline void set_word(unsigned char *p,uint32_t index,uint32_t value) {
    for(unsigned i=0;i<4u;++i)p[4u*index+i]=(unsigned char)(value>>(24u-i*8u));
}

static inline void set_sector_checksum(unsigned char *p,unsigned field) {
    uint32_t sum=0;
    for(unsigned i=0;i<128u;++i)if(i!=field)sum+=word(p,i);
    set_word(p,field,0u-sum);
}
