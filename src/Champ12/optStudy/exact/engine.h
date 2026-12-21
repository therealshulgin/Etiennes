#pragma once
#include <cstdint>
#include <filesystem>
#include <memory>
#include <vector>

namespace exact {
using Path = std::filesystem::path;
using Pixels = std::vector<std::uint8_t>;
inline constexpr unsigned width = 3840, height = 2160, lights = 4096;
inline constexpr unsigned features = 52, length = 3600;

struct Engine {
    virtual ~Engine() = default;
    virtual Pixels render(float time) = 0;
    virtual void validate() = 0;
};
using Instance = std::unique_ptr<Engine>;
Instance original(const Path&);
Instance prism(const Path&);
}
