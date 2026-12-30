// One storage descriptor, any set-zero binding. No specialization, indirect
// dispatch or external memory. The host-visible range is checked on submit.
VkResult VKAPI_CALL vkCreateComputePipelines(VkDevice device,VkPipelineCache cache,uint32_t n,
    const VkComputePipelineCreateInfo *infos,const VkAllocationCallbacks *pa,VkPipeline *out){
    auto c=context(device);
    for(uint32_t i=0;i<n;i++)out[i]=nullptr;
    if(!c->features.compute || cache || pa || !infos)return unsupported;
    for(uint32_t i=0;i<n;i++){
        auto &a=infos[i];auto &s=a.stage;
        if(a.flags || a.pNext || s.flags || s.pNext || !owns(c,a.layout) ||
           !owns(c,s.module) || s.stage!=VK_SHADER_STAGE_COMPUTE_BIT ||
           !s.pName || s.pSpecializationInfo)return unsupported;
        Compiled shader{};
        auto r=compileShader({s.module->words.get(),s.module->bytes},s.stage,s.pName,&shader.code);
        if(r!=VK_SUCCESS)return r;
        auto &schema=a.layout->schema;
        int slot=schema.find(shader.code.use.storageBinding);
        if(slot<0 || schema.items[slot].type!=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER)return unsupported;
        std::unique_ptr<VkPipeline_T> p(new(std::nothrow) VkPipeline_T{});
        if(!p)return VK_ERROR_OUT_OF_HOST_MEMORY;
        p->ctx=c;p->compute=true;p->schema=schema;p->use[0]=shader.code.use;
        r=createCompute(c->backend,shader.code,&p->native);
        if(r!=VK_SUCCESS)return r;
        out[i]=p.release();
    }
    return VK_SUCCESS;
}
void VKAPI_CALL vkCmdDispatch(VkCommandBuffer cmd,uint32_t x,uint32_t y,uint32_t z){
    if(!recording(cmd))return;
    if(!cmd->compute || cmd->attachment || !cmd->storage || x>65535 || y>65535 || z>65535 ||
       !cmd->compute->schema.matches(cmd->storage->schema))return fail(cmd,invalid);
    if(!x || !y || !z)return;
    Op op{Op::computeOp,nullptr};
    op.state.pipeline=cmd->compute;op.state.descriptor=cmd->storage;
    op.groups={x,y,z};
    append(cmd,op);
}
static VkResult executeCompute(Context *c,const std::vector<Op> &ops,size_t &at){
    auto &state=ops[at].state;
    auto p=state.pipeline;
    auto set=state.descriptor;
    if(!owns(c,p) || !p->compute || !owns(c,set) || !p->schema.matches(set->schema))return invalid;
    int j=set->schema.find(p->use[0].storageBinding);
    if(j<0)return invalid;
    auto &view=set->values[j].buffer;
    auto b=view.buffer;
    if(!owns(c,b) || !b->binding.memory || !b->binding.memory->base ||
       !(b->usage&VK_BUFFER_USAGE_STORAGE_BUFFER_BIT) || !fits(b->size,view.offset,view.range) ||
       !view.range || view.range>(16u<<20) || view.range%4 || view.offset%16)return invalid;
    // Keep consecutive dispatches on the same UAV, including across buffer
    // barriers. The immediate context orders UAV hazards. Rebind each time.
    std::vector<DispatchSize> groups;
    groups.push_back(ops[at].groups);
    while(at+1<ops.size()){
        auto &next=ops[at+1];
        if(next.kind!=Op::computeOp || next.state.pipeline!=p || next.state.descriptor!=set)break;
        groups.push_back(next.groups);
        ++at;
    }
    auto &mem=*b->binding.memory;
    auto rc=dispatchCompute(c->backend,p->native,mem.base+b->binding.offset+view.offset,
                            uint32_t(view.range),groups.data(),groups.size());
    if(rc==VK_SUCCESS)++mem.version;
    return rc;
}
