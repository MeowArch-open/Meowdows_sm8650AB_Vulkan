// One native DXGI swapchain per HWND. The Vulkan images are the same GPU
// targets as offscreen images. Only the current chain owns the native window;
// retired chains may present previously acquired images while it still fits.
namespace {
constexpr VkResult outdated=VK_ERROR_OUT_OF_DATE_KHR;
bool equalExtent(VkExtent2D a,VkExtent2D b){return a.width==b.width && a.height==b.height;}

std::atomic_flag registryLock=ATOMIC_FLAG_INIT;
VkSwapchainKHR chains{};
struct RegistryGuard {
    RegistryGuard(){while(registryLock.test_and_set(std::memory_order_acquire)){}}
    ~RegistryGuard(){registryLock.clear(std::memory_order_release);}
};
// Never call a native API while holding the registry lock. A resize may pump
// window messages and trigger another surface operation on the same thread.
bool registerChain(VkSwapchainKHR s,VkSwapchainKHR old){
    RegistryGuard guard;
    for(auto p=chains;p;p=p->next)if(p->hwnd==s->hwnd && p!=old)return false;
    s->next=chains;
    chains=s;
    return true;
}
void unregisterChain(VkSwapchainKHR s){
    RegistryGuard guard;
    auto link=&chains;
    while(*link && *link!=s)link=&(*link)->next;
    if(*link)*link=s->next;
}
void releaseChain(VkDevice d,VkSwapchainKHR s){
    for(uint32_t i=0;i<s->count;i++){
        if(s->images[i])s->images[i]->presentable=false;
        vkDestroyImage(d,s->images[i],nullptr);
        vkFreeMemory(d,s->memory[i],nullptr);
    }
    s->owner.reset();
    unregisterChain(s);
    delete s;
}
VkResult allocateSlot(VkDevice d,VkSwapchainKHR s,uint32_t i,VkImageUsageFlags usage){
    VkImageCreateInfo a{};
    a.sType=VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    a.imageType=VK_IMAGE_TYPE_2D;
    a.format=format;
    a.extent={s->extent.width,s->extent.height,1};
    a.mipLevels=a.arrayLayers=1;
    a.samples=VK_SAMPLE_COUNT_1_BIT;
    a.usage=usage;
    VkResult r=vkCreateImage(d,&a,nullptr,&s->images[i]);
    if(r!=VK_SUCCESS)return r;
    auto img=s->images[i];
    img->presentable=true;
    VkMemoryAllocateInfo m{};
    m.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    m.allocationSize=imageBytes(img);
    r=vkAllocateMemory(d,&m,nullptr,&s->memory[i]);
    if(r!=VK_SUCCESS)return r;
    return vkBindImageMemory(d,img,s->memory[i],0);
}
VkResult checkSurface(VkSwapchainKHR s){
    if(s->stale)return outdated;
    void *hwnd=nullptr;
    VkExtent2D extent{};
    VkResult r=surfaceInfo(s->surface,&hwnd,&extent);
    if(r!=VK_SUCCESS)return r;
    if(!hwnd || hwnd!=s->hwnd)return VK_ERROR_SURFACE_LOST_KHR;
    if(!equalExtent(s->extent,extent)){
        s->stale=true;
        return outdated;
    }
    return VK_SUCCESS;
}
}

