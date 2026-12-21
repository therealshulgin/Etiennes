#include "engine.h"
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
    unsigned pixels = 0, channels = 0, peak = 0;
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
    require(r.pixels == 3 && r.channels == 4 && r.peak == 255 &&
            r.count == std::array<unsigned,3>{2,1,1} && r.max == std::array<unsigned,3>{17,53,255} &&
            r.left == 1 && r.top == 0 && r.right == 6 && r.bottom == 2 &&
            r.x == 5 && r.y == 0 && r.oldRGB[1] == 53 && r.newRGB[0] == 1, "Wrong RGB statistics");
    for (size_t lane=0; lane<16; ++lane) {
        Pixels p(16, 0), q = p;
        q[lane] = 1;
        auto t = compare(p,q,4,1);
        require(t.channels == unsigned(lane%4 != 3), "Incorrect SSE2 channel mask");
    }
    std::cout << "CPU RGB self-test passed.\n";
}

struct Options {
    Path oldRoot, newRoot, csv;
    unsigned first = 0, frames = 0;
    bool failFast = false, checkOnly = false;
};

Options parse(int argc, wchar_t** argv) {
    std::array<wchar_t,32768> module{};
    DWORD size = GetModuleFileNameW(nullptr, module.data(), DWORD(module.size()));
    require(size && size < module.size(), "Cannot locate Exact.exe");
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
            require(lo <= n && n <= hi, "Invalid frame range");
            return n;
        };
        if (arg == L"--old") opt.oldRoot = value();
        else if (arg == L"--new") opt.newRoot = value();
        else if (arg == L"--first") opt.first = integer(0, length-1);
        else if (arg == L"--frames") opt.frames = integer(1, length);
        else if (arg == L"--fail-fast") opt.failFast = true;
        else if (arg == L"--check") opt.checkOnly = true;
        else if (arg == L"--csv") opt.csv = value();
        else throw std::runtime_error("Unknown flag. Use --help.");
    }
    if (!opt.frames) opt.frames = length - opt.first;
    require(opt.first + opt.frames <= length, "Trim exceeds the 3600-pose film");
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

Instance create(Instance (*factory)(const Path&), const Path& root, std::string& gpu) {
    std::ostringstream diagnostics;
    auto* out = std::cout.rdbuf(diagnostics.rdbuf());
    Instance instance;
    try {
        instance = factory(root);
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

float timeAt(unsigned frame) {
    // Preserve the clock of the complete cinematic export even for a trim.
    return float(double(frame)*(1./60.));
}

struct Report {
    std::unique_ptr<FILE,decltype(&fclose)> file{nullptr, &fclose};
    unsigned completed = 0, mismatches = 0, peak = 0;
    uint64_t changed = 0;
    explicit Report(const Path& path) {
        FILE* raw = nullptr;
        require(!_wfopen_s(&raw, path.c_str(), L"wx") && raw, "Cannot create CSV. Use a fresh file.");
        file.reset(raw);
        write("frame,shader_time,lights,features,width,height,changed_pixels,changed_channels,max_delta,"
              "changed_r,changed_g,changed_b,max_r,max_g,max_b,x_min,y_min,x_max,y_max,first_x,first_y,"
              "old_r,old_g,old_b,new_r,new_g,new_b\n");
    }
    void write(const std::string& line) {
        require(fputs(line.c_str(),file.get()) >= 0 && fflush(file.get()) == 0, "CSV write failed");
    }
    void record(unsigned frame, const Result& r) {
        std::ostringstream out;
        out << frame << ',' << std::setprecision(9) << timeAt(frame) << ',' << lights << ',' << features
            << ',' << width << ',' << height << ',' << r.pixels << ',' << r.channels << ',' << r.peak;
        for (auto n : r.count) out << ',' << n;
        for (auto n : r.max) out << ',' << n;
        for (int n : {r.left,r.top,r.right,r.bottom,r.x,r.y}) out << ',' << n;
        for (int n : r.oldRGB) out << ',' << n;
        for (int n : r.newRGB) out << ',' << n;
        out << '\n';
        write(out.str());
        ++completed;
        if (r.pixels) {
            if (!mismatches) std::cerr << "First RGB mismatch at frame " << frame << ", pixel ("
                                       << r.x << ',' << r.y << "), max delta " << r.peak << '\n';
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
    Report report(opt.csv);
    std::string adapter;
    std::cout << "Original Studio\n";
    auto old = create(original,opt.oldRoot,adapter);
    std::cout << "Prism Studio\n";
    auto next = create(prism,opt.newRoot,adapter);
    std::future<Result> pending;
    for (unsigned i=opt.first; i<opt.first+opt.frames; ++i) {
        const float time = timeAt(i);
        auto a = old->render(time);
        auto b = next->render(time);
        if (opt.failFast) {
            report.record(i, compare(a,b,width,height));
            if (report.mismatches) break;
        } else {
            // Only CPU comparison overlaps the next pair of renders. The GPU
            // instances stay on the calling thread, with separate fence domains.
            if (pending.valid()) report.record(i-1, pending.get());
            pending = std::async(std::launch::async, compare, std::move(a), std::move(b), width, height);
        }
    }
    if (pending.valid()) report.record(opt.first+opt.frames-1, pending.get());
    old->validate();
    next->validate();
    require(fclose(report.file.release()) == 0, "CSV close failed");
    require(report.completed == opt.frames || (opt.failFast && report.mismatches), "Incomplete comparison");
    std::cout << "Compared " << report.completed << " of " << opt.frames << " RGB8 frame pairs at 3840x2160"
              << ", different frames=" << report.mismatches << ", changed pixels=" << report.changed
              << ", max_delta=" << report.peak << '\n';
    return report.mismatches ? 1 : 0;
}
}

int wmain(int argc, wchar_t** argv) try {
    if (argc == 2 && std::wstring(argv[1]) == L"--help") {
        std::cout << "Exact.exe --csv fresh.csv [--first 0] [--frames 3600] [--fail-fast]\n"
                     "          [--old original/studio/bin] [--new Prism/studio/bin]\n"
                     "Exact.exe --check [--old path] [--new path]   CPU asset check only\n"
                     "Exact.exe --self-test                         CPU RGB tests only\n"
                     "RGB8 only. Coordinates are zero-based, inclusive, or -1 on matching frames.\n"
                     "Exit 0 for equality, 1 for differences, 2 for an error.\n";
        return 0;
    }
    if (argc == 2 && std::wstring(argv[1]) == L"--self-test") {
        selfTest();
        return 0;
    }
    auto opt = parse(argc,argv);
    verifyInputs(opt);
    if (opt.checkOnly) return 0;
    return run(opt);
} catch (const std::exception& e) {
    std::cerr << "Exact comparison failed. " << e.what() << '\n';
    return 2;
}
