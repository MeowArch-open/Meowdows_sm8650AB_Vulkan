// Set zero supports sparse bindings. Descriptor values are read at submission.
// Copy layout identity into each consumer; layout handles need not survive.
VkResult VKAPI_CALL vkCreateSampler(VkDevice d,const VkSamplerCreateInfo *a,const VkAllocationCallbacks *pa,VkSampler *out){
    *out=nullptr;
    auto address=[](VkSamplerAddressMode m){return m==VK_SAMPLER_ADDRESS_MODE_REPEAT ||
        m==VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT || m==VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;};
    auto filter=[](VkFilter f){return f==VK_FILTER_NEAREST || f==VK_FILTER_LINEAR;};
    if(pa || a->flags || a->pNext || !filter(a->minFilter) || !filter(a->magFilter) ||
       !address(a->addressModeU) || !address(a->addressModeV) || !address(a->addressModeW) ||
       (a->mipmapMode!=VK_SAMPLER_MIPMAP_MODE_NEAREST && a->mipmapMode!=VK_SAMPLER_MIPMAP_MODE_LINEAR) ||
       a->mipLodBias!=0 || a->anisotropyEnable || a->compareEnable || a->unnormalizedCoordinates ||
       !(a->minLod<=a->maxLod))return unsupported;
    auto c=context(d);
    VkResult rc=make(c,out);
    if(rc==VK_SUCCESS){
        rc=checked([&]{return createSampler(c->backend,*a,&(*out)->native);});
        if(rc!=VK_SUCCESS){delete *out;*out=nullptr;}
    }
    return rc;
}
void VKAPI_CALL vkDestroySampler(VkDevice d,VkSampler s,const VkAllocationCallbacks*){
    if(owns(context(d),s)){destroySampler(s->native);delete s;}
}
VkResult VKAPI_CALL vkCreateDescriptorSetLayout(VkDevice d,const VkDescriptorSetLayoutCreateInfo *a,
                                                const VkAllocationCallbacks *pa,VkDescriptorSetLayout *out){
    *out=nullptr;
    if(pa || a->flags || a->pNext || a->bindingCount>maxBindings ||
       (a->bindingCount && !a->pBindings))return unsupported;
    Schema schema{};
    for(uint32_t i=0;i<a->bindingCount;++i){
        auto &b=a->pBindings[i];
        if(b.binding==UINT32_MAX || b.descriptorCount!=1 || b.pImmutableSamplers ||
           !b.stageFlags || schema.find(b.binding)>=0)return unsupported;
        if(b.descriptorType==VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER){
            if(b.stageFlags!=VK_SHADER_STAGE_FRAGMENT_BIT || ++schema.tex>slots)return unsupported;
        }else if(b.descriptorType==VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER){
            if((b.stageFlags&~(VK_SHADER_STAGE_FRAGMENT_BIT|VK_SHADER_STAGE_VERTEX_BIT)) ||
               ++schema.ubo>slots)return unsupported;
        }else if(b.descriptorType==VK_DESCRIPTOR_TYPE_STORAGE_BUFFER){
            if(!context(d)->features.compute || b.stageFlags!=VK_SHADER_STAGE_COMPUTE_BIT || ++schema.ssbo>1)
                return unsupported;
        }else return unsupported;
        schema.items[schema.count++]={b.binding,b.descriptorType,b.stageFlags};
    }
    auto rc=make(context(d),out);
    if(*out)(*out)->schema=schema;
    return rc;
}
void VKAPI_CALL vkDestroyDescriptorSetLayout(VkDevice d,VkDescriptorSetLayout layout,const VkAllocationCallbacks*){
    if(owns(context(d),layout))delete layout;
}
VkResult VKAPI_CALL vkCreateDescriptorPool(VkDevice d,const VkDescriptorPoolCreateInfo *a,
                                          const VkAllocationCallbacks *pa,VkDescriptorPool *out){
    *out=nullptr;
    if(pa || a->pNext || (a->flags&~VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT) ||
       !a->maxSets || !a->poolSizeCount || !a->pPoolSizes)return unsupported;
    uint64_t tex=0,ubo=0,ssbo=0;
    for(uint32_t i=0;i<a->poolSizeCount;i++){
        auto &size=a->pPoolSizes[i];
        if(size.type==VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER)tex+=size.descriptorCount;
        else if(size.type==VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER)ubo+=size.descriptorCount;
        else if(size.type==VK_DESCRIPTOR_TYPE_STORAGE_BUFFER && context(d)->features.compute)ssbo+=size.descriptorCount;
        else return unsupported;
    }
    auto rc=make(context(d),out);
    if(*out){
        (*out)->limit=a->maxSets;(*out)->tex=tex;(*out)->ubo=ubo;(*out)->ssbo=ssbo;
        (*out)->individual=a->flags&VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    }
    return rc;
}
VkResult VKAPI_CALL vkResetDescriptorPool(VkDevice d,VkDescriptorPool pool,VkDescriptorPoolResetFlags flags){
    if(!owns(context(d),pool)||flags)return invalid;
    pool->sets.clear();pool->usedTex=pool->usedUbo=pool->usedSsbo=0;
    return VK_SUCCESS;
}
void VKAPI_CALL vkDestroyDescriptorPool(VkDevice d,VkDescriptorPool pool,const VkAllocationCallbacks*){
    if(owns(context(d),pool))delete pool;
}
VkResult VKAPI_CALL vkAllocateDescriptorSets(VkDevice d,const VkDescriptorSetAllocateInfo *a,VkDescriptorSet *out){
    auto pool=a->descriptorPool;
    auto c=context(d);
    const auto n=a->descriptorSetCount;
    for(uint32_t i=0;i<n;i++)out[i]=nullptr;
    if(!owns(c,pool)||a->pNext||!n||!a->pSetLayouts)return invalid;
    const auto base=pool->sets.size();
    if(n>pool->limit-base)return VK_ERROR_OUT_OF_POOL_MEMORY;
    uint64_t tex=0,ubo=0,ssbo=0;
    for(uint32_t i=0;i<n;i++){
        if(!owns(c,a->pSetLayouts[i]))return invalid;
        auto &s=a->pSetLayouts[i]->schema;
        tex+=s.tex;ubo+=s.ubo;ssbo+=s.ssbo;
    }
    if(ssbo>pool->ssbo-pool->usedSsbo || tex>pool->tex-pool->usedTex || ubo>pool->ubo-pool->usedUbo)return VK_ERROR_OUT_OF_POOL_MEMORY;
    auto rc=checked([&]{
        for(uint32_t i=0;i<n;i++){
            auto set=std::make_unique<VkDescriptorSet_T>();
            set->ctx=c;set->pool=pool;set->schema=a->pSetLayouts[i]->schema;
            pool->sets.push_back(std::move(set));
        }
        return VK_SUCCESS;
    });
    if(rc!=VK_SUCCESS){pool->sets.resize(base);return rc;}
    pool->usedTex+=tex;pool->usedUbo+=ubo;pool->usedSsbo+=ssbo;
    for(uint32_t i=0;i<n;i++)out[i]=pool->sets[base+i].get();
    return VK_SUCCESS;
}
VkResult VKAPI_CALL vkFreeDescriptorSets(VkDevice d,VkDescriptorPool pool,uint32_t n,const VkDescriptorSet *sets){
    auto c=context(d);
    if(!owns(c,pool)||!pool->individual)return invalid;
    for(uint32_t i=0;i<n;i++)if(sets[i] && (!owns(c,sets[i]) || sets[i]->pool!=pool))return invalid;
    for(uint32_t i=0;i<n;i++)if(sets[i]){
        auto &v=pool->sets;
        for(size_t j=0;j<v.size();j++)if(v[j].get()==sets[i]){
            pool->usedTex-=v[j]->schema.tex;pool->usedUbo-=v[j]->schema.ubo;pool->usedSsbo-=v[j]->schema.ssbo;
            if(j+1<v.size())v[j]=std::move(v.back());
            v.pop_back();break;
        }
    }
    return VK_SUCCESS;
}
void VKAPI_CALL vkUpdateDescriptorSets(VkDevice d,uint32_t n,const VkWriteDescriptorSet *writes,
                                       uint32_t copies,const VkCopyDescriptorSet *copy){
    auto c=context(d);
    for(uint32_t i=0;i<n;i++){
        auto &w=writes[i];
        auto set=w.dstSet;
        if(!owns(c,set))continue;
        const int j=set->schema.find(w.dstBinding);
        if(j<0)continue;
        auto &entry=set->values[j];entry={};
        if(w.pNext || w.dstArrayElement || w.descriptorCount!=1 ||
           w.descriptorType!=set->schema.items[j].type)continue;
        bool storage=w.descriptorType==VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        if(storage || w.descriptorType==VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER){
            if(!w.pBufferInfo)continue;
            auto b=*w.pBufferInfo;
            if(!owns(c,b.buffer) || !(b.buffer->usage&(storage?VK_BUFFER_USAGE_STORAGE_BUFFER_BIT:VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT)) ||
               !fits(b.buffer->size,b.offset,b.range) || b.offset%16)continue;
            if(b.range==VK_WHOLE_SIZE)b.range=b.buffer->size-b.offset;
            if(!b.range || (storage?(b.range%4 || b.range>(16u<<20)):b.range>65536))continue;
            entry.buffer=b;
        }else if(w.pImageInfo){
            auto &image=*w.pImageInfo;
            if(!owns(c,image.sampler) || !owns(c,image.imageView) ||
               !(image.imageView->image->usage&VK_IMAGE_USAGE_SAMPLED_BIT) ||
               (image.imageLayout!=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL &&
                image.imageLayout!=VK_IMAGE_LAYOUT_GENERAL))continue;
            entry.image=image;
        }
    }
    for(uint32_t i=0;i<copies;i++){
        auto &w=copy[i];
        if(!owns(c,w.dstSet) || !owns(c,w.srcSet))continue;
        int j=w.dstSet->schema.find(w.dstBinding),k=w.srcSet->schema.find(w.srcBinding);
        if(j<0)continue;
        bool valid=k>=0 && !w.pNext && w.descriptorCount==1 && !w.srcArrayElement && !w.dstArrayElement &&
            w.srcSet->schema.items[k].type==w.dstSet->schema.items[j].type;
        w.dstSet->values[j]=valid?w.srcSet->values[k]:VkDescriptorSet_T::Entry{};
    }
}
