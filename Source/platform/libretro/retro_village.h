// NelfePlay haven: the living village in the game (townspeople who walk
// their day at the time of Paris). Modified from upstream DevilutionX: see docs/NELFEPLAY.md.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "engine/clx_sprite.hpp"
#include "engine/point.hpp"
#include "engine/surface.hpp"
#include "textdat.h"
#include "towners.h"

namespace devilution {

// Every game loop iteration of the haven, with the place of the hero ("town",
// an interior id, or empty between two levels). Reads nelfeplay/village.json
// once; without it the village stays native.
void VillageUpdate(const char *place);
// The town was just set up (InitTowners): the townspeople go where the village
// has them before the first frame (never seen a moment at their native place).
void VillageTownLoaded();
bool VillageActive();
// The key of the game day of the village clock (the same on every borne), empty without the village.
std::string VillageGameDay();
// Events of the village (lot L5): the game clock in game ms since 1970 (-1 without the village), and its scale.
int64_t VillageGameMs();
int VillageClockScale();
// A townsperson of the village drawn by the town (its Towners entry): the
// sprite and offset to draw instead of the native ones, false: native.
bool VillageTownerSprite(int towner, ClxSprite &sprite, Displacement &offset);
// The townspeople standing in an interior, drawn in the order of the tiles.
void VillageDrawInterior(const Surface &out, const char *place, Point tile, Point target);
// A townsperson stands on (or walks into) this tile of an interior.
bool VillageOccupies(const char *place, Point tile);
// The hero has no free tile around him, townspeople counted (this frame): he may step through them.
bool VillageHeroBoxed();
// A townsperson blocks the hero's step onto this tile: not one that waits for him
// (it makes way, user 10/12: a narrow way never locks them both), none when he is shut in.
bool VillageBlocksHero(const char *place, Point tile);
// The hero may talk to a person on this tile (user, 09/12: like TalkToTowner,
// one tile; across a counter, straight in front of him, counts as next to him).
bool VillageCanTalk(Point hero, Point folk);
// The townsperson the hero may talk to in an interior (VillageCanTalk, the
// nearest): talks and returns true.
bool VillageTalkInInterior(const char *place, Point hero);
// A person of the game (gillian, ogden, griswold, pepin, farnham, cain, wirt,
// adria) talks through its own talk() like in the town, standing on this tile
// of the interior for the time of the call (quest triggers, rewards at its feet).
bool VillageNativeTalk(const std::string &id, Point tile);
// The layout of an interior names a person the village moves: not drawn from the layout.
bool VillageReplacesFolk(const std::string &id);
// Hover of the people of an interior (lot 11, like the townspeople of the game:
// name in the panel, outline 166): the people the village draws in this place,
// the one under the cursor or the gamepad target (its outline), talk to one.
struct VillageFolk {
	std::string id;
	Point tile;
};
std::vector<VillageFolk> VillageFolkIn(const char *place);
void VillageSetHover(const std::string &id);
bool VillageTalkTo(const char *place, const std::string &id, Point hero);
// The name of a person of the haven as the game shows it (msgid, translated by the caller).
const char *VillageFolkName(const std::string &id);
// The town palette was just loaded (LoadRndLvlPal): the light of the hour of
// Paris is laid on it before the town fades in (the native town = the night).
void VillageTownPalette();
// The light of the windows of the town (user, 10/12: "a lit window always has
// its halo"; v2 11/12: a trapezoid from the visible foot of the wall, fading
// away): one for each window drawn lit, as lit as the window (it follows the
// fade of the day tiles), drawn over the floor and under everything else...
void VillageDrawTownGlow(const Surface &out, Point firstTile, Point firstTarget);
// ... and on the strip of ground at the foot of a house, which the house's
// tiles draw (DrawDungeon, around DrawCell): only the pixels the cell drew.
void VillageTownGlowBeforeCell(const Surface &out, Point tile, Point target);
void VillageTownGlowAfterCell(const Surface &out, Point tile);
// Light of the hour of the game, 0 (night) to 64 (full day), wherever the hero
// is (the interiors of the town follow it); 64 without the village.
int VillageHourLevel();
// The day light of the people of the town (townspeople, heroes, items on the
// ground): a translation of their colours (128-255) toward the lit colours of
// the town, nullptr at night, in the interiors and without the village.
const uint8_t *VillageDayTrn();
// (12/12, user on the 1249f package: the colours of the monsters of an event) The day light of the MONSTERS in the
// town: their own ramps, lighter (retro_ville_jour.cpp, VilleJourMonsterTrn); nullptr at night and outside the town.
const uint8_t *VillageDayMonsterTrn();
// A translation of its own (a unique monster, a corpse of one) followed by the day light of the monsters. `own` alone at
// night (nullptr: the day light alone, or nullptr at night). The table is rewritten at each call.
const uint8_t *VillageDayTrnOver(const uint8_t *own);
// Light of the town now, 0 (night, as Diablo draws it) to 64 (full day); 0 outside the town.
int VillageDayLevel();
// Houses (user, 09/12): the owner of the house of this interior (forge,
// healer, witch, gillian) stands in the town in front of its door (2 tiles at
// most): the hero does not enter, he talks to the owner. Other places: false.
bool VillageOwnerAtDoor(const char *interior, Point door);
// The counter of the tavern (12/12, retro_comptoir.cpp): the person `id` stops (at the end of its step) and turns to this
// tile for `ms` (its gestures take that direction); ms 0 gives it back to its day.
void VillageAttend(const std::string &id, Point tile, uint32_t ms);
// Where the person `id` was last drawn in an interior (screen, top middle of its sprite, as drawn: zoom not applied);
// false when it was not drawn lately.
bool VillageDrawnAt(const std::string &id, Point &head);

// Talk of our own townspeople (Tremain, Garda), like those of the game (user,
// 09/12): their menu (TalkID::NelfeFolk), Gossip, a line picked each time
// (never twice the same in a row), spoken in English, its text translated.
bool RetroFolkKnown(const std::string &id);
void RetroFolkOpen(const std::string &id);
std::string RetroFolkTitle();
std::string RetroFolkName();
void RetroFolkGossip();
// The kind of a quest of the haven, in the colors of Diablo's items (user, 10/12): a story chain gold,
// a simple quest blue, a class quest violet, a daily one green, a village event fire orange (Gossip stays red).
enum class HavenQuestKind : uint8_t { Story, Simple, Class, Daily, Event };
// Where the hero stands with it: to take, taken, to return (the giver waits), finished (a grey topic).
enum class HavenQuestState : uint8_t { ToTake, Taken, ToReturn, Done };
// The quest lines of its talk (Talk to <name>), like StartTalk: a title and an action.
struct RetroFolkQuestLine {
	std::string title; // translated
	int action;
	HavenQuestKind kind = HavenQuestKind::Story;
	HavenQuestState state = HavenQuestState::ToTake;
	std::string quest; // short id of the catalogue (CATALOGUE_QUETES_HAVRE.md): "tre02", "gil01"
};
std::vector<RetroFolkQuestLine> RetroFolkQuestLines();
std::vector<RetroFolkQuestLine> RetroFolkQuestLinesOf(const std::string &id);
void RetroFolkQuest(int action);
// A person of ours who left the haven for good (Tremain died, lot 10).
bool RetroFolkGone(const std::string &id);
// The gossip of a townsperson of the game picked again each time it is asked.
_speech_id RetroNextGossip(_talker_id talker, _speech_id previous);

} // namespace devilution
