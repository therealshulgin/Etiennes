#include "paired.h"
#include <objbase.h>
#include <algorithm>
#include <cstdio>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>

namespace fs=std::filesystem;
namespace {
using namespace paired;
struct Options {
    Path a,b,output;
    unsigned lights=0,rest=0;
    bool studioMode=false,plan=false,check=false;
};
Options parse(int argc,wchar_t** argv) {
    std::array<wchar_t,32768> module{};
    DWORD n=GetModuleFileNameW(nullptr,module.data(),DWORD(module.size()));
    require(n && n<module.size(),"Cannot locate Paired.exe");
    const Path root=Path(module.data()).parent_path().parent_path().parent_path();
    Options o;
    o.a=root/L"Prism/studio/bin";
    for (int i=1;i<argc;++i) {
        std::wstring arg=argv[i];
        auto value=[&](){
            require(++i<argc && *argv[i],"Missing argument");
            return std::wstring(argv[i]);
        };
        auto number=[&](unsigned low,unsigned high){
            auto text=value();
            require(text.find_first_not_of(L"0123456789")==std::wstring::npos,"Expected unsigned integer");
            auto k=std::stoul(text);
            require(low<=k && k<=high,"Argument out of range");
            return unsigned(k);
        };
        if (arg==L"--lights") o.lights=number(1,4096);
        else if (arg==L"--rest-ms") o.rest=number(0,60000);
        else if (arg==L"--studio") o.studioMode=true;
        else if (arg==L"--prism-dir") o.a=value();
        else if (arg==L"--control-dir") o.b=value();
        else if (arg==L"--csv") o.output=value();
        else if (arg==L"--plan") o.plan=true;
        else if (arg==L"--check") o.check=true;
        else throw std::runtime_error("Unknown flag. Use --help.");
    }
    if (o.b.empty()) o.b=o.studioMode ? root/L"studio/bin" : root.parent_path()/L"Bench/PT";
    require(o.plan||o.check||(!o.output.empty() && o.lights),"Specify --lights and a fresh --csv");
    return o;
}

void checkInputs(Options& o) {
    o.a=fs::canonical(o.a); o.b=fs::canonical(o.b);
    require(!fs::equivalent(o.a,o.b),"Select separate engine directories");
    auto present=[](const Path& p){ require(fs::is_regular_file(p)&&fs::file_size(p)>0,"Missing asset"); };
    auto studio=[&](const Path& root){
        for (auto file : {"placement.txt","pose0.bin","pose1.bin","pose2.bin","pose3.bin",
                          "ombre0.bin","ombre1.bin","ombre2.bin","ombre3.bin",
                          "shaders/DetailDirect.cso","shaders/DetailFilm.cso","shaders/DetailOmbre.cso"})
            present(root/file);
    };
    studio(o.a);
    present(o.a/"shaders/CompactDirect.cso");
    if (o.studioMode) studio(o.b);
    else {
        present(o.b/"Trace.cso"); present(o.b/"Film.cso");
        present(o.b.parent_path()/"scene/defile.obj");
        present(o.b.parent_path()/"scene/lights.csv");
    }
}

struct Job {
    unsigned pair,pos,first,count;
    bool b;
    const char* order;
};
Job job(unsigned p,unsigned pos,bool warming=false) {
    // A=Prism, B=control. Every four pairs give ABBA BAAB.
    bool reverse=(p%4==1 || p%4==2);
    const unsigned start=p*span;
    return {p+1,pos+1,start+(warming?frames:0),warming?std::min(span,warm-start):span,
            reverse!=(pos==1),reverse?"BA":"AB"};
}
const char* method(const Options& o,const Job& j) {
    return !j.b?"prism":o.studioMode?"studio":"pt";
}
constexpr char header[]=
    "method,pair,lights,order,position,block,frame,block_frame,width,height,time,mask,depth,seed,rest_ms,"
    "frequency_hz,t0,t1,t2,t3,t4,qpc_hz,batch_start,batch_end,gpu_ms,field_ms,lighting_ms,models_ms,"
    "resolve_ms,trace_ms,rr_ms,film_ms\n";

struct Audit {
    Tick qpcFrequency=qpcHz(),lastWall=0,lastGpu[2]{},hz[2]{};
    unsigned expected[2]{};
    void inspect(const Job& j,const Block& b,bool pt,bool warming) {
        auto idx=unsigned(j.b);
        require(b.clock==qpcFrequency && b.hz && (!hz[idx]||b.hz==hz[idx]),"Clock changed");
        require(b.start && b.start>=lastWall && b.end>b.start,"QPC overlap");
        require(b.rows.size()==j.count,"Incomplete block");
        require(j.first==(warming?frames:0)+expected[idx],"Frame sequence changed");
        expected[idx]+=j.count;
        lastWall=b.end;
        hz[idx]=b.hz;
        for (const auto& t : b.rows) {
            require(t[0] && t[0]>=lastGpu[idx] && t[0]<t[1] && t[2]<t[3],"GPU timestamp order");
            if (pt) require(t[1]==t[2] && t[4]==0,"Raw PT unexpectedly used RR");
            else require(t[1]<t[2] && t[3]<t[4],"Studio timestamp order");
            lastGpu[idx]=t[pt?3:4];
        }
        double wall=double(b.end-b.start)/b.clock;
        double gpu=double(lastGpu[idx]-b.rows.front()[0])/b.hz;
        require(gpu<=wall*1.005+.001,"GPU timestamps exceed QPC block");
    }
    void finish(unsigned total) {
        require(expected[0]==total && expected[1]==total,"Incorrect frame count");
        expected[0]=expected[1]=0;
    }
};

void rows(std::ostream& out,const Options& o,const Job& j,const Block& block) {
    const bool pt=j.b&&!o.studioMode;
    for (unsigned i=0;i<j.count;++i) {
        const auto& t=block.rows[i];
        auto ms=[&](int a,int b){return 1000.*(t[b]-t[a])/block.hz;};
        out<<method(o,j)<<','<<j.pair<<','<<o.lights<<','<<j.order<<','<<j.pos<<','
           <<2*(j.pair-1)+j.pos<<','<<j.first+i<<','<<i<<','<<W<<','<<H<<",24,";
        if (!pt) out<<mask;
        out<<",1,";
        if (pt) out<<seed;
        out<<','<<o.rest<<','<<block.hz<<','<<t[0]<<','<<t[1]<<','<<t[2]<<','<<t[3]<<',';
        if (!pt) out<<t[4];
        out<<','<<block.clock<<','<<block.start<<','<<block.end<<','<<std::fixed<<std::setprecision(9)
           <<ms(0,pt?3:4)<<',';
        if (pt) out<<",,,,"<<ms(0,1)<<','<<ms(1,2)<<','<<ms(2,3);
        else out<<ms(0,1)<<','<<ms(0,2)<<','<<ms(2,3)<<','<<ms(3,4)<<",,,";
        out<<'\n';
    }
}

void selfTest() {
    for (bool studioMode : {false,true}) {
        Options o;
        o.studioMode=studioMode; o.lights=4096;
        Audit audit;
        Tick time=1;
        unsigned bFirst=0,lineCount=0;
        std::string sequence;
        for (bool warming : {true,false}) {
            for (unsigned p=0;p<(warming?(warm+span-1)/span:pairs);++p) {
                for (unsigned pos=0;pos<2;++pos) {
                    Job j=job(p,pos,warming);
                    bool pt=j.b&&!studioMode;
                    Block block{audit.qpcFrequency,audit.qpcFrequency,time,0,{}};
                    for (unsigned i=0;i<j.count;++i,time+=100)
                        block.rows.push_back({time,time+20,time+(pt?20:40),time+60,pt?0:time+80});
                    block.end=time;
                    audit.inspect(j,block,pt,warming);
                    if (warming) continue;
                    if (j.b&&!pos) ++bFirst;
                    sequence+=j.b?'B':'A';
                    std::ostringstream s;
                    rows(s,o,j,block);
                    std::istringstream input(s.str());
                    std::string line;
                    while (std::getline(input,line)) {
                        require(std::count(line.begin(),line.end(),',')==31,"Invalid CSV width");
                        ++lineCount;
                    }
                }
            }
            audit.finish(warming?warm:frames);
        }
        require(bFirst==10 && lineCount==560,"Unbalanced pairs");
        for (size_t i=0;i<sequence.size();i+=8)
            require(sequence.substr(i,8)=="ABBABAAB","Invalid ABBA BAAB ordering");
    }
    std::cout<<"CPU schedule, clock and CSV checks passed.\n";
}

int run(const Options& o) {
    FILE* file=nullptr;
    require(!_wfopen_s(&file,o.output.c_str(),L"wx") && file,"Cannot create CSV. Use a fresh path.");
    std::unique_ptr<FILE,decltype(&fclose)> output(file,&fclose);
    require(SUCCEEDED(CoInitializeEx(nullptr,COINIT_MULTITHREADED)),"COM initialization");
    struct Finish { ~Finish(){CoUninitialize();} } closeCom;
    std::cout<<"A=prism B="<<(o.studioMode?"studio":"pt")<<" lights="<<o.lights
             <<" 3840x2160 t=24 mask=20 depth=1 warmup=64 pairs=20 frames=280 block=14 rest_ms="
             <<o.rest<<(o.studioMode?"":" raw_DXR=1 seed=1729 bounces=1 rr=0 accumulate=0")<<'\n';
    auto a=prism(o.a,o.lights);
    auto b=o.studioMode?studio(o.b,o.lights):pathTracer(o.b,o.lights);
    require(a->adapter && a->adapter==b->adapter,"GPU adapter LUID mismatch");
    std::cout<<"Same adapter verified. Starting warmup.\n"<<std::flush;
    Audit audit;
    std::vector<Block> blocks;
    blocks.reserve(2*pairs);
    for (bool warming : {true,false}) {
        for (unsigned p=0;p<(warming?(warm+span-1)/span:pairs);++p) {
            for (unsigned pos=0;pos<2;++pos) {
                auto j=job(p,pos,warming);
                auto block=(j.b?b:a)->run(j.first,j.count);
                audit.inspect(j,block,j.b&&!o.studioMode,warming);
                if (!warming) blocks.push_back(std::move(block));
            }
            if (!warming && p+1<pairs && o.rest) Sleep(o.rest);
        }
        audit.finish(warming?warm:frames);
    }
    a->validate();
    b->validate();
    std::ostringstream csv;
    csv<<header;
    for (unsigned i=0;i<blocks.size();++i) rows(csv,o,job(i/2,i%2),blocks[i]);
    require(fputs(csv.str().c_str(),file)>=0 && fclose(output.release())==0,"CSV write failed");
    std::cout<<"Verified 560 samples across 20 pairs. Timestamps within QPC bounds.\n";
    return 0;
}
}

