// Défilé • test hors écran DXR 1.1 • compilation avec compile.ps1.
#include <windows.h>
#include <dxgi1_6.h>
#include <d3d12.h>
#include <wrl/client.h>
#include <wincodec.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
#undef small
#ifdef WITH_RR
#include "rr.h"
#endif
using namespace Microsoft::WRL;
using namespace std;
using Path=filesystem::path;
using Res=ComPtr<ID3D12Resource>;
using State=D3D12_RESOURCE_STATES;
constexpr State ua=D3D12_RESOURCE_STATE_UNORDERED_ACCESS, sr=D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
constexpr State copySrc=D3D12_RESOURCE_STATE_COPY_SOURCE, copyDst=D3D12_RESOURCE_STATE_COPY_DEST;
constexpr State asState=D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE;
static void check(HRESULT hr,const char* s) {
    if(FAILED(hr)){cerr<<"HRESULT 0x"<<hex<<UINT(hr)<<dec<<" ";throw runtime_error(s);}
}
static Path folder(){
    wchar_t file[32768];
    if(!GetModuleFileNameW(nullptr,file,32768)) throw runtime_error("GetModuleFileNameW");
    return Path(file).parent_path();
}
struct Options {
    UINT w=3840,h=2160,frames=1,warmup=1,count=4096,bounces=1,seed=1729;
    bool accumulate=false;
    wstring rr;
    Path file,sequence;
};
static Options options(int argc,wchar_t** argv){
    Options o;
    for(int i=1;i<argc;++i) {
        wstring arg=argv[i];
        auto next=[&]()->wstring{
            if(++i==argc) throw runtime_error("Missing option value");
            return argv[i];
        };
        auto number=[&](UINT low,UINT high){
            auto v=next(); size_t n; auto k=stoull(v,&n);
            if(n!=v.size() || k<low || k>high) throw runtime_error("Invalid range");
            return UINT(k);
        };
        if(arg==L"--width") o.w=number(16,8192);
        else if(arg==L"--height") o.h=number(16,8192);
        else if(arg==L"--lights") o.count=number(1,4096);
        else if(arg==L"--bounces") o.bounces=number(0,2);
        else if(arg==L"--frames") o.frames=number(1,100000);
        else if(arg==L"--warmup") o.warmup=number(0,10000);
        else if(arg==L"--sequence") o.sequence=next();
        else if(arg==L"--out") o.file=next();
        else if(arg==L"--seed") o.seed=number(0,UINT_MAX);
        else if(arg==L"--accumulate") o.accumulate=true;
        else if(arg==L"--rr") o.rr=next();
        else if(arg==L"--help"){
            cout<<"PT.exe [--width 3840 --height 2160 --lights 4096 --bounces 1 --frames 1 --warmup 1 --seed 1729] [--accumulate] [--out image.png] [--sequence prefix]\n"
#ifdef WITH_RR
                <<"PT-RR.exe --rr native|quality|performance (no accumulation)\n"
#endif
                <<"If --out is omitted only CSV timings are produced.\n";
            exit(0);
        } else throw runtime_error("Unknown flag. Use --help.");
    }
    if(!o.sequence.empty() && o.frames<8) throw runtime_error("--sequence requires at least 8 frames");
    if(!o.rr.empty()) {
#ifndef WITH_RR
        throw runtime_error("This executable was built without NGX");
#else
        if(o.accumulate || (o.rr!=L"quality" && o.rr!=L"native" && o.rr!=L"performance"))
            throw runtime_error("Invalid RR mode, incompatible with --accumulate");
#endif
    }
    return o;
}
struct V {float x,y,z;};
struct Vertex {V p,n;};
struct Lamp {V pos; float pdf; V power; float threshold; UINT aliasIndex;};
struct Params {
    UINT w,h,frame,count,ow,oh,bounces,accum;
    float jx,jy;
    UINT guides,seed;
};
static_assert(sizeof(Vertex)==24 && sizeof(Lamp)==36 && sizeof(Params)==48);
struct Data {
    vector<Vertex> v;
    vector<UINT> idx;
    vector<Lamp> sources;
    vector<array<float,4>> table;
    Data(UINT n):sources(n),table(128*64) {
        auto dir=folder().parent_path()/L"scene";
        ifstream obj(dir/"defile.obj");
        ifstream lights(dir/"lights.csv");
        if(!obj || !lights) throw runtime_error("Missing defile.obj or lights.csv in ../scene");
        string row;
        size_t vn=0;
        while(getline(obj,row)){
            if(row.empty() || row[0]=='#') continue;
            const char *cur=row.data()+2,*end=row.data()+row.size();
            auto parse=[&](auto& x){
                while(cur<end && *cur==' ') ++cur;
                auto result=from_chars(cur,end,x);
                if(result.ec!=errc()) throw runtime_error("Invalid OBJ");
                cur=result.ptr;
            };
            if(row[0]=='v'){
                V a{};
                parse(a.x);parse(a.y);parse(a.z);
                if(row[1]=='n') v.at(vn++).n=a;
                else v.push_back({a,{}});
            } else if(row[0]=='f'){
                for(int j=0;j<3;++j) {
                    UINT a,b;
                    parse(a);
                    if(cur+2>end || *cur!='/' || cur[1]!='/') throw runtime_error("Expected v//vn");
                    cur+=2; parse(b);
                    if(a!=b || !a || a>v.size()) throw runtime_error("Inconsistent vertex index");
                    idx.push_back(a-1);
                }
            }
        }
        if(!vn || vn!=v.size() || idx.empty()) throw runtime_error("Empty geometry");
        vector<int> layout(4096,-1);
        vector<double> weights(n);
        vector<UINT> small,big;
        double total=0;
        getline(lights,row);
        for(UINT i=0;i<4096;++i) {
            UINT rank=0;
            Lamp a{};
            if(!getline(lights,row) || sscanf_s(row.c_str(),"%u,%f,%f,%f,%f,%f,%f",
                    &rank,&a.pos.x,&a.pos.y,&a.pos.z,&a.power.x,&a.power.y,&a.power.z)!=7 || rank!=i)
                throw runtime_error("Invalid lights.csv");
            int col=int(lround(a.pos.x/.203125))+31;
            int z=int(lround((a.pos.z+3.60)*64./10.85))-1;
            if(col<0 || col>=64 || z<0 || z>=64) throw runtime_error("Invalid light location");
            layout.at(z*64+col)=int(i);
            if(i>=n) continue;
            sources[i]=a;
            weights[i]=.2126*a.power.x+.7152*a.power.y+.0722*a.power.z;
            total+=weights[i];
        }
        for(UINT j=0;j<64;++j) for(UINT x=0;x<128;++x){
            int k=int(j*64)+min(x/2,62u);
            int i=layout.at(k),b=layout.at(k+1);
            if(i<0 || b<0) throw runtime_error("Incomplete fixture grid");
            bool right=(i<int(n))==(b<int(n)) ? x%2!=0 : b<int(n);
            if(right) i=b;
            if(i>=int(n)) continue;
            auto& light=sources[i]; auto p=light.power;
            float m=i<8?1.f:3.1f;
            m/=1+.11f*m*max({p.x,p.y,p.z});
            table[j*128+x]={right?light.pos.y:-light.pos.y,p.x*m,p.y*m,p.z*m};
        }
        // Table d'alias de Walker. Les poids exacts restent accessibles au shader.
        if(total<=0.) throw runtime_error("Empty light budget");
        for(UINT i=0;i<n;++i){
            auto& a=sources[i];a.threshold=1;a.aliasIndex=i;
            a.pdf=float(weights[i]/total);
            weights[i]*=n/total;
            (weights[i]<1?small:big).push_back(i);
        }
        while(!small.empty() && !big.empty()) {
            UINT i=small.back(),j=big.back();small.pop_back();big.pop_back();
            sources[i].threshold=float(weights[i]);sources[i].aliasIndex=j;
            weights[j]+=weights[i]-1.;
            (weights[j]<1?small:big).push_back(j);
        }
        cout<<"vertices="<<v.size()<<" triangles="<<idx.size()/3<<" lights="<<n<<" intensity_Y="<<total<<"\n";
    }
};
static void png(Path file,UINT w,UINT h,const Res& r,UINT pitch) {
    vector<BYTE> pixels(size_t(w)*h*4);
    BYTE* row;
    check(r->Map(0,nullptr,reinterpret_cast<void**>(&row)),"Map PNG");
    for(UINT y=0;y<h;y++) memcpy(pixels.data()+size_t(y)*4*w,row+size_t(y)*pitch,4*w);
    r->Unmap(0,nullptr);
    for(size_t i=0;i<pixels.size();i+=4) swap(pixels[i],pixels[i+2]);
    ComPtr<IWICImagingFactory> f;
    check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&f)),"WIC");
    ComPtr<IWICStream> s;
    check(f->CreateStream(&s),"CreateStream");
    check(s->InitializeFromFilename(file.c_str(),GENERIC_WRITE),"Output path");
    ComPtr<IWICBitmapEncoder> enc;
    check(f->CreateEncoder(GUID_ContainerFormatPng,nullptr,&enc),"PNG");
    check(enc->Initialize(s.Get(),WICBitmapEncoderNoCache),"Init");
    ComPtr<IWICBitmapFrameEncode> b;
    check(enc->CreateNewFrame(&b,nullptr),"PNG frame");
    check(b->Initialize(nullptr),"Init frame");
    check(b->SetSize(w,h),"SetSize");
    auto fmt=GUID_WICPixelFormat32bppBGRA;
    check(b->SetPixelFormat(&fmt),"SetPixelFormat");
    if(fmt!=GUID_WICPixelFormat32bppBGRA) throw runtime_error("Unsupported pixel format");
    check(b->WritePixels(h,4*w,UINT(pixels.size()),pixels.data()),"WritePixels");
    check(b->Commit(),"Frame");
    check(enc->Commit(),"PNG");
}
static float halton(UINT i,UINT base){
    double p=1,v=0;
    for(;i;i/=base) {p/=base;v+=(i%base)*p;}
    return float(v-.5);
}
using Ticks=array<UINT64,4>;
struct PT {
    ComPtr<ID3D12Device5> device;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList4> cmd;
    ComPtr<ID3D12Fence> fence;
    ComPtr<ID3D12QueryHeap> times;
    ComPtr<ID3D12RootSignature> root;
    ComPtr<ID3D12PipelineState> trace,film;
    ComPtr<ID3D12DescriptorHeap> heap;
    UINT64 frequency=0, serial=0;
    HANDLE event=nullptr;
    Res vertices,indices,lights,fixtures,blas,tlas,stamp;
    vector<Res> upload;
    Res tex[10];
    Params p{};
    bool ngx=false;
    void finish(){
        check(cmd->Close(),"CommandList close");
        ID3D12CommandList* c[]={cmd.Get()};queue->ExecuteCommandLists(1,c);
        check(queue->Signal(fence.Get(),++serial),"Signal");
        check(fence->SetEventOnCompletion(serial,event),"Fence");
        if(WaitForSingleObject(event,60000)!=WAIT_OBJECT_0) throw runtime_error("GPU timeout");
        check(device->GetDeviceRemovedReason(),"D3D12 device removed");
        check(allocator->Reset(),"Allocator reset");
        check(cmd->Reset(allocator.Get(),nullptr),"List reset");
    }
    ~PT(){
#ifdef WITH_RR
        if(ngx) rrShutdown();
#endif
        if(event) CloseHandle(event);
    }
    void init(){
        ComPtr<IDXGIFactory4> factory;
        check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)),"DXGI");
        for(UINT i=0;!device;++i){
            ComPtr<IDXGIAdapter1> gpu;
            if(factory->EnumAdapters1(i,&gpu)==DXGI_ERROR_NOT_FOUND) break;
            DXGI_ADAPTER_DESC1 d{};
            check(gpu->GetDesc1(&d),"Adapter");
            if(d.VendorId!=0x10de) continue;
            if(FAILED(D3D12CreateDevice(gpu.Get(),D3D_FEATURE_LEVEL_12_0,IID_PPV_ARGS(&device)))) continue;
            D3D12_FEATURE_DATA_D3D12_OPTIONS5 feature{};
            check(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5,&feature,sizeof feature),"DXR");
            if(feature.RaytracingTier<D3D12_RAYTRACING_TIER_1_1){device.Reset();continue;}
            char name[256];WideCharToMultiByte(CP_UTF8,0,d.Description,-1,name,256,nullptr,nullptr);
            cout<<"GPU "<<name<<" D3D12 DXR 1.1\n";
        }
        if(!device) throw runtime_error("Requires NVIDIA DXR 1.1");
        D3D12_COMMAND_QUEUE_DESC q{};
        check(device->CreateCommandQueue(&q,IID_PPV_ARGS(&queue)),"Queue");
        check(device->CreateCommandAllocator(q.Type,IID_PPV_ARGS(&allocator)),"Allocator");
        check(device->CreateCommandList(0,q.Type,allocator.Get(),nullptr,IID_PPV_ARGS(&cmd)),"List");
        check(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)),"CreateFence");
        event=CreateEventW(nullptr,FALSE,FALSE,nullptr);
        if(!event) throw runtime_error("CreateEvent");
        check(queue->GetTimestampFrequency(&frequency),"TimestampFrequency");
        D3D12_QUERY_HEAP_DESC desc{D3D12_QUERY_HEAP_TYPE_TIMESTAMP,4,0};
        check(device->CreateQueryHeap(&desc,IID_PPV_ARGS(&times)),"Query heap");
        stamp=buffer(sizeof(Ticks),copyDst,D3D12_HEAP_TYPE_READBACK);
    }
    Res allocate(const D3D12_RESOURCE_DESC& d,State state,D3D12_HEAP_TYPE type){
        D3D12_HEAP_PROPERTIES props{};props.Type=type;props.CreationNodeMask=props.VisibleNodeMask=1;
        Res r;check(device->CreateCommittedResource(&props,D3D12_HEAP_FLAG_NONE,&d,state,nullptr,IID_PPV_ARGS(&r)),"CreateCommittedResource");
        return r;
    }
    Res buffer(UINT64 size,State state,D3D12_HEAP_TYPE type=D3D12_HEAP_TYPE_DEFAULT){
        D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        d.Width=size;d.Height=d.DepthOrArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if(state==asState || state==ua) d.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        return allocate(d,state,type);
    }
    void transition(const Res& r, State before,State after){
        D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition={r.Get(),0,before,after};cmd->ResourceBarrier(1,&b);
    }
    void flushUAV(const Res& r){
        D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;
        b.UAV.pResource=r.Get();cmd->ResourceBarrier(1,&b);
    }
    template<typename T> Res transfer(const vector<T>& data){
        UINT64 bytes=data.size()*sizeof(T);
        Res src=buffer(bytes,D3D12_RESOURCE_STATE_GENERIC_READ,D3D12_HEAP_TYPE_UPLOAD);
        void* p0;
        check(src->Map(0,nullptr,&p0),"Map upload");memcpy(p0,data.data(),bytes);src->Unmap(0,nullptr);
        upload.push_back(src);
        Res r=buffer(bytes,copyDst);
        cmd->CopyBufferRegion(r.Get(),0,src.Get(),0,bytes);
        transition(r,copyDst,sr);
        return r;
    }
    Res build(const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS& in){
        D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO info{};
        device->GetRaytracingAccelerationStructurePrebuildInfo(&in,&info);
        if(!info.ResultDataMaxSizeInBytes) throw runtime_error("Empty AS");
        Res result=buffer(info.ResultDataMaxSizeInBytes,asState);
        Res scratch=buffer(info.ScratchDataSizeInBytes,ua);upload.push_back(scratch);
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC desc{};
        desc.Inputs=in;
        desc.ScratchAccelerationStructureData=scratch->GetGPUVirtualAddress();
        desc.DestAccelerationStructureData=result->GetGPUVirtualAddress();
        cmd->BuildRaytracingAccelerationStructure(&desc,0,nullptr);
        flushUAV(result);
        return result;
    }
    void scene(const Data& data){
        vertices=transfer(data.v);indices=transfer(data.idx);
        fixtures=transfer(data.table);lights=transfer(data.sources);
        D3D12_RAYTRACING_GEOMETRY_DESC geo{};
        geo.Flags=D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE;
        auto& g=geo.Triangles;
        g.VertexFormat=DXGI_FORMAT_R32G32B32_FLOAT;g.IndexFormat=DXGI_FORMAT_R32_UINT;
        g.VertexCount=UINT(data.v.size());g.IndexCount=UINT(data.idx.size());
        g.VertexBuffer={vertices->GetGPUVirtualAddress(),sizeof(Vertex)};
        g.IndexBuffer=indices->GetGPUVirtualAddress();
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS in{};
        in.Type=D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
        in.Flags=D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
        in.NumDescs=1;in.pGeometryDescs=&geo;
        blas=build(in);
        D3D12_RAYTRACING_INSTANCE_DESC instance{};
        for(int i=0;i<3;i++) instance.Transform[i][i]=1;
        instance.InstanceMask=255;
        instance.AccelerationStructure=blas->GetGPUVirtualAddress();
        auto instances=transfer(vector<D3D12_RAYTRACING_INSTANCE_DESC>{instance});
        upload.push_back(instances);
        in.Type=D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
        in.InstanceDescs=instances->GetGPUVirtualAddress();
        tlas=build(in);
        finish();
        upload.clear();
    }

    ComPtr<ID3D12PipelineState> shader(const char* name){
        ifstream f(folder()/name,ios::binary);
        if(!f) throw runtime_error(name);
        string code((istreambuf_iterator<char>(f)),istreambuf_iterator<char>());
        D3D12_COMPUTE_PIPELINE_STATE_DESC d{}; d.pRootSignature=root.Get();
        d.CS={code.data(),code.size()};
        ComPtr<ID3D12PipelineState> s;
        check(device->CreateComputePipelineState(&d,IID_PPV_ARGS(&s)),name);
        return s;
    }
    void pipeline(const Options& o){
        p={o.w,o.h,0,o.count,o.w,o.h,o.bounces,0,0,0,UINT(!o.rr.empty()),o.seed};
        if(o.rr==L"performance"){p.w=o.w/2;p.h=o.h/2;}
        if(o.rr==L"quality"){p.w=o.w*2/3;p.h=o.h*2/3;}
        D3D12_ROOT_PARAMETER params[8]{};
        params[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        params[0].Constants={0,0,sizeof(Params)/4};
        for(UINT i=1;i<=5;++i){
            params[i].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;
            params[i].Descriptor.ShaderRegister=i-1;
        }
        D3D12_DESCRIPTOR_RANGE ranges[]={{D3D12_DESCRIPTOR_RANGE_TYPE_UAV,9,0,0,0},
                                         {D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,5,0,9}};
        for(int i=0;i<2;++i){
            params[i+6].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[i+6].DescriptorTable={1,&ranges[i]};
        }
        D3D12_ROOT_SIGNATURE_DESC d{8,params,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};
        ComPtr<ID3DBlob> blob,error;
        auto hr=D3D12SerializeRootSignature(&d,D3D_ROOT_SIGNATURE_VERSION_1,&blob,&error);
        if(error) cerr<<static_cast<const char*>(error->GetBufferPointer());
        check(hr,"Serialize");
        check(device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&root)),"Root signature");
        trace=shader("Trace.cso");film=shader("Film.cso");
        D3D12_DESCRIPTOR_HEAP_DESC hd{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,10,D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE,0};
        check(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&heap)),"Descriptors");
        auto cpu=heap->GetCPUDescriptorHandleForHeapStart();
        for(int i=0;i<10;++i){
            D3D12_RESOURCE_DESC td{};td.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            td.Width=i<8?p.w:p.ow;td.Height=i<8?p.h:p.oh;
            if((!p.guides && ((i>0 && i<7) || i==9)) || (!o.accumulate && i==7)) td.Width=td.Height=1;
            td.DepthOrArraySize=td.MipLevels=td.SampleDesc.Count=1;
            td.Format=i==4 || i==6?DXGI_FORMAT_R32_FLOAT:i==5?DXGI_FORMAT_R16G16_FLOAT:
                i==7?DXGI_FORMAT_R32G32B32A32_FLOAT:i==8?DXGI_FORMAT_R8G8B8A8_UNORM:DXGI_FORMAT_R16G16B16A16_FLOAT;
            td.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            tex[i]=allocate(td,ua,D3D12_HEAP_TYPE_DEFAULT);
            if(i<9) device->CreateUnorderedAccessView(tex[i].Get(),nullptr,nullptr,cpu);
            else device->CreateShaderResourceView(tex[p.guides?9:0].Get(),nullptr,cpu);
            cpu.ptr+=device->GetDescriptorHandleIncrementSize(hd.Type);
        }
