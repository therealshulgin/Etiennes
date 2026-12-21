#define CHAMP_EXPORT
#include "champ.h"
#include "../renderer.h"
#include <objbase.h>
#include <stdexcept>
#include <cmath>
#include <cstdio>
struct ChampContext{
    DWORD owner=GetCurrentThreadId();
    bool window,rendered=false;
    champ::Params params;
    champ::Renderer renderer;
    ChampContext(UINT w,UINT h,HWND win):window(win!=nullptr),params{w,h,4096,0},renderer(params,win,false){}
};
static thread_local char diagnostic[512]{};
static void ensure(bool ok,const char* msg){if(!ok)throw std::runtime_error(msg);}
template<class Fn>int guarded(Fn f)noexcept{
    diagnostic[0]=0;
    try{f();return 0;}
    catch(const std::exception& e){snprintf(diagnostic,sizeof diagnostic,"%s",e.what());}
    catch(...){snprintf(diagnostic,sizeof diagnostic,"Unknown exception");}
    return -1;
}
static void validate(ChampContext* c){
    ensure(c&&c->owner==GetCurrentThreadId(),"Call on the thread that created this context");
}
uint32_t champ_abi(){return 1;}
const char* champ_error(){return diagnostic;}
int champ_create(uint32_t width,uint32_t height,void* hwnd,ChampContext** out){
    return guarded([&]{
        ensure(out!=nullptr,"Missing context output");*out=nullptr;
        ensure(width>=16&&width<=8192&&height>=16&&height<=8192,"Unsupported resolution");
        *out=new ChampContext(width,height,static_cast<HWND>(hwnd));
    });
}
int champ_render(ChampContext* c,const ChampFrameV1* frame){
    return guarded([&]{
        validate(c);
        ensure(frame&&frame->size==sizeof(*frame),"Invalid frame ABI");
        ensure(frame->light_count>=1&&frame->light_count<=4096&&std::isfinite(frame->seconds)&&frame->seconds>=0.f&&frame->options<=15,"Invalid frame");
        auto p=c->params;
        p.m=frame->light_count;p.temps=std::fmod(frame->seconds,32.f);
        p.reference=(frame->options&CHAMP_INDIVIDUAL)!=0;
        p.ombresOff=(frame->options&CHAMP_NO_SHADOWS)!=0;
        p.indirect=(frame->options&CHAMP_NO_BOUNCE)==0;
        c->rendered=false;
        if(c->window)c->renderer.display(p,frame->shaders,!(frame->options&CHAMP_NO_VSYNC));
        else c->renderer.measure(p,frame->shaders,1,1,0);
        c->rendered=true;
    });
}
int champ_save_png(ChampContext* c,const wchar_t* output){
    return guarded([&]{
        validate(c);ensure(!c->window&&c->rendered&&output,"Render offscreen before saving");
        std::filesystem::path file(output);
        ensure(file.is_absolute()&&!std::filesystem::exists(file),"Use a fresh absolute path");
        HRESULT hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
        ensure(SUCCEEDED(hr)||hr==RPC_E_CHANGED_MODE,"COM initialization failed");
        struct Cleanup{bool entered;~Cleanup(){if(entered)CoUninitialize();}} cleanup{SUCCEEDED(hr)};
        c->renderer.save(file);
    });
}
int champ_destroy(ChampContext* c){
    return guarded([&]{validate(c);delete c;});
}
