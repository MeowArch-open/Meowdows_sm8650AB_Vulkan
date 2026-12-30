// Host-only state machine. Uses production runtime and PFNs without Windows
// or a loader. The native window and GPU backend are instrumented stubs.
#include "../runtime.cpp"
#include "mock.cpp"
#include <cstdio>

struct VkSurfaceKHR_T {
    VkExtent2D client{411,257};
    bool lost{};
};
namespace zrvk {
struct Window {VkSurfaceKHR surface;VkExtent2D extent;};
static unsigned windows,created,resized,presented;
static VkResult presentResult=VK_SUCCESS,resizeResult=VK_SUCCESS;
VkResult surfaceInfo(VkSurfaceKHR s,void **window,VkExtent2D *size){
    if(s->lost)return VK_ERROR_SURFACE_LOST_KHR;
    *window=s;*size=s->client;return VK_SUCCESS;
}
VkResult createWindow(Backend*,void *hwnd,uint32_t w,uint32_t h,Window **out){
    *out=new Window{static_cast<VkSurfaceKHR>(hwnd),{w,h}};
    windows++;created++;return VK_SUCCESS;
}
void destroyWindow(Backend*,Window *native){
    assert(windows && native);windows--;delete native;
}
VkResult resizeWindow(Backend*,Window *native,uint32_t w,uint32_t h){
    if(resizeResult!=VK_SUCCESS)return resizeResult;
    native->extent={w,h};resized++;
    return VK_SUCCESS;
}
VkResult presentWindow(Backend*,Window *native,Target *target){
    assert(!target->readSource); // All presented test chains are COLOR_ATTACHMENT only.
    assert(equalExtent(native->surface->client,native->extent));
    assert(target->w==native->extent.width && target->h==native->extent.height);
    if(presentResult==VK_SUCCESS)presented++;
    return presentResult;
}
}

