#pragma once
#include <stdint.h>
#include <stdio.h>

namespace pixels {
enum class Pass { clear, rgb, gbr, texture, scene };
constexpr const char *label(Pass pass){
    return pass==Pass::clear?"transfer-clear":pass==Pass::rgb?"triangle-rgb":pass==Pass::gbr?"triangle-gbr":pass==Pass::texture?"texture":"scene";
}
struct Sample { uint8_t x,y; bool inside; };
// Thirty-seconds of the viewport, well clear of triangle edges. Odd extents
// and reads from the four corners help catch a stale pitch or inverted Y.
constexpr Sample samples[]={
    {0,0,false},{32,0,false},{0,32,false},{32,32,false},
    {4,16,false},{27,16,false},{24,23,false},
    {8,7,true},{24,7,true},{16,7,true},{12,13,true},{20,13,true},
    {16,13,true},{14,19,true},{18,19,true},{16,24,true},
};
constexpr uint32_t coordinate(uint32_t unit,uint32_t extent){
    return unit==32?extent-1:unit*extent/32;
}
struct Color {int r,g,b,a;};
// Unique command-side clear for every draw in the run, including the second
// process. Keep tag zero for the standalone API tests and legacy reference.
inline Color background(unsigned tag){
    if(!tag)return {26,51,77,255};
    return {int(13+tag*5),int(17+(tag*31)%191),int(23+(tag*43)%193),255};
}
inline Color expected(Pass pass,bool inside,uint32_t w,uint32_t h,uint32_t x,uint32_t y,unsigned tag=0){
    if(pass==Pass::clear)return {191,64,128,255};
    if(pass==Pass::scene){
        // Invert the two projective transforms at this one sample. The base
        // map is a linear gradient. Level one of the detail map is constant.
        auto c=background(tag);
        const double px=(2*x+1.)/w-1.,py=(2*y+1.)/h-1.;
        for(int layer=0;layer<2;++layer){
            double a=layer?.70:.94,b=layer?.21:0,tx=layer?.10:-.115,ty=layer?.02:0;
            double X=(px-tx)/(.54-.12*px),Y=(py*(1+.12*X)-ty)/.47;
            double u=.5+.5*(a*X+b*Y)/(a*a+b*b),v=.5+.5*(a*Y-b*X)/(a*a+b*b);
            if(u<0 || v<0 || u>1 || v>1)continue;
            double alpha=layer?.5:1.;
            auto mix=[&](double f,int prev){return int(.5+alpha*f+(1-alpha)*prev);};
            c={mix(160*(layer?.95:.35),c.r),mix((50+100*u)*(layer?.65:1.),c.g),
               mix((220-90*v)*(layer?1.:.5),c.b),255};
        }
        return c;
    }
    if(!inside)return background(tag);
    // Barycentrics at the actual pixel center. The three gl_Position.w
    // values are all 1, so these weights also give the RGB intensities.
    const double blue=((y+0.5)/h-0.125)/0.75;
    const double green=((x+0.5)/w-0.125)/0.75-blue*0.5;
    const double red=1.0-green-blue;
    const int r=int(red*255+0.5),g=int(green*255+0.5),b=int(blue*255+0.5);
    if(pass==Pass::texture){
        const auto texel=[](int i,int j){
            i=i<0?0:i>15?15:i;
            j=j<0?0:j>15?15:j;
            return (i+j)%2?220:36;
        };
        const double u=green*16,v=blue*16;
        int sample=texel(int(u),int(v));
        if(x>=w/2){
            const int i=int(u+.5)-1,j=int(v+.5)-1;
            const double a=u-.5-i,k=v-.5-j;
            sample=int(.5+(1-k)*((1-a)*texel(i,j)+a*texel(i+1,j))+
                              k*((1-a)*texel(i,j+1)+a*texel(i+1,j+1)));
        }
        return {g,sample,252-sample,255};
    }
    return pass==Pass::rgb?Color{r,g,b,255}:Color{g,b,r,255};
}
inline bool verify(Pass pass,const uint8_t *data,uint32_t w,uint32_t h,bool verbose=true,unsigned tag=0){
    unsigned bad=0;
    for(const auto &s:samples){
        const auto x=coordinate(s.x,w),y=coordinate(s.y,h);
        const auto *v=data+4*(y*w+x);
        const auto ref=expected(pass,s.inside,w,h,x,y,tag);
        const auto close=[](int a,int b){return a-b>=-2 && a-b<=2;};
        if(!close(v[0],ref.r)||!close(v[1],ref.g)||!close(v[2],ref.b)||v[3]!=ref.a){
            ++bad;
            if(verbose)
                printf("vk.pixel pass=%s x=%u y=%u got=%u,%u,%u,%u expected=%d,%d,%d,%d\n",
                    label(pass),x,y,v[0],v[1],v[2],v[3],ref.r,ref.g,ref.b,ref.a);
        }
    }
    if(verbose)printf("vk.readback pass=%s size=%ux%u samples=%zu bad=%u\n",
                       label(pass),w,h,sizeof(samples)/sizeof(samples[0]),bad);
    if(verbose && bad){
        Color ref=pass==Pass::clear?Color{191,64,128,255}:background(tag);
        uint32_t same=0,other=0;
        for(uint32_t j=0;j<w*h;j++){
            const uint8_t *v=data+j*4;
            if(v[0]==data[0] && v[1]==data[1] && v[2]==data[2] && v[3]==data[3])++same;
            auto close=[](int a,int b){return a-b>=-2 && a-b<=2;};
            if(!close(v[0],ref.r)||!close(v[1],ref.g)||!close(v[2],ref.b)||v[3]!=ref.a)++other;
        }
        printf("vk.evidence tag=%u corner=%u,%u,%u,%u reference=%d,%d,%d,%d same_corner=%u non_background=%u total=%u\n",
               tag,data[0],data[1],data[2],data[3],ref.r,ref.g,ref.b,ref.a,same,other,w*h);
    }
    return bad==0;
}
} // namespace pixels
