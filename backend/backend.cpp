// Native Windows queue backend for the zorn G280 ICD. The only path to
// host pixels is an explicit application-requested transfer to a buffer.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#ifdef ZORN_WSI
#include <dxgi1_3.h>
#endif
#include <cstdio>
#include <new>
#include <atomic>
#include <cstring>
#include "../bridge.h"

namespace zrvk {
namespace {
template<class T> struct Com {
    T *ptr = nullptr;
    Com() = default;
    Com(const Com &) = delete;
    Com &operator=(const Com &) = delete;
    ~Com() { if (ptr) ptr->Release(); }
    T *operator->() const { return ptr; }
    explicit operator bool() const { return ptr != nullptr; }
};

constexpr DXGI_FORMAT format = DXGI_FORMAT_R8G8B8A8_UNORM;
constexpr uint64_t luid(LUID id) {
    return uint64_t(uint32_t(id.HighPart)) << 32 | id.LowPart;
}
// Provide the board's verified adapter pair. Never fall back to the first GPU.
#if __has_include("adapter.h")
#include "adapter.h"
#elif defined(MEOW_DXGI_VENDOR) && defined(MEOW_DXGI_DEVICE)
constexpr uint32_t vendor = MEOW_DXGI_VENDOR, deviceId = MEOW_DXGI_DEVICE;
#else
#error Supply a board adapter.h or both MEOW_DXGI_VENDOR and MEOW_DXGI_DEVICE
#endif

VkResult error(HRESULT hr, VkResult fallback = VK_ERROR_INITIALIZATION_FAILED) {
    if (hr == E_OUTOFMEMORY) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET ||
        hr == DXGI_ERROR_DEVICE_HUNG || hr == DXGI_ERROR_DRIVER_INTERNAL_ERROR)
        return VK_ERROR_DEVICE_LOST;
    return fallback;
}
VkResult choose(Com<IDXGIAdapter1> &adapter, Identity &id) {
    Com<IDXGIFactory1> factory;
    HRESULT hr = CreateDXGIFactory1(__uuidof(IDXGIFactory1),
                                    reinterpret_cast<void **>(&factory.ptr));
    if (hr != S_OK || !factory) return error(hr);
    for (UINT i = 0; i < 32; ++i) {
        Com<IDXGIAdapter1> candidate;
        hr = factory->EnumAdapters1(i, &candidate.ptr);
        if (hr == DXGI_ERROR_NOT_FOUND)
            return adapter ? VK_SUCCESS : VK_ERROR_INCOMPATIBLE_DRIVER;
        if (hr != S_OK || !candidate) return error(hr);
        DXGI_ADAPTER_DESC1 desc{};
        hr = candidate->GetDesc1(&desc);
        if (hr != S_OK) return error(hr);
        if (desc.VendorId != vendor || desc.DeviceId != deviceId ||
            (desc.Flags & (DXGI_ADAPTER_FLAG_SOFTWARE | DXGI_ADAPTER_FLAG_REMOTE))) continue;
        if (adapter || !luid(desc.AdapterLuid)) return VK_ERROR_INCOMPATIBLE_DRIVER;
        desc.Description[127] = 0;
        if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, desc.Description, -1,
                                 id.description, sizeof(id.description), nullptr, nullptr))
            return VK_ERROR_INITIALIZATION_FAILED;
        id.vendor = desc.VendorId;
        id.device = desc.DeviceId;
        id.luid = luid(desc.AdapterLuid);
        adapter.ptr = candidate.ptr;
        candidate.ptr = nullptr;
    }
    return VK_ERROR_INCOMPATIBLE_DRIVER; // Unable to establish uniqueness.
}
} // namespace

