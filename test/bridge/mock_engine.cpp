// Test double only. No Rust simulation or game asset.
#include "platform/libretro/nelfe_engine_abi.h"
#include "platform/libretro/nelfe_world_abi.h"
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

struct NelfeWorldHandle { uint64_t tick=0; NelfeWeather weather {}; };
extern "C" {
API uint32_t nelfe_world_extension_version() { return 1; }
API int32_t nelfe_world_create(const uint8_t *,size_t,const uint8_t *config,size_t n,NelfeWorldHandle **out) {
    *out=nullptr;
    if (std::string(reinterpret_cast<const char *>(config), n)!="fixture") return -2;
    *out=new (std::nothrow) NelfeWorldHandle;
    return *out ? 0 : -2;
}
API int32_t nelfe_world_destroy(NelfeWorldHandle *h) { delete h;return 0; }
API int32_t nelfe_world_set_weather(NelfeWorldHandle *h,const NelfeWeather *w) { h->weather=*w;return 0; }
API int32_t nelfe_world_step(NelfeWorldHandle *h,uint32_t m) { h->tick+=m;return 0; }
API int32_t nelfe_world_sample(const NelfeWorldHandle *h,float x,float,float,float,NelfeWorldSample *out) {
    if (x<0) return -2;
    *out={};out->base.tick=h->tick;out->base.wind_m_s[0]=h->weather.wind_mm_s[0]/1000.f;
    out->current_m_s[1]=-1.f;out->flags=1;return 0;
}
API int32_t nelfe_world_copy_debris(const NelfeWorldHandle *,NelfeDebris *out,size_t cap,size_t *count) {
    *count=1;if (!out) return cap==0?0:-1;if (cap<1) return -4;
    *out={};out->tree_id=7;out->mode=2;return 0;
}
}
