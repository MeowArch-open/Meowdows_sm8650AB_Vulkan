#pragma once
#include "pixels.h"

// All locations are in thousandths of the client area. A point's membership
// is invariant over the full viewport travel, even if DWM is one frame late.
// Stagger scanlines and both edge distances over the three observations.
namespace geometry {
enum Zone { left, right, inside, outside };
struct Point { unsigned x,y; Zone zone; };
constexpr Point points[][8]={
    {{20,196,left},{980,196,right},{139,393,left},{861,393,right},
     {354,232,inside},{646,232,inside},{500,471,inside},{242,687,outside}},
    {{59,287,left},{941,287,right},{41,500,left},{959,500,right},
     {416,370,inside},{584,370,inside},{500,532,inside},{756,738,outside}},
    {{91,231,left},{909,231,right},{184,558,left},{816,558,right},
     {438,435,inside},{562,435,inside},{500,291,inside},{500,861,outside}},
};
struct Sample { unsigned x,y; Zone zone; };
inline Sample position(Point p,unsigned w,unsigned h){
    return {p.x*w/1000,p.y*h/1000,p.zone};
}
inline bool background(pixels::Color c){
    return c.g>=16 && c.g<=24 && c.r>=6 && c.r<=55 &&
           c.b>=21 && c.b<=71 && c.r+c.b>=72 && c.r+c.b<=81;
}
inline bool matches(Sample p,pixels::Color c,unsigned phase,unsigned w,unsigned h){
    if(p.zone!=inside)return background(c);
    if(phase==8)return c.r>=100 && c.r<=148 && c.g>=35 && c.g<=135 && c.b>=89 && c.b<=170;
    if(phase!=7 && (c.r+c.g+c.b<249 || c.r+c.g+c.b>261))return false;
    const auto pass=(phase&1)?pixels::Pass::gbr:pixels::Pass::rgb;
    const unsigned travel=(18*w+50)/100,margin=(6*h+50)/100;
    const auto at=[&](unsigned x){
        return pixels::expected(pass,true,w-travel,h-2*margin,p.x-x,p.y-margin);
    };
    // Each component varies linearly with the translation, one is constant
    // on the whole scanline. This also detects an inverted or displaced row.
    const auto a=at(0),b=at(travel);
    const auto between=[](int value,int x,int y){
        return value>=(x<y?x:y)-4 && value<=(x>y?x:y)+4;
    };
    if(phase==7)return between(c.r,a.r,b.r) && between(c.g+c.b,252,252);
    return between(c.r,a.r,b.r) && between(c.g,a.g,b.g) && between(c.b,a.b,b.b);
}
} // namespace geometry
