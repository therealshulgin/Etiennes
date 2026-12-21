#pragma once
#include <windows.h>
#include <dxgi1_6.h>
#include <d3d12.h>
#include <d3d12sdklayers.h>
#include <wrl/client.h>
#include <iostream>
#include <fstream>
#include <vector>
#include <filesystem>
#include <sstream>
#include <stdexcept>
#include <cstdint>
#include <algorithm>
namespace champ::gpu {
using Microsoft::WRL::ComPtr;
using Path=std::filesystem::path;
using State=D3D12_RESOURCE_STATES;
inline void check(HRESULT hr,const char* op){
    if(FAILED(hr)){
        std::ostringstream s;s<<op<<" failed, HRESULT 0x"<<std::hex<<UINT(hr);
        throw std::runtime_error(s.str());
    }
}
inline void require(bool b,const char* msg){if(!b)throw std::runtime_error(msg);}
inline uint64_t now(){
    LARGE_INTEGER v{};QueryPerformanceCounter(&v);return v.QuadPart;
}
inline Path exeDir(){
    wchar_t file[32768]{};
    auto n=GetModuleFileNameW(nullptr,file,32768);require(n && n<32768,"Executable path");
    return Path(file).parent_path();
}
struct Resource {
    ComPtr<ID3D12Resource> p;
    State state=D3D12_RESOURCE_STATE_COMMON;
    void transition(ID3D12GraphicsCommandList* cmd,State target){
        if(state==target)return;
        D3D12_RESOURCE_BARRIER b{};
        b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition={p.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,state,target};
        cmd->ResourceBarrier(1,&b);state=target;
    }
    void order(ID3D12GraphicsCommandList* cmd){
        D3D12_RESOURCE_BARRIER b{};
        b.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;
        b.UAV.pResource=p.Get();cmd->ResourceBarrier(1,&b);
    }
};
struct Descriptors {
    ComPtr<ID3D12DescriptorHeap> p;
    UINT stride{};
    void init(ID3D12Device* device,D3D12_DESCRIPTOR_HEAP_TYPE type,UINT count,bool visible=false){
        D3D12_DESCRIPTOR_HEAP_DESC desc{type,count,visible?D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE:D3D12_DESCRIPTOR_HEAP_FLAG_NONE,0};
        check(device->CreateDescriptorHeap(&desc,IID_PPV_ARGS(&p)),"Descriptor heap");
        stride=device->GetDescriptorHandleIncrementSize(type);
    }
    D3D12_CPU_DESCRIPTOR_HANDLE cpu(UINT n=0) const {
        auto h=p->GetCPUDescriptorHandleForHeapStart();h.ptr+=size_t(n)*stride;return h;
    }
    D3D12_GPU_DESCRIPTOR_HANDLE gpu(UINT n=0) const {
        auto h=p->GetGPUDescriptorHandleForHeapStart();h.ptr+=size_t(n)*stride;return h;
    }
};
struct Timeline {
    static constexpr unsigned buffered=3;
    ComPtr<IDXGIFactory4> factory;
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12InfoQueue> info;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12GraphicsCommandList> cmd;
    ComPtr<ID3D12CommandAllocator> pool[buffered];
    ComPtr<ID3D12Fence> fence;
    ComPtr<IDXGISwapChain3> swap;
    Resource back[buffered];
    HANDLE completion=nullptr;
    UINT64 pending[buffered]{},last=0;
    bool tearing=false,waves=false;
    void init(HWND hwnd,UINT w,UINT h,bool debug){
        if(debug){
            ComPtr<ID3D12Debug> validation;
            check(D3D12GetDebugInterface(IID_PPV_ARGS(&validation)),"Debug layer (Windows Graphics Tools)");
            validation->EnableDebugLayer();
        }
        check(CreateDXGIFactory2(0,IID_PPV_ARGS(&factory)),"DXGI factory");
        for(bool prefer:{true,false}){
            for(UINT i=0;!device;++i){
                ComPtr<IDXGIAdapter1> adapter;
                HRESULT hr=factory->EnumAdapters1(i,&adapter);if(hr==DXGI_ERROR_NOT_FOUND)break;
                check(hr,"Adapter");
                DXGI_ADAPTER_DESC1 d{};check(adapter->GetDesc1(&d),"Adapter description");
                if((d.Flags&DXGI_ADAPTER_FLAG_SOFTWARE) || (d.VendorId==0x10de)!=prefer)continue;
                if(FAILED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_12_0,IID_PPV_ARGS(&device))))continue;
                char name[512]{};
                WideCharToMultiByte(CP_UTF8,0,d.Description,-1,name,sizeof name,nullptr,nullptr);
                std::cout<<"GPU "<<name<<"\nAdapter vendor="<<d.VendorId<<" device="<<d.DeviceId
                         <<" local_memory="<<d.DedicatedVideoMemory<<"\n";
            }
        }
        require(device.Get()!=nullptr,"No hardware D3D12 feature level 12.0 adapter");
        D3D12_FEATURE_DATA_SHADER_MODEL sm{D3D_SHADER_MODEL_6_0};
        check(device->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL,&sm,sizeof sm),"Shader model");
        require(sm.HighestShaderModel>=D3D_SHADER_MODEL_6_0,"Shader Model 6.0 required");
        D3D12_FEATURE_DATA_D3D12_OPTIONS1 feat{};
        if(SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS1,&feat,sizeof feat)))waves=feat.WaveOps!=FALSE;
        std::cout<<"WaveOps="<<waves<<" min="<<feat.WaveLaneCountMin<<" max="<<feat.WaveLaneCountMax<<"\n";
        if(debug)check(device.As(&info),"Info queue");
        D3D12_COMMAND_QUEUE_DESC q{};
        check(device->CreateCommandQueue(&q,IID_PPV_ARGS(&queue)),"Queue");
        check(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)),"Fence");
        for(auto& slot:pool)check(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&slot)),"Allocator");
        check(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,pool[0].Get(),nullptr,IID_PPV_ARGS(&cmd)),"Command list");
        check(cmd->Close(),"Initial close");
        completion=CreateEventW(nullptr,FALSE,FALSE,nullptr);
        require(completion!=nullptr,"Fence event");
        if(hwnd){
            ComPtr<IDXGIFactory5> f;
            BOOL supported=FALSE;
            if(SUCCEEDED(factory.As(&f)) && SUCCEEDED(f->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING,&supported,sizeof supported)))tearing=supported!=FALSE;
            DXGI_SWAP_CHAIN_DESC1 d{};d.Width=w;d.Height=h;
            d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;d.SampleDesc.Count=1;
            d.BufferCount=buffered;d.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
            d.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;d.Scaling=DXGI_SCALING_STRETCH;
            d.Flags=tearing?DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING:0;
            ComPtr<IDXGISwapChain1> chain;
            check(factory->CreateSwapChainForHwnd(queue.Get(),hwnd,&d,nullptr,nullptr,&chain),"Swap chain");
            check(factory->MakeWindowAssociation(hwnd,DXGI_MWA_NO_ALT_ENTER),"Window association");
            check(chain.As(&swap),"Swap chain 3");
            for(UINT i=0;i<buffered;i++)check(swap->GetBuffer(i,IID_PPV_ARGS(&back[i].p)),"Backbuffer");
        }
    }
    void wait(UINT64 v){
        if(fence->GetCompletedValue()<v){
            check(fence->SetEventOnCompletion(v,completion),"Fence event");
            require(WaitForSingleObject(completion,60000)==WAIT_OBJECT_0,"GPU wait timed out");
        }
        if(fence->GetCompletedValue()==UINT64_MAX)check(device->GetDeviceRemovedReason(),"Device lost");
    }
    void reset(unsigned slot){
        check(pool[slot]->Reset(),"Allocator reset");check(cmd->Reset(pool[slot].Get(),nullptr),"List reset");
    }
    void execute(unsigned slot){
        check(cmd->Close(),"Command close");
        ID3D12CommandList* commands[]={cmd.Get()};queue->ExecuteCommandLists(1,commands);
        check(queue->Signal(fence.Get(),++last),"Queue signal");pending[slot]=last;
    }
    void checkDebug(){
        if(!info)return;
        bool errors=false;
        for(UINT64 i=0;i<info->GetNumStoredMessages();++i){
            SIZE_T size=0;info->GetMessage(i,nullptr,&size);std::vector<uint8_t> bytes(size);
            auto* msg=reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
            check(info->GetMessage(i,msg,&size),"D3D12 messages");
            if(msg->Severity<=D3D12_MESSAGE_SEVERITY_WARNING){
                std::cerr<<msg->pDescription<<"\n";errors=true;
            }
        }
        info->ClearStoredMessages();require(!errors,"D3D12 debug warnings or errors");
    }
    ~Timeline(){if(completion)CloseHandle(completion);}
};
inline D3D12_RESOURCE_DESC bufferDesc(UINT64 bytes,D3D12_RESOURCE_FLAGS flags=D3D12_RESOURCE_FLAG_NONE){
    D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
    d.Width=bytes;d.Height=1;d.DepthOrArraySize=d.MipLevels=1;d.SampleDesc.Count=1;
    d.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;d.Flags=flags;return d;
}
inline Resource allocate(ID3D12Device* device,D3D12_RESOURCE_DESC d,State state,
                         D3D12_HEAP_TYPE heap=D3D12_HEAP_TYPE_DEFAULT,const D3D12_CLEAR_VALUE* clear=nullptr){
    D3D12_HEAP_PROPERTIES props{};props.Type=heap;props.CreationNodeMask=props.VisibleNodeMask=1;
    Resource r;r.state=state;
    check(device->CreateCommittedResource(&props,D3D12_HEAP_FLAG_NONE,&d,state,clear,IID_PPV_ARGS(&r.p)),"Resource allocation");return r;
}
inline Resource texture(ID3D12Device* device,UINT w,UINT h,DXGI_FORMAT fmt,D3D12_RESOURCE_FLAGS flags,
                        State state,DXGI_FORMAT clear=DXGI_FORMAT_UNKNOWN){
    D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;d.Width=w;d.Height=h;
    d.MipLevels=d.DepthOrArraySize=1;d.SampleDesc.Count=1;d.Format=fmt;d.Flags=flags;
    D3D12_CLEAR_VALUE cv{};cv.Format=clear;
    if(flags&D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL)cv.DepthStencil.Depth=1.f;
    return allocate(device,d,state,D3D12_HEAP_TYPE_DEFAULT,clear==DXGI_FORMAT_UNKNOWN?nullptr:&cv);
}
}
