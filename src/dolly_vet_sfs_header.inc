static int sfs_survey_header(const unsigned char *p,uint32_t block,uint32_t sfs2) {
    if(word(p,2)!=block)return 0;
    uint32_t checksum=sfs2?2u:1u;
    for(unsigned i=0;i<128u;++i)checksum+=word(p,i);
    return checksum==0;
}
