#ifndef NELFE_ENGINE_H
#define NELFE_ENGINE_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* ABI 1, default C calling convention and alignment; do not pack structs.
 * A handle has one owning thread; all calls must be serialized.
 * Valid caller-owned pointers are required. No game/GL/audio context ownership.
 * UTF-8 paths, length excludes NUL. Error -1 invalid argument, -2 rejected
 * data/operation, -3 caught panic, -4 insufficient buffer. Zero is success. */
typedef struct NelfeHandle NelfeHandle;
typedef struct NelfeWeather {
    int32_t temperature_centi_c;
    uint32_t precipitation_um_min, humidity_permille, cloud_permille;
    int32_t wind_mm_s[2];
    uint32_t gust_permille, leaf_fall_mg_m2_min, solar_permille;
    float sun_dir[3], sun_rgb[3], ambient_rgb[3];
} NelfeWeather;
typedef struct NelfeSurfaceState {
    uint64_t water_um, snow_um, ice_um, leaves_mg_m2;
} NelfeSurfaceState;
typedef struct NelfeSample {
    uint64_t tick;
    NelfeSurfaceState surface;
    float wind_m_s[3], ambient_rgb[3], sun_rgb[3], sun_dir[3], point_rgb[3];
    float exterior_gain, reverb;
} NelfeSample;
typedef struct NelfeEmitterSample {
    float pos_m[3], gain, transmission, reverb;
} NelfeEmitterSample;

uint32_t nelfe_abi_version(void);
int32_t nelfe_create(const uint8_t* path, size_t len, NelfeHandle** out);
int32_t nelfe_destroy(NelfeHandle* handle);
int32_t nelfe_set_weather(NelfeHandle* handle, const NelfeWeather* weather);
int32_t nelfe_step(NelfeHandle* handle, uint32_t minutes);
int32_t nelfe_set_portal(NelfeHandle* handle, uint32_t index, uint32_t open);
int32_t nelfe_tick(const NelfeHandle* handle, uint64_t* out);
int32_t nelfe_sample(const NelfeHandle* handle,float x,float y,float z,float phase_seconds,NelfeSample* out);
int32_t nelfe_emitter_count(const NelfeHandle* handle,uint32_t* out);
int32_t nelfe_sample_emitter(const NelfeHandle* handle,uint32_t index,float x,float y,float z,NelfeEmitterSample* out);
int32_t nelfe_copy_surfaces(const NelfeHandle* handle,NelfeSurfaceState* out,size_t capacity,size_t* count);
int32_t nelfe_snapshot(const NelfeHandle* handle,uint8_t* out,size_t capacity,size_t* count);
int32_t nelfe_restore(NelfeHandle* handle,const uint8_t* data,size_t len);
#ifdef __cplusplus
}
#endif
#endif
