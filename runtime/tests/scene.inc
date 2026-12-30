// Native-ABI-free regression cases for the offscreen and WSI submission path.
static void testScene(Context &c,VkDevice d){
    VkBufferCreateInfo info{};
    info.sType=VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    info.size=512;
    info.usage=VK_BUFFER_USAGE_VERTEX_BUFFER_BIT|VK_BUFFER_USAGE_INDEX_BUFFER_BIT|
               VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    VkBuffer stream{};
    assert(!vkCreateBuffer(d,&info,nullptr,&stream));
    VkDeviceMemory memory{};
    VkMemoryAllocateInfo alloc{};
    alloc.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    alloc.memoryTypeIndex=1;alloc.allocationSize=512;
    assert(!vkAllocateMemory(d,&alloc,nullptr,&memory));
    VkBindBufferMemoryInfo both[2]{};
    both[0].sType=VK_STRUCTURE_TYPE_BIND_BUFFER_MEMORY_INFO;
    both[0].buffer=stream;both[0].memory=memory;both[1]=both[0];
    assert(vkBindBufferMemory2KHR(d,2,both)==invalid && !stream->binding.memory && !memory->bindings);
    assert(!vkBindBufferMemory2KHR(d,1,both));
    VkCommandBuffer_T cmd{};
    cmd.dispatch.ctx=&c;
    auto record=[&]{
        reset(&cmd);cmd.phase=VkCommandBuffer_T::recording;
    };
    record();
    vkCmdBindIndexBuffer(&cmd,stream,1,VK_INDEX_TYPE_UINT16);
    assert(cmd.error==invalid);
    VkPipelineLayout_T layout{};
    layout.ctx=&c;
    layout.pushMask[0]=pushMask(0,16);
    uint32_t words[4]={17,18,19,20};
    record();vkCmdPushConstants(&cmd,&layout,VK_SHADER_STAGE_VERTEX_BIT,12,8,words);
    assert(cmd.error==invalid && !cmd.state.valid[0]);
    record();vkCmdPushConstants(&cmd,&layout,VK_SHADER_STAGE_VERTEX_BIT,UINT32_MAX-3,8,words);
    assert(cmd.error==invalid);
    record();
    VkPipeline_T p{};
    p.ctx=&c;p.use[0].pushBytes=16;
    p.viewport.width=p.viewport.height=16;
    p.scissor.extent={16,16};
    p.graphics.inputCount=1;p.graphics.stride[0]=16;
    p.graphics.attrs[0]={0,0,0,VK_FORMAT_R32G32B32A32_SFLOAT};
    Target target{16,16,false};
    VkImage_T img{};
    img.ctx=&c;img.target=&target;img.binding.memory=memory;
    cmd.attachment=&img;
    VkDeviceSize offset=128;
    vkCmdBindVertexBuffers(&cmd,0,1,&stream,&offset);
    vkCmdBindIndexBuffer(&cmd,stream,0,VK_INDEX_TYPE_UINT16);
    vkCmdBindPipeline(&cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,&p);
    vkCmdPushConstants(&cmd,&layout,VK_SHADER_STAGE_VERTEX_BIT,0,sizeof words,words);
    vkCmdDrawIndexed(&cmd,3,1,0,-1,0);
    words[0]=97;
    vkCmdPushConstants(&cmd,&layout,VK_SHADER_STAGE_VERTEX_BIT,0,4,words);
    vkCmdDrawIndexed(&cmd,3,1,0,-1,0);
    assert(!cmd.error && cmd.ops.size()==2);
    assert(cmd.ops[0].state.pushed[0][0]==17 && cmd.ops[1].state.pushed[0][0]==97 &&
           cmd.ops[1].state.pushed[0][1]==18);
    vkCmdDrawIndexed(&cmd,3,1,255,-1,0);
    assert(cmd.error==invalid && cmd.ops.size()==2);
    auto send=[&](uint16_t a,uint16_t b,uint16_t e,VkResult rc){
        void *ptr{};
        assert(!vkMapMemory(d,memory,0,6,0,&ptr));
        uint16_t indices[]={a,b,e};
        std::memcpy(ptr,indices,6);
        vkUnmapMemory(d,memory);
        assert(execute(&c,cmd.ops[0])==rc);
    };
    send(1,2,3,VK_SUCCESS);
    send(0,2,3,invalid);
    send(1,2,25,invalid);
    send(1,2,24,VK_SUCCESS);
    record();
    VkImageCreateInfo im{};
    im.sType=VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;im.imageType=VK_IMAGE_TYPE_2D;
    im.format=VK_FORMAT_R8G8B8A8_UNORM;im.extent={4,4,1};im.arrayLayers=1;
    im.mipLevels=2;im.usage=VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
    VkImage images[2]{};
    // Exercise valid attachment descriptions against FL10, then the same
    // descriptions with the matching capability. Invalid mip chains alone
    // would not prove the feature gate.
    im.mipLevels=1;im.usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    im.samples=VK_SAMPLE_COUNT_4_BIT;
    assert(vkCreateImage(d,&im,nullptr,images)==VK_ERROR_FORMAT_NOT_SUPPORTED);
    c.features.msaa=true;
    assert(!vkCreateImage(d,&im,nullptr,images) && images[0]->msaa);
    assert(imageBytes(images[0])==16384);
    vkDestroyImage(d,images[0],nullptr);
    c.features={};
    im.samples=VK_SAMPLE_COUNT_1_BIT;im.format=VK_FORMAT_D24_UNORM_S8_UINT;
    im.usage=VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    assert(vkCreateImage(d,&im,nullptr,images)==VK_ERROR_FORMAT_NOT_SUPPORTED);
    c.features.d24=true;
    assert(!vkCreateImage(d,&im,nullptr,images) && images[0]->depth);
    vkDestroyImage(d,images[0],nullptr);
    c.features={};
    auto storageInfo=info;
    storageInfo.usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    VkBuffer storage{};
    assert(vkCreateBuffer(d,&storageInfo,nullptr,&storage)==unsupported && !storage);
    VkPipeline cs{};
    VkComputePipelineCreateInfo ci{};
    assert(vkCreateComputePipelines(d,nullptr,1,&ci,nullptr,&cs)==unsupported && !cs);
    vkCmdDispatch(&cmd,1,1,1);
    assert(cmd.error==invalid && cmd.ops.empty());
    record();
    im.format=VK_FORMAT_R8G8B8A8_UNORM;
    im.mipLevels=2;im.usage=VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
    VkDeviceMemory local{};
    alloc.memoryTypeIndex=0;alloc.allocationSize=16384;
    assert(!vkAllocateMemory(d,&alloc,nullptr,&local));
    VkBindImageMemoryInfo bindings[2]{};
    for(unsigned i=0;i<2;i++){
        assert(!vkCreateImage(d,&im,nullptr,&images[i]));
        bindings[i].sType=VK_STRUCTURE_TYPE_BIND_IMAGE_MEMORY_INFO;
        bindings[i].memory=local;bindings[i].image=images[i];
    }
    assert(vkBindImageMemory2KHR(d,2,bindings)==unsupported);
    assert(!images[0]->target && !images[0]->binding.memory && !local->bindings);
    bindings[1].memoryOffset=8192;
    assert(!vkBindImageMemory2KHR(d,2,bindings));
    for(auto image:images)vkDestroyImage(d,image,nullptr);
    vkFreeMemory(d,local,nullptr);
    vkDestroyBuffer(d,stream,nullptr);
    vkFreeMemory(d,memory,nullptr);
    assert(!c.reservedBytes && !counts[0]);
    puts("PASS KHR rollback, indexed range after remap, signed base, push snapshots, FL10 rejection of 4x, D24S8 and compute");
}
