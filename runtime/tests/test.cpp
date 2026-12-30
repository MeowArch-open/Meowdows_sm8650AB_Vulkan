// Run through the system Vulkan loader and the real ICD entry points.
#include <initializer_list>
#define main client_main
#include "../../client/main.cpp"
#undef main
#include <cassert>
using Mock=unsigned *(*)(unsigned);
Mock control;
#define RESOLVE(fn) auto fn=reinterpret_cast<PFN_##fn>(vkGetDeviceProcAddr(s.device,#fn));assert(fn)
static void begin(Test &t,bool reset=true){
    auto pi=info<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
    if(reset)pi.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    assert(vkCreateCommandPool(t.device,&pi,nullptr,&t.pool)==VK_SUCCESS);
    auto ci=info<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
    ci.commandBufferCount=1;
    ci.commandPool=t.pool;
    assert(vkAllocateCommandBuffers(t.device,&ci,&t.cmd)==VK_SUCCESS);
    auto bi=info<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
    bi.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    assert(vkBeginCommandBuffer(t.cmd,&bi)==VK_SUCCESS);
}
static void copy(Test &t,unsigned offset,unsigned pitch){
    VkBufferImageCopy region{};
    region.bufferOffset=offset;
    region.bufferRowLength=pitch;
    region.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
    region.imageExtent={t.extent.width,t.extent.height,1};
    vkCmdCopyImageToBuffer(t.cmd,t.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,t.buffer,1,&region);
    auto host=info<VkBufferMemoryBarrier>(VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER);
    host.buffer=t.buffer;host.size=VK_WHOLE_SIZE;
    host.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;host.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
    host.srcQueueFamilyIndex=host.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    vkCmdPipelineBarrier(t.cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,
                         0,0,nullptr,1,&host,0,nullptr);
}
static void submit(Session &s,Pass pass,VkExtent2D extent,unsigned failure){
    Test t(s,extent);
    auto counts=control(failure);
    if(failure==1){assert(t.resources()==33);return;}
    assert(t.resources()==0 && counts[0]==1);
    if(pass!=Pass::clear){
        if(failure>=2 && failure<=4){
            assert(t.graphics(pass)==46 && !t.pipeline && !counts[1] && !counts[2]);return;
        }
        assert(t.graphics(pass)==0 && !counts[1] && counts[2]==1);
        vkDestroyShaderModule(t.device,t.vs,nullptr);t.vs=nullptr;
        vkDestroyShaderModule(t.device,t.fs,nullptr);t.fs=nullptr;
    }
    begin(t);
    auto clearBefore=counts[3],drawBefore=counts[4],readBefore=counts[5],idleBefore=counts[6];
    if(pass==Pass::clear)t.clear();else t.draw();
    copy(t,0,0);
    assert(vkEndCommandBuffer(t.cmd)==VK_SUCCESS);
    assert(counts[3]==clearBefore && counts[4]==drawBefore && counts[5]==readBefore);
    auto fi=info<VkFenceCreateInfo>(VK_STRUCTURE_TYPE_FENCE_CREATE_INFO);
    assert(vkCreateFence(t.device,&fi,nullptr,&t.fence)==VK_SUCCESS);
    assert(vkWaitForFences(t.device,1,&t.fence,VK_TRUE,0)==VK_TIMEOUT);
    auto sub=info<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
    sub.commandBufferCount=1;sub.pCommandBuffers=&t.cmd;
    VkResult status=vkQueueSubmit(s.queue,1,&sub,t.fence);
    assert(counts[3]==clearBefore+1);
    if(failure){
        assert(status==VK_ERROR_DEVICE_LOST);
        assert(vkGetFenceStatus(t.device,t.fence)==VK_NOT_READY);
        assert(vkWaitForFences(t.device,1,&t.fence,VK_TRUE,1)==VK_TIMEOUT);
        return;
    }
    assert(status==VK_SUCCESS);
    assert(vkWaitForFences(t.device,1,&t.fence,VK_TRUE,0)==VK_SUCCESS);
    assert(counts[4]==drawBefore+(pass!=Pass::clear));
    assert(counts[5]==readBefore+1 && counts[6]==idleBefore+1);
    void *base{};
    assert(vkMapMemory(t.device,t.hostMemory,0,VK_WHOLE_SIZE,0,&base)==VK_SUCCESS);
    auto raw=static_cast<unsigned char*>(base);
    assert(raw[0]==0x21 && raw[extent.width*extent.height*4-1]==0x52);
    vkUnmapMemory(t.device,t.hostMemory);
    RESOLVE(vkResetFences);
    RESOLVE(vkResetCommandBuffer);
    assert(vkResetFences(t.device,1,&t.fence)==VK_SUCCESS);
    assert(vkQueueSubmit(s.queue,1,&sub,t.fence)!=VK_SUCCESS); // One-time buffer
    assert(vkGetFenceStatus(t.device,t.fence)==VK_NOT_READY);
    assert(vkResetCommandBuffer(t.cmd,VK_COMMAND_BUFFER_RESET_RELEASE_RESOURCES_BIT)==VK_SUCCESS);
    assert(vkQueueSubmit(s.queue,0,nullptr,t.fence)==VK_SUCCESS);
    assert(vkGetFenceStatus(t.device,t.fence)==VK_SUCCESS);
}
static void bounds(Session &s){
    VkDeviceMemory huge[5]{};
    auto a=info<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
    a.allocationSize=64u<<20;
    for(int i=0;i<4;i++)assert(vkAllocateMemory(s.device,&a,nullptr,&huge[i])==VK_SUCCESS);
    assert(vkAllocateMemory(s.device,&a,nullptr,&huge[4])==VK_ERROR_OUT_OF_DEVICE_MEMORY);
    for(auto m:huge)vkFreeMemory(s.device,m,nullptr);
    ++a.allocationSize;
    assert(vkAllocateMemory(s.device,&a,nullptr,&huge[4])==VK_ERROR_OUT_OF_DEVICE_MEMORY);
    Test t(s,{13,2});
    assert(!t.resources());
    void *bad{};
    assert(vkMapMemory(s.device,t.imageMemory,0,VK_WHOLE_SIZE,0,&bad)==VK_ERROR_MEMORY_MAP_FAILED);
    assert(vkMapMemory(s.device,t.hostMemory,64,UINT64_MAX-2,0,&bad)==VK_ERROR_MEMORY_MAP_FAILED);
    begin(t);
    t.clear();
    copy(t,4,0);
    assert(vkEndCommandBuffer(t.cmd)!=VK_SUCCESS);
    RESOLVE(vkResetCommandPool);
    assert(vkResetCommandPool(s.device,t.pool,VK_COMMAND_POOL_RESET_RELEASE_RESOURCES_BIT)==VK_SUCCESS);
    vkDestroyBuffer(t.device,t.buffer,nullptr);
    vkFreeMemory(t.device,t.hostMemory,nullptr);
    auto buffer=info<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
    buffer.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    // 4-byte binding + 12-byte copy offset + single 80-byte row + 52-byte tail.
    buffer.size=12+80+52;
    assert(vkCreateBuffer(t.device,&buffer,nullptr,&t.buffer)==VK_SUCCESS);
    a.allocationSize=152;
    a.memoryTypeIndex=1;
    assert(vkAllocateMemory(s.device,&a,nullptr,&t.hostMemory)==VK_SUCCESS);
    assert(vkBindBufferMemory(t.device,t.buffer,t.hostMemory,9)!=VK_SUCCESS);
    assert(vkBindBufferMemory(t.device,t.buffer,t.hostMemory,12)!=VK_SUCCESS);
    assert(vkBindBufferMemory(t.device,t.buffer,t.hostMemory,4)==VK_SUCCESS);
    void *base{};
    assert(vkMapMemory(t.device,t.hostMemory,0,VK_WHOLE_SIZE,0,&base)==VK_SUCCESS);
    memset(base,0x44,152);
    auto bi=info<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
    assert(vkBeginCommandBuffer(t.cmd,&bi)==VK_SUCCESS);
    t.clear();
    copy(t,12,20);
    assert(vkEndCommandBuffer(t.cmd)==VK_SUCCESS);
    auto sub=info<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
    sub.commandBufferCount=1;sub.pCommandBuffers=&t.cmd;
    for(int k=0;k<2;k++)assert(vkQueueSubmit(s.queue,1,&sub,nullptr)==VK_SUCCESS);
    auto raw=static_cast<unsigned char*>(base);
    assert(raw[15]==0x44 && raw[16]==0x21 && raw[147]==0x52 && raw[148]==0x44);
    vkUnmapMemory(t.device,t.hostMemory);
    assert(vkBeginCommandBuffer(t.cmd,&bi)==VK_SUCCESS);
    t.transition(VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_GENERAL,
                 VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_TRANSFER_READ_BIT);
    assert(vkEndCommandBuffer(t.cmd)==VK_SUCCESS);
    assert(vkQueueSubmit(s.queue,1,&sub,nullptr)!=VK_SUCCESS);
    assert(vkBeginCommandBuffer(t.cmd,&bi)==VK_SUCCESS);
    VkViewport v{0,0,13,1.5f,0,1};
    vkCmdSetViewport(t.cmd,0,1,&v);
    assert(vkEndCommandBuffer(t.cmd)!=VK_SUCCESS);
    vkFreeMemory(t.device,t.hostMemory,nullptr);t.hostMemory=nullptr;
    vkFreeMemory(t.device,t.imageMemory,nullptr);t.imageMemory=nullptr;
    t.cmd=nullptr; // Pool automatically frees pending allocations.
}
int main(int argc,char **argv){
    assert(argc==2);
    auto module=dlopen(argv[1],RTLD_LOCAL|RTLD_NOW);
    assert(module);
    control=reinterpret_cast<Mock>(dlsym(module,"mockControl"));
    assert(control);
    auto counts=control(0);
    {
        Session s;
        assert(!s.open(true));
        assert(!s.loadDraw());
        for(auto pass:{Pass::clear,Pass::rgb,Pass::gbr})
            for(auto e:{VkExtent2D{128,96},VkExtent2D{173,109}})submit(s,pass,e,0);
        for(unsigned i=1;i<=8;i++)submit(s,Pass::rgb,{173,109},i);
        control(0);
        assert(!counts[0] && !counts[1] && !counts[2]);
        bounds(s);
        assert(!counts[0] && !counts[1] && !counts[2]);
        assert(vkDeviceWaitIdle(s.device)==VK_SUCCESS);
    }
    dlclose(module);
    puts("PASS system Vulkan loader, real ICD and runtime, 6 submissions, 8 injected failures, heap, map, stride, layout, pool reset, fence. Mock backend, no hardware or pixel verification.");
}
