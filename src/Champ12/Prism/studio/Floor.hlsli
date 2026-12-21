// The last SRV is reused after the projection pass. It contains visibility only.
// The lighting cache still provides the other 128 contributions and the full GI.
Texture2D<uint> floorMask : register(t3);

uint expand4(uint bits) { return ((bits & 15u)*0x204081u)&0x01010101u; }
uint2 packedOcclusion(int2 p){
    p=clamp(p,0,int2(W-1,H-1));
    uint b=floorMask.Load(int3(p,0));
    return uint2(expand4(b),expand4(b>>4));
}
// The original integer PCF is separable. Keep every lane participating
// through the last barrier, including out-of-bounds lanes at frame edges.
// The mask occupies rows [0,H). Rows [H,2H) hold camera coverage and
// must never contribute to this convolution. packedOcclusion clamps taps.
groupshared uint2 horizontalPCF[8*12];

// One barrier variant. Use the same five reads as the original shader
// but reuse each horizontal result across up to five output pixels.
uint2 sumRow(uint unusedLane,int2 p){
    return packedOcclusion(p+int2(-2,0))+packedOcclusion(p+int2(2,0))+
           4u*(packedOcclusion(p+int2(-1,0))+packedOcclusion(p+int2(1,0)))+
           6u*packedOcclusion(p);
}
void preparePCF(uint2 px){
    uint lane=(px.x&7u)+8*(px.y&7u);
    horizontalPCF[lane]=sumRow(lane,int2(px)-int2(0,2));
    if(lane<32) horizontalPCF[lane+64]=sumRow(lane+64,int2(px)+int2(0,6));
    GroupMemoryBarrierWithGroupSync();
}

uint2 visibility(int2 pixel){
    // Max horizontal subtotal per byte = 16. Max vertical sum = 192.
    // No carry between lanes, rounding, saturation or overflow.
    uint i=(pixel.x&7)+8*(pixel.y&7);
    return horizontalPCF[i]+horizontalPCF[i+32]+
           3u*(horizontalPCF[i+8]+horizontalPCF[i+24])+4u*horizontalPCF[i+16];
}

float3 detailedLight(float3 p,uint2 px,uint surface){
    // Leave the coarse atlas intact for diffuse bounce on the mannequins.
    uint start=residualBase()/512;
    float3 sum;
    if(surface==0)sum=lighting(p.xz/float2(14,16)+.5,uint2(0,start),uint2(512,256));
    else if(surface==1)sum=lighting(p.xy/float2(14,7)+float2(.5,0),uint2(0,start+256),uint2(192,128));
    else sum=lighting(p.zy/float2(16,7)+float2(.5,0),uint2(p.x<0?192:320,start+256),128);
    float3 normal=surface==0?float3(0,1,0):surface==1?float3(0,0,-1):float3(p.x<0?1.:-1.,0,0);
    float3 view=normalize(eye-p);
    uint2 occ=visibility(px);
    [unroll] for(uint j=0;j<8;++j){
        Lamp lamp=lamps[NB+j];
        float3 delta=lamp.pos-p;
        float sqDist=max(.001,dot(delta,delta));
        float3 l=delta*rsqrt(sqDist);
        float nh=saturate(dot(normal,normalize(l+view)));
        float a=1.-nh*nh*(1.-.008);
        float spec=.00318*.008/(a*a*max(.12,dot(normal,view)*dot(normal,l)));
        float visible=1.-float((occ[j>>2]>>((j&3)*8))&255u)/192.;
        sum+=lamp.rgb*(saturate(dot(normal,l))/sqDist)*visible*(1.+PI*spec);
    }
    return sum;
}
