VkResult VKAPI_CALL vkCreateFence(VkDevice d,const VkFenceCreateInfo *a,const VkAllocationCallbacks *pa,VkFence *out){
    *out=nullptr;
    if(pa || a->pNext || (a->flags&~VK_FENCE_CREATE_SIGNALED_BIT))return unsupported;
    VkResult r=make(context(d),out);
    if(*out)(*out)->signaled.store(a->flags&VK_FENCE_CREATE_SIGNALED_BIT);
    return r;
}
void VKAPI_CALL vkDestroyFence(VkDevice d,VkFence f,const VkAllocationCallbacks*){
    if(owns(context(d),f))delete f;
}
VkResult VKAPI_CALL vkGetFenceStatus(VkDevice d,VkFence f){
    if(!owns(context(d),f))return invalid;
    return f->signaled.load(std::memory_order_acquire)?VK_SUCCESS:VK_NOT_READY;
}
VkResult VKAPI_CALL vkResetFences(VkDevice d,uint32_t n,const VkFence *fs){
    for(uint32_t i=0;i<n;i++)if(!owns(context(d),fs[i]))return invalid;
    for(uint32_t i=0;i<n;i++)fs[i]->signaled.store(false,std::memory_order_release);
    return VK_SUCCESS;
}
VkResult VKAPI_CALL vkWaitForFences(VkDevice d,uint32_t n,const VkFence *fs,VkBool32 all,uint64_t timeout){
    using Clock=std::chrono::steady_clock;
    const auto start=Clock::now();
    if(!n || !fs)return invalid;
    for(uint32_t i=0;i<n;i++)if(!owns(context(d),fs[i]))return invalid;
    for(;;){
        uint32_t ready=0;
        for(uint32_t i=0;i<n;i++)ready+=fs[i]->signaled.load(std::memory_order_acquire);
        if(all?ready==n:ready!=0)return VK_SUCCESS;
        auto elapsed=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start);
        if(uint64_t(elapsed.count())>=timeout)return VK_TIMEOUT;
#ifdef _WIN32
        Sleep(1);
#else
        const timespec delay{0,1000000};
        nanosleep(&delay,nullptr);
#endif
    }
}

