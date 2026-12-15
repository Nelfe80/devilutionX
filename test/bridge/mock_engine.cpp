// Test double only. No Rust simulation or game asset.
#include "platform/libretro/nelfe_engine_abi.h"
#include <filesystem>
#include <new>
#include <string>
#if defined(_WIN32)
#define API __declspec(dllexport)
#else
#define API __attribute__((visibility("default")))
#endif
#ifndef TEST_ABI
#define TEST_ABI 1
#endif
struct NelfeHandle { uint64_t tick = 0; NelfeWeather weather {}; };
extern "C" {
API uint32_t nelfe_abi_version() { return TEST_ABI; }
API int32_t nelfe_create(const uint8_t *p, size_t n, NelfeHandle **out) {
    *out = nullptr;
    if (!std::filesystem::is_regular_file(std::filesystem::path(std::u8string(reinterpret_cast<const char8_t *>(p), n)) / "mock-ok")) return -2;
    *out = new (std::nothrow) NelfeHandle;
    return *out ? 0 : -2;
}
API int32_t nelfe_destroy(NelfeHandle *h) { delete h; return 0; }
API int32_t nelfe_tick(const NelfeHandle *h, uint64_t *out) { *out = h->tick; return 0; }
API int32_t nelfe_set_weather(NelfeHandle *h, const NelfeWeather *w) { h->weather = *w; return 0; }
API int32_t nelfe_step(NelfeHandle *h, uint32_t minutes) { h->tick += minutes; return 0; }
API int32_t nelfe_sample(const NelfeHandle *h, float x, float, float, float, NelfeSample *out) {
    if (x < 0) return -2;
    *out = {};
    out->tick = h->tick;
    out->wind_m_s[0] = h->weather.wind_mm_s[0] / 1000.f;
    return 0;
}
}
