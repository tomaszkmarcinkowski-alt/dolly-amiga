#ifndef DOLLY_SHEEP_GRID_H
#define DOLLY_SHEEP_GRID_H

#include <stdint.h>

typedef struct {
    int width, height, gap_x, gap_y, cols, rows;
} DollySheepGrid;

static inline DollySheepGrid dolly_sheep_grid_fit(
        int width,int height,int gap_x,int gap_y,int pixel_x,int pixel_y) {
    DollySheepGrid grid={width,height,gap_x,gap_y,0,0};
    const int tile_h=7,tile_w_min=pixel_x==pixel_y?5:7;
    int tile_w=(tile_h*pixel_y+pixel_x/2)/pixel_x;
    if(tile_w<tile_w_min)tile_w=tile_w_min;
    if(width<tile_w_min || height<tile_h)return grid;
    grid.cols=(width+gap_x)/(tile_w+gap_x);
    if(!grid.cols)grid.cols=1;
    grid.rows=(height+gap_y)/(tile_h+gap_y);
    return grid;
}

static inline unsigned dolly_sheep_grid_count(DollySheepGrid grid,uint64_t sectors) {
    const unsigned slots=(unsigned)grid.cols*(unsigned)grid.rows;
    return sectors<slots?(unsigned)sectors:slots;
}

/* Rank of a sector in the equal-sized groups, or number of complete tiles
 * when passed a processed-sector count. Avoid overflow on very large media. */
static inline unsigned dolly_sheep_grid_rank(uint64_t position,
                                            uint64_t sectors,unsigned count) {
    if(!sectors || !count)return 0;
    if(position>=sectors)return count;
    if(position<=UINT64_MAX/count)return (unsigned)(position*count/sectors);
    const uint64_t q=sectors/count,r=sectors%count;
    unsigned lo=0,hi=count;
    while(hi-lo>1) {
        const unsigned mid=lo+(hi-lo)/2;
        const uint64_t extra=(uint64_t)mid*r;
        const uint64_t first=q*mid+extra/count+(extra%count!=0);
        if(first<=position)lo=mid;
        else hi=mid;
    }
    return lo;
}

/* Distribute leftover pixels across tiles, not in an asymmetric margin. */
static inline int dolly_sheep_grid_edge(int extent,int gap,int count,int index) {
    return index*(extent-(count-1)*gap)/count+index*gap;
}

#endif
