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
#ifdef CHAMP_DETAIL
#include "../studio/Floor.hlsli"
#endif
float3 gallery(Hit h,uint2 px,bool secondary){
    float3 p=h.p;
    float roomFill=1.;
#ifdef CHAMP_DETAIL
    if((uniformPower&4)!=0) roomFill=lerp(.045,1.,smoothstep(.07,.985,.5-.5*cos(time*(2.*PI/60.))));
#endif
    float aa=max(.001,h.t*lens/H);
    if(h.kind==3) return float3(.018,.022,.030);
    if(h.kind==0){
#ifdef CHAMP_DETAIL
        float3 e=detailedLight(p,px,0);
#else
        float3 e=floorIrr(p.xz);
#endif
        float2 uv=p.xz*float2(.66666,.66666);
        float grid=stripe(min(repeatDist(uv.x),repeatDist(uv.y)),.001,.62*aa);
        float3 stone=float3(.32,.33,.36)*(.93+.12*hash2(floor(uv)))*(1.-.49*grid);
        float rail=stripe(abs(p.x)-1.04,.008,aa)+.36*stripe(abs(p.x)-1.08,.005,aa);
        stone=lerp(stone,float3(.84,.59,.22),rail);
        float ao=.62+.38*smoothstep(0.,.39,min(7.-abs(p.x),8.-abs(p.z)));
        return stone*((e+(GI?.043*roomFill:0.))/PI)*ao;
    }
    float u=h.kind==1?p.x:p.z;
    float3 e=h.kind==1?backIrr(p.xy):sideIrr(p);
#ifdef CHAMP_DETAIL
    if(!secondary)e=detailedLight(p,px,h.kind);
#endif
    float joint=stripe(min(repeatDist(u),repeatDist(p.y)),.0015,aa);
    float flute=.80+.17*cos(u*PI*8.)+.03*cos(u*PI*16.);
    float3 stone=float3(.34,.354,.39)*flute*(1.-joint*.55);
    if(p.y<.122) stone=float3(.071,.064,.055);
    if(p.y<.147 && p.y>.128) stone=float3(.84,.64,.31);
    stone*=.49+.51*smoothstep(0.,.3,p.y);
    return stone*((e+(GI?.095*roomFill:0.))/PI);
}

#ifdef CHAMP_FAST
uint2 candidateRows(float3 d,bool reflected,uint row0,uint row1) {
    uint2 lo=uint2(rowsFrom(int(row0)),rowsFrom(int(row0)-32));
    uint2 hi=uint2(rowsFrom(int(row1)),rowsFrom(int(row1)-32));
    uint2 mask=lo^hi;
    float2 slope=d.xy/max(d.z,.000001);
    float2 bin=(slope+float2(1.,0.))*float2(512.,64.);
    if(d.z>=.000001 && all(bin>=0) && all(bin<float2(1024,32))){
        uint4 visible=asuint(light[coneAddr(uint(bin.x),uint(bin.y))]);
        mask&=reflected ? visible.zw : visible.xy;
    }
    return mask;
}
#endif

