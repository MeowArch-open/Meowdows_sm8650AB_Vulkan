// Experimental synchronous single-queue Vulkan subset. All drawing and
// explicit staging readback are delegated to the checked hardware backend.
#include "../bridge.h"
#include <vulkan/vk_icd.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <memory>
#include <new>
#include <type_traits>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif

static_assert(VK_USE_64_BIT_PTR_DEFINES && sizeof(void*) == 8);
namespace zrvk {
struct Binding {
    VkDeviceMemory memory{};
    VkDeviceSize offset{}, size{};
    Binding *next{};
    void attach(VkDeviceMemory m,VkDeviceSize start,VkDeviceSize n);
    void detach();
};
struct State {
    VkPipeline pipeline{};
    VkDescriptorSet descriptor{};
    VkViewport viewport{};
    VkRect2D scissor{};
    bool hasViewport{},hasScissor{};
    struct Slice {VkBuffer buffer{}; VkDeviceSize offset{};} vertex[slots]{},index{};
    uint32_t indexSize{};
    uint32_t pushed[2][pushSize/4]{},valid[2]{};
};
struct Op {
    enum Kind { transition, clearColor, clearDepthOp, resolveOp, computeOp, triangles, read, uploadImage } kind;
    VkImage image;
    VkImageLayout before{}, after{};
    VkClearColorValue color{};
    VkImage extra{};
    DispatchSize groups{};
    VkClearDepthStencilValue depthClear{};
    State state{};
    uint32_t count{}, first{};
    VkBuffer dst{};
    VkDeviceSize offset{}, pitch{};
    VkRect2D region{};
    uint32_t mip{};
    bool indexed{};
    int32_t baseVertex{};
};
}

struct VkDeviceMemory_T {
    zrvk::Context *ctx{};
    uint32_t type{};
    VkDeviceSize size{};
    std::unique_ptr<unsigned char[]> storage;
    unsigned char *base{};
    bool mapped{};
    uint64_t version=1;
    zrvk::Binding *bindings{};
};
struct VkBuffer_T {
    zrvk::Context *ctx{};
    VkDeviceSize size{};
    VkBufferUsageFlags usage{};
    zrvk::Stream *cache[2]{};
    struct Bounds {
        uint64_t version{},offset{};
        uint32_t size{},count{},lo{},hi{};
    } bounds{};
    zrvk::Binding binding;
};
struct VkImage_T {
    zrvk::Context *ctx{};
    VkExtent2D extent{};
    VkImageUsageFlags usage{};
    uint32_t levels=1;
    bool depth{},msaa{};
    zrvk::Target *target{};
    zrvk::Binding binding;
    VkImageLayout layout{};
#ifdef ZORN_WSI
    bool presentable{};
    std::atomic<bool> acquired{false};
#endif
};
struct VkImageView_T { zrvk::Context *ctx{}; VkImage image{}; };
struct VkRenderPass_T { zrvk::Context *ctx{}; VkAttachmentDescription color{}; VkImageLayout subpass{};
    VkAttachmentDescription depth{},resolve{};
    bool hasDepth{},hasResolve{};
};
struct VkFramebuffer_T { zrvk::Context *ctx{}; VkImage image{},depth{},resolve{}; };
struct VkShaderModule_T { zrvk::Context *ctx{}; std::unique_ptr<uint32_t[]> words; size_t bytes{}; };
struct VkSampler_T { zrvk::Context *ctx{}; zrvk::Sampler *native{}; };
struct Schema {
    uint32_t count{},tex{},ubo{},ssbo{};
    struct Item {uint32_t binding;VkDescriptorType type;VkShaderStageFlags stages;} items[zrvk::maxBindings]{};
    int find(uint32_t binding)const {
        for(uint32_t i=0;i<count;++i)if(items[i].binding==binding)return int(i);
        return -1;
    }
    bool matches(const Schema &b) const {
        if(count!=b.count)return false;
        for(uint32_t i=0;i<count;++i){
            auto &a=items[i];int j=b.find(a.binding);
            if(j<0 || a.type!=b.items[j].type || a.stages!=b.items[j].stages)return false;
        }
        return true;
    }
};
struct VkDescriptorUpdateTemplate_T {
    zrvk::Context *ctx{};
    Schema schema{};
    uint32_t count{};
    VkDescriptorUpdateTemplateEntry entries[zrvk::maxBindings]{};
};
struct VkDescriptorSetLayout_T { zrvk::Context *ctx{}; Schema schema{}; };
struct VkDescriptorSet_T {
    zrvk::Context *ctx{};
    VkDescriptorPool pool{};
    Schema schema{};
    struct Entry { VkDescriptorImageInfo image{}; VkDescriptorBufferInfo buffer{}; };
    Entry values[zrvk::maxBindings]{};
};
struct VkDescriptorPool_T {
    zrvk::Context *ctx{};
    uint32_t limit{};
    uint64_t tex{},ubo{},usedTex{},usedUbo{},ssbo{},usedSsbo{};
    bool individual{};
    std::vector<std::unique_ptr<VkDescriptorSet_T>> sets;
};
struct VkPipelineLayout_T {
    zrvk::Context *ctx{};
    Schema schema{};
    uint32_t pushMask[2]{};
};
struct VkPipeline_T {
    zrvk::Context *ctx{};
    zrvk::Pipeline *native{};
    Schema schema{};
    zrvk::ShaderUse use[2]{};
    zrvk::Graphics graphics{};
    bool compute{};
    VkViewport viewport{};
    VkRect2D scissor{};
    bool dynamicViewport{},dynamicScissor{};
};
struct VkCommandPool_T {
    zrvk::Context *ctx{};
    VkCommandBuffer head{};
    bool reset{};
};
struct VkCommandBuffer_T {
    zrvk::Dispatch dispatch{};
    VkCommandPool pool{};
    VkCommandBuffer next{};
    enum Phase { initial, recording, executable, consumed } phase{};
    VkResult error{};
    bool oneShot{};
    std::vector<zrvk::Op> ops;
    zrvk::State state;
    VkPipeline compute{};
    VkDescriptorSet storage{};
    VkImage attachment{},depth{},resolve{};
    VkImageLayout depthFinal{},resolveFinal{};
    VkImageLayout color{},finalLayout{};
};
static_assert(offsetof(VkCommandBuffer_T,dispatch)==0);
struct VkFence_T { zrvk::Context *ctx{}; std::atomic<bool> signaled{false}; };