struct Backend {
    Com<ID3D11Device> device;
    Com<ID3D11DeviceContext> dc;
    Com<ID3D11Query> event;
    Com<ID3D11RasterizerState> raster;
    Com<ID3D11Buffer> vertexIds;
    UINT firstId = 0, idCount = 0;
#ifdef ZORN_WSI
    Com<IDXGIAdapter> windowAdapter;
    unsigned windowLogs = 0, windowErrors = 0;
#endif
    // Only the serialized immediate context updates these counters. An EVENT
    // covers every command issued before it, including writes to other targets.
    uint64_t issued = 0, completed = 0;
    unsigned readLogs = 0;
    HANDLE pollTimer = nullptr;
    ~Backend() { if (pollTimer) CloseHandle(pollTimer); }
    void pausePoll() {
        // A Sleep(1) on the phone often took a whole 15.6 ms tick.
        // The timer merely yields. Only GetData may retire an EVENT.
        if (pollTimer) {
            LARGE_INTEGER due{};
            due.QuadPart = -5000; // relative, 500 us
            if (SetWaitableTimer(pollTimer, &due, 0, nullptr, nullptr, FALSE) &&
                WaitForSingleObject(pollTimer, 5) == WAIT_OBJECT_0) return;
            CloseHandle(pollTimer);
            pollTimer = nullptr;
        }
        Sleep(1);
    }
    std::atomic<VkResult> status{VK_SUCCESS};
    VkResult health() {
        if (status == VK_SUCCESS && device->GetDeviceRemovedReason() != S_OK)
            status = VK_ERROR_DEVICE_LOST;
        return status;
    }
    VkResult fail(HRESULT hr, VkResult fallback = VK_ERROR_INITIALIZATION_FAILED) {
        if (health() != VK_SUCCESS || error(hr, fallback) == VK_ERROR_DEVICE_LOST)
            return status = VK_ERROR_DEVICE_LOST;
        return error(hr, fallback);
    }
};
struct Target {
    Backend *owner;
    uint32_t width, height;
    bool readSource, lastWasClear, presentable, sampled;
    uint32_t levels=1;
    bool depth{},multisample{};
    Com<ID3D11DepthStencilView> dsv;
    uint64_t lastWrite;
    VkViewport viewport{};
    Com<ID3D11Texture2D> image;
    Com<ID3D11RenderTargetView> view;
    Com<ID3D11ShaderResourceView> srv;
};
struct Sampler {
    Backend *owner;
    Com<ID3D11SamplerState> state;
};
struct Pipeline {
    Backend *owner;
    bool textured;
    Com<ID3D11DepthStencilState> ds;
    UINT stencilRef{};
    bool multisample{};
    UINT streams{},stride[slots]{};
    Com<ID3D11Buffer> cb[2][slots+1];
    Com<ID3D11BlendState> blend;
    Com<ID3D11RasterizerState> raster;
    Com<ID3D11InputLayout> layout;
    Com<ID3D11VertexShader> vs;
    Com<ID3D11PixelShader> ps;
    Com<ID3D11ComputeShader> cs;
};

#include "resources.inc"

static VkResult configure(Backend &b, Identity &id) {
    Com<IDXGIAdapter1> adapter;
    const auto rc = choose(adapter, id);
    if (rc != VK_SUCCESS) return rc;
    D3D_FEATURE_LEVEL want[] = {D3D_FEATURE_LEVEL_11_0,D3D_FEATURE_LEVEL_10_0}, got{};
    HRESULT hr = D3D11CreateDevice(adapter.ptr, D3D_DRIVER_TYPE_UNKNOWN, nullptr,
                                   D3D11_CREATE_DEVICE_BGRA_SUPPORT, want, 2,
                                   D3D11_SDK_VERSION, &b.device.ptr, &got, &b.dc.ptr);
    if (hr != S_OK || !b.device || !b.dc || (got != want[0] && got != want[1])) return error(hr);
    auto quality=[&](DXGI_FORMAT fmt,UINT count){
        UINT n=0;
        return b.device->CheckMultisampleQualityLevels(fmt,count,&n)==S_OK && n;
    };
    UINT mask=0,rgba=0;
    const auto ds=DXGI_FORMAT_D24_UNORM_S8_UINT;
    id.features.compute=got==D3D_FEATURE_LEVEL_11_0;
    // Require both the format and the underlying pipeline. FL10 G280
    // cannot bind a DSV even if DXGI advertises a standard depth format.
    id.features.d24=got==D3D_FEATURE_LEVEL_11_0 && quality(ds,1) && b.device->CheckFormatSupport(ds,&mask)==S_OK &&
        (mask&D3D11_FORMAT_SUPPORT_DEPTH_STENCIL);
    id.features.msaa=got==D3D_FEATURE_LEVEL_11_0 && quality(format,4) && (!id.features.d24 || quality(ds,4)) &&
        b.device->CheckFormatSupport(format,&rgba)==S_OK &&
        (rgba&D3D11_FORMAT_SUPPORT_MULTISAMPLE_RESOLVE) && (rgba&D3D11_FORMAT_SUPPORT_MULTISAMPLE_RENDERTARGET);
#ifndef ZORN_WSI_REPLAY
    std::fprintf(stderr,"icd.ddi fl=%04x d24s8=%u msaa4=%u compute=%u\n",unsigned(got),
                 unsigned(id.features.d24),unsigned(id.features.msaa),unsigned(id.features.compute));
#endif
    Com<IDXGIDevice> dx;
    hr = b.device->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void **>(&dx.ptr));
    if (hr != S_OK || !dx) return error(hr);
    Com<IDXGIAdapter> bound;
    hr = dx->GetAdapter(&bound.ptr);
    if (hr != S_OK || !bound) return error(hr);
    DXGI_ADAPTER_DESC check{};
    hr = bound->GetDesc(&check);
    if (hr != S_OK) return error(hr);
    if (check.VendorId != id.vendor || check.DeviceId != id.device ||
        luid(check.AdapterLuid) != id.luid) return VK_ERROR_INCOMPATIBLE_DRIVER;
