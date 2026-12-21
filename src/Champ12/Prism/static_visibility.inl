// Included inside Renderer::Impl under CHAMP_STUDIO only. The camera, all
// mannequin poses, viewport and original indexed mesh are immutable for the
// lifetime of this renderer. Rebuild when any of those assumptions changes.
Resource cameraIndices,cameraVertices;
D3D12_INDEX_BUFFER_VIEW cameraIB{};
UINT cameraFirst[2]{},cameraLength[2]{};
UINT cameraCount=0,cameraPadded=0;
bool cameraReady=false;

template<class Upload>
void prepareCamera(Params p,const std::vector<uint32_t>& original,Upload& upload,
                   std::vector<Resource>& staging){
    wchar_t disable[2]{};
    if(GetEnvironmentVariableW(L"CHAMP_FULL_CAMERA",disable,2)==1 && disable[0]==L'1'){
        ps.cameraID.Reset();
        std::cout<<"Static camera disabled by CHAMP_FULL_CAMERA\n";
        return;
    }
    require(p.w==w && p.h==h && original.size()==body.ni && body.ni%3==0,
            "Inconsistent static camera geometry");
    const UINT triangles=body.ni/3;
    require(triangles && triangles<0x80000000u && body.nv<=sommetsMax && staging.empty(),
            "Invalid static camera inputs");
    static_assert(decor%64==0);
    auto* device=gpu.device.Get();
    const UINT64 start=now();
    std::vector<uint8_t> visible(triangles,0);
    {
        // The probe PSO clones the Surface raster state. Use the same D32
        // buffer and a single, zero-cleared R32_UINT primitive-ID target.
        auto ids=texture(device,w,h,DXGI_FORMAT_R32_UINT,D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                         D3D12_RESOURCE_STATE_RENDER_TARGET,DXGI_FORMAT_R32_UINT);
        Descriptors view;
        view.init(device,D3D12_DESCRIPTOR_HEAP_TYPE_RTV,1);
        device->CreateRenderTargetView(ids.p.Get(),nullptr,view.cpu());
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};
        UINT64 bytes{};
        auto desc=ids.p->GetDesc();
        device->GetCopyableFootprints(&desc,0,1,0,&layout,nullptr,nullptr,&bytes);
        require(layout.Footprint.RowPitch>=w*4u && bytes>=layout.Offset+
                UINT64(h-1)*layout.Footprint.RowPitch+UINT64(w)*4,"Invalid camera footprint");
        auto copy=allocate(device,bufferDesc(bytes),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_HEAP_TYPE_READBACK);
        gpu.wait(gpu.last);
        gpu.reset(0);
        auto* cmd=gpu.cmd.Get();
        ID3D12DescriptorHeap* heaps[]={tables.p.Get()};
        cmd->SetDescriptorHeaps(1,heaps);
        cmd->SetGraphicsRootSignature(ps.root.Get());
        const auto color=view.cpu(),cameraDepth=dsv.cpu(1);
        const float clear[4]{};
        cmd->ClearRenderTargetView(color,clear,0,nullptr);
        cmd->ClearDepthStencilView(cameraDepth,D3D12_CLEAR_FLAG_DEPTH,1.f,0,0,nullptr);
        cmd->OMSetRenderTargets(1,&color,FALSE,&cameraDepth);
        geometry(body,w,h);
        cmd->SetPipelineState(ps.cameraID.Get());
        cmd->SetGraphicsRootDescriptorTable(1,tables.gpu(CompactShade));
        p.sommets=body.nv;
        p.lotDebut=0;
        p.indirect=0; // No vertex displacement. The ID pass ignores colour.
        for(UINT mirror:{1u,0u}){
            p.miroir=mirror;
            cmd->SetGraphicsRoot32BitConstants(0,12,&p,0);
            cmd->DrawIndexedInstanced(body.ni,1,0,0,0);
        }
        cmd->OMSetRenderTargets(0,nullptr,FALSE,nullptr);
        ids.transition(cmd,D3D12_RESOURCE_STATE_COPY_SOURCE);
        D3D12_TEXTURE_COPY_LOCATION dst{},src{};
        dst.pResource=copy.p.Get();
        dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        dst.PlacedFootprint=layout;
        src.pResource=ids.p.Get();
        src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        cmd->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
        gpu.execute(0);
        gpu.wait(gpu.last);
        gpu.checkDebug();
        ps.cameraID.Reset();

        void* data{};
        D3D12_RANGE range{SIZE_T(layout.Offset),SIZE_T(bytes)};
        check(copy.p->Map(0,&range,&data),"Reading static primitive IDs");
        struct MapGuard {
            ID3D12Resource* resource;
            ~MapGuard(){D3D12_RANGE nothing{};resource->Unmap(0,&nothing);}
        } guard{copy.p.Get()};
        for(UINT y=0;y<h;++y){
            auto* row=reinterpret_cast<const uint32_t*>(static_cast<const BYTE*>(data)+layout.Offset+
                                                     size_t(y)*layout.Footprint.RowPitch);
            for(UINT x=0;x<w;++x){
                const uint32_t encoded=row[x];
                if(!encoded)continue;
                const UINT tri=(encoded&0x7fffffffu)-1u;
                require(tri<triangles,"Static camera returned an invalid primitive ID");
                visible[tri]|=uint8_t(1u<<(encoded>>31));
            }
        }
    } // Release the transient RTV heap, ID target and readback before upload.

    std::vector<uint32_t> indices,vertexIDs;
    std::vector<uint8_t> needed(body.nv,0);
    for(UINT mirror:{1u,0u}){
        cameraFirst[mirror]=UINT(indices.size());
        for(UINT tri=0;tri<triangles;++tri){
            if(!(visible[tri]&(1u<<mirror)))continue;
            for(UINT corner=0;corner<3;++corner){
                const UINT id=original[size_t(tri)*3+corner];
                require(id<body.nv,"Invalid visible vertex");
                indices.push_back(id);
                needed[id]=1;
            }
        }
        require(indices.size()<=UINT32_MAX/sizeof(uint32_t),"Compact index buffer is too large");
        cameraLength[mirror]=UINT(indices.size())-cameraFirst[mirror];
    }
    if(indices.empty()){
        std::cout<<"Static camera found no visible samples. Using full geometry.\n";
        return;
    }
    // This is a union across both index lists. Keep IDs ascending for SRV
    // locality, without changing either triangle order or SV_VertexID.
    for(UINT i=0;i<body.nv;++i)if(needed[i])vertexIDs.push_back(i);
    cameraCount=UINT(vertexIDs.size());
    cameraPadded=(cameraCount+63u)&~63u;
    vertexIDs.resize(cameraPadded,body.nv);
    require(cameraCount && cameraPadded<=sommetsMax,"Invalid compact dispatch size");
    gpu.reset(0);
    cameraIndices=upload(indices);
    cameraVertices=upload(vertexIDs);
    gpu.execute(0);
    gpu.wait(gpu.last);
    staging.clear();
    gpu.checkDebug();
    cameraIB={cameraIndices.p->GetGPUVirtualAddress(),UINT(indices.size()*sizeof(uint32_t)),DXGI_FORMAT_R32_UINT};
    cameraReady=true;
    LARGE_INTEGER qpcFrequency{};
    require(QueryPerformanceFrequency(&qpcFrequency)&&qpcFrequency.QuadPart>0,"Camera startup clock");
    std::cout<<"Static camera primary_tris="<<cameraLength[0]/3<<" mirror_tris="<<cameraLength[1]/3
             <<" lit_vertices="<<cameraCount<<" total_vertices="<<body.nv
             <<" remap_bytes="<<cameraPadded*4<<" compact_ib_bytes="<<cameraIB.SizeInBytes
             <<" dispatch_groups="<<(decor+cameraPadded)/64
             <<" preparation_ms="<<1000.*double(now()-start)/double(qpcFrequency.QuadPart)<<"\n";
}
