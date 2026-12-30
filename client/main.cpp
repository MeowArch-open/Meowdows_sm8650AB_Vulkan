// Vulkan 1.0 offscreen and optional Win32 exercises. Resolve all calls through the loader so the
// test covers its actual dispatch tables and can run on desktop ICDs as well.
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <wchar.h>
#ifdef ZORN_WSI
#ifndef VK_USE_PLATFORM_WIN32_KHR
#define VK_USE_PLATFORM_WIN32_KHR 1
#endif
#define ZORN_CLIENT_WINDOW 1
#include <optional>
#endif
#else
#include <dlfcn.h>
#endif
#include <initializer_list>
#include <cmath>
#include <cstddef>
#include <stdlib.h>
#include <string.h>
#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES 1
#endif
#include <vulkan/vulkan.h>
#include "shaders.h"
#include "pixels.h"
#ifdef ZORN_CLIENT_WINDOW
#include "../witness.h"
#endif
#ifdef ZORN_TEST_PIXELS
#include "test_pixels.h"
#endif

namespace {
using pixels::Pass;
constexpr auto format=VK_FORMAT_R8G8B8A8_UNORM;
constexpr VkImageSubresourceRange color={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};

#define INSTANCE_API(X) \
 X(vkDestroyInstance) X(vkEnumeratePhysicalDevices) X(vkGetPhysicalDeviceProperties) \
 X(vkGetPhysicalDeviceQueueFamilyProperties) X(vkGetPhysicalDeviceMemoryProperties) \
 X(vkGetPhysicalDeviceFormatProperties) X(vkCreateDevice) X(vkGetDeviceProcAddr)
#define DEVICE_API(X) \
 X(vkDestroyDevice) X(vkGetDeviceQueue) X(vkDeviceWaitIdle) \
 X(vkCreateImage) X(vkDestroyImage) X(vkGetImageMemoryRequirements) X(vkBindImageMemory) \
 X(vkCreateBuffer) X(vkDestroyBuffer) X(vkGetBufferMemoryRequirements) X(vkBindBufferMemory) \
 X(vkAllocateMemory) X(vkFreeMemory) X(vkMapMemory) X(vkUnmapMemory) \
 X(vkCreateCommandPool) X(vkDestroyCommandPool) X(vkAllocateCommandBuffers) X(vkFreeCommandBuffers) \
 X(vkBeginCommandBuffer) X(vkEndCommandBuffer) X(vkCreateFence) X(vkDestroyFence) \
 X(vkQueueSubmit) X(vkWaitForFences) X(vkGetFenceStatus) \
 X(vkCmdClearColorImage) X(vkCmdPipelineBarrier) X(vkCmdCopyImageToBuffer)
#define DRAW_API(X) \
 X(vkCreateImageView) X(vkDestroyImageView) X(vkCreateRenderPass) X(vkDestroyRenderPass) \
 X(vkCreateFramebuffer) X(vkDestroyFramebuffer) X(vkCreateShaderModule) X(vkDestroyShaderModule) \
 X(vkCreatePipelineLayout) X(vkDestroyPipelineLayout) X(vkCreateGraphicsPipelines) X(vkDestroyPipeline) \
 X(vkCmdBeginRenderPass) X(vkCmdEndRenderPass) X(vkCmdBindPipeline) X(vkCmdSetViewport) \
 X(vkCmdBindVertexBuffers) X(vkCmdBindIndexBuffer) X(vkCmdDrawIndexed) X(vkCmdPushConstants) \
 X(vkGetBufferMemoryRequirements2KHR) X(vkGetImageMemoryRequirements2KHR) X(vkBindBufferMemory2KHR) X(vkBindImageMemory2KHR) \
 X(vkCreateDescriptorUpdateTemplateKHR) X(vkDestroyDescriptorUpdateTemplateKHR) X(vkUpdateDescriptorSetWithTemplateKHR) \
 X(vkCmdSetScissor) X(vkCmdDraw) \
 X(vkCreateSampler) X(vkDestroySampler) X(vkCreateDescriptorSetLayout) X(vkDestroyDescriptorSetLayout) \
 X(vkCreateDescriptorPool) X(vkDestroyDescriptorPool) X(vkAllocateDescriptorSets) X(vkUpdateDescriptorSets) \
 X(vkCmdBindDescriptorSets) X(vkCmdCopyBufferToImage)
#ifdef ZORN_CLIENT_WINDOW
#define SURFACE_API(X) \
 X(vkCreateWin32SurfaceKHR) X(vkGetPhysicalDeviceSurfaceSupportKHR) \
 X(vkGetPhysicalDeviceSurfaceCapabilitiesKHR) X(vkGetPhysicalDeviceSurfaceFormatsKHR) \
 X(vkGetPhysicalDeviceSurfacePresentModesKHR) X(vkDestroySurfaceKHR)
#define SWAP_API(X) \
 X(vkCreateSwapchainKHR) X(vkDestroySwapchainKHR) X(vkGetSwapchainImagesKHR) \
 X(vkAcquireNextImageKHR) X(vkQueuePresentKHR) X(vkCreateSemaphore) X(vkDestroySemaphore) \
 X(vkResetFences) X(vkResetCommandBuffer)
#else
#define SURFACE_API(X)
#define SWAP_API(X)
#endif
#define DECLARE(name) PFN_##name name;
DECLARE(vkGetInstanceProcAddr)
DECLARE(vkCreateInstance)
INSTANCE_API(DECLARE)
DEVICE_API(DECLARE)
DRAW_API(DECLARE)
SURFACE_API(DECLARE)
SWAP_API(DECLARE)
#undef DECLARE

template<class T> T info(VkStructureType s){
    T value{};
    value.sType=s;
    return value;
}
int failed(int code,const char *call,VkResult result=VK_ERROR_INITIALIZATION_FAILED){
    printf("vk.failure exit=%d operation=%s VkResult=%d\n",code,call,int(result));
    return code;
}
#define CHECK(code,call) do {const VkResult r_=(call); if(r_!=VK_SUCCESS)return failed(code,#call,r_);} while(false)
#define INIT_FN(code,get,obj,name) \
    name=reinterpret_cast<PFN_##name>(get(obj,#name)); \
    if(!name)return failed(code,"missing " #name);

struct Session {
    bool depth{},multi{},compute{};
#ifdef _WIN32
    HMODULE library{},driver{};
#else
    void *library{};
#endif
    VkInstance instance{};
    VkPhysicalDevice physical{};
    VkDevice device{};
    VkQueue queue{};
    VkPhysicalDeviceMemoryProperties memory{};
    uint32_t family=UINT32_MAX;

    ~Session(){
        if(device && vkDestroyDevice)vkDestroyDevice(device,nullptr);
        if(instance && vkDestroyInstance)vkDestroyInstance(instance,nullptr);
#ifdef _WIN32
        // Keep the supplied driver alive until all instances, their devices,
        // and the loader itself have been released.
        if(library)FreeLibrary(library);
        if(driver)FreeLibrary(driver);
#else
        if(library)dlclose(library);
#endif
    }
    int open(bool requireZorn){
#ifdef _WIN32
        // Resolve only the packaged Khronos loader next to the executable.
        wchar_t path[32768];
        DWORD n=GetModuleFileNameW(nullptr,path,sizeof(path)/sizeof(*path));
        if(!n || n>=sizeof(path)/sizeof(*path))return failed(10,"GetModuleFileNameW");
        auto *base=wcsrchr(path,L'\\');
        if(!base)return failed(10,"executable directory");
        const auto sibling=[&](const auto &name)->HMODULE{
            if(size_t(base-path)+1+sizeof(name)/sizeof(*name)>sizeof(path)/sizeof(*path)){
                SetLastError(ERROR_FILENAME_EXCED_RANGE);
                return nullptr;
            }
            memcpy(base+1,name,sizeof(name));
            return LoadLibraryExW(path,nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
        };
        library=sibling(L"vulkan-1.dll");
        if(!library){
            printf("vk.loader.error=%lu\n",GetLastError());
            return failed(11,"LoadLibraryExW");
        }
        FARPROC raw=GetProcAddress(library,"vkGetInstanceProcAddr");
        static_assert(sizeof(raw)==sizeof(vkGetInstanceProcAddr));
        memcpy(&vkGetInstanceProcAddr,&raw,sizeof(raw));
#else
        library=dlopen("libvulkan.so.1",RTLD_NOW|RTLD_LOCAL);
        if(!library){printf("vk.loader.error=%s\n",dlerror());return failed(11,"dlopen");}
        vkGetInstanceProcAddr=reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(library,"vkGetInstanceProcAddr"));
#endif
        if(!vkGetInstanceProcAddr)return failed(12,"missing vkGetInstanceProcAddr");
        INIT_FN(13,vkGetInstanceProcAddr,VK_NULL_HANDLE,vkCreateInstance)
        auto app=info<VkApplicationInfo>(VK_STRUCTURE_TYPE_APPLICATION_INFO);
        app.pApplicationName="Zorn offscreen";
        app.apiVersion=VK_API_VERSION_1_0;
        auto create=info<VkInstanceCreateInfo>(VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO);
        create.pApplicationInfo=&app;
#ifdef _WIN32
        // Pass the ICD entry point to the standard loader. All application
        // calls, including vkCreateInstance, still use the loader dispatch.
        wchar_t mode[2]{};
        auto direct=info<VkDirectDriverLoadingInfoLUNARG>(VK_STRUCTURE_TYPE_DIRECT_DRIVER_LOADING_INFO_LUNARG);
        auto list=info<VkDirectDriverLoadingListLUNARG>(VK_STRUCTURE_TYPE_DIRECT_DRIVER_LOADING_LIST_LUNARG);
        const char *extensions[3]{};
        create.ppEnabledExtensionNames=extensions;
#ifdef ZORN_CLIENT_WINDOW
        extensions[create.enabledExtensionCount++]=VK_KHR_SURFACE_EXTENSION_NAME;
        extensions[create.enabledExtensionCount++]=VK_KHR_WIN32_SURFACE_EXTENSION_NAME;
#endif
        if(GetEnvironmentVariableW(L"ZORN_DIRECT",mode,2)==1 && mode[0]==L'1'){
            puts("vk.loader.mode=direct-exclusive");
            driver=sibling(L"zorn-vk.dll");
            if(!driver){
                printf("vk.driver.error=%lu\n",GetLastError());
                return failed(24,"LoadLibraryExW zorn-vk.dll");
            }
            const FARPROC gipa=GetProcAddress(driver,"vk_icdGetInstanceProcAddr");
            if(!gipa)return failed(25,"missing vk_icdGetInstanceProcAddr");
            static_assert(sizeof(gipa)==sizeof(direct.pfnGetInstanceProcAddr));
            memcpy(&direct.pfnGetInstanceProcAddr,&gipa,sizeof(gipa));
            list.mode=VK_DIRECT_DRIVER_LOADING_MODE_EXCLUSIVE_LUNARG;
            list.driverCount=1;
            list.pDrivers=&direct;
            create.pNext=&list;
            extensions[create.enabledExtensionCount++]=VK_LUNARG_DIRECT_DRIVER_LOADING_EXTENSION_NAME;
        }else{
            puts("vk.loader.mode=manifest");
        }
#endif
        CHECK(14,vkCreateInstance(&create,nullptr,&instance));
#define LOAD_INSTANCE(name) INIT_FN(15,vkGetInstanceProcAddr,instance,name)
        INSTANCE_API(LOAD_INSTANCE)
        SURFACE_API(LOAD_INSTANCE)
#undef LOAD_INSTANCE
        VkPhysicalDevice adapters[32]{};
        uint32_t count=32;
        CHECK(16,vkEnumeratePhysicalDevices(instance,&count,adapters));
        for(uint32_t i=0;i<count;++i){
            VkPhysicalDeviceProperties props{};
            vkGetPhysicalDeviceProperties(adapters[i],&props);
            printf("vk.adapter index=%u name=%.255s id=%04x:%04x type=%d api=%u.%u.%u\n",
                   i,props.deviceName,props.vendorID,props.deviceID,int(props.deviceType),
                   VK_VERSION_MAJOR(props.apiVersion),VK_VERSION_MINOR(props.apiVersion),
                   VK_VERSION_PATCH(props.apiVersion));
            if(strncmp(props.deviceName,"Zorn",4)==0){physical=adapters[i];break;}
            if(!requireZorn && !physical && (props.deviceType==VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ||
                   props.deviceType==VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU))physical=adapters[i];
        }
        if(!physical)return failed(17,requireZorn?"no Zorn adapter":"no hardware GPU");
        VkQueueFamilyProperties families[32]{};
        count=32;
        vkGetPhysicalDeviceQueueFamilyProperties(physical,&count,families);
        for(uint32_t i=0;i<count;++i){
            if(families[i].queueCount && (families[i].queueFlags&VK_QUEUE_GRAPHICS_BIT)){
                family=i;
                break;
            }
        }
        if(family==UINT32_MAX)return failed(18,"no graphics queue");
        VkFormatProperties props{};
        vkGetPhysicalDeviceFormatProperties(physical,format,&props);
        if(!(props.optimalTilingFeatures&VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT))
            return failed(19,"no optimal RGBA8 color attachment");
        VkFormatProperties d24{},d32{};
        vkGetPhysicalDeviceFormatProperties(physical,VK_FORMAT_D24_UNORM_S8_UINT,&d24);
        vkGetPhysicalDeviceFormatProperties(physical,VK_FORMAT_D32_SFLOAT,&d32);
        VkPhysicalDeviceProperties limits{};
        vkGetPhysicalDeviceProperties(physical,&limits);
        depth=!!(d24.optimalTilingFeatures&VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT);
        multi=!!(limits.limits.framebufferColorSampleCounts&4);
        compute=!!(families[family].queueFlags&VK_QUEUE_COMPUTE_BIT);
        printf("vk.profile inputs=%u ubo=%u push=%u sampled=%u blend=%u d24s8=%u d32=%u samples=%u compute=%u\n",
          limits.limits.maxVertexInputAttributes,limits.limits.maxUniformBufferRange,
          limits.limits.maxPushConstantsSize,limits.limits.maxPerStageDescriptorSampledImages,
          unsigned(!!(props.optimalTilingFeatures&VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT)),
          unsigned(!!(d24.optimalTilingFeatures&VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)),
          unsigned(!!(d32.optimalTilingFeatures&VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)),
          limits.limits.framebufferColorSampleCounts,unsigned(!!(families[family].queueFlags&VK_QUEUE_COMPUTE_BIT)));
        vkGetPhysicalDeviceMemoryProperties(physical,&memory);
        const float priority=1.0f;
        auto q=info<VkDeviceQueueCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO);
        q.queueFamilyIndex=family;
        q.queueCount=1;
        q.pQueuePriorities=&priority;
        auto dc=info<VkDeviceCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO);
        dc.queueCreateInfoCount=1;
        dc.pQueueCreateInfos=&q;
        const char *features[]={
#ifdef ZORN_CLIENT_WINDOW
            VK_KHR_SWAPCHAIN_EXTENSION_NAME,
#endif
            VK_KHR_GET_MEMORY_REQUIREMENTS_2_EXTENSION_NAME,
            VK_KHR_BIND_MEMORY_2_EXTENSION_NAME,VK_KHR_DESCRIPTOR_UPDATE_TEMPLATE_EXTENSION_NAME};
        dc.enabledExtensionCount=sizeof(features)/sizeof(features[0]);
        dc.ppEnabledExtensionNames=features;
        CHECK(20,vkCreateDevice(physical,&dc,nullptr,&device));
#define LOAD_DEVICE(name) INIT_FN(21,vkGetDeviceProcAddr,device,name)
        DEVICE_API(LOAD_DEVICE)
        SWAP_API(LOAD_DEVICE)
#undef LOAD_DEVICE
        vkGetDeviceQueue(device,family,0,&queue);
        if(!queue)return failed(22,"no logical queue");
        printf("vk.device ready queue=%u heaps=%u memoryTypes=%u\n",family,
               memory.memoryHeapCount,memory.memoryTypeCount);
        return 0;
    }
    int loadDraw(){
#define LOAD_DRAW(name) INIT_FN(23,vkGetDeviceProcAddr,device,name)
        DRAW_API(LOAD_DRAW)
#undef LOAD_DRAW
        return 0;
    }
    int allocate(VkMemoryRequirements req,VkMemoryPropertyFlags required,VkDeviceMemory *out){
        auto ai=info<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
        ai.allocationSize=req.size;
        for(uint32_t i=0;i<memory.memoryTypeCount;++i){
            if((req.memoryTypeBits&(1u<<i)) && (memory.memoryTypes[i].propertyFlags&required)==required){
                ai.memoryTypeIndex=i;
                CHECK(31,vkAllocateMemory(device,&ai,nullptr,out));
                return 0;
            }
        }
        return failed(30,"no compatible memory type");
    }
};

