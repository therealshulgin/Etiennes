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
    // Diffuse quadrature over eight floor and six wall patches.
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
