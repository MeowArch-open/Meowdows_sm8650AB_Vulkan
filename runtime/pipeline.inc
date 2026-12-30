VkResult VKAPI_CALL vkCreateRenderPass(VkDevice d,const VkRenderPassCreateInfo *a,const VkAllocationCallbacks *pa,VkRenderPass *out){
    *out=nullptr;
    if(pa || a->pNext || a->flags || !a->attachmentCount || a->attachmentCount>3 || a->subpassCount!=1 ||
       !a->pAttachments || !a->pSubpasses)return unsupported;
    auto &color=a->pAttachments[0];
    auto &sub=a->pSubpasses[0];
    const bool depth=!!sub.pDepthStencilAttachment,resolve=!!sub.pResolveAttachments;
    const auto caps=context(d)->features;
    if(a->attachmentCount!=1u+depth+resolve || (resolve && color.samples!=VK_SAMPLE_COUNT_4_BIT) ||
       (color.samples!=VK_SAMPLE_COUNT_1_BIT && (!caps.msaa || color.samples!=VK_SAMPLE_COUNT_4_BIT)))return unsupported;
    if(depth){
        auto &ds=a->pAttachments[1];auto &ref=*sub.pDepthStencilAttachment;
        if(!caps.d24 || ref.attachment!=1 || ref.layout!=VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL ||
           ds.format!=VK_FORMAT_D24_UNORM_S8_UINT || ds.flags || ds.samples!=color.samples ||
           (ds.initialLayout==VK_IMAGE_LAYOUT_UNDEFINED && (ds.loadOp==VK_ATTACHMENT_LOAD_OP_LOAD ||
            ds.stencilLoadOp==VK_ATTACHMENT_LOAD_OP_LOAD)))return unsupported;
    }
    if(resolve){
        auto &target=a->pAttachments[1+depth];auto &ref=*sub.pResolveAttachments;
        if(ref.attachment!=1u+depth || ref.layout!=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL ||
           target.format!=format || target.samples!=VK_SAMPLE_COUNT_1_BIT || target.flags ||
           target.loadOp!=VK_ATTACHMENT_LOAD_OP_DONT_CARE)return unsupported;
    }
    if(color.flags || color.format!=format ||
       (color.loadOp!=VK_ATTACHMENT_LOAD_OP_CLEAR && color.loadOp!=VK_ATTACHMENT_LOAD_OP_LOAD &&
        color.loadOp!=VK_ATTACHMENT_LOAD_OP_DONT_CARE) ||
       (color.initialLayout==VK_IMAGE_LAYOUT_UNDEFINED && color.loadOp==VK_ATTACHMENT_LOAD_OP_LOAD) ||
       (color.storeOp!=VK_ATTACHMENT_STORE_OP_STORE && color.storeOp!=VK_ATTACHMENT_STORE_OP_DONT_CARE) ||
       sub.flags || sub.pipelineBindPoint!=VK_PIPELINE_BIND_POINT_GRAPHICS || sub.inputAttachmentCount ||
       sub.colorAttachmentCount!=1 || !sub.pColorAttachments || sub.pColorAttachments[0].attachment ||
       !colorLayout(sub.pColorAttachments[0].layout) || sub.preserveAttachmentCount)return unsupported;
    // External dependencies are serialized by the single immediate context.
    for(uint32_t i=0;i<a->dependencyCount;i++){
        const auto &dep=a->pDependencies[i];
        if(!((dep.srcSubpass==0 && dep.dstSubpass==VK_SUBPASS_EXTERNAL) ||
             (dep.srcSubpass==VK_SUBPASS_EXTERNAL && dep.dstSubpass==0)))return unsupported;
    }
    VkResult r=make(context(d),out);
    if(*out){
        auto &pass=**out;
        pass.color=color;pass.subpass=sub.pColorAttachments[0].layout;
        if((pass.hasDepth=depth))pass.depth=a->pAttachments[1];
        if((pass.hasResolve=resolve))pass.resolve=a->pAttachments[1+depth];
    }
    return r;
}
void VKAPI_CALL vkDestroyRenderPass(VkDevice d,VkRenderPass p,const VkAllocationCallbacks*){
    if(owns(context(d),p))delete p;
}
void VKAPI_CALL vkGetRenderAreaGranularity(VkDevice,VkRenderPass,VkExtent2D *extent){
    *extent={1,1};
}
VkResult VKAPI_CALL vkCreateFramebuffer(VkDevice d,const VkFramebufferCreateInfo *a,const VkAllocationCallbacks *pa,VkFramebuffer *out){
    *out=nullptr;
    auto ctx=context(d);
    if(pa || a->pNext || a->flags || !owns(ctx,a->renderPass) || a->layers!=1 ||
       !a->pAttachments)return unsupported;
    auto &pass=*a->renderPass;
    if(a->attachmentCount!=1u+pass.hasDepth+pass.hasResolve)return unsupported;
    VkFramebuffer_T frame{};
    for(uint32_t i=0;i<a->attachmentCount;i++){
        auto view=a->pAttachments[i];
        if(!owns(ctx,view) || !owns(ctx,view->image))return invalid;
        auto img=view->image;
        bool depth=i==1 && pass.hasDepth;
        if(img->depth!=depth || !(img->usage&(depth?VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT:VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)) ||
           img->msaa!=((!i || depth) && pass.color.samples==VK_SAMPLE_COUNT_4_BIT) ||
           img->extent.width!=a->width || img->extent.height!=a->height)return unsupported;
#ifdef ZORN_WSI
        if(img->presentable && a->attachmentCount>1 && a->width%64)return unsupported;
#endif
        if(!i)frame.image=img;
        else if(depth)frame.depth=img;
        else frame.resolve=img;
    }
    VkResult r=make(ctx,out);
    if(*out){frame.ctx=ctx;**out=frame;}
    return r;
}
void VKAPI_CALL vkDestroyFramebuffer(VkDevice d,VkFramebuffer fb,const VkAllocationCallbacks*){
    if(owns(context(d),fb))delete fb;
}
namespace {
constexpr VkShaderStageFlags graphicsStages[2]={VK_SHADER_STAGE_VERTEX_BIT,VK_SHADER_STAGE_FRAGMENT_BIT};
uint32_t pushMask(uint32_t offset,uint32_t size){
    if(!size || offset%4 || size%4 || offset>pushSize || size>pushSize-offset)return 0;
    return uint32_t(((uint64_t(1)<<(size/4))-1)<<(offset/4));
}
uint32_t vertexBytes(VkFormat fmt){
    switch(fmt){
    case VK_FORMAT_R32_SFLOAT:case VK_FORMAT_R8G8B8A8_UNORM:return 4;
    case VK_FORMAT_R32G32_SFLOAT:return 8;
    case VK_FORMAT_R32G32B32_SFLOAT:return 12;
    case VK_FORMAT_R32G32B32A32_SFLOAT:return 16;
    default:return 0;
    }
}
}
VkResult VKAPI_CALL vkCreatePipelineLayout(VkDevice d,const VkPipelineLayoutCreateInfo *a,const VkAllocationCallbacks *pa,VkPipelineLayout *out){
    *out=nullptr;
    if(pa || a->pNext || a->flags || a->setLayoutCount>1 ||
       (a->pushConstantRangeCount && !a->pPushConstantRanges))return unsupported;
    if(a->setLayoutCount && (!a->pSetLayouts || !owns(context(d),a->pSetLayouts[0])))return invalid;
    VkPipelineLayout_T val{};
    if(a->setLayoutCount)val.schema=a->pSetLayouts[0]->schema;
    for(uint32_t i=0;i<a->pushConstantRangeCount;i++){
        auto &r=a->pPushConstantRanges[i];auto mask=pushMask(r.offset,r.size);
        if(!mask || !r.stageFlags || (r.stageFlags&~(graphicsStages[0]|graphicsStages[1])))return unsupported;
        for(unsigned j=0;j<2;j++)if(r.stageFlags&graphicsStages[j]){
            if(val.pushMask[j])return invalid;
            val.pushMask[j]=mask;
        }
    }
    auto rc=make(context(d),out);
    if(*out){val.ctx=context(d);**out=val;}
    return rc;
}
void VKAPI_CALL vkDestroyPipelineLayout(VkDevice d,VkPipelineLayout p,const VkAllocationCallbacks*){
    if(owns(context(d),p))delete p;
}
VkResult VKAPI_CALL vkCreateShaderModule(VkDevice d,const VkShaderModuleCreateInfo *a,const VkAllocationCallbacks *pa,VkShaderModule *out){
    *out=nullptr;
    if(pa || a->pNext || a->flags || a->codeSize<20 || a->codeSize>(4u<<20) ||
       !a->pCode || a->codeSize%4 || a->pCode[0]!=0x07230203)return VK_ERROR_INVALID_SHADER_NV;
    auto words=std::unique_ptr<uint32_t[]>(new(std::nothrow) uint32_t[a->codeSize/4]);
    if(!words)return VK_ERROR_OUT_OF_HOST_MEMORY;
    std::memcpy(words.get(),a->pCode,a->codeSize);
    VkResult r=make(context(d),out);
    if(*out){(*out)->words=std::move(words);(*out)->bytes=a->codeSize;}
    return r;
}
void VKAPI_CALL vkDestroyShaderModule(VkDevice d,VkShaderModule m,const VkAllocationCallbacks*){
    if(owns(context(d),m))delete m;
}

