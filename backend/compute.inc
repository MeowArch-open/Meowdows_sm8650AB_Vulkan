// Raw SSBO view with no access to padding or adjacent arena allocations.
VkResult createCompute(Backend *b,Blob code,Pipeline **out){
    *out=nullptr;
    auto p=new(std::nothrow) Pipeline{};
    if(!p)return VK_ERROR_OUT_OF_HOST_MEMORY;
    p->owner=b;
    HRESULT hr=b->device->CreateComputeShader(code.data,code.size,nullptr,&p->cs.ptr);
    if(hr!=S_OK || !p->cs){delete p;return b->fail(hr,VK_ERROR_INVALID_SHADER_NV);}
    *out=p;
    return VK_SUCCESS;
}
VkResult dispatchCompute(Backend *b,Pipeline *p,void *data,uint32_t bytes,
                         const DispatchSize *groups,size_t count){
    if(!b || !p || !p->cs || p->owner!=b || !data || !groups || !count ||
       !bytes || bytes%4 || bytes>(16u<<20))return VK_ERROR_INITIALIZATION_FAILED;
    if(b->health()!=VK_SUCCESS)return b->status;
    Com<ID3D11Buffer> storage,host;
    Com<ID3D11UnorderedAccessView> uav;
    D3D11_BUFFER_DESC desc{};
    desc.ByteWidth=bytes;desc.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
    desc.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
    const D3D11_SUBRESOURCE_DATA upload{data,0,0};
    auto hr=b->device->CreateBuffer(&desc,&upload,&storage.ptr);
    if(hr!=S_OK || !storage)return b->fail(hr,VK_ERROR_OUT_OF_DEVICE_MEMORY);
    D3D11_UNORDERED_ACCESS_VIEW_DESC raw{};
    raw.Format=DXGI_FORMAT_R32_TYPELESS;raw.ViewDimension=D3D11_UAV_DIMENSION_BUFFER;
    raw.Buffer.NumElements=bytes/4;raw.Buffer.Flags=D3D11_BUFFER_UAV_FLAG_RAW;
    hr=b->device->CreateUnorderedAccessView(storage.ptr,&raw,&uav.ptr);
    if(hr!=S_OK || !uav)return b->fail(hr,VK_ERROR_FEATURE_NOT_PRESENT);
    desc.BindFlags=desc.MiscFlags=0;
    desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    hr=b->device->CreateBuffer(&desc,nullptr,&host.ptr);
    if(hr!=S_OK || !host)return b->fail(hr,VK_ERROR_OUT_OF_DEVICE_MEMORY);
    auto dc=b->dc.ptr;
    dc->CSSetShader(p->cs.ptr,nullptr,0);
    ID3D11UnorderedAccessView *none=nullptr;
    for(size_t i=0;i<count;i++){
        dc->CSSetUnorderedAccessViews(0,1,&uav.ptr,nullptr);
        dc->Dispatch(groups[i].x,groups[i].y,groups[i].z);
        dc->CSSetUnorderedAccessViews(0,1,&none,nullptr);
    }
    dc->CSSetShader(nullptr,nullptr,0);
    dc->CopyResource(host.ptr,storage.ptr);
    ++b->issued;
    auto rc=idle(b);
    if(rc!=VK_SUCCESS)return rc;
    D3D11_MAPPED_SUBRESOURCE map{};
    hr=dc->Map(host.ptr,0,D3D11_MAP_READ,0,&map);
    if(hr!=S_OK)return b->fail(hr,VK_ERROR_DEVICE_LOST);
    if(map.pData)std::memcpy(data,map.pData,bytes);
    dc->Unmap(host.ptr,0);
    return map.pData?b->health():VK_ERROR_DEVICE_LOST;
}