#include "texture.h"
#include "scene.h"

struct Test {
    TextureFixture texture;
    Scene scene;
    Session &session;
    VkDevice device;
    VkExtent2D extent;
    VkImage image{};
    VkBuffer buffer{};
    VkDeviceMemory imageMemory{},hostMemory{};
    VkImageView view{};
    VkRenderPass renderPass{};
    VkFramebuffer framebuffer{};
    VkShaderModule vs{},fs{};
    VkPipelineLayout layout{};
    VkPipeline pipeline{};
    VkCommandPool pool{};
    VkCommandBuffer cmd{};
    VkFence fence{};
    Test(Session &s,VkExtent2D e):session(s),device(s.device),extent(e){}
    ~Test(){
        if(fence)vkDestroyFence(device,fence,nullptr);
        if(cmd)vkFreeCommandBuffers(device,pool,1,&cmd);
        if(pool)vkDestroyCommandPool(device,pool,nullptr);
        if(pipeline)vkDestroyPipeline(device,pipeline,nullptr);
        if(layout)vkDestroyPipelineLayout(device,layout,nullptr);
        if(fs)vkDestroyShaderModule(device,fs,nullptr);
        if(vs)vkDestroyShaderModule(device,vs,nullptr);
        if(framebuffer)vkDestroyFramebuffer(device,framebuffer,nullptr);
        if(renderPass)vkDestroyRenderPass(device,renderPass,nullptr);
        if(view)vkDestroyImageView(device,view,nullptr);
        if(buffer)vkDestroyBuffer(device,buffer,nullptr);
        if(image)vkDestroyImage(device,image,nullptr);
        if(hostMemory)vkFreeMemory(device,hostMemory,nullptr);
        if(imageMemory)vkFreeMemory(device,imageMemory,nullptr);
    }
    int resources(){
        auto ii=info<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
        ii.imageType=VK_IMAGE_TYPE_2D;
        ii.format=format;
        ii.extent={extent.width,extent.height,1};
        ii.mipLevels=ii.arrayLayers=1;
        ii.samples=VK_SAMPLE_COUNT_1_BIT;
        ii.tiling=VK_IMAGE_TILING_OPTIMAL;
        ii.usage=VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT|
                 VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        ii.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
        ii.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;
        CHECK(32,vkCreateImage(device,&ii,nullptr,&image));
        VkMemoryRequirements mr{};
        vkGetImageMemoryRequirements(device,image,&mr);
        if(auto rc=session.allocate(mr,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,&imageMemory))return rc;
        CHECK(33,vkBindImageMemory(device,image,imageMemory,0));
        auto bi=info<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
        bi.size=extent.width*extent.height*4;
        bi.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        bi.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
        CHECK(34,vkCreateBuffer(device,&bi,nullptr,&buffer));
        vkGetBufferMemoryRequirements(device,buffer,&mr);
        if(auto rc=session.allocate(mr,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                    &hostMemory))return rc;
        CHECK(35,vkBindBufferMemory(device,buffer,hostMemory,0));
        return 0;
    }
    int graphics(Pass pass,VkImage swapImage=VK_NULL_HANDLE){
        auto vi=info<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
        vi.image=swapImage?swapImage:image;
        vi.viewType=VK_IMAGE_VIEW_TYPE_2D;
        vi.format=format;
        vi.subresourceRange=color;
        CHECK(40,vkCreateImageView(device,&vi,nullptr,&view));
        VkAttachmentDescription attachment{};
        attachment.format=format;
        attachment.samples=VK_SAMPLE_COUNT_1_BIT;
        attachment.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR;
        attachment.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
        attachment.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        attachment.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
        attachment.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;
        attachment.finalLayout=swapImage?VK_IMAGE_LAYOUT_PRESENT_SRC_KHR:VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        const VkAttachmentReference reference{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount=1;
        subpass.pColorAttachments=&reference;
        auto rp=info<VkRenderPassCreateInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO);
        rp.attachmentCount=rp.subpassCount=1;
        rp.pAttachments=&attachment;
        rp.pSubpasses=&subpass;
        // Tie the initial layout transition to the acquire semaphore's
        // destination stage, including the loadOp clear on reused images.
        VkSubpassDependency acquire{};
        if(swapImage){
            acquire.srcSubpass=VK_SUBPASS_EXTERNAL;
            acquire.dstSubpass=0;
            acquire.srcStageMask=acquire.dstStageMask=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
            acquire.dstAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            rp.dependencyCount=1;
            rp.pDependencies=&acquire;
        }
        CHECK(41,vkCreateRenderPass(device,&rp,nullptr,&renderPass));
        auto fb=info<VkFramebufferCreateInfo>(VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO);
        fb.renderPass=renderPass;
        fb.attachmentCount=1;
        fb.pAttachments=&view;
        fb.width=extent.width;
        fb.height=extent.height;
        fb.layers=1;
        CHECK(42,vkCreateFramebuffer(device,&fb,nullptr,&framebuffer));
        auto sm=info<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
        if(pass==Pass::scene)if(int rc=scene.init(session))return rc;
        sm.pCode=scene.schema?shaders::mesh:shaders::vertex;
        sm.codeSize=scene.schema?sizeof(shaders::mesh):sizeof(shaders::vertex);
        CHECK(43,vkCreateShaderModule(device,&sm,nullptr,&vs));
        if(pass==Pass::texture)if(int rc=texture.init(session))return rc;
        sm.pCode=scene.schema?shaders::material:texture.schema?shaders::texture:pass==Pass::rgb?shaders::fragment:shaders::alternate;
        sm.codeSize=scene.schema?sizeof(shaders::material):texture.schema?sizeof(shaders::texture):pass==Pass::rgb?sizeof(shaders::fragment):sizeof(shaders::alternate);
        CHECK(44,vkCreateShaderModule(device,&sm,nullptr,&fs));
        auto pl=info<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
        if(texture.schema){
            pl.setLayoutCount=1;
            pl.pSetLayouts=&texture.schema;
        }
        VkPushConstantRange motion{Scene::stages,0,32};
        if(scene.schema){
            pl.setLayoutCount=1;pl.pSetLayouts=&scene.schema;
            pl.pushConstantRangeCount=1;pl.pPushConstantRanges=&motion;
        }
        CHECK(45,vkCreatePipelineLayout(device,&pl,nullptr,&layout));
        VkPipelineShaderStageCreateInfo stages[2]{};
        for(auto &s:stages){
            s.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            s.pName="main";
        }
        stages[0].stage=VK_SHADER_STAGE_VERTEX_BIT;
        stages[0].module=vs;
        stages[1].stage=VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[1].module=fs;
        auto input=info<VkPipelineVertexInputStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
        if(scene.schema){
            input.vertexBindingDescriptionCount=1;input.pVertexBindingDescriptions=&Scene::binding;
            input.vertexAttributeDescriptionCount=2;input.pVertexAttributeDescriptions=Scene::attributes;
        }
        auto assembly=info<VkPipelineInputAssemblyStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);
        assembly.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        auto vp=info<VkPipelineViewportStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO);
        vp.viewportCount=vp.scissorCount=1;
        auto raster=info<VkPipelineRasterizationStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO);
        raster.polygonMode=VK_POLYGON_MODE_FILL;
        raster.cullMode=VK_CULL_MODE_NONE;
        raster.frontFace=VK_FRONT_FACE_COUNTER_CLOCKWISE;
        raster.lineWidth=1.0f;
        auto ms=info<VkPipelineMultisampleStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO);
        ms.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState blend{};
        blend.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|
                             VK_COLOR_COMPONENT_B_BIT|VK_COLOR_COMPONENT_A_BIT;
        if(scene.schema){
            blend.blendEnable=VK_TRUE;
            blend.srcColorBlendFactor=VK_BLEND_FACTOR_SRC_ALPHA;
            blend.dstColorBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            blend.srcAlphaBlendFactor=VK_BLEND_FACTOR_ONE;
            blend.dstAlphaBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        }
        auto cb=info<VkPipelineColorBlendStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO);
        cb.attachmentCount=1;
        cb.pAttachments=&blend;
        const VkDynamicState dynamic[]={VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR};
        auto dyn=info<VkPipelineDynamicStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO);
        dyn.dynamicStateCount=2;
        dyn.pDynamicStates=dynamic;
        auto gp=info<VkGraphicsPipelineCreateInfo>(VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
        gp.stageCount=2;
        gp.pStages=stages;
        gp.pVertexInputState=&input;
        gp.pInputAssemblyState=&assembly;
        gp.pViewportState=&vp;
        gp.pRasterizationState=&raster;
        gp.pMultisampleState=&ms;
        gp.pColorBlendState=&cb;
        gp.pDynamicState=&dyn;
        gp.layout=layout;
        gp.renderPass=renderPass;
        gp.basePipelineIndex=-1;
        CHECK(46,vkCreateGraphicsPipelines(device,VK_NULL_HANDLE,1,&gp,nullptr,&pipeline));
        return 0;
    }
    void transition(VkImageLayout oldLayout,VkImageLayout nextLayout,
                    VkPipelineStageFlags src,VkAccessFlags write,VkAccessFlags next){
        auto b=info<VkImageMemoryBarrier>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER);
        b.srcAccessMask=write;
        b.dstAccessMask=next;
        b.oldLayout=oldLayout;
        b.newLayout=nextLayout;
        b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        b.image=image;
        b.subresourceRange=color;
        vkCmdPipelineBarrier(cmd,src,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&b);
    }
    void clear(){
        transition(VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,0,VK_ACCESS_TRANSFER_WRITE_BIT);
        const VkClearColorValue fill={{.75f,.25f,.5f,1.f}};
        vkCmdClearColorImage(cmd,image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&fill,1,&color);
        transition(VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_TRANSFER_READ_BIT);
    }
    void render(VkCommandBuffer recording,const VkViewport &viewport,const VkClearValue &background,float time=0){
        const VkRect2D area{{0,0},extent};
        auto begin=info<VkRenderPassBeginInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO);
        begin.renderPass=renderPass;
        begin.framebuffer=framebuffer;
        begin.renderArea=area;
        begin.clearValueCount=1;
        begin.pClearValues=&background;
        texture.prepare(recording);
        scene.prepare(recording);
        vkCmdBeginRenderPass(recording,&begin,VK_SUBPASS_CONTENTS_INLINE);
        vkCmdBindPipeline(recording,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline);
        vkCmdSetViewport(recording,0,1,&viewport);
        const uint32_t split=extent.width/2;
        for(unsigned i=0;i<(texture.schema?2u:1u);++i){
            auto clip=area;
            if(texture.schema){
                clip.offset.x=i?int32_t(split):0;
                clip.extent.width=i?extent.width-split:split;
                vkCmdBindDescriptorSets(recording,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,0,1,&texture.sets[i],0,nullptr);
            }
            vkCmdSetScissor(recording,0,1,&clip);
            if(scene.schema)scene.render(recording,layout,time);
            else vkCmdDraw(recording,3,1,0,0);
        }
        vkCmdEndRenderPass(recording);
    }
    void draw(unsigned tag=0){
        const VkViewport viewport{0,0,float(extent.width),float(extent.height),0,1};
        VkClearValue background{};
        if(tag){
            const auto fill=pixels::background(tag);
            background.color={{fill.r/255.f,fill.g/255.f,fill.b/255.f,1.f}};
        }else background.color={{.1f,.2f,.3f,1.f}};
        render(cmd,viewport,background);
        transition(VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                   VK_ACCESS_TRANSFER_READ_BIT);
    }
    int run(Pass pass,unsigned tag=0){
        printf("vk.begin pass=%s size=%ux%u\n",pixels::label(pass),extent.width,extent.height);
        if(int rc=resources())return rc;
        if(pass!=Pass::clear)if(int rc=graphics(pass))return rc;
        auto pi=info<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
        pi.queueFamilyIndex=session.family;
        CHECK(50,vkCreateCommandPool(device,&pi,nullptr,&pool));
        const int first=copyAndCheck(pass,tag,false);
        if(first<60 || first>64)return first;
        // A second explicit copy observes the same source, without a redraw.
        // Never turn a failed first verification into a successful result.
        vkFreeCommandBuffers(device,pool,1,&cmd);
        cmd=VK_NULL_HANDLE;
        vkDestroyFence(device,fence,nullptr);
        fence=VK_NULL_HANDLE;
        printf("vk.recopy tag=%u begin no_redraw=1\n",tag);
        const int second=copyAndCheck(pass,tag,true);
        printf("vk.recopy tag=%u first=%d second=%d\n",tag,first,second);
        if(second && (second<60 || second>64))return second;
        return first;
    }
    int copyAndCheck(Pass pass,unsigned tag,bool repeat){

        auto ci=info<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
        ci.commandPool=pool;
        ci.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ci.commandBufferCount=1;
        CHECK(51,vkAllocateCommandBuffers(device,&ci,&cmd));
        auto begin=info<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
        begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        CHECK(52,vkBeginCommandBuffer(cmd,&begin));
        if(!repeat){
            if(pass==Pass::clear)clear();
            else draw(tag);
        }
        VkBufferImageCopy region{};
        region.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
        region.imageExtent={extent.width,extent.height,1};
        vkCmdCopyImageToBuffer(cmd,image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,buffer,1,&region);
        auto host=info<VkBufferMemoryBarrier>(VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER);
        host.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        host.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        host.srcQueueFamilyIndex=host.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        host.buffer=buffer;
        host.size=extent.width*extent.height*4;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,
                             0,0,nullptr,1,&host,0,nullptr);
        CHECK(53,vkEndCommandBuffer(cmd));
        auto fi=info<VkFenceCreateInfo>(VK_STRUCTURE_TYPE_FENCE_CREATE_INFO);
        CHECK(54,vkCreateFence(device,&fi,nullptr,&fence));
        VkResult status=vkGetFenceStatus(device,fence);
        if(status!=VK_NOT_READY)return failed(55,"initial fence",status);
        auto submit=info<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
        submit.commandBufferCount=1;
        submit.pCommandBuffers=&cmd;
        printf("vk.submit pass=%s\n",pixels::label(pass));
        CHECK(56,vkQueueSubmit(session.queue,1,&submit,fence));
        status=vkWaitForFences(device,1,&fence,VK_TRUE,10000000000ULL);
        if(status!=VK_SUCCESS){
            // Pending command buffers cannot be destroyed or unmapped. Avoid
            // a second unbounded wait if the GPU failed to signal our fence.
            failed(57,"vkWaitForFences",status);
            fflush(stdout);
            _Exit(57);
        }
        CHECK(58,vkGetFenceStatus(device,fence));
        void *data=nullptr;
        CHECK(59,vkMapMemory(device,hostMemory,0,host.size,0,&data));
