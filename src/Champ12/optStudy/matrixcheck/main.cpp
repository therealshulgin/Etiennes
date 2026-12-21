#include "cases.h"
#include <windows.h>
#include <objbase.h>
#include <emmintrin.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <future>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace fs = std::filesystem;
namespace {
using namespace exact;

void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

struct Result {
    unsigned pixels = 0, channels = 0, peak = 0, lower = 0;
    std::array<unsigned,3> count{}, max{};
    int left = -1, top = -1, right = -1, bottom = -1;
    int x = -1, y = -1;
    std::array<int,3> oldRGB{-1,-1,-1}, newRGB{-1,-1,-1};
};

Result compare(const Pixels& oldFrame, const Pixels& newFrame, unsigned w, unsigned h) {
    const size_t n = size_t(w) * h;
    require(oldFrame.size() == n*4 && newFrame.size() == n*4, "Expected two tightly packed RGBA8 frames");
    Result r;
    const auto* a = oldFrame.data();
    const auto* b = newFrame.data();
    auto visit = [&](size_t i) {
        const auto* p = a + 4*i;
        const auto* q = b + 4*i;
        if (p[0] == q[0] && p[1] == q[1] && p[2] == q[2]) return;
        const int x = int(i % w), y = int(i / w);
        if (!r.pixels) {
            r.left = r.x = x;
            r.top = r.y = y;
            r.oldRGB = {p[0], p[1], p[2]};
            r.newRGB = {q[0], q[1], q[2]};
        }
        ++r.pixels;
        if (unsigned(y) >= (82*h+49)/100) ++r.lower;
        r.left = std::min(r.left, x);
        r.right = std::max(r.right, x);
        r.bottom = y; // strict raster order
        for (int c = 0; c < 3; ++c) {
            unsigned delta = unsigned(std::abs(int(p[c]) - int(q[c])));
            if (delta) {
                ++r.count[c];
                ++r.channels;
                r.max[c] = std::max(r.max[c], delta);
                r.peak = std::max(r.peak, delta);
            }
        }
    };
    // SSE2 is part of x64. Ignore alpha in every lane, including the fast path.
    size_t i = 0;
    for (; i+4 <= n; i+=4) {
        auto x = _mm_loadu_si128(reinterpret_cast<const __m128i*>(a+4*i));
        auto y = _mm_loadu_si128(reinterpret_cast<const __m128i*>(b+4*i));
        int changed = (~_mm_movemask_epi8(_mm_cmpeq_epi8(x,y))) & 0x7777;
        if (changed) {
            for (int k = 0; k < 4; ++k)
                if (changed & (7 << (4*k))) visit(i+k);
        }
    }
    for (; i<n; ++i) visit(i);
    return r;
}

void selfTest() {
    Pixels a(7*3*4, 0), b = a;
    for (size_t i=3; i<b.size(); i+=4) b[i] = 255;
    require(compare(a,b,7,3).pixels == 0, "Alpha affected RGB");
    a[4*5+1] = 53; b[4*5] = 1;
    b[4*8+2] = 255; b[4*20] = 17;
    Result r = compare(a,b,7,3);
    require(r.pixels == 3 && r.lower == 1 && r.channels == 4 && r.peak == 255 &&
            r.count == std::array<unsigned,3>{2,1,1} && r.max == std::array<unsigned,3>{17,53,255} &&
            r.left == 1 && r.top == 0 && r.right == 6 && r.bottom == 2 &&
            r.x == 5 && r.y == 0 && r.oldRGB[1] == 53 && r.newRGB[0] == 1, "Wrong RGB statistics");
    for (size_t lane=0; lane<16; ++lane) {
        Pixels p(16, 0), q = p;
        q[lane] = 1;
        auto t = compare(p,q,4,1);
        require(t.channels == unsigned(lane%4 != 3), "Incorrect SSE2 channel mask");
    }
    require(plan(L"--samples").size() == 93 && plan(L"--sweep").size() == 7 &&
            plan(L"--smoke").size() == 8 && plan(L"--toggles").size() == 52 &&
            plan(L"--stills").size() == 145 && plan(L"--all").size() == 2065,
            "Unexpected plan size");
    const auto dense = plan(L"--dense");
    require(dense.size() == 1920, "Invalid dense length");
    for (unsigned i=0; i<dense.size(); ++i)
        require(dense[i].frame == i && dense[i].features == 20 && dense[i].lights == 4096,
                "Incomplete classic sweep");
    for (const auto& s : plan(L"--all"))
        require(s.lights >= 1 && s.lights <= 4096 && s.frame <= ((s.features&32) ? 3600u : 1920u) &&
                s.label.find_first_of(",\n\r") == std::string::npos, "Invalid sample");
    std::cout << "CPU RGB and schedule self-tests passed.\n";
}

struct Options {
    Path oldRoot, newRoot, csv;
    unsigned first = 0, frames = 0;
    unsigned width = 3840, height = 2160;
    bool failFast = false, checkOnly = false, listOnly = false;
    std::vector<Sample> samples;
};

Options parse(int argc, wchar_t** argv) {
    std::array<wchar_t,32768> module{};
    DWORD size = GetModuleFileNameW(nullptr, module.data(), DWORD(module.size()));
    require(size && size < module.size(), "Cannot locate MatrixCheck.exe");
    const Path root = Path(module.data()).parent_path().parent_path().parent_path();
    Options opt;
    opt.oldRoot = root / "studio/bin";
    opt.newRoot = root / "Prism/studio/bin";
    for (int i=1; i<argc; ++i) {
        const std::wstring arg = argv[i];
        auto value = [&]() {
            require(++i < argc && *argv[i], "Missing argument");
            return std::wstring(argv[i]);
        };
        auto integer = [&](unsigned lo, unsigned hi) {
            auto text = value();
            require(text.find_first_not_of(L"0123456789") == std::wstring::npos, "Expected unsigned integer");
            unsigned n = std::stoul(text);
            require(lo <= n && n <= hi, "Argument out of range");
            return n;
        };
        if (arg == L"--old") opt.oldRoot = value();
        else if (arg == L"--new") opt.newRoot = value();
        else if (arg == L"--first") opt.first = integer(0, 100000);
        else if (arg == L"--frames") opt.frames = integer(1, 100000);
        else if (arg == L"--width") opt.width = integer(16, 8192);
        else if (arg == L"--height") opt.height = integer(16, 8192);
        else if (arg == L"--plan") opt.listOnly = true;
        else if (arg == L"--fail-fast") opt.failFast = true;
        else if (arg == L"--check") opt.checkOnly = true;
        else if (arg == L"--csv") opt.csv = value();
        else {
            require(opt.samples.empty(), "Choose one plan only");
            opt.samples = plan(arg);
        }
    }
    if (opt.samples.empty()) opt.samples = plan(L"--stills");
    const unsigned length = unsigned(opt.samples.size());
    require(opt.first < length, "First index exceeds the plan");
    if (!opt.frames) opt.frames = length - opt.first;
    require(opt.first + opt.frames <= length, "Trim exceeds the plan");
    if (opt.listOnly) return opt;
    require(opt.checkOnly || !opt.csv.empty(), "Choose a fresh CSV with --csv");
    opt.oldRoot = fs::canonical(opt.oldRoot);
    opt.newRoot = fs::canonical(opt.newRoot);
    return opt;
}

void verifyInputs(const Options& opt) {
    require(!fs::equivalent(opt.oldRoot/"shaders", opt.newRoot/"shaders"), "Use separate shader directories");
    for (const auto& dir : {opt.oldRoot, opt.newRoot}) {
        require(fs::is_regular_file(dir/"shaders/Cinema.cso"), "Expected the Studio Cinema shader");
    }
    auto read = [](const Path& path) {
        std::ifstream in(path, std::ios::binary | std::ios::ate);
        require(bool(in) && in.tellg() > 0, "Missing or empty scene asset");
        std::string bytes(size_t(in.tellg()), '\0');
        in.seekg(0);
        require(bool(in.read(bytes.data(), std::streamsize(bytes.size()))), "Scene asset read failed");
        return bytes;
    };
    for (auto file : {"placement.txt","pose0.bin","pose1.bin","pose2.bin","pose3.bin",
                      "ombre0.bin","ombre1.bin","ombre2.bin","ombre3.bin"}) {
        require(read(opt.oldRoot/file) == read(opt.newRoot/file), "The two sets of scene assets differ");
    }
    std::cout << "Verified two Studio roots and identical meshes and placement.\n";
}

Instance create(Instance (*factory)(const Path&,unsigned,unsigned), const Path& root,
                unsigned width, unsigned height, std::string& gpu) {
    std::ostringstream diagnostics;
    auto* out = std::cout.rdbuf(diagnostics.rdbuf());
    Instance instance;
    try {
        instance = factory(root,width,height);
    } catch (...) {
        std::cout.rdbuf(out);
        std::cerr << diagnostics.str();
        throw;
    }
    std::cout.rdbuf(out);
    std::cout << diagnostics.str() << std::flush;
    std::istringstream lines(diagnostics.str());
    std::string line, adapter;
    while (std::getline(lines,line)) if (line.starts_with("GPU ")) adapter = line.substr(4);
    require(!adapter.empty() && (gpu.empty() || gpu == adapter), "Missing or different GPU adapter");
    gpu = adapter;
    return instance;
}

constexpr auto metadataHeader = "case_index,label,shadows,gi,individual,group,power,compact_eligible,warmup,requested_time";

void describe(std::ostream& out, const Options& opt, unsigned index) {
    const auto& s = opt.samples.at(index);
    out << s.frame << ',' << std::setprecision(9) << s.phase() << ',' << s.lights << ',' << s.features
        << ',' << opt.width << ',' << opt.height;
}

void metadata(std::ostream& out, const Options& opt, unsigned index) {
    const auto& s = opt.samples.at(index);
    out << index << ',' << s.label << ',' << s.shadows << ',' << s.gi << ',' << s.individual
        << ',' << s.group << ',' << s.power << ',' << s.compactEligible() << ',' << s.warmup
        << ',' << std::setprecision(9) << s.time();
}

struct Report {
    std::unique_ptr<FILE,decltype(&fclose)> file{nullptr, &fclose};
    unsigned completed = 0, mismatches = 0, peak = 0;
    uint64_t changed = 0;
    const Options& options;
    explicit Report(const Options& opt) : options(opt) {
        FILE* raw = nullptr;
        require(!_wfopen_s(&raw, opt.csv.c_str(), L"wx") && raw, "Cannot create CSV. Use a fresh file.");
        file.reset(raw);
        write(std::string("frame,shader_time,lights,features,width,height,changed_pixels,changed_channels,max_delta,"
              "changed_r,changed_g,changed_b,max_r,max_g,max_b,x_min,y_min,x_max,y_max,first_x,first_y,"
              "old_r,old_g,old_b,new_r,new_g,new_b,")+metadataHeader+",lower_band_changed_pixels\n");
    }
    void write(const std::string& line) {
        require(fputs(line.c_str(),file.get()) >= 0 && fflush(file.get()) == 0, "CSV write failed");
    }
    void record(unsigned index, const Result& r) {
        std::ostringstream out;
        describe(out,options,index);
        out << ',' << r.pixels << ',' << r.channels << ',' << r.peak;
        for (auto n : r.count) out << ',' << n;
        for (auto n : r.max) out << ',' << n;
        for (int n : {r.left,r.top,r.right,r.bottom,r.x,r.y}) out << ',' << n;
        for (int n : r.oldRGB) out << ',' << n;
        for (int n : r.newRGB) out << ',' << n;
        out << ',';
        metadata(out,options,index);
        out << ',' << r.lower << '\n';
        write(out.str());
        ++completed;
        if (r.pixels) {
            const auto& s = options.samples.at(index);
            std::cerr << "RGB mismatch at #" << index << " " << s.label << ", mask=" << s.features
                      << " lights=" << s.lights << " frame=" << s.frame << " pixel (" << r.x
                      << ',' << r.y << "), max delta " << r.peak << '\n';
            ++mismatches;
            changed += r.pixels;
            peak = std::max(peak,r.peak);
        }
        if (completed%120 == 0) std::cout << "Checked " << completed << " frames, "
                                          << mismatches << " different.\n" << std::flush;
    }
};

int run(const Options& opt) {
    require(SUCCEEDED(CoInitializeEx(nullptr,COINIT_MULTITHREADED)), "COM initialization");
    struct FinishCOM { ~FinishCOM(){CoUninitialize();} } com;
    Report report(opt);
    std::string adapter;
    std::cout << "Original Studio\n";
    auto old = create(original,opt.oldRoot,opt.width,opt.height,adapter);
    std::cout << "Prism Studio\n";
    auto next = create(prism,opt.newRoot,opt.width,opt.height,adapter);
    std::future<Result> pending;
    for (unsigned i=opt.first; i<opt.first+opt.frames; ++i) {
        const auto& s = opt.samples.at(i);
        auto a = old->render(s);
        auto b = next->render(s);
        if (opt.failFast) {
            report.record(i, compare(a,b,opt.width,opt.height));
            if (report.mismatches) break;
        } else {
            // Only CPU comparison overlaps the next pair of renders. The GPU
            // instances stay on the calling thread, with separate fence domains.
            if (pending.valid()) report.record(i-1, pending.get());
            pending = std::async(std::launch::async, compare, std::move(a), std::move(b), opt.width, opt.height);
        }
    }
    if (pending.valid()) report.record(opt.first+opt.frames-1, pending.get());
    old->validate();
    next->validate();
    require(fclose(report.file.release()) == 0, "CSV close failed");
    require(report.completed == opt.frames || (opt.failFast && report.mismatches), "Incomplete comparison");
    std::cout << "Compared " << report.completed << " of " << opt.frames << " RGB8 frame pairs at "
              << opt.width << 'x' << opt.height
              << ", different frames=" << report.mismatches << ", changed pixels=" << report.changed
              << ", max_delta=" << report.peak << '\n';
    return report.mismatches ? 1 : 0;
}
}

