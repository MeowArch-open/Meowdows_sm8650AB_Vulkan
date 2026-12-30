// Driver-owned Win32 surfaces. The loader lazily creates one for this ICD,
// then unwraps it before forwarding vkCreateSwapchainKHR.
struct VkSurfaceKHR_T {
    VkIcdSurfaceWin32 win;
    VkInstance owner;
    DWORD thread;
    PFN_vkFreeFunction release;
    void *user;
};

namespace zrvk {
template<class T> static VkResult enumerate(const T *src,uint32_t length,uint32_t *count,T *dst){
    if(!count)return VK_ERROR_INITIALIZATION_FAILED;
    if(!dst){*count=length;return VK_SUCCESS;}
    if(*count>length)*count=length;
    if(*count)std::memcpy(dst,src,*count*sizeof(T));
    return *count<length?VK_INCOMPLETE:VK_SUCCESS;
}
static constexpr VkExtensionProperties instExt[]={
    {VK_KHR_SURFACE_EXTENSION_NAME,VK_KHR_SURFACE_SPEC_VERSION},
    {VK_KHR_WIN32_SURFACE_EXTENSION_NAME,VK_KHR_WIN32_SURFACE_SPEC_VERSION},
};
static DWORD windowThread(HWND window){
    DWORD pid=0;
    const auto tid=GetWindowThreadProcessId(window,&pid);
    return pid==GetCurrentProcessId()?tid:0;
}
VkResult surfaceInfo(VkSurfaceKHR s,void **hwnd,VkExtent2D *size){
    if(!hwnd || !size)return VK_ERROR_INITIALIZATION_FAILED;
    *hwnd=nullptr; *size={};
    if(!s || s->win.base.platform!=VK_ICD_WSI_PLATFORM_WIN32 ||
       !s->thread || s->thread!=windowThread(s->win.hwnd))return VK_ERROR_SURFACE_LOST_KHR;
    RECT r{};
    if(!GetClientRect(s->win.hwnd,&r))return VK_ERROR_SURFACE_LOST_KHR;
    *hwnd=s->win.hwnd;
    if(!IsIconic(s->win.hwnd) && r.right>r.left && r.bottom>r.top)
        *size={uint32_t(r.right-r.left),uint32_t(r.bottom-r.top)};
    return VK_SUCCESS;
}
static VkResult VKAPI_CALL vkCreateWin32SurfaceKHR(VkInstance i,const VkWin32SurfaceCreateInfoKHR *ci,
        const VkAllocationCallbacks *alloc,VkSurfaceKHR *out){
    if(!out)return VK_ERROR_INITIALIZATION_FAILED;
    *out=nullptr;
    if(!i || !i->gpu.win32 || !i->gpu.surface)return VK_ERROR_EXTENSION_NOT_PRESENT;
    if(!ci || ci->sType!=VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR || ci->flags)
        return VK_ERROR_INITIALIZATION_FAILED;
    const auto thread=windowThread(ci->hwnd);
    if(!thread)return VK_ERROR_SURFACE_LOST_KHR;
    if(alloc && (!alloc->pfnAllocation || !alloc->pfnFree))return VK_ERROR_INITIALIZATION_FAILED;
    void *mem=alloc?alloc->pfnAllocation(alloc->pUserData,sizeof(VkSurfaceKHR_T),alignof(VkSurfaceKHR_T),
        VK_SYSTEM_ALLOCATION_SCOPE_OBJECT) : ::operator new(sizeof(VkSurfaceKHR_T),std::nothrow);
    if(!mem)return VK_ERROR_OUT_OF_HOST_MEMORY;
    *out=new(mem) VkSurfaceKHR_T{{{VK_ICD_WSI_PLATFORM_WIN32},ci->hinstance,ci->hwnd},
        i,thread,alloc?alloc->pfnFree:nullptr,alloc?alloc->pUserData:nullptr};
    return VK_SUCCESS;
}
static void VKAPI_CALL vkDestroySurfaceKHR(VkInstance i,VkSurfaceKHR s,const VkAllocationCallbacks*){
    if(!s || i!=s->owner)return;
    const auto release=s->release;
    void *user=s->user;
    s->~VkSurfaceKHR_T();
    if(release)release(user,s);else ::operator delete(s);
}
static VkBool32 VKAPI_CALL vkGetPhysicalDeviceWin32PresentationSupportKHR(VkPhysicalDevice gpu,uint32_t family){
    return gpu && gpu->win32 && !family;
}
static VkResult extent(VkPhysicalDevice gpu,VkSurfaceKHR s,VkExtent2D &size){
    if(!s || !s->owner || gpu!=&s->owner->gpu)return VK_ERROR_SURFACE_LOST_KHR;
    void *hwnd=nullptr;
    return surfaceInfo(s,&hwnd,&size);
}
static VkResult VKAPI_CALL vkGetPhysicalDeviceSurfaceSupportKHR(VkPhysicalDevice gpu,uint32_t family,
        VkSurfaceKHR s,VkBool32 *out){
    if(!out)return VK_ERROR_INITIALIZATION_FAILED;
    VkExtent2D size{};
    VkResult r=extent(gpu,s,size);
    *out=r==VK_SUCCESS && !family;
    return r;
}
static VkResult VKAPI_CALL vkGetPhysicalDeviceSurfaceCapabilitiesKHR(VkPhysicalDevice gpu,VkSurfaceKHR s,
        VkSurfaceCapabilitiesKHR *out){
    if(!out)return VK_ERROR_INITIALIZATION_FAILED;
    *out={};
    auto r=extent(gpu,s,out->currentExtent);
    std::fprintf(stderr,"icd.surface.current=%ux%u result=%d\n",out->currentExtent.width,out->currentExtent.height,int(r));
    if(r!=VK_SUCCESS)return r;
    out->minImageCount=2;
    out->maxImageCount=3;
    out->minImageExtent={1,1};
    out->maxImageExtent={1920,3200};
    if(!out->currentExtent.width || !out->currentExtent.height)out->minImageExtent=out->maxImageExtent={};
    if(out->currentExtent.width>1920 || out->currentExtent.height>3200)return VK_ERROR_OUT_OF_DATE_KHR;
    out->maxImageArrayLayers=1;
    out->supportedTransforms=out->currentTransform=VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    out->supportedCompositeAlpha=VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    out->supportedUsageFlags=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT|
                             VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    return VK_SUCCESS;
}
static VkResult VKAPI_CALL vkGetPhysicalDeviceSurfaceFormatsKHR(VkPhysicalDevice gpu,VkSurfaceKHR s,
        uint32_t *n,VkSurfaceFormatKHR *data){
    VkExtent2D size{};
    const auto r=extent(gpu,s,size);
    constexpr VkSurfaceFormatKHR format{VK_FORMAT_R8G8B8A8_UNORM,VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};
    return r==VK_SUCCESS?enumerate(&format,1,n,data):r;
}
static VkResult VKAPI_CALL vkGetPhysicalDeviceSurfacePresentModesKHR(VkPhysicalDevice gpu,VkSurfaceKHR s,
        uint32_t *n,VkPresentModeKHR *data){
    VkExtent2D size{};
    const auto r=extent(gpu,s,size);
    constexpr VkPresentModeKHR mode=VK_PRESENT_MODE_FIFO_KHR;
    return r==VK_SUCCESS?enumerate(&mode,1,n,data):r;
}
static PFN_vkVoidFunction surfaceProc(VkInstance i,const char *name){
    if(!i || !name || !i->gpu.surface)return nullptr;
#define SURFACE_FN(fn) if(!std::strcmp(name,#fn)){PFN_##fn p=fn;return reinterpret_cast<PFN_vkVoidFunction>(p);}
    if(i->gpu.win32){
        SURFACE_FN(vkCreateWin32SurfaceKHR)
        SURFACE_FN(vkGetPhysicalDeviceWin32PresentationSupportKHR)
    }
    SURFACE_FN(vkDestroySurfaceKHR)
    SURFACE_FN(vkGetPhysicalDeviceSurfaceSupportKHR)
    SURFACE_FN(vkGetPhysicalDeviceSurfaceCapabilitiesKHR)
    SURFACE_FN(vkGetPhysicalDeviceSurfaceFormatsKHR)
    SURFACE_FN(vkGetPhysicalDeviceSurfacePresentModesKHR)
#undef SURFACE_FN
    return nullptr;
}
}
