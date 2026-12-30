VkResult VKAPI_CALL vkCreateSemaphore(VkDevice d,const VkSemaphoreCreateInfo *info,const VkAllocationCallbacks *pa,VkSemaphore *out){
    if(!out)return invalid;
    *out=nullptr;
    if(pa || !info || info->pNext || info->flags)return unsupported;
    return make(context(d),out);
}
void VKAPI_CALL vkDestroySemaphore(VkDevice d,VkSemaphore s,const VkAllocationCallbacks*){
    if(owns(context(d),s))delete s;
}

namespace {
bool contains(uint32_t count,const VkSemaphore *list,VkSemaphore s){
    for(uint32_t i=0;i<count;i++)if(list[i]==s)return true;
    return false;
}
// One synchronous queue. A wait can only refer to a completed signal
// from an acquisition or an earlier VkSubmitInfo on this same queue.
bool validWaits(Context *c,uint32_t count,const VkSemaphore *list){
    if(count && !list)return false;
    for(uint32_t i=0;i<count;i++){
        auto s=list[i];
        if(!owns(c,s) || contains(i,list,s) || !s->signaled.load(std::memory_order_acquire))return false;
    }
    return true;
}
bool validSync(Context *c,const VkSubmitInfo &s){
    if(!validWaits(c,s.waitSemaphoreCount,s.pWaitSemaphores) ||
       (s.waitSemaphoreCount && !s.pWaitDstStageMask) ||
       (s.signalSemaphoreCount && !s.pSignalSemaphores))return false;
    for(uint32_t i=0;i<s.waitSemaphoreCount;i++)if(!s.pWaitDstStageMask[i])return false;
    for(uint32_t i=0;i<s.signalSemaphoreCount;i++){
        auto signal=s.pSignalSemaphores[i];
        if(!owns(c,signal) || contains(i,s.pSignalSemaphores,signal))return false;
        if(signal->signaled.load(std::memory_order_acquire) &&
           !contains(s.waitSemaphoreCount,s.pWaitSemaphores,signal))return false;
    }
    return true;
}
void consume(uint32_t count,const VkSemaphore *list){
    for(uint32_t i=0;i<count;i++)list[i]->signaled.store(false,std::memory_order_release);
}
}
