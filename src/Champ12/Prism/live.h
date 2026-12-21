#pragma once

namespace champ {
struct Params;
// A positive testFrames exercises the same swap chain without showing a window.
int live(Params p, unsigned features, bool debug, bool vsync, int testFrames);
}
