#pragma once
#include "engine.h"
#include <iterator>
#include <stdexcept>
#include <string_view>

namespace exact {
struct Still { unsigned mask, lights, frame; bool smoke; };
inline constexpr Still stills[] = {
#include "samples.inc"
};
static_assert(std::size(stills) == 93);

inline std::vector<Sample> plan(std::wstring_view choice) {
    std::vector<Sample> out;
    if (choice == L"--smoke" || choice == L"--samples" || choice == L"--stills" ||
        choice == L"--all" || choice == L"--sweep") {
        for (auto s : stills) {
            if (choice == L"--smoke" && !s.smoke) continue;
            if (choice == L"--sweep" && !(s.frame == 1440 && s.mask == 20 &&
                    (s.lights == 1 || s.lights >= 128))) continue;
            auto label = "sample-m" + std::to_string(s.mask) + "-l" + std::to_string(s.lights)
                         + "-f" + std::to_string(s.frame);
            auto& row = out.emplace_back(Sample{label,s.mask,s.lights,s.frame});
            row.warmup = 1; // Match quality.py stills, including its unmeasured frame.
        }
    }
    if (choice == L"--toggles" || choice == L"--stills" || choice == L"--all") {
        // No warmup here. Inspect the first image after each state change.
        for (unsigned mask : {20u,52u}) {
            unsigned pose = mask == 20 ? 1440u : 1800u;
            std::string prefix = mask == 20 ? "classic-" : "cinema-";
            auto add = [&](std::string name, unsigned count=4096) -> Sample& {
                return out.emplace_back(Sample{prefix+name,mask,count,pose});
            };
            add("baseline");
            add("gi-off").gi = false;
            add("shadows-off").shadows = false;
            auto& unshadowed = add("gi-shadows-off");
            unshadowed.gi = unshadowed.shadows = false;
            add("restore-shadows");
            add("solo",1).group = 2;
            add("eight",8).group = 1;
            add("individual-128",128).individual = true;
            add("individual-4096").individual = true;
            auto& individual = add("individual-shadows-off");
            individual.individual = true;
            individual.shadows = false;
            add("accents-off").power = 1;
            add("normalized").power = 2;
            add("normalized-accents-off").power = 3;
            add("detail-off").features &= ~16u;
            add("restore-detail");
            // Both paths always draw reflections. Exercise a second lighting
            // phase and record lower-band errors in addition to full RGB.
            add("reflected-light").frame = mask == 20 ? 480 : 0;
            unsigned f = pose - 5;
            for (unsigned n : {4096u,1u,7u,8u,9u,127u,128u,129u,2048u,4096u}) {
                add("transition-f"+std::to_string(f),n).frame = f;
                ++f;
            }
        }
    }
    if (choice == L"--dense" || choice == L"--all") {
        for (unsigned f=0; f<1920; ++f)
            out.push_back({"dense-classic-f"+std::to_string(f),20,4096,f});
    }
    if (out.empty()) throw std::runtime_error("Unknown or empty test plan. Use --help.");
    return out;
}
}