#ifdef ZORN_WSI
    b.windowAdapter.ptr = bound.ptr;
    bound.ptr = nullptr;
#endif

    D3D11_QUERY_DESC q{D3D11_QUERY_EVENT, 0};
    hr = b.device->CreateQuery(&q, &b.event.ptr);
    if (hr != S_OK || !b.event) return b.fail(hr);
    b.pollTimer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                         TIMER_MODIFY_STATE | SYNCHRONIZE);
    D3D11_RASTERIZER_DESC rs{};
    rs.FillMode = D3D11_FILL_SOLID;
    rs.CullMode = D3D11_CULL_NONE;
    rs.DepthClipEnable = TRUE;
    rs.ScissorEnable = TRUE;
    hr = b.device->CreateRasterizerState(&rs, &b.raster.ptr);
    if (hr != S_OK || !b.raster) return b.fail(hr);
    return b.health();
}

VkResult openBackend(Backend **out, Identity *info) {
    if (!out || !info) return VK_ERROR_INITIALIZATION_FAILED;
    *out = nullptr;
    *info = {};
    Identity id{};
    Backend *b = new (std::nothrow) Backend{};
    if (!b) return VK_ERROR_OUT_OF_HOST_MEMORY;
    const auto rc = configure(*b, id);
    if (rc != VK_SUCCESS) {
        delete b;
        return rc;
    }
    *info = id;
    *out = b;
    return VK_SUCCESS;
}

void closeBackend(Backend *b) {
    if (b && b->dc) b->dc->ClearState();
    delete b;
}

// The WSI allocation already accounts for a 256-byte row in imageBytes().
// Allocate the private RT at that width. R2D clips it into the exact DXGI extent.
// Vulkan viewport, scissor, copies to host and HWND use the visible width.
static constexpr uint32_t flipWidth(uint32_t width) { return (width + 63u) & ~63u; }
static D3D11_TEXTURE2D_DESC imageDesc(const Target &t) {
    D3D11_TEXTURE2D_DESC d{};
    d.Width = t.presentable ? flipWidth(t.width) : t.width;
    d.Height = t.height;
    d.MipLevels = t.levels; d.ArraySize = 1;
    d.SampleDesc.Count=t.multisample?4:1;
    d.Format=t.depth?DXGI_FORMAT_D24_UNORM_S8_UINT:format;
    d.Usage = D3D11_USAGE_DEFAULT;
    d.BindFlags = t.depth ? D3D11_BIND_DEPTH_STENCIL : t.levels>1 ? D3D11_BIND_SHADER_RESOURCE : D3D11_BIND_RENDER_TARGET | (t.sampled ? D3D11_BIND_SHADER_RESOURCE : 0);
    return d;
}

