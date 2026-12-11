// NelfePlay haven: ambient sounds of the places. Modified from upstream
// DevilutionX: see docs/NELFEPLAY.md.
#pragma once

namespace devilution {

// Every frame of the haven: the crackle of a fire (sfx\misc\wallloop.wav of
// the player's own MPQ, looped) as near as the nearest flame of the room is to
// the hero (distance in tiles, the larger of the two axes; -1: no flame, the
// town or a room without one: silent). Its loudness follows the sound volume
// of the game; nothing plays without the file.
void RetroAmbianceFire(int distance);

} // namespace devilution
