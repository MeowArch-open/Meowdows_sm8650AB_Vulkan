// Link the production ARM64 backend object to an isolated COM replay entry.
// The shader tokens passed to the COM mocks test bytecode forwarding only.
#include <windows.h>
#include <new>
#include <string.h>
#include "../bridge.h"
namespace std { const nothrow_t nothrow{}; }
void *operator new(size_t n, const std::nothrow_t &) noexcept {
    return HeapAlloc(GetProcessHeap(), 0, n);
}
void operator delete(void *p) noexcept {
    if (p) HeapFree(GetProcessHeap(), 0, p);
}
namespace {
using namespace zrvk;
void require(bool success) { if (!success) ExitProcess(100); }
#ifdef ZORN_WSI
constexpr UINT W = 480, H = 528;
#else
constexpr UINT W = 17, H = 7;
#endif
VkResult paint(Backend *b, Target *t, Pipeline *&p, char variant) {
    const UINT vs[] = {0x43425844, 1}, ps[] = {0x43425844, 2};
    Blob pixel{ps,sizeof(ps)};
    if(variant=='T')pixel.sampledBinding=3;
    Graphics mesh{};
    mesh.inputCount=2;
    mesh.stride[0]=24;
    mesh.attrs[0]={0,0,0,VK_FORMAT_R32G32B32A32_SFLOAT};
    mesh.attrs[1]={1,0,16,VK_FORMAT_R32G32_SFLOAT};
    mesh.blend={VK_TRUE,VK_BLEND_FACTOR_SRC_ALPHA,VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                VK_BLEND_OP_ADD,VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,VK_BLEND_OP_ADD,15};
    VkResult hr = createPipeline(b, {vs, sizeof(vs), variant != 'D' && variant != 'Z'}, pixel, &p,
                                 variant=='Z'?&mesh:nullptr);
    if (hr != VK_SUCCESS) return hr;
    const float rgba[4] = {1, 0.25f, 0, 1};
    if (variant != 'D') {
        hr = clear(b, t, rgba);
        if (hr != VK_SUCCESS) return hr;
        if (variant == 'I') require(idle(b) == VK_SUCCESS);
        if (variant == 'M') require(clear(b, t, rgba) == VK_SUCCESS);
    }
    const VkViewport vp{0, 0, W, H, 0, 1};
    const VkRect2D clip{{1, 2}, {W - 1, H - 2}};
    if(variant=='Z'){
        UINT arena[64]={0x282a};
        Stream *cache[2]{};
        Batch batch{};
        batch.vertices[0]={arena,sizeof(arena),32,cache,1,false};
        batch.constants[0].count=2;
        batch.constants[1].count=1;
        for(UINT i=0;i<2;i++){
            UINT words[]={100+i,200+i,300+i};
            for(UINT k=0;k<3;k++)
                batch.constants[k/2].items[k%2]={words+k,4};
            batch.indices={arena,sizeof(arena),144+16*i,cache+1,1,false};
            batch.indexSize=i?4:2;
            batch.baseVertex=-int(i);
            require(draw(b,t,p,vp,clip,6,1,nullptr,nullptr,&batch)==VK_SUCCESS);
        }
        for(auto s:cache)destroyStream(s);
        return VK_SUCCESS;
    }
    if(variant=='T'){
        Target *tex=nullptr;
        require(createTarget(b,16,16,&tex,false,false,true)==VK_SUCCESS);
        unsigned char rows[16*80];
        memset(rows,0x5a,sizeof(rows));
        require(upload(b,tex,rows,63,{{0,0},{16,8}})==VK_ERROR_INITIALIZATION_FAILED);
        require(upload(b,tex,rows,80,{{0,9},{16,8}})==VK_ERROR_INITIALIZATION_FAILED);
        for(unsigned i=0;i<2;++i)
            require(upload(b,tex,rows+i*640,80,{{0,int(i*8)},{16,8}})==VK_SUCCESS);
        require(draw(b,t,p,vp,clip,3,4)==VK_ERROR_INITIALIZATION_FAILED);
        for(unsigned i=0;i<2;++i){
            VkSamplerCreateInfo si{};
            si.minFilter=si.magFilter=i?VK_FILTER_LINEAR:VK_FILTER_NEAREST;
            si.addressModeU=si.addressModeV=si.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            Sampler *sampler=nullptr;
            require(createSampler(b,si,&sampler)==VK_SUCCESS);
            require(draw(b,t,p,vp,clip,3,4,t,sampler)==VK_ERROR_INITIALIZATION_FAILED);
            const VkRect2D half{{int(i*(W/2)),0},{i?W-W/2:W/2,H}};
            require(draw(b,t,p,vp,half,3,4,tex,sampler)==VK_SUCCESS);
            destroySampler(sampler);
        }
        destroyTarget(b,tex);
        return VK_SUCCESS;
    }
    require(draw(b,t,p,vp,{{0,0},{0,0}},3,0)==VK_SUCCESS);
    require(draw(b,t,p,vp,{{0,0},{~UINT(0),2}},3,0)==VK_ERROR_FEATURE_NOT_PRESENT);
    require(draw(b,t,p,{-1,0,1,1,0,1},clip,3,0)==VK_ERROR_FEATURE_NOT_PRESENT);
    require(draw(b,t,p,vp,clip,3,~UINT(0))==VK_ERROR_FEATURE_NOT_PRESENT);
    if (variant == 'C') return VK_SUCCESS;
    if (variant=='H') require(draw(b,t,p,vp,clip,(1u<<22)+1,0)==VK_ERROR_OUT_OF_DEVICE_MEMORY);
    hr = draw(b,t,p,vp,clip,3,variant=='H'?UINT32_MAX-2:4);
    if (hr != VK_SUCCESS) return hr;
    if (variant == 'I') require(idle(b) == VK_SUCCESS);
    if (variant == 'M') require(draw(b,t,p,vp,clip,3,4) == VK_SUCCESS);
    return VK_SUCCESS;
}
#ifdef ZORN_WSI
int exercise(Backend *b, Target *&t, Pipeline *&p) {
    zrvk::Window *w = nullptr;
    void *hwnd = reinterpret_cast<void *>(0x8888);
    VkResult rc = createWindow(b, hwnd, W, H, &w);
    if (rc != VK_SUCCESS) {
        require(!w);
        return rc;
    }
    Target *next = nullptr;
    rc = createTarget(b, W, H, &t, false, true);
    if (rc == VK_SUCCESS) rc = paint(b, t, p, 'W');
    if (rc == VK_SUCCESS) rc = presentWindow(b, w, t);
    if (rc == VK_SUCCESS) rc = resizeWindow(b, w, W, H); // re-use at same size
    if (rc == VK_SUCCESS) rc = presentWindow(b, w, t);
    if (rc == VK_SUCCESS) rc = resizeWindow(b, w, 672, 384);
    if (rc == VK_SUCCESS) {
        require(presentWindow(b, w, t) == VK_ERROR_OUT_OF_DATE_KHR);
        rc = createTarget(b, 672, 384, &next, false, true);
    }
    if (rc == VK_SUCCESS) rc = presentWindow(b, w, next);
    if (rc == VK_ERROR_DEVICE_LOST) require(idle(b) == VK_ERROR_DEVICE_LOST);
    destroyTarget(b, next);
    destroyWindow(b, w);
    return rc;
}
#else
constexpr UINT pitch = 80;
constexpr size_t span = pitch * (H - 1) + W * 4;
int exercise(Backend *b, Target *&t, Pipeline *&p) {
    VkResult hr = createTarget(b, W, H, &t, true);
    if (hr != VK_SUCCESS) return hr;
    const char variant = GetCommandLineA()[0];
    hr = paint(b, t, p, variant);
    if (hr != VK_SUCCESS) return hr;
    unsigned char result[span + 11];
    memset(result, 0xcd, sizeof(result));
    require(readback(b,t,result,span-1,pitch)==VK_ERROR_INITIALIZATION_FAILED);
    require(readback(b,t,result,span,W*4-1)==VK_ERROR_INITIALIZATION_FAILED);
    require(readback(b,t,result,span,SIZE_MAX)==VK_ERROR_INITIALIZATION_FAILED);
    hr = readback(b,t,result,span,pitch);
    if (hr != VK_SUCCESS) {
        if (hr == VK_ERROR_DEVICE_LOST) require(idle(b) == VK_ERROR_DEVICE_LOST);
        return hr;
    }
    if (variant == 'R') require(readback(b,t,result,span,pitch)==VK_SUCCESS);
    for (size_t i=0; i<sizeof(result); ++i) {
        const auto y=i/pitch, x=i%pitch;
        require(result[i] == (x<W*4 ? 1+3*y+x : 0xcd));
    }
    return idle(b);
}
#endif
}
extern "C" void start() {
    Backend *b = nullptr;
    Identity id{};
    Target *t = nullptr;
    Pipeline *p = nullptr;
    const auto hr = openBackend(&b, &id);
    if (hr != VK_SUCCESS) {
        require(!b && !id.vendor && !id.luid);
        ExitProcess(UINT(hr));
    }
    require(id.vendor == 0x304e525a && id.device == 0x00303832 &&
            id.luid == 0x8012345644455555ull && id.description[0] == 'Z');
    int rc = exercise(b, t, p);
    if (rc == VK_ERROR_DEVICE_LOST) require(idle(b) == VK_ERROR_DEVICE_LOST);
    destroyPipeline(b,p);
    destroyTarget(b,t);
    closeBackend(b);
    ExitProcess(UINT(rc));
}
