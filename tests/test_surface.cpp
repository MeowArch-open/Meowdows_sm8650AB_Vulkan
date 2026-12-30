// Isolate extension negotiation and HWND lifetime from the GPU backend.
#include "../icd.cpp"
#include <cassert>
namespace zrvk {
VkResult openBackend(Backend **b,Identity *id){*b=nullptr;*id={};return VK_SUCCESS;}
void closeBackend(Backend*){}
PFN_vkVoidFunction deviceProc(const char*){return nullptr;}
static void VKAPI_CALL dummy(){}
PFN_vkVoidFunction swapchainProc(const char* name){return !strcmp(name,"vkQueuePresentKHR")?dummy:nullptr;}
}
int main(){
    using namespace zrvk;
    uint32_t n=0;
    VkExtensionProperties p[4]{};
    assert(vkEnumerateInstanceExtensionProperties(nullptr,&n,nullptr)==VK_SUCCESS && n==2);
    n=1;
    assert(vkEnumerateInstanceExtensionProperties(nullptr,&n,p)==VK_INCOMPLETE && n==1);
    n=3;
    assert(vkEnumerateInstanceExtensionProperties(nullptr,&n,p)==VK_SUCCESS && n==2);
    assert(!strcmp(p[0].extensionName,VK_KHR_SURFACE_EXTENSION_NAME));
    assert(!strcmp(p[1].extensionName,VK_KHR_WIN32_SURFACE_EXTENSION_NAME));
    VkInstanceCreateInfo ci{};
    ci.sType=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    const char *ext[]={VK_KHR_SURFACE_EXTENSION_NAME,VK_KHR_WIN32_SURFACE_EXTENSION_NAME,"VK_ZORN_invalid"};
    ci.ppEnabledExtensionNames=ext;
    VkInstance i{};
    ci.enabledExtensionCount=3;
    assert(vkCreateInstance(&ci,nullptr,&i)==VK_ERROR_EXTENSION_NOT_PRESENT && !i);
    ci.enabledExtensionCount=0;
    assert(vkCreateInstance(&ci,nullptr,&i)==VK_SUCCESS);
    assert(!vkGetInstanceProcAddr(i,"vkCreateWin32SurfaceKHR"));
    vkDestroyInstance(i,nullptr);
    ci.enabledExtensionCount=2;
    assert(vkCreateInstance(&ci,nullptr,&i)==VK_SUCCESS);
    assert(vkGetInstanceProcAddr(i,"vkCreateWin32SurfaceKHR"));
    assert(vkGetInstanceProcAddr(i,"vkQueuePresentKHR"));
    n=0;
    assert(vkEnumerateDeviceExtensionProperties(&i->gpu,nullptr,&n,nullptr)==VK_SUCCESS && n==4);
    assert(vkEnumerateDeviceExtensionProperties(&i->gpu,nullptr,&n,p)==VK_SUCCESS && !strcmp(p[0].extensionName,VK_KHR_SWAPCHAIN_EXTENSION_NAME));
    VkDevice_T dev{};
    assert(!vkGetDeviceProcAddr(&dev,"vkQueuePresentKHR"));
    dev.data.swapchain=true;
    assert(vkGetDeviceProcAddr(&dev,"vkQueuePresentKHR"));
    VkWin32SurfaceCreateInfoKHR win{};
    win.sType=VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
    win.hinstance=GetModuleHandleW(nullptr);
    VkSurfaceKHR s{};
    assert(vkCreateWin32SurfaceKHR(i,&win,nullptr,&s)==VK_ERROR_SURFACE_LOST_KHR && !s);
    win.hwnd=CreateWindowExW(0,L"STATIC",L"Zorn G282 surface test",WS_POPUP,0,0,451,301,nullptr,nullptr,win.hinstance,nullptr);
    assert(win.hwnd);
    assert(vkCreateWin32SurfaceKHR(i,&win,nullptr,&s)==VK_SUCCESS);
    VkBool32 supported{};
    assert(vkGetPhysicalDeviceSurfaceSupportKHR(&i->gpu,0,s,&supported)==VK_SUCCESS && supported);
    assert(vkGetPhysicalDeviceSurfaceSupportKHR(&i->gpu,1,s,&supported)==VK_SUCCESS && !supported);
    VkSurfaceCapabilitiesKHR caps{};
    assert(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(&i->gpu,s,&caps)==VK_SUCCESS &&
           caps.currentExtent.width==451 && caps.currentExtent.height==301 && caps.maxImageExtent.width==1920);
    n=0;
    VkSurfaceFormatKHR f{};
    assert(vkGetPhysicalDeviceSurfaceFormatsKHR(&i->gpu,s,&n,&f)==VK_INCOMPLETE && !n);
    n=1;
    assert(vkGetPhysicalDeviceSurfaceFormatsKHR(&i->gpu,s,&n,&f)==VK_SUCCESS && f.format==VK_FORMAT_R8G8B8A8_UNORM);
    VkPresentModeKHR mode{};
    assert(vkGetPhysicalDeviceSurfacePresentModesKHR(&i->gpu,s,&n,&mode)==VK_SUCCESS && mode==VK_PRESENT_MODE_FIFO_KHR);
    assert(SetWindowPos(win.hwnd,nullptr,0,0,590,330,SWP_NOACTIVATE|SWP_NOZORDER));
    assert(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(&i->gpu,s,&caps)==VK_SUCCESS && caps.currentExtent.width==590);
    assert(DestroyWindow(win.hwnd));
    assert(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(&i->gpu,s,&caps)==VK_ERROR_SURFACE_LOST_KHR);
    vkDestroySurfaceKHR(i,s,nullptr);
    vkDestroyInstance(i,nullptr);
    puts("PASS Win32 surface negotiation, disabled extensions, 451x301 and resize, rejected stale HWND");
}