#ifdef ZORN_WSI
struct VkSemaphore_T { zrvk::Context *ctx{}; std::atomic<bool> signaled{false}; };
namespace zrvk {
struct WindowLease {
    Backend *backend{};
    Window *window{};
    VkExtent2D extent{};
    ~WindowLease(){if(window)destroyWindow(backend,window);}
};
}
struct VkSwapchainKHR_T {
    zrvk::Context *ctx{};
    VkSurfaceKHR surface{};
    void *hwnd{};
    VkExtent2D extent{};
    VkImage images[3]{};
    VkDeviceMemory memory[3]{};
    uint32_t count{},cursor{};
    bool retired{},stale{};
    std::shared_ptr<zrvk::WindowLease> owner;
    std::weak_ptr<zrvk::WindowLease> lease;
    VkSwapchainKHR next{};
};
#endif

namespace zrvk {
namespace {
constexpr VkResult unsupported=VK_ERROR_FEATURE_NOT_PRESENT;
constexpr VkResult invalid=VK_ERROR_VALIDATION_FAILED_EXT;
constexpr VkDeviceSize heap=256ull<<20, maximum=64ull<<20;
constexpr VkFormat format=VK_FORMAT_R8G8B8A8_UNORM;

template<class Handle> bool owns(Context *c,Handle h){return h && h->ctx==c;}
template<class Handle> VkResult make(Context *c,Handle *out){
    *out=new(std::nothrow) std::remove_pointer_t<Handle>{};
    if(!*out)return VK_ERROR_OUT_OF_HOST_MEMORY;
    (*out)->ctx=c;
    return VK_SUCCESS;
}
// Neither backend exceptions nor allocation failures may unwind into the loader.
template<class F> VkResult checked(F f) noexcept {
    try {return f();}
    catch(const std::bad_alloc&){return VK_ERROR_OUT_OF_HOST_MEMORY;}
    catch(...){return VK_ERROR_DEVICE_LOST;}
}
bool fits(VkDeviceSize size,VkDeviceSize offset,VkDeviceSize n){
    return offset<size && n && (n==VK_WHOLE_SIZE || n<=size-offset);
}
bool whole(VkImageSubresourceRange r,uint32_t levels=1,bool depth=false){
    return r.aspectMask==(depth?(VK_IMAGE_ASPECT_DEPTH_BIT|VK_IMAGE_ASPECT_STENCIL_BIT):VK_IMAGE_ASPECT_COLOR_BIT) && !r.baseMipLevel && !r.baseArrayLayer &&
        (r.levelCount==levels || r.levelCount==VK_REMAINING_MIP_LEVELS) &&
        (r.layerCount==1 || r.layerCount==VK_REMAINING_ARRAY_LAYERS);
}
bool colorLayout(VkImageLayout l){
    return l==VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL || l==VK_IMAGE_LAYOUT_GENERAL;
}
bool layoutFor(VkImageLayout l,VkImage img){
#ifdef ZORN_WSI
    if(l==VK_IMAGE_LAYOUT_PRESENT_SRC_KHR)return img->presentable;
#endif
    auto usage=img->usage;
    switch(l){
    case VK_IMAGE_LAYOUT_GENERAL:return true;
    case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:return img->depth;
    case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:return usage&VK_IMAGE_USAGE_SAMPLED_BIT;
    case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:return usage&VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:return usage&VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:return usage&VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    default:return false;
    }
}
VkDeviceSize imageBytes(VkImage image){
    VkDeviceSize size=0;
    for(uint32_t i=0;i<image->levels;++i){
        auto w=image->extent.width>>i,h=image->extent.height>>i;
        size+=(((w?w:1)*4+255u)&~255u)*(h?h:1);
        size=(size+4095)&~VkDeviceSize(4095);
    }
    return size*(image->msaa?4:1);
}
}
void Binding::attach(VkDeviceMemory m,VkDeviceSize start,VkDeviceSize n){
    memory=m;offset=start;size=n;next=m->bindings;m->bindings=this;
}
void Binding::detach(){
    if(!memory)return;
    Binding **it=&memory->bindings;
    while(*it!=this)it=&(*it)->next;
    *it=next;*this={};
}

VkResult VKAPI_CALL vkAllocateMemory(VkDevice d,const VkMemoryAllocateInfo *a,const VkAllocationCallbacks *pa,VkDeviceMemory *out){
    *out=nullptr;
    if(pa || a->pNext || a->memoryTypeIndex>1)return unsupported;
    const auto n=a->allocationSize;
    if(!n || n>maximum)return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    auto c=context(d);
    uint64_t used=__atomic_load_n(&c->reservedBytes,__ATOMIC_RELAXED);
    do {
        if(used>heap-n)return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }while(!__atomic_compare_exchange_n(&c->reservedBytes,&used,used+n,true,__ATOMIC_RELAXED,__ATOMIC_RELAXED));
    VkDeviceMemory m{};
    VkResult result=make(c,&m);
    if(m && a->memoryTypeIndex==1){
        m->storage.reset(new(std::nothrow) unsigned char[n+255]);
        if(!m->storage)result=VK_ERROR_OUT_OF_HOST_MEMORY;
        else m->base=reinterpret_cast<unsigned char*>((uintptr_t(m->storage.get())+255)&~uintptr_t(255));
    }
    if(result!=VK_SUCCESS){
        delete m;
        __atomic_fetch_sub(&c->reservedBytes,n,__ATOMIC_RELAXED);
        return result;
    }
    m->size=n;m->type=a->memoryTypeIndex;*out=m;
    return VK_SUCCESS;
}
void VKAPI_CALL vkFreeMemory(VkDevice d,VkDeviceMemory m,const VkAllocationCallbacks*){
    if(!owns(context(d),m))return;
    while(m->bindings)m->bindings->detach();
    __atomic_fetch_sub(&m->ctx->reservedBytes,m->size,__ATOMIC_RELAXED);
    delete m;
}
VkResult VKAPI_CALL vkMapMemory(VkDevice d,VkDeviceMemory m,VkDeviceSize offset,VkDeviceSize n,VkMemoryMapFlags flags,void **out){
    *out=nullptr;
    if(flags || !owns(context(d),m) || !m->base || m->mapped || !fits(m->size,offset,n))
        return VK_ERROR_MEMORY_MAP_FAILED;
    m->mapped=true;++m->version;
    *out=m->base+offset;
    return VK_SUCCESS;
}
void VKAPI_CALL vkUnmapMemory(VkDevice d,VkDeviceMemory m){
    if(owns(context(d),m)){m->mapped=false;++m->version;}
}
static VkResult coherent(VkDevice d,uint32_t count,const VkMappedMemoryRange *ranges){
    for(uint32_t i=0;i<count;i++){
        auto &r=ranges[i];
        if(!owns(context(d),r.memory) || !r.memory->mapped || !fits(r.memory->size,r.offset,r.size))return invalid;
    }
    return VK_SUCCESS;
}
VkResult VKAPI_CALL vkInvalidateMappedMemoryRanges(VkDevice d,uint32_t count,const VkMappedMemoryRange *r){return coherent(d,count,r);}
VkResult VKAPI_CALL vkFlushMappedMemoryRanges(VkDevice d,uint32_t count,const VkMappedMemoryRange *r){return coherent(d,count,r);}
void VKAPI_CALL vkGetDeviceMemoryCommitment(VkDevice d,VkDeviceMemory m,VkDeviceSize *n){*n=owns(context(d),m)?m->size:0;}

VkResult VKAPI_CALL vkCreateBuffer(VkDevice d,const VkBufferCreateInfo *a,const VkAllocationCallbacks *pa,VkBuffer *out){
    *out=nullptr;
    if(pa || a->pNext || a->flags || !a->size || a->size>maximum ||
       ((a->usage&(VK_BUFFER_USAGE_VERTEX_BUFFER_BIT|VK_BUFFER_USAGE_INDEX_BUFFER_BIT)) && a->size>(16u<<20)) ||
       ((a->usage&VK_BUFFER_USAGE_STORAGE_BUFFER_BIT) && (!context(d)->features.compute || a->size>(16u<<20))) ||
       !a->usage || (a->usage&~(VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT|VK_BUFFER_USAGE_TRANSFER_SRC_BIT|
       VK_BUFFER_USAGE_VERTEX_BUFFER_BIT|VK_BUFFER_USAGE_INDEX_BUFFER_BIT|VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT)) || a->sharingMode!=VK_SHARING_MODE_EXCLUSIVE)return unsupported;
    VkResult r=make(context(d),out);
    if(*out){(*out)->size=a->size;(*out)->usage=a->usage;}
    return r;
}
void VKAPI_CALL vkDestroyBuffer(VkDevice d,VkBuffer b,const VkAllocationCallbacks*){
    if(owns(context(d),b)){for(auto cache:b->cache)destroyStream(cache);b->binding.detach();delete b;}
}
void VKAPI_CALL vkGetBufferMemoryRequirements(VkDevice d,VkBuffer b,VkMemoryRequirements *out){
    *out=owns(context(d),b)?VkMemoryRequirements{(b->size+3)&~VkDeviceSize(3),4,2}:VkMemoryRequirements{};
}
VkResult VKAPI_CALL vkBindBufferMemory(VkDevice d,VkBuffer b,VkDeviceMemory m,VkDeviceSize offset){
    if(!owns(context(d),b) || !owns(context(d),m) || !m->base || b->binding.memory || offset%4)return invalid;
    VkMemoryRequirements req{};
    vkGetBufferMemoryRequirements(d,b,&req);
    if(!fits(m->size,offset,req.size))return invalid;
    b->binding.attach(m,offset,req.size);
    return VK_SUCCESS;
}

VkResult VKAPI_CALL vkCreateImage(VkDevice d,const VkImageCreateInfo *a,const VkAllocationCallbacks *pa,VkImage *out){
    *out=nullptr;
    auto e=a->extent;
    constexpr VkImageUsageFlags supported=VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    const auto caps=context(d)->features;
    bool depth=a->format==VK_FORMAT_D24_UNORM_S8_UINT;
    bool msaa=a->samples==VK_SAMPLE_COUNT_4_BIT;
    if(pa || a->pNext || a->flags || a->imageType!=VK_IMAGE_TYPE_2D ||
       (depth?(!caps.d24 || a->usage!=VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT):a->format!=format) ||
       (msaa && (!caps.msaa || a->mipLevels!=1 || (!depth && a->usage!=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) ||
          uint64_t(e.width)*e.height>maximum/16)) ||
       !e.width || !e.height || e.width>4096 || e.height>4096 || e.depth!=1 ||
       a->arrayLayers!=1 || !a->mipLevels || a->mipLevels>13 || !((e.width|e.height)>>(a->mipLevels-1)) ||
       (a->mipLevels>1 && (!(a->usage&VK_IMAGE_USAGE_SAMPLED_BIT) ||
          (a->usage&~(VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT)))) || (!msaa && a->samples!=VK_SAMPLE_COUNT_1_BIT) ||
       a->tiling!=VK_IMAGE_TILING_OPTIMAL || !a->usage || (!depth && (a->usage&~supported)) ||
       a->initialLayout!=VK_IMAGE_LAYOUT_UNDEFINED || a->sharingMode!=VK_SHARING_MODE_EXCLUSIVE)
        return VK_ERROR_FORMAT_NOT_SUPPORTED;
    VkResult r=make(context(d),out);
    if(*out){(*out)->depth=depth;(*out)->msaa=msaa;(*out)->levels=a->mipLevels;(*out)->extent={e.width,e.height};(*out)->usage=a->usage;}
    return r;
}
void VKAPI_CALL vkDestroyImage(VkDevice d,VkImage img,const VkAllocationCallbacks*){
    if(!owns(context(d),img))return;
#ifdef ZORN_WSI
    if(img->presentable)return; // The swapchain owns image and allocation.
#endif
    img->binding.detach();
    if(img->target)destroyTarget(img->ctx->backend,img->target);
    delete img;
}
void VKAPI_CALL vkGetImageMemoryRequirements(VkDevice d,VkImage img,VkMemoryRequirements *out){
    *out=owns(context(d),img)?VkMemoryRequirements{imageBytes(img),4096,1}:VkMemoryRequirements{};
}
VkResult VKAPI_CALL vkBindImageMemory(VkDevice d,VkImage img,VkDeviceMemory m,VkDeviceSize offset){
    if(!owns(context(d),img) || !owns(context(d),m) || m->type || img->target ||
       offset%4096 || !fits(m->size,offset,imageBytes(img)))return invalid;
    // A D3D texture owns distinct storage. Never represent overlapping
    // logical allocations as aliases backed by unrelated textures.
    for(Binding *b=m->bindings;b;b=b->next)
        if(offset<b->offset+b->size && b->offset<offset+imageBytes(img))return unsupported;
    Target *target{};
    auto e=img->extent;
    const bool readSource=(img->usage&VK_IMAGE_USAGE_TRANSFER_SRC_BIT)!=0;
#ifdef ZORN_WSI
    const bool presentable=img->presentable;
#else
    constexpr bool presentable=false;
#endif
    VkResult r=checked([&]{return createTarget(img->ctx->backend,e.width,e.height,&target,
                                               readSource,presentable,(img->usage&VK_IMAGE_USAGE_SAMPLED_BIT)!=0,img->levels,img->depth,img->msaa);});
    if(r!=VK_SUCCESS)return r;
    img->target=target;
    img->binding.attach(m,offset,imageBytes(img));
    return VK_SUCCESS;
}
VkResult VKAPI_CALL vkCreateImageView(VkDevice d,const VkImageViewCreateInfo *a,const VkAllocationCallbacks *pa,VkImageView *out){
    *out=nullptr;
    if(pa || a->pNext || a->flags || !owns(context(d),a->image) || a->format!=(a->image->depth?VK_FORMAT_D24_UNORM_S8_UINT:format) ||
       a->viewType!=VK_IMAGE_VIEW_TYPE_2D || !whole(a->subresourceRange,a->image->levels,a->image->depth) ||
       a->components.r || a->components.g || a->components.b || a->components.a)return unsupported;
    VkResult r=make(context(d),out);
    if(*out)(*out)->image=a->image;
    return r;
}
void VKAPI_CALL vkDestroyImageView(VkDevice d,VkImageView view,const VkAllocationCallbacks*){
    if(owns(context(d),view))delete view;
}

#include "descriptors.inc"
#include "extensions.inc"
#include "pipeline.inc"
#include "commands.inc"
#include "compute.inc"
#include "queue.inc"
#ifdef ZORN_WSI
#include "swapchain.inc"
#endif
#include "dispatch.inc"
} // namespace zrvk