using namespace zrvk;
#include "texture.inc"
#include "scene.inc"
int main(){
    static_assert(sizeof(VkSwapchainKHR)==sizeof(void*));
    assert(swapchainProc("vkAcquireNextImageKHR") && swapchainProc("vkQueuePresentKHR"));
    assert(!deviceProc("vkAcquireNextImageKHR") && !swapchainProc("vkCreateSemaphore"));
    assert(deviceProc("vkCreateSemaphore") && deviceProc("vkDestroySemaphore"));
    Backend backend;
    Context c{&backend};
    Dispatch handle{nullptr,&c};
    auto device=reinterpret_cast<VkDevice>(&handle);
    testTexture(c,device);
    testScene(c,device);
    auto queue=reinterpret_cast<VkQueue>(&handle);
    VkSurfaceKHR_T surface;
    VkSwapchainCreateInfoKHR create{};
    create.sType=VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    create.surface=&surface;
    create.minImageCount=3;
    create.imageFormat=VK_FORMAT_R8G8B8A8_UNORM;
    create.imageArrayLayers=1;
    create.imageUsage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    create.preTransform=VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    create.compositeAlpha=VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    create.presentMode=VK_PRESENT_MODE_FIFO_KHR;
    auto makeChain=[&](VkSwapchainKHR old,VkResult expect=VK_SUCCESS){
        VkSwapchainKHR s{};
        create.oldSwapchain=old;
        create.imageExtent=surface.client;
        assert(vkCreateSwapchainKHR(device,&create,nullptr,&s)==expect);
        assert(bool(s)==(expect==VK_SUCCESS));
        return s;
    };
    auto empty=[&]{
        assert(!windows && !counts[0] && !c.reservedBytes && !chains);
    };
    makeChain(nullptr,VK_ERROR_EXTENSION_NOT_PRESENT);
    c.swapchain=true;
    for(auto extent:{VkExtent2D{0,0},VkExtent2D{1921,400},VkExtent2D{700,3201}}){
        surface.client=extent;
        makeChain(nullptr,outdated);
        empty();
    }
    surface.client={411,257};
    // Simulate a partially allocated chain hitting the memory limit.
    c.reservedBytes=heap-(650u<<10);
    makeChain(nullptr,VK_ERROR_OUT_OF_DEVICE_MEMORY);
    assert(c.reservedBytes==heap-(650u<<10));
    c.reservedBytes=0;
    empty();
    mockControl(1);
    makeChain(nullptr,VK_ERROR_OUT_OF_DEVICE_MEMORY);
    mockControl(0);empty();
    // The guard follows TRANSFER_SRC usage, including swapchain images.
    // TRANSFER_DST alone must leave the fast color-only path untouched.
    for(VkImageUsageFlags usage:{VK_IMAGE_USAGE_TRANSFER_DST_BIT,VK_IMAGE_USAGE_TRANSFER_SRC_BIT}){
        create.imageUsage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|usage;
        auto check=makeChain(nullptr);
        for(uint32_t i=0;i<check->count;i++)
            assert(check->images[i]->target->readSource==bool(usage&VK_IMAGE_USAGE_TRANSFER_SRC_BIT));
        vkDestroySwapchainKHR(device,check,nullptr);
        empty();
    }
    create.imageUsage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    VkSwapchainKHR chain=makeChain(nullptr);
    for(uint32_t i=0;i<chain->count;i++)assert(!chain->images[i]->target->readSource);
    const auto bytes=c.reservedBytes;
    makeChain(nullptr,VK_ERROR_NATIVE_WINDOW_IN_USE_KHR);
    assert(c.reservedBytes==bytes && windows==1 && counts[0]==3);
    uint32_t n=0;
    VkImage imgs[3]{};
    assert(!vkGetSwapchainImagesKHR(device,chain,&n,nullptr) && n==3);
    n=1;
    assert(vkGetSwapchainImagesKHR(device,chain,&n,imgs)==VK_INCOMPLETE && n==1 && !imgs[1]);
    n=4;
    assert(!vkGetSwapchainImagesKHR(device,chain,&n,imgs) && n==3 && imgs[2]!=imgs[0]);

    VkSemaphore acquired{},rendered{};
    VkSemaphoreCreateInfo sem{};
    sem.sType=VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    assert(!vkCreateSemaphore(device,&sem,nullptr,&acquired));
    assert(!vkCreateSemaphore(device,&sem,nullptr,&rendered));
    VkFence fence{};
    VkFenceCreateInfo fc{};
    fc.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    assert(!vkCreateFence(device,&fc,nullptr,&fence));
    VkCommandPool pool{};
    VkCommandPoolCreateInfo poolInfo{};
    poolInfo.sType=VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    poolInfo.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    assert(!vkCreateCommandPool(device,&poolInfo,nullptr,&pool));
    VkCommandBuffer cmd{};
    VkCommandBufferAllocateInfo ai{};
    ai.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ai.commandPool=pool;ai.commandBufferCount=1;
    assert(!vkAllocateCommandBuffers(device,&ai,&cmd));
    VkAttachmentDescription color{};
    color.format=create.imageFormat;color.samples=VK_SAMPLE_COUNT_1_BIT;
    color.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR;color.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
    color.finalLayout=VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    VkAttachmentReference ref{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub{};
    sub.colorAttachmentCount=1;sub.pColorAttachments=&ref;
    VkRenderPassCreateInfo ri{};
    ri.sType=VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    ri.attachmentCount=ri.subpassCount=1;ri.pAttachments=&color;ri.pSubpasses=&sub;
    VkRenderPass pass{};
    assert(!vkCreateRenderPass(device,&ri,nullptr,&pass));
    VkPipelineStageFlags stage=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo submission{};
    submission.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submission.waitSemaphoreCount=submission.signalSemaphoreCount=1;
    submission.pWaitSemaphores=&acquired;submission.pWaitDstStageMask=&stage;
    submission.pSignalSemaphores=&rendered;
    submission.commandBufferCount=1;submission.pCommandBuffers=&cmd;
    // Signal-only submissions, duplicate signals and wait+re-signal ordering.
    {
        VkSubmitInfo signal{};
        signal.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO;
        signal.signalSemaphoreCount=1;signal.pSignalSemaphores=&acquired;
        assert(!vkQueueSubmit(queue,1,&signal,nullptr));
        assert(vkQueueSubmit(queue,1,&signal,nullptr)==invalid && acquired->signaled);
        VkSubmitInfo wait{};
        wait.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO;
        wait.pWaitDstStageMask=&stage;wait.waitSemaphoreCount=1;wait.pWaitSemaphores=&acquired;
        VkSubmitInfo batch[]={wait,signal,wait};
        assert(!vkQueueSubmit(queue,3,batch,nullptr));
        assert(!acquired->signaled && !rendered->signaled);
    }
    auto submit=[&](VkSwapchainKHR s,uint32_t k,VkResult expect=VK_SUCCESS){
        auto img=s->images[k];
        VkImageViewCreateInfo vi{};
        vi.sType=VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        vi.image=img;vi.format=color.format;vi.viewType=VK_IMAGE_VIEW_TYPE_2D;
        vi.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        VkImageView view{};
        assert(!vkCreateImageView(device,&vi,nullptr,&view));
        VkFramebufferCreateInfo fi{};
        fi.sType=VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fi.renderPass=pass;fi.attachmentCount=1;fi.pAttachments=&view;
        fi.width=img->extent.width;fi.height=img->extent.height;fi.layers=1;
        VkFramebuffer fb{};
        assert(!vkCreateFramebuffer(device,&fi,nullptr,&fb));
        VkCommandBufferBeginInfo begin{};
        begin.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        assert(!vkResetCommandBuffer(cmd,0) && !vkBeginCommandBuffer(cmd,&begin));
        VkClearValue clearValue{};
        clearValue.color.float32[0]=.75f;clearValue.color.float32[3]=1;
        VkRenderPassBeginInfo bi{};
        bi.sType=VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        bi.renderPass=pass;bi.framebuffer=fb;bi.renderArea.extent=img->extent;
        bi.clearValueCount=1;bi.pClearValues=&clearValue;
        vkCmdBeginRenderPass(cmd,&bi,VK_SUBPASS_CONTENTS_INLINE);
        vkCmdEndRenderPass(cmd);
        assert(!vkEndCommandBuffer(cmd));
        assert(vkQueueSubmit(queue,1,&submission,fence)==expect);
        if(expect==VK_SUCCESS){
            assert(!vkWaitForFences(device,1,&fence,VK_TRUE,0));
            assert(!vkResetFences(device,1,&fence));
            assert(!acquired->signaled && rendered->signaled);
        }else assert(!rendered->signaled && vkGetFenceStatus(device,fence)==VK_NOT_READY);
        vkDestroyFramebuffer(device,fb,nullptr);
        vkDestroyImageView(device,view,nullptr);
    };
    auto present=[&](VkSwapchainKHR s,uint32_t k,VkResult expect=VK_SUCCESS){
        VkPresentInfoKHR info{};
        info.sType=VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
        info.swapchainCount=1;info.pSwapchains=&s;info.pImageIndices=&k;
        info.waitSemaphoreCount=1;info.pWaitSemaphores=&rendered;
        VkResult status=VK_NOT_READY;
        info.pResults=(k%2)?nullptr:&status;
        assert(vkQueuePresentKHR(queue,&info)==expect);
        if(info.pResults)assert(status==expect);
    };
    auto acquire=[&](VkSwapchainKHR s,VkResult expect=VK_SUCCESS){
        uint32_t k=UINT32_MAX;
        assert(vkAcquireNextImageKHR(device,s,0,acquired,nullptr,&k)==expect);
        if(expect==VK_SUCCESS)assert(k<s->count && acquired->signaled);
        else assert(k==UINT32_MAX);
        return k;
    };
    // Wait without a signal is rejected even for an otherwise valid rendering.
    submit(chain,0,invalid);
    for(unsigned frame=0;frame<10;frame++){
        auto k=acquire(chain);
        assert(k==frame%3);
        acquire(chain,invalid);
        present(chain,k,invalid);
        submit(chain,k);
        if(!frame){
            presentResult=VK_ERROR_OUT_OF_HOST_MEMORY;
            present(chain,k,presentResult);
            assert(rendered->signaled && chain->images[k]->acquired);
            presentResult=VK_SUCCESS;
        }
        present(chain,k);
        assert(!rendered->signaled && !chain->images[k]->acquired);
        present(chain,k,invalid);
        auto repeat=submission;
        repeat.waitSemaphoreCount=repeat.signalSemaphoreCount=0;
        assert(vkQueueSubmit(queue,1,&repeat,nullptr)==invalid);
    }
    assert(counts[3]==10 && presented==10 && !counts[5]);
    auto k=acquire(chain);
    submit(chain,k);
    auto previous=chain;
    chain=makeChain(previous);
    assert(windows==1 && created==3 && resized==1 && counts[0]==6);
    acquire(previous,outdated);
    present(previous,k);
    vkDestroySwapchainKHR(device,previous,nullptr);
    assert(counts[0]==3 && c.reservedBytes==bytes && windows==1);
    k=acquire(chain);
    submit(chain,k);
    surface.client={662,330};
    present(chain,k,outdated);
    assert(!rendered->signaled && !chain->images[k]->acquired);
    acquire(chain,outdated);
    previous=chain;
    chain=makeChain(previous);
    vkDestroySwapchainKHR(device,previous,nullptr);
    assert(windows==1 && created==3 && resized==2 && counts[0]==3);
    k=acquire(chain);
    submit(chain,k);present(chain,k);
    surface.client={0,0};
    acquire(chain,outdated);
    assert(!acquired->signaled);
    surface.client={128,192};
    resizeResult=VK_ERROR_OUT_OF_DEVICE_MEMORY;
    makeChain(chain,resizeResult);
    assert(chain->retired && counts[0]==3 && windows==1 && chain->owner);
    acquire(chain,outdated);
    vkDestroySwapchainKHR(device,chain,nullptr);
    empty();
    resizeResult=VK_SUCCESS;
    create.minImageCount=2;
    chain=makeChain(nullptr);
    k=acquire(chain);
    submit(chain,k);
    surface.lost=true;
    present(chain,k,VK_ERROR_SURFACE_LOST_KHR);
    assert(!rendered->signaled && !chain->images[k]->acquired);
    acquire(chain,VK_ERROR_SURFACE_LOST_KHR);
    vkDestroySwapchainKHR(device,chain,nullptr);
    empty();
    surface.lost=false;
    chain=makeChain(nullptr);
    for(unsigned i=0;i<2;i++){
        assert(!vkAcquireNextImageKHR(device,chain,0,nullptr,fence,&k));
        assert(!vkGetFenceStatus(device,fence));
        assert(!vkResetFences(device,1,&fence));
    }
    acquire(chain,VK_NOT_READY);
    assert(vkAcquireNextImageKHR(device,chain,1000,nullptr,fence,&k)==VK_TIMEOUT);
    assert(vkGetFenceStatus(device,fence)==VK_NOT_READY);
    vkDestroySwapchainKHR(device,chain,nullptr);
    empty();
    chain=makeChain(nullptr);
    k=acquire(chain);
    mockControl(8);
    submit(chain,k,VK_ERROR_DEVICE_LOST);
    mockControl(0);
    vkDestroySwapchainKHR(device,chain,nullptr);
    empty();
    vkDestroyRenderPass(device,pass,nullptr);
    vkDestroyCommandPool(device,pool,nullptr);
    vkDestroySemaphore(device,acquired,nullptr);
    vkDestroySemaphore(device,rendered,nullptr);
    vkDestroyFence(device,fence,nullptr);
    assert(!counts[5]);
    std::printf("PASS WSI runtime, native creates=%u resizes=%u presents=%u readbacks=%u live targets=%u\n",
                created,resized,presented,counts[5],counts[0]);
}