VkResult createTarget(Backend *b, uint32_t width, uint32_t height, Target **out,
                      bool readSource, bool presentable, bool sampled,uint32_t levels,bool depth,bool msaa) {
    if (!b || !out) return VK_ERROR_INITIALIZATION_FAILED;
    *out = nullptr;
    if (!width || !height || width > 8192 || height > 8192)
        return VK_ERROR_FORMAT_NOT_SUPPORTED;
    if (b->health() != VK_SUCCESS) return b->status;
    auto t = new (std::nothrow) Target{};
    if (!t) return VK_ERROR_OUT_OF_HOST_MEMORY;
    t->owner = b;
    t->readSource = readSource;
    t->sampled = sampled;t->levels=levels;
    t->depth=depth;t->multisample=msaa;
    t->presentable = presentable;
    t->width = width;
    t->height = height;
    const auto d = imageDesc(*t);
    HRESULT hr = b->device->CreateTexture2D(&d, nullptr, &t->image.ptr);
    if (hr == S_OK && t->image && depth)
        hr=b->device->CreateDepthStencilView(t->image.ptr,nullptr,&t->dsv.ptr);
    else if (hr == S_OK && t->image && levels==1)
        hr = b->device->CreateRenderTargetView(t->image.ptr, nullptr, &t->view.ptr);
    if (hr == S_OK && t->image && (levels>1 || t->view) && sampled)
        hr = b->device->CreateShaderResourceView(t->image.ptr, nullptr, &t->srv.ptr);
    if (hr != S_OK || (depth?!t->dsv:(levels==1 && !t->view)) || (sampled && !t->srv)) {
        delete t;
        return b->fail(hr, VK_ERROR_FORMAT_NOT_SUPPORTED);
    }
    *out = t;
    return VK_SUCCESS;
}

VkResult clearDepth(Backend *b,Target *t,VkClearDepthStencilValue value,uint32_t flags){
    if(!t || t->owner!=b || !t->dsv || !flags || (flags&~3u))return VK_ERROR_INITIALIZATION_FAILED;
    if(b->health()!=VK_SUCCESS)return b->status;
    b->dc->ClearDepthStencilView(t->dsv.ptr,flags,value.depth,BYTE(value.stencil));
    t->lastWrite=++b->issued;
    return b->health();
}
VkResult resolve(Backend *b,Target *src,Target *dst){
    if(!src || !dst || src->owner!=b || dst->owner!=b || !src->multisample || dst->multisample ||
       !src->view || !dst->view || src->width!=dst->width || src->height!=dst->height ||
       (dst->presentable && flipWidth(dst->width)!=dst->width))return VK_ERROR_FEATURE_NOT_PRESENT;
    if(b->health()!=VK_SUCCESS)return b->status;
    b->dc->ResolveSubresource(dst->image.ptr,0,src->image.ptr,0,format);
    dst->lastWrite=++b->issued;dst->lastWasClear=false;
    return b->health();
}
void destroyTarget(Backend *b, Target *t) {
    if (t && t->owner == b) delete t;
}

VkResult createPipeline(Backend *b, Blob vs, Blob ps, Pipeline **out,const Graphics *state) {
    if (!b || !out) return VK_ERROR_INITIALIZATION_FAILED;
    *out = nullptr;
    if (!vs.data || !vs.size || !ps.data || !ps.size)
        return VK_ERROR_INVALID_SHADER_NV;
    if (b->health() != VK_SUCCESS) return b->status;
    auto p = new (std::nothrow) Pipeline{};
    if (!p) return VK_ERROR_OUT_OF_HOST_MEMORY;
    p->owner = b;
    p->textured = ps.sampledBinding != UINT32_MAX;
    HRESULT hr = b->device->CreateVertexShader(vs.data, vs.size, nullptr, &p->vs.ptr);
    if (hr == S_OK && p->vs)
        hr = b->device->CreatePixelShader(ps.data, ps.size, nullptr, &p->ps.ptr);
    if (hr == S_OK && p->ps && vs.vertexStream) {
        const D3D11_INPUT_ELEMENT_DESC input{"TEXCOORD", 0, DXGI_FORMAT_R32_SINT,
                                              0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0};
        hr = b->device->CreateInputLayout(&input, 1, vs.data, vs.size, &p->layout.ptr);
    }
    if(hr==S_OK && p->ps && state)hr=drawState(b,p,*state,vs);
    if (hr != S_OK || !p->ps || (vs.vertexStream && !p->layout)) {
        delete p;
        return b->fail(hr, VK_ERROR_INVALID_SHADER_NV);
    }
    *out = p;
    return VK_SUCCESS;
}

#include "compute.inc"

void destroyPipeline(Backend *b, Pipeline *p) {
    if (p && p->owner == b) delete p;
}

VkResult clear(Backend *b, Target *t, const float rgba[4]) {
    if (!b || !t || t->owner != b || !rgba) return VK_ERROR_INITIALIZATION_FAILED;
    if (b->health() != VK_SUCCESS) return b->status;
    b->dc->ClearRenderTargetView(t->view.ptr, rgba);
    t->lastWrite = ++b->issued;
    t->lastWasClear = true;
    return b->health();
}

