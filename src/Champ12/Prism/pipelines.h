#pragma once
#include "gpu.h"
#include <array>

namespace champ::gpu {
struct Bytecode {
    std::vector<char> data;
    explicit Bytecode(const std::string& entry){
        auto path=exeDir()/L"shaders"/(entry+".cso");
        std::ifstream f(path,std::ios::binary|std::ios::ate);
        if(!f || f.tellg()<=0)throw std::runtime_error("Missing or empty shader "+entry);
        data.resize(size_t(f.tellg()));f.seekg(0);
        require(bool(f.read(data.data(),data.size())),"DXIL read");
    }
    D3D12_SHADER_BYTECODE code()const{return {data.data(),data.size()};}
};
struct Pipelines {
    using PSO=ComPtr<ID3D12PipelineState>;
    ComPtr<ID3D12RootSignature> root;
    PSO shadow,surface,field,emitters,lighting,resolve,fastField,fastLighting,fastEmitters,fastResolve,leanResolve;
#ifdef CHAMP_STUDIO
    PSO projection,hdShadow,hdDirect,hdFilm,cinema;
    PSO cameraID,compactDirect;
#endif
    void init(ID3D12Device* device,bool waves){
        D3D12_DESCRIPTOR_RANGE ranges[]={
            {D3D12_DESCRIPTOR_RANGE_TYPE_SRV,4,0,0,0},
            {D3D12_DESCRIPTOR_RANGE_TYPE_UAV,1,0,0,4}
        };
        D3D12_ROOT_PARAMETER params[2]{};
        params[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        params[0].Constants={0,0,12};
        params[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[1].DescriptorTable={2,ranges};
        D3D12_STATIC_SAMPLER_DESC cmp{};
        cmp.Filter=D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
        cmp.AddressU=cmp.AddressV=cmp.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        cmp.ComparisonFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL;cmp.MaxAnisotropy=1;
        D3D12_ROOT_SIGNATURE_DESC r{2,params,1,&cmp,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        ComPtr<ID3DBlob> blob,error;
        auto hr=D3D12SerializeRootSignature(&r,D3D_ROOT_SIGNATURE_VERSION_1,&blob,&error);
        if(error)std::cerr<<static_cast<const char*>(error->GetBufferPointer())<<"\n";
        check(hr,"Serialize root signature");
        check(device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&root)),"Root signature");
        auto compute=[&](const char* entry,PSO& target,bool optional=false){
            if(optional && !std::filesystem::exists(exeDir()/L"shaders"/(std::string(entry)+".cso")))return;
            Bytecode dxil(entry);
            D3D12_COMPUTE_PIPELINE_STATE_DESC d{};d.pRootSignature=root.Get();d.CS=dxil.code();
            check(device->CreateComputePipelineState(&d,IID_PPV_ARGS(&target)),entry);
        };
        compute("Integrer",field);compute("Afficher",emitters);
        compute("Direct",lighting);compute("Rendre",resolve);
        if(waves)compute("FastIntegrer",fastField,true);
        compute("FastDirect",fastLighting,true);compute("FastRendre",fastResolve,true);
        compute("FastAfficher",fastEmitters,true);compute("LeanRendre",leanResolve,true);
        static const D3D12_INPUT_ELEMENT_DESC vertex[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,12,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}
        };
        Bytecode ombre("Ombre"),model("Silhouette"),porcelain("Porcelaine");
        D3D12_GRAPHICS_PIPELINE_STATE_DESC d{};
        d.pRootSignature=root.Get();d.InputLayout={vertex,2};
        d.VS=ombre.code();d.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        d.SampleMask=UINT_MAX;d.SampleDesc.Count=1;
        d.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
        d.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;d.RasterizerState.DepthClipEnable=TRUE;
        auto& bs=d.BlendState.RenderTarget[0];
        bs.SrcBlend=bs.SrcBlendAlpha=D3D12_BLEND_ONE;
        bs.DestBlend=bs.DestBlendAlpha=D3D12_BLEND_ZERO;
        bs.BlendOp=bs.BlendOpAlpha=D3D12_BLEND_OP_ADD;bs.LogicOp=D3D12_LOGIC_OP_NOOP;
        bs.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
        auto& z=d.DepthStencilState;
        z.DepthEnable=TRUE;z.DepthFunc=D3D12_COMPARISON_FUNC_LESS;
        z.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;
        z.FrontFace=z.BackFace={D3D12_STENCIL_OP_KEEP,D3D12_STENCIL_OP_KEEP,D3D12_STENCIL_OP_KEEP,D3D12_COMPARISON_FUNC_ALWAYS};
        d.DSVFormat=DXGI_FORMAT_D16_UNORM;
        check(device->CreateGraphicsPipelineState(&d,IID_PPV_ARGS(&shadow)),"Shadow pipeline");
        d.VS=model.code();d.PS=porcelain.code();
        d.DSVFormat=DXGI_FORMAT_D32_FLOAT;d.NumRenderTargets=1;
        d.RTVFormats[0]=DXGI_FORMAT_R16G16B16A16_FLOAT;
        check(device->CreateGraphicsPipelineState(&d,IID_PPV_ARGS(&surface)),"Model pipeline");
#ifdef CHAMP_STUDIO
        // Clone the exact camera pipeline, changing only the ID target and PS.
        {
            Bytecode ids("CameraID");
            auto probe=d;
            probe.PS=ids.code();
            probe.RTVFormats[0]=DXGI_FORMAT_R32_UINT;
            check(device->CreateGraphicsPipelineState(&probe,IID_PPV_ARGS(&cameraID)),"Static camera ID pipeline");
            compute("CompactDirect",compactDirect);
        }
        compute("DetailDirect",hdDirect);compute("DetailFilm",hdFilm);compute("Cinema",cinema);
        Bytecode planar("Project"),silhouette("Mask"),detailed("DetailOmbre");
        d.VS=detailed.code();d.PS={};
        d.DSVFormat=DXGI_FORMAT_D16_UNORM;d.NumRenderTargets=0;d.RTVFormats[0]=DXGI_FORMAT_UNKNOWN;
        check(device->CreateGraphicsPipelineState(&d,IID_PPV_ARGS(&hdShadow)),"High resolution shadow atlas");
        d.NumRenderTargets=1;
        D3D12_FEATURE_DATA_D3D12_OPTIONS options{};
        check(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS,&options,sizeof options),"D3D12 options");
        require(options.OutputMergerLogicOp,"Per-pixel logical blending unavailable");
        d.VS=planar.code();d.PS=silhouette.code();
        d.DepthStencilState.DepthEnable=FALSE;d.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ZERO;
        d.DSVFormat=DXGI_FORMAT_UNKNOWN;d.RTVFormats[0]=DXGI_FORMAT_R8_UINT;
        bs.LogicOpEnable=TRUE;bs.LogicOp=D3D12_LOGIC_OP_OR;
        check(device->CreateGraphicsPipelineState(&d,IID_PPV_ARGS(&projection)),"Floor visibility pipeline");
#endif
    }
    void validate(unsigned f)const{
#ifdef CHAMP_STUDIO
        require(f<=63,"Invalid feature mask");
        require(!(f&16)||((f&15)==4),"Detailed shadows require indexed resolve (20 or 52)");
        require(!(f&32)||!(f&1),"Use the cinematic lamp kernel without WaveActiveSum");
        f &= 15;
#endif
        require(f<=15,"Invalid shader feature mask");
        require(!(f&1)||fastField.Get(),"Wave operations or FastIntegrer unavailable");
        require(!(f&2)||fastLighting.Get(),"FastDirect unavailable");
        require(!(f&4)||(fastEmitters && fastResolve),"Indexed resolve unavailable");
        require(!(f&8)||leanResolve.Get(),"Lean resolve unavailable");
        require((f&12)!=12,"Choose one resolve path");
    }
};
}