VkResult VKAPI_CALL vkCreateSwapchainKHR(VkDevice d,const VkSwapchainCreateInfoKHR *a,
                                         const VkAllocationCallbacks *pa,VkSwapchainKHR *out){
    if(!out)return invalid;
    *out=nullptr;
    auto c=context(d);
    if(!c->swapchain)return VK_ERROR_EXTENSION_NOT_PRESENT;
    if(!a || !a->surface)return invalid;
    auto old=a->oldSwapchain;
    if(old){
        if(!owns(c,old) || old->surface!=a->surface || old->retired)return invalid;
        // Calling create retires oldSwapchain even on failure. Keep its native
        // lease intact until the new images and ResizeBuffers both succeed.
        old->retired=true;
    }
    if(a->imageFormat!=format || a->imageColorSpace!=VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
        return VK_ERROR_FORMAT_NOT_SUPPORTED;
    if(pa || a->pNext || a->flags || a->minImageCount<2 || a->minImageCount>3 ||
       a->imageArrayLayers!=1 || a->imageSharingMode!=VK_SHARING_MODE_EXCLUSIVE ||
       a->preTransform!=VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR ||
       a->compositeAlpha!=VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR || a->presentMode!=VK_PRESENT_MODE_FIFO_KHR)
        return unsupported;
    return checked([&]{
        auto cleanup=[d](VkSwapchainKHR s){releaseChain(d,s);};
        std::unique_ptr<VkSwapchainKHR_T,decltype(cleanup)> s(new VkSwapchainKHR_T{},cleanup);
        s->ctx=c;
        s->surface=a->surface;
        s->extent=a->imageExtent;
        s->count=a->minImageCount;
        VkExtent2D client{};
        VkResult r=surfaceInfo(s->surface,&s->hwnd,&client);
        if(r!=VK_SUCCESS)return r;
        if(!s->hwnd || (old && old->hwnd!=s->hwnd))return VK_ERROR_SURFACE_LOST_KHR;
        if(!client.width || !client.height || !equalExtent(client,s->extent))return outdated;
        if(client.width>1920 || client.height>3200)return outdated; // G280 primary bounds
        if(!registerChain(s.get(),old))return VK_ERROR_NATIVE_WINDOW_IN_USE_KHR;
        for(uint32_t i=0;i<s->count;i++){
            r=allocateSlot(d,s.get(),i,a->imageUsage);
            if(r!=VK_SUCCESS)return r;
        }
        if(old){
            r=idle(c->backend);
            if(r!=VK_SUCCESS)return r;
            r=resizeWindow(c->backend,old->owner->window,client.width,client.height);
            if(r!=VK_SUCCESS)return r;
            s->owner=std::move(old->owner);
            unregisterChain(old);
        }else{
            s->owner=std::make_shared<WindowLease>();
            s->owner->backend=c->backend;
            r=createWindow(c->backend,s->hwnd,client.width,client.height,&s->owner->window);
            if(r!=VK_SUCCESS)return r;
            if(!s->owner->window)return VK_ERROR_INITIALIZATION_FAILED;
        }
        s->owner->extent=client;
        s->lease=s->owner;
        *out=s.release();
        return VK_SUCCESS;
    });
}

void VKAPI_CALL vkDestroySwapchainKHR(VkDevice d,VkSwapchainKHR s,const VkAllocationCallbacks*){
    if(owns(context(d),s))releaseChain(d,s);
}
VkResult VKAPI_CALL vkGetSwapchainImagesKHR(VkDevice d,VkSwapchainKHR s,uint32_t *count,VkImage *images){
    if(!owns(context(d),s) || !count)return invalid;
    if(!images){*count=s->count;return VK_SUCCESS;}
    if(*count>s->count)*count=s->count;
    for(uint32_t i=0;i<*count;i++)images[i]=s->images[i];
    return *count<s->count?VK_INCOMPLETE:VK_SUCCESS;
}

VkResult VKAPI_CALL vkAcquireNextImageKHR(VkDevice d,VkSwapchainKHR s,uint64_t timeout,
                                           VkSemaphore sem,VkFence fence,uint32_t *index){
    using Clock=std::chrono::steady_clock;
    auto c=context(d);
    if(!owns(c,s) || !index || (!sem && !fence) ||
       (sem && (!owns(c,sem) || sem->signaled.load())) ||
       (fence && (!owns(c,fence) || fence->signaled.load())))return invalid;
    if(s->retired)return outdated;
    return checked([&]{
        const auto start=Clock::now();
        for(;;){
            VkResult r=checkSurface(s);
            if(r!=VK_SUCCESS)return r;
            for(uint32_t n=0;n<s->count;n++){
                const uint32_t k=(s->cursor+n)%s->count;
                bool available=false;
                if(!s->images[k]->acquired.compare_exchange_strong(available,true))continue;
                s->cursor=(k+1)%s->count;
                *index=k;
                if(sem)sem->signaled.store(true,std::memory_order_release);
                if(fence)fence->signaled.store(true,std::memory_order_release);
                return VK_SUCCESS;
            }
            if(!timeout)return VK_NOT_READY;
            auto elapsed=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start);
            if(uint64_t(elapsed.count())>=timeout)return VK_TIMEOUT;
#ifdef _WIN32
            Sleep(1);
#else
            const timespec delay{0,1000000};
            nanosleep(&delay,nullptr);
#endif
        }
    });
}

VkResult VKAPI_CALL vkQueuePresentKHR(VkQueue q,const VkPresentInfoKHR *p){
    auto c=context(q);
    if(!c->swapchain)return VK_ERROR_EXTENSION_NOT_PRESENT;
    if(!p || p->pNext || p->swapchainCount!=1 || !p->pSwapchains || !p->pImageIndices)return unsupported;
    auto result=[p](VkResult r){if(p->pResults)*p->pResults=r;return r;};
    auto s=p->pSwapchains[0];
    const uint32_t k=p->pImageIndices[0];
    if(!owns(c,s) || k>=s->count || !validWaits(c,p->waitSemaphoreCount,p->pWaitSemaphores))
        return result(invalid);
    auto img=s->images[k];
    if(!img->acquired.load(std::memory_order_acquire) || img->layout!=VK_IMAGE_LAYOUT_PRESENT_SRC_KHR)
        return result(invalid);
    VkResult r=checked([&]{
        auto lease=s->lease.lock();
        if(!lease || !equalExtent(s->extent,lease->extent))return outdated;
        VkResult status=checkSurface(s);
        if(status!=VK_SUCCESS)return status;
        return presentWindow(c->backend,lease->window,img->target);
    });
    // The D3D immediate context orders this GPU copy before any subsequent
    // access to the source. Out-of-date/lost surfaces still consume waits.
    if(r==VK_SUCCESS || r==VK_SUBOPTIMAL_KHR || r==outdated || r==VK_ERROR_SURFACE_LOST_KHR){
        consume(p->waitSemaphoreCount,p->pWaitSemaphores);
        if(r==outdated)s->stale=true;
        img->acquired.store(false,std::memory_order_release);
    }
    return result(r);
}