static VkResult confirm(Backend *b, Target *t, const char *phase) {
    if (!b) return VK_ERROR_INITIALIZATION_FAILED;
    if (b->health() != VK_SUCCESS) return b->status;
    const uint64_t serial = b->issued;
    if (serial == b->completed) return VK_SUCCESS;
#ifndef ZORN_WSI_REPLAY
    LARGE_INTEGER before{}, hz{};
    const bool trace = t && t->readSource && phase;
    if (trace && QueryPerformanceFrequency(&hz)) QueryPerformanceCounter(&before);
#else
    (void)t;
    (void)phase;
#endif
    const ULONGLONG start = GetTickCount64();
    b->dc->End(b->event.ptr);
    b->dc->Flush();
    HRESULT hr;
    UINT polls = 0;
    for (;;) {
        BOOL done = FALSE;
        hr = b->dc->GetData(b->event.ptr, &done, sizeof(done),
                            D3D11_ASYNC_GETDATA_DONOTFLUSH);
        ++polls;
        if (hr == S_OK && done) {
            if (b->health() == VK_SUCCESS) b->completed = serial;
            break;
        }
        // No report of completion on a timeout, and no reuse of that query.
        if ((hr != S_OK && hr != S_FALSE) || polls > 6000 ||
            GetTickCount64() - start >= 3000 || b->health() != VK_SUCCESS) {
            b->status = VK_ERROR_DEVICE_LOST;
            break;
        }
        b->pausePoll();
    }
#ifndef ZORN_WSI_REPLAY
    if (trace && (b->status != VK_SUCCESS || b->readLogs < 96)) {
        ++b->readLogs;
        LARGE_INTEGER after{};
        const auto elapsed = hz.QuadPart && QueryPerformanceCounter(&after)
            ? (after.QuadPart - before.QuadPart) * 1000000LL / hz.QuadPart
            : static_cast<LONGLONG>(GetTickCount64() - start) * 1000;
        std::fprintf(stderr, "icd.readback.wait phase=%s size=%ux%u serial=%llu polls=%u "
                             "us=%lld result=%d hr=%08x\n", phase, t->width, t->height,
                     static_cast<unsigned long long>(serial), polls, elapsed,
                     int(b->status.load()), unsigned(hr));
        std::fflush(stderr);
    }
#endif
    return b->status;
}

static bool pixel(float n) {
    return n >= 0 && n <= 16383 && n == static_cast<float>(static_cast<uint32_t>(n));
}

// Non-indexed VertexIndex includes firstVertex. Cache a contiguous range
// on the serialized backend. Only a cache miss uploads new immutable IDs.
static VkResult vertexRange(Backend *b, UINT first, UINT count, UINT &offset) {
    if (first >= b->firstId && count <= b->idCount && first - b->firstId <= b->idCount - count) {
        offset = (first - b->firstId) * sizeof(UINT);
        return VK_SUCCESS;
    }
    if (count > (1u << 22)) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    UINT n = 64;
    while (n < count) n *= 2;
    const UINT base = first <= n - count ? 0 : first;
    if (n - 1 > UINT32_MAX - base) n = count; // caller checked first + count - 1
    D3D11_BUFFER_DESC desc{};
    desc.ByteWidth = n * sizeof(UINT);
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    auto ids = static_cast<UINT *>(HeapAlloc(GetProcessHeap(), 0, desc.ByteWidth));
    if (!ids) return VK_ERROR_OUT_OF_HOST_MEMORY;
    for (UINT i = 0; i < n; ++i) ids[i] = base + i;
    const D3D11_SUBRESOURCE_DATA init{ids, 0, 0};
    Com<ID3D11Buffer> buffer;
    HRESULT hr = b->device->CreateBuffer(&desc, &init, &buffer.ptr);
    HeapFree(GetProcessHeap(), 0, ids);
    if (hr != S_OK || !buffer) return b->fail(hr);
    if (b->vertexIds) b->vertexIds->Release();
    b->vertexIds.ptr = buffer.ptr;
    buffer.ptr = nullptr;
    b->firstId = base;
    b->idCount = n;
    offset = (first - base) * sizeof(UINT);
#ifndef ZORN_WSI_REPLAY
    std::fprintf(stderr, "icd.vertex base=%u count=%u stride=4 format=R32_SINT\n", base, n);
#endif
    return VK_SUCCESS;
}

