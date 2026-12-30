#pragma once
// Use the same logical device, loader and queue as the window. Check results
// only after the application has requested a host transfer and waited on it.
static int beginExtra(Test &t){
    auto pool=info<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
    pool.queueFamilyIndex=t.session.family;
    CHECK(140,vkCreateCommandPool(t.device,&pool,nullptr,&t.pool));
    auto alloc=info<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
    alloc.commandPool=t.pool;alloc.commandBufferCount=1;
    CHECK(140,vkAllocateCommandBuffers(t.device,&alloc,&t.cmd));
    auto begin=info<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
    CHECK(140,vkBeginCommandBuffer(t.cmd,&begin));
    return 0;
}
static int finishExtra(Test &t,VkPipelineStageFlags stage,VkAccessFlags access){
    auto host=info<VkBufferMemoryBarrier>(VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER);
    host.srcAccessMask=access;host.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
    host.srcQueueFamilyIndex=host.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    host.buffer=t.buffer;host.size=VK_WHOLE_SIZE;
    vkCmdPipelineBarrier(t.cmd,stage,VK_PIPELINE_STAGE_HOST_BIT,0,0,nullptr,1,&host,0,nullptr);
    CHECK(141,vkEndCommandBuffer(t.cmd));
    auto fi=info<VkFenceCreateInfo>(VK_STRUCTURE_TYPE_FENCE_CREATE_INFO);
    CHECK(141,vkCreateFence(t.device,&fi,nullptr,&t.fence));
    auto submit=info<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
    submit.commandBufferCount=1;submit.pCommandBuffers=&t.cmd;
    CHECK(141,vkQueueSubmit(t.session.queue,1,&submit,t.fence));
    auto rc=vkWaitForFences(t.device,1,&t.fence,VK_TRUE,10000000000ULL);
    if(rc!=VK_SUCCESS){failed(142,"advanced fence",rc);fflush(stdout);_Exit(142);}
    return 0;
}
struct ExtraAttachments {
    VkDevice device;
    VkImage images[2]{};
    VkImageView views[2]{};
    VkDeviceMemory memory[2]{};
    ~ExtraAttachments(){
        for(unsigned j=0;j<2;j++){
            if(views[j])vkDestroyImageView(device,views[j],nullptr);
            if(images[j])vkDestroyImage(device,images[j],nullptr);
            if(memory[j])vkFreeMemory(device,memory[j],nullptr);
        }
    }
};
struct LayerPipelines {
    VkDevice device;
    VkPipeline pipes[3]{};
    ~LayerPipelines(){for(auto p:pipes)if(p)vkDestroyPipeline(device,p,nullptr);}
};
int coverage(Session &s,bool depth,bool multi){
    VkDevice d=s.device;
    ExtraAttachments extra{d};
    Test t(s,{64,64});
    LayerPipelines layers{d};
    if(int rc=t.resources())return rc;
    VkAttachmentDescription desc[3]{};
    VkImageView views[3]{};
    uint32_t n=1+depth+multi;
    const auto samples=multi?VK_SAMPLE_COUNT_4_BIT:VK_SAMPLE_COUNT_1_BIT;
    for(uint32_t i=0;i<n;i++){
        bool ds=i==1 && depth;
        bool output=multi?i==n-1:i==0;
        VkFormat fmt=ds?VK_FORMAT_D24_UNORM_S8_UINT:format;
        auto &a=desc[i];
        a.format=fmt;a.samples=output?VK_SAMPLE_COUNT_1_BIT:samples;
        a.loadOp=i && output?VK_ATTACHMENT_LOAD_OP_DONT_CARE:VK_ATTACHMENT_LOAD_OP_CLEAR;
        a.storeOp=output?VK_ATTACHMENT_STORE_OP_STORE:VK_ATTACHMENT_STORE_OP_DONT_CARE;
        a.stencilLoadOp=ds?VK_ATTACHMENT_LOAD_OP_CLEAR:VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        a.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
        a.finalLayout=ds?VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        if(!output){
            auto ii=info<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
            ii.imageType=VK_IMAGE_TYPE_2D;ii.extent={64,64,1};ii.arrayLayers=ii.mipLevels=1;
            ii.usage=ds?VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT:VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
            ii.format=fmt;ii.samples=samples;
            CHECK(143,vkCreateImage(d,&ii,nullptr,&extra.images[i]));
            VkMemoryRequirements req{};
            vkGetImageMemoryRequirements(d,extra.images[i],&req);
            if(int rc=s.allocate(req,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,&extra.memory[i]))return rc;
            CHECK(143,vkBindImageMemory(d,extra.images[i],extra.memory[i],0));
        }
        auto vi=info<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
        vi.image=output?t.image:extra.images[i];vi.viewType=VK_IMAGE_VIEW_TYPE_2D;
        vi.format=fmt;vi.subresourceRange=color;
        if(ds)vi.subresourceRange.aspectMask=VK_IMAGE_ASPECT_DEPTH_BIT|VK_IMAGE_ASPECT_STENCIL_BIT;
        CHECK(143,vkCreateImageView(d,&vi,nullptr,output?&t.view:&extra.views[i]));
        views[i]=output?t.view:extra.views[i];
    }
    VkAttachmentReference ref{0,desc[0].finalLayout},z{1,desc[1].finalLayout},out{n-1,desc[n-1].finalLayout};
    VkSubpassDescription sub{};
    sub.colorAttachmentCount=1;sub.pColorAttachments=&ref;
    if(depth)sub.pDepthStencilAttachment=&z;
    if(multi)sub.pResolveAttachments=&out;
    auto rp=info<VkRenderPassCreateInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO);
    rp.attachmentCount=n;rp.pAttachments=desc;rp.subpassCount=1;rp.pSubpasses=&sub;
    CHECK(144,vkCreateRenderPass(d,&rp,nullptr,&t.renderPass));
    auto fb=info<VkFramebufferCreateInfo>(VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO);
    fb.renderPass=t.renderPass;fb.attachmentCount=n;fb.pAttachments=views;
    fb.width=fb.height=64;fb.layers=1;
    CHECK(144,vkCreateFramebuffer(d,&fb,nullptr,&t.framebuffer));
    VkPushConstantRange range{VK_SHADER_STAGE_VERTEX_BIT,0,16};
    auto pl=info<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
    pl.pushConstantRangeCount=1;pl.pPushConstantRanges=&range;
    CHECK(145,vkCreatePipelineLayout(d,&pl,nullptr,&t.layout));
    VkPipelineShaderStageCreateInfo st[2]{};
    for(uint32_t i=0;i<2;i++){
        auto mi=info<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
        mi.pCode=i?shaders::coveragePS:shaders::coverageVS;
        mi.codeSize=i?sizeof(shaders::coveragePS):sizeof(shaders::coverageVS);
        auto &module=i?t.fs:t.vs;
        CHECK(145,vkCreateShaderModule(d,&mi,nullptr,&module));
        st[i].sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        st[i].stage=i?VK_SHADER_STAGE_FRAGMENT_BIT:VK_SHADER_STAGE_VERTEX_BIT;
        st[i].pName="main";st[i].module=module;
    }
    auto input=info<VkPipelineVertexInputStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
    auto ia=info<VkPipelineInputAssemblyStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);
    ia.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    auto raster=info<VkPipelineRasterizationStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO);
    raster.lineWidth=1;
    auto ms=info<VkPipelineMultisampleStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO);
    ms.rasterizationSamples=samples;
    VkPipelineColorBlendAttachmentState rgba{};rgba.colorWriteMask=15;
    auto blend=info<VkPipelineColorBlendStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO);
    blend.attachmentCount=1;blend.pAttachments=&rgba;
    VkViewport viewport{0,0,64,64,0,1};
    VkRect2D boxes[]={{{0,0},{depth?32u:64u,64}},{{0,0},{64,64}},{{0,0},{64,16}}};
    auto vp=info<VkPipelineViewportStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO);
    vp.viewportCount=vp.scissorCount=1;vp.pViewports=&viewport;
    auto ds=info<VkPipelineDepthStencilStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO);
    auto gp=info<VkGraphicsPipelineCreateInfo>(VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
    gp.layout=t.layout;gp.renderPass=t.renderPass;gp.stageCount=2;gp.pStages=st;
    gp.pVertexInputState=&input;gp.pInputAssemblyState=&ia;gp.pViewportState=&vp;
    gp.pRasterizationState=&raster;gp.pMultisampleState=&ms;gp.pColorBlendState=&blend;
    if(depth)gp.pDepthStencilState=&ds;
    const uint32_t draws=depth?3:1;
    for(uint32_t i=0;i<draws;i++){
        ds.depthTestEnable=ds.depthWriteEnable=i!=2;ds.depthCompareOp=VK_COMPARE_OP_LESS;
        ds.stencilTestEnable=i!=1;
        ds.front=ds.back={VK_STENCIL_OP_KEEP,i?VK_STENCIL_OP_KEEP:VK_STENCIL_OP_REPLACE,
                          VK_STENCIL_OP_KEEP,i?VK_COMPARE_OP_EQUAL:VK_COMPARE_OP_ALWAYS,255,255,3};
        vp.pScissors=&boxes[i];
        CHECK(146,vkCreateGraphicsPipelines(d,VK_NULL_HANDLE,1,&gp,nullptr,&layers.pipes[i]));
    }
    if(int rc=beginExtra(t))return rc;
    VkClearValue clears[2]{};
    clears[0].color.float32[3]=1;clears[1].depthStencil={1,0};
    auto begin=info<VkRenderPassBeginInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO);
    begin.framebuffer=t.framebuffer;begin.renderPass=t.renderPass;begin.renderArea.extent={64,64};
    begin.pClearValues=clears;begin.clearValueCount=1+depth;
    vkCmdBeginRenderPass(t.cmd,&begin,VK_SUBPASS_CONTENTS_INLINE);
    const float values[][4]={{1,0,0,.2f},{0,1,0,.8f},{0,0,1,.1f}};
    for(uint32_t i=0;i<draws;i++){
        vkCmdBindPipeline(t.cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,layers.pipes[i]);
        vkCmdPushConstants(t.cmd,t.layout,range.stageFlags,0,16,values[i]);
        vkCmdDraw(t.cmd,3,1,0,0);
    }
    vkCmdEndRenderPass(t.cmd);
    t.transition(VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                 VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,VK_ACCESS_TRANSFER_READ_BIT);
    VkBufferImageCopy region{};
    region.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};region.imageExtent={64,64,1};
    vkCmdCopyImageToBuffer(t.cmd,t.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,t.buffer,1,&region);
    if(int rc=finishExtra(t,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_TRANSFER_WRITE_BIT))return rc;
    void *data=nullptr;
    CHECK(147,vkMapMemory(d,t.hostMemory,0,VK_WHOLE_SIZE,0,&data));
    unsigned bad=0,edges=0;
    for(unsigned y=0;y<64;y++)for(unsigned x=0;x<64;x++){
        const auto p=static_cast<uint8_t*>(data)+4*(64*y+x);
        unsigned channel=!depth?0:x>=32?1:y<16?2:0;
        if(x+y==63 && !multi)continue;
        if(x+y==63)edges++;
        int expect=x+y>63?0:x+y==63?128:255;
        for(unsigned j=0;j<4;j++){
            int error=int(p[j])-(j==3?255:j==channel?expect:0);
            if(error>1 || error< -1)bad++;
        }
    }
    vkUnmapMemory(d,t.hostMemory);
    printf("vk.advanced d24s8=%u samples=%u edge=%u bad=%u\n",unsigned(depth),unsigned(samples),edges,bad);
    return bad?failed(148,"depth/stencil or resolve"):0;
}

