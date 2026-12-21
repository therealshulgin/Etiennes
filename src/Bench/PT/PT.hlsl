// Défilé • transport stochastique 1 échantillon caméra / pixel / image.
// Contrat entre PT.cpp et les deux noyaux Compute Shader 6.5.
cbuffer Param : register(b0) {
    uint W, H, frameId, countLights;
    uint finalW, finalH, bounces, countAccum;
    float jitterX, jitterY; uint guides, seed;
}
static const float PI=3.14159265359;
static const float3 eye=float3(0,2.05,-7.77);
static const float3 aim=float3(0,2.38,1.4);
static const float lens=.445;
struct Vertex { float3 pos; float3 n; };
struct Lamp { float3 p; float pdf; float3 power; float threshold; uint aliasIndex; };
RaytracingAccelerationStructure world:register(t0);
StructuredBuffer<Vertex> models:register(t1);
StructuredBuffer<uint> indices:register(t2);
StructuredBuffer<Lamp> sources:register(t3);
StructuredBuffer<float4> fixturesTable:register(t4);
Texture2D<float4> hdr:register(t5);
RWTexture2D<float4> color:register(u0);
RWTexture2D<float4> diffuse:register(u1);
RWTexture2D<float4> specular:register(u2);
RWTexture2D<float4> normals:register(u3);
RWTexture2D<float> depth:register(u4);
RWTexture2D<float2> motion:register(u5);
RWTexture2D<float> hitDistance:register(u6);
RWTexture2D<float4> meanColor:register(u7);
RWTexture2D<float4> image:register(u8);