#ifdef WITH_RR
        if(p.guides) {
            rrInit(device.Get(),cmd.Get(),p.w,p.h,p.ow,p.oh);
            finish();
            ngx=true;
        }
#endif
    }
    void dispatch(ID3D12PipelineState* state,UINT w,UINT h){
        ID3D12DescriptorHeap* heaps[]={heap.Get()};
        cmd->SetDescriptorHeaps(1,heaps);
        cmd->SetComputeRootSignature(root.Get());
        cmd->SetPipelineState(state);
        cmd->SetComputeRoot32BitConstants(0,sizeof(Params)/4,&p,0);
        cmd->SetComputeRootShaderResourceView(1,tlas->GetGPUVirtualAddress());
        cmd->SetComputeRootShaderResourceView(2,vertices->GetGPUVirtualAddress());
        cmd->SetComputeRootShaderResourceView(3,indices->GetGPUVirtualAddress());
        cmd->SetComputeRootShaderResourceView(4,lights->GetGPUVirtualAddress());
        cmd->SetComputeRootShaderResourceView(5,fixtures->GetGPUVirtualAddress());
        auto gpu=heap->GetGPUDescriptorHandleForHeapStart();
        cmd->SetComputeRootDescriptorTable(6,gpu);cmd->SetComputeRootDescriptorTable(7,gpu);
        cmd->Dispatch((w+7)/8,(h+7)/8,1);
    }
    void run(const Options& o){
        vector<Ticks> rows(o.frames);
        bool save=!o.file.empty() || !o.sequence.empty();
        auto td=tex[8]->GetDesc();
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};
        UINT64 bytes=0;
        device->GetCopyableFootprints(&td,0,1,0,&layout,nullptr,nullptr,&bytes);
        Res read;
        if(save) read=buffer(bytes,copyDst,D3D12_HEAP_TYPE_READBACK);
        cout<<"input="<<p.w<<"x"<<p.h<<" output="<<p.ow<<"x"<<p.oh<<" bounces="<<p.bounces
            <<" warmup="<<o.warmup<<" frames="<<o.frames<<" rr="<<p.guides<<" accumulate="<<o.accumulate
            <<" seed="<<p.seed<<" frequency_hz="<<frequency<<"\n"<<flush;
        auto time=[&](UINT i){cmd->EndQuery(times.Get(),D3D12_QUERY_TYPE_TIMESTAMP,i);};
        for(UINT i=0;i<o.frames+o.warmup;++i){
            bool warm=i<o.warmup;
            UINT j=warm?0:i-o.warmup;
            bool sequence=!warm && !o.sequence.empty() && j+8>=o.frames;
            bool last=!warm && j+1==o.frames && !o.file.empty();
            p.frame=warm?o.frames+i:j;
            p.accum=o.accumulate && !warm?j+1:0;
            if(p.guides || o.accumulate){
                UINT phase=p.guides ? (i%UINT(lround(8.*o.w*o.w/(double(p.w)*p.w))))+1 : p.frame+1;
                p.jx=halton(phase,2);p.jy=halton(phase,3);
            }
            time(0);
            dispatch(trace.Get(),p.w,p.h);
            for(int k=0;k<(p.guides?7:1);++k) transition(tex[k],ua,sr);
            if(o.accumulate) flushUAV(tex[7]);
            time(1);
#ifdef WITH_RR
            if(p.guides){
                RRFrame f{tex[0].Get(),tex[1].Get(),tex[2].Get(),tex[3].Get(),tex[4].Get(),
                          tex[5].Get(),tex[6].Get(),tex[9].Get(),p.jx,p.jy,i==0};
                rrEval(cmd.Get(),f);
                transition(tex[9],ua,sr);
                time(2);
            }
#endif
            const UINT end=p.guides?3:2;
            dispatch(film.Get(),p.ow,p.oh);
            if(p.guides) transition(tex[9],sr,ua);
            for(int k=0;k<(p.guides?7:1);++k) transition(tex[k],sr,ua);
            flushUAV(tex[8]);
            time(end);
            cmd->ResolveQueryData(times.Get(),D3D12_QUERY_TYPE_TIMESTAMP,0,end+1,stamp.Get(),0);
            if(sequence || last) {
                transition(tex[8],ua,copySrc);
                D3D12_TEXTURE_COPY_LOCATION dst{},src{};
                dst.pResource=read.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                dst.PlacedFootprint=layout;
                src.pResource=tex[8].Get();src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                cmd->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
                transition(tex[8],copySrc,ua);
            }
            finish();
            if(warm) continue;
            void* ptr;
            check(stamp->Map(0,nullptr,&ptr),"Map timestamps");
            auto& t=rows[j];memcpy(t.data(),ptr,(end+1)*sizeof(UINT64));stamp->Unmap(0,nullptr);
            if(!p.guides){t[3]=t[2];t[2]=t[1];}
            if(!is_sorted(t.begin(),t.end()) || t[3]==t[0]) throw runtime_error("Invalid timestamp");
            if(sequence) png(o.sequence.wstring()+L"-0"+to_wstring(j+9-o.frames)+L".png",o.w,o.h,read,layout.Footprint.RowPitch);
            if(last) png(o.file,o.w,o.h,read,layout.Footprint.RowPitch);
        }
        cout<<"BEGIN_CSV\nframe,trace_ms,rr_ms,film_ms,total_ms,frequency_hz,t0_ticks,t1_ticks,t2_ticks,t3_ticks\n"
            <<fixed<<setprecision(9);
        vector<double> totals;
        for(UINT j=0;j<rows.size();++j){
            auto& t=rows[j];
            cout<<j;
            for(int k=0;k<3;++k) cout<<','<<1000.*(t[k+1]-t[k])/frequency;
            totals.push_back(1000.*(t[3]-t[0])/frequency);
            cout<<','<<totals.back()<<','<<frequency;
            for(auto x:t) cout<<','<<x;
            cout<<'\n';
        }
        sort(totals.begin(),totals.end());
        auto n=totals.size();
        double median=.5*(totals[n/2]+totals[(n-1)/2]);
        cout<<"END_CSV\nmedian_ms="<<median<<" p95_ms="<<totals[(n*95+99)/100-1]
            <<" gpu_fps_from_median="<<1000./median<<"\n";
    }
};
int wmain(int argc,wchar_t** argv) try {
    auto o=options(argc,argv);
    check(CoInitializeEx(nullptr,COINIT_MULTITHREADED),"CoInitializeEx");
    struct Com {~Com(){CoUninitialize();}} closer;
    PT renderer;
    renderer.init();renderer.scene(Data(o.count));renderer.pipeline(o);renderer.run(o);
    return 0;
} catch(const exception& e){cerr<<e.what()<<'\n';return 1;}
