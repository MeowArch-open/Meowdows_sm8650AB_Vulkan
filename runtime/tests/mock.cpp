// Host-only instrumentation. The readback stub writes two guard markers.
// It has no renderer and never supplies a matching pixel test.
#include "../../bridge.h"
#include <cassert>
#include <cstring>
#include <stdexcept>
namespace {
unsigned counts[9], fault;
}
extern "C" __attribute__((visibility("default"))) unsigned *mockControl(unsigned f){
    fault=f;
    return counts;
}
namespace zrvk {
struct Backend {};
struct Target {unsigned w,h;bool readSource;};
struct Pipeline {};
struct Sampler {};
void destroyStream(Stream*){}
VkResult createSampler(Backend*,const VkSamplerCreateInfo&,Sampler **s){*s=new Sampler;return VK_SUCCESS;}
void destroySampler(Sampler *s){delete s;}
VkResult upload(Backend*,Target*,const void*,uint32_t,VkRect2D,uint32_t){return VK_SUCCESS;}
VkResult openBackend(Backend **out,Identity *id){
    *out=new Backend;
    *id={0x5143,0x0001,0xdead,"mock (no pixel engine)"};
    return VK_SUCCESS;
}
void closeBackend(Backend *b){delete b;}
VkResult createCompute(Backend*,Blob,Pipeline**){return VK_ERROR_FEATURE_NOT_PRESENT;}
VkResult dispatchCompute(Backend*,Pipeline*,void*,uint32_t,const DispatchSize*,size_t){return VK_ERROR_FEATURE_NOT_PRESENT;}
VkResult clearDepth(Backend*,Target*,VkClearDepthStencilValue,uint32_t){return VK_ERROR_FEATURE_NOT_PRESENT;}
VkResult resolve(Backend*,Target*,Target*){return VK_ERROR_FEATURE_NOT_PRESENT;}
VkResult createTarget(Backend *,uint32_t w,uint32_t h,Target **out,bool readSource,bool,bool,uint32_t,bool,bool){
    if(fault==1)return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    *out=new Target{w,h,readSource};
    counts[0]++;
    return VK_SUCCESS;
}
void destroyTarget(Backend *,Target *t){counts[0]--;delete t;}
VkResult compileShader(Blob input,VkShaderStageFlagBits stage,const char *name,Blob *code){
    assert(input.size>20 && *static_cast<const uint32_t*>(input.data)==0x07230203);
    assert(!std::strcmp(name,"main"));
    if(fault==2 && stage==VK_SHADER_STAGE_FRAGMENT_BIT)return VK_ERROR_INVALID_SHADER_NV;
    if(fault==3 && stage==VK_SHADER_STAGE_FRAGMENT_BIT)throw std::bad_alloc();
    *code={new uint32_t(stage),sizeof(uint32_t)};
    counts[1]++;
    return VK_SUCCESS;
}
void freeShader(Blob code){counts[1]--;delete static_cast<const uint32_t*>(code.data);}
VkResult createPipeline(Backend *,Blob v,Blob p,Pipeline **out,const Graphics*){
    assert(*static_cast<const uint32_t*>(v.data)==VK_SHADER_STAGE_VERTEX_BIT);
    assert(*static_cast<const uint32_t*>(p.data)==VK_SHADER_STAGE_FRAGMENT_BIT);
    if(fault==4)return VK_ERROR_INITIALIZATION_FAILED;
    *out=new Pipeline;
    counts[2]++;
    return VK_SUCCESS;
}
void destroyPipeline(Backend *,Pipeline *p){counts[2]--;delete p;}
VkResult clear(Backend *,Target *,const float rgba[4]){
    assert(rgba[3]==1 && (rgba[0]==.75f || rgba[0]==.1f));
    counts[3]++;
    if(fault==5)return VK_ERROR_DEVICE_LOST;
    return VK_SUCCESS;
}
VkResult draw(Backend *,Target *t,Pipeline *,const VkViewport &v,const VkRect2D &s,uint32_t n,uint32_t first,Target*,Sampler*,const Batch*){
    assert(n==3 && !first && v.width==t->w && v.height==t->h);
    assert(!s.offset.x && !s.offset.y && s.extent.width==t->w && s.extent.height==t->h);
    counts[4]++;
    if(fault==6)throw std::runtime_error("injected backend failure");
    return VK_SUCCESS;
}
VkResult readback(Backend *,Target *t,void *dst,size_t n,size_t pitch){
    assert(t->readSource);
    auto bytes=pitch*(t->h-1)+t->w*4;
    assert(pitch>=t->w*4 && n==bytes);
    counts[5]++;
    if(fault==7)return VK_ERROR_DEVICE_LOST;
    auto p=static_cast<unsigned char*>(dst);
    p[0]=0x21;p[n-1]=0x52;
    return VK_SUCCESS;
}
VkResult idle(Backend *){
    counts[6]++;
    return fault==8?VK_ERROR_DEVICE_LOST:VK_SUCCESS;
}
}
