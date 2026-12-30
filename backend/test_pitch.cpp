// Replay G280's CPU-side packet builder on the host. The addresses are numeric
// inputs only. No GPU is mapped and this program never consumes pixel data.
#include "src/dwm/batch.h"
#include "src/display/attachment.h"
#include "src/display/hardware.h"
#include <cstdio>
#include <cstdlib>
using namespace zorn;

static unsigned width, height;
static U storage[pm4::arenaBytes / 4];
static pm4::Program program{};
static unsigned total, padded, compressed, clipped;
#define REQUIRE(x) do { if (!(x)) { std::fprintf(stderr, "%ux%u line %u %s\n", width, height, \
                            __LINE__, #x); std::exit(1); } } while (false)

static void check(U w, U h) {
    width = w;
    height = h;
    constexpr U dst = window, src = window + (32u << 20);
    constexpr U location = pm4::slotStart + pm4::primary;
    const U pitch = ((w + 15) / 16) * 64, tiled = ((w + 63) / 64) * 256;
    const U corner = ((h - 1) << 16) | (w - 1);
    wd::Header image{wd::resourceMagic,w,h,pitch,28,1,w % 16 ? wd::paddedImage : 0,0,0};
    wd::Header primary{wd::resourceMagic,w,h,pitch,28,1,wd::primaryImage,0,0};
    if (!wd::renderOnly(image)) image.stride = 0;
    if (!wd::renderOnly(primary)) primary.stride = 0;
    desktop::List list{};
    list.magic = desktop::api;
    list.operations = 1;
    list.resources = 2;
    list.ops[0] = {Kind::Copy,0,layer,{0,0,w,h},0,0,0};
    const wd::Header *headers[] = {&primary, &image};
    REQUIRE(desktop::validTransfers(list, headers));
    if (w % 16) {
        ++padded;
        image.pitch = w * 4;
        REQUIRE(!desktop::validTransfers(list, headers));
        image.pitch = pitch;
    }
    auto main = storage + location / 4;
    auto ib = main + 1024;
    REQUIRE(pm4::graphicsPass(main, pm4::base + location, src, pitch, w,h,
                              pm4::passHead + 1, 28));
    REQUIRE(main[205] == corner && main[208] == corner && ib[5] == corner);
    REQUIRE(ib[39] == 0x30 && ib[16] == pitch/64 && ib[40] == pitch/64);
    if (image.stride) {
        ++compressed;
        REQUIRE(g266::renderTarget(ib, pm4::passHead, {src,wd::backingPages(image)*4096,w,h},
                                   false, src, 28));
        REQUIRE(ib[39] == 0xb30 && ib[16] == tiled/64 && ib[40] == tiled/64);
    }
    pm4::Inputs input{};
    input.rgbaMask = 1;
    input.sizes[0] = {w,h,pitch};
    const Op clear{Kind::Fill,0,0,{0,0,w,h},0,0,0xff224466};
    const U n = pm4::encodeSurface(program,0,src,input,&clear,1);
    REQUIRE(n == pm4::passWords);
    auto nested = storage + (pm4::slotStart+pm4::secondary)/4;
    REQUIRE(nested[12]==0x30 && nested[13]==pitch/64 && main[205]==corner);
    if (image.stride) {
        U copies = 0;
        REQUIRE(g266::rewrite(program,0,n,src,input,&clear,1,1,copies)==n);
        REQUIRE(!copies && nested[12]==0xb30 && nested[13]==tiled/64);
    }
    input.count = 1;
    input.rgbaMask = 3;
    input.sizes[1] = input.sizes[0];
    input.addresses[0] = src;
    const U k = pm4::encodeSurface(program,0,dst,input,list.ops,1);
    REQUIRE(k == 272 && main[249] == (w|(h<<15)));
    REQUIRE(main[248]==0x500030 && main[258]==0x30);
    REQUIRE(main[252]==pitch*8 && main[261]==pitch/64);
    const U mask = primary.stride | (image.stride << 1);
    if (mask) {
        U copies = 0;
        REQUIRE(g266::rewrite(program,0,k,dst,input,list.ops,1,mask,copies)==g266::blitWords);
        REQUIRE(copies==1 && main[203]==corner && main[211]==(w|(h<<15)));
        REQUIRE(main[214]==(image.stride?tiled:pitch)*8);
        REQUIRE(main[223]==(primary.stride?tiled:pitch)/64);
    }
    // G281S private RT is tile-aligned and the actual DXGI primary is
    // HWND-sized. Check the cropped transfer, including both flag planes.
    const U srcW=tiled/4;
    if (srcW!=w) {
        image={wd::resourceMagic,srcW,h,tiled,28,1,0,0,0};
        if(!wd::renderOnly(image))image.stride=0;
        REQUIRE(desktop::validTransfers(list,headers));
        input.sizes[1]={srcW,h,tiled};
        U words=pm4::encodeSurface(program,0,dst,input,list.ops,1);
        REQUIRE(words==272 && main[249]==(srcW|(h<<15)));
        REQUIRE(main[252]==tiled*8 && main[261]==pitch/64);
        U flags=primary.stride|(image.stride<<1);
        if(flags){
            U copies=0;
            REQUIRE(g266::rewrite(program,0,words,dst,input,list.ops,1,flags,copies)==g266::blitWords);
            REQUIRE(copies==1 && main[203]==corner && main[206]==((w-1)<<8));
            REQUIRE(main[211]==(srcW|(h<<15)) && main[214]==tiled*8);
            REQUIRE(main[223]==(primary.stride?tiled:pitch)/64);
            if(image.stride) REQUIRE(main[212]==src+g266::tiled(srcW,h).meta);
            if(primary.stride) REQUIRE(main[221]==dst+g266::tiled(w,h).meta);
        }
        ++clipped;
    }
    // G281U: same private RT, sampled-only primary. Reuse the real
    // G280 transfer validator, packet writer and UBWC rewrite.
    primary.stride = 0;
    REQUIRE(wd::validHeader(primary) && !wd::renderOnly(primary));
    REQUIRE(desktop::validTransfers(list,headers));
    const U words = pm4::encodeSurface(program,0,dst,input,list.ops,1);
    REQUIRE(words==272 && main[261]==pitch/64);
    if(image.stride){
        U copies=0;
        REQUIRE(g266::rewrite(program,0,words,dst,input,list.ops,1,2,copies)==g266::blitWords);
        REQUIRE(copies==1 && main[203]==corner && main[206]==((w-1)<<8));
        REQUIRE(main[211]==(srcW|(h<<15)) && main[214]==tiled*8);
        REQUIRE(main[212]==src+g266::tiled(srcW,h).meta && main[216]==src);
        REQUIRE(main[220]==0x30 && main[221]==dst && main[223]==pitch/64);
        REQUIRE(main[227]==0);
    }
    ++total;
}

