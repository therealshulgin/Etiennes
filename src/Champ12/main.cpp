#include "renderer.h"
#include "live.h"
#include <iostream>
#include <fstream>
#include <cmath>
#include <string>
#include <algorithm>
#include <stdexcept>
#include <iomanip>
#include <objbase.h>
using namespace champ;
namespace fs=std::filesystem;
static void valid(bool b,const char* msg){if(!b)throw std::runtime_error(msg);}
int wmain(int argc,wchar_t**argv) try{
    Params p{3840,2160,4096,24};
    unsigned features=Optimized,depth=1,frames=140,warm=64,hidden=0;
    bool show=argc==1,debug=false,vsync=true;
#ifdef CHAMP_STUDIO
    bool fixedFeatures=false,fixedTime=false;
#endif
    double step=0;
    fs::path png,csv;
    for(int i=1;i<argc;++i){
        std::wstring arg=argv[i];
        auto text=[&](){valid(++i<argc,"Missing value");return std::wstring(argv[i]);};
        auto real=[&](double lo,double hi){
            auto s=text();size_t k=0;double x=std::stod(s,&k);valid(k==s.size()&&x>=lo&&x<=hi,"Number out of range");return x;
        };
        auto integer=[&](unsigned lo,unsigned hi){double x=real(lo,hi);valid(x==floor(x),"Expected integer");return unsigned(x);};
        if(arg==L"--live")show=true;
        else if(arg==L"--bench")show=false;
        else if(arg==L"--width")p.w=integer(16,8192);
        else if(arg==L"--height")p.h=integer(16,8192);
        else if(arg==L"--lights")p.m=integer(1,4096);
#ifdef CHAMP_STUDIO
        else if(arg==L"--time"){p.temps=float(real(0,60));fixedTime=true;}
        else if(arg==L"--features"){features=integer(0,63);fixedFeatures=true;}
        else if(arg==L"--cinema"){features=Optimized|Cinema;fixedFeatures=true;}
        else if(arg==L"--studio"){features=Optimized;fixedFeatures=true;}
#else
        else if(arg==L"--time")p.temps=float(real(0,32));
        else if(arg==L"--features")features=integer(0,15);
#endif
        else if(arg==L"--step")step=real(0,32);
        else if(arg==L"--frames")frames=integer(1,100000);
        else if(arg==L"--warmup")warm=integer(0,10000);
        else if(arg==L"--depth")depth=integer(1,3);
        else if(arg==L"--hidden-test"){hidden=integer(1,1000);show=true;}
        else if(arg==L"--individual")p.reference=1;
        else if(arg==L"--no-shadows")p.ombresOff=1;
        else if(arg==L"--no-gi")p.indirect=0;
        else if(arg==L"--debug")debug=true;
        else if(arg==L"--unlocked")vsync=false;
        else if(arg==L"--png")png=text();
        else if(arg==L"--csv")csv=text();
        else if(arg==L"--help"){
#ifdef CHAMP_STUDIO
            std::cout<<"Champ Studio --cinema (60 s) | --studio (32 s) | --features 4 (standard)\n"
                       " mask bits: 16 detailed floor with index, 32 cinema. Cinema time 0..60.\n";
#endif
            std::cout<<"Champ12 [--live | --bench] [--features MASK] [--lights 1..4096] [--width W --height H]\n"
                       " [--time 0..32] [--individual] [--no-shadows] [--no-gi] [--debug]\n"
                       " Bench: [--depth 1..3] [--warmup N] [--frames N] [--step seconds] [--csv samples.csv] [--png last.png]\n"
                       " Live: [--unlocked] [--hidden-test N]   |   mask bits: 1 wave 2 lighting 4 indexed 8 lean. 0 baseline.\n";return 0;
        }else throw std::runtime_error("Unknown flag. Use --help");
    }
#ifdef CHAMP_STUDIO
    if(show && !fixedFeatures)features=Optimized|Cinema;
    if((features&Cinema)&&!fixedTime)p.temps=0.f;
#endif
    valid(!show || (png.empty()&&csv.empty()),"Choose --bench for file output");
    valid((png.empty()||!fs::exists(png))&&(csv.empty()||!fs::exists(csv))&&(csv.empty()||csv!=png),"Choose fresh output paths");
    valid(SUCCEEDED(CoInitializeEx(nullptr,COINIT_MULTITHREADED)),"COM initialization");
    struct Cleanup{~Cleanup(){CoUninitialize();}} cleanup;
    if(show)return live(p,features,debug,vsync,hidden);
    std::cout<<"Champ12 mask="<<features<<" depth="<<depth<<" lights="<<p.m<<" individual="<<p.reference<<" shadows="<<!p.ombresOff
             <<" gi="<<p.indirect<<" warmup="<<warm<<" frames="<<frames<<" time="<<p.temps<<" step="<<step<<"\n";
    Renderer r(p,nullptr,debug);
    if(warm)r.measure(p,features,warm,depth,step);
    auto b=r.measure(p,features,frames,depth,step);
    if(!png.empty())r.save(png);
    r.validate();
    std::ofstream out;
    if(!csv.empty()){
        out.open(csv);valid(bool(out),"Cannot create CSV");
        out<<"frame,frequency_hz,t0,t1,t2,t3,t4,qpc_hz,submit_start,submit_end,batch_start,batch_end\n";
    }
    std::vector<double> all;
    for(unsigned i=0;i<frames;++i){
        auto& row=b.rows[i];
        if(!csv.empty()){
            out<<i<<","<<b.frequency;
            for(auto t:row.ticks)out<<","<<t;
            out<<","<<b.qpc<<","<<row.submitBegin<<","<<row.submitEnd<<","<<b.start<<","<<b.end<<"\n";
        }
        all.push_back(1000.*double(row.ticks[4]-row.ticks[0])/double(b.frequency));
    }
    if(!csv.empty()){out.close();valid(bool(out),"Could not finish CSV");}
    std::sort(all.begin(),all.end());
    std::cout<<std::fixed<<std::setprecision(4)<<"median_gpu_ms="<<.5*(all[frames/2]+all[(frames-1)/2])
             <<" offscreen_fps="<<frames*double(b.qpc)/double(b.end-b.start)<<"\n";
    return 0;
}catch(const std::exception& e){std::cerr<<"Champ12: "<<e.what()<<"\n";return 1;}