VkResult createSampler(Backend *b, const VkSamplerCreateInfo &a, Sampler **out) {
    *out = nullptr;
    if (b->health() != VK_SUCCESS) return b->status;
    auto s = new (std::nothrow) Sampler{};
    if (!s) return VK_ERROR_OUT_OF_HOST_MEMORY;
    s->owner = b;
    D3D11_SAMPLER_DESC d{};
    d.Filter = D3D11_FILTER((a.minFilter == VK_FILTER_LINEAR ? 16 : 0) |
                             (a.magFilter == VK_FILTER_LINEAR ? 4 : 0) |
                             (a.mipmapMode == VK_SAMPLER_MIPMAP_MODE_LINEAR ? 1 : 0));
    // WRAP, MIRROR and CLAMP are consecutive in both APIs.
    d.AddressU = D3D11_TEXTURE_ADDRESS_MODE(1 + a.addressModeU);
    d.AddressV = D3D11_TEXTURE_ADDRESS_MODE(1 + a.addressModeV);
    d.AddressW = D3D11_TEXTURE_ADDRESS_MODE(1 + a.addressModeW);
    d.MaxAnisotropy = 1;
    d.ComparisonFunc = D3D11_COMPARISON_NEVER;
    d.MinLOD = a.minLod;
    d.MaxLOD = a.maxLod;
    HRESULT hr = b->device->CreateSamplerState(&d, &s->state.ptr);
    if (hr != S_OK || !s->state) {
        delete s;
        return b->fail(hr, VK_ERROR_FEATURE_NOT_PRESENT);
    }
    *out = s;
    return VK_SUCCESS;
}
void destroySampler(Sampler *s) { delete s; }

VkResult upload(Backend *b, Target *t, const void *bytes, uint32_t pitch, VkRect2D r,uint32_t level) {
    if(!t || level>=t->levels || level>12)return VK_ERROR_INITIALIZATION_FAILED;
    const auto mw=t->width>>level,mh=t->height>>level;
    const auto w=mw?mw:1,h=mh?mh:1;
    if (!t || t->owner != b || !bytes || !r.extent.width || !r.extent.height ||
        r.offset.x < 0 || r.offset.y < 0 || r.extent.width > w || r.extent.height > h ||
        UINT(r.offset.x) > w - r.extent.width || UINT(r.offset.y) > h - r.extent.height ||
        pitch < 4 * r.extent.width) return VK_ERROR_INITIALIZATION_FAILED;
    if (b->health() != VK_SUCCESS) return b->status;
    const UINT x = UINT(r.offset.x), y = UINT(r.offset.y);
    const D3D11_BOX box{x,y,0,x+r.extent.width,y+r.extent.height,1};
    b->dc->UpdateSubresource(t->image.ptr,level,&box,bytes,pitch,0);
    t->lastWrite = ++b->issued;
    t->lastWasClear = false;
    return b->health();
}

