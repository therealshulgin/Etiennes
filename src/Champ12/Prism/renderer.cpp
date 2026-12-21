#include "renderer.h"
#include "pipelines.h"
#include "scene.h"
#ifdef CHAMP_STUDIO
#include "studio/Casters.h"
#endif
#include <wincodec.h>

namespace champ {
using namespace gpu;
using namespace scene;
#include "png.inl"

struct Mesh {
    Resource vertices,indices;
    D3D12_VERTEX_BUFFER_VIEW vb{};
    D3D12_INDEX_BUFFER_VIEW ib{};
    UINT nv{},ni{};
};

// Four SRVs and one UAV per pass. Tables remain immutable for all frames in flight.
enum Table : UINT { Field=0, Display=5, Shadows=10, Shade=15, Surface=20, Film=25, CompactShade=30, DescriptorCount=35 };
constexpr State read=D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
constexpr State write=D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
constexpr State depthWrite=D3D12_RESOURCE_STATE_DEPTH_WRITE;
constexpr UINT extraElements=32768,stamps=sampleStamps;
struct Renderer::Impl {
    Timeline gpu;
    Pipelines ps;
    Descriptors tables,rtv,dsv;
    Mesh body,proxy;
    Resource rank,field,radiance,shadow,depth,models,image,timer;
#ifdef CHAMP_STUDIO
    Resource floorVisibility, casterIndices;
    CasterRanges casts;
    D3D12_INDEX_BUFFER_VIEW casterIB{};
    int cullMode=3;
    bool coverageReady=false;
#include "static_visibility.inl"
#endif
    ComPtr<ID3D12QueryHeap> queries;
    UINT w,h,n;
    UINT64 hz{},clock{};
    unsigned slotId=0;
    Impl(const Params& p,HWND win,bool debug):w(p.w),h(p.h){
        gpu.init(win,w,h,debug);
        auto d=gpu.device.Get();
        ps.init(d,gpu.waves);
        tables.init(d,D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,DescriptorCount,true);
        rtv.init(d,D3D12_DESCRIPTOR_HEAP_TYPE_RTV,2);dsv.init(d,D3D12_DESCRIPTOR_HEAP_TYPE_DSV,2);
        gpu.reset(0);
        const auto dir=exeDir();
        auto placements=lirePlacement(dir);
        std::vector<uint32_t> bodyIndices;
        std::vector<Resource> staging;
        auto transfer=[&](const auto& data){
            const auto bytes=data.size()*sizeof(data[0]);
            auto up=allocate(d,bufferDesc(bytes),D3D12_RESOURCE_STATE_GENERIC_READ,D3D12_HEAP_TYPE_UPLOAD);
            void* ptr{};D3D12_RANGE empty{0,0};
            check(up.p->Map(0,&empty,&ptr),"Map staging");memcpy(ptr,data.data(),bytes);up.p->Unmap(0,nullptr);
            auto dst=allocate(d,bufferDesc(bytes),D3D12_RESOURCE_STATE_COPY_DEST);
            gpu.cmd->CopyBufferRegion(dst.p.Get(),0,up.p.Get(),0,bytes);staging.push_back(std::move(up));
            // Buffer states decay after the upload command list on this queue.
            dst.state=D3D12_RESOURCE_STATE_COMMON;
            return dst;
        };
        auto mesh=[&](Mesh& target,const char* name){
            const auto src=assembler(dir,name,placements);
#ifdef CHAMP_STUDIO
            if(&target==&body){
                bodyIndices=src.indices;
                auto data=casts.build(src,w,h);
                auto walls=assembler(dir,"ombre",placements);
                auto wallStart=data.size();
                casts.addWalls(data,walls);
                casterIndices=transfer(data);
                casterIB={casterIndices.p->GetGPUVirtualAddress(),UINT(data.size()*2),DXGI_FORMAT_R16_UINT};
                std::cout<<"Floor triangles "<<casts.planar/3<<" atlas "<<(wallStart-casts.planar)/3<<" walls "<<(data.size()-wallStart)/3<<"\n";
                wchar_t choice[8]{};
                if(GetEnvironmentVariableW(L"STUDY_CASTERS",choice,8))cullMode=choice[0]-L'0';
            }
#endif
            target.nv=UINT(src.sommets.size());target.ni=UINT(src.indices.size());
            target.vertices=transfer(src.sommets);target.indices=transfer(src.indices);
            target.vb={target.vertices.p->GetGPUVirtualAddress(),target.nv*24,24};
            target.ib={target.indices.p->GetGPUVirtualAddress(),target.ni*4,DXGI_FORMAT_R32_UINT};
        };
        mesh(body,"pose");mesh(proxy,"ombre");
        require(body.nv<=sommetsMax,"Too many vertices");
        rank=transfer(grille());
        gpu.execute(0);gpu.wait(gpu.last);staging.clear();
        n=decor+body.nv;
        auto rw=[&](UINT size){return allocate(d,bufferDesc(size,D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS),D3D12_RESOURCE_STATE_COMMON);};
        field=rw((cellules+centres)*32);
        UINT capacity=n+extraElements;
#ifdef CHAMP_STUDIO
        capacity=((capacity+511)&~511u)+decor;
        floorVisibility=texture(d,w,2*h,DXGI_FORMAT_R8_UINT,D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,D3D12_RESOURCE_STATE_RENDER_TARGET,DXGI_FORMAT_R8_UINT);
        d->CreateRenderTargetView(floorVisibility.p.Get(),nullptr,rtv.cpu(1));
#endif
        radiance=rw(capacity*16);
        shadow=texture(d,largeurOmbres,largeurOmbres,DXGI_FORMAT_R16_TYPELESS,D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL,depthWrite,DXGI_FORMAT_D16_UNORM);
        depth=texture(d,w,h,DXGI_FORMAT_D32_FLOAT,D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL,depthWrite,DXGI_FORMAT_D32_FLOAT);
        models=texture(d,w,h,DXGI_FORMAT_R16G16B16A16_FLOAT,D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,D3D12_RESOURCE_STATE_RENDER_TARGET,DXGI_FORMAT_R16G16B16A16_FLOAT);
        image=texture(d,w,h,DXGI_FORMAT_R8G8B8A8_UNORM,D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,write);
        D3D12_DEPTH_STENCIL_VIEW_DESC ds{};
        ds.Format=DXGI_FORMAT_D16_UNORM;ds.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
        d->CreateDepthStencilView(shadow.p.Get(),&ds,dsv.cpu());
        d->CreateDepthStencilView(depth.p.Get(),nullptr,dsv.cpu(1));
        d->CreateRenderTargetView(models.p.Get(),nullptr,rtv.cpu());
        auto srv=[&](UINT i,Resource* r,UINT count,UINT stride){
            D3D12_SHADER_RESOURCE_VIEW_DESC v{};
            v.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            v.ViewDimension=D3D12_SRV_DIMENSION_BUFFER;
            v.Buffer.NumElements=count;v.Buffer.StructureByteStride=stride;
            d->CreateShaderResourceView(r?r->p.Get():nullptr,&v,tables.cpu(i));
        };
        auto uav=[&](UINT i,Resource* r,UINT count,UINT stride){
            D3D12_UNORDERED_ACCESS_VIEW_DESC v{};
            v.ViewDimension=D3D12_UAV_DIMENSION_BUFFER;v.Buffer.NumElements=count;v.Buffer.StructureByteStride=stride;
            d->CreateUnorderedAccessView(r?r->p.Get():nullptr,nullptr,&v,tables.cpu(i));
        };
        for(UINT i=0;i<DescriptorCount;i+=5){
            for(UINT j=0;j<4;++j)srv(i+j,nullptr,1,16);
            uav(i+4,nullptr,1,16);
        }
        srv(Field+3,&rank,cellules,8);uav(Field+4,&field,cellules+centres,32);
        for(UINT i:{Display,Shadows,Shade}){
            srv(i+2,&field,cellules+centres,32);srv(i+3,&rank,cellules,8);
        }
        for(UINT i:{Display,Shade})uav(i+4,&radiance,capacity,16);
        D3D12_SHADER_RESOURCE_VIEW_DESC ss{};
        ss.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        ss.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;ss.Format=DXGI_FORMAT_R16_UNORM;
        ss.Texture2D.MipLevels=1;d->CreateShaderResourceView(shadow.p.Get(),&ss,tables.cpu(Shade));
        srv(Shade+1,&body.vertices,body.nv,24);
        for(UINT i:{Surface,Film})srv(i,&radiance,capacity,16);
#ifdef CHAMP_STUDIO
        srv(Film+2,&field,cellules+centres,32);
        d->CreateShaderResourceView(floorVisibility.p.Get(),nullptr,tables.cpu(Film+3));
        // During the startup draw the ordinary Silhouette VS reads a typed
        // null lighting buffer. Reuse this table only after the startup fence.
        srv(CompactShade,nullptr,capacity,16);
        prepareCamera(p,bodyIndices,transfer,staging);
        if(cameraReady){
            d->CreateShaderResourceView(shadow.p.Get(),&ss,tables.cpu(CompactShade));
            srv(CompactShade+1,&body.vertices,body.nv,24);
            srv(CompactShade+2,&field,cellules+centres,32);
            srv(CompactShade+3,&cameraVertices,cameraPadded,4);
            uav(CompactShade+4,&radiance,capacity,16);
        }
#endif
        d->CreateShaderResourceView(models.p.Get(),nullptr,tables.cpu(Film+1));
        d->CreateUnorderedAccessView(image.p.Get(),nullptr,nullptr,tables.cpu(Film+4));
        D3D12_QUERY_HEAP_DESC q{D3D12_QUERY_HEAP_TYPE_TIMESTAMP,stamps*Timeline::buffered,0};
        check(d->CreateQueryHeap(&q,IID_PPV_ARGS(&queries)),"Query heap");
        timer=allocate(d,bufferDesc(q.Count*8),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_HEAP_TYPE_READBACK);
        check(gpu.queue->GetTimestampFrequency(&hz),"Queue frequency");
        LARGE_INTEGER freq{};QueryPerformanceFrequency(&freq);clock=freq.QuadPart;
        require(hz && clock,"Bad clocks");
        UINT64 bytes=0;
        for(auto* r:{&body.vertices,&body.indices,&proxy.vertices,&proxy.indices,&rank,&field,&radiance,&shadow,&depth,&models,&image}){
            auto desc=r->p->GetDesc();bytes+=d->GetResourceAllocationInfo(0,1,&desc).SizeInBytes;
        }
        auto payload=UINT64(body.vb.SizeInBytes)+body.ib.SizeInBytes+proxy.vb.SizeInBytes+proxy.ib.SizeInBytes
                    +UINT64(w)*h*16+8388608+168192+UINT64(n+extraElements)*16;
#ifdef CHAMP_STUDIO
        auto castDesc=casterIndices.p->GetDesc();
        bytes+=d->GetResourceAllocationInfo(0,1,&castDesc).SizeInBytes;
        payload+=casterIB.SizeInBytes;
        auto visibilityDesc=floorVisibility.p->GetDesc();
        bytes+=d->GetResourceAllocationInfo(0,1,&visibilityDesc).SizeInBytes;
        payload+=UINT64(w)*2*h+(capacity-n-extraElements)*16;
        if(cameraReady)for(auto* r:{&cameraIndices,&cameraVertices}){
            auto desc=r->p->GetDesc();
            payload+=desc.Width;
            bytes+=d->GetResourceAllocationInfo(0,1,&desc).SizeInBytes;
        }
#endif
        std::cout<<"Scene "<<w<<"x"<<h<<" vertices="<<body.nv<<" triangles="<<body.ni/3<<" shadow_triangles="<<proxy.ni/3
                 <<" field_bytes=168192 index_bytes="<<extraElements*16<<" payload_bytes="<<payload<<" default_heap_bytes="<<bytes<<"\n";
        gpu.checkDebug();
    }
    ~Impl(){try{gpu.wait(gpu.last);}catch(...){}}
    void geometry(const Mesh& mesh,UINT width,UINT height){
        auto cmd=gpu.cmd.Get();
        D3D12_VIEWPORT viewport{0,0,float(width),float(height),0,1};
        D3D12_RECT rect{0,0,LONG(width),LONG(height)};
        cmd->RSSetViewports(1,&viewport);cmd->RSSetScissorRects(1,&rect);
        cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        cmd->IASetVertexBuffers(0,1,&mesh.vb);cmd->IASetIndexBuffer(&mesh.ib);
    }
    void render(Params p,unsigned features,int slot){
        auto cmd=gpu.cmd.Get();
        auto stamp=[&](UINT k){
            if(slot>=0)cmd->EndQuery(queries.Get(),D3D12_QUERY_TYPE_TIMESTAMP,stamps*slot+k);
        };
        auto profile=[&](UINT k){
#ifdef CHAMP_PROFILE
            stamp(5+k);
#else
            (void)k;
#endif
        };
        stamp(0);
        p.sommets=body.nv;p.lotDebut=0;p.miroir=0;
        ID3D12DescriptorHeap* heaps[]={tables.p.Get()};
        cmd->SetDescriptorHeaps(1,heaps);
        cmd->SetGraphicsRootSignature(ps.root.Get());cmd->SetComputeRootSignature(ps.root.Get());
        auto bind=[&](ID3D12PipelineState* state,UINT table){
            cmd->SetPipelineState(state);cmd->SetComputeRoot32BitConstants(0,12,&p,0);
            cmd->SetComputeRootDescriptorTable(1,tables.gpu(table));
        };
        // One GPU queue, one copy of the scene. The full vertex buffer doubles as an SRV.
        field.transition(cmd,write);
        auto* integrate=features&Integrate?ps.fastField.Get():ps.field.Get();
        auto* direct=features&Direct?ps.fastLighting.Get():ps.lighting.Get();
        UINT shadeTable=Shade,receivers=n;
        auto* film=features&Resolve?ps.fastResolve.Get():(features&8)?ps.leanResolve.Get():ps.resolve.Get();
#ifdef CHAMP_STUDIO
        const bool detail=(features&Detail)&&!p.groupe&&!p.reference&&!p.ombresOff;
        if(detail){direct=ps.hdDirect.Get();film=ps.hdFilm.Get();}
        const bool compact=detail&&cameraReady;
        if(compact){
            direct=ps.compactDirect.Get();
            shadeTable=CompactShade;
            receivers=decor+cameraCount;
        }
        if(features&Cinema){integrate=ps.cinema.Get();p.uniforme|=4;}
#endif
        bind(integrate,Field);
        cmd->Dispatch(16,8,1);
        field.transition(cmd,read);
        radiance.transition(cmd,write);
        bind(features&Resolve?ps.fastEmitters.Get():ps.emitters.Get(),Display);
        cmd->Dispatch(16,8,1);
        // Emitters and Direct write disjoint addresses in the same buffer.
        stamp(1);
        const auto budget=p.groupe==2?1u:p.groupe==1?8u:p.reference?p.m:centres;
        const auto z=dsv.cpu();
#ifdef CHAMP_STUDIO
        if(detail){
            // The camera is fixed. Reuse its coverage band until the scene is reloaded.
            floorVisibility.transition(cmd,D3D12_RESOURCE_STATE_RENDER_TARGET);
            const auto view=rtv.cpu(1);const float clear[4]{};
            D3D12_RECT rect{0,0,LONG(w),LONG(h)};
            cmd->ClearRenderTargetView(view,clear,coverageReady?1:0,coverageReady?&rect:nullptr);
            cmd->OMSetRenderTargets(1,&view,FALSE,nullptr);
            cmd->SetGraphicsRootDescriptorTable(1,tables.gpu(Shadows));
            cmd->SetPipelineState(ps.projection.Get());
            for(UINT surface=0;surface<(coverageReady?4u:5u);++surface){
                const auto& caster=surface==0||surface==4?body:proxy;
                geometry(caster,w,h);
                if(surface==4){
                    D3D12_VIEWPORT viewport{0,float(h),float(w),float(h),0,1};
                    D3D12_RECT band{0,LONG(h),LONG(w),LONG(2*h)};
                    cmd->RSSetViewports(1,&viewport);cmd->RSSetScissorRects(1,&band);
                }
                if(surface==0 && (cullMode&1)){
                    cmd->IASetIndexBuffer(&casterIB);
                    for(UINT i=0;i<std::min(p.m,8u);++i){
                        p.lotDebut=i;
                        cmd->SetGraphicsRoot32BitConstants(0,12,&p,0);
                        for(const auto& r:casts.floor[i])
                            cmd->DrawIndexedInstanced(r.count,1,r.start,r.base,0);
                    }
                    p.lotDebut=0;
                    profile(0);continue;
                }
                if(surface>=1 && surface<=3 && (cullMode&1)){
                    cmd->IASetIndexBuffer(&casterIB);
                    p.miroir=surface;
                    for(UINT i=0;i<std::min(p.m,8u);++i){
                        p.lotDebut=i;
                        cmd->SetGraphicsRoot32BitConstants(0,12,&p,0);
                        for(const auto& r:casts.walls[surface-1][i])
                            cmd->DrawIndexedInstanced(r.count,1,r.start,r.base,0);
                    }
                    p.lotDebut=0;continue;
                }
                p.miroir=surface;cmd->SetGraphicsRoot32BitConstants(0,12,&p,0);
                cmd->DrawIndexedInstanced(caster.ni,surface==4?8u:std::min(p.m,8u),0,0,0);
                if(surface==0)profile(0);
            }
            p.miroir=0;coverageReady=true;
            cmd->OMSetRenderTargets(0,nullptr,FALSE,nullptr);
            floorVisibility.transition(cmd,read);
            profile(1);
        }
#endif
        geometry(proxy,largeurOmbres,largeurOmbres);
        cmd->SetGraphicsRootDescriptorTable(1,tables.gpu(Shadows));
        UINT batch=lot;
        for(p.lotDebut=0;p.lotDebut<budget;p.lotDebut+=batch){
            UINT indexCount=proxy.ni;
            auto* shadowState=ps.shadow.Get();
#ifdef CHAMP_STUDIO
            if(detail){
                // Spend the same 8 MiB atlas twice on four 1024-square accent views.
                // Two subsequent batches cover the original 128 clustered views.
                batch=p.lotDebut<8?4:lot;
                auto& caster=p.lotDebut<8?body:proxy;
                geometry(caster,largeurOmbres,largeurOmbres);
                indexCount=caster.ni;
                shadowState=ps.hdShadow.Get();
            }
#endif
            shadow.transition(cmd,depthWrite);
            if(!p.ombresOff || !p.lotDebut)cmd->ClearDepthStencilView(z,D3D12_CLEAR_FLAG_DEPTH,1.f,0,0,nullptr);
            if(!p.ombresOff){
                cmd->SetPipelineState(shadowState);
                cmd->SetGraphicsRoot32BitConstants(0,12,&p,0);
                cmd->OMSetRenderTargets(0,nullptr,FALSE,&z);
#ifdef CHAMP_STUDIO
                if(detail && p.lotDebut<8 && (cullMode&2)){
                    cmd->IASetIndexBuffer(&casterIB);
                    for(UINT i=0;i<4;i++){
                        p.miroir=i;
                        cmd->SetGraphicsRoot32BitConstants(0,12,&p,0);
                        for(const auto& r:casts.atlas[p.lotDebut+i])
                            cmd->DrawIndexedInstanced(r.count,1,r.start,r.base,0);
                    }
                    p.miroir=0;
                }else
#endif
                cmd->DrawIndexedInstanced(indexCount,std::min(batch,budget-p.lotDebut),0,0,0);
                cmd->OMSetRenderTargets(0,nullptr,FALSE,nullptr);
            }
            shadow.transition(cmd,read);
            const unsigned probe=std::min(p.lotDebut<8?p.lotDebut/4:2+(p.lotDebut-8)/64,3u);
            profile(2+2*probe);
            if(p.lotDebut)radiance.order(cmd);
            bind(direct,shadeTable);
            cmd->Dispatch((receivers+63)/64,1,1);
            profile(3+2*probe);
        }
        radiance.transition(cmd,read);
        stamp(2);
        models.transition(cmd,D3D12_RESOURCE_STATE_RENDER_TARGET);
        const auto color=rtv.cpu(),sceneDepth=dsv.cpu(1);
        const float black[4]{};
        cmd->ClearRenderTargetView(color,black,0,nullptr);
        cmd->ClearDepthStencilView(sceneDepth,D3D12_CLEAR_FLAG_DEPTH,1.f,0,0,nullptr);
        cmd->OMSetRenderTargets(1,&color,FALSE,&sceneDepth);
        geometry(body,w,h);
#ifdef CHAMP_STUDIO
        if(compact)cmd->IASetIndexBuffer(&cameraIB);
#endif
        cmd->SetPipelineState(ps.surface.Get());
        cmd->SetGraphicsRootDescriptorTable(1,tables.gpu(Surface));
        p.lotDebut=0;
        for(UINT mirror:{1u,0u}){
            p.miroir=mirror;cmd->SetGraphicsRoot32BitConstants(0,12,&p,0);
#ifdef CHAMP_STUDIO
            if(compact){
                if(cameraLength[mirror])cmd->DrawIndexedInstanced(cameraLength[mirror],1,cameraFirst[mirror],0,0);
                continue;
            }
#endif
            cmd->DrawIndexedInstanced(body.ni,1,0,0,0);
        }
        cmd->OMSetRenderTargets(0,nullptr,FALSE,nullptr);
        models.transition(cmd,read);
        stamp(3);
        if(image.state==write)image.order(cmd);
        else image.transition(cmd,write);
        bind(film,Film);
        cmd->Dispatch((w+7)/8,(h+7)/8,1);
        stamp(4);
        if(slot>=0)cmd->ResolveQueryData(queries.Get(),D3D12_QUERY_TYPE_TIMESTAMP,stamps*slot,stamps,timer.p.Get(),stamps*8*slot);
        field.state=radiance.state=D3D12_RESOURCE_STATE_COMMON;
    }
    void retire(UINT slot,Record& row){
        gpu.wait(gpu.pending[slot]);row.completed=now();
        const SIZE_T offset=slot*stamps*8;
        D3D12_RANGE bytes{offset,offset+sizeof(row.ticks)},nothing{0,0};
        void* data{};check(timer.p->Map(0,&bytes,&data),"Read timestamps");
        memcpy(row.ticks,static_cast<BYTE*>(data)+offset,sizeof(row.ticks));
        timer.p->Unmap(0,&nothing);
        require(std::is_sorted(std::begin(row.ticks),std::begin(row.ticks)+5)&&row.ticks[4]>row.ticks[0],"Bad GPU timestamps");
    }
};
Renderer::Renderer(const Params& p,HWND hwnd,bool debug):core(std::make_unique<Impl>(p,hwnd,debug)){}
Renderer::~Renderer()=default;
void Renderer::drain(){core->gpu.wait(core->gpu.last);}
void Renderer::validate(){drain();core->gpu.checkDebug();}
void Renderer::display(const Params& p,unsigned f,bool vsync){
    auto& a=*core;auto& g=a.gpu;
    a.ps.validate(f);
    UINT slot=a.slotId++%Timeline::buffered;
    g.wait(g.pending[slot]);g.reset(slot);
    a.render(p,f,-1);
    auto& b=g.back[g.swap->GetCurrentBackBufferIndex()];
    a.image.transition(g.cmd.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE);
    b.transition(g.cmd.Get(),D3D12_RESOURCE_STATE_COPY_DEST);
    g.cmd->CopyResource(b.p.Get(),a.image.p.Get());
    b.transition(g.cmd.Get(),D3D12_RESOURCE_STATE_PRESENT);
    g.execute(slot);
    check(g.swap->Present(vsync?1:0,(!vsync && g.tearing)?DXGI_PRESENT_ALLOW_TEARING:0),"Present");
}
Trial Renderer::measure(Params p,unsigned f,unsigned frames,unsigned depth,double step){
    auto& a=*core;auto& g=a.gpu;
    a.ps.validate(f);drain();
    require(depth>=1 && depth<=Timeline::buffered,"Invalid queue depth");
    Trial batch{};batch.frequency=a.hz;batch.qpc=a.clock;batch.rows.resize(frames);
    double start=p.temps;
    batch.start=now();
    for(unsigned i=0;i<frames;++i){
        UINT slot=i%depth;
        if(i>=depth)a.retire(slot,batch.rows[i-depth]);
        auto& row=batch.rows[i];row.submitBegin=now();
        p.temps=float(std::fmod(start+double(i)*step,(f&Cinema)?60.:32.));
        g.reset(slot);a.render(p,f,slot);g.execute(slot);row.submitEnd=now();
    }
    for(unsigned i=frames-std::min(depth,frames);i<frames;++i)a.retire(i%depth,batch.rows[i]);
    batch.end=now();
    return batch;
}
std::vector<uint8_t> Renderer::readRGBA(){
    auto& a=*core;auto& g=a.gpu;drain();
    auto desc=a.image.p->GetDesc();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};UINT64 size{};
    g.device->GetCopyableFootprints(&desc,0,1,0,&layout,nullptr,nullptr,&size);
    auto readback=allocate(g.device.Get(),bufferDesc(size),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_HEAP_TYPE_READBACK);
    g.reset(0);
    a.image.transition(g.cmd.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE);
    D3D12_TEXTURE_COPY_LOCATION dst{},src{};
    dst.pResource=readback.p.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;dst.PlacedFootprint=layout;
    src.pResource=a.image.p.Get();src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    g.cmd->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
    g.execute(0);drain();
    std::vector<BYTE> pixels(size_t(a.w)*a.h*4);
    void* data{};check(readback.p->Map(0,nullptr,&data),"Read pixels");D3D12_RANGE none{};
    for(UINT y=0;y<a.h;++y)memcpy(pixels.data()+size_t(y)*a.w*4,static_cast<BYTE*>(data)+layout.Offset+size_t(y)*layout.Footprint.RowPitch,a.w*4);
    readback.p->Unmap(0,&none);
    return pixels;
}
void Renderer::save(const Path& dest){
    png(dest.c_str(),Params{core->w,core->h,1,0.f},readRGBA());
}
}
