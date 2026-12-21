// Use the original PT.cpp, including its parser, Walker table, AS construction,
// root signature, dispatch, transitions, shaders and single-frame fence.
#include "paired.h"
#include <dxgi1_6.h>
#include <d3d12.h>
#include <wrl/client.h>
#include <wincodec.h>
#include <string>
#include <cstring>
#ifdef WITH_RR
#error The paired control is raw DXR without NGX
#endif
namespace {
std::wstring ptModule;
DWORD ptModulePath(HMODULE module,LPWSTR buffer,DWORD cap) {
    if (module || ptModule.empty() || ptModule.size()>=cap) return 0;
    std::memcpy(buffer,ptModule.c_str(),(ptModule.size()+1)*sizeof(wchar_t));
    return DWORD(ptModule.size());
}
}
#define GetModuleFileNameW ptModulePath
#define wmain unusedPathTracerMain
#include "../../../Bench/PT/PT.cpp"
#undef wmain
#undef GetModuleFileNameW

namespace paired {
namespace {
class Raw final : public Engine {
    PT pt;
public:
    explicit Raw(unsigned lights) {
        Options o;
        o.w=W; o.h=H; o.count=lights; o.frames=frames; o.warmup=warm;
        o.bounces=1; o.seed=seed;
        pt.init();
        adapter=adapterId(pt.device->GetAdapterLuid());
        const Data data(lights);
        require(data.v.size()==248222 && data.idx.size()==496392*3,"Unexpected PT geometry");
        pt.scene(data);
        pt.pipeline(o);
        require(!pt.ngx && !pt.p.guides && !pt.p.accum && !pt.p.jx && !pt.p.jy &&
                pt.p.w==W && pt.p.h==H && pt.p.bounces==1 && pt.p.seed==seed,"Invalid raw PT setup");
    }
    Block run(unsigned first,unsigned count) override {
        Block out{pt.frequency,qpcHz(),0,0,std::vector<Stamps>(count)};
        auto stamp=[&](UINT i){pt.cmd->EndQuery(pt.times.Get(),D3D12_QUERY_TYPE_TIMESTAMP,i);};
        out.start=qpc();
        for (unsigned i=0; i<count; ++i) {
            // Same order as PT::run with guides, jitter, accumulation and readback
            // disabled. Continue frameId across blocks instead of restarting it.
            pt.p.frame=first+i;
            pt.p.accum=0;
            stamp(0);
            pt.dispatch(pt.trace.Get(),pt.p.w,pt.p.h);
            pt.transition(pt.tex[0],ua,sr);
            stamp(1);
            pt.dispatch(pt.film.Get(),pt.p.ow,pt.p.oh);
            pt.transition(pt.tex[0],sr,ua);
            pt.flushUAV(pt.tex[8]);
            stamp(2);
            pt.cmd->ResolveQueryData(pt.times.Get(),D3D12_QUERY_TYPE_TIMESTAMP,0,3,pt.stamp.Get(),0);
            pt.finish();
            void* ptr=nullptr;
            check(pt.stamp->Map(0,nullptr,&ptr),"Map PT timestamps");
            auto& t=out.rows[i];
            std::memcpy(t.data(),ptr,3*sizeof(Tick));
            pt.stamp->Unmap(0,nullptr);
            t[3]=t[2]; t[2]=t[1]; // PT.cpp's raw CSV uses a zero-duration RR slot.
        }
        out.end=qpc();
        return out;
    }
    void validate() override {
        check(pt.device->GetDeviceRemovedReason(),"PT device removed");
        require(pt.fence->GetCompletedValue()==pt.serial && pt.serial==1+warm+frames,
                "Incomplete PT submissions");
    }
};
}
Instance pathTracer(const Path& root,unsigned lights) {
    ptModule=(root/L"PT-RR.exe").wstring(); // folder() uses the directory, never starts another process.
    return std::make_unique<Raw>(lights);
}
}
