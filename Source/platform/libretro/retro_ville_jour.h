// NelfePlay haven: Tristram by day (lights painted in the town tiles put out
// in the sun). Modified from upstream DevilutionX: see docs/NELFEPLAY.md.
#pragma once

#include <array>
#include <cstdint>

#include <SDL.h>

#include "engine/point.hpp"
#include "levels/gendung.h"

namespace devilution {

// After the tiles of a level are loaded (LoadLvlGFX): in the town of the haven,
// joins the day blocks of nelfeplay/ville_jour.npvj to the town tiles. Without
// the file, or with another town.cel, the town stays as Diablo draws it.
void VilleJourTiles();
// The blocks drawn for a tile: above 16/64 of light, the day blocks of this
// tile when the town has some (faded in by an ordered dither up to 48/64,
// rewritten at each step of the light); otherwise the native ones.
const MICROS &VilleJourMicros(Point tile, uint16_t piece);
// How lit the windows painted in the town are at this light level, 0 (all put
// out: the day blocks) to 64 (all lit: the night blocks), the share of the
// dither of the fade; -1 without day blocks (the native town, lit at all hours).
int VilleJourWindowsLit(int level);

// The top of the day curve (a channel of the full day above 230) is eased
// toward 255 instead of clipped: the brightest lights (forge, Adria) keep their
// shades instead of a flat orange (user, 09/12: "the effect may burn the lights").
int VilleJourSoftTop(int day);

// The day light of the people of the town (colours 128-255): each colour
// toward the nearest, in hue first, of the lit colours of the town (1-127) and
// of the people's own colours (128-254, a lighter shade of their ramp), aimed
// at its own colour in the sun (the curve of the town at half the level, its
// hue kept under a cap of 240, its strength at 0.85; user, 10/12: "a bit too
// saturated" at 3/4). Measured on the sprites (lab, 09/12): no more
// yellow patches on skins and pale cloths, no white skulls.
void VilleJourPeopleTrn(const std::array<SDL_Color, 256> &night, const std::array<SDL_Color, 256> &lit, int level,
    std::array<uint8_t, 256> &trn);

// The monsters of an event in the town by day (12/12, user on the 1249f package: "a colour problem"): the same aim
// (their colour in the sun, at half the level, 0.85 of the hue), but found ONLY among their own colours (128-254): the
// table of the people sent the dark ramps of a Fallen One to light colours of the town (pale yellow, the shading
// lost: 73 % of its pixels went to 1-127). Here each colour stays on a ramp of the sprites, a lighter shade of it.
void VilleJourMonsterTrn(const std::array<SDL_Color, 256> &night, int level, std::array<uint8_t, 256> &trn);

// The table of the half transparency (text boxes, menus, labels) remade on the
// palette as lit now: made on the night palette, it gave by day a dark colour of
// the night to half the pixels and a lit one to the others (dotted boxes, user,
// 10/12). The half toward black (the boxes) is the half of the night colour:
// the boxes look as at night at any hour. About 8 million steps, at each
// change of the light only.
void VilleJourBlendTable(const std::array<SDL_Color, 256> &night, const std::array<SDL_Color, 256> &palette);

} // namespace devilution
