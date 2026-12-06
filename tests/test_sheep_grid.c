#include "dolly_sheep_grid.h"
#include <assert.h>

static unsigned check(int w,int h,int px,int py,unsigned expected) {
    const int gx=px==py?1:2,gy=1;
    DollySheepGrid g=dolly_sheep_grid_fit(w,h,gx,gy,px,py);
    const unsigned count=dolly_sheep_grid_count(g,1000000);
    assert(count==expected && count==(unsigned)(g.rows*g.cols));
    for(int col=0;col<g.cols;++col) {
        int left=dolly_sheep_grid_edge(w,gx,g.cols,col);
        int right=dolly_sheep_grid_edge(w,gx,g.cols,col+1)-gx;
        assert(right-left>=5);
        if(col+1==g.cols)assert(right==w);
    }
    for(int row=0;row<g.rows;++row) {
        int top=dolly_sheep_grid_edge(h,gy,g.rows,row);
        int bottom=dolly_sheep_grid_edge(h,gy,g.rows,row+1)-gy;
        assert(bottom-top>=7);
        if(row+1==g.rows)assert(bottom==h);
    }
    assert(dolly_sheep_grid_count(g,17)==17);
    assert(dolly_sheep_grid_count(g,0)==0);
    assert(dolly_sheep_grid_rank(1000,1000,count)==count);
    return count;
}

int main(void) {
    unsigned larger=check(608,161,1,2,38u*20);
    unsigned smaller=check(508,131,1,2,31u*16);
    assert(larger>smaller && smaller>192);
    check(601,153,1,1,75u*19);
    check(1000,287,2,1,111u*36);
    assert(dolly_sheep_grid_rank(1,17,17)==1);
    assert(dolly_sheep_grid_rank(5,1000,192)==0);
    assert(dolly_sheep_grid_rank(6,1000,192)==1);
    assert(dolly_sheep_grid_rank(UINT64_MAX-1,UINT64_MAX,760)==759);
    assert(dolly_sheep_grid_rank(UINT64_MAX/2,UINT64_MAX,760)==379);
    assert(dolly_sheep_grid_rank(UINT64_MAX/2+1,UINT64_MAX,760)==380);
    return 0;
}
