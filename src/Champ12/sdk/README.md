# Render a gallery frame from C

[Developer guide](../../README.md#quick-start) · [Header](champ.h) · [Complete C example](example.c) · [Implementation](champ.cpp) · [Roadmap](../../../ROADMAP.md#making-it-easy-to-adopt)

This Windows x64 sample lets a C or C++ application drive the bundled gallery. It uses the base Direct3D 12 renderer and the Classic lighting cue. The public C interface is version 1. Its exported functions retain the `champ_` prefix.

## Get a first image

Install the [Windows build tools](../../README.md#quick-start), open PowerShell in the repository root and run the following command.

```powershell
.\tools\quickstart.ps1 -Target CExample -Run
```

The script prints the path to a fresh PNG in `src/Champ12/sdk/demo/`. Expect a 3840 × 2160 frame at 24 seconds with 4,096 lamps. Each run uses a new filename. To repeat the capture without compiling, pass a fresh absolute output path to the executable.

```powershell
$output = Join-Path $env:TEMP ("Etiennes-" + [guid]::NewGuid().ToString('N') + ".png")
.\src\Champ12\sdk\demo\example.exe $output
if ($LASTEXITCODE) { throw 'Capture failed' }
Get-Item -LiteralPath $output
```

## Change one setting

In [example.c](example.c), replace the frame initializer with the following line and rerun the quick start command.

```c
ChampFrameV1 frame = {sizeof(ChampFrameV1), 4096, 24.0f, CHAMP_NO_SHADOWS, CHAMP_INDEXED};
```

Compare the two PNGs at the same pose. Set the fourth field back to `0` to restore shadows. The options also include `CHAMP_NO_BOUNCE`, `CHAMP_INDIVIDUAL` and `CHAMP_NO_VSYNC`. Individual evaluation can be expensive at high counts. VSync applies to windowed rendering.

## Call the DLL from your host

1. Include [champ.h](champ.h) and link against `demo/champ.lib`. Check that `champ_abi()` returns `1`.
2. Call `champ_create` once. Pass a null window handle for offscreen use. For interactive use, pass a valid HWND and keep the window alive until the context is destroyed.
3. Set the struct size, lamp count (1–4,096), time in seconds, options and shader flags. Call `champ_render` for each frame. The Classic cue wraps every 32 seconds.
4. For offscreen captures, call `champ_save_png` after a successful render. It waits for the GPU and needs an existing writable directory and an unused absolute filename.
5. Call `champ_destroy` on the creating thread. Use one context per thread. Check the return code of each operation and read `champ_error()` immediately on failure.

Keep the following files **beside your host executable**. Runtime paths are relative to that executable, even when the DLL lives elsewhere.

```text
YourHost.exe
champ.dll
placement.txt
pose0.bin … pose3.bin
ombre0.bin … ombre3.bin
shaders/                  All compiled shaders from sdk/demo/shaders/
```

Use the shaders from this sample. The Prism viewer has a different shader set. The [code license](../../../LICENSE-CODE.md) excludes the gallery models and media.

## Integration boundary

Each context creates its own Direct3D 12 device and queue. The host can control the built-in animation and render settings. Passing your own light list, meshes, camera or GPU buffers requires a future interface. The [first planned integration](../../../ROADMAP.md#making-it-easy-to-adopt) will let a host group its own lights while keeping its existing shading and shadows.
