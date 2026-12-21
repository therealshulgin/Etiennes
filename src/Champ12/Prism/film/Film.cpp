// Headless video source for the Studio build. The only image stream is stdout.
#ifndef CHAMP_STUDIO
#error Build Film.cpp with /DCHAMP_STUDIO
#endif
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <iomanip>
#include <objbase.h>
#include "../renderer.cpp"

namespace {
using champ::Renderer;
using champ::Params;
using champ::gpu::require;
using champ::gpu::check;
using champ::gpu::ComPtr;
namespace fs = std::filesystem;
constexpr unsigned rampFrames=1800, cinemaFrames=3600, probeFrame=1440;
using Cue = std::array<unsigned,cinemaFrames>;

unsigned parse(const std::string& value) {
    unsigned n{};
    auto end=value.data()+value.size();
    auto parsed=std::from_chars(value.data(),end,n);
    require(parsed.ec==std::errc{} && parsed.ptr==end,"Expected an unsigned integer");
    return n;
}

Cue readCue(const fs::path& path) {
    std::ifstream in(path);
    std::string s;
    require(bool(std::getline(in,s)) && s=="frame,lights","Expected frame,lights CSV header");
    Cue cue{};
    for(unsigned i=0;i<rampFrames;++i) {
        require(bool(std::getline(in,s)),"Truncated lamp cue");
        auto split=s.find(',');
        require(split!=std::string::npos && parse(s.substr(0,split))==i,"Missing or duplicate frame in lamp cue");
        cue[i]=parse(s.substr(split+1));
        require(cue[i]>=1 && cue[i]<=4096 && (!i || cue[i]>=cue[i-1]),"Out-of-order lamp count");
    }
    require(!std::getline(in,s) && in.eof(),"Unexpected rows after frame 1799");
    constexpr unsigned seconds[]={0,2,4,6,8,10,12,16,20,24};
    constexpr unsigned levels[]={1,8,64,128,256,512,1024,2048,4096,4096};
    for(unsigned k=0;k<std::size(seconds);++k)
        require(cue[seconds[k]*60]==levels[k],"Lamp cue misses a film landmark");
    return cue;
}

std::vector<uint8_t> decode(const fs::path& path,unsigned w,unsigned h) {
    ComPtr<IWICImagingFactory> factory;
    check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)),"WIC factory");
    ComPtr<IWICBitmapDecoder> decoder;
    check(factory->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,&decoder),"Decode reference");
    GUID format{};
    check(decoder->GetContainerFormat(&format),"Reference type");
    require(format==GUID_ContainerFormatPng,"The reference must be a PNG");
    ComPtr<IWICBitmapFrameDecode> frame;
    check(decoder->GetFrame(0,&frame),"Open reference frame");
    UINT width{},height{};
    check(frame->GetSize(&width,&height),"Reference dimensions");
    require(width==w && height==h,"Reference and raw frame dimensions differ");
    ComPtr<IWICFormatConverter> convert;
    check(factory->CreateFormatConverter(&convert),"Reference converter");
    check(convert->Initialize(frame.Get(),GUID_WICPixelFormat32bppRGBA,WICBitmapDitherTypeNone,
                              nullptr,0.,WICBitmapPaletteTypeCustom),"Reference RGBA");
    std::vector<uint8_t> pixels(size_t(w)*h*4);
    check(convert->CopyPixels(nullptr,4*w,UINT(pixels.size()),pixels.data()),"Copy reference");
    return pixels;
}

void compare(const std::vector<uint8_t>& raw,const std::vector<uint8_t>& reference) {
    size_t changed=0;
    int peak=0;
    for(size_t i=0;i<raw.size();i+=4) {
        int delta=0;
        for(size_t j=0;j<4;j++) delta=std::max(delta,std::abs(int(raw[i+j])-int(reference[i+j])));
        changed+=delta!=0;
        peak=std::max(peak,delta);
    }
    std::cerr<<"frame=1440 time=24 lights=4096 changed_rgba_pixels="<<changed<<" max_delta="<<peak<<"\n";
    require(!changed,"The raw frame differs from the reference PNG before encoding");
}

// Keep C++ renderer diagnostics away from the raw Windows pipe, including
// when construction fails. Only WriteFile below can publish frame bytes.
class LogCapture {
    std::ostringstream stream;
    std::streambuf* previous=std::cout.rdbuf(stream.rdbuf());
public:
    ~LogCapture() { std::cout.rdbuf(previous); std::cerr<<stream.str(); }
    bool is4090() const {
        return stream.str().find("GPU NVIDIA GeForce RTX 4090\n")!=std::string::npos;
    }
};