float3 fixtures(float3 o, float3 d, float maxT, float3 background, float rough) {
    if(d.y<=0 || o.y+d.y*maxT<2.58) return background;
    float3 halo=0, surface=background;
    float front=maxT;
    float inv=1.0/max(.000001,d.z);
    // The earliest possible fixture row depends only on the ray.
    // Fixtures are above 2.86 m and their halos have finite support.
    float lower=max(0.,(2.40-o.y)/max(1e-6,d.y));
    float lowZ=o.z+lower*d.z, highZ=o.z+(maxT+.06)*d.z;
    uint row0=uint(clamp(floor((lowZ-rowZ(0))*(64./10.85)),0.,64.));
    uint row1=uint(clamp(ceil((highZ-rowZ(0))*(64./10.85))+.99,0.,64.));
#if defined(CHAMP_LEAN)
    // Broad-phase support test for the independent no-cache permutation.
    float verticalLimit=.074+.34*sqrt(1.+d.y*d.y*inv*inv);
#endif
#if defined(CHAMP_FAST)
    // Ascending order preserves surface compositing and halo accumulation.
    uint2 rows=candidateRows(d,rough>0.,row0,row1);
    [loop] while(any(rows)){
        bool low=rows.x!=0;
        uint word=low?rows.x:rows.y;
        uint j=firstbitlow(word)+(low?0:32);
        rows&=rows-uint2(low,!low);
#else
    [loop] for(uint j=row0;j<row1;j++) {
#endif
        float z=rowZ(j), t=(z-o.z)*inv;
#if defined(CHAMP_FAST) || defined(CHAMP_LEAN)
        // front starts at maxT and only decreases. A later wire cannot
        // pass its front test and a halo is clipped at maxT.
        if(t<=0 || t>=maxT) continue;
#else
        if(t<=0 || t>maxT+.06) continue;
#endif
        float x=o.x+t*d.x, y=o.y+t*d.y;
        float fx=x/.203125+31.;
        if(fx< -1. || fx>64.) continue;
        uint key=uint(clamp(2.*fx,0.,125.));
        float4 emitter=light[afficherAddr(key,j)];
#if defined(CHAMP_FAST) || defined(CHAMP_LEAN)
        // Every enabled colour has a strictly positive red component.
        if(emitter.y==0.) continue;
#endif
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
#if defined(CHAMP_LEAN)
        if(abs(q.y)>verticalLimit) continue;
#endif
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
#ifdef CHAMP_DETAIL
    preparePCF(id.xy);
#endif
    if(id.x>=W || id.y>=H) return;
    float2 ndc=(float2(id.xy)+.5)/float2(W,H)*2-1;
    float3 f=frontVec(),r=rightVec(),up=cross(f,r);
    float3 d=normalize(f+lens*(r*ndc.x*float(W)/H-up*ndc.y));
    Hit h=intersectRoom(eye,d);
    float4 figure=models.Load(int3(id.xy,0));
    float3 c;
#ifdef CHAMP_DETAIL
    // Resolve only boundary pixels. Keep exact RGB in fully covered interiors.
    uint hits=countbits(floorMask.Load(int3(id.x,id.y+H,0)));
    float cover=hits*.125;
    float4 foreground=figure;
    [branch] if(hits!=0 && foreground.w<=0){
        [unroll] for(int k=0;k<8;k++){
            const int2 neighbors[8]={int2(0,-1),int2(-1,0),int2(1,0),int2(0,1),int2(-1,-1),int2(-1,1),int2(1,-1),int2(1,1)};
            float4 candidate=models.Load(int3(int2(id.xy)+neighbors[k],0));
            if(foreground.w<=0 && candidate.w>0)foreground=candidate;
        }
        if(foreground.w<=0)cover=0.;
    }
    if(cover<1. && figure.w>0)figure=0.;
#endif
    if(figure.w>0 && figure.w<h.t+.01){
        c=figure.rgb;
        h.t=figure.w;
    }else{
        c=gallery(h,id.xy,false);
        if(h.kind==0) {
#if defined(CHAMP_FAST) || defined(CHAMP_LEAN)
            float3 ref=figure.rgb;
            [branch] if(figure.w>=0){
                float3 v=float3(d.x,-d.y,d.z);
                Hit other=intersectRoom(h.p+float3(0,.001,0),v);
                ref=fixtures(h.p,v,other.t,gallery(other,id.xy,true),.007);
            }
#else
            float3 v=float3(d.x,-d.y,d.z);
            Hit other=intersectRoom(h.p+float3(0,.001,0),v);
            float3 ref=figure.w<0?figure.rgb:fixtures(h.p,v,other.t,gallery(other,id.xy,true),.007);
#endif
            float fresnel=.044+.255*pow(saturate(1.+d.y),5.);
            c=lerp(c,ref,fresnel);
        }
    }
#ifdef CHAMP_DETAIL
    if(cover>0.)c=lerp(c,foreground.rgb,cover);
#endif
    c=fixtures(eye,d,h.t,c,0.);
    c*=.79-.123*dot(ndc,ndc);
    outputTex[id.xy]=float4(pow(film(max(0.,c)),1./2.2),1.);
}
#endif