int wmain(int argc, wchar_t** argv) try {
    if (argc == 2 && std::wstring(argv[1]) == L"--help") {
        std::cout << "MatrixCheck.exe [subset] --csv fresh.csv [--first 0] [--frames N] [--fail-fast]\n"
                     "                [--width 3840 --height 2160] [--old studio/bin] [--new Prism/studio/bin]\n"
                     "Choose one subset. --stills (default) includes --samples (93) and --toggles (52).\n"
                     "--smoke (8), --sweep (7 at t=24), --dense (1920 classic frames), --all (2065).\n"
                     "--first indexes the chosen subset, starting at zero. frame is the 60 Hz pose.\n"
                     "Use --plan to list rows, --check to verify assets or --self-test for CPU tests only.\n"
                     "requested_time includes loop endpoints. shader_time is the wrapped phase.\n"
                     "lower_band_changed_pixels counts pixel centres at y >= 0.82, including floor reflections.\n"
                     "RGB8 only. Coordinates are zero-based, inclusive, or -1 on matching frames.\n"
                     "Exit 0 for equality, 1 for differences, 2 for an error.\n";
        return 0;
    }
    if (argc == 2 && std::wstring(argv[1]) == L"--self-test") {
        selfTest();
        return 0;
    }
    auto opt = parse(argc,argv);
    if (opt.listOnly) {
        std::cout << "frame,shader_time,lights,features,width,height," << metadataHeader << '\n';
        for (unsigned i=opt.first; i<opt.first+opt.frames; ++i) {
            describe(std::cout,opt,i);
            std::cout << ',';
            metadata(std::cout,opt,i);
            std::cout << '\n';
        }
        return 0;
    }
    verifyInputs(opt);
    if (opt.checkOnly) return 0;
    return run(opt);
} catch (const std::exception& e) {
    std::cerr << "MatrixCheck failed. " << e.what() << '\n';
    return 2;
}
