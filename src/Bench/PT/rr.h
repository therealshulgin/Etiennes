#pragma once
#include <d3d12.h>

// Inputs NON_PIXEL_SHADER_RESOURCE. Output UNORDERED_ACCESS.
// Fixed camera, linear HDR and positive linear camera space Z in metres.
struct RRFrame {
    ID3D12Resource *color, *diffuse, *specular, *normals, *depth, *motion, *specularHitDistance, *output;
    float jitterX, jitterY;
    bool reset;
};

void rrInit(ID3D12Device*, ID3D12GraphicsCommandList*, UINT w, UINT h, UINT outW, UINT outH);
void rrEval(ID3D12GraphicsCommandList*, const RRFrame&);
void rrShutdown();