void send(HANDLE pipe,const std::vector<uint8_t>& frame) {
    size_t sent=0;
    while(sent<frame.size()) {
        DWORD wrote{};
        require(WriteFile(pipe,frame.data()+sent,DWORD(frame.size()-sent),&wrote,nullptr) && wrote>0,
                "Output pipe closed before the frame was complete");
        sent+=wrote;
    }
}
using Output=std::unique_ptr<FILE,decltype(&fclose)>;
Output fresh(const fs::path& path) {
    FILE* file=nullptr;
    require(!_wfopen_s(&file,path.c_str(),L"wx") && file,"Cannot create a fresh output file");
    return Output(file,&fclose);
}
void measure(Renderer& renderer,Params p,unsigned first,unsigned frames,const fs::path& path) {
    auto file=fresh(path);
    constexpr unsigned mask=52,depth=3;
    // No readback of image data, logging or media processing in this trial.
    renderer.measure(p,mask,64,depth,0.);
    renderer.drain();
    const auto trial=renderer.measure(p,mask,frames,depth,1./60.);
    renderer.validate();
    require(trial.qpc && trial.frequency && trial.end>trial.start && trial.rows.size()==frames,"Invalid trial");
    std::ostringstream csv;
    csv<<"frame,time,lights,features,width,height,depth,frequency_hz,t0,t1,t2,t3,t4,"
          "qpc_hz,submit_start,submit_end,completed,batch_start,batch_end,"
          "window_first,window_last,window_start_qpc,window_end_qpc,fps\n"<<std::setprecision(17);
    const unsigned span=std::min(frames,60u);
    for(unsigned i=0;i<frames;++i) {
        const auto& row=trial.rows[i];
        require(trial.start<=row.submitBegin && row.submitBegin<=row.submitEnd && row.submitEnd<=row.completed &&
                (!i || trial.rows[i-1].completed<=row.completed) && row.completed<=trial.end,"Invalid QPC order");
        // The first second is one stable mean. Subsequently use a trailing
        // window ending on this pose, always counting complete intervals.
        const unsigned last=std::max(i,span-1), begin=last+1-span;
        const uint64_t q0=begin ? trial.rows[begin-1].completed : trial.start;
        const uint64_t q1=trial.rows[last].completed;
        require(q1>q0,"Empty FPS interval");
        csv<<first+i<<','<<float(double(p.temps)+double(i)*(1./60.))<<",4096,52,"<<p.w<<','<<p.h
           <<','<<depth<<','<<trial.frequency;
        for(auto tick:row.ticks) csv<<','<<tick;
        csv<<','<<trial.qpc<<','<<row.submitBegin<<','<<row.submitEnd<<','<<row.completed<<','<<trial.start
           <<','<<trial.end<<','<<first+begin<<','<<first+last<<','<<q0<<','<<q1
           <<','<<double(span)*double(trial.qpc)/double(q1-q0)<<'\n';
    }
    require(fputs(csv.str().c_str(),file.get())>=0,"Writing telemetry CSV");
    require(!fclose(file.release()),"Closing telemetry CSV");
    std::cerr<<"Measured "<<frames<<" offscreen frames. Batch FPS="
             <<double(frames)*double(trial.qpc)/double(trial.end-trial.start)<<"\n";
}
}

