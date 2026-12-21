#include "renderer.h"
#include "live.h"
#include <mmsystem.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <iterator>
#include <stdexcept>
#include <string>
#ifdef CHAMP_STUDIO
#include <cwchar>
#endif

namespace champ {
namespace {
using Clock = std::chrono::steady_clock;
constexpr wchar_t windowClass[] = L"Champ12Viewer";
constexpr DWORD frameStyle = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
constexpr unsigned counts[] = {1, 8, 64, 256, 512, 1024, 2048, 4096};
constexpr double rates[] = {0.25, 0.5, 1.0, 2.0};
constexpr const wchar_t* rateLabels[] = {L"0.25x", L"0.5x", L"1x", L"2x"};

// Use the original D3D11 sweep, including the long holds at each light count.
unsigned sweep(float time) {
    const unsigned i = std::min(7u, unsigned(time / 4.f));
    const float u = std::clamp((time - 4.f*i - 2.7f) / 1.3f, 0.f, 1.f);
    return unsigned(std::round(counts[i] + u*u*(3.f - 2.f*u) *
                               (float(counts[std::min(7u,i+1)]) - counts[i])));
}

#ifdef CHAMP_STUDIO
// An owned, non-activating layered popup stays above the flip-model child
// without forcing the viewer above other applications. No GPU readback.
struct StudioMeter {
    static constexpr wchar_t name[] = L"Champ12StudioMeter";
    HWND panel = nullptr;
    HINSTANCE instance = GetModuleHandleW(nullptr);
    ATOM registered = 0;
    HFONT number = nullptr, label = nullptr;
    int width = 0, height = 0, margin = 0;
    bool enabled = true, paused = false;
    LARGE_INTEGER hz{}, start{};
    unsigned calls = 0;
    int fps = 0;

    ~StudioMeter() {
        if (panel) DestroyWindow(panel);
        if (registered) UnregisterClassW(name, instance);
        if (number) DeleteObject(number);
        if (label) DeleteObject(label);
    }

