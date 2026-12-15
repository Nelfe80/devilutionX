#ifndef NELFE_WORLD_H
#define NELFE_WORLD_H
#include "platform/libretro/nelfe_engine_abi.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Optional extension 1. Discover separately; do not cast base handles.
 * Same ownership/error conventions as nelfe_engine.h.
 * Config is UTF-8 JSON with terrain, landscape, fields, storm objects. */
typedef struct NelfeWorldHandle NelfeWorldHandle;
typedef struct NelfeWorldSample {
    NelfeSample base;
    uint32_t foliage_permille, health_permille, moisture_permille, flags;
    float current_m_s[2], surface_z_m;
    uint32_t ice_cover_permille;
    uint64_t airborne_leaves_mg_m2, floating_leaves_mg_m2, trapped_leaves_mg_m2;
    uint64_t airborne_snow_um, roof_snow_um, fresh_snow_um, piled_snow_um, last_slide_um;
} NelfeWorldSample;
/* flags: bit 0 liquid, bit 1 solid obstacle.
 * kind: 0 branch, 1 trunk. mode: 0 attached, 1 grounded, 2 floating,
 * 3 lodged, 4 exited. Stable order: tree ID then piece kind. */
typedef struct NelfeDebris {
    uint32_t tree_id, kind, mode, cell;
    int32_t direction[2];
    uint32_t mass_g, reserved;
} NelfeDebris;
uint32_t nelfe_world_extension_version(void);
int32_t nelfe_world_create(const uint8_t*,size_t,const uint8_t*,size_t,NelfeWorldHandle**);
int32_t nelfe_world_destroy(NelfeWorldHandle*);
int32_t nelfe_world_set_weather(NelfeWorldHandle*,const NelfeWeather*);
int32_t nelfe_world_set_climate(NelfeWorldHandle*,uint32_t);
int32_t nelfe_world_set_portal(NelfeWorldHandle*,uint32_t,uint32_t);
int32_t nelfe_world_set_fields(NelfeWorldHandle*,const uint8_t*,size_t);
int32_t nelfe_world_step(NelfeWorldHandle*,uint32_t);
int32_t nelfe_world_sample(const NelfeWorldHandle*,float,float,float,float,NelfeWorldSample*);
int32_t nelfe_world_copy_debris(const NelfeWorldHandle*,NelfeDebris*,size_t,size_t*);
int32_t nelfe_world_snapshot(const NelfeWorldHandle*,uint8_t*,size_t,size_t*);
int32_t nelfe_world_restore(NelfeWorldHandle*,const uint8_t*,size_t);
#ifdef __cplusplus
}
#endif
#endif