namespace {
bool validViewport(VkViewport v){
    auto integer=[](float value){return value>=0 && value<=8192 && value==uint32_t(value);};
    return integer(v.x) && integer(v.y) && integer(v.width) && integer(v.height) &&
           v.width>0 && v.height>0 && v.x+v.width<=8192 && v.y+v.height<=8192 &&
           v.minDepth>=0 && v.maxDepth<=1 && v.minDepth<=v.maxDepth;
}
bool validScissor(VkRect2D s){
    return s.offset.x>=0 && s.offset.y>=0 &&
        uint64_t(s.offset.x)+s.extent.width<=INT32_MAX &&
        uint64_t(s.offset.y)+s.extent.height<=INT32_MAX;
}
struct Compiled {
    Blob code{};
    ~Compiled(){if(code.data)freeShader(code);}
};
VkResult graphics(Context *c,const VkGraphicsPipelineCreateInfo &a,VkPipeline *out){
    if(a.pNext || a.flags || !owns(c,a.layout) || !owns(c,a.renderPass) || a.subpass ||
       a.stageCount!=2 || !a.pStages || !a.pInputAssemblyState || !a.pVertexInputState ||
       !a.pRasterizationState || !a.pViewportState || !a.pMultisampleState ||
       !a.pColorBlendState)return unsupported;
    auto &ia=*a.pInputAssemblyState;
    auto &vi=*a.pVertexInputState;
    auto &rs=*a.pRasterizationState;
    auto &ms=*a.pMultisampleState;
    auto &vp=*a.pViewportState;
    auto &blend=*a.pColorBlendState;
    if(ia.flags || ia.pNext || ia.topology!=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST || ia.primitiveRestartEnable ||
       vi.flags || vi.pNext || vi.vertexAttributeDescriptionCount>maxInputs || vi.vertexBindingDescriptionCount>slots ||
       (vi.vertexAttributeDescriptionCount && !vi.pVertexAttributeDescriptions) ||
       (vi.vertexBindingDescriptionCount && !vi.pVertexBindingDescriptions) ||
       rs.flags || rs.pNext || rs.depthClampEnable || rs.rasterizerDiscardEnable ||
       rs.polygonMode!=VK_POLYGON_MODE_FILL || (rs.cullMode&~VK_CULL_MODE_FRONT_AND_BACK) || rs.cullMode==VK_CULL_MODE_FRONT_AND_BACK || rs.depthBiasEnable ||
       ms.flags || ms.pNext || ms.rasterizationSamples!=a.renderPass->color.samples || ms.sampleShadingEnable ||
       ms.alphaToCoverageEnable || ms.alphaToOneEnable || (ms.pSampleMask && ((*ms.pSampleMask&((1u<<ms.rasterizationSamples)-1))!=((1u<<ms.rasterizationSamples)-1))) ||
       vp.flags || vp.pNext || vp.viewportCount!=1 || vp.scissorCount!=1 ||
       blend.flags || blend.pNext || blend.logicOpEnable || blend.attachmentCount!=1 ||
       !blend.pAttachments || (blend.pAttachments[0].colorWriteMask&~15u) ||
       (a.renderPass->hasDepth && !a.pDepthStencilState))
        return unsupported;
    auto p=std::make_unique<VkPipeline_T>();
    p->ctx=c;
    p->schema=a.layout->schema;
    auto &g=p->graphics;
    g.multisample=ms.rasterizationSamples==VK_SAMPLE_COUNT_4_BIT;
    g.depth=a.renderPass->hasDepth;
    if(g.depth){
        auto &s=*a.pDepthStencilState;
        auto valid=[](VkStencilOpState a){
            return uint32_t(a.compareOp)<=7 && uint32_t(a.passOp)<=7 &&
                   uint32_t(a.failOp)<=7 && uint32_t(a.depthFailOp)<=7;
        };
        if(s.pNext || s.flags || s.depthBoundsTestEnable || uint32_t(s.depthCompareOp)>7 ||
           !valid(s.front) || !valid(s.back) ||
           (s.stencilTestEnable && (s.front.reference!=s.back.reference ||
              s.front.writeMask!=s.back.writeMask || s.front.compareMask!=s.back.compareMask)))return unsupported;
        g.ds=s;
    }
    g.blend=blend.pAttachments[0];g.front=rs.frontFace;g.cull=rs.cullMode;
    if(g.blend.blendEnable){
        auto factor=[](VkBlendFactor f){return f>=VK_BLEND_FACTOR_ZERO && f<=VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;};
        if(!factor(g.blend.srcColorBlendFactor)||!factor(g.blend.dstColorBlendFactor)||
           !factor(g.blend.srcAlphaBlendFactor)||!factor(g.blend.dstAlphaBlendFactor)||
           g.blend.alphaBlendOp!=VK_BLEND_OP_ADD || g.blend.colorBlendOp!=VK_BLEND_OP_ADD)return unsupported;
    }
    for(uint32_t i=0;i<vi.vertexBindingDescriptionCount;i++){
        auto &b=vi.pVertexBindingDescriptions[i];
        if(b.binding>=slots || g.stride[b.binding] || !b.stride || b.stride%4 || b.stride>2048 ||
           b.inputRate!=VK_VERTEX_INPUT_RATE_VERTEX)return unsupported;
        g.stride[b.binding]=b.stride;
    }
    uint32_t attrs=0;
    for(uint32_t i=0;i<vi.vertexAttributeDescriptionCount;i++){
        auto &v=vi.pVertexAttributeDescriptions[i];
        auto bytes=vertexBytes(v.format);
        if(v.location>=maxInputs || (attrs&(1u<<v.location)) || v.binding>=slots ||
           !bytes || v.offset>=2048 || v.offset%4 || v.offset+bytes>g.stride[v.binding])return unsupported;
        attrs|=1u<<v.location;
        g.attrs[g.inputCount++]={v.location,v.binding,v.offset,v.format};
    }
    if(auto dynamic=a.pDynamicState){
        if(dynamic->flags || dynamic->pNext || dynamic->dynamicStateCount>2)return unsupported;
        for(uint32_t i=0;i<dynamic->dynamicStateCount;i++){
            switch(dynamic->pDynamicStates[i]){
            case VK_DYNAMIC_STATE_VIEWPORT:p->dynamicViewport=true;break;
            case VK_DYNAMIC_STATE_SCISSOR:p->dynamicScissor=true;break;
            default:return unsupported;
            }
        }
    }
    if(!p->dynamicViewport){
        if(!vp.pViewports || !validViewport(*vp.pViewports))return unsupported;
        p->viewport=*vp.pViewports;
    }
    if(!p->dynamicScissor){
        if(!vp.pScissors || !validScissor(*vp.pScissors))return unsupported;
        p->scissor=*vp.pScissors;
    }
    Compiled vs,ps;
    for(unsigned i=0;i<2;i++){
        auto &s=a.pStages[i];
        if(s.flags || s.pNext || !s.pName || !*s.pName || !owns(c,s.module) ||
           (s.pSpecializationInfo && s.pSpecializationInfo->mapEntryCount) ||
           (s.stage!=VK_SHADER_STAGE_VERTEX_BIT && s.stage!=VK_SHADER_STAGE_FRAGMENT_BIT))
            return unsupported;
        auto &code=s.stage==VK_SHADER_STAGE_VERTEX_BIT ? vs.code:ps.code;
        if(code.data)return invalid;
        VkResult r=compileShader({s.module->words.get(),s.module->bytes},s.stage,s.pName,&code);
        if(r!=VK_SUCCESS)return r;
        if(!code.data || !code.size)return VK_ERROR_INVALID_SHADER_NV;
    }
    if(attrs!=vs.code.use.inputMask || (vs.code.vertexStream && attrs))return unsupported;
    p->use[0]=vs.code.use;p->use[1]=ps.code.use;
    for(unsigned i=0;i<2;++i){
        const auto &use=p->use[i];
        auto check=[&](uint32_t binding,VkDescriptorType type){
            int j=p->schema.find(binding);
            return j>=0 && p->schema.items[j].type==type && (p->schema.items[j].stages&graphicsStages[i]);
        };
        if(use.pushBytes && (pushMask(0,use.pushBytes)&~a.layout->pushMask[i]))return unsupported;
        for(uint32_t j=0;j<use.textures;++j)
            if(!check(use.texBinding[j],VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER))return unsupported;
        for(uint32_t j=0;j<use.uniforms;++j)
            if(!check(use.cbBinding[j],VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER))return unsupported;
    }
    VkResult r=createPipeline(c->backend,vs.code,ps.code,&p->native,&g);
    if(r==VK_SUCCESS)*out=p.release();
    return r;
}
}
VkResult VKAPI_CALL vkCreateGraphicsPipelines(VkDevice d,VkPipelineCache cache,uint32_t n,const VkGraphicsPipelineCreateInfo *infos,const VkAllocationCallbacks *pa,VkPipeline *out){
    for(uint32_t i=0;i<n;i++)out[i]=nullptr;
    if(pa || cache)return unsupported;
    for(uint32_t i=0;i<n;i++){
        VkResult r=checked([&]{return graphics(context(d),infos[i],&out[i]);});
        if(r!=VK_SUCCESS)return r;
    }
    return VK_SUCCESS;
}
void VKAPI_CALL vkDestroyPipeline(VkDevice d,VkPipeline p,const VkAllocationCallbacks*){
    if(!owns(context(d),p))return;
    destroyPipeline(p->ctx->backend,p->native);delete p;
}
