// Dispatch is gated by the extensions enabled at device creation. The
// non-sparse allocation rules are identical to the core 1.0 entry points.
void VKAPI_CALL vkGetBufferMemoryRequirements2KHR(VkDevice d,const VkBufferMemoryRequirementsInfo2 *q,
                                                   VkMemoryRequirements2 *out){
    vkGetBufferMemoryRequirements(d,q->buffer,&out->memoryRequirements);
}
void VKAPI_CALL vkGetImageMemoryRequirements2KHR(VkDevice d,const VkImageMemoryRequirementsInfo2 *q,
                                                  VkMemoryRequirements2 *out){
    vkGetImageMemoryRequirements(d,q->image,&out->memoryRequirements);
}
void VKAPI_CALL vkGetImageSparseMemoryRequirements2KHR(VkDevice,const VkImageSparseMemoryRequirementsInfo2 *,
                                                       uint32_t *n,VkSparseImageMemoryRequirements2 *){
    *n=0;
}
VkResult VKAPI_CALL vkBindBufferMemory2KHR(VkDevice d,uint32_t n,const VkBindBufferMemoryInfo *items){
    if(!n || !items)return invalid;
    for(uint32_t i=0;i<n;++i){
        auto &it=items[i];
        auto rc=it.pNext?unsupported:vkBindBufferMemory(d,it.buffer,it.memory,it.memoryOffset);
        if(rc!=VK_SUCCESS){
            while(i)items[--i].buffer->binding.detach();
            return rc;
        }
    }
    return VK_SUCCESS;
}
VkResult VKAPI_CALL vkBindImageMemory2KHR(VkDevice d,uint32_t n,const VkBindImageMemoryInfo *items){
    if(!n || !items)return invalid;
    for(uint32_t i=0;i<n;++i){
        auto &it=items[i];
        auto rc=it.pNext?unsupported:vkBindImageMemory(d,it.image,it.memory,it.memoryOffset);
        if(rc!=VK_SUCCESS){
            while(i){
                auto img=items[--i].image;
                img->binding.detach();
                destroyTarget(context(d)->backend,img->target);
                img->target=nullptr;
            }
            return rc;
        }
    }
    return VK_SUCCESS;
}
VkResult VKAPI_CALL vkCreateDescriptorUpdateTemplateKHR(VkDevice d,const VkDescriptorUpdateTemplateCreateInfo *ci,
                                                       const VkAllocationCallbacks *pa,VkDescriptorUpdateTemplate *out){
    *out=nullptr;
    if(pa || ci->flags || ci->pNext || ci->templateType!=VK_DESCRIPTOR_UPDATE_TEMPLATE_TYPE_DESCRIPTOR_SET ||
       !owns(context(d),ci->descriptorSetLayout) || !ci->descriptorUpdateEntryCount ||
       ci->descriptorUpdateEntryCount>maxBindings || !ci->pDescriptorUpdateEntries)return unsupported;
    auto &layout=ci->descriptorSetLayout->schema;
    for(uint32_t i=0;i<ci->descriptorUpdateEntryCount;i++){
        auto &entry=ci->pDescriptorUpdateEntries[i];
        int j=layout.find(entry.dstBinding);
        if(j<0 || entry.descriptorCount!=1 || entry.dstArrayElement ||
           entry.descriptorType!=layout.items[j].type || entry.offset>SIZE_MAX-64)return unsupported;
    }
    auto rc=make(context(d),out);
    if(*out){
        (*out)->schema=layout;
        (*out)->count=ci->descriptorUpdateEntryCount;
        std::memcpy((*out)->entries,ci->pDescriptorUpdateEntries,(*out)->count*sizeof((*out)->entries[0]));
    }
    return rc;
}
void VKAPI_CALL vkDestroyDescriptorUpdateTemplateKHR(VkDevice d,VkDescriptorUpdateTemplate t,const VkAllocationCallbacks*){
    if(owns(context(d),t))delete t;
}
void VKAPI_CALL vkUpdateDescriptorSetWithTemplateKHR(VkDevice d,VkDescriptorSet set,
                                                      VkDescriptorUpdateTemplate t,const void *data){
    if(!data || !owns(context(d),set) || !owns(context(d),t) || !t->schema.matches(set->schema))return;
    for(uint32_t i=0;i<t->count;i++){
        auto &e=t->entries[i];
        auto base=static_cast<const unsigned char*>(data)+e.offset;
        VkWriteDescriptorSet w{};
        w.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w.dstSet=set;w.dstBinding=e.dstBinding;w.descriptorType=e.descriptorType;w.descriptorCount=1;
        VkDescriptorBufferInfo b{};
        VkDescriptorImageInfo img{};
        if(e.descriptorType!=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER){
            std::memcpy(&b,base,sizeof b);w.pBufferInfo=&b;
        }else{
            std::memcpy(&img,base,sizeof img);w.pImageInfo=&img;
        }
        vkUpdateDescriptorSets(d,1,&w,0,nullptr);
    }
}
