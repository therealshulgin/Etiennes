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
    Params params{exact::width, exact::height, exact::lights, 0.f};
    Renderer renderer{params, nullptr, false};
public:
    exact::Pixels render(float time) override {
        params.temps = time;
        // Same one-frame invocation and readback as the production Film.exe.
        renderer.measure(params, exact::features, 1, 1, 0.);
        return renderer.readRGBA();
    }
    void validate() override { renderer.validate(); }
};
static_assert((Resolve | Detail | Cinema) == exact::features);
}

#ifdef EXACT_ORIGINAL
exact::Instance exact::original(const Path& root) {
#else
exact::Instance exact::prism(const Path& root) {
#endif
    champ::gpu::runtime = root;
    return std::make_unique<champ::Comparison>();
}
#undef champ
