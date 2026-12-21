/* Champ / ABI 1. Windows x64, C or C++. One context per thread.
   A context owns its D3D12 device and queue. A null HWND selects offscreen
   operation. In window mode the handle is borrowed until champ_destroy.
   Runtime data and shaders/ are resolved relative to the HOST EXECUTABLE. */
#ifndef CHAMP_D3D12_C_API
#define CHAMP_D3D12_C_API
#include <stdint.h>
#ifdef CHAMP_EXPORT
#define CHAMP_PUBLIC __declspec(dllexport)
#else
#define CHAMP_PUBLIC __declspec(dllimport)
#endif
#ifdef __cplusplus
extern "C" {
#endif
typedef struct ChampContext ChampContext;
typedef struct ChampFrameV1 {
    uint32_t size;
    uint32_t light_count;
    float seconds;
    uint32_t options;
    uint32_t shaders;
} ChampFrameV1;
enum { CHAMP_INDIVIDUAL=1,CHAMP_NO_SHADOWS=2,CHAMP_NO_BOUNCE=4,CHAMP_NO_VSYNC=8 };
enum { CHAMP_BASELINE=0, CHAMP_WAVE=1, CHAMP_SKIP_EMPTY=2, CHAMP_INDEXED=4, CHAMP_LEAN=8 };
CHAMP_PUBLIC uint32_t champ_abi(void);
/* Return 0 for success. Diagnostic pointers are valid until the next call on this thread. */
CHAMP_PUBLIC const char* champ_error(void);
CHAMP_PUBLIC int champ_create(uint32_t width,uint32_t height,void* hwnd,ChampContext** result);
CHAMP_PUBLIC int champ_render(ChampContext*,const ChampFrameV1*);
/* Offscreen only. Supply a new absolute file path. Capture waits for the GPU. */
CHAMP_PUBLIC int champ_save_png(ChampContext*,const wchar_t* path);
CHAMP_PUBLIC int champ_destroy(ChampContext*);
#ifdef __cplusplus
}
#endif
#endif
