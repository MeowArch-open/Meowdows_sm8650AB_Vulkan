// Process-local, Vulkan 1.0 subset. Never installed as a global ICD.
// All dispatchable handles start with the Khronos loader's dispatch word.
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define VK_USE_PLATFORM_WIN32_KHR 1
#endif
#include "bridge.h"
#include <vulkan/vk_icd.h>
#include <cstdio>
#include <cstring>
#include <new>
#include <cmath>

#ifdef _WIN32
#define EXPORT extern "C" __declspec(dllexport)
#else
#define EXPORT extern "C" __attribute__((visibility("default")))
#endif
struct VkPhysicalDevice_T {
    VK_LOADER_DATA loader;
    zrvk::Identity identity;
    bool surface{},win32{};
};
struct VkInstance_T { VK_LOADER_DATA loader; VkPhysicalDevice_T gpu; };
struct VkQueue_T { zrvk::Dispatch dispatch; };
struct VkDevice_T {
    zrvk::Dispatch dispatch;
    zrvk::Context data;
    VkQueue_T queue;
    bool requirements2{},bind2{},templates{};
};
static_assert(offsetof(VkDevice_T,dispatch)==0 && offsetof(VkQueue_T,dispatch)==0);

#if defined(_WIN32) && defined(ZORN_WSI)
#define ZORN_WIN32_SURFACE
#include "surface.inc"
#endif

EXPORT VkResult VKAPI_CALL vk_icdNegotiateLoaderICDInterfaceVersion(uint32_t *p) {
    if (!p || *p<4) return VK_ERROR_INCOMPATIBLE_DRIVER;
    if (*p>7) *p=7;
    return VK_SUCCESS;
}
EXPORT PFN_vkVoidFunction VKAPI_CALL vk_icdGetPhysicalDeviceProcAddr(VkInstance,const char *) {
    return nullptr; // No unknown physical-device extension entry points.
}
EXPORT PFN_vkVoidFunction VKAPI_CALL vk_icdGetInstanceProcAddr(VkInstance,const char *);