VkResult draw(Backend *b, Target *t, Pipeline *p, const VkViewport &v,
              const VkRect2D &s, uint32_t count, uint32_t first, Target *texture, Sampler *sampler, const Batch *batch) {
    if (!b || !t || !p || t->owner != b || p->owner != b ||
        p->textured != bool(texture) || bool(texture) != bool(sampler) ||
        (texture && (texture == t || texture->owner != b || !texture->srv || sampler->owner != b)))
        return VK_ERROR_INITIALIZATION_FAILED;
    if (b->health() != VK_SUCCESS) return b->status;
    Target *depth=batch?batch->depth:nullptr;
    if(!t->view || p->multisample!=t->multisample || bool(p->ds)!=bool(depth) ||
       (depth && (!depth->dsv || depth->owner!=b || depth->multisample!=t->multisample ||
                  depth->width!=t->width || depth->height!=t->height)))return VK_ERROR_INITIALIZATION_FAILED;
    if (!count || !s.extent.width || !s.extent.height) return VK_SUCCESS;
    // FL10_0 supports integer viewports. The compiler has flipped clip Y.
    if (!pixel(v.x) || !pixel(v.y) || !pixel(v.width) || !pixel(v.height) ||
        !v.width || !v.height || v.x + v.width > 16383 || v.y + v.height > 16383 ||
        !(v.minDepth >= 0 && v.minDepth <= v.maxDepth && v.maxDepth <= 1) ||
        s.offset.x < 0 || s.offset.y < 0 ||
        s.extent.width > uint32_t(INT32_MAX - s.offset.x) ||
        s.extent.height > uint32_t(INT32_MAX - s.offset.y) ||
        count - 1 > UINT32_MAX - first)
        return VK_ERROR_FEATURE_NOT_PRESENT;
    // The G280 scheduler can chain two writes to a private allocation.
    // A cleared background also reached DWM in G281R. Retire the clear
    // before the following graphics pass on both types of visible output.
    if ((t->readSource || t->presentable) && t->lastWasClear && t->lastWrite > b->completed) {
        VkResult rc = confirm(b, t->presentable ? nullptr : t, "clear-draw");
        if (rc != VK_SUCCESS) return rc;
    }
    ID3D11ShaderResourceView *views[slots]{};
    ID3D11SamplerState *filters[slots]{};
    ID3D11Buffer *vertices[slots]{},*indices=nullptr,*constants[2][slots+1]{};
    UINT offsets[slots]{},numTextures=0;
    for(unsigned i=0;i<slots;i++){
        Target *src=batch?batch->textures[i]:texture;
        Sampler *filter=batch?batch->samplers[i]:sampler;
        if(!src)break;
        if(src==t || src->owner!=b || !src->srv || !filter || filter->owner!=b)return VK_ERROR_INITIALIZATION_FAILED;
        if(src->lastWrite>b->completed){
            VkResult rc=confirm(b,nullptr,nullptr);
            if(rc!=VK_SUCCESS)return rc;
        }
        views[i]=src->srv.ptr;filters[i]=filter->state.ptr;
        numTextures++;
        if(!batch)break;
    }
    if(p->streams && !batch)return VK_ERROR_INITIALIZATION_FAILED;
    if(batch){
        for(UINT i=0;i<p->streams;i++)if(p->stride[i]){
            auto rc=streamBuffer(b,batch->vertices[i],D3D11_BIND_VERTEX_BUFFER,vertices+i);
            if(rc!=VK_SUCCESS)return rc;
            offsets[i]=batch->vertices[i].offset;
        }
        if(batch->indexSize){
            auto rc=streamBuffer(b,batch->indices,D3D11_BIND_INDEX_BUFFER,&indices);
            if(rc!=VK_SUCCESS)return rc;
        }
        for(unsigned stage=0;stage<2;++stage){
            auto &cb=batch->constants[stage];
            if(cb.count>slots+1)return VK_ERROR_INITIALIZATION_FAILED;
            for(unsigned j=0;j<cb.count;j++){
                auto rc=updateConstants(b,p->cb[stage][j],cb.items[j]);
                if(rc!=VK_SUCCESS)return rc;
                constants[stage][j]=p->cb[stage][j].ptr;
            }
        }
    }
    const D3D11_VIEWPORT vp{v.x, v.y, v.width, v.height, v.minDepth, v.maxDepth};
    const D3D11_RECT rect{s.offset.x, s.offset.y, s.offset.x + LONG(s.extent.width),
                           s.offset.y + LONG(s.extent.height)};
    auto dc = b->dc.ptr;
    if(p->streams){
        dc->IASetVertexBuffers(0,p->streams,vertices,p->stride,offsets);
        if(indices)dc->IASetIndexBuffer(indices,batch->indexSize==2?DXGI_FORMAT_R16_UINT:DXGI_FORMAT_R32_UINT,batch->indices.offset);
    }else if (p->layout) {
        UINT stride = sizeof(UINT), offset = 0;
        VkResult rc = vertexRange(b, first, count, offset);
        if (rc != VK_SUCCESS) return rc;
        dc->IASetVertexBuffers(0, 1, &b->vertexIds.ptr, &stride, &offset);
    }
    dc->IASetInputLayout(p->layout.ptr);
    dc->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    dc->VSSetShader(p->vs.ptr, nullptr, 0);
    dc->PSSetShader(p->ps.ptr, nullptr, 0);
    if(numTextures){
        dc->PSSetShaderResources(0,numTextures,views);
        dc->PSSetSamplers(0,numTextures,filters);
    }
    if(batch && batch->constants[0].count)dc->VSSetConstantBuffers(0,batch->constants[0].count,constants[0]);
    if(batch && batch->constants[1].count)dc->PSSetConstantBuffers(0,batch->constants[1].count,constants[1]);
    if(p->blend)dc->OMSetBlendState(p->blend.ptr,nullptr,~0u);
    dc->RSSetState(p->raster?p->raster.ptr:b->raster.ptr);
    dc->RSSetViewports(1, &vp);
    dc->RSSetScissorRects(1, &rect);
    if(depth)dc->OMSetDepthStencilState(p->ds.ptr,p->stencilRef);
    dc->OMSetRenderTargets(1, &t->view.ptr, depth?depth->dsv.ptr:nullptr);
    if(indices)dc->DrawIndexed(count,first,batch->baseVertex);
    else dc->Draw(count, p->layout && !p->streams ? 0 : first);
    t->viewport = v;
    t->lastWrite = ++b->issued;
    t->lastWasClear = false;
    // Release the immediate context's references before target reuse,
    // readback, pipeline destruction, or an error on a later submission.
    dc->OMSetRenderTargets(0, nullptr, nullptr);
    if(depth)dc->OMSetDepthStencilState(nullptr,0);
    dc->VSSetShader(nullptr, nullptr, 0);
    dc->PSSetShader(nullptr, nullptr, 0);
    if(numTextures){
        ID3D11ShaderResourceView *noView[slots]{};
        ID3D11SamplerState *noSampler[slots]{};
        dc->PSSetShaderResources(0,numTextures,noView);
        dc->PSSetSamplers(0,numTextures,noSampler);
    }
    if(p->blend)dc->OMSetBlendState(nullptr,nullptr,~0u);
    ID3D11Buffer *none[slots+1]{};
    if(batch && batch->constants[0].count)dc->VSSetConstantBuffers(0,batch->constants[0].count,none);
    if(batch && batch->constants[1].count)dc->PSSetConstantBuffers(0,batch->constants[1].count,none);
    if(p->layout){
        UINT zero[slots]{};
        if(indices)dc->IASetIndexBuffer(nullptr,DXGI_FORMAT_UNKNOWN,0);
        dc->IASetVertexBuffers(0,p->streams?p->streams:1,none,zero,zero);
        dc->IASetInputLayout(nullptr);
    }
    return b->health();
}