struct StorageSet {
    VkDevice d;
    VkDescriptorPool pool{};
    VkDescriptorSetLayout schema{};
    ~StorageSet(){
        if(pool)vkDestroyDescriptorPool(d,pool,nullptr);
        if(schema)vkDestroyDescriptorSetLayout(d,schema,nullptr);
    }
};
int computeProbe(Session &s){
    VkDevice d=s.device;
    PFN_vkCreateComputePipelines vkCreateComputePipelines{};
    PFN_vkCmdDispatch vkCmdDispatch{};
    INIT_FN(150,vkGetDeviceProcAddr,d,vkCreateComputePipelines)
    INIT_FN(150,vkGetDeviceProcAddr,d,vkCmdDispatch)
    StorageSet storage{d};
    Test t(s,{});
    constexpr unsigned guard=64,words=64*6*2,total=words+2*guard;
    auto bi=info<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
    bi.size=total*4;bi.usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    CHECK(151,vkCreateBuffer(d,&bi,nullptr,&t.buffer));
    VkMemoryRequirements req{};
    vkGetBufferMemoryRequirements(d,t.buffer,&req);
    if(int rc=s.allocate(req,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,&t.hostMemory))return rc;
    CHECK(151,vkBindBufferMemory(d,t.buffer,t.hostMemory,0));
    void *bytes=nullptr;
    CHECK(151,vkMapMemory(d,t.hostMemory,0,VK_WHOLE_SIZE,0,&bytes));
    for(unsigned i=0;i<total;i++)static_cast<uint32_t*>(bytes)[i]=i^0x1234abcdu;
    vkUnmapMemory(d,t.hostMemory);
    VkDescriptorSetLayoutBinding binding{3,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr};
    auto li=info<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
    li.bindingCount=1;li.pBindings=&binding;
    CHECK(152,vkCreateDescriptorSetLayout(d,&li,nullptr,&storage.schema));
    VkDescriptorPoolSize size{binding.descriptorType,1};
    auto pi=info<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
    pi.maxSets=pi.poolSizeCount=1;pi.pPoolSizes=&size;
    CHECK(152,vkCreateDescriptorPool(d,&pi,nullptr,&storage.pool));
    auto ai=info<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
    ai.descriptorPool=storage.pool;ai.descriptorSetCount=1;ai.pSetLayouts=&storage.schema;
    VkDescriptorSet set{};
    CHECK(152,vkAllocateDescriptorSets(d,&ai,&set));
    auto write=info<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
    VkDescriptorBufferInfo view{t.buffer,guard*4,words*4};
    write.dstSet=set;write.dstBinding=3;write.descriptorCount=1;
    write.descriptorType=binding.descriptorType;write.pBufferInfo=&view;
    vkUpdateDescriptorSets(d,1,&write,0,nullptr);
    auto layout=info<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
    layout.setLayoutCount=1;layout.pSetLayouts=&storage.schema;
    CHECK(153,vkCreatePipelineLayout(d,&layout,nullptr,&t.layout));
    auto mi=info<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
    mi.pCode=shaders::update;mi.codeSize=sizeof(shaders::update);
    CHECK(153,vkCreateShaderModule(d,&mi,nullptr,&t.vs));
    auto ci=info<VkComputePipelineCreateInfo>(VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO);
    ci.stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    ci.stage.pName="main";ci.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;ci.stage.module=t.vs;
    ci.layout=t.layout;
    CHECK(154,vkCreateComputePipelines(d,VK_NULL_HANDLE,1,&ci,nullptr,&t.pipeline));
    if(int rc=beginExtra(t))return rc;
    vkCmdBindPipeline(t.cmd,VK_PIPELINE_BIND_POINT_COMPUTE,t.pipeline);
    vkCmdBindDescriptorSets(t.cmd,VK_PIPELINE_BIND_POINT_COMPUTE,t.layout,0,1,&set,0,nullptr);
    auto barrier=info<VkBufferMemoryBarrier>(VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER);
    barrier.buffer=t.buffer;barrier.offset=view.offset;barrier.size=view.range;
    barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    barrier.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;
    barrier.dstAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT;
    for(unsigned j=0;j<3;j++){
        if(j)vkCmdPipelineBarrier(t.cmd,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                  0,0,nullptr,1,&barrier,0,nullptr);
        vkCmdDispatch(t.cmd,8,3,2);
    }
    if(int rc=finishExtra(t,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_ACCESS_SHADER_WRITE_BIT))return rc;
    CHECK(155,vkMapMemory(d,t.hostMemory,0,VK_WHOLE_SIZE,0,&bytes));
    unsigned bad=0;
    for(unsigned i=0;i<total;i++){
        uint32_t expected=i^0x1234abcdu;
        if(i>=guard && i<guard+words){
            unsigned n=i-guard;
            for(unsigned pass=0;pass<3;pass++)
                expected=expected*17u+n%64+(n/64%6)*31+(n/384)*307+11;
        }
        if(static_cast<uint32_t*>(bytes)[i]!=expected)++bad;
    }
    vkUnmapMemory(d,t.hostMemory);
    printf("vk.advanced dispatch=3 words=%u guards=%u bad=%u\n",words,guard*2,bad);
    return bad?failed(156,"compute SSBO result"):0;
}
