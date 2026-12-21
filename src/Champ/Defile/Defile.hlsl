// Défilé • Champ fixe de 64 × 64 cellules. Les 8 accents forment
// des projections séparées. Toute l'émission restante est intégrée
// par blocs spatiaux et transférée via 128 centres photométriques.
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
struct Lamp {float3 pos; float on; float3 rgb; float accent;};
StructuredBuffer<uint2> order : register(t3); // cellule->rang et rang->cellule
float rowZ(uint row){return -3.60+(.5*row+.5)*(10.85/32.);}
#ifdef COMPRESS
RWStructuredBuffer<Lamp> dest : register(u0);
// Les cellules paires en X et Z reprennent les 1024 lampes de Défilé.
Lamp makeLamp(uint cell,uint rank) {
    uint ix=cell&63, iz=cell>>6;
    float x=(int(ix)-31)*.203125;
    float z=rowZ(iz);
    uint i=ix/2+32*(iz/2)+1024*(ix&1)+2048*(iz&1);
    float phase=frac(i*.618034)*2.*PI;
    float theta=2.*PI*frac(time/32.);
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
[numthreads(4,8,1)]
void Integrer(uint3 id:SV_DispatchThreadID, uint3 bloc:SV_GroupID, uint k:SV_GroupIndex) {
    uint cell=id.x+64*id.y, rank=order[cell].x;
    Lamp a=makeLamp(cell,rank);
    dest[cell]=a;
    if(rank<8) dest[NB+rank]=a;
    float3 e=rank<8?0:a.rgb;
    float w=dot(e,lum);
    moments[k]=float4(w*a.pos,w);
    flux[k]=e;
    [unroll] for(uint j=16;j>0;j>>=1){
        GroupMemoryBarrierWithGroupSync();
        if(k<j){moments[k]+=moments[k+j];flux[k]+=flux[k+j];}
    }
    if(k==0){
        float4 m=moments[0];
        // Un bloc éteint conserve un centre géométrique valide.
        a.pos=m.w>0?m.xyz/max(m.w,1e-12):float3(a.pos.x+.3046875,a.pos.y,a.pos.z+.593359375);
        a.rgb=flux[0]; a.on=m.w>0?1.:0.; a.accent=0;
        dest[NB+8+bloc.x+16*bloc.y]=a;
    }
}
#else
StructuredBuffer<Lamp> lamps : register(t2);
uint nbProjections(){return groupMode==2?1:(groupMode==1?8:(reference?M:K));}
Lamp projection(uint j){
    uint n=min(block+j,nbProjections()-1);
    uint addr=reference ? order[n].y : NB+n;
    if(groupMode!=0) addr=NB+(groupMode==2?1:n);
    return lamps[addr];
}
#endif
// Une entrée par demi-intervalle de colonne. Le signe de la hauteur
// indique l'extrémité retenue. La zone libre de l'atlas (64 × 128)
// couvre les 64 rangées avec leurs deux choix de voisinage.
uint afficherAddr(uint q,uint row) {return (256+2*row+q/64)*512+448+(q&63);}
#ifdef AFFICHER
RWStructuredBuffer<float4> plafond:register(u0);
[numthreads(8,8,1)]
void Afficher(uint3 id:SV_DispatchThreadID){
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
}
#endif
// Projection perspective sur le sol. La partie centrale est linéaire,
// le raccord extérieur comprime les points élevés qui sortent de la salle.
float2 tileUV(float3 p,float3 lamp,uint tile){
    float2 q=lamp.xz+(p.xz-lamp.xz)*(lamp.y/max(.02,lamp.y-p.y));
    float2 b=abs(q)/float2(7.08,8.08);
    float2 excess=max(0.,b-1.);
    float2 warp=sign(q)*(.815*min(1.,b)+.185*(1.-rcp(1.+4.405*excess)));
    float2 uv=clamp(warp*.5+.5,.0024,.9976);
    if(groupMode==2) return uv;
    if(groupMode==1) return (float2(tile%3,tile/3)+uv)/3.;
    return (float2(tile&7,tile>>3)+uv)*.125;
}
float mapDepth(float3 p,float ly){
    return (2.65-p.y)*ly/(2.65*max(.02,ly-p.y));
}
#ifdef SHADOW
float4 Ombre(Model v,uint instance:SV_InstanceID):SV_Position {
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
groupshared float3 loc[64],col[64];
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
    Lamp a=projection(threadId);
    loc[threadId]=a.pos;col[threadId]=a.rgb;
    GroupMemoryBarrierWithGroupSync();
    if(id>=decor+vertexCount) return;
    if(id<decor && id>=512*256 && (id%512)>=448) return;
    bool figure=id>=decor;
    Vertex v;
    if(figure) v=models[id-decor];else v=roomPoint(id);
    float3 view=normalize(eye-v.p);
    float4 sum=0;
    float3 offset=v.p+v.n*(figure?.048:.002);
    uint activeCount=min(64u,nbProjections()-block);
    [loop] for(uint j=0;j<activeCount;j++){
        float3 lamp=loc[j];
        float3 delta=lamp-v.p;
        float sqDist=max(.001,dot(delta,delta));
        float3 l=delta*rsqrt(sqDist);
        float cosTheta=dot(l,v.n);
        if(cosTheta<=0) continue;
        float vis=1.;
        if(!ombresOff && offset.y<2.64) {
            float2 uv=tileUV(offset,lamp,j);
            float z=mapDepth(offset,lamp.y);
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
}
#endif

#if defined(MANNEQUIN) || defined(RENDRE)
StructuredBuffer<float4> light:register(t0);
float3 lighting(float2 uv,uint2 base,uint2 extent){
    float2 g=clamp(uv*extent-.5,0.,float2(extent)-1.001);
    uint2 pix=uint2(g)+base;
    uint i=pix.y*512+pix.x;float2 w=frac(g);
    return lerp(lerp(light[i].xyz,light[i+1].xyz,w.x),lerp(light[i+512].xyz,light[i+513].xyz,w.x),w.y);
}
float3 floorIrr(float2 p){return lighting(p/float2(14,16)+.5,0,uint2(512,256));}
float3 backIrr(float2 p){return lighting(p/float2(14,7)+float2(.5,0),uint2(0,256),uint2(192,128));}
float3 sideIrr(float3 p){return lighting(p.zy/float2(16,7)+float2(.5,0),uint2(p.x<0?192:320,256),128);}
float3 bounce(float3 p,float3 n){
    // Quadrature diffuse de huit zones au sol et de six zones murales.
    float3 sum=0;
    [unroll] for(int k=0;k<14;k++) {
        float3 q,m,e;float area;
        if(k<8){
            q=float3((k%4-1.5)*3.5,0,k<4?-4:4);
            m=float3(0,1,0);area=28.;e=floorIrr(q.xz)*.36;
        }else if(k<12){
            q=float3(k<10?-7:7,3.5,k%2?-4:4);
            m=float3(-sign(q.x),0,0);area=56.;e=sideIrr(q)*.52;
        }else{
            q=float3(k==12?-3.5:3.5,3.5,8);m=float3(0,0,-1);
            area=49.;e=backIrr(q.xy)*.52;
        }
        float3 d=q-p;
        float r2=max(.02,dot(d,d));
        float3 l=d*rsqrt(r2);
        sum+=e*(saturate(dot(l,n))*saturate(-dot(m,l))*area/(PI*r2+area));
    }
    return sum;
}
float3 frontVec(){return normalize(aim-eye);}
float3 rightVec(){return normalize(cross(float3(0,1,0),frontVec()));}
#endif

#ifdef MANNEQUIN
struct Surface {
    float4 clip:SV_Position;
    float3 c:COLOR0;
    float3 p:TEXCOORD0;
    float3 n:TEXCOORD1;
};
Surface Silhouette(Model v,uint id:SV_VertexID){
    float3 q=v.p*float3(1,mirror?-1:1,1)-eye;
    float3 f=frontVec(),r=rightVec(),up=cross(f,r);
    float z=dot(q,f);
    Surface s;
    s.clip=float4(dot(q,r)*float(H)/W/lens,dot(q,up)/lens,z*1.002-.10,z);
    float3 direct=light[decor+id].xyz;
    float3 indirect=GI?bounce(v.p,v.n):0.;
    s.c=(direct+.75*indirect)*(.79/PI);
    s.p=v.p;s.n=v.n;
    return s;
}
float4 Porcelaine(Surface s):SV_Target {
    float3 n=normalize(s.n);
    float3 view=normalize(eye-s.p);
    float rim=pow(1.-saturate(dot(n,view)),4.);
    float3 c=s.c*(.61+.39*smoothstep(0.,.15,s.p.y));
    c+=rim*.036*float3(.78,.89,1.)*(.46+.54*abs(n.y));
    return float4(c,(mirror?-1.:1.)*distance(eye,s.p));
}
#endif

#ifdef RENDRE
RWTexture2D<float4> outputTex:register(u0);
Texture2D<float4> models:register(t1);
float hash2(float2 p) {
    float3 q=frac(float3(p.xyx)*float3(.1031,.1030,.0973));
    q+=dot(q,q.yzx+33.33);
    return frac((q.x+q.y)*q.z);
}
float stripe(float x,float w,float aa){return saturate((w+aa-abs(x))/(2.*aa));}
float repeatDist(float x){return abs(frac(x+.5)-.5);}
struct Hit{float3 p;uint kind;float t;};
Hit intersectRoom(float3 o,float3 d){
    float3 bounds=lerp(float3(-7,0,-8),float3(7,7,8),step(0,d));
    float3 t=abs(bounds-o)/max(1e-6,abs(d));
    Hit h;h.t=min(t.x,min(t.y,t.z));
    h.p=o+d*h.t;
    h.kind=h.t==t.x?2:(h.t==t.y?(d.y<0?0:3):1);
    return h;
}
float3 gallery(Hit h){
    float3 p=h.p;
    float aa=max(.001,h.t*lens/H);
    if(h.kind==3) return float3(.018,.022,.030);
    if(h.kind==0){
        float3 e=floorIrr(p.xz);
        float2 uv=p.xz*float2(.66666,.66666);
        float grid=stripe(min(repeatDist(uv.x),repeatDist(uv.y)),.001,.62*aa);
        float3 stone=float3(.32,.33,.36)*(.93+.12*hash2(floor(uv)))*(1.-.49*grid);
        float rail=stripe(abs(p.x)-1.04,.008,aa)+.36*stripe(abs(p.x)-1.08,.005,aa);
        stone=lerp(stone,float3(.84,.59,.22),rail);
        float ao=.62+.38*smoothstep(0.,.39,min(7.-abs(p.x),8.-abs(p.z)));
        return stone*((e+(GI?.043:0.))/PI)*ao;
    }
    float u=h.kind==1?p.x:p.z;
    float3 e=h.kind==1?backIrr(p.xy):sideIrr(p);
    float joint=stripe(min(repeatDist(u),repeatDist(p.y)),.0015,aa);
    float flute=.80+.17*cos(u*PI*8.)+.03*cos(u*PI*16.);
    float3 stone=float3(.34,.354,.39)*flute*(1.-joint*.55);
    if(p.y<.122) stone=float3(.071,.064,.055);
    if(p.y<.147 && p.y>.128) stone=float3(.84,.64,.31);
    stone*=.49+.51*smoothstep(0.,.3,p.y);
    return stone*((e+(GI?.095:0.))/PI);
}

float3 fixtures(float3 o, float3 d, float maxT, float3 background, float rough) {
    if(d.y<=0 || o.y+d.y*maxT<2.58) return background;
    float3 halo=0, surface=background;
    float front=maxT;
    float inv=1.0/max(.000001,d.z);
    // Le premier plan potentiellement touché ne dépend que du rayon.
    // Les suspensions sont au-dessus de 2,86 et le halo est borné.
    float lower=max(0.,(2.40-o.y)/max(1e-6,d.y));
    float lowZ=o.z+lower*d.z, highZ=o.z+(maxT+.06)*d.z;
    uint row0=uint(clamp(floor((lowZ-rowZ(0))*(64./10.85)),0.,64.));
    uint row1=uint(clamp(ceil((highZ-rowZ(0))*(64./10.85))+.99,0.,64.));
    [loop] for(uint j=row0;j<row1;j++) {
        float z=rowZ(j), t=(z-o.z)*inv;
        if(t<=0 || t>maxT+.06) continue;
        float x=o.x+t*d.x, y=o.y+t*d.y;
        float fx=x/.203125+31.;
        if(fx< -1. || fx>64.) continue;
        uint key=uint(clamp(2.*fx,0.,125.));
        float4 emitter=light[afficherAddr(key,j)];
        float dx=(fx-float(key>>1)-step(0.,emitter.x))*.203125;
        float2 q=float2(dx,y-abs(emitter.x));
        float present=step(1e-8,emitter.y);
        float width=clamp(t*(.67/H),.00085,.03);
        float perpendicular=abs(q.x)*sqrt(saturate(1-d.x*d.x));
        if(q.y>.08 && perpendicular<.004+width && t<front && rough==0) {
            float alpha=present*(1.-smoothstep(.0008,.003+width,perpendicular));
            surface=lerp(surface,float3(.014,.014,.017),alpha*.77);
            if(alpha>.65) front=t;
        }
        float2 dq=q-float2(0,clamp(q.y,-.072,.072));
        float proj=dot(dq,d.xy);
        float dist2=max(0,dot(dq,dq)-proj*proj);
        if(dist2>.115 || t>=maxT) continue;
        float3 lamp=emitter.yzw;
        float r=rough*min(t,16.);
        float spot=.003/(.003+dist2+r*r);
        halo+=lamp*spot*spot*.89;
        float edge=sqrt(dist2);
        if(edge<.042+width+r && t<front) {
            float cover=present*(1.-smoothstep(.030-width,.037+width+r,edge));
            float3 glass=lamp*(6.+14.*saturate(1-edge*24.))+.019;
            surface=lerp(surface,glass,cover*.0012/(.0012+r*r));
            if(cover>.55) front=t;
        }
    }
    return surface+halo;
}
float3 film(float3 c) {
    return saturate((c*(2.51*c+.03))/(c*(2.43*c+.59)+.14));
}
[numthreads(8,8,1)]
void Rendre(uint3 id:SV_DispatchThreadID) {
    if(id.x>=W || id.y>=H) return;
    float2 ndc=(float2(id.xy)+.5)/float2(W,H)*2-1;
    float3 f=frontVec(),r=rightVec(),up=cross(f,r);
    float3 d=normalize(f+lens*(r*ndc.x*float(W)/H-up*ndc.y));
    Hit h=intersectRoom(eye,d);
    float4 figure=models.Load(int3(id.xy,0));
    float3 c;
    if(figure.w>0 && figure.w<h.t+.01){
        c=figure.rgb;
        h.t=figure.w;
    }else{
        c=gallery(h);
        if(h.kind==0) {
            float3 v=float3(d.x,-d.y,d.z);
            Hit other=intersectRoom(h.p+float3(0,.001,0),v);
            float3 ref=figure.w<0?figure.rgb:fixtures(h.p,v,other.t,gallery(other),.007);
            float fresnel=.044+.255*pow(saturate(1.+d.y),5.);
            c=lerp(c,ref,fresnel);
        }
    }
    c=fixtures(eye,d,h.t,c,0.);
    c*=.79-.123*dot(ndc,ndc);
    outputTex[id.xy]=float4(pow(film(max(0.,c)),1./2.2),1.);
}
#endif
