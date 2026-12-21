#pragma once
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace exact {
using Path = std::filesystem::path;
using Pixels = std::vector<std::uint8_t>;

struct Sample {
    std::string label;
    unsigned features, lights, frame;
    bool shadows = true, gi = true, individual = false;
    unsigned group = 0, power = 0, warmup = 0;
    float time() const { return float(double(frame)/60.); }
    float phase() const { return time() == ((features & 32) ? 60.f : 32.f) ? 0.f : time(); }
    // Eligibility only. The renderer additionally requires camera data to be ready.
    bool compactEligible() const { return (features & 16) && shadows && !group && !individual; }
};

struct Engine {
    virtual ~Engine() = default;
    virtual Pixels render(const Sample&) = 0;
    virtual void validate() = 0;
};
using Instance = std::unique_ptr<Engine>;
Instance original(const Path&, unsigned, unsigned);
Instance prism(const Path&, unsigned, unsigned);
}
