// Planar shadows use one bit per accent. A second band caches eight subpixel
// coverage tests per camera pixel for the static gallery mesh. No temporal history.
#include "../shaders/Field.hlsli"
struct Projection {
    float4 clip:SV_Position;
    float4 edges:SV_ClipDistance0;
    float plane:SV_ClipDistance1;
    nointerpolation uint bit:BIT;
};
Projection Project(Model v, uint instance:SV_InstanceID) {
    float3 f=normalize(aim-eye),r=normalize(cross(float3(0,1,0),f)),up=cross(f,r);
    Projection s;
    instance+=block;
    s.bit=1u<<instance;
    if(mirror==4){
        // Eight stratified point tests, rotated relative to the pixel grid.
        static const float2 tap[8]={float2(1,-3),float2(-1,3),float2(5,1),float2(-3,-5),
                                    float2(-5,5),float2(-7,-1),float2(3,7),float2(7,-7)};
        float3 v0=v.p-eye;
        float z=dot(v0,f);
        float2 shift=tap[instance]*float2(-1.,1.)/(8.*float2(W,H));
        s.clip=float4(float2(dot(v0,r)*float(H)/W/lens,dot(v0,up)/lens)+z*shift,z*.5,z);
        s.edges=1.;s.plane=1.;
        return s;
    }
    Lamp lamp=lamps[NB+instance];
    float3 axis=mirror==0?float3(0,1,0):(mirror==1?float3(0,0,-1):float3(mirror==2?1.:-1.,0,0));
    float off=mirror==0?0.:(mirror==1?8.:7.);
    float ld=dot(lamp.pos,axis)+off,vd=dot(v.p,axis)+off;
    float den=ld-vd;
    float3 q=v.p*ld-lamp.pos*vd;
    float u=mirror<2?q.x:q.z;
    float extent=(mirror<2?7.:8.)*den;
    s.edges=float4(extent+u,extent-u,mirror==0?q.z+8.*den:q.y,mirror==0?8.*den-q.z:7.*den-q.y);
    s.plane=den;
    q-=eye*den;
    float z=dot(q,f);
    s.clip=float4(dot(q,r)*float(H)/W/lens,dot(q,up)/lens,z*.5,z);
    return s;
}
uint Mask(Projection s):SV_Target {return s.bit;}
