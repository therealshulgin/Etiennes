// Compile twice. Only this translation unit sees the renderer internals.
#include "engine.h"
#include <cmath>
#include <iomanip>

#if !defined(CHAMP_STUDIO) || defined(CHAMP_PROFILE)
#error This comparison requires the unprofiled Studio build.
#endif

// Import gpu.h once before the other files. Hide its process-directory function
// and supply a private runtime root to the shader loader and mesh reader.
#define exeDir processDirectory
#ifdef EXACT_ORIGINAL
#define champ exact_original
#include "../../gpu.h"
#else
#define champ exact_prism
#include "../../Prism/gpu.h"
#endif
#undef exeDir

namespace champ::gpu {
static Path runtime;
inline Path exeDir() {
    if (runtime.empty()) throw std::runtime_error("Missing runtime directory");
    return runtime;
}
}

#ifdef EXACT_ORIGINAL
#include "../../renderer.cpp"
#else
#include "../../Prism/renderer.cpp"
#endif

namespace champ {
class Comparison final : public exact::Engine {
    Params params;
    Renderer renderer{params, nullptr, false};
public:
    Comparison(unsigned w, unsigned h): params{w,h,4096,0.f} {}
    exact::Pixels render(const exact::Sample& s) override {
        auto p = params;
        p.temps = s.time();
        p.m = s.lights;
        p.ombresOff = !s.shadows;
        p.indirect = s.gi;
        p.reference = s.individual;
        p.groupe = s.group;
        p.uniforme = s.power;
        if (s.warmup) renderer.measure(p, s.features, s.warmup, 1, 0.);
        renderer.measure(p, s.features, 1, 1, 0.);
        return renderer.readRGBA();
    }
    void validate() override { renderer.validate(); }
};
static_assert(Resolve == 4 && Detail == 16 && Cinema == 32);
}

#ifdef EXACT_ORIGINAL
exact::Instance exact::original(const Path& root, unsigned w, unsigned h) {
#else
exact::Instance exact::prism(const Path& root, unsigned w, unsigned h) {
#endif
    champ::gpu::runtime = root;
    return std::make_unique<champ::Comparison>(w,h);
}
#undef champ
