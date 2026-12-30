#pragma once
// One image, two descriptor sets. Split the same triangle across the two
// filters so a lost sampler rebind cannot pass both halves of the readback.
struct TextureFixture {
    VkDevice device{};
    VkImage image{};
    VkImageView view{};
    VkBuffer src{};
    VkDeviceMemory memory{},host{};
    VkSampler samplers[2]{};
    VkDescriptorSetLayout schema{};
    VkDescriptorPool pool{};
    VkDescriptorSet sets[2]{};
    bool pending=false;
    ~TextureFixture(){
        if(pool)vkDestroyDescriptorPool(device,pool,nullptr);
        if(schema)vkDestroyDescriptorSetLayout(device,schema,nullptr);
        for(auto sampler:samplers)if(sampler)vkDestroySampler(device,sampler,nullptr);
        if(view)vkDestroyImageView(device,view,nullptr);
        if(image)vkDestroyImage(device,image,nullptr);
        if(src)vkDestroyBuffer(device,src,nullptr);
        if(memory)vkFreeMemory(device,memory,nullptr);
        if(host)vkFreeMemory(device,host,nullptr);
    }
    int init(Session &s){
        device=s.device;
        auto im=info<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
        im.imageType=VK_IMAGE_TYPE_2D;
        im.format=format;
        im.extent={16,16,1};
        im.mipLevels=im.arrayLayers=1;
        im.samples=VK_SAMPLE_COUNT_1_BIT;
        im.tiling=VK_IMAGE_TILING_OPTIMAL;
        im.usage=VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
        CHECK(126,vkCreateImage(device,&im,nullptr,&image));
        VkMemoryRequirements req{};
        vkGetImageMemoryRequirements(device,image,&req);
        if(int rc=s.allocate(req,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,&memory))return rc;
        CHECK(126,vkBindImageMemory(device,image,memory,0));
        auto vi=info<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
        vi.image=image;
        vi.viewType=VK_IMAGE_VIEW_TYPE_2D;
        vi.format=format;
        vi.subresourceRange=color;
        CHECK(126,vkCreateImageView(device,&vi,nullptr,&view));
        auto buf=info<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
        buf.size=16+16*20*4;
        buf.usage=VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        CHECK(127,vkCreateBuffer(device,&buf,nullptr,&src));
        vkGetBufferMemoryRequirements(device,src,&req);
        if(int rc=s.allocate(req,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,&host))return rc;
        CHECK(127,vkBindBufferMemory(device,src,host,0));
        void *data=nullptr;
        CHECK(127,vkMapMemory(device,host,0,VK_WHOLE_SIZE,0,&data));
        memset(data,0xcc,size_t(buf.size));
        for(int y=0;y<16;++y)for(int x=0;x<16;++x){
            auto p=static_cast<uint8_t*>(data)+16+(y*20+x)*4;
            p[0]=((x^y)&1)?220:36;
            p[1]=90;
            p[2]=uint8_t(252-p[0]);
            p[3]=255;
        }
        vkUnmapMemory(device,host);
        constexpr auto type=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        VkDescriptorSetLayoutBinding binding{3,type,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
        auto li=info<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
        li.bindingCount=1;
        li.pBindings=&binding;
        CHECK(128,vkCreateDescriptorSetLayout(device,&li,nullptr,&schema));
        VkDescriptorPoolSize size{type,2};
        auto pi=info<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
        pi.poolSizeCount=1;
        pi.pPoolSizes=&size;
        pi.maxSets=2;
        CHECK(128,vkCreateDescriptorPool(device,&pi,nullptr,&pool));
        VkDescriptorSetLayout schemas[]={schema,schema};
        auto ai=info<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
        ai.descriptorPool=pool;
        ai.descriptorSetCount=2;
        ai.pSetLayouts=schemas;
        CHECK(128,vkAllocateDescriptorSets(device,&ai,sets));
        for(int i=0;i<2;++i){
            auto si=info<VkSamplerCreateInfo>(VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO);
            si.minFilter=si.magFilter=i?VK_FILTER_LINEAR:VK_FILTER_NEAREST;
            si.addressModeU=si.addressModeV=si.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            si.maxAnisotropy=1;
            CHECK(129,vkCreateSampler(device,&si,nullptr,&samplers[i]));
            VkDescriptorImageInfo sampled{samplers[i],view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            auto write=info<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
            write.dstSet=sets[i];
            write.dstBinding=3;
            write.descriptorCount=1;
            write.descriptorType=type;
            write.pImageInfo=&sampled;
            vkUpdateDescriptorSets(device,1,&write,0,nullptr);
        }
        pending=true;
        return 0;
    }
    void prepare(VkCommandBuffer cmd){
        if(!pending)return;
        pending=false;
        auto barrier=info<VkImageMemoryBarrier>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER);
        barrier.image=image;
        barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        barrier.subresourceRange=color;
        barrier.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,
                             0,nullptr,0,nullptr,1,&barrier);
        VkBufferImageCopy parts[2]{};
        for(int i=0;i<2;++i){
            parts[i].bufferOffset=16+i*8*20*4;
            parts[i].bufferRowLength=20;
            parts[i].imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
            parts[i].imageOffset={0,i*8,0};
            parts[i].imageExtent={16,8,1};
        }
        vkCmdCopyBufferToImage(cmd,src,image,barrier.newLayout,2,parts);
        barrier.oldLayout=barrier.newLayout;
        barrier.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,0,
                             0,nullptr,0,nullptr,1,&barrier);
    }
};
