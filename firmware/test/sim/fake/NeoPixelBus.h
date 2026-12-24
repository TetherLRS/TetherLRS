#pragma once
struct RgbColor { RgbColor(int) {} RgbColor(int, int, int) {} };
struct NeoRgbFeature {}; struct NeoGrbFeature {}; struct NeoEsp32Rmt0Ws2812xMethod {};
template <class F, class M> struct NeoPixelBus {
    NeoPixelBus(int, int) {}
    void Begin(void) {}
    void ClearTo(RgbColor) {}
    void Show(void) {}
};
