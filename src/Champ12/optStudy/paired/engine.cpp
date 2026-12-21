// Compiled twice. Preserve the two renderers, including their own queue waits.
#include "paired.h"
#include <dxgi1_6.h>
#include <d3d12.h>
#include <cmath>
#include <iomanip>

#if !defined(CHAMP_STUDIO) || defined(CHAMP_PROFILE)
#error Paired runs require the unprofiled Studio build
#endif

// Record the actual adapter chosen by Timeline::init before comparing clocks.
namespace {
paired::Tick selected=0;
HRESULT observeDevice(IDXGIAdapter1* adapter,D3D_FEATURE_LEVEL level,REFIID id,void** pp) {
    const HRESULT hr=::D3D12CreateDevice(adapter,level,id,pp);
    if (SUCCEEDED(hr)) {
        DXGI_ADAPTER_DESC1 desc{};
        paired::require(SUCCEEDED(adapter->GetDesc1(&desc)),"Could not identify Studio GPU");
        selected=paired::adapterId(desc.AdapterLuid);
    }
    return hr;
}
}
#define D3D12CreateDevice observeDevice
#define exeDir processDirectory
#ifdef PAIRED_STUDIO
#define champ paired_studio
#include "../../gpu.h"
#else
#define champ paired_prism
#include "../../Prism/gpu.h"
#endif
#undef exeDir
#undef D3D12CreateDevice
namespace champ::gpu {
static Path runtime;
inline Path exeDir() {
    if (runtime.empty()) throw std::runtime_error("Missing runtime directory");
    return runtime;
}
}
#ifdef PAIRED_STUDIO
#include "../../renderer.cpp"
#else
#include "../../Prism/renderer.cpp"
#endif

namespace champ {
static_assert((Detail|Resolve)==paired::mask);
class Adapter final : public paired::Engine {
    Params params;
    Renderer renderer{params,nullptr,false};
public:
    explicit Adapter(unsigned lights): params{paired::W,paired::H,lights,paired::timeSeconds} {
        adapter=selected;
    }
    paired::Block run(unsigned, unsigned count) override {
        auto b=renderer.measure(params,paired::mask,count,1,0.);
        paired::Block out{b.frequency,b.qpc,b.start,b.end,{}};
        out.rows.reserve(b.rows.size());
        for (auto& row : b.rows) {
            const auto* t=row.ticks;
            out.rows.push_back({t[0],t[1],t[2],t[3],t[4]});
        }
        return out;
    }
    void validate() override { renderer.validate(); }
};
}

#ifdef PAIRED_STUDIO
paired::Instance paired::studio(const Path& root,unsigned lights) {
#else
paired::Instance paired::prism(const Path& root,unsigned lights) {
#endif
    champ::gpu::runtime=root;
    return std::make_unique<champ::Adapter>(lights);
}
#undef champ