#ifdef ZORN_WSI
#include "semaphore.inc"
#endif
namespace {
VkResult execute(Context *c,const Op &op){
    auto img=op.image;
    if(!owns(c,img) || !img->target || !img->binding.memory ||
       (op.before!=VK_IMAGE_LAYOUT_UNDEFINED && op.before!=img->layout))return invalid;
#ifdef ZORN_WSI
    // Pre-recording is legal. Ownership is required at execution time.
    if(img->presentable && !img->acquired.load(std::memory_order_acquire))return invalid;
#endif
    auto b=c->backend;
    switch(op.kind){
    case Op::computeOp:return invalid; // grouped by vkQueueSubmit
    case Op::transition:
        img->layout=op.after;
        return VK_SUCCESS;
    case Op::clearDepthOp:
        return clearDepth(b,img->target,op.depthClear,op.count);
    case Op::resolveOp:
        if(!owns(c,op.extra) || op.extra->layout!=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL ||
           !op.extra->binding.memory)return invalid;
        return resolve(b,img->target,op.extra->target);
    case Op::clearColor:
        return clear(b,img->target,op.color.float32);
    case Op::uploadImage:{
        auto &binding=op.dst->binding;
        if(!binding.memory || !binding.memory->base)return invalid;
        return upload(b,img->target,binding.memory->base+binding.offset+op.offset,uint32_t(op.pitch),op.region,op.mip);
    }
    case Op::triangles:{
        const auto &s=op.state;
        auto p=s.pipeline;
        if(!owns(c,p))return invalid;
        Batch batch{};
        if(op.extra){
            if(!owns(c,op.extra) || !op.extra->binding.memory ||
               op.extra->layout!=VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL)return invalid;
            batch.depth=op.extra->target;
        }
        auto data=[&](State::Slice slice,unsigned kind,Data &dst){
            auto buf=slice.buffer;
            if(!owns(c,buf) || slice.offset>=buf->size)return false;
            auto &a=buf->binding;
            if(!a.memory || !a.memory->base)return false;
            dst={a.memory->base+a.offset,uint32_t(buf->size),uint32_t(slice.offset),
                 &buf->cache[kind],a.memory->version,a.memory->mapped};
            return true;
        };
        uint64_t last=uint64_t(op.first)+op.count-1;
        if(op.indexed){
            auto &ib=batch.indices;
            if(!data(s.index,1,ib))return invalid;
            batch.indexSize=s.indexSize;batch.baseVertex=op.baseVertex;
            // Validate the exact indexed range once per upload. An application
            // can change mapped coherent memory between any two submissions.
            auto &bounds=s.index.buffer->bounds;
            uint64_t start=ib.offset+uint64_t(op.first)*s.indexSize;
            if(!fits(ib.size,start,uint64_t(op.count)*s.indexSize))return invalid;
            if(ib.mapped || bounds.version!=ib.version || bounds.offset!=start ||
               bounds.count!=op.count || bounds.size!=s.indexSize){
                bounds={ib.mapped?0:ib.version,start,s.indexSize,op.count,UINT32_MAX,0};
                auto raw=static_cast<const unsigned char*>(ib.ptr)+start;
                for(uint32_t i=0;i<op.count;i++){
                    uint32_t idx=0;
                    std::memcpy(&idx,raw+size_t(i)*s.indexSize,s.indexSize);
                    if(idx<bounds.lo)bounds.lo=idx;
                    if(idx>bounds.hi)bounds.hi=idx;
                }
            }
            if(int64_t(bounds.lo)+op.baseVertex<0)return invalid;
            last=int64_t(bounds.hi)+op.baseVertex;
        }
        for(uint32_t i=0;i<p->graphics.inputCount;++i){
            auto &a=p->graphics.attrs[i];
            auto &v=batch.vertices[a.slot];
            if(!data(s.vertex[a.slot],0,v) ||
               !fits(v.size,v.offset,last*p->graphics.stride[a.slot]+a.offset+vertexBytes(a.format)))return invalid;
        }
        // Descriptor contents are resolved late. Push constants are a copy
        // taken at draw recording time, including partial writes.
        auto set=s.descriptor;
        for(unsigned i=0;i<2;++i){
            const auto &use=p->use[i];
            if((use.textures || use.uniforms) && (!owns(c,set) || !p->schema.matches(set->schema)))return invalid;
            for(unsigned j=0;j<use.textures;j++){
                int at=set->schema.find(use.texBinding[j]);
                if(at<0)return invalid;
                auto &desc=set->values[at].image;
                if(!owns(c,desc.sampler) || !owns(c,desc.imageView))return invalid;
                auto src=desc.imageView->image;
                if(src==img || !owns(c,src) || !src->binding.memory || !src->target ||
                   desc.imageLayout!=src->layout || !(src->usage&VK_IMAGE_USAGE_SAMPLED_BIT))return invalid;
                batch.textures[j]=src->target;batch.samplers[j]=desc.sampler->native;
            }
            auto &cb=batch.constants[i];
            for(unsigned j=0;j<use.uniforms;++j){
                int at=set->schema.find(use.cbBinding[j]);
                if(at<0)return invalid;
                auto &desc=set->values[at].buffer;
                auto buf=desc.buffer;
                if(!owns(c,buf) || !buf->binding.memory || !buf->binding.memory->base ||
                   desc.range<use.cbSize[j] || !fits(buf->size,desc.offset,desc.range))return invalid;
                cb.items[cb.count++]={buf->binding.memory->base+buf->binding.offset+desc.offset,use.cbSize[j]};
            }
            if(use.pushBytes)cb.items[cb.count++]={s.pushed[i],use.pushBytes};
        }
        return draw(b,img->target,p->native,s.viewport,s.scissor,op.count,op.first,
                    batch.textures[0],batch.samplers[0],&batch);
    }
    case Op::read:{
        auto &binding=op.dst->binding;
        if(!binding.memory || !binding.memory->base)return invalid;
        ++binding.memory->version;
        return readback(b,img->target,binding.memory->base+binding.offset+op.offset,op.dst->size-op.offset,op.pitch);
    }}
    return invalid;
}
}
VkResult VKAPI_CALL vkQueueSubmit(VkQueue q,uint32_t count,const VkSubmitInfo *submits,VkFence fence){
    auto c=context(q);
    if(fence && (!owns(c,fence) || fence->signaled.load()))return invalid;
    if(count && !submits)return invalid;
    for(uint32_t i=0;i<count;i++){
        const auto &s=submits[i];
        if(s.pNext)return unsupported;
#ifndef ZORN_WSI
        if(s.signalSemaphoreCount || s.waitSemaphoreCount)return unsupported;
#endif
        if(s.commandBufferCount && !s.pCommandBuffers)return invalid;
        for(uint32_t j=0;j<s.commandBufferCount;j++){
            auto cmd=s.pCommandBuffers[j];
            if(!cmd || context(cmd)!=c || cmd->phase!=VkCommandBuffer_T::executable)return invalid;
        }
    }
    return checked([&]{
        for(uint32_t i=0;i<count;i++){
            auto &s=submits[i];
#ifdef ZORN_WSI
            if(!validSync(c,s))return invalid;
            consume(s.waitSemaphoreCount,s.pWaitSemaphores);
#endif
            for(uint32_t j=0;j<s.commandBufferCount;j++){
                auto cmd=s.pCommandBuffers[j];
                if(cmd->phase!=VkCommandBuffer_T::executable)return invalid;
                if(cmd->oneShot)cmd->phase=VkCommandBuffer_T::consumed;
                for(size_t k=0;k<cmd->ops.size();++k){
                    auto &op=cmd->ops[k];
                    VkResult r=op.kind==Op::computeOp?executeCompute(c,cmd->ops,k):execute(c,op);
                    if(r!=VK_SUCCESS)return r;
                }
            }
#ifdef ZORN_WSI
            if(s.signalSemaphoreCount){
                VkResult r=idle(c->backend);
                if(r!=VK_SUCCESS)return r;
                for(uint32_t j=0;j<s.signalSemaphoreCount;j++)
                    s.pSignalSemaphores[j]->signaled.store(true,std::memory_order_release);
            }
#endif
        }
        // This is a synchronous queue. The backend must observe a hardware
        // completion before signaling, including clear-only submissions.
        VkResult r=count && submits[count-1].signalSemaphoreCount ? VK_SUCCESS : idle(c->backend);
        if(r==VK_SUCCESS && fence)fence->signaled.store(true,std::memory_order_release);
        return r;
    });
}
VkResult VKAPI_CALL vkQueueWaitIdle(VkQueue q){
    return checked([&]{return idle(context(q)->backend);});
}
VkResult VKAPI_CALL vkDeviceWaitIdle(VkDevice d){
    return checked([&]{return idle(context(d)->backend);});
}
