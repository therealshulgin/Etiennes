#pragma once
#include <windows.h>
#include <memory>
#include <vector>
#include <cstdint>
#include <filesystem>
namespace champ {
struct Params {
    uint32_t w,h,m;float temps;
    uint32_t ombresOff=0,indirect=1,groupe=0,lotDebut=0,sommets=0,miroir=0,reference=0,uniforme=0;
};
static_assert(sizeof(Params)==48);
enum Feature : unsigned { Integrate=1, Direct=2, Resolve=4, Lean=8, Detail=16, Cinema=32,
#ifdef CHAMP_STUDIO
    Optimized=Resolve|Detail
#else
    Optimized=Resolve
#endif
 };
#ifdef CHAMP_PROFILE
constexpr int sampleStamps=15;
#else
constexpr int sampleStamps=5;
#endif
struct Record {
    uint64_t ticks[sampleStamps]{};
    uint64_t submitBegin{},submitEnd{},completed{};
};
struct Trial {
    std::vector<Record> rows;
    uint64_t frequency{},qpc{},start{},end{};
};
class Renderer {
    struct Impl;
    std::unique_ptr<Impl> core;
public:
    Renderer(const Params&, HWND window, bool debug);
    ~Renderer();
    void display(const Params&, unsigned features, bool vsync);
    void drain();
    Trial measure(Params, unsigned features, unsigned frames, unsigned depth, double step);
    std::vector<uint8_t> readRGBA();
    void save(const std::filesystem::path&);
    void validate();
};
}
