cbuffer Param : register(b0) {
    uint W,H,M; float time;
    uint ombresOff,GI,groupMode,block;
    uint vertexCount,mirror,reference,uniformPower;
}
static const float PI=3.14159265359;
static const float3 lum=float3(.2126,.7152,.0722);
static const float3 eye=float3(0,2.05,-7.77);
static const float3 aim=float3(0,2.38,1.4);
static const float lens=.445;
static const uint decor=196608;
struct Vertex {float3 p; float3 n;};
struct Model {float3 p:POSITION; float3 n:NORMAL;};

static const uint NB=4096, K=136;
#ifdef CHAMP_DETAIL
uint residualBase(){return (decor+vertexCount+32768+511)&~511u;}
#endif
struct Lamp {float3 pos; float on; float3 rgb; float accent;};
#if defined(CHAMP_COMPACT)
#if !defined(DIRECT) || !defined(CHAMP_DETAIL)
#error The camera remap is only valid for Studio detail lighting.
#endif
StructuredBuffer<uint> cameraIDs : register(t3);
#else
StructuredBuffer<uint2> order : register(t3); // cell to rank, rank to cell
#endif
float rowZ(uint row){return -3.60+(.5*row+.5)*(10.85/32.);}
#ifdef COMPRESS
RWStructuredBuffer<Lamp> dest : register(u0);
// Even X and Z cells reproduce the 1024 original lamps.
Lamp makeLamp(uint cell,uint rank) {
    uint ix=cell&63, iz=cell>>6;
    float x=(int(ix)-31)*.203125;
    float z=rowZ(iz);
    uint i=ix/2+32*(iz/2)+1024*(ix&1)+2048*(iz&1);
    float phase=frac(i*.618034)*2.*PI;
#ifdef CHAMP_CINEMA
    float cycle=2.*PI*frac(time/60.);
    float theta=cycle+PI*.5;
#else
    float theta=2.*PI*frac(time/32.);
#endif
    float u=.76*x+.51*z+3.50;
    float v=.66*z-.52*x-2.10;
    float w=1.75*x+.76*z+2.85;
    float y=4.26+.89*sin(u+theta)+.75*sin(v-theta+.27*sin(theta))+.31*cos(w+theta+.19*sin(2.*theta));
    y=max(y,2.86)+pow(max(0.,.16-abs(y-2.86)),2.)/.64;
    float blend=smoothstep(-1.6,2.,x+1.26*sin(.82*z+2.25));
    float3 blue=lerp(float3(.018,.19,1),float3(.025,.96,.93),.55+.45*cos(v+phase*.21));
    float3 red=lerp(float3(1,.052,.013),float3(1,.58,.14),.52+.48*sin(u+phase*.27));
    float3 color=lerp(blue,red,blend);
    color=lerp(color,1.,.065);
    float power=.67+.19*cos(u*1.35-v*.40)+.16*sin(phase+5*(.8+frac(i*.343)));

    power*=154./((uniformPower&2)?max(128.,float(M)):1024.);
    bool accent=rank<8 && (uniformPower&1)==0;
    float shift=theta+atan2(z,x);
    float strong=8.+7.*sin(theta+x+.53*z)+71.*pow(.5+.5*cos(shift-.88),5.);
    power=accent?strong:power;
    color=lerp(color,1.,accent?.21:0.);
#ifdef CHAMP_CINEMA
    // At 30 s the orientation, palette and powers meet the original 24 s pose.
    // The warm side key and a faint cool rim carry the figures in the dark half.
    float daylight=smoothstep(.02,.985,.5-.5*cos(cycle));
    float sweep=.5+.5*sin(cycle+.68*x+.48*z);
    float3 amber=lerp(float3(1.,.31,.080),float3(1.,.68,.37),sweep);
    float3 violet=lerp(float3(.29,.09,.63),float3(.055,.34,.55),sweep);
    float3 twilight=lerp(amber,violet,smoothstep(-1.,3.,x+1.6*sin(cycle+.33*z)));
    float3 night=rank==1?float3(1.,.54,.245):rank==6?float3(.23,.41,.69):twilight;
    float nightPower=rank==1?38.+4.*cos(cycle):rank==6?4.:rank<8?.026:.00014;
    float mixColour=daylight*daylight;
    float level=daylight*mixColour;
    color=lerp(night,color,mixColour);
    power=lerp(nightPower,power,level);
#endif
    bool active=rank<M;
    if(groupMode==1){active=rank<8;power=21.;}
    if(groupMode==2){active=rank==1;power=150.;}
    Lamp a;
    a.pos=float3(x,y,z);
    a.on=active?1.:0.;
    a.rgb=color*power*a.on;
    a.accent=accent?1.:0.;
    return a;
}
groupshared float4 moments[32];
groupshared float3 flux[32];
void emitBlock(uint3 bloc,Lamp a,float4 m,float3 total) {
    // Empty cells still require valid centres for shadow draws.
    a.pos=m.w>0?m.xyz/max(m.w,1e-12):float3(a.pos.x+.3046875,a.pos.y,a.pos.z+.593359375);
    a.rgb=total; a.on=m.w>0?1.:0.; a.accent=0;
    dest[NB+8+bloc.x+16*bloc.y]=a;
}
[numthreads(4,8,1)]
void Integrer(uint3 id:SV_DispatchThreadID, uint3 bloc:SV_GroupID, uint k:SV_GroupIndex) {
    uint cell=id.x+64*id.y, rank=order[cell].x;
    Lamp a=makeLamp(cell,rank);
    dest[cell]=a;
    if(rank<8) dest[NB+rank]=a;
    float3 e=rank<8?0:a.rgb;
    float w=dot(e,lum);
#if defined(CHAMP_FAST)
    // The entire 4 x 8 cell group must participate in one reduction.
    // Accept a partially occupied wide wave only if all 32 cells are here.
    if(WaveGetLaneCount()>=32 && WaveActiveCountBits(true)==32) {
        float4 m=WaveActiveSum(float4(w*a.pos,w));
        float3 total=WaveActiveSum(e);
        if(k==0) emitBlock(bloc,a,m,total);
        return;
    }
#endif
    moments[k]=float4(w*a.pos,w);
    flux[k]=e;
    [unroll] for(uint j=16;j>0;j>>=1){
        GroupMemoryBarrierWithGroupSync();
        if(k<j){moments[k]+=moments[k+j];flux[k]+=flux[k+j];}
    }
    if(k==0) emitBlock(bloc,a,moments[0],flux[0]);
}
#else
StructuredBuffer<Lamp> lamps : register(t2);
uint nbProjections(){return groupMode==2?1:(groupMode==1?8:(reference?M:K));}
Lamp projection(uint j){
    uint n=min(block+j,nbProjections()-1);
#if defined(CHAMP_COMPACT)
    // The host selects this PSO only for grouped, non-reference lighting.
    uint addr=NB+n;
#else
    uint addr=reference ? order[n].y : NB+n;
#endif
    if(groupMode!=0) addr=NB+(groupMode==2?1:n);
    return lamps[addr];
}
#endif
// One entry per half interval. The height sign encodes the endpoint.
// A 64 x 128 unused corner of the room atlas holds both choices for all rows.
uint afficherAddr(uint q,uint row) {return (256+2*row+q/64)*512+448+(q&63);}
#if defined(CHAMP_FAST) && (defined(AFFICHER) || defined(RENDRE))
// One float4 (four bit-preserving words) per angular tile, appended to
// the lighting buffer. Tile addresses are shared by both ray families.
uint coneAddr(uint x,uint y){return decor+vertexCount+1024*y+x;}
uint rowsFrom(int first) {
    return first>=32 ? 0u : (0xffffffffu << uint(max(first,0)&31));
}
#endif
#ifdef AFFICHER
RWStructuredBuffer<float4> plafond:register(u0);
#if defined(CHAMP_FAST)
#include "Cones.hlsli"
#endif
[numthreads(8,8,1)]
void Afficher(uint3 id:SV_DispatchThreadID,uint3 group:SV_GroupID,uint lane:SV_GroupIndex){
    uint i=64*id.y+min(id.x/2,62u);
    Lamp a=lamps[i],b=lamps[i+1];
    float right=step(.5,float(id.x&1)+2.*(b.on-a.on));
    float z=lerp(-a.pos.y,b.pos.y,right);
    float3 rgb=lerp(a.rgb,b.rgb,right);
    float accent=lerp(a.accent,b.accent,right);
    float vis=(uniformPower&2)?max(1.,M/1024.):1.;
    rgb*=lerp(3.1*vis,1.,accent);
    rgb/=1.+.11*max(rgb.x,max(rgb.y,rgb.z));
    plafond[afficherAddr(id.x,id.y)]=float4(z,rgb);
#if defined(CHAMP_FAST)
    buildCones(group,lane);
#endif
}
#endif
