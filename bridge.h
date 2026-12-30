#pragma once
#include <stddef.h>
#include <stdint.h>
#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES 1
#endif
#include <vulkan/vulkan.h>

namespace zrvk {
struct Backend;
struct Target;
struct Pipeline;
struct Sampler;
struct Stream;
void destroyStream(Stream*);
constexpr uint32_t slots=4, maxInputs=8, maxBindings=8, pushSize=128;
struct ShaderUse {
    uint32_t storageBinding=UINT32_MAX;
    uint32_t textures{}, uniforms{}, pushBytes{}, inputMask{};
    uint32_t texBinding[slots]{}, cbBinding[slots]{}, cbSize[slots]{};
};
struct Input {
    uint32_t location{},slot{},offset{};
    VkFormat format{};
};
// Advertise only combinations the selected adapter can actually allocate.
struct Features {
    bool d24{},msaa{},compute{};
    VkSampleCountFlags samples() const {return msaa?5u:1u;}
};
struct Graphics {
    VkPipelineDepthStencilStateCreateInfo ds{};
    bool depth{},multisample{};
    uint32_t inputCount{}, stride[slots]{};
    Input attrs[maxInputs]{};
    VkPipelineColorBlendAttachmentState blend{};
    VkCullModeFlags cull{};
    VkFrontFace front{};
};
struct Data {
    const void *ptr{};
    uint32_t size{},offset{};
    Stream **cache{};
    uint64_t version{};
    bool mapped{};
};
struct Batch {
    Target *depth{};
    Target *textures[slots]{};
    Sampler *samplers[slots]{};
    Data vertices[slots]{},indices{};
    uint32_t indexSize{};
    int32_t baseVertex{};
    struct Constants { Data items[slots+1]{}; uint32_t count{}; } constants[2]{};
};
VkResult createSampler(Backend*,const VkSamplerCreateInfo&,Sampler**);
void destroySampler(Sampler*);
VkResult upload(Backend*,Target*,const void*,uint32_t pitch,VkRect2D,uint32_t level=0);
struct Blob { const void *data; size_t size; bool vertexStream=false; uint32_t sampledBinding=UINT32_MAX; ShaderUse use{}; };
struct Identity {
    uint32_t vendor,device;
    uint64_t luid;
    char description[256];
    Features features{};
};
// This object lives inside one dispatchable ICD device. All per-device
// dispatchable objects have a pointer to it as their SECOND word.
struct Context {
    Backend *backend;
    uint64_t reservedBytes = 0;
    Features features{};
#ifdef ZORN_WSI
    bool swapchain = false;
#endif
};
struct Dispatch { void *loader; Context *ctx; };
inline Context *context(const void *handle){return reinterpret_cast<const Dispatch*>(handle)->ctx;}

// Backend functions return VK_SUCCESS, VK_ERROR_DEVICE_LOST etc.
VkResult openBackend(Backend **out,Identity *info);
void closeBackend(Backend *b);
VkResult createTarget(Backend *b,uint32_t width,uint32_t height,Target **out,bool readSource=false,bool presentable=false,bool sampled=false,uint32_t levels=1,bool depth=false,bool msaa=false);
VkResult clearDepth(Backend*,Target*,VkClearDepthStencilValue,uint32_t flags);
VkResult resolve(Backend*,Target*,Target*);
void destroyTarget(Backend *b,Target *t);
VkResult createPipeline(Backend *b,Blob vsDXBC,Blob psDXBC,Pipeline **out,const Graphics *state=nullptr);
struct DispatchSize { uint32_t x,y,z; };
VkResult createCompute(Backend*,Blob,Pipeline**);
VkResult dispatchCompute(Backend*,Pipeline*,void *data,uint32_t bytes,const DispatchSize*,size_t count);
void destroyPipeline(Backend *b,Pipeline *p);
VkResult clear(Backend *b,Target *t,const float rgba[4]);
VkResult draw(Backend *b, Target *t, Pipeline *p, const VkViewport &viewport, const VkRect2D &scissor, uint32_t vertexCount,uint32_t firstVertex,Target *texture=nullptr,Sampler *sampler=nullptr,const Batch *batch=nullptr);
// Copy full image including explicit staging Map/readback. dstBytes excludes bufferOffset.
VkResult readback(Backend *b,Target *t,void *dst,size_t dstBytes,size_t rowPitch);
VkResult idle(Backend *b);
#ifdef ZORN_WSI
struct Window;
VkResult createWindow(Backend*,void *hwnd,uint32_t width,uint32_t height,Window **out);
VkResult resizeWindow(Backend*,Window*,uint32_t width,uint32_t height);
VkResult presentWindow(Backend*,Window*,Target*);
void destroyWindow(Backend*,Window*);
VkResult surfaceInfo(VkSurfaceKHR,void **hwnd,VkExtent2D *size);
PFN_vkVoidFunction swapchainProc(const char *name);
#endif

// Compiler owns the successful return value until freeShader().
VkResult compileShader(Blob spirv,VkShaderStageFlagBits stage,const char *entry,Blob *out);
void freeShader(Blob dxbc);

// Device runtime. Parent owns dispatchable device, queue, and Context.
PFN_vkVoidFunction deviceProc(const char *name);
}
