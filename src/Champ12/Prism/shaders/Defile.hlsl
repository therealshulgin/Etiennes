// Compile one entry point at a time. See build-shaders.ps1.
// The field has 64 x 64 emitter cells and 8 + 128 shadow origins.
#include "Field.hlsli"
#if defined(SHADOW) || defined(DIRECT)
#include "Visibility.hlsli"
#endif
#if defined(MANNEQUIN) || defined(RENDRE)
#include "Gallery.hlsli"
#include "Resolve.hlsli"
#endif
