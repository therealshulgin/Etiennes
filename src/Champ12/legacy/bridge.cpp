// Use the original D3D11 renderer, including its mesh loader and runtime shader compiler.
#define wmain champ_original_main
#include "../../Champ/Defile/Defile.cpp"
#undef wmain
#include <string_view>

namespace bridge {
struct Options {
    Param p{3840, 2160, 4096, 24.f};
    double start = 24., step = 0.;
    unsigned frames = 140, warmup = 64, depth = 1;
    Chemin csv, image;
};

static Options parse(int argc, wchar_t** argv) {
    Options opt;
    for (int i = 1; i < argc; ++i) {
        const std::wstring arg = argv[i];
        auto value = [&]() -> std::wstring {
            if (++i >= argc || !*argv[i] || std::wstring_view(argv[i]).starts_with(L"--"))
                throw std::runtime_error("Missing option value");
            return argv[i];
        };
        auto count = [&](unsigned low, unsigned high) {
            auto s = value();
            size_t end = 0;
            auto n = std::stoll(s, &end);
            if (end != s.size() || n < low || n > high)
                throw std::runtime_error("Integer option outside supported range");
            return unsigned(n);
        };
        auto seconds = [&]() {
            auto s = value();
            size_t end = 0;
            double t = std::stod(s, &end);
            if (end != s.size() || !std::isfinite(t)) throw std::runtime_error("Invalid time");
            return t;
        };
        if (arg == L"--bench") continue;
        else if (arg == L"--width") opt.p.w = count(1, 16384);
        else if (arg == L"--height") opt.p.h = count(1, 16384);
        else if (arg == L"--lights") opt.p.m = count(1, cellules);
        else if (arg == L"--frames") opt.frames = count(1, 100000);
        else if (arg == L"--warmup") opt.warmup = count(0, 100000);
        else if (arg == L"--time") opt.start = seconds();
        else if (arg == L"--step") opt.step = seconds();
        else if (arg == L"--depth") opt.depth = count(1, 3);
        else if (arg == L"--features") {
            if (count(0, UINT_MAX)) throw std::runtime_error("DX11 requires --features 0");
        }
        else if (arg == L"--individual") opt.p.reference = 1;
        else if (arg == L"--no-shadows") opt.p.ombresOff = 1;
        else if (arg == L"--no-gi") opt.p.indirect = 0;
        else if (arg == L"--csv") opt.csv = std::filesystem::absolute(value()).lexically_normal();
        else if (arg == L"--png") opt.image = std::filesystem::absolute(value()).lexically_normal();
        else throw std::runtime_error("Unknown option, see --help");
    }
    if (opt.depth != 1 && opt.depth != 3) throw std::runtime_error("--depth must be 1 or 3");
    if (!std::isfinite(opt.start + (std::max(opt.warmup, opt.frames)-1) * opt.step))
        throw std::runtime_error("Animation time overflow");
    opt.p.temps = tempsImage(opt.start);
    if (!opt.csv.empty() && !_wcsicmp(opt.csv.c_str(), opt.image.c_str()))
        throw std::runtime_error("CSV and PNG paths must differ");
    for (const auto& path : {opt.csv, opt.image}) {
        if (!path.empty() && (std::filesystem::exists(path) || !std::filesystem::is_directory(path.parent_path())))
            throw std::runtime_error("Choose a new output file in an existing directory");
    }
    return opt;
}

// WIC opens a filename for writing. Encode beside the target, then publish the
// completed file with a non-replacing rename. The same rule applies to the CSV.
struct Output {
    wchar_t temporary[MAX_PATH]{};
    explicit Output(const Chemin& target) {
        if (!GetTempFileNameW(target.parent_path().c_str(), L"c11", 0, temporary))
            throw std::runtime_error("Cannot create temporary output");
    }
    ~Output() { if (*temporary) DeleteFileW(temporary); }
    void publish(const Chemin& target) {
        if (!MoveFileExW(temporary, target.c_str(), MOVEFILE_WRITE_THROUGH))
            throw std::runtime_error("Cannot publish output without replacing an existing file");
        *temporary = 0;
    }
};

struct Row {
    UINT64 frequency, t[4], begin, end;
};
struct Slot {
    ComPtr<ID3D11Query> disjoint, stamp[4];
};
static UINT64 now() {
    LARGE_INTEGER tick;
    if (!QueryPerformanceCounter(&tick)) throw std::runtime_error("QueryPerformanceCounter");
    return tick.QuadPart;
}

static void run(const Options& opt) {
    Param p = opt.p;
    Defile renderer(p);
    auto* ctx = renderer.ctx.Get();
    auto query = [&](D3D11_QUERY type) {
        D3D11_QUERY_DESC desc{type, 0};
        ComPtr<ID3D11Query> q;
        verifier(renderer.gpu->CreateQuery(&desc, &q), "CreateQuery");
        return q;
    };
    std::vector<Slot> slots(opt.depth);
    for (auto& s : slots) {
        s.disjoint = query(D3D11_QUERY_TIMESTAMP_DISJOINT);
        for (auto& q : s.stamp) q = query(D3D11_QUERY_TIMESTAMP);
    }
    std::vector<Row> records(std::max(opt.frames, opt.warmup));
    auto wait = [&](ID3D11Query* q, auto& data) {
        HRESULT hr;
        while ((hr = ctx->GetData(q, &data, sizeof data, D3D11_ASYNC_GETDATA_DONOTFLUSH)) == S_FALSE)
            SwitchToThread();
        verifier(hr, "GetData");
    };
    auto retire = [&](unsigned i) {
        auto& s = slots[i % opt.depth];
        Row& r = records[i];
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT state{};
        wait(s.disjoint.Get(), state);
        for (unsigned j = 0; j < 4; ++j) wait(s.stamp[j].Get(), r.t[j]);
        r.frequency = state.Frequency;
        if (state.Disjoint || !r.frequency || r.t[0] >= r.t[1] || r.t[1] >= r.t[2] || r.t[2] >= r.t[3])
            throw std::runtime_error("Disjoint or invalid GPU timestamps");
    };
    auto batch = [&](unsigned n) {
        for (unsigned i = 0; i < n; ++i) {
            // Only reuse a slot after its previous occupant has retired.
            if (i >= opt.depth) retire(i - opt.depth);
            auto& s = slots[i % opt.depth];
            Row& row = records[i];
            p.temps = tempsImage(opt.start + i * opt.step);
            row.begin = now();
            ctx->Begin(s.disjoint.Get());
            ctx->End(s.stamp[0].Get());
            renderer.dessiner(p, s.stamp[1].Get(), s.stamp[2].Get());
            ctx->End(s.stamp[3].Get());
            ctx->End(s.disjoint.Get());
            ctx->Flush();
            row.end = now();
        }
        for (unsigned i = n - std::min(n, opt.depth); i < n; ++i) retire(i);
    };

    LARGE_INTEGER qpc{};
    if (!QueryPerformanceFrequency(&qpc) || qpc.QuadPart <= 0)
        throw std::runtime_error("QueryPerformanceFrequency");
    batch(opt.warmup);
    const UINT64 start = now();
    batch(opt.frames);
    const UINT64 end = now();

    if (!opt.image.empty()) {
        Output image(opt.image);
        png(image.temporary, p, renderer.relire(renderer.image.Get(), 4));
        image.publish(opt.image);
    }
    auto write = [&](std::ostream& out) {
        out << "frame,frequency_hz,t0,t1,t2,t3,t4,qpc_hz,submit_start,submit_end,batch_start,batch_end\n";
        for (unsigned i = 0; i < opt.frames; ++i) {
            const auto& r = records[i];
            // No separate field timestamp in the unmodified DX11 renderer.
            out << i << ',' << r.frequency << ',' << r.t[0] << ',' << r.t[0] << ','
                << r.t[1] << ',' << r.t[2] << ',' << r.t[3] << ',' << qpc.QuadPart << ','
                << r.begin << ',' << r.end << ',' << start << ',' << end << '\n';
        }
        if (!out.flush()) throw std::runtime_error("CSV write failed");
    };
    if (opt.csv.empty()) write(std::cout);
    else {
        Output csv(opt.csv);
        std::ofstream out(Chemin(csv.temporary), std::ios::binary);
        write(out);
        out.close();
        if (!out) throw std::runtime_error("CSV close failed");
        csv.publish(opt.csv);
    }
}
}

int wmain(int argc, wchar_t** argv) try {
    if (argc == 2 && std::wstring_view(argv[1]) == L"--help") {
        std::cout << "Champ11.exe --bench [--width 3840] [--height 2160] [--lights 4096] [--time 24]\n"
                     "  [--frames 140] [--warmup 64] [--depth 1|3] [--step 0] [--features 0]\n"
                     "  [--individual] [--no-shadows] [--no-gi] [--csv path] [--png path]\n";
        return 0;
    }
    const auto opt = bridge::parse(argc, argv);
    verifier(CoInitializeEx(nullptr, COINIT_MULTITHREADED), "CoInitializeEx");
    struct ComScope { ~ComScope() { CoUninitialize(); } } scope;
    bridge::run(opt);
    return 0;
} catch (const std::exception& e) {
    std::cerr << "Champ11 failed: " << e.what() << '\n';
    return 1;
}