#ifdef ZORN_TEST_PIXELS
        // Break one sample solely in the instrumented host build. The new
        // staging copy must recover it, and the original failure must survive.
        if(data && !repeat && tag==6 && getenv("ZORN_TEST_BAD_SAMPLE"))
            static_cast<uint8_t*>(data)[0]^=0x80;
#endif
        const bool good=data && pixels::verify(pass,static_cast<const uint8_t*>(data),extent.width,extent.height,true,tag);
#ifdef ZORN_TEST_PIXELS
        if(good)pixels::negatives(pass,static_cast<const uint8_t*>(data),extent.width,extent.height,tag);
#endif
        vkUnmapMemory(device,hostMemory);
        if(!good)return failed(60+int(pass),"pixel comparison");
        return 0;
    }
};

#ifdef ZORN_CLIENT_WINDOW
#include "window.h"
#endif

#include "advanced.h"
int exercise(bool requireZorn){
    Session s;
    if(int rc=s.open(requireZorn))return rc;
    unsigned tested=0,failedCount=0,base=0;
    int firstError=0;
#ifdef ZORN_CLIENT_WINDOW
    if(!s.driver)base=22;
#endif
    auto exerciseImage=[&](Pass pass,VkExtent2D size){
        const unsigned tag=base+(++tested);
        printf("vk.case tag=%u\n",tag);
        Test test(s,size);
        const int rc=test.run(pass,tag);
        if(rc>=60 && rc<=64){
            if(!firstError)firstError=rc;
            ++failedCount;
            return 0;
        }
        return rc;
    };
    for(Pass pass:{Pass::clear,Pass::rgb,Pass::gbr}){
        if(pass==Pass::rgb)if(int rc=s.loadDraw())return rc;
        if(int rc=exerciseImage(pass,{128,96}))return rc;
        if(int rc=exerciseImage(pass,{173,109}))return rc;
    }
    if(int rc=exerciseImage(Pass::texture,{173,109}))return rc;
    if(int rc=exerciseImage(Pass::texture,{257,131}))return rc;
    if(int rc=exerciseImage(Pass::scene,{173,109}))return rc;
    if(int rc=exerciseImage(Pass::scene,{257,131}))return rc;
#ifdef ZORN_CLIENT_WINDOW
    if(_putenv_s("ZORN_VK_CAPTURE",""))return failed(74,"disable shader capture");
#endif
    // Preserve the original six cases, then exercise resource turnover on
    // repeated and alternating shaders, narrow and UBWC-eligible targets.
    for(unsigned cycle=0;cycle<3;++cycle){
        if(int rc=exerciseImage(Pass::gbr,{173,109}))return rc;
        if(int rc=exerciseImage(Pass::rgb,{173,109}))return rc;
        if(int rc=exerciseImage(Pass::gbr,{257,131}))return rc;
        if(int rc=exerciseImage(Pass::gbr,{173,109}))return rc;
    }
    CHECK(125,vkDeviceWaitIdle(s.device));
    printf("vk.offscreen cases=%u failed=%u samples=%u\n",tested,failedCount,tested*16);
    if(!firstError)puts("PASS Vulkan 1.0 offscreen clear, RGB and GBR triangles, textures and indexed materials, 22 fences, 352 samples");
    puts("vk.advanced.begin");
    if(s.depth)if(int rc=coverage(s,true,false))return rc;
    if(s.multi)if(int rc=coverage(s,false,true))return rc;
    if(s.depth && s.multi)if(int rc=coverage(s,true,true))return rc;
    if(s.compute)if(int rc=computeProbe(s))return rc;
    printf("vk.advanced.end depth=%s msaa=%s compute=%s\n",s.depth?"PASS":"SKIP",s.multi?"PASS":"SKIP",s.compute?"PASS":"SKIP");
#ifdef ZORN_CLIENT_WINDOW
    // Invalid pixels are evidence, not a reason to lose the WSI trace.
    // Device loss, timeouts and other API errors still terminate immediately.
    if(int rc=windowsExercise(s))return rc;
#endif
    return firstError;
}
} // namespace

