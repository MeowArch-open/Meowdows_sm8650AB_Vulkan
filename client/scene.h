#pragma once
// One interleaved vertex stream, two index formats, a camera UBO and two
// sampled images. The second draw changes the push block in two writes.
struct Scene {
    VkDevice device{};
    VkBuffer arena{};
    VkDeviceMemory memory{},allocation[2]{};
    VkImage image[2]{};
    VkImageView view[2]{};
    VkSampler sampler{};
    VkDescriptorSetLayout schema{};
    VkDescriptorPool pool{};
    VkDescriptorSet set{};
    bool pending=true;
    static constexpr auto stages=VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT;
    static constexpr VkVertexInputBindingDescription binding{0,24,VK_VERTEX_INPUT_RATE_VERTEX};
    static constexpr VkVertexInputAttributeDescription attributes[]={
        {0,0,VK_FORMAT_R32G32B32A32_SFLOAT,0},{1,0,VK_FORMAT_R32G32_SFLOAT,16}};
    ~Scene(){
        if(pool)vkDestroyDescriptorPool(device,pool,nullptr);
        if(schema)vkDestroyDescriptorSetLayout(device,schema,nullptr);
        if(sampler)vkDestroySampler(device,sampler,nullptr);
        for(unsigned i=0;i<2;i++){
            if(view[i])vkDestroyImageView(device,view[i],nullptr);
            if(image[i])vkDestroyImage(device,image[i],nullptr);
            if(allocation[i])vkFreeMemory(device,allocation[i],nullptr);
        }
        if(arena)vkDestroyBuffer(device,arena,nullptr);
        if(memory)vkFreeMemory(device,memory,nullptr);
    }
    int init(Session &s){
        device=s.device;
        auto buf=info<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
        buf.size=1024;
        buf.usage=VK_BUFFER_USAGE_VERTEX_BUFFER_BIT|VK_BUFFER_USAGE_INDEX_BUFFER_BIT|
                  VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        CHECK(130,vkCreateBuffer(device,&buf,nullptr,&arena));
        auto bq=info<VkBufferMemoryRequirementsInfo2>(VK_STRUCTURE_TYPE_BUFFER_MEMORY_REQUIREMENTS_INFO_2);
        bq.buffer=arena;
        auto needs=info<VkMemoryRequirements2>(VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2);
        vkGetBufferMemoryRequirements2KHR(device,&bq,&needs);
        auto &req=needs.memoryRequirements;
        if(int rc=s.allocate(req,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,&memory))return rc;
        auto bind=info<VkBindBufferMemoryInfo>(VK_STRUCTURE_TYPE_BIND_BUFFER_MEMORY_INFO);
        bind.buffer=arena;bind.memory=memory;
        CHECK(130,vkBindBufferMemory2KHR(device,1,&bind));
        void *bytes=nullptr;
        CHECK(130,vkMapMemory(device,memory,0,VK_WHOLE_SIZE,0,&bytes));
        auto raw=static_cast<uint8_t*>(bytes);
        memset(raw,0,1024);
        const float vertices[][6]={{-1,-1,0,1,.25f,.25f},{1,-1,0,1,.75f,.25f},
                                    {1,1,0,1,.75f,.75f},{-1,1,0,1,.25f,.75f}};
        const uint16_t small[]={31,0,1,2,2,3,0};
        const uint32_t large[]={31,1,2,3,3,4,1};
        const float camera[]={.54f,.47f,.12f,1};
        const uint8_t colorMap[]={200,20,220,255,200,220,220,255,200,20,40,255,200,220,40,255};
        memcpy(raw+32,vertices,sizeof(vertices));
        memcpy(raw+144,small,sizeof(small));memcpy(raw+160,large,sizeof(large));
        memcpy(raw+256,camera,sizeof(camera));
        memcpy(raw+512,colorMap,sizeof(colorMap));
        for(unsigned i=0;i<20;i++){
            const uint8_t poison[]={255,0,0,255},detail[]={120,80,220,255};
            memcpy(raw+544+i*4,i<16?poison:detail,4);
        }
        vkUnmapMemory(device,memory);
        VkBindImageMemoryInfo batch[2]{};
        for(uint32_t i=0;i<2;i++){
            auto im=info<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
            im.imageType=VK_IMAGE_TYPE_2D;im.format=format;
            im.extent={2u<<i,2u<<i,1};im.mipLevels=1+i;im.arrayLayers=1;
            im.samples=VK_SAMPLE_COUNT_1_BIT;
            im.usage=VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
            CHECK(131,vkCreateImage(device,&im,nullptr,&image[i]));
            auto iq=info<VkImageMemoryRequirementsInfo2>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_REQUIREMENTS_INFO_2);
            iq.image=image[i];
            vkGetImageMemoryRequirements2KHR(device,&iq,&needs);
            if(int rc=s.allocate(req,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,&allocation[i]))return rc;
            batch[i].sType=VK_STRUCTURE_TYPE_BIND_IMAGE_MEMORY_INFO;
            batch[i].image=image[i];batch[i].memory=allocation[i];
        }
        CHECK(131,vkBindImageMemory2KHR(device,2,batch));
        for(unsigned i=0;i<2;++i){
            auto vi=info<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
            vi.image=image[i];vi.viewType=VK_IMAGE_VIEW_TYPE_2D;vi.format=format;
            vi.subresourceRange=color;vi.subresourceRange.levelCount=1+i;
            CHECK(131,vkCreateImageView(device,&vi,nullptr,&view[i]));
        }
        auto si=info<VkSamplerCreateInfo>(VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO);
        si.minFilter=si.magFilter=VK_FILTER_LINEAR;si.mipmapMode=VK_SAMPLER_MIPMAP_MODE_LINEAR;
        si.addressModeU=si.addressModeV=si.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        si.maxAnisotropy=si.maxLod=1;
        CHECK(132,vkCreateSampler(device,&si,nullptr,&sampler));
        constexpr auto tex=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,ubo=VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        const VkDescriptorSetLayoutBinding bindings[]={{7,tex,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr},
            {5,ubo,1,VK_SHADER_STAGE_VERTEX_BIT,nullptr},{2,tex,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr}};
        auto li=info<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
        li.bindingCount=3;li.pBindings=bindings;
        CHECK(132,vkCreateDescriptorSetLayout(device,&li,nullptr,&schema));
        VkDescriptorPoolSize sizes[]={{tex,2},{ubo,1}};
        auto pi=info<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
        pi.poolSizeCount=2;pi.pPoolSizes=sizes;pi.maxSets=1;
        CHECK(132,vkCreateDescriptorPool(device,&pi,nullptr,&pool));
        auto ai=info<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
        ai.descriptorPool=pool;ai.descriptorSetCount=1;ai.pSetLayouts=&schema;
        CHECK(132,vkAllocateDescriptorSets(device,&ai,&set));
        struct Payload {VkDescriptorImageInfo images[2];VkDescriptorBufferInfo uniform;};
        const Payload payload{{{sampler,view[0],VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                               {sampler,view[1],VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}},{arena,256,16}};
        const VkDescriptorUpdateTemplateEntry entries[]={
            {7,0,1,tex,sizeof(VkDescriptorImageInfo),0},{2,0,1,tex,0,0},
            {5,0,1,ubo,offsetof(Payload,uniform),0}};
        auto ti=info<VkDescriptorUpdateTemplateCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_UPDATE_TEMPLATE_CREATE_INFO);
        ti.descriptorSetLayout=schema;
        ti.descriptorUpdateEntryCount=3;ti.pDescriptorUpdateEntries=entries;
        VkDescriptorUpdateTemplate update{};
        CHECK(133,vkCreateDescriptorUpdateTemplateKHR(device,&ti,nullptr,&update));
        vkUpdateDescriptorSetWithTemplateKHR(device,set,update,&payload);
        vkDestroyDescriptorUpdateTemplateKHR(device,update,nullptr);
        return 0;
    }
    void prepare(VkCommandBuffer cmd){
        if(!pending || !schema)return;
        pending=false;
        for(unsigned i=0;i<2;i++){
            auto b=info<VkImageMemoryBarrier>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER);
            b.image=image[i];b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
            b.subresourceRange=color;b.subresourceRange.levelCount=1+i;
            b.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            b.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
            vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,
                                 0,0,nullptr,0,nullptr,1,&b);
            VkBufferImageCopy boxes[2]{};
            for(unsigned j=0;j<=i;j++){
                boxes[j].bufferOffset=i?544+64*j:512;
                boxes[j].imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,j,0,1};
                boxes[j].imageExtent={(2u<<i)>>j,(2u<<i)>>j,1};
            }
            vkCmdCopyBufferToImage(cmd,arena,image[i],b.newLayout,1+i,boxes);
            b.oldLayout=b.newLayout;b.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            b.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;b.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
            vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                 0,0,nullptr,0,nullptr,1,&b);
        }
    }
    void render(VkCommandBuffer cmd,VkPipelineLayout layout,float t){
        VkDeviceSize offset=32;
        vkCmdBindVertexBuffers(cmd,0,1,&arena,&offset);
        vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,0,1,&set,0,nullptr);
        const float a=t*.72f;
        const float back[]={.94f*cosf(a),.94f*sinf(a),-.115f,0,.35f+.5f*t,1,.5f,1};
        vkCmdPushConstants(cmd,layout,stages,0,32,back);
        vkCmdBindIndexBuffer(cmd,arena,144,VK_INDEX_TYPE_UINT16);
        vkCmdDrawIndexed(cmd,6,1,1,0,0);
        const float front[]={.7f*cosf(a)+.21f*sinf(a),.21f*cosf(a)-.7f*sinf(a),.10f,.02f,
                             .95f,.65f,1,.5f};
        vkCmdPushConstants(cmd,layout,stages,0,16,front);
        vkCmdPushConstants(cmd,layout,stages,16,16,front+4);
        vkCmdBindIndexBuffer(cmd,arena,160,VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(cmd,6,1,1,-1,0);
    }
};
