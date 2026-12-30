#pragma once
// Host-only sensitivity checks on copies of GPU readback. No extra copies
// are compiled into the Windows client.
#include <vector>
#include <cstring>
#include <cassert>

namespace pixels {
inline void negatives(Pass pass,const uint8_t *gpu,uint32_t w,uint32_t h,unsigned tag=0){
    std::vector<uint8_t> temp(gpu,gpu+size_t(w)*h*4);
    const Pass alternatives[]={Pass::clear,Pass::rgb,Pass::gbr,Pass::texture,Pass::scene};
    for(auto other:alternatives)
        if(pass!=other)assert(!verify(other,gpu,w,h,false,tag));
    for(const auto &s:samples){
        const auto x=coordinate(s.x,w),y=coordinate(s.y,h);
        for(uint32_t ch=0;ch<4;++ch){
            auto &b=temp[(size_t(y)*w+x)*4+ch];
            b^=128;
            assert(!verify(pass,temp.data(),w,h,false,tag));
            b^=128;
        }
    }
    if(pass!=Pass::clear){
        for(uint32_t y=0;y<h;++y)
            std::memcpy(temp.data()+4*w*y,gpu+4*w*(h-1-y),w*4);
        assert(!verify(pass,temp.data(),w,h,false,tag));
    }
    printf("vk.controls pass=%s %ux%u damaged=64 stale=4 flipped=%d\n",
           label(pass),w,h,int(pass!=Pass::clear));
}
}
