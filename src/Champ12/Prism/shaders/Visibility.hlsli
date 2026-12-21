// Perspective floor projection with compressed edges for high casters.
float2 tileUV(float3 p,float3 lamp,uint tile){
    float2 q=lamp.xz+(p.xz-lamp.xz)*(lamp.y/max(.02,lamp.y-p.y));
    float2 b=abs(q)/float2(7.08,8.08);
    float2 excess=max(0.,b-1.);
    float2 warp=sign(q)*(.815*min(1.,b)+.185*(1.-rcp(1.+4.405*excess)));
    float2 uv=clamp(warp*.5+.5,.0024,.9976);
#ifdef CHAMP_DETAIL
    if(block<8){
        // Stereographic projection has bounded distortion at grazing incidence,
        // keeping a full rear mannequin in the map instead of a compressed sliver.
        float3 delta=p-lamp;
        float2 angular=.5+.49*delta.xz/(length(delta)-delta.y);
        return (float2(tile&1,tile>>1)+angular)*.5;
    }
#endif
    if(groupMode==2) return uv;
    if(groupMode==1) return (float2(tile%3,tile/3)+uv)/3.;
    return (float2(tile&7,tile>>3)+uv)*.125;
}
float mapDepth(float3 p,float ly){
    return (2.65-p.y)*ly/(2.65*max(.02,ly-p.y));
}
#ifdef SHADOW
float4 Ombre(Model v,uint instance:SV_InstanceID):SV_Position {
#ifdef CHAMP_DETAIL
    instance+=mirror;
#endif
    Lamp a=projection(instance);
    float2 uv=tileUV(v.p,a.pos,instance);
    float w=a.pos.y-v.p.y;
    return float4((uv*2.-1.)*float2(1,-1)*w,mapDepth(v.p,a.pos.y)*w,w);
}
#endif

#ifdef DIRECT
Texture2D<float> shadow:register(t0);
SamplerComparisonState depthSampler:register(s0);
StructuredBuffer<Vertex> models:register(t1);
RWStructuredBuffer<float4> Eclairage:register(u0);
#ifdef CHAMP_FAST
groupshared float4 loc[64];
groupshared float3 col[64];
#else
groupshared float3 loc[64],col[64];
#endif
Vertex roomPoint(uint index){
    float2 xy=float2(index%512,index/512)+.5;
    Vertex v;
    if(xy.y<256) {
        v.p=float3(xy.x*(14./512.)-7.,0.,xy.y/16.-8.);v.n=float3(0,1,0);
    }else if(xy.x<192){
        v.p=float3(xy.x*(14./192.)-7.,(xy.y-256.)*(7./128.),8.);
        v.n=float3(0,0,-1);
    }else{
        float side=xy.x<320?-1.:1.;
        v.p=float3(7.*side,(xy.y-256.)*(7./128.),(xy.x-(side<0?192.:320.))*.125-8.);
        v.n=float3(-side,0,0);
    }
    return v;
}
[numthreads(64,1,1)]
void Direct(uint3 tid:SV_DispatchThreadID, uint threadId:SV_GroupIndex) {
    uint id=tid.x;
#ifdef CHAMP_COMPACT
    // A downward ray from the fixed eye cannot see the front of the
    // floor atlas. Preserve the bilinear footprint of all bounce samples.
    // Reflections only travel upwards. The bounds include two extra texels.
    uint row=id/512;
    if(row<256 && row!=63 && row!=64 && row!=191 && row!=192){
        float zMax=(row+2.5)/16.-8.;
        float reach=(zMax+7.77)*.455*float(W)/H+.14;
        float center=(float((id%512)/64)*64.+32.)*(14./512.)-7.;
        if(row<82 || abs(center)>reach+.875)return;
    }
#endif
    uint activeCount=min(64u,nbProjections()-block);
#ifdef CHAMP_DETAIL
    if(block<8) activeCount=4;
#endif
#ifdef CHAMP_FAST
    // Both the reserved strip and the row stride are multiples of 64.
    // Skip only complete groups before synchronization.
    uint base=id-threadId;
    if(base<decor && base>=512*256 && (base%512)>=448) return;
    if(threadId<activeCount){
        Lamp a=projection(threadId);
        loc[threadId]=float4(a.pos,a.on);
        col[threadId]=a.rgb;
    }
#else
    Lamp a=projection(threadId);
    loc[threadId]=a.pos;col[threadId]=a.rgb;
#endif
    GroupMemoryBarrierWithGroupSync();
#if defined(CHAMP_COMPACT)
    // Padded to a complete thread group with vertexCount as the sentinel.
    // Keep the original atlas addresses, vertex IDs and summation order.
    if(id>=decor) id=decor+cameraIDs[id-decor];
#endif
    if(id>=decor+vertexCount) return;
#ifndef CHAMP_FAST
    if(id<decor && id>=512*256 && (id%512)>=448) return;
#endif
    bool figure=id>=decor;
    Vertex v;
    if(figure) v=models[id-decor];else v=roomPoint(id);
    float3 view=normalize(eye-v.p);
    float4 sum=0;
    float3 offset=v.p+v.n*(figure?.048:.002);
    [loop] for(uint j=0;j<activeCount;j++){
#ifdef CHAMP_FAST
        // Uniform across the group. Empty blocks have valid geometry but
        // cannot add direct energy or occluded energy to any receiver.
        if(loc[j].w==0.) continue;
#endif
        float3 lamp=loc[j].xyz;
        float3 delta=lamp-v.p;
        float sqDist=max(.001,dot(delta,delta));
        float3 l=delta*rsqrt(sqDist);
        float cosTheta=dot(l,v.n);
        if(cosTheta<=0) continue;
        float vis=1.;
        if(!ombresOff && offset.y<2.64) {
            float3 receiver=offset;
#ifdef CHAMP_DETAIL
            if(block<8 && figure){
                float extent=length(delta);
                receiver=v.p+v.n*clamp(extent*.006,.022,.08);
            }
#endif
            float2 uv=tileUV(receiver,lamp,j);
            float z=mapDepth(receiver,lamp.y);
#ifdef CHAMP_DETAIL
            if(block<8 && figure){
                float refDepth=z-.004;
                float2 d=float2(.55,.55)/2048.;
                float2 e=float2(d.x,-d.y);
                vis=.25*(shadow.SampleCmpLevelZero(depthSampler,uv+d,refDepth)+
                         shadow.SampleCmpLevelZero(depthSampler,uv-d,refDepth)+
                         shadow.SampleCmpLevelZero(depthSampler,uv+e,refDepth)+
                         shadow.SampleCmpLevelZero(depthSampler,uv-e,refDepth));
            }else
#endif
            vis=shadow.SampleCmpLevelZero(depthSampler,uv,z-(figure?.004:.00025));
        }
        float3 e=col[j]*(cosTheta/sqDist);
        float nh=saturate(dot(v.n,normalize(l+view)));
        float halfPow=nh*nh;
        float width=figure?.051:.008;
        float a=1.-halfPow*(1.-width);
        float spec=.00318*width/(a*a*max(.12,dot(v.n,view)*cosTheta));
        sum.xyz+=e*vis*(1.+PI*spec);
        sum.w+=dot(e,lum)*(1.-vis);
    }
    if(block!=0) sum+=Eclairage[id];
    Eclairage[id]=sum;
#ifdef CHAMP_DETAIL
    if(block==4 && id<decor)Eclairage[residualBase()+id]=sum;
    if(block==72 && id<decor){
        uint outIndex=residualBase()+id;
        Eclairage[outIndex]=max(0.,sum-Eclairage[outIndex]);
    }
#endif
}
#endif
