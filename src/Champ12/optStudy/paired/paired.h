#pragma once
#include <windows.h>
#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <vector>

namespace paired {
using Path = std::filesystem::path;
using Tick = std::uint64_t;
constexpr unsigned W=3840,H=2160,mask=20,seed=1729,warm=64,span=14,pairs=20,frames=pairs*span;
constexpr float timeSeconds=24.f;
inline void require(bool test,const char* msg) { if (!test) throw std::runtime_error(msg); }
inline Tick adapterId(LUID id) { return (Tick(DWORD(id.HighPart))<<32) | id.LowPart; }
inline Tick qpc() {
    LARGE_INTEGER n{};
    require(QueryPerformanceCounter(&n) && n.QuadPart>0,"Invalid QPC");
    return Tick(n.QuadPart);
}
inline Tick qpcHz() {
    LARGE_INTEGER n{};
    require(QueryPerformanceFrequency(&n) && n.QuadPart>0,"Invalid QPC frequency");
    return Tick(n.QuadPart);
}
using Stamps=std::array<Tick,5>;
struct Block {
    Tick hz,clock,start,end;
    std::vector<Stamps> rows;
};
struct Engine {
    Tick adapter=0;
    virtual ~Engine() = default;
    // Must fence the last submission before returning.
    virtual Block run(unsigned first,unsigned count)=0;
    virtual void validate()=0;
};
using Instance=std::unique_ptr<Engine>;
Instance prism(const Path&,unsigned);
Instance studio(const Path&,unsigned);
Instance pathTracer(const Path&,unsigned);
}