int wmain(int argc,wchar_t** argv) try {
    if (argc==2 && std::wstring(argv[1])==L"--help") {
        std::cout<<"Paired.exe --lights 1..4096 --csv fresh.csv [--studio] [--rest-ms 0..60000]\n"
                     "  [--prism-dir Prism/studio/bin] [--control-dir Bench/PT | studio/bin]\n"
                     "A=Prism, B=raw PT or --studio. Fixed 3840x2160 at t=24. 64 warmups each,\n"
                     "then 20 depth-1 pairs of 14 frames per method. 19 optional inter-pair pauses.\n"
                     "--plan, --check and --self-test are CPU-only. See README.md for raw columns.\n";
        return 0;
    }
    if (argc==2 && std::wstring(argv[1])==L"--self-test") { selfTest(); return 0; }
    auto o=parse(argc,argv);
    if (o.plan) {
        std::cout<<"phase,pair,order,position,method,first_frame,frames,rest_after_ms\n";
        for (bool warming : {true,false})
            for (unsigned p=0;p<(warming?(warm+span-1)/span:pairs);++p)
                for (unsigned pos=0;pos<2;++pos) {
                    auto j=job(p,pos,warming);
                    std::cout<<(warming?"warmup":"timed")<<','<<j.pair<<','<<j.order<<','<<j.pos
                             <<','<<method(o,j)<<','<<j.first<<','<<j.count<<','
                             <<(!warming && pos && p+1<pairs?o.rest:0)<<'\n';
                }
        return 0;
    }
    checkInputs(o);
    if (o.check) { std::cout<<"Runtime input check passed.\n"; return 0; }
    return run(o);
} catch (const std::exception& e) {
    std::cerr<<"Paired comparison failed. "<<e.what()<<'\n';
    return 2;
}
