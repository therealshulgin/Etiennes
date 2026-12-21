// Use the original Silhouette.cso, D32 LESS, single sample and camera.
// Zero is the clear colour. The high bit distinguishes reflected winners.
#include "Field.hlsli"
uint CameraID(uint primitive : SV_PrimitiveID) : SV_Target {
    return (primitive+1u) | (mirror<<31u);
}
