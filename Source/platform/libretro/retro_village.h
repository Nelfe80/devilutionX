// NelfePlay haven: the living village in the game (townspeople who walk
// their day at the time of Paris). Modified from upstream DevilutionX: see docs/NELFEPLAY.md.
#pragma once

#include <string>

#include "engine/clx_sprite.hpp"
#include "engine/point.hpp"
#include "engine/surface.hpp"

namespace devilution {

// Every game loop iteration of the haven, with the place of the hero ("town",
// an interior id, or empty between two levels). Reads nelfeplay/village.json
// once; without it the village stays native.
void VillageUpdate(const char *place);
bool VillageActive();
// A townsperson of the village drawn by the town (its Towners entry): the
// sprite and offset to draw instead of the native ones, false: native.
bool VillageTownerSprite(int towner, ClxSprite &sprite, Displacement &offset);
// The townspeople standing in an interior, drawn in the order of the tiles.
void VillageDrawInterior(const Surface &out, const char *place, Point tile, Point target);
// A townsperson stands on (or walks into) this tile of an interior.
bool VillageOccupies(const char *place, Point tile);
// The townsperson within range of the hero in an interior: talks (store menu
// or a line of its own) and returns true.
bool VillageTalkInInterior(const char *place, Point hero, int range);
// The layout of an interior names a person the village moves: not drawn from the layout.
bool VillageReplacesFolk(const std::string &id);
// The town palette was just loaded (LoadRndLvlPal): the light of the hour of
// Paris is laid on it before the town fades in (the native town = the night).
void VillageTownPalette();
// The warm pools of light of the town at night (lantern of the tavern, houses
// with someone at home), drawn over the floor and under everything else.
void VillageDrawTownGlow(const Surface &out, Point firstTile, Point firstTarget);

} // namespace devilution
