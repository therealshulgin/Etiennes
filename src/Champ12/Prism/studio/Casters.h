#pragma once
#include "../scene.h"
#include <array>
namespace champ::scene {
// The 8 dominant lamps stay on vertical rails. Light heights are bounded
// over the entire continuous cycle, including Classic and Cinema.
struct Rail {
    float x,z,low,high;
    explicit Rail(unsigned cell) {
        x=(int(cell%64)-31)*.203125f;
        z=-3.60f+(.5f*(cell/64)+.5f)*(10.85f/32.f);
        double lo=7,hi=0;
        for(int i=0;i<256;++i) {
            double a=6.283185307179586*i/256;
            double y=4.26+.89*sin(.76*x+.51*z+3.50+a)+.75*sin(.66*z-.52*x-2.10-a+.27*sin(a))
                        +.31*cos(1.75*x+.76*z+2.85+a+.19*sin(2*a));
            y=std::max(y,2.86)+pow(std::max(0.,.16-std::abs(y-2.86)),2.)/.64;
            lo=std::min(lo,y);hi=std::max(hi,y);
        }
        // |dy/dtheta| <= .89+.75*1.27+.31*1.38. Rounding guard > .020 m.
        low=float(lo-.05);high=float(hi+.05);
    }
};
struct CasterRanges {
    struct Batch {unsigned start,count;int base;};
    using Range=std::vector<Batch>;
    std::array<Range,8> floor{},atlas{};
    std::array<std::array<Range,8>,3> walls{};
    static void append(Range& part,std::vector<uint16_t>& all,unsigned i,unsigned j,unsigned l){
        const unsigned low=std::min({i,j,l}),high=std::max({i,j,l});
        if(part.empty()||low<unsigned(part.back().base)||high-unsigned(part.back().base)>65535){
            if(high-low>65535)throw std::runtime_error("Caster triangle exceeds 16-bit window");
            const unsigned start=std::max(low-low%8192,high>65535?high-65535:0u);
            part.push_back({unsigned(all.size()),0,int(start)});
        }
        auto& draw=part.back();
        all.push_back(uint16_t(i-draw.base));all.push_back(uint16_t(j-draw.base));all.push_back(uint16_t(l-draw.base));
        draw.count+=3;
    }
    void addWalls(std::vector<uint16_t>& all,const Maillage& shape){
        const auto& ix=shape.indices;
        const auto& v=shape.sommets;
        auto ranks=grille();
        std::vector<unsigned> clip(v.size());
        for(unsigned surface=1;surface<=3;++surface)for(unsigned i=0;i<8;++i){
            Rail rail(ranks[i].cellule);
            float ld=surface==1?8-rail.z:surface==2?7+rail.x:7-rail.x;
            for(unsigned k=0;k<v.size();++k){
                const auto& p=v[k];
                float vd=surface==1?8-p.z:surface==2?7+p.x:7-p.x;
                float den=ld-vd;
                float u=surface==1?p.x*ld-rail.x*vd:p.z*ld-rail.z*vd;
                float range=(surface==1?7.f:8.f)*den+.03f;
                unsigned mask=0;
                if(den<-.02f)mask|=1;
                if(u>range)mask|=2;
                if(u< -range)mask|=4;
                if(p.y*ld-rail.low*vd<-.03f)mask|=8;
                clip[k]=mask;
            }
            auto& target=walls[surface-1][i];
            for(size_t t=0;t<ix.size();t+=3){
                unsigned a=ix[t],b=ix[t+1],c=ix[t+2];
                if(!(clip[a]&clip[b]&clip[c]))append(target,all,a,b,c);
            }
        }
    }
    unsigned planar=0;
    std::vector<uint16_t> build(const Maillage& shape,unsigned width,unsigned height) {
        float aspect=float(width)/height;
        std::vector<uint16_t> all;
        // The determinant in pixel space for the ground is proportional
        // to the signed volume at the lamp times lamp height. Bound the
        // perturbation of both projected edges under rasterizer snapping.
        const float pixelScale=height/(2*.445f);
        const float delta=.0035f+.00000025f*std::max(width,height);
        struct P {float x,y,w;};
        struct Bound {P q[3];};
        std::vector<Bound> bounds(shape.sommets.size());
        auto ranks=grille();
        const auto& ix=shape.indices;
        const auto& v=shape.sommets;
        std::vector<uint32_t> flags(v.size()),outdoors(v.size());
        for(int mode=0;mode<2;++mode){
            for(unsigned k=0;k<8;++k){
                Rail lamp(ranks[k].cellule);
                auto& part=(mode?atlas:floor)[k];
                part.clear();
                if(!mode){
                    for(unsigned i=0;i<v.size();++i){
                        const auto& p=v[i];unsigned reject=~0u;
                        outdoors[i]=0;Bound bound{};
                        unsigned sample=0;
                        for(float y:{lamp.low,(lamp.low+lamp.high)*.5f,lamp.high}){
                            float den=y-p.y,x=p.x*y-lamp.x*p.y,z=p.z*y-lamp.z*p.y;
                            float dz=z+7.77f*den, dy=-2.05f*den;
                            const float inv=1.f/std::sqrt(9.17f*9.17f+.33f*.33f);
                            float forward=(9.17f*inv)*dz+(.33f*inv)*dy;
                            float up=(9.17f*inv)*dy-(.33f*inv)*dz;
                            bound.q[sample++]={x,up,forward};
                            float halfHeight=forward*.445f+.04f;
                            if(fabsf(x)>7*den-.02f || fabsf(z)>8*den-.02f)outdoors[i]=1;
                            unsigned mask=0;
                            if(x>7*den+.04f)mask|=1;
                            if(x< -7*den-.04f)mask|=2;
                            if(z>8*den+.04f)mask|=4;
                            if(x>aspect*halfHeight)mask|=8;
                            if(x< -aspect*halfHeight)mask|=16;
                            if(up< -halfHeight)mask|=32;
                            reject&=mask;
                        }
                        flags[i]=reject; bounds[i]=bound;
                    }
                }
                for(size_t t=0;t<ix.size();t+=3){
                    unsigned i=ix[t],j=ix[t+1],l=ix[t+2];
                    if(!mode&&(flags[i]&flags[j]&flags[l]))continue;
                    const auto &a=v[i],&b=v[j],&c=v[l];
                    float bx=b.x-a.x,by=b.y-a.y,bz=b.z-a.z;
                    float cx=c.x-a.x,cy=c.y-a.y,cz=c.z-a.z;
                    float nx=by*cz-bz*cy,ny=bz*cx-bx*cz,nz=bx*cy-by*cx;
                    float dist=nx*(lamp.x-a.x)+ny*((ny>0?lamp.high:lamp.low)-a.y)+nz*(lamp.z-a.z);
                    float b2=bx*bx+by*by+bz*bz,c2=cx*cx+cy*cy+cz*cz;
                    const bool safe=mode || !(outdoors[i]|outdoors[j]|outdoors[l]);
                    if(dist<0 && safe){
                        if(mode){
                            const float r=std::sqrt(std::max(b2,c2));
                            float x=a.x-lamp.x,y=lamp.high-a.y,z=a.z-lamp.z;
                            float wm=std::sqrt(x*x+y*y+z*z)+y+2*r;
                            const float snap=.006f/501.76f;
                            const float guard=r*r*r + 5.657f*snap*r*wm*wm+8*snap*snap*wm*wm*wm;
                            if(dist < -guard)continue;
                        }else{
                            const auto& A=bounds[i];const auto& B=bounds[j];const auto& C=bounds[l];
                            // For a projected triangle the determinant times Wa Wb Wc
                            // is affine in height times the lamp height. Bound each
                            // quadratic edge numerator by its Bernstein coefficients.
                            auto cross=[](const P& u,const P& v){
                                return std::abs(u.x*v.w-u.w*v.x)+std::abs(u.y*v.w-u.w*v.y);
                            };
                            bool remove=true;
                            for(int r=0;r<2;++r){
                                const P& a0=A.q[r];const P& a1=A.q[r+1];
                                const P& b0=B.q[r];const P& b1=B.q[r+1];
                                const P& c0=C.q[r];const P& c1=C.q[r+1];
                                if(std::min({a0.w,a1.w,b0.w,b1.w,c0.w,c1.w})<.05f){remove=false;break;}
                                auto upper=[&](const P& u,const P& v){
                                    const float nx0=a0.x*v.w-a0.w*v.x+a1.x*u.w-a1.w*u.x;
                                    const float ny0=a0.y*v.w-a0.w*v.y+a1.y*u.w-a1.w*u.y;
                                    return std::max({cross(a0,u),cross(a1,v),.5f*(std::abs(nx0)+std::abs(ny0))})+.001f;
                                };
                                float wa=std::max(a0.w,a1.w),wb=std::max(b0.w,b1.w),wc=std::max(c0.w,c1.w);
                                float err=2*delta*pixelScale*(upper(b0,b1)*wc+upper(c0,c1)*wb)
                                         +8*delta*delta*wa*wb*wc;
                                float y0=r?(lamp.low+lamp.high)*.5f:lamp.low;
                                float y1=r?lamp.high:(lamp.low+lamp.high)*.5f;
                                float farFace=nx*(lamp.x-a.x)+ny*((ny>0?y1:y0)-a.y)+nz*(lamp.z-a.z);
                                if(-farFace*2.05f*y0*pixelScale*pixelScale<=err){remove=false;break;}
                            }
                            if(remove)continue;
                        }
                    }
                    append(part,all,i,j,l);
                }
            }
            if(!mode)planar=unsigned(all.size());
        }
        return all;
    }
};
}