// Point d'impact le plus proche, triangles DXR et six plans de la salle.
struct Hit {float3 p; uint kind; float t; float3 n,ng;};
Hit intersect(float3 o,float3 d) {
    float3 bounds=lerp(float3(-7,0,-8),float3(7,7,8),step(0,d));
    float3 t=abs(bounds-o)/max(1e-6,abs(d));
    Hit h;
    h.t=min(t.x,min(t.y,t.z));
    h.kind=h.t==t.x?2:(h.t==t.y?(d.y<0?0:3):1);
    h.n=h.kind==2?float3(-sign(d.x),0,0):
        (h.kind==1?float3(0,0,-sign(d.z)):float3(0,-sign(d.y),0));
    h.ng=h.n;
    RayDesc ray={o,.0001,d,max(.0001,h.t)};
    RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> rq;
    rq.TraceRayInline(world,0,255,ray);
    while(rq.Proceed()) {}
    if(rq.CommittedStatus()==COMMITTED_TRIANGLE_HIT) {
        uint j=rq.CommittedPrimitiveIndex()*3;
        float2 uv=rq.CommittedTriangleBarycentrics();
        Vertex a=models[indices[j]],b=models[indices[j+1]],c=models[indices[j+2]];
        h.kind=4;h.t=rq.CommittedRayT();
        float3 ng=normalize(cross(b.pos-a.pos,c.pos-a.pos));
        h.ng=dot(ng,d)>0?-ng:ng;
        h.n=normalize(a.n*(1.-uv.x-uv.y)+b.n*uv.x+c.n*uv.y);
        if(dot(h.n,h.ng)<0) h.n=-h.n;
    }
    h.p=o+d*h.t;
    return h;
}
bool blocked(float3 o,float3 d,float distanceToLight) {
    RayDesc r={o,.0001,d,distanceToLight-.0002};
    RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> rq;
    rq.TraceRayInline(world,0,255,r);
    while(rq.Proceed()) {}
    return rq.CommittedStatus()==COMMITTED_TRIANGLE_HIT;
}
float3 origin(Hit h){return h.p+h.ng*.00028;}
float rowZ(uint row){return -3.60+(.5*row+.5)*(10.85/32.);}
float hash2(float2 p) {
    float3 q=frac(float3(p.xyx)*float3(.1031,.1030,.0973));
    q+=dot(q,q.yzx+33.33);
    return frac((q.x+q.y)*q.z);
}
float stripe(float x,float w,float aa){return saturate((w+aa-abs(x))/(2.*aa));}
float repeatDist(float x){return abs(frac(x+.5)-.5);}
float3 albedo(Hit h){
    float3 p=h.p;
    float aa=max(.001,h.t*lens/H);
    if(h.kind==3) return 0;
    if(h.kind==4) return .79*(.61+.39*smoothstep(0.,.15,p.y));
    if(h.kind==0){
        float2 uv=p.xz*float2(.66666,.66666);
        float grid=stripe(min(repeatDist(uv.x),repeatDist(uv.y)),.001,.62*aa);
        float3 stone=float3(.32,.33,.36)*(.93+.12*hash2(floor(uv)))*(1.-.49*grid);
        float rail=stripe(abs(p.x)-1.04,.008,aa)+.36*stripe(abs(p.x)-1.08,.005,aa);
        stone=lerp(stone,float3(.84,.59,.22),rail);
        float ao=.62+.38*smoothstep(0.,.39,min(7.-abs(p.x),8.-abs(p.z)));
        return stone*ao;
    }
    float u=h.kind==1?p.x:p.z;
    float joint=stripe(min(repeatDist(u),repeatDist(p.y)),.0015,aa);
    float flute=.80+.17*cos(u*PI*8.)+.03*cos(u*PI*16.);
    float3 stone=float3(.34,.354,.39)*flute*(1.-joint*.55);
    if(p.y<.122) stone=float3(.071,.064,.055);
    if(p.y<.147 && p.y>.128) stone=float3(.84,.64,.31);
    stone*=.49+.51*smoothstep(0.,.3,p.y);
    return stone;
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
        float4 emitter=fixturesTable[j*128+key];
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

// Tirages indépendants par chemin, suite PCG et permutation en sortie.
float random01(inout uint state) {
    state=state*747796405u+2891336453u;
    uint v=((state>>((state>>28u)+4u))^state)*277803737u;
    return ((v^(v>>22u))>>8u)*(1./16777216.);
}
float3 cosineDirection(float3 n,inout uint rng) {
    float u=random01(rng);
    float phi=2.*PI*random01(rng);
    float3 x=normalize(cross(abs(n.y)<.98?float3(0,1,0):float3(1,0,0),n));
    return x*(sqrt(u)*cos(phi))+cross(n,x)*(sqrt(u)*sin(phi))+n*sqrt(1.-u);
}
float3 direct(Hit h,float3 v,float3 base,inout uint rng) {
    // Une source ponctuelle par sommet, alias pondéré en luminance.
    float z=random01(rng)*countLights;
    uint cell=min(uint(z),countLights-1);
    Lamp a=sources[cell];
    if(frac(z)>=a.threshold) a=sources[a.aliasIndex];
    float3 delta=a.p-h.p;
    float dist2=max(.001,dot(delta,delta));
    float3 l=delta*rsqrt(dist2);
    float c=dot(h.n,l);
    if(c<=0 || dot(h.ng,l)<=0) return 0;
    float3 o=origin(h),toLight=a.p-o;
    if(blocked(o,normalize(toLight),length(toLight))) return 0;
    float nh=saturate(dot(h.n,normalize(l+v)));
    float width=h.kind==4?.051:.008;
    float den=1.-nh*nh*(1.-width);
    float spec=.00318*width/(den*den*max(.12,dot(h.n,v)*c));
    return base*a.power*(c*(1./PI+spec)/(dist2*a.pdf));
}
float3 emissive(Hit h,float3 v) {
    if(h.kind==3) return float3(.018,.022,.030);
    if(h.kind==4) return pow(1.-saturate(dot(h.n,v)),4.)*.036*float3(.78,.89,1.)*(.46+.54*abs(h.n.y));
    return 0;
}
float3 pathRadiance(Hit h,float3 d,inout uint rng) {
    float3 result=0, throughput=1;
    // Un tirage de direction cosinus par rebond diffus. Le facteur cos/PI
    // de la BRDF se simplifie avec la densité de cette direction.
    [loop] for(uint j=0;j<=bounces;j++){
        float3 base=albedo(h);
        result+=throughput*emissive(h,-d);
        if(h.kind==3) break;
        result+=throughput*direct(h,-d,base,rng);
        if(j>=bounces) break;
        d=cosineDirection(h.n,rng);
        if(dot(h.ng,d)<=0) break;
        throughput*=base;
        h=intersect(origin(h),d);
    }
    return result;
}
[numthreads(8,8,1)]
void Trace(uint3 id:SV_DispatchThreadID) {
    if(id.x>=W || id.y>=H) return;
    uint2 xy=id.xy;
    uint rng=(xy.y*W+xy.x)*0x9e3779b9u+frameId*0x85ebca6bu+seed;
    random01(rng);
    float2 ndc=(float2(xy)+.5+float2(jitterX,jitterY))/float2(W,H)*2-1;
    float3 f=normalize(aim-eye),right=normalize(cross(float3(0,1,0),f)),up=cross(f,right);
    float3 d=normalize(f+lens*(right*ndc.x*float(W)/H-up*ndc.y));
    Hit h=intersect(eye,d);
    float3 c=pathRadiance(h,d,rng);
    // Branche miroir du sol, séparée du chemin diffus comme dans Défilé.
    // Les autres surfaces ne demandent la distance spéculaire que pour RR.
    float tSpec=0;
    float fresnel=.044+.255*pow(saturate(1.+d.y),5.);
    if(h.kind==0 || guides) {
        float3 r=reflect(d,h.n);
        Hit other=intersect(origin(h),r);
        tSpec=other.t;
        if(h.kind==0) {
            float3 reflected=emissive(other,-r);
            if(other.kind!=3) reflected+=direct(other,-r,albedo(other),rng);
            reflected=fixtures(h.p,r,other.t,reflected,.007);
            c=lerp(c,reflected,fresnel);
        }
    }
    c=fixtures(eye,d,h.t,c,0.);
    if(guides) {
        float3 alb=albedo(h);
        diffuse[xy]=float4(alb*(h.kind==0?1.-fresnel:1.),1);
        specular[xy]=float4(h.kind==0?fresnel.xxx:.04*alb,1);
        normals[xy]=float4(h.n,h.kind==0?.095:(h.kind==4?.475:.299));
        depth[xy]=h.t*dot(d,f);
        motion[xy]=float2(0,0);
        hitDistance[xy]=tSpec;
    }
    if(countAccum!=0) {
        float3 old=countAccum>1 ? meanColor[xy].xyz : 0.;
        c=old+(c-old)/countAccum;
        meanColor[xy]=float4(c,1);
    }
    color[xy]=float4(clamp(c,0.,65000.),1);
}
[numthreads(8,8,1)]
void Film(uint3 id:SV_DispatchThreadID) {
    if(id.x>=finalW || id.y>=finalH) return;
    float2 ndc=(float2(id.xy)+.5)/float2(finalW,finalH)*2-1;
    float3 c=hdr.Load(int3(id.xy,0)).xyz;
    c*=.79-.123*dot(ndc,ndc);
    image[id.xy]=float4(pow(film(max(0.,c)),1./2.2),1.);
}