#ifdef _WIN32
// QueueSubmit may itself block inside a display driver. Limit this test to
// its own child process without a service, elevation or a system-wide reset.
static int guarded(){
    wchar_t path[32768];
    const DWORD n=GetModuleFileNameW(nullptr,path,32768);
    if(!n || n>=32768)return failed(70,"executable path");
    STARTUPINFOW si{};
    si.cb=sizeof(si);
    si.dwFlags=STARTF_USESTDHANDLES;
    si.hStdInput=GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput=GetStdHandle(STD_OUTPUT_HANDLE);
    si.hStdError=GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION pi{};
    wchar_t args[]=L"ZornVk.exe";
    if(!CreateProcessW(path,args,nullptr,nullptr,TRUE,0,nullptr,nullptr,&si,&pi)){
        printf("vk.launch.error=%lu\n",GetLastError());
        return 71;
    }
    CloseHandle(pi.hThread);
    const DWORD wait=WaitForSingleObject(pi.hProcess,100000);
    DWORD result=72;
    if(wait!=WAIT_OBJECT_0){
        printf("vk.guard.wait=%lu timeout_ms=100000\n",wait);
        TerminateProcess(pi.hProcess,72);
        WaitForSingleObject(pi.hProcess,1500);
    }else if(!GetExitCodeProcess(pi.hProcess,&result)){
        result=73;
    }
    CloseHandle(pi.hProcess);
    printf("vk.guard.exit=0x%08lx\n",result);
    return int(result);
}
int main(int argc,char **argv){
#else
int main(){
#endif
    setvbuf(stdout,nullptr,_IONBF,0);
#ifdef _WIN32
    if(argc==2 && !strcmp(argv[1],"--guard"))return guarded();
#ifdef ZORN_CLIENT_WINDOW
    // Keep WSI and screen samples in the same physical-pixel coordinates.
    if(!SetProcessDPIAware() && !IsProcessDPIAware())return failed(75,"SetProcessDPIAware");
#endif
    constexpr bool requireZorn=true;
#else
    const bool requireZorn=getenv("ZORN_REQUIRE_ZORN")!=nullptr;
#endif
    if(int rc=exercise(requireZorn))return rc;
    return 0;
}