    void paint(HWND wnd) const {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(wnd, &ps);
        RECT r{};
        GetClientRect(wnd, &r);
        const auto brush = static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
        SetDCBrushColor(dc, RGB(18, 24, 27));
        FillRect(dc, &r, brush);
        SetBkMode(dc, TRANSPARENT);
        const auto prev = SelectObject(dc, label);
        SetTextColor(dc, RGB(247, 204, 139));
        if (paused) {
            DrawTextW(dc, L"PAUSED", -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        } else {
            RECT units = r;
            units.left = width*62/100;
            DrawTextW(dc, L"FPS", -1, &units, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            wchar_t value[24] = L"\u00b7\u00b7\u00b7";
            if (fps > 0) swprintf_s(value, L"%d", fps);
            SelectObject(dc, number);
            SetTextColor(dc, RGB(250, 250, 246));
            r.right = units.left - margin/2;
            DrawTextW(dc, value, -1, &r, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        }
        SelectObject(dc, prev);
        EndPaint(wnd, &ps);
    }

    static LRESULT CALLBACK proc(HWND wnd, UINT msg, WPARAM w, LPARAM l) {
        if (msg == WM_NCCREATE) {
            auto* create = reinterpret_cast<CREATESTRUCTW*>(l);
            SetWindowLongPtrW(wnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        }
        auto* meter = reinterpret_cast<StudioMeter*>(GetWindowLongPtrW(wnd, GWLP_USERDATA));
        if (meter) switch (msg) {
        case WM_NCHITTEST: return HTTRANSPARENT;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: meter->paint(wnd); return 0;
        case WM_NCDESTROY: meter->panel = nullptr; break;
        }
        return DefWindowProcW(wnd, msg, w, l);
    }

    void create(HWND owner) {
        WNDCLASSW cls{};
        cls.hInstance = instance;
        cls.lpszClassName = name;
        cls.lpfnWndProc = proc;
        registered = RegisterClassW(&cls);
        if (!registered || !QueryPerformanceFrequency(&hz) || !hz.QuadPart)
            throw std::runtime_error("Cannot initialize the Studio FPS counter");
        const int dpi = int(GetDpiForWindow(owner));
        const auto scale = [dpi](int px) { return MulDiv(px, dpi, 96); };
        width = scale(100);
        height = scale(34);
        margin = scale(14);
        const auto font = [&](int px) {
            return CreateFontW(-scale(px), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                               OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                               DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
        };
        number = font(20);
        label = font(12);
        panel = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
            name, nullptr, WS_POPUP | WS_DISABLED, 0, 0, width, height, owner, nullptr, instance, this);
        if (!panel || !number || !label || !SetLayeredWindowAttributes(panel, 0, 233, LWA_ALPHA))
            throw std::runtime_error("Cannot create the Studio FPS counter");
        HRGN corners = CreateRoundRectRgn(0, 0, width+1, height+1, scale(12), scale(12));
        if (corners && !SetWindowRgn(panel, corners, FALSE)) DeleteObject(corners);
    }

    void place(HWND owner, HWND target) const {
        if (!panel) return;
        RECT area{};
        if (!enabled || IsIconic(owner) || !IsWindowVisible(owner) || !GetWindowRect(target, &area) ||
            area.right-area.left < width+2*margin || area.bottom-area.top < height+2*margin) {
            ShowWindow(panel, SW_HIDE);
            return;
        }
        SetWindowPos(panel, nullptr, area.right-width-margin, area.bottom-height-margin, 0, 0,
                     SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_SHOWWINDOW);
    }

    void reset(bool pause) {
        if (!panel) return;
        paused = pause;
        calls = 0;
        fps = 0;
        QueryPerformanceCounter(&start);
        InvalidateRect(panel, nullptr, FALSE);
    }

    bool presented() {
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        ++calls;
        const auto ticks = now.QuadPart-start.QuadPart;
        if (ticks < hz.QuadPart/2) return false;
        fps = int(std::round(double(calls)*double(hz.QuadPart)/double(ticks)));
        start = now;
        calls = 0;
        InvalidateRect(panel, nullptr, FALSE);
        return true;
    }
};
#endif

struct Viewer {
    Params& p;
    unsigned features;
    bool vsync, hidden;
    bool paused = false, autoCount = false, playing = false, fullscreen = false;
    bool help = false, quit = false, dirty = true, resetClock = true;
    int speed = 2;
    HWND frame = nullptr, target = nullptr;
    HINSTANCE instance = GetModuleHandleW(nullptr);
    ATOM registered = 0;
    WINDOWPLACEMENT saved{sizeof(WINDOWPLACEMENT)};
    std::wstring wav;
    HFONT font = nullptr;
    int footer = 0;
#ifdef CHAMP_STUDIO
    StudioMeter meter;
    unsigned savedWave = 0;
#endif

    Viewer(Params& input, unsigned mask, bool sync, bool test)
        : p(input), features(mask), vsync(sync), hidden(test) {}
    ~Viewer() {
        if (playing) PlaySoundW(nullptr, nullptr, 0);
        if (frame) DestroyWindow(frame);
        if (registered) UnregisterClassW(windowClass, instance);
        if (font) DeleteObject(font);
    }

    // The swap chain always targets exactly p.w x p.h. Move the child HWND
    // within the matte instead of resizing GPU resources or stretching the shot.
    void layout() {
#ifdef CHAMP_STUDIO
        if (target && IsIconic(frame)) meter.place(frame, target);
#endif
        if (!target || IsIconic(frame)) return;
        RECT r{};
        GetClientRect(frame, &r);
        const int w = std::max<int>(1, r.right);
        const int h = std::max<int>(1, r.bottom);
        const int unit = GetSystemMetrics(SM_CYMENU);
#ifdef CHAMP_STUDIO
        footer = help ? std::min(h/2, (w < 38*unit ? 8 : 6)*unit) : 0;
#else
        footer = help ? std::min(h/2, (w < 38*unit ? 7 : 5)*unit) : 0;
#endif
        const double scale = std::min(double(w)/p.w, double(h-footer)/p.h);
        const int x = std::max(1, int(std::round(scale*p.w)));
        const int y = std::max(1, int(std::round(scale*p.h)));
        SetWindowPos(target, nullptr, (w-x)/2, (h-footer-y)/2, x, y,
                     SWP_NOZORDER | SWP_NOACTIVATE);
#ifdef CHAMP_STUDIO
        meter.place(frame, target);
#endif
        InvalidateRect(frame, nullptr, FALSE);
        dirty = true;
    }

    void toggleFullscreen() {
        if (!fullscreen) {
            MONITORINFO m{sizeof(MONITORINFO)};
            if (!GetWindowPlacement(frame, &saved) ||
                !GetMonitorInfoW(MonitorFromWindow(frame, MONITOR_DEFAULTTONEAREST), &m)) return;
            const RECT r = m.rcMonitor;
            SetWindowLongPtrW(frame, GWL_STYLE, WS_POPUP | WS_VISIBLE | WS_CLIPCHILDREN);
            SetWindowPos(frame, HWND_TOP, r.left, r.top, r.right-r.left, r.bottom-r.top, SWP_FRAMECHANGED);
        } else {
            SetWindowLongPtrW(frame, GWL_STYLE, frameStyle | WS_VISIBLE);
            SetWindowPlacement(frame, &saved);
            SetWindowPos(frame, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
        }
        fullscreen = !fullscreen;
        layout();
    }

    void key(WPARAM k) {
        switch (k) {
        case VK_ESCAPE: quit = true; break;
        case VK_SPACE: paused = !paused; resetClock = true; break;
#ifdef CHAMP_STUDIO
        case 'C':
            features = (features & Cinema) | ((features & ~Cinema) ? 0u : Optimized);
            savedWave = 0;
            break;
        case 'H':
            features = (features & Cinema) | (features & Detail ? Resolve : Optimized);
            savedWave = 0;
            break;
        case 'L':
            // Cinema has its own integration shader. Restore a custom wave
            // permutation when returning to the regular choreography.
            if (features & Cinema) features = (features & ~Cinema) | savedWave;
            else {
                savedWave = features & Integrate;
                features = (features & ~Integrate) | Cinema;
            }
            break;
        case VK_F2:
            meter.enabled = !meter.enabled;
            meter.place(frame, target);
            break;
#else
        case 'C': features = features == Optimized ? 0u : Optimized; break;
#endif
        case 'R': p.reference ^= 1u; break;
        case 'G': p.indirect ^= 1u; break;
        case 'O': p.ombresOff ^= 1u; break;
        case 'A': p.uniforme ^= 1u; break;
        case 'P': p.uniforme ^= 2u; break;
        case 'I': p.groupe = (p.groupe+1)%3; break;
        case 'V': autoCount = !autoCount; break;
        case 'M': {
            autoCount = false;
            auto next = std::upper_bound(std::begin(counts), std::end(counts), p.m);
            p.m = next == std::end(counts) ? counts[0] : *next;
            break;
        }
        case 'B':
            if (!wav.empty()) {
                if (playing) PlaySoundW(nullptr, nullptr, 0);
                playing = !playing && PlaySoundW(wav.c_str(), nullptr,
                    SND_ASYNC | SND_FILENAME | SND_LOOP | SND_NODEFAULT);
            }
            break;
        case 'T': vsync = !vsync; break;
        case 'F': toggleFullscreen(); break;
        case VK_F1: help = !help; layout(); break;
        default:
            if (k == VK_ADD || k == VK_OEM_PLUS || k == LOBYTE(VkKeyScanW(L'+')))
                speed = std::min(speed+1, 3);
            else if (k == VK_SUBTRACT || k == VK_OEM_MINUS || k == LOBYTE(VkKeyScanW(L'-')))
                speed = std::max(speed-1, 0);
            else return;
        }
        dirty = true;
    }

    void caption(int fps) {
        using std::to_wstring;
#ifdef CHAMP_STUDIO
        std::wstring title = L"D\u00c9FIL\u00c9   /   Studio   |   ";
        const unsigned mask = features & ~Cinema;
        title += mask == Optimized ? L"Optimized" : mask == Resolve ? L"Indexed" :
                 mask ? L"Custom" : L"Baseline";
        if (mask & Detail) title += p.groupe || p.reference || p.ombresOff ? L"  HD idle" : L"  HD shadows";
        title += features & Cinema ? L"  /  Cinema 60s" : L"  /  Classic 32s";
        if (!meter.enabled) fps = 0;
#else
        std::wstring title = L"D\u00c9FIL\u00c9   /   DX12   |   ";
        title += features == Optimized ? L"Optimized" : features ? L"Custom" : L"Baseline";
#endif
        title += p.reference ? L"  /  Individual" : L"  /  Grouped";
        title += L"   |   " + to_wstring(p.m) + (p.m == 1 ? L" light" : L" lights");
        if (autoCount) title += L"  sweep";
        if (p.groupe) title += p.groupe == 1 ? L"  solo 8" : L"  solo 1";
        if (p.uniforme & 1u) title += L"  no accents";
        if (p.uniforme & 2u) title += L"  normalized";
        if (!p.indirect) title += L"  direct only";
        if (p.ombresOff) title += L"  shadows off";
        title += L"   |   " + to_wstring(p.w) + L" \u00d7 " + to_wstring(p.h) + L"   ";
        title += rateLabels[speed];
        if (playing) title += L"   Music";
        if (vsync) title += L"   VSync";
        if (paused) title += L"   Paused";
        else if (fps > 0) title += L"   " + to_wstring(fps) + L" fps";
        title += L"   |   F1 controls";
        SetWindowTextW(frame, title.c_str());
        if (help) InvalidateRect(frame, nullptr, FALSE);
    }

    void paint() {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(frame, &ps);
        FillRect(dc, &ps.rcPaint, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        if (help && footer) {
            RECT r{};
            GetClientRect(frame, &r);
            r.left += 10; r.right -= 10; r.top = r.bottom-footer+6;
            const auto prev = SelectObject(dc, font ? font : GetStockObject(DEFAULT_GUI_FONT));
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(248,208,149));
            wchar_t state[512]{};
            GetWindowTextW(frame, state, int(std::size(state)));
            r.top += DrawTextW(dc, state, -1, &r, DT_CENTER | DT_SINGLELINE | DT_END_ELLIPSIS) + 6;
            SetTextColor(dc, RGB(223,226,231));
            DrawTextW(dc, L"C  Baseline / optimized     R  Grouped / individual     M  Lights     V  Sweep     "
                          L"I  All / 8 / 1     A  Accents     P  Normalize     G  Bounce     O  Shadows\n"
#ifdef CHAMP_STUDIO
                          L"L  Cinema / classic     H  Detailed shadows     F2  FPS counter\n"
#endif
                          L"Space  Pause     + / \u2212  Speed     B  Music     T  VSync     F  Fullscreen     "
                          L"F1  Hide controls     Esc  Quit",
                       -1, &r, DT_CENTER | DT_WORDBREAK);
            SelectObject(dc, prev);
        }
        EndPaint(frame, &ps);
    }

    static LRESULT CALLBACK proc(HWND wnd, UINT msg, WPARAM w, LPARAM l) {
        if (msg == WM_NCCREATE) {
            auto* create = reinterpret_cast<CREATESTRUCTW*>(l);
            SetWindowLongPtrW(wnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        }
        auto* v = reinterpret_cast<Viewer*>(GetWindowLongPtrW(wnd, GWLP_USERDATA));
        if (v) switch (msg) {
        case WM_CLOSE: v->quit = true; return 0;
        case WM_NCDESTROY: v->frame = nullptr; v->quit = true; break;
        case WM_SIZE: v->layout(); v->resetClock = true; return 0;
#ifdef CHAMP_STUDIO
        case WM_MOVE: v->meter.place(wnd, v->target); break;
        case WM_SHOWWINDOW:
            if (!w && v->meter.panel) ShowWindow(v->meter.panel, SW_HIDE);
            break;
#endif
        case WM_EXITSIZEMOVE: v->resetClock = true; return 0;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: v->paint(); return 0;
        case WM_KEYDOWN:
            if (!v->hidden && !(l & (1L<<30))) v->key(w);
            return 0;
        case WM_SYSKEYDOWN:
            if (w == VK_RETURN && (l & (1L<<29))) {
                if (!v->hidden && !(l & (1L<<30))) v->key('F');
                return 0;
            }
            break;
        }
        return DefWindowProcW(wnd, msg, w, l);
    }

    void create() {
        WNDCLASSW cls{};
        cls.hInstance = instance;
        cls.lpszClassName = windowClass;
        cls.lpfnWndProc = proc;
        cls.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
        registered = RegisterClassW(&cls);
        if (!registered) throw std::runtime_error("Cannot register the Champ window");
        RECT desktop{};
        if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &desktop, 0))
            throw std::runtime_error("Cannot determine the work area");
        const LONG w = desktop.right-desktop.left, h = desktop.bottom-desktop.top;
        const double scale = std::min({1., .94*w/p.w, .88*h/p.h});
        RECT r{0, 0, std::max(1L,LONG(p.w*scale)), std::max(1L,LONG(p.h*scale))};
        if (!AdjustWindowRect(&r, frameStyle, FALSE)) throw std::runtime_error("AdjustWindowRect");
        const LONG x = r.right-r.left, y = r.bottom-r.top;
        frame = CreateWindowExW(0, windowClass, L"Champ DX12", frameStyle,
            desktop.left+(w-x)/2, desktop.top+(h-y)/2, x, y, nullptr, nullptr, instance, this);
        if (!frame) throw std::runtime_error("Cannot create the viewer");
        // A bare child with no class brush keeps GDI out of the flip-model
        // surface, including when a paused frame is uncovered.
        target = CreateWindowExW(0, windowClass, nullptr, WS_CHILD | WS_DISABLED | WS_VISIBLE,
                                 0, 0, 1, 1, frame, nullptr, instance, nullptr);
        if (!target) throw std::runtime_error("Cannot create the presentation surface");
        layout();
        if (hidden) return;
#ifdef CHAMP_STUDIO
        meter.create(frame);
#endif
        NONCLIENTMETRICSW metrics{sizeof(NONCLIENTMETRICSW)};
        if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0))
            font = CreateFontIndirectW(&metrics.lfMessageFont);
        wchar_t value[2]{};
        autoCount = GetEnvironmentVariableW(L"CHAMP_VAGUE", value, 2) == 1 && value[0] == L'1';
        std::wstring path(32768, L'\0');
        const auto size = GetModuleFileNameW(nullptr, path.data(), DWORD(path.size()));
        if (size && size < path.size()) {
            path.resize(size);
            const auto file = std::filesystem::path(path).parent_path() / L"Defile.wav";
            if (GetFileAttributesW(file.c_str()) != INVALID_FILE_ATTRIBUTES) wav = file.native();
        }
    }
};
} // namespace

int live(Params p, unsigned features, bool debug, bool vsync, int testFrames) {
    if (!p.w || !p.h || !std::isfinite(p.temps) || testFrames < 0)
        throw std::invalid_argument("Invalid viewer settings");
    SetProcessDPIAware();
    Viewer ui(p, features, vsync, testFrames > 0);
    ui.create();
    Renderer renderer(p, ui.target, debug);
    if (!ui.hidden) ShowWindow(ui.frame, SW_SHOW);
#ifdef CHAMP_STUDIO
    ui.meter.place(ui.frame, ui.target);
    auto last = Clock::now(), nextCaption = last;
    bool cinema = (features & Cinema) != 0;
    double sweepOffset = 0;
    int testIndex = 0;
    double time = p.temps;
#else
    auto last = Clock::now(), epoch = last, nextCaption = last;
    double time = p.temps;
    int frames = 0, fps = 0, testIndex = 0;
#endif
    unsigned shownCount = 0;
    while (!ui.quit) {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { ui.quit = true; break; }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (ui.quit) break;
        if (!ui.hidden && (IsIconic(ui.frame) || (ui.paused && !ui.dirty))) {
            WaitMessage();
            continue;
        }
        const auto now = Clock::now();
        if (ui.resetClock) {
#ifdef CHAMP_STUDIO
            last = now;
            ui.meter.reset(ui.paused);
#else
            last = epoch = now;
            frames = fps = 0;
#endif
            ui.resetClock = false;
        }
#ifdef CHAMP_STUDIO
        const bool nextCinema = (ui.features & Cinema) != 0;
        const double period = nextCinema ? 60. : 32.;
        if (nextCinema != cinema) {
            // Studio starts a quarter wave ahead of classic. Preserve lamp
            // positions and the optional count sweep, even when paused.
            const double shift = cinema ? 8. : -8.;
            time = (time * (cinema ? 32./60. : 1.) + shift) * (period/32.);
            if (ui.autoCount) sweepOffset = std::fmod(sweepOffset-shift+32., 32.);
            cinema = nextCinema;
        }
        if (!ui.paused) {
            const double dt = ui.hidden ? (testIndex ? 1./60. : 0.) : std::chrono::duration<double>(now-last).count();
            time += dt*rates[ui.speed];
        }
        last = now;
        time = std::fmod(time, period);
        if (time < 0.) time += period;
        p.temps = float(time);
        if (p.temps >= period) p.temps = 0;
        if (ui.autoCount) p.m = sweep(float(std::fmod(time*32./period+sweepOffset, 32.)));
        else sweepOffset = 0;
        if (!ui.hidden && (ui.dirty || (p.m != shownCount && now >= nextCaption))) {
            ui.caption(ui.meter.fps);
            shownCount = p.m;
            nextCaption = now + std::chrono::milliseconds(100);
        }
#else
        if (!ui.paused) {
            const double dt = ui.hidden ? (testIndex ? 1./60. : 0.) : std::chrono::duration<double>(now-last).count();
            time = std::fmod(time + dt*rates[ui.speed], 32.);
            if (time < 0.) time += 32.;
            p.temps = float(time);
            if (p.temps >= 32.f) p.temps = 0;
        }
        last = now;
        if (ui.autoCount) p.m = sweep(p.temps);
        if (!ui.hidden) {
            const double elapsed = std::chrono::duration<double>(now-epoch).count();
            if (elapsed >= 1.) {
                fps = int(frames/elapsed + .5);
                frames = 0;
                epoch = now;
                ui.dirty = true;
            }
            if (ui.dirty || (p.m != shownCount && now >= nextCaption)) {
                ui.caption(fps);
                shownCount = p.m;
                nextCaption = now + std::chrono::milliseconds(100);
            }
        }
#endif
        ui.dirty = false;
        renderer.display(p, ui.features, ui.vsync);
#ifdef CHAMP_STUDIO
        if (!ui.hidden && !ui.paused && ui.meter.presented()) ui.dirty = true;
#else
        ++frames;
#endif
        if (ui.hidden && ++testIndex == testFrames) break;
    }
    renderer.validate();
    if (ui.hidden && testIndex != testFrames) throw std::runtime_error("Interrupted viewer smoke test");
    return 0;
}
} // namespace champ
