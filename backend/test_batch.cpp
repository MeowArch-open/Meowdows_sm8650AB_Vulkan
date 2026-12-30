// Replay the captured B9 shader pair with G280's actual command encoder.
// All addresses below refer to synthetic allocations, never to a live device.
#include "gpu-next/dwm/a750.h"
#include "gpu-next/aperture.h"
#include <cassert>
#include <cstdio>
#include <cstring>
using namespace zorn;
using namespace zorn::desktop;
using namespace zorn::desktop::adreno;
static Scratch recorder;
static U storage[(pm4::stride-pm4::primary)/4];
static Binary binary[2];
static U code[2][8192];
static constexpr U address(U i){return window+0x200000*i;}
static wd::Header buffer(U n){
    return {wd::resourceMagic,n,1,(n+63)&~63u,0,0,wd::bufferData,0,0};
}
static void scene(U w,U h,U visible){
    auto &q=recorder.inputs;
    const U pitch=wd::linearPitch(w,28);
    wd::Header headers[]={
        {wd::resourceMagic,w,h,pitch,28,0,w%16?wd::paddedImage:0,0,0},
        buffer(1024),buffer(1024),buffer(16),buffer(32),buffer(32),
        {wd::resourceMagic,2,2,64,28,0,wd::paddedImage,0,0},
        {wd::resourceMagic,4,4,256,28,2,wd::mipImage,0,0},
        buffer(16),buffer(32),buffer(32)
    };
    Builder b{};
    PassBudget budget{};
    Draw d{};
    d.vs=1;d.ps=2;d.target=1;
    d.width=w;d.height=h;
    d.viewport[2]=float(visible);d.viewport[3]=float(h);d.viewport[5]=1;
    d.scissor={0,0,visible,h};
    d.cull=1;d.topology=4;d.count=6;d.instances=1;d.first=1;
    d.layout.count=2;
    d.layout.list[0]={0,0,2,0,0};
    d.layout.list[1]={0,16,16,0,1};
    d.vertex[0]={2,1024,32,24};
    d.blend={1,5,6,1,2,6,1,15};
    d.size=7;
    for(U n=0;n<2;n++){
        d.index={3,1024,144+16*n,2u<<n};
        d.vertexOffset=-int(n);
        for(U i=0;i<3;i++){
            auto &cb=d.bindings[i];
            cb.binding=i==2?160:i;
            cb.allocation=4+i+n*5;
            cb.bytes=i?32:16;
            cb.range={};
        }
        for(U i=0;i<2;i++){
            auto &s=d.bindings[3+i];
            s.binding=176+i;
            s.sampler={0x15,3,3,3,0,0,1u<<16};
            auto &im=d.bindings[5+i];
            im.binding=192+i;
            im.allocation=7+i;
            im.range={0,0,i?2u:0u};
        }
        assert(append(b,d,recorder.draw,budget)==Added::Ok);
    }
    recorder.list=b.list;
    q.objects=b.list.resources;
    assert(q.objects==11);
    for(U i=0;i<q.objects;i++){
        U handle=b.handles[i];
        assert(handle && handle<=11);
        q.headers[i]=headers+handle-1;
        q.addresses[i]=address(handle);
    }
    assert(validateDraws(recorder.list,q.headers,recorder.draw));
    auto encode=[](){
        return record(recorder,pm4::base+pm4::slotStart+pm4::primary,storage,sizeof(storage)/4);
    };
    memset(storage,0,sizeof storage);
    assert(encode()==pm4::passWords);
    U draws=0,vbs=0,bases=0,mips=0,samplers=0,blends=0,constants=0;
    for(U i=0;i+8<sizeof(storage)/4;i++){
        auto p=storage+i;
        if((p[0]&0xff7f7fff)==0x70380007){
            assert(draws<2 && (p[1]&0xf00)==(draws?0x900:0x500));
            U offset=144+draws*16;
            assert(p[2]==1 && p[3]==6 && p[4]==1 && p[5]==address(3)+offset && !p[6]);
            assert(p[7]==(1024-offset)/(2u<<draws));
            ++draws;
        }
        U reg=p[0]&0xf7ffff7f;
        if(reg==0x40a01003){
            assert(p[1]==address(2)+32 && !p[2] && p[3]==992);
            ++vbs;
        }
        if(reg==0x40a00e02){assert(p[1]==0u-bases && !p[2]);++bases;}
        if(reg==0x40882002){assert(p[1]==(15*128+3) && p[2]!=0);++blends;}
        if((p[0]&0xff7f7fff)==0x70320005 || (p[0]&0xff7f7fff)==0x70340005){
            if((p[1]&0xc000)!=0x8000)continue;
            assert(p[4]==address(4+constants%3+5*(constants/3)));
            assert(p[5]==((constants%3?2u:1u)<<17));++constants;
        }
        if(p[0]==0x0c016880 && p[4]==address(8)){
            assert(p[1]==4+(4<<15) && p[2]==0x20008002);++mips;
        }
        if(p[0]==0x92b && p[1]==0x10000 && p[2]==16)++samplers;
    }
    assert(draws==2 && vbs==2 && bases==2 && blends==2 && constants==6 && mips==2 && samplers==4);
    headers[7].stride=1;
    assert(!encode());
    headers[7].stride=2;
    headers[2]=buffer(176);
    assert(!encode());
    std::printf("PASS G280 PM4 %ux%u visible=%u U16/U32, VB stride, base 0/-1, 6 constants, 4 samplers, mip1, blend, short IB and invalid mip rejected\n",w,h,visible);
}
int main(){
    auto &q=recorder.inputs;
    for(U i=0;i<2;i++){
        auto &v=binary[i];
        assert(fread(&v,sizeof(v),1,stdin)==1 && v.info.bytes && v.info.bytes<=sizeof code[i]);
        assert(fread(code[i],v.info.bytes,1,stdin)==1);
        q.items[i]={i+1,{&v,code[i],v.info.bytes}};
        assert(valid(q.items[i].program,i?Stage::Pixel:Stage::Vertex));
    }
    q.count=2;
    assert(getchar()==EOF);
    scene(173,109,173);
    scene(257,131,257);
    scene(704,512,672);
}
