static int sfs_export_allocation_matches(Vet *v,const SfsExportPlan *p) {
    const int needs_free=p->evidence==DOLLY_VET_SFS_HISTORICAL;
    unsigned char bitmap[512];
    uint32_t cached=UINT32_MAX;
    for(unsigned n=0;n<p->runs;++n) {
        const uint32_t last=p->range[n].first+p->range[n].blocks;
        for(uint32_t pos=p->range[n].first;pos<last;) {
            const uint32_t page=pos/SFS_SURVEY_MAP_BITS;
            uint32_t bit=pos%SFS_SURVEY_MAP_BITS;
            uint32_t count=SFS_SURVEY_MAP_BITS-bit;
            if(count>last-pos)count=last-pos;
            if(cached!=page) {
                const uint32_t b=p->bitmap+page;
                if(!read_block(v,b,bitmap) || word(bitmap,0)!=UINT32_C(0x42544d50) ||
                   !sfs_survey_header(bitmap,b,v->layout.dos_type==UINT32_C(0x53465302)))return 0;
                cached=page;
            }
            const uint32_t end=bit+count;
            for(;bit<end;++bit)
                if(((bitmap[12u+bit/8u]&(128u>>(bit%8u)))!=0)!=needs_free)return 0;
            pos+=count;
        }
    }
    return 1;
}