namespace zrvk {
static VkResult VKAPI_CALL vkEnumerateInstanceExtensionProperties(
        const char *layer,uint32_t *n,VkExtensionProperties *v) {
    if (layer) return VK_ERROR_LAYER_NOT_PRESENT;
    if (!n) return VK_ERROR_INITIALIZATION_FAILED;
#ifdef ZORN_WIN32_SURFACE
    return enumerate(instExt,2,n,v);
#else
    (void)v;
    *n=0;
    return VK_SUCCESS;
#endif
}
static constexpr VkExtensionProperties devExt[]={
#ifdef ZORN_WIN32_SURFACE
    {VK_KHR_SWAPCHAIN_EXTENSION_NAME,VK_KHR_SWAPCHAIN_SPEC_VERSION},
#endif
    {VK_KHR_GET_MEMORY_REQUIREMENTS_2_EXTENSION_NAME,VK_KHR_GET_MEMORY_REQUIREMENTS_2_SPEC_VERSION},
    {VK_KHR_BIND_MEMORY_2_EXTENSION_NAME,VK_KHR_BIND_MEMORY_2_SPEC_VERSION},
    {VK_KHR_DESCRIPTOR_UPDATE_TEMPLATE_EXTENSION_NAME,VK_KHR_DESCRIPTOR_UPDATE_TEMPLATE_SPEC_VERSION}
};
static VkResult VKAPI_CALL vkEnumerateDeviceExtensionProperties(
        VkPhysicalDevice,const char *layer,uint32_t *n,VkExtensionProperties *v) {
    if(layer)return VK_ERROR_LAYER_NOT_PRESENT;
    if(!n)return VK_ERROR_INITIALIZATION_FAILED;
    constexpr uint32_t count=sizeof(devExt)/sizeof(devExt[0]);
    if(!v){*n=count;return VK_SUCCESS;}
    if(*n>count)*n=count;
    std::memcpy(v,devExt,*n*sizeof(*v));
    return *n<count?VK_INCOMPLETE:VK_SUCCESS;
}
static VkResult VKAPI_CALL vkCreateInstance(const VkInstanceCreateInfo *ci,
        const VkAllocationCallbacks *,VkInstance *out) {
    if (!out || !ci || ci->sType!=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO)
        return VK_ERROR_INITIALIZATION_FAILED;
    *out=nullptr;
    bool surface=false,win32=false;
    for(uint32_t j=0;j<ci->enabledExtensionCount;++j){
#ifdef ZORN_WIN32_SURFACE
        const auto name=ci->ppEnabledExtensionNames[j];
        if(!std::strcmp(name,VK_KHR_SURFACE_EXTENSION_NAME)){surface=true;continue;}
        if(!std::strcmp(name,VK_KHR_WIN32_SURFACE_EXTENSION_NAME)){win32=true;continue;}
#endif
        return VK_ERROR_EXTENSION_NOT_PRESENT;
    }
    if(win32 && !surface)return VK_ERROR_EXTENSION_NOT_PRESENT;
    // Loader layers are not driver layers. The loader may forward their names.
    VkInstance instance=new(std::nothrow) VkInstance_T{};
    if (!instance) return VK_ERROR_OUT_OF_HOST_MEMORY;
    instance->gpu.surface=surface;instance->gpu.win32=win32;
    set_loader_magic_value(instance);
    set_loader_magic_value(&instance->gpu);
    Backend *test=nullptr;
    VkResult r=openBackend(&test,&instance->gpu.identity);
    if (r!=VK_SUCCESS) {
        std::fprintf(stderr,"icd.adapter.open=%d\n",int(r));
        delete instance;
        return r;
    }
    closeBackend(test);
    auto &id=instance->gpu.identity;
    std::fprintf(stderr,"icd.adapter=%s vendor=%08x device=%08x luid=%016llx\n",
                 id.description,id.vendor,id.device,(unsigned long long)id.luid);
    *out=instance;
    return VK_SUCCESS;
}
static void VKAPI_CALL vkDestroyInstance(VkInstance i,const VkAllocationCallbacks *) {delete i;}
static VkResult VKAPI_CALL vkEnumeratePhysicalDevices(VkInstance i,uint32_t *n,VkPhysicalDevice *out) {
    if(!i || !n)return VK_ERROR_INITIALIZATION_FAILED;
    if(out && !*n)return VK_INCOMPLETE;
    if(out)*out=&i->gpu;
    *n=1;return VK_SUCCESS;
}
static void VKAPI_CALL vkGetPhysicalDeviceFeatures(VkPhysicalDevice,VkPhysicalDeviceFeatures *out) {
    *out={};
}
static void VKAPI_CALL vkGetPhysicalDeviceProperties(VkPhysicalDevice gpu,VkPhysicalDeviceProperties *p) {
    *p={};
    p->apiVersion=VK_API_VERSION_1_0;
    p->driverVersion=VK_MAKE_VERSION(0,1,282);
    p->vendorID=gpu->identity.vendor;p->deviceID=gpu->identity.device;
    p->deviceType=VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;
    std::snprintf(p->deviceName,sizeof(p->deviceName),"Zorn G282 Vulkan (%.*s)",192,gpu->identity.description);
    auto &s=p->limits;
    s.maxImageDimension2D=s.maxFramebufferWidth=s.maxFramebufferHeight=4096;
    s.maxImageArrayLayers=s.maxFramebufferLayers=s.maxColorAttachments=s.maxFragmentOutputAttachments=1;
    s.maxVertexOutputComponents=s.maxFragmentInputComponents=maxInputs*4;
    s.maxVertexInputAttributes=maxInputs;s.maxVertexInputBindings=slots;
    s.maxVertexInputBindingStride=2048;s.maxVertexInputAttributeOffset=2047;
    s.maxDrawIndexedIndexValue=0x00ffffff;
    s.maxPushConstantsSize=pushSize;s.maxUniformBufferRange=65536;
    s.maxDescriptorSetUniformBuffers=s.maxPerStageDescriptorUniformBuffers=slots;
    s.maxViewports=1;
    s.maxBoundDescriptorSets=1;
    s.maxPerStageDescriptorSamplers=s.maxDescriptorSetSamplers=slots;
    s.maxPerStageDescriptorSampledImages=s.maxDescriptorSetSampledImages=slots;
    s.maxPerStageResources=maxBindings;
    s.maxSamplerAllocationCount=4096;
    s.sampledImageColorSampleCounts=VK_SAMPLE_COUNT_1_BIT;
    s.maxViewportDimensions[0]=s.maxViewportDimensions[1]=4096;
    s.viewportBoundsRange[1]=4096;
    s.maxMemoryAllocationCount=4096;
    auto caps=gpu->identity.features;
    if(caps.compute){
        s.maxStorageBufferRange=16u<<20;
        s.maxDescriptorSetStorageBuffers=s.maxPerStageDescriptorStorageBuffers=1;
        s.maxComputeSharedMemorySize=32768;
        s.maxComputeWorkGroupInvocations=1024;
        for(unsigned i=0;i<3;i++){
            s.maxComputeWorkGroupSize[i]=i==2?64:1024;
            s.maxComputeWorkGroupCount[i]=65535;
        }
        s.minStorageBufferOffsetAlignment=16;
    }
    s.framebufferColorSampleCounts=caps.samples();
    if(caps.d24)s.framebufferDepthSampleCounts=s.framebufferStencilSampleCounts=caps.samples();
    s.minMemoryMapAlignment=64;
    s.optimalBufferCopyRowPitchAlignment=4;s.optimalBufferCopyOffsetAlignment=4;
    s.minTexelBufferOffsetAlignment=s.minStorageBufferOffsetAlignment=1;s.minUniformBufferOffsetAlignment=16;
    s.bufferImageGranularity=1;s.nonCoherentAtomSize=1;
    s.lineWidthRange[0]=s.lineWidthRange[1]=1;
    s.pointSizeRange[0]=s.pointSizeRange[1]=1;
    s.timestampPeriod=1;
}
static void VKAPI_CALL vkGetPhysicalDeviceQueueFamilyProperties(
        VkPhysicalDevice gpu,uint32_t *count,VkQueueFamilyProperties *out) {
    if (!out) {*count=1;return;}
    if (*count) {
        *count=1;
        *out={VK_QUEUE_GRAPHICS_BIT|VK_QUEUE_TRANSFER_BIT,1,0,{0,0,0}};
        if(gpu->identity.features.compute)out->queueFlags|=VK_QUEUE_COMPUTE_BIT;
    }
}
static void VKAPI_CALL vkGetPhysicalDeviceMemoryProperties(VkPhysicalDevice,VkPhysicalDeviceMemoryProperties *p) {
    *p={};
    p->memoryHeapCount=1;
    p->memoryHeaps[0]={256ull<<20,VK_MEMORY_HEAP_DEVICE_LOCAL_BIT};
    p->memoryTypeCount=2;
    p->memoryTypes[0]={VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,0};
    p->memoryTypes[1]={VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT|
                       VK_MEMORY_PROPERTY_HOST_CACHED_BIT,0};
}
static void VKAPI_CALL vkGetPhysicalDeviceFormatProperties(
        VkPhysicalDevice gpu,VkFormat f,VkFormatProperties *p) {
    *p={};
    if(f==VK_FORMAT_R32_SFLOAT || f==VK_FORMAT_R32G32_SFLOAT || f==VK_FORMAT_R32G32B32_SFLOAT ||
       f==VK_FORMAT_R32G32B32A32_SFLOAT || f==VK_FORMAT_R8G8B8A8_UNORM)
        p->bufferFeatures=VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT;
    if(f==VK_FORMAT_D24_UNORM_S8_UINT && gpu->identity.features.d24)
        p->optimalTilingFeatures=VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT;
    if (f==VK_FORMAT_R8G8B8A8_UNORM)
        p->optimalTilingFeatures=VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT |
            VK_FORMAT_FEATURE_TRANSFER_SRC_BIT|VK_FORMAT_FEATURE_TRANSFER_DST_BIT|
            VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT|VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
}
static VkResult VKAPI_CALL vkGetPhysicalDeviceImageFormatProperties(VkPhysicalDevice gpu,
        VkFormat format,VkImageType type,VkImageTiling tiling,VkImageUsageFlags usage,
        VkImageCreateFlags flags,VkImageFormatProperties *out) {
    *out={};
    auto caps=gpu->identity.features;
    if(format==VK_FORMAT_D24_UNORM_S8_UINT && caps.d24 && !flags &&
       type==VK_IMAGE_TYPE_2D && tiling==VK_IMAGE_TILING_OPTIMAL &&
       usage==VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT){
        *out={{4096,4096,1},1,1,caps.samples(),64ull<<20};
        return VK_SUCCESS;
    }
    if(format!=VK_FORMAT_R8G8B8A8_UNORM || type!=VK_IMAGE_TYPE_2D || tiling!=VK_IMAGE_TILING_OPTIMAL ||
        flags || !usage || (usage & ~(VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT|
                                       VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT)))return VK_ERROR_FORMAT_NOT_SUPPORTED;
    const bool chain=(usage&VK_IMAGE_USAGE_SAMPLED_BIT) &&
                     !(usage&~(VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT));
    *out={{4096,4096,1},chain?13u:1u,1,usage==VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT?caps.samples():1u,64ull<<20};
    return VK_SUCCESS;
}
static void VKAPI_CALL vkGetPhysicalDeviceSparseImageFormatProperties(VkPhysicalDevice,VkFormat,
        VkImageType,VkSampleCountFlagBits,VkImageUsageFlags,VkImageTiling,
        uint32_t *count,VkSparseImageFormatProperties *) {*count=0;}
static VkResult VKAPI_CALL vkCreateDevice(VkPhysicalDevice gpu,const VkDeviceCreateInfo *ci,
        const VkAllocationCallbacks *,VkDevice *out) {
    if(!gpu || !ci || !out || ci->sType!=VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO)
        return VK_ERROR_INITIALIZATION_FAILED;
    *out=nullptr;
    bool req=false,bind=false,templates=false;
#ifdef ZORN_WIN32_SURFACE
    bool swap=false;
#endif
    for(uint32_t j=0;j<ci->enabledExtensionCount;++j){
        auto name=ci->ppEnabledExtensionNames[j];
        if(!std::strcmp(name,VK_KHR_GET_MEMORY_REQUIREMENTS_2_EXTENSION_NAME)){req=true;continue;}
        if(!std::strcmp(name,VK_KHR_BIND_MEMORY_2_EXTENSION_NAME)){bind=true;continue;}
        if(!std::strcmp(name,VK_KHR_DESCRIPTOR_UPDATE_TEMPLATE_EXTENSION_NAME)){templates=true;continue;}
#ifdef ZORN_WIN32_SURFACE
        if(gpu->surface && !std::strcmp(name,VK_KHR_SWAPCHAIN_EXTENSION_NAME)){swap=true;continue;}
#endif
        return VK_ERROR_EXTENSION_NOT_PRESENT;
    }
    if(ci->pEnabledFeatures){
        VkPhysicalDeviceFeatures none{};
        if(std::memcmp(&none,ci->pEnabledFeatures,sizeof none))return VK_ERROR_FEATURE_NOT_PRESENT;
    }
    for(auto *it=static_cast<const VkBaseInStructure*>(ci->pNext);it;it=it->pNext)
        if(it->sType!=VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO)return VK_ERROR_FEATURE_NOT_PRESENT;
    if(ci->queueCreateInfoCount!=1 || !ci->pQueueCreateInfos)return VK_ERROR_INITIALIZATION_FAILED;
    auto &q=ci->pQueueCreateInfos[0];
    if(q.sType!=VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO || q.queueCount!=1 || q.queueFamilyIndex ||
       q.flags || !q.pQueuePriorities || !(q.pQueuePriorities[0]>=0 && q.pQueuePriorities[0]<=1))
        return VK_ERROR_INITIALIZATION_FAILED;
    auto d=new(std::nothrow) VkDevice_T{};
    if(!d)return VK_ERROR_OUT_OF_HOST_MEMORY;
    set_loader_magic_value(d);set_loader_magic_value(&d->queue);
    d->requirements2=req;d->bind2=bind;d->templates=templates;
    d->dispatch.ctx=d->queue.dispatch.ctx=&d->data;
#ifdef ZORN_WIN32_SURFACE
    d->data.swapchain=swap;
#endif
    Identity id{};
    VkResult r=openBackend(&d->data.backend,&id);
    if(r!=VK_SUCCESS){ delete d;return r; }
    auto caps=gpu->identity.features;
    d->data.features=id.features;
    if(caps.d24!=id.features.d24 || caps.msaa!=id.features.msaa || caps.compute!=id.features.compute ||
       id.luid!=gpu->identity.luid || id.vendor!=gpu->identity.vendor || id.device!=gpu->identity.device){
        closeBackend(d->data.backend);delete d;return VK_ERROR_DEVICE_LOST;
    }
    *out=d;return VK_SUCCESS;
}
static void VKAPI_CALL vkDestroyDevice(VkDevice d,const VkAllocationCallbacks *) {
    if(!d)return;
    std::fprintf(stderr,"icd.device.release reserved=%llu\n",(unsigned long long)d->data.reservedBytes);
    closeBackend(d->data.backend);delete d;
}
static void VKAPI_CALL vkGetDeviceQueue(VkDevice d,uint32_t family,uint32_t index,VkQueue *out) {
    if(out)*out=(d && !family && !index)?&d->queue:nullptr;
}
#define PROC(fn) if(!strcmp(name,#fn)){PFN_##fn p=fn;return reinterpret_cast<PFN_vkVoidFunction>(p);}
static PFN_vkVoidFunction VKAPI_CALL vkGetDeviceProcAddr([[maybe_unused]] VkDevice d,const char *name) {
    if(!name)return nullptr;
    PROC(vkGetDeviceProcAddr)
    PROC(vkDestroyDevice)
    PROC(vkGetDeviceQueue)
#ifdef ZORN_WIN32_SURFACE
    if(!d || d->data.swapchain)
        if(auto p=swapchainProc(name))return p;
#endif
    if(d){
        if(!d->requirements2 && (!strcmp(name,"vkGetImageMemoryRequirements2KHR") ||
           !strcmp(name,"vkGetBufferMemoryRequirements2KHR") || !strcmp(name,"vkGetImageSparseMemoryRequirements2KHR")))return nullptr;
        if(!d->bind2 && (!strcmp(name,"vkBindImageMemory2KHR") || !strcmp(name,"vkBindBufferMemory2KHR")))return nullptr;
        if(!d->templates && (!strcmp(name,"vkCreateDescriptorUpdateTemplateKHR") ||
           !strcmp(name,"vkDestroyDescriptorUpdateTemplateKHR") || !strcmp(name,"vkUpdateDescriptorSetWithTemplateKHR")))return nullptr;
    }
    return deviceProc(name);
}
static PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance i,const char *name) {
    if(!name)return nullptr;
    PROC(vkGetInstanceProcAddr)
    PROC(vkCreateInstance)
    PROC(vkEnumerateInstanceExtensionProperties)
    if(!i)return nullptr;
    PROC(vkDestroyInstance)
    PROC(vkEnumeratePhysicalDevices)
    PROC(vkGetPhysicalDeviceFeatures)
    PROC(vkGetPhysicalDeviceFormatProperties)
    PROC(vkGetPhysicalDeviceImageFormatProperties)
    PROC(vkGetPhysicalDeviceProperties)
    PROC(vkGetPhysicalDeviceQueueFamilyProperties)
    PROC(vkGetPhysicalDeviceMemoryProperties)
    PROC(vkCreateDevice)
    PROC(vkEnumerateDeviceExtensionProperties)
    PROC(vkGetPhysicalDeviceSparseImageFormatProperties)
#ifdef ZORN_WIN32_SURFACE
    if(auto p=surfaceProc(i,name))return p;
#endif
    return vkGetDeviceProcAddr(nullptr,name);
}
#undef PROC
}
#ifdef _WIN32
EXPORT VkResult VKAPI_CALL vk_icdEnumerateAdapterPhysicalDevices(VkInstance i,LUID id,
        uint32_t *count,VkPhysicalDevice *out) {
    if(!i || !count)return VK_ERROR_INITIALIZATION_FAILED;
    if(i->gpu.identity.luid!=((uint64_t(uint32_t(id.HighPart))<<32)|id.LowPart)){
        *count=0;return VK_SUCCESS;
    }
    return zrvk::vkEnumeratePhysicalDevices(i,count,out);
}
#endif
EXPORT PFN_vkVoidFunction VKAPI_CALL vk_icdGetInstanceProcAddr(VkInstance i,const char *name) {
    if(!name)return nullptr;
    if(!strcmp(name,"vk_icdNegotiateLoaderICDInterfaceVersion"))
        return reinterpret_cast<PFN_vkVoidFunction>(vk_icdNegotiateLoaderICDInterfaceVersion);
    if(!strcmp(name,"vk_icdGetPhysicalDeviceProcAddr"))
        return reinterpret_cast<PFN_vkVoidFunction>(vk_icdGetPhysicalDeviceProcAddr);
#ifdef _WIN32
    if(!strcmp(name,"vk_icdEnumerateAdapterPhysicalDevices"))
        return reinterpret_cast<PFN_vkVoidFunction>(vk_icdEnumerateAdapterPhysicalDevices);
#endif
    return zrvk::vkGetInstanceProcAddr(i,name);
}
