// Reflect bounded set-zero resources before compacting DXBC slots. SPIRV-Cross generates
// shader source at pipeline creation. Pixel execution belongs to the GPU.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3dcompiler.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include "bridge.h"
#include "spirv_hlsl.hpp"

namespace zrvk {
namespace {
struct ResultBlob {
    ID3DBlob *blob=nullptr;
    ~ResultBlob(){if(blob)blob->Release();}
};
bool framing(Blob b){
    if(!b.data || b.size<20 || b.size%4 || b.size>(1u<<20))return false;
    auto w=static_cast<const uint32_t*>(b.data);
    if(w[0]!=0x07230203 || w[1]!=0x00010000 || !w[3] || w[3]>65536 || w[4])return false;
    for(size_t i=5;i<b.size/4;){
        const uint32_t n=w[i]>>16;
        if(!n || n>b.size/4-i)return false;
        if((w[i]&0xffff)==spv::OpCapability && (n!=2 || w[i+1]!=spv::CapabilityShader))return false;
        i+=n;
    }
    return true;
}
}
void freeShader(Blob dxbc){delete[] static_cast<const uint8_t*>(dxbc.data);}
VkResult compileShader(Blob bytes,VkShaderStageFlagBits stage,const char *entry,Blob *out){
    if(!out)return VK_ERROR_INITIALIZATION_FAILED;
    *out={};
    if(!entry || !*entry || !framing(bytes))return VK_ERROR_INVALID_SHADER_NV;
    const bool cs=stage==VK_SHADER_STAGE_COMPUTE_BIT;
    if(!cs && stage!=VK_SHADER_STAGE_VERTEX_BIT && stage!=VK_SHADER_STAGE_FRAGMENT_BIT)
        return VK_ERROR_FEATURE_NOT_PRESENT;
    try {
        const bool vs=stage==VK_SHADER_STAGE_VERTEX_BIT;
        const auto execution=cs?spv::ExecutionModelGLCompute:vs?spv::ExecutionModelVertex:spv::ExecutionModelFragment;
        spirv_cross::CompilerHLSL c(static_cast<const uint32_t*>(bytes.data),bytes.size/4);
        bool matched=false;
        for(const auto &ep:c.get_entry_points_and_stages()){
            if(ep.execution_model==execution && ep.name==entry)matched=true;
        }
        if(!matched)return VK_ERROR_INVALID_SHADER_NV;
        c.set_entry_point(entry,execution);
        const auto res=c.get_shader_resources();
        if(res.uniform_buffers.size()>slots || res.storage_buffers.size()!=unsigned(cs) ||
           !res.storage_images.empty() || res.sampled_images.size()>slots ||
           !res.subpass_inputs.empty() || !res.separate_images.empty() ||
           !res.separate_samplers.empty() || res.push_constant_buffers.size()>1 ||
           res.stage_outputs.size()>(vs?maxInputs:1u) || res.stage_inputs.size()>maxInputs)
            return VK_ERROR_FEATURE_NOT_PRESENT;
        ShaderUse use{};
        if(cs){
            const auto &ssbo=res.storage_buffers.front();
            const auto x=c.get_execution_mode_argument(spv::ExecutionModeLocalSize,0);
            const auto y=c.get_execution_mode_argument(spv::ExecutionModeLocalSize,1);
            const auto z=c.get_execution_mode_argument(spv::ExecutionModeLocalSize,2);
            if(!x || !y || !z || x>1024 || y>1024 || z>64 || x*y*z>1024 ||
               !res.uniform_buffers.empty() || !res.sampled_images.empty() || !res.push_constant_buffers.empty() ||
               !c.get_type(ssbo.type_id).array.empty() ||
               !c.has_decoration(ssbo.id,spv::DecorationDescriptorSet) ||
               c.get_decoration(ssbo.id,spv::DecorationDescriptorSet) ||
               !c.has_decoration(ssbo.id,spv::DecorationBinding))return VK_ERROR_FEATURE_NOT_PRESENT;
            use.storageBinding=c.get_decoration(ssbo.id,spv::DecorationBinding);
            c.set_decoration(ssbo.id,spv::DecorationBinding,0);
        }
        for(const auto &item:res.uniform_buffers){
            auto size=c.get_declared_struct_size(c.get_type(item.base_type_id));
            if(!size || size>65536 || !c.get_type(item.type_id).array.empty() ||
               !c.has_decoration(item.id,spv::DecorationDescriptorSet) ||
               c.get_decoration(item.id,spv::DecorationDescriptorSet)!=0 ||
               !c.has_decoration(item.id,spv::DecorationBinding))return VK_ERROR_FEATURE_NOT_PRESENT;
            auto slot=use.uniforms++;
            use.cbBinding[slot]=c.get_decoration(item.id,spv::DecorationBinding);
            use.cbSize[slot]=uint32_t(size);
            c.set_decoration(item.id,spv::DecorationBinding,slot);
        }
        for(const auto &item:res.push_constant_buffers){
            auto size=c.get_declared_struct_size(c.get_type(item.base_type_id));
            if(!size || size>pushSize || (size&3))return VK_ERROR_FEATURE_NOT_PRESENT;
            use.pushBytes=uint32_t(size);
            spirv_cross::HLSLResourceBinding push{};
            push.stage=execution;
            push.desc_set=spirv_cross::ResourceBindingPushConstantDescriptorSet;
            push.binding=spirv_cross::ResourceBindingPushConstantBinding;
            push.cbv.register_binding=use.uniforms;
            c.add_hlsl_resource_binding(push);
        }
        uint32_t sampledBinding=UINT32_MAX;
        for(const auto &item:res.sampled_images){
            const auto &ty=c.get_type(item.type_id);
            if(vs || !ty.array.empty() || ty.image.dim!=spv::Dim2D || ty.image.arrayed ||
               ty.image.ms || ty.image.depth || ty.image.sampled!=1 ||
               c.get_type(ty.image.type).basetype!=spirv_cross::SPIRType::Float ||
               !c.has_decoration(item.id,spv::DecorationDescriptorSet) ||
               c.get_decoration(item.id,spv::DecorationDescriptorSet)!=0 ||
               !c.has_decoration(item.id,spv::DecorationBinding))
                return VK_ERROR_FEATURE_NOT_PRESENT;
            const uint32_t slot=use.textures++;
            use.texBinding[slot]=c.get_decoration(item.id,spv::DecorationBinding);
            if(!slot)sampledBinding=use.texBinding[slot];
            c.set_decoration(item.id,spv::DecorationBinding,slot);
        }
        for(auto *io:{&res.stage_inputs,&res.stage_outputs}){
            for(const auto &item:*io){
                auto &t=c.get_type(item.type_id);
                uint32_t loc=c.get_decoration(item.id,spv::DecorationLocation);
                if(t.basetype!=spirv_cross::SPIRType::Float || !t.vecsize || t.vecsize>4 ||
                   t.width!=32 || t.columns!=1 || !t.array.empty() ||
                   !c.has_decoration(item.id,spv::DecorationLocation) || loc>=maxInputs ||
                   (!vs && io==&res.stage_outputs && loc))return VK_ERROR_FEATURE_NOT_PRESENT;
                if(vs && io==&res.stage_inputs)use.inputMask|=1u<<loc;
            }
        }
        // The private ID stream is exclusive with application attributes.
        bool vertexStream=false;
        if(vs)for(const auto &bi:res.builtin_inputs){
            if(bi.builtin!=spv::BuiltInVertexIndex)continue;
            const auto id=bi.resource.id;
            const auto &type=c.get_type(bi.value_type_id);
            if(use.inputMask || vertexStream || type.basetype!=spirv_cross::SPIRType::Int ||
               type.width!=32 || type.vecsize!=1 || type.columns!=1 || !type.array.empty())
                return VK_ERROR_FEATURE_NOT_PRESENT;
            c.unset_decoration(id,spv::DecorationBuiltIn);
            c.set_decoration(id,spv::DecorationLocation,0);
            vertexStream=true;
        }
        auto opts=c.get_common_options();
        // D3D NDC grows upward, positive-height Vulkan viewports grow down.
        // Both depth conventions already use [0,1].
        opts.vertex.flip_vert_y=vs;
        c.set_common_options(opts);
        auto hlsl=c.get_hlsl_options();
        hlsl.shader_model=cs?50:40;
        hlsl.force_storage_buffer_as_uav=cs;
        hlsl.support_nonzero_base_vertex_base_instance=false;
        c.set_hlsl_options(hlsl);
        auto src=c.compile();
        ResultBlob code,errors;
        const char *target=cs?"cs_5_0":vs?"vs_4_0":"ps_4_0";
        HRESULT hr=D3DCompile(src.data(),src.size(),"ZornVk",nullptr,nullptr,
            "main",target,D3DCOMPILE_OPTIMIZATION_LEVEL3|D3DCOMPILE_ENABLE_STRICTNESS,0,
            &code.blob,&errors.blob);
        if(FAILED(hr) || !code.blob){
            std::fprintf(stderr,"icd.compile.failed=%s hr=%08lx\n",target,(unsigned long)hr);
            if(errors.blob)
                std::fwrite(errors.blob->GetBufferPointer(),1,errors.blob->GetBufferSize(),stderr);
            return hr==E_OUTOFMEMORY?VK_ERROR_OUT_OF_HOST_MEMORY:VK_ERROR_INVALID_SHADER_NV;
        }
        size_t size=code.blob->GetBufferSize();
        if(size<32 || std::memcmp(code.blob->GetBufferPointer(),"DXBC",4))
            return VK_ERROR_INVALID_SHADER_NV;
        auto data=new(std::nothrow) uint8_t[size];
        if(!data)return VK_ERROR_OUT_OF_HOST_MEMORY;
        std::memcpy(data,code.blob->GetBufferPointer(),size);
        *out={data,size,vertexStream,sampledBinding,use};
        std::fprintf(stderr,"icd.compile=%s spirv=%zu dxbc=%zu\n",target,bytes.size,size);
        // Capture exact native compiler output for replay, only for this
        // opt-in test. Windows D3DCompiler and the host's Wine may differ.
        if(std::getenv("ZORN_VK_CAPTURE") && size<=8192){
            const char hex[]="0123456789abcdef";
            char encoded[16385];
            for(size_t j=0;j<size;++j){
                encoded[j*2]=hex[data[j]>>4];
                encoded[j*2+1]=hex[data[j]&15];
            }
            encoded[2*size]=0;
            std::fprintf(stderr,"icd.dxbc=%s %s\n",target,encoded);
        }
        return VK_SUCCESS;
    } catch(const std::bad_alloc &) {return VK_ERROR_OUT_OF_HOST_MEMORY;}
      catch(const std::exception& e) {
        std::fprintf(stderr,"icd.spirv.error=%.250s\n",e.what());
        return VK_ERROR_INVALID_SHADER_NV;
    } catch(...) { return VK_ERROR_INVALID_SHADER_NV; }
}
}