VkResult idle(Backend *b) {
    return confirm(b, nullptr, nullptr);
}

VkResult readback(Backend *b, Target *t, void *dst, size_t dstBytes, size_t rowPitch) {
    if (!b || !t || t->owner != b || !dst) return VK_ERROR_INITIALIZATION_FAILED;
    const size_t bytes = size_t(t->width) * 4;
    if (rowPitch < bytes || dstBytes < bytes ||
        (dstBytes - bytes) / rowPitch < t->height - 1)
        return VK_ERROR_INITIALIZATION_FAILED;
    if (b->health() != VK_SUCCESS) return b->status;

    // This staging resource exists only for vkCmdCopyImageToBuffer. Explicit
    // host readback uses the mapped D3D pitch and the Vulkan destination pitch.
    auto d = imageDesc(*t);
    d.Usage = D3D11_USAGE_STAGING;
    d.BindFlags = 0;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    Com<ID3D11Texture2D> staging;
    HRESULT hr = b->device->CreateTexture2D(&d, nullptr, &staging.ptr);
    if (hr != S_OK || !staging) return b->fail(hr, VK_ERROR_FORMAT_NOT_SUPPORTED);
    if (t->readSource && !t->lastWasClear && t->lastWrite > b->completed) {
        VkResult rc = confirm(b, t, "draw-copy");
        if (rc != VK_SUCCESS) return rc;
    }
    b->dc->CopyResource(staging.ptr, t->image.ptr);
    ++b->issued;
    const auto rc = confirm(b, t, "copy-map");
    if (rc != VK_SUCCESS) return rc;
    D3D11_MAPPED_SUBRESOURCE map{};
    hr = b->dc->Map(staging.ptr, 0, D3D11_MAP_READ, 0, &map);
    if (hr != S_OK) return b->fail(hr, VK_ERROR_DEVICE_LOST);
    if (!map.pData || map.RowPitch < bytes) {
        b->dc->Unmap(staging.ptr, 0);
        return b->status = VK_ERROR_DEVICE_LOST;
    }
    for (size_t y = 0; y < t->height; ++y)
        memcpy(static_cast<unsigned char *>(dst) + y * rowPitch,
               static_cast<const unsigned char *>(map.pData) + y * map.RowPitch, bytes);
    b->dc->Unmap(staging.ptr, 0);
    return b->health();
}
#ifdef ZORN_WSI
#include "probe.inc"
#include "window.inc"
#endif
} // namespace zrvk
