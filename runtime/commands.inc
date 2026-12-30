namespace {
void reset(VkCommandBuffer cmd){
    cmd->ops.clear();
    cmd->error=VK_SUCCESS;
    cmd->phase=VkCommandBuffer_T::initial;
    cmd->oneShot=false;
    cmd->state={};cmd->storage=nullptr;cmd->compute=nullptr;cmd->depth=cmd->resolve=nullptr;
    cmd->attachment=nullptr;
}
void fail(VkCommandBuffer cmd,VkResult error=unsupported){
    if(cmd->error==VK_SUCCESS)cmd->error=error;
}
bool recording(VkCommandBuffer cmd){
    return cmd->phase==VkCommandBuffer_T::recording && cmd->error==VK_SUCCESS;
}
void append(VkCommandBuffer cmd,const Op &op){
    if(!recording(cmd))return;
    if(cmd->ops.size()>=65536)return fail(cmd,VK_ERROR_OUT_OF_HOST_MEMORY);
    try {cmd->ops.push_back(op);}
    catch(...){fail(cmd,VK_ERROR_OUT_OF_HOST_MEMORY);}
}
bool usable(VkCommandBuffer cmd,VkImage image,VkImageUsageFlags needed){
    return owns(context(cmd),image) && image->target && image->binding.memory && (image->usage&needed);
}
bool family(uint32_t index){return index==0 || index==VK_QUEUE_FAMILY_IGNORED;}
}
VkResult VKAPI_CALL vkCreateCommandPool(VkDevice d,const VkCommandPoolCreateInfo *a,const VkAllocationCallbacks *pa,VkCommandPool *out){
    *out=nullptr;
    if(pa || a->pNext || a->queueFamilyIndex ||
       (a->flags&~(VK_COMMAND_POOL_CREATE_TRANSIENT_BIT|VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT)))
        return unsupported;
    VkResult r=make(context(d),out);
    if(*out)(*out)->reset=a->flags&VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    return r;
}
void VKAPI_CALL vkDestroyCommandPool(VkDevice d,VkCommandPool pool,const VkAllocationCallbacks*){
    if(!owns(context(d),pool))return;
    while(auto cmd=pool->head){
        pool->head=cmd->next;delete cmd;
    }
    delete pool;
}
VkResult VKAPI_CALL vkResetCommandPool(VkDevice d,VkCommandPool pool,VkCommandPoolResetFlags flags){
    if(!owns(context(d),pool) || (flags&~VK_COMMAND_POOL_RESET_RELEASE_RESOURCES_BIT))return invalid;
    for(auto cmd=pool->head;cmd;cmd=cmd->next){
        reset(cmd);
        if(flags)std::vector<Op>().swap(cmd->ops);
    }
    return VK_SUCCESS;
}
void VKAPI_CALL vkFreeCommandBuffers(VkDevice d,VkCommandPool pool,uint32_t count,const VkCommandBuffer *commands){
    if(!owns(context(d),pool))return;
    for(uint32_t i=0;i<count;i++){
        auto cmd=commands[i];
        if(!cmd)continue;
        VkCommandBuffer *it=&pool->head;
        while(*it && *it!=cmd)it=&(*it)->next;
        if(*it){*it=cmd->next;delete cmd;}
    }
}
VkResult VKAPI_CALL vkAllocateCommandBuffers(VkDevice d,const VkCommandBufferAllocateInfo *a,VkCommandBuffer *out){
    const uint32_t count=a->commandBufferCount;
    auto pool=a->commandPool;
    for(uint32_t i=0;i<count;i++)out[i]=nullptr;
    if(!owns(context(d),pool) || a->pNext || a->level!=VK_COMMAND_BUFFER_LEVEL_PRIMARY)return unsupported;
    for(uint32_t i=0;i<count;i++){
        auto cmd=new(std::nothrow) VkCommandBuffer_T{};
        if(!cmd){
            vkFreeCommandBuffers(d,pool,i,out);
            while(i)out[--i]=nullptr;
            return VK_ERROR_OUT_OF_HOST_MEMORY;
        }
        set_loader_magic_value(cmd);
        cmd->dispatch.ctx=pool->ctx;
        cmd->pool=pool;
        cmd->next=pool->head;pool->head=cmd;
        out[i]=cmd;
    }
    return VK_SUCCESS;
}
VkResult VKAPI_CALL vkResetCommandBuffer(VkCommandBuffer cmd,VkCommandBufferResetFlags flags){
    if(!cmd->pool->reset || (flags&~VK_COMMAND_BUFFER_RESET_RELEASE_RESOURCES_BIT))return invalid;
    reset(cmd);
    if(flags)std::vector<Op>().swap(cmd->ops);
    return VK_SUCCESS;
}
VkResult VKAPI_CALL vkBeginCommandBuffer(VkCommandBuffer cmd,const VkCommandBufferBeginInfo *a){
    if(cmd->phase==VkCommandBuffer_T::recording || (cmd->phase!=VkCommandBuffer_T::initial && !cmd->pool->reset))return invalid;
    if(a->pNext || (a->flags&~(VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT|VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT)))return unsupported;
    reset(cmd);
    cmd->oneShot=a->flags&VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    cmd->phase=VkCommandBuffer_T::recording;
    return VK_SUCCESS;
}
VkResult VKAPI_CALL vkEndCommandBuffer(VkCommandBuffer cmd){
    if(cmd->phase!=VkCommandBuffer_T::recording)return invalid;
    if(cmd->attachment)fail(cmd,invalid);
    cmd->phase=cmd->error==VK_SUCCESS?VkCommandBuffer_T::executable:VkCommandBuffer_T::consumed;
    return cmd->error;
}
void VKAPI_CALL vkCmdPipelineBarrier(VkCommandBuffer cmd,VkPipelineStageFlags,VkPipelineStageFlags,VkDependencyFlags flags,
    uint32_t memoryCount,const VkMemoryBarrier *memory,uint32_t bufferCount,const VkBufferMemoryBarrier *buffers,
    uint32_t imageCount,const VkImageMemoryBarrier *images){
    if(!recording(cmd))return;
    if(cmd->attachment || (flags&~VK_DEPENDENCY_BY_REGION_BIT))return fail(cmd);
    // The immediate context orders writes. Explicit readback blocks for GPU
    // completion and copies into coherent host memory before submission returns.
    for(uint32_t i=0;i<memoryCount;i++)if(memory[i].pNext)return fail(cmd);
    for(uint32_t i=0;i<bufferCount;i++){
        auto &b=buffers[i];
        if(b.pNext || !owns(context(cmd),b.buffer) || !b.buffer->binding.memory ||
           !family(b.srcQueueFamilyIndex) || !family(b.dstQueueFamilyIndex) ||
           !fits(b.buffer->size,b.offset,b.size))return fail(cmd);
    }
    for(uint32_t i=0;i<imageCount;i++){
        auto &b=images[i];
        if(b.pNext || !owns(context(cmd),b.image) || !b.image->binding.memory ||
           !family(b.srcQueueFamilyIndex) || !family(b.dstQueueFamilyIndex) ||
           !whole(b.subresourceRange,b.image->levels,b.image->depth) || !layoutFor(b.newLayout,b.image))return fail(cmd);
        append(cmd,{Op::transition,b.image,b.oldLayout,b.newLayout});
    }
}
void VKAPI_CALL vkCmdClearColorImage(VkCommandBuffer cmd,VkImage img,VkImageLayout layout,const VkClearColorValue *color,
                                    uint32_t count,const VkImageSubresourceRange *ranges){
    if(!recording(cmd))return;
    if(cmd->attachment || !usable(cmd,img,VK_IMAGE_USAGE_TRANSFER_DST_BIT) ||
       (layout!=VK_IMAGE_LAYOUT_GENERAL && layout!=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) ||
       img->levels>1 || !color || !count || !ranges)return fail(cmd);
    for(uint32_t i=0;i<count;i++)if(!whole(ranges[i]))return fail(cmd);
    Op op{Op::clearColor,img,layout};
    op.color=*color;append(cmd,op);
}
void VKAPI_CALL vkCmdCopyImageToBuffer(VkCommandBuffer cmd,VkImage img,VkImageLayout layout,VkBuffer dst,
                                       uint32_t count,const VkBufferImageCopy *regions){
    if(!recording(cmd))return;
    if(cmd->attachment || !usable(cmd,img,VK_IMAGE_USAGE_TRANSFER_SRC_BIT) ||
       (layout!=VK_IMAGE_LAYOUT_GENERAL && layout!=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL) ||
       !count || !regions || !owns(context(cmd),dst) || !(dst->usage&VK_BUFFER_USAGE_TRANSFER_DST_BIT) || !dst->binding.memory)return fail(cmd);
    const auto e=img->extent;
    for(uint32_t i=0;i<count;i++){
        const auto &r=regions[i];
        auto sub=r.imageSubresource;
        if(sub.aspectMask!=VK_IMAGE_ASPECT_COLOR_BIT || sub.mipLevel || sub.baseArrayLayer || sub.layerCount!=1 ||
           r.imageOffset.x || r.imageOffset.y || r.imageOffset.z || r.imageExtent.width!=e.width ||
           r.imageExtent.height!=e.height || r.imageExtent.depth!=1 || r.bufferOffset%4 ||
           (r.bufferRowLength && r.bufferRowLength<e.width) ||
           (r.bufferImageHeight && r.bufferImageHeight<e.height))return fail(cmd);
        Op op{Op::read,img,layout};
        op.dst=dst;op.offset=r.bufferOffset;
        op.pitch=VkDeviceSize(r.bufferRowLength?r.bufferRowLength:e.width)*4;
        if(!fits(dst->size,op.offset,op.pitch*(e.height-1)+e.width*4))return fail(cmd,invalid);
        append(cmd,op);
    }
}
void VKAPI_CALL vkCmdCopyBufferToImage(VkCommandBuffer cmd,VkBuffer src,VkImage img,VkImageLayout layout,
                                       uint32_t n,const VkBufferImageCopy *regions){
    if(!recording(cmd))return;
    if(cmd->attachment || !usable(cmd,img,VK_IMAGE_USAGE_TRANSFER_DST_BIT) ||
       (layout!=VK_IMAGE_LAYOUT_GENERAL && layout!=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) ||
       !n || !regions || !owns(context(cmd),src) || !(src->usage&VK_BUFFER_USAGE_TRANSFER_SRC_BIT) ||
       !src->binding.memory)return fail(cmd);
    for(uint32_t i=0;i<n;i++){
        auto &r=regions[i];auto sub=r.imageSubresource;auto e=r.imageExtent;auto pos=r.imageOffset;
        if(sub.mipLevel>=img->levels)return fail(cmd);
        const uint32_t mw=img->extent.width>>sub.mipLevel,mh=img->extent.height>>sub.mipLevel;
        const uint32_t w=mw?mw:1,h=mh?mh:1;
        const auto row=r.bufferRowLength?r.bufferRowLength:e.width;
        if(sub.aspectMask!=VK_IMAGE_ASPECT_COLOR_BIT || sub.baseArrayLayer ||
           sub.layerCount!=1 || pos.x<0 || pos.y<0 || pos.z || e.depth!=1 || !e.width || !e.height ||
           e.width>w || e.height>h ||
           uint32_t(pos.x)>w-e.width || uint32_t(pos.y)>h-e.height ||
           r.bufferOffset%4 || row<e.width || row>UINT32_MAX/4 ||
           (r.bufferImageHeight && r.bufferImageHeight<e.height))return fail(cmd);
        Op op{Op::uploadImage,img,layout};
        op.mip=sub.mipLevel;op.dst=src;op.offset=r.bufferOffset;op.pitch=row*4;
        op.region={{pos.x,pos.y},{e.width,e.height}};
        if(!fits(src->size,op.offset,op.pitch*(e.height-1)+e.width*4))return fail(cmd,invalid);
        append(cmd,op);
    }
}
void VKAPI_CALL vkCmdBindDescriptorSets(VkCommandBuffer cmd,VkPipelineBindPoint point,VkPipelineLayout layout,
                                        uint32_t first,uint32_t n,const VkDescriptorSet *sets,uint32_t dyn,const uint32_t*){
    if(!recording(cmd))return;
    auto c=context(cmd);
    if((point!=VK_PIPELINE_BIND_POINT_GRAPHICS && point!=VK_PIPELINE_BIND_POINT_COMPUTE) || first || n!=1 || dyn || !sets ||
       !owns(c,layout) || !owns(c,sets[0]) || !sets[0]->schema.matches(layout->schema))return fail(cmd);
    if(point==VK_PIPELINE_BIND_POINT_COMPUTE)cmd->storage=sets[0];
    else cmd->state.descriptor=sets[0];
}
void VKAPI_CALL vkCmdBeginRenderPass(VkCommandBuffer cmd,const VkRenderPassBeginInfo *a,VkSubpassContents contents){
    if(!recording(cmd))return;
    if(a->pNext || cmd->attachment || contents!=VK_SUBPASS_CONTENTS_INLINE ||
       !owns(context(cmd),a->framebuffer) || !owns(context(cmd),a->renderPass))return fail(cmd);
    auto img=a->framebuffer->image;
    const auto &color=a->renderPass->color;
    if(!usable(cmd,img,VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) ||
       a->renderArea.offset.x || a->renderArea.offset.y ||
       img->extent.width!=a->renderArea.extent.width || img->extent.height!=a->renderArea.extent.height ||
       (color.initialLayout!=VK_IMAGE_LAYOUT_UNDEFINED && !layoutFor(color.initialLayout,img)) ||
       !layoutFor(color.finalLayout,img))return fail(cmd);
    auto &pass=*a->renderPass;auto &frame=*a->framebuffer;
    if(img->msaa!=(color.samples==VK_SAMPLE_COUNT_4_BIT) || pass.hasDepth!=bool(frame.depth) ||
       pass.hasResolve!=bool(frame.resolve))return fail(cmd);
    if(pass.hasDepth){
        auto ds=cmd->depth=frame.depth;auto &desc=pass.depth;
        if(!usable(cmd,ds,VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT) || !layoutFor(desc.finalLayout,ds) ||
           (desc.initialLayout!=VK_IMAGE_LAYOUT_UNDEFINED && !layoutFor(desc.initialLayout,ds)))return fail(cmd);
        cmd->depthFinal=desc.finalLayout;
        constexpr auto layout=VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        append(cmd,{Op::transition,ds,desc.initialLayout,layout});
        Op clear{Op::clearDepthOp,ds,layout};
        clear.count=unsigned(desc.loadOp==VK_ATTACHMENT_LOAD_OP_CLEAR) |
                    (unsigned(desc.stencilLoadOp==VK_ATTACHMENT_LOAD_OP_CLEAR)<<1);
        if(clear.count){
            if(!a->pClearValues || a->clearValueCount<2)return fail(cmd,invalid);
            clear.depthClear=a->pClearValues[1].depthStencil;
            append(cmd,clear);
        }
    }
    if(pass.hasResolve){
        auto target=cmd->resolve=frame.resolve;auto &desc=pass.resolve;
        if(!usable(cmd,target,VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) || !layoutFor(desc.finalLayout,target) ||
           (desc.initialLayout!=VK_IMAGE_LAYOUT_UNDEFINED && !layoutFor(desc.initialLayout,target)))return fail(cmd);
        cmd->resolveFinal=desc.finalLayout;
        append(cmd,{Op::transition,target,desc.initialLayout,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL});
    }
    cmd->attachment=img;
    cmd->color=a->renderPass->subpass;
    cmd->finalLayout=color.finalLayout;
    append(cmd,{Op::transition,img,color.initialLayout,cmd->color});
    if(color.loadOp==VK_ATTACHMENT_LOAD_OP_CLEAR){
        if(!a->clearValueCount || !a->pClearValues)return fail(cmd,invalid);
        Op op{Op::clearColor,img,cmd->color};
        op.color=a->pClearValues[0].color;
        append(cmd,op);
    }
}
void VKAPI_CALL vkCmdEndRenderPass(VkCommandBuffer cmd){
    if(!recording(cmd))return;
    if(!cmd->attachment)return fail(cmd,invalid);
    if(cmd->resolve){
        Op op{Op::resolveOp,cmd->attachment,cmd->color};
        op.extra=cmd->resolve;
        append(cmd,op);
        append(cmd,{Op::transition,cmd->resolve,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,cmd->resolveFinal});
        cmd->resolve=nullptr;
    }
    if(cmd->depth){
        append(cmd,{Op::transition,cmd->depth,VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,cmd->depthFinal});
        cmd->depth=nullptr;
    }
    append(cmd,{Op::transition,cmd->attachment,cmd->color,cmd->finalLayout});
    cmd->attachment=nullptr;
}
void VKAPI_CALL vkCmdBindPipeline(VkCommandBuffer cmd,VkPipelineBindPoint point,VkPipeline pipeline){
    if(!recording(cmd))return;
    if(!owns(context(cmd),pipeline))return fail(cmd);
    if(point==VK_PIPELINE_BIND_POINT_COMPUTE && pipeline->compute){cmd->compute=pipeline;return;}
    if(point!=VK_PIPELINE_BIND_POINT_GRAPHICS || pipeline->compute)return fail(cmd);
    cmd->state.pipeline=pipeline;
    if(!pipeline->dynamicViewport)cmd->state.hasViewport=false;
    if(!pipeline->dynamicScissor)cmd->state.hasScissor=false;
}
void VKAPI_CALL vkCmdSetViewport(VkCommandBuffer cmd,uint32_t first,uint32_t n,const VkViewport *v){
    if(!recording(cmd))return;
    if(first || n!=1 || !v || !validViewport(*v))return fail(cmd);
    cmd->state.viewport=*v;cmd->state.hasViewport=true;
}
void VKAPI_CALL vkCmdSetScissor(VkCommandBuffer cmd,uint32_t first,uint32_t n,const VkRect2D *s){
    if(!recording(cmd))return;
    if(first || n!=1 || !s || !validScissor(*s))return fail(cmd);
    cmd->state.scissor=*s;cmd->state.hasScissor=true;
}
void VKAPI_CALL vkCmdBindVertexBuffers(VkCommandBuffer cmd,uint32_t first,uint32_t n,
                                       const VkBuffer *buffers,const VkDeviceSize *offsets){
    if(!recording(cmd))return;
    if(!buffers || !offsets || first>=slots || !n || n>slots-first)return fail(cmd);
    for(uint32_t i=0;i<n;++i){
        auto b=buffers[i];
        if(!owns(context(cmd),b) || !(b->usage&VK_BUFFER_USAGE_VERTEX_BUFFER_BIT) ||
           !b->binding.memory || offsets[i]%4 || offsets[i]>=b->size)return fail(cmd,invalid);
        cmd->state.vertex[first+i]={b,offsets[i]};
    }
}
void VKAPI_CALL vkCmdBindIndexBuffer(VkCommandBuffer cmd,VkBuffer b,VkDeviceSize offset,VkIndexType type){
    if(!recording(cmd))return;
    uint32_t bytes=type==VK_INDEX_TYPE_UINT16?2:type==VK_INDEX_TYPE_UINT32?4:0;
    if(!bytes || !owns(context(cmd),b) || !(b->usage&VK_BUFFER_USAGE_INDEX_BUFFER_BIT) ||
       !b->binding.memory || offset%bytes || !fits(b->size,offset,bytes))return fail(cmd,invalid);
    cmd->state.index={b,offset};cmd->state.indexSize=bytes;
}
void VKAPI_CALL vkCmdPushConstants(VkCommandBuffer cmd,VkPipelineLayout layout,VkShaderStageFlags stages,
                                   uint32_t offset,uint32_t size,const void *data){
    if(!recording(cmd))return;
    auto mask=pushMask(offset,size);
    if(!mask || !owns(context(cmd),layout) || !data || !stages ||
       (stages&~(graphicsStages[0]|graphicsStages[1])))return fail(cmd,invalid);
    for(unsigned j=0;j<2;j++)if(stages&graphicsStages[j]){
        if(mask&~layout->pushMask[j])return fail(cmd,invalid);
        std::memcpy(cmd->state.pushed[j]+offset/4,data,size);
        cmd->state.valid[j]|=mask;
    }
}
static void recordDraw(VkCommandBuffer cmd,uint32_t count,uint32_t instances,uint32_t first,
                       int32_t base,uint32_t firstInstance,bool indexed){
    if(!recording(cmd) || count<3 || !instances)return;
    const auto &s=cmd->state;auto p=s.pipeline;
    if(!cmd->attachment || !p || (p->dynamicViewport && !s.hasViewport) ||
       (p->dynamicScissor && !s.hasScissor))return fail(cmd,invalid);
    if(firstInstance || instances!=1 || first>UINT32_MAX-count)return fail(cmd);
    for(unsigned i=0;i<2;i++){
        auto &use=p->use[i];
        if((use.textures || use.uniforms) && (!s.descriptor || !s.descriptor->schema.matches(p->schema)))
            return fail(cmd,invalid);
        if(pushMask(0,use.pushBytes)&~s.valid[i])return fail(cmd,invalid);
    }
    if(indexed && (!p->graphics.inputCount || !s.indexSize || !s.index.buffer ||
       !fits(s.index.buffer->size,s.index.offset,VkDeviceSize(first+count)*s.indexSize)))return fail(cmd,invalid);
    for(uint32_t i=0;i<p->graphics.inputCount;i++){
        auto &a=p->graphics.attrs[i];
        auto &v=s.vertex[a.slot];
        VkDeviceSize last=indexed?0:first+count-1;
        if(!v.buffer || !fits(v.buffer->size,v.offset,last*p->graphics.stride[a.slot]+a.offset+vertexBytes(a.format)))
            return fail(cmd,invalid);
    }
    Op op{Op::triangles,cmd->attachment,cmd->color};
    if(bool(cmd->depth)!=p->graphics.depth || cmd->attachment->msaa!=p->graphics.multisample)
        return fail(cmd,invalid);
    op.extra=cmd->depth;
    op.state=s;
    if(!p->dynamicViewport)op.state.viewport=p->viewport;
    if(!p->dynamicScissor)op.state.scissor=p->scissor;
    op.first=first;op.count=count;op.indexed=indexed;op.baseVertex=base;
    if(op.state.scissor.extent.width && op.state.scissor.extent.height)append(cmd,op);
}
void VKAPI_CALL vkCmdDraw(VkCommandBuffer cmd,uint32_t n,uint32_t instances,uint32_t first,uint32_t start){
    recordDraw(cmd,n,instances,first,0,start,false);
}
void VKAPI_CALL vkCmdDrawIndexed(VkCommandBuffer cmd,uint32_t n,uint32_t instances,uint32_t first,int32_t base,uint32_t start){
    recordDraw(cmd,n,instances,first,base,start,true);
}