int wmain(int argc,wchar_t** argv) try {
    unsigned first=0,frames=0,width=3840,height=2160,features=20;
    fs::path cuePath,reference,record,telemetry;
    bool checkOnly=false,strict=true;
    for(int i=1;i<argc;++i) {
        std::wstring arg=argv[i];
        auto text=[&](){require(++i<argc,"Missing option value");return fs::path(argv[i]);};
        auto integer=[&](unsigned low,unsigned high){
            unsigned x=parse(text().string());
            require(x>=low && x<=high,"Argument out of range");
            return x;
        };
        if(arg==L"--lamps") cuePath=text();
        else if(arg==L"--record") record=text();
        else if(arg==L"--reference") reference=text();
        else if(arg==L"--measure") telemetry=text();
        else if(arg==L"--features") features=integer(4,52);
        else if(arg==L"--first") first=integer(0,cinemaFrames-1);
        else if(arg==L"--frames") frames=integer(1,cinemaFrames);
        else if(arg==L"--width") width=integer(16,8192);
        else if(arg==L"--height") height=integer(16,8192);
        else if(arg==L"--require-4090") strict=true;
        else if(arg==L"--preview") strict=false;
        else if(arg==L"--check") checkOnly=true;
        else if(arg==L"--help") {
            std::cout<<"Film --lamps lamps.csv [--features 20|4] [--first 0] [--frames 1800]\n"
                       "Film --features 52 [--first 0] [--frames 3600] [--measure telemetry.csv]\n"
                       "     [--width 3840 --height 2160] [--preview] [--record counts.csv]\n"
                       "     [--reference frame-at-24-seconds.png] [--check]\n"
                       "Output: uncompressed, tightly packed RGBA8 at 60 fps through a binary pipe.\n"
                       "Trims preserve the original frame numbers and clock. --check reads inputs without GPU work.\n"
                       "Production requires a GeForce RTX 4090. --preview permits other supported adapters.\n";
            return 0;
        } else throw std::runtime_error("Unknown flag. Use --help");
    }
    const bool cinematic=features==52;
    const unsigned total=cinematic?cinemaFrames:rampFrames;
    require(cinematic || !cuePath.empty(),"Specify --lamps");
    require(!cinematic || cuePath.empty(),"The 60-second film uses 4096 active lights throughout");
    require(telemetry.empty() || (cinematic && reference.empty() && record.empty()),"Telemetry is a separate --features 52 pass");
    require(first<total,"Trim starts outside the film");
    if(!frames) frames=total-first;
    require(first+frames<=total,"Trim exceeds the source");
    require(features==4 || features==20 || cinematic,"Choose --features 20, 4 or 52");
    require(reference.empty() || (first<=probeFrame && probeFrame<first+frames),"Reference needs frame 1440 inside the trim");
    Cue cue{};
    if(cinematic) cue.fill(4096);
    else cue=readCue(cuePath);
    check(CoInitializeEx(nullptr,COINIT_MULTITHREADED),"COM initialization");
    struct Cleanup { ~Cleanup(){CoUninitialize();} } cleanup;
    auto png=reference.empty()?std::vector<uint8_t>{}:decode(reference,width,height);
    auto clock=[=](unsigned i){
        return cinematic ? float(double(float(first/60.))+double(i-first)*(1./60.)) : float((i%1920)/60.);
    };
    if(checkOnly) {
        std::cout<<"Checked "<<total<<" lamp counts. Range ["<<first<<","<<first+frames<<") at 60 fps, "
                 <<width<<"x"<<height<<", features="<<features<<", reference="<<(!png.empty())<<". No rendering.\n";
        return 0;
    }
    HANDLE pipe=GetStdHandle(STD_OUTPUT_HANDLE);
    require(!telemetry.empty() || GetFileType(pipe)==FILE_TYPE_PIPE,"Use the binary pipe in make.py");
    Output log(nullptr,&fclose);
    if(!record.empty()) {
        log=fresh(record);
        require(fputs("frame,lights\n",log.get())>=0,"Writing lamp record header");
    }
    std::cerr<<"Champ Studio D3D12 RGBA8 "<<width<<"x"<<height<<" mask="<<features
             <<" first="<<first<<" frames="<<frames<<" fps=60\n";
    Params p{width,height,cue[first],clock(first)};
    std::unique_ptr<Renderer> renderer;
    {
        LogCapture diagnostics;
        renderer=std::make_unique<Renderer>(p,nullptr,false);
        require(!strict || diagnostics.is4090(),"The D3D12 renderer did not select the RTX 4090");
    }
    LogCapture remaining;
    if(!telemetry.empty()) {
        measure(*renderer,p,first,frames,telemetry);
        return 0;
    }
    for(unsigned i=first;i<first+frames;++i) {
        p.temps=clock(i);
        p.m=cue[i];
        renderer->measure(p,features,1,1,0.);
        auto pixels=renderer->readRGBA();
        require(pixels.size()==size_t(width)*height*4,"Unexpected RGBA size");
        if(i==probeFrame && !png.empty()) compare(pixels,png);
        send(pipe,pixels);
        if(log) require(fprintf(log.get(),"%u,%u\n",i,p.m)>0,"Writing lamp record");
    }
    renderer->validate();
    if(log) require(!fclose(log.release()),"Closing lamp record");
    std::cerr<<"Complete: "<<frames<<" frames\n";
    return 0;
} catch(const std::exception& e) {
    std::cerr<<"Film: "<<e.what()<<"\n";
    return 1;
}
