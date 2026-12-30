// Host-only analytic controls for the sparse desktop checks. Compute just
// the selected colors, never a framebuffer or any part of presentation.
#include <cassert>
#include <initializer_list>
#include "geometry.h"

using pixels::Color;
static Color triangle(unsigned phase,int w,int h,int shift,int x,int y){
    const int margin=(6*h+50)/100;
    const double width=w-(18*w+50)/100;
    const double height=h-2*margin;
    const double b=(y+.5-margin-.125*height)/(.75*height);
    const double delta=(x+.5-shift-.5*width)/(.75*width);
    const double r=(1-b)*.5-delta,g=(1-b)*.5+delta;
    if(r<0 || g<0 || b<0)return {31,20,46,255};
    const auto channel=[](double f){return int(255*f+.5);};
    if(phase%2)return {channel(g),channel(b),channel(r),255};
    return {channel(r),channel(g),channel(b),255};
}

int main(){
    const int sizes[][2]={{640,420},{480,528},{704,400},{512,480},{672,384},{512,528},{64,64},{173,109}};
    unsigned checked=0,poses=0;
    for(const auto &size:sizes){
        const int w=size[0],h=size[1];
        for(int shift=0;shift<=(18*w+50)/100;++shift){
            for(unsigned phase:{0u,1u}){
                ++poses;
                for(auto &probe:geometry::points){
                    for(auto point:probe){
                        const auto p=geometry::position(point,w,h);
                        const auto value=triangle(phase,w,h,shift,int(p.x),int(p.y));
                        assert(geometry::matches(p,value,phase,w,h));
                        assert(!geometry::matches(p,{0,0,0,255},phase,w,h));
                        ++checked;
                    }
                }
            }
        }
    }
    // Any texel mix keeps the sum of the two sampled channels at 252.
    // The red channel still follows the translation across the whole viewport.
    for(int shift=0;shift<=127;++shift){
        ++poses;
        for(auto &probe:geometry::points)for(auto point:probe){
            const auto p=geometry::position(point,704,512);
            auto c=triangle(7,704,512,shift,int(p.x),int(p.y));
            if(p.zone==geometry::inside){
                const int texel=p.x<352?(shift%2?36:220):36+shift;
                c.g=texel;c.b=252-texel;
            }
            assert(geometry::matches(p,c,7,704,512));
            assert(!geometry::matches(p,{0,0,0,255},7,704,512));
            if(p.zone==geometry::inside){
                c.b+=6;
                assert(!geometry::matches(p,c,7,704,512));
            }
            ++checked;
        }
    }
    constexpr int w=480,h=528;
    unsigned wrapped=0;
    for(int shift=0;shift<=86;++shift){
        bool left=false,right=false,pitch=false,stripe=false;
        for(auto &probe:geometry::points){
            unsigned missing=0;
            for(auto point:probe){
                const auto p=geometry::position(point,w,h);
                const int x=int(p.x),y=int(p.y);
                const auto wrong=[&](Color c){return !geometry::matches(p,c,1,w,h);};
                if(p.zone==geometry::left && wrong(triangle(1,w,h,shift,x+w/2,y)))left=true;
                if(p.zone==geometry::right && wrong(triangle(1,w,h,shift,x-w/2,y)))right=true;
                const int offset=(y*512+x)%(w*h);
                if(wrong(triangle(1,w,h,shift,offset%w,offset/w)))pitch=true;
                if(y>=192 && y<208 && wrong({255,0,255,255}))stripe=true;
                if(wrong({31,20,46,255}))++missing;
            }
            assert(missing==3);
        }
        assert(left && right && pitch && stripe);
        ++wrapped;
    }
    printf("PASS geometry poses=%u good=%u black=%u size=480x528 "
           "side_copies=%u pitch_512=%u stripe=%u clear_only=%u\n",
           poses,checked,checked,wrapped,wrapped,wrapped,wrapped);
}
