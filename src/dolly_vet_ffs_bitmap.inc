/* Bitmap page access used by the traversal and by history classification. */
static int load_page(Vet *v,uint32_t i) {
    if(v->cached_page==i)return 1;
    if(!read_block(v,v->pages[i],v->bitmap))return 0;
    if(!valid_checksum(v->bitmap,v->words)) {
        emit(v,DOLLY_VET_ISSUE,v->pages[i],"Invalid allocation bitmap checksum.");
        return 0;
    }
    v->cached_page=i;
    return 1;
}