// Candidate overlay with the phone's G281T HWND position. Check the
// exact register stream for the uncompressed output of the GPU blit.
static void scan(U w,U h,U x,U y) {
    using namespace g266;
    width=w; height=h;
    constexpr U base=0x20000000;
    constexpr Box desk{0,0,panelW,panelH};
    constexpr Surface tile=tiled(panelW,panelH);
    const U pitch=wd::linearPitch(w,28);
    Frame f{};
    f.count=2; f.hz=120;
    f.view[0]={{Format::BGRA,panelW,panelH,tile.pitch,tile.bytes,0,true,Matrix::Rgb},
               desk,desk,Rotation::R0,false};
    f.view[1]={{Format::RGBA,w,h,pitch,roundTo(pitch*h,4096),0,false,Matrix::Rgb},
               {0,0,w,h},{x,y,w,h},Rotation::R0,false};
    Plan p{};
    REQUIRE(allocate(f,All,p)==Reject::None && p.count==3 && p.pipe[2].layer==1);
    U regs[2048]{};
    auto emit=[&](U reg,U value){ REQUIRE(reg<sizeof(regs)); regs[reg/4]=value; };
    source(emit,f.view[1],p.pipe[2],base);
    REQUIRE(regs[0]==pair(w,h) && regs[2]==0 && regs[3]==pair(w,h) && regs[4]==pair(x,y));
    REQUIRE(regs[5]==base && !regs[7] && regs[9]==pitch && !regs[10]);
    REQUIRE(regs[12]==0x237ff && regs[13]==0x3010002 && regs[14]==0x80000000);
    REQUIRE(regs[0x134/4]==9);
}

int main() {
    scan(640,420,400,1377);
    scan(480,528,480,1323);
    scan(704,400,368,1387);
    scan(512,480,464,1347);
    scan(672,384,384,1395);
    scan(480,528,112,1323);
    scan(512,528,464,1323);
    scan(704,512,368,1331);
    scan(672,512,384,1331);
    std::puts("PASS G280 planner, linear scan DMA registers and crops at 9 phone positions");
    REQUIRE(pm4::initialize(program, storage, 1440,3200));
    const U sizes[][2] = {{640,420},{480,528},{704,400},{512,480},{672,384},
                          {512,528},{704,512},{672,512},{257,131},{173,109},{1279,719},{1440,3200},{1919,3200},{1920,3200}};
    for (const auto &size:sizes) check(size[0],size[1]);
    for (U w=1; w<=1920; ++w) check(w,421);
    std::printf("PASS G280 RGBA8 RB draw, clear, R2D tiled and linear destinations %u sizes, %u padded, %u UBWC, %u cropped\n",
                total,padded,compressed,clipped);
}
