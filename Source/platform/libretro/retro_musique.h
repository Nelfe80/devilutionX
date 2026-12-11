// NelfePlay haven: the music of the places. Modified from upstream DevilutionX:
// see docs/NELFEPLAY.md.
//
// In the haven (town and interiors) the music is chosen by the place and the
// moment (table of the user, 11/12): Tristram by day, softer with wind at night,
// the tavern's own tune (nelfeplay\music\l03.wav), its dance tune when the feast
// is on (m10.wav), the dungeon tracks of the player's MPQ, very low, in the
// cellar, Adria's shack..., and the Caves or Hell during an event of the village.
// A change of track crossfades; a change of mood of the same track (softer,
// farther) glides without restarting it. Its loudness follows the music volume of
// the game; the native music_start plays nothing in a haven place meanwhile.
#pragma once

#include "engine/point.hpp"

namespace devilution {

// Every game loop iteration of the haven, with the place of the hero ("town", an
// interior id, or "" in a dungeon of the haven: the haven's music fades out and the
// native track plays) and his tile.
void RetroMusiqueUpdate(const char *place, Point tile);

// Asked by music_start: true while the haven plays its own music and the level
// being loaded is one of its places (the native track would play over it).
bool RetroMusiqueReplacesNative();

// The feast of the tavern (the dance evening) is on: its tune in the tavern. The
// feast itself is not coded yet: only the bench sets it (NELFEPLAY_MUSIQUE_ESSAI).
void RetroMusiqueFete(bool on);

// An event of the village (lot L5) holds the town: 0 none, 1 an event (the Caves),
// 2 a great event (Hell). Only the town hears it; the music of the place after.
void RetroMusiqueEvenement(int level);

// A great moment (Tremain's death, the end of a great story): the Introduction
// once, then the music of the place again.
void RetroMusiqueMoment();

// The haven game ends: its music stops at once.
void RetroMusiqueGameEnded();

} // namespace devilution
