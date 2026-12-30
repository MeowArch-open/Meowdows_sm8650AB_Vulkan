// Host-coherent Vulkan buffers have one immutable D3D mirror per IA role.
// An unmap or GPU readback increments the version. Persistently mapped
// coherent buffers must be refreshed for every use.
struct Stream {
    Com<ID3D11Buffer> resource;
    uint64_t version;
};
void destroyStream(Stream *s){delete s;}
static VkResult streamBuffer(Backend *b,const Data &d,UINT flags,ID3D11Buffer **out){
    if(!d.ptr || !d.size || d.offset>=d.size || !d.cache || d.size>(16u<<20))
        return VK_ERROR_INITIALIZATION_FAILED;
    Stream *&old=*d.cache;
    if(!old || d.mapped || old->version!=d.version){
        auto s=new(std::nothrow) Stream{};
        if(!s)return VK_ERROR_OUT_OF_HOST_MEMORY;
        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth=d.size;
        desc.Usage=D3D11_USAGE_IMMUTABLE;
        desc.BindFlags=flags;
        D3D11_SUBRESOURCE_DATA data{d.ptr,0,0};
        HRESULT hr=b->device->CreateBuffer(&desc,&data,&s->resource.ptr);
        if(hr!=S_OK || !s->resource){
            delete s;return b->fail(hr,VK_ERROR_OUT_OF_DEVICE_MEMORY);
        }
        s->version=d.mapped?0:d.version;
        delete old;old=s;
    }
    *out=old->resource.ptr;
    return VK_SUCCESS;
}
static DXGI_FORMAT inputFormat(VkFormat f){
    switch(f){
    case VK_FORMAT_R32_SFLOAT:return DXGI_FORMAT_R32_FLOAT;
    case VK_FORMAT_R32G32_SFLOAT:return DXGI_FORMAT_R32G32_FLOAT;
    case VK_FORMAT_R32G32B32_SFLOAT:return DXGI_FORMAT_R32G32B32_FLOAT;
    case VK_FORMAT_R32G32B32A32_SFLOAT:return DXGI_FORMAT_R32G32B32A32_FLOAT;
    case VK_FORMAT_R8G8B8A8_UNORM:return DXGI_FORMAT_R8G8B8A8_UNORM;
    default:return DXGI_FORMAT_UNKNOWN;
    }
}
static HRESULT drawState(Backend *b,Pipeline *p,const Graphics &g,Blob vs){
    if(g.inputCount){
        D3D11_INPUT_ELEMENT_DESC elements[maxInputs]{};
        if(vs.vertexStream || g.inputCount>maxInputs)return E_INVALIDARG;
        for(uint32_t i=0;i<g.inputCount;++i){
            auto a=g.attrs[i];
            if(a.slot>=slots || !g.stride[a.slot])return E_INVALIDARG;
            elements[i]={"TEXCOORD",a.location,inputFormat(a.format),a.slot,a.offset,D3D11_INPUT_PER_VERTEX_DATA,0};
            p->stride[a.slot]=g.stride[a.slot];
            if(a.slot>=p->streams)p->streams=a.slot+1;
        }
        HRESULT hr=b->device->CreateInputLayout(elements,g.inputCount,vs.data,vs.size,&p->layout.ptr);
        if(hr!=S_OK || !p->layout)return E_INVALIDARG;
    }
    p->multisample=g.multisample;
    if(g.depth){
        auto &s=g.ds;
        D3D11_DEPTH_STENCIL_DESC desc{};
        desc.DepthEnable=s.depthTestEnable;
        desc.DepthWriteMask=s.depthWriteEnable?D3D11_DEPTH_WRITE_MASK_ALL:D3D11_DEPTH_WRITE_MASK_ZERO;
        desc.DepthFunc=D3D11_COMPARISON_FUNC(1+s.depthCompareOp);
        desc.StencilEnable=s.stencilTestEnable;
        desc.StencilReadMask=BYTE(s.front.compareMask);
        desc.StencilWriteMask=BYTE(s.front.writeMask);
        auto face=[](VkStencilOpState f){
            return D3D11_DEPTH_STENCILOP_DESC{D3D11_STENCIL_OP(1+f.failOp),D3D11_STENCIL_OP(1+f.depthFailOp),
                                              D3D11_STENCIL_OP(1+f.passOp),D3D11_COMPARISON_FUNC(1+f.compareOp)};
        };
        desc.FrontFace=face(s.front);desc.BackFace=face(s.back);
        p->stencilRef=s.front.reference&255;
        auto hr=b->device->CreateDepthStencilState(&desc,&p->ds.ptr);
        if(hr!=S_OK || !p->ds)return E_INVALIDARG;
    }
    if(g.cull || g.multisample){
        D3D11_RASTERIZER_DESC raster{};
        raster.FillMode=D3D11_FILL_SOLID;
        raster.MultisampleEnable=g.multisample;
        raster.CullMode=!g.cull?D3D11_CULL_NONE:g.cull==VK_CULL_MODE_BACK_BIT?D3D11_CULL_BACK:D3D11_CULL_FRONT;
        raster.FrontCounterClockwise=g.front==VK_FRONT_FACE_COUNTER_CLOCKWISE;
        raster.ScissorEnable=raster.DepthClipEnable=TRUE;
        HRESULT hr=b->device->CreateRasterizerState(&raster,&p->raster.ptr);
        if(hr!=S_OK || !p->raster)return E_INVALIDARG;
    }
    auto &blend=g.blend;
    if(blend.blendEnable || blend.colorWriteMask!=15){
        constexpr D3D11_BLEND factors[]={
            D3D11_BLEND_ZERO,D3D11_BLEND_ONE,D3D11_BLEND_SRC_COLOR,D3D11_BLEND_INV_SRC_COLOR,
            D3D11_BLEND_DEST_COLOR,D3D11_BLEND_INV_DEST_COLOR,D3D11_BLEND_SRC_ALPHA,
            D3D11_BLEND_INV_SRC_ALPHA,D3D11_BLEND_DEST_ALPHA,D3D11_BLEND_INV_DEST_ALPHA};
        D3D11_BLEND_DESC desc{};
        auto &r=desc.RenderTarget[0];
        r.RenderTargetWriteMask=BYTE(blend.colorWriteMask);
        r.BlendEnable=blend.blendEnable!=0;
        r.BlendOp=r.BlendOpAlpha=D3D11_BLEND_OP_ADD;
        r.SrcBlend=r.SrcBlendAlpha=D3D11_BLEND_ONE;
        r.DestBlend=r.DestBlendAlpha=D3D11_BLEND_ZERO;
        if(r.BlendEnable){
            r.SrcBlend=factors[blend.srcColorBlendFactor];r.DestBlend=factors[blend.dstColorBlendFactor];
            r.SrcBlendAlpha=factors[blend.srcAlphaBlendFactor];r.DestBlendAlpha=factors[blend.dstAlphaBlendFactor];
        }
        HRESULT hr=b->device->CreateBlendState(&desc,&p->blend.ptr);
        if(hr!=S_OK || !p->blend)return E_INVALIDARG;
    }
    return S_OK;
}
static VkResult updateConstants(Backend *b,Com<ID3D11Buffer> &buffer,const Data &data){
    if(!data.ptr || !data.size || data.size>65536)return VK_ERROR_INITIALIZATION_FAILED;
    const UINT size=(data.size+15)&~15u;
    // Each reflected stage owns a fixed-size slot in this pipeline.
    if(!buffer){
        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth=size;
        desc.Usage=D3D11_USAGE_DYNAMIC;
        desc.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        desc.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
        HRESULT hr=b->device->CreateBuffer(&desc,nullptr,&buffer.ptr);
        if(hr!=S_OK || !buffer)return b->fail(hr,VK_ERROR_OUT_OF_DEVICE_MEMORY);
    }
    D3D11_MAPPED_SUBRESOURCE map{};
    HRESULT hr=b->dc->Map(buffer.ptr,0,D3D11_MAP_WRITE_DISCARD,0,&map);
    if(hr!=S_OK)return b->fail(hr,VK_ERROR_DEVICE_LOST);
    if(map.pData){
        std::memcpy(map.pData,data.ptr,data.size);
        if(size>data.size)std::memset(static_cast<char*>(map.pData)+data.size,0,size-data.size);
    }
    b->dc->Unmap(buffer.ptr,0);
    return map.pData?VK_SUCCESS:VK_ERROR_DEVICE_LOST;
}
