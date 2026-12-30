// Offline compiler test only, never linked into the deliverable.
#include "../bridge.h"
#include "shaders.h"
#include <cstdio>
#include <cassert>
using namespace zrvk;
template<size_t N>
void check(const char *path,const uint32_t (&words)[N], VkShaderStageFlagBits stage) {
    Blob shader{},input{words,sizeof words};
    assert(compileShader(input,stage,"nonexistent",&shader)!=VK_SUCCESS && !shader.data);
    assert(compileShader(input,stage==VK_SHADER_STAGE_VERTEX_BIT?VK_SHADER_STAGE_FRAGMENT_BIT:
                         VK_SHADER_STAGE_VERTEX_BIT,"main",&shader)!=VK_SUCCESS && !shader.data);
    assert(compileShader({words,19},stage,"main",&shader)!=VK_SUCCESS && !shader.data);
    assert(compileShader(input,stage,"main",&shader)==VK_SUCCESS && shader.data);
    assert(shader.vertexStream==(words==shaders::vertex || words==shaders::coverageVS));
    if(words==shaders::update)assert(shader.use.storageBinding==3 && !shader.use.uniforms);
    if(words==shaders::mesh)assert(shader.use.inputMask==3 && shader.use.uniforms==1 && shader.use.pushBytes==32);
    if(words==shaders::material)assert(shader.use.textures==2 && shader.use.pushBytes==32);
    else assert(shader.sampledBinding==(words==shaders::texture ? 3u : UINT32_MAX));
    FILE *f=fopen(path,"wb");assert(f);
    assert(fwrite(shader.data,1,shader.size,f)==shader.size);
    assert(!fclose(f));
    freeShader(shader);
}
int main(){
    check("vertex.dxbc",shaders::vertex,VK_SHADER_STAGE_VERTEX_BIT);
    check("fragment.dxbc",shaders::fragment,VK_SHADER_STAGE_FRAGMENT_BIT);
    check("alternate.dxbc",shaders::alternate,VK_SHADER_STAGE_FRAGMENT_BIT);
    check("texture.dxbc",shaders::texture,VK_SHADER_STAGE_FRAGMENT_BIT);
    check("mesh.dxbc",shaders::mesh,VK_SHADER_STAGE_VERTEX_BIT);
    check("material.dxbc",shaders::material,VK_SHADER_STAGE_FRAGMENT_BIT);
    check("coverageVS.dxbc",shaders::coverageVS,VK_SHADER_STAGE_VERTEX_BIT);
    check("coveragePS.dxbc",shaders::coveragePS,VK_SHADER_STAGE_FRAGMENT_BIT);
    check("update.dxbc",shaders::update,VK_SHADER_STAGE_COMPUTE_BIT);
    puts("PASS SPIR-V to SM4 graphics and SM5 compute, 9 shaders and invalid entries, stages, lengths");
}
