// NelfePlay haven: events of the village (lot L5, brick B11 of the catalogue).
//
// The haven is a peaceful place. An event of the calendar (retro_evenements_core,
// computed from the common game clock: the same attack at the same game hours on
// every borne, without any network message) opens a TEMPORARY COMBAT ZONE in the
// town: rectangles, points where the monsters come out, a start and an end. Real
// monsters of the game then live in the town level (their dMonster ids are kept
// above the townspeople's: RetroEventsIsMonster), the hero draws his weapon and may
// fight them, the monsters never step out of the zone. At the end the zone closes,
// the monsters left fade out and the town is peaceful again. Each hero fights his
// own copy (the ghosts of the other heroes neither strike nor are struck); the
// result and the rewards are kept PER HERO in the state of the haven (state.out.json,
// keys "state.evt.*"). A fall during an event wakes the hero in the tavern with all
// he had (like the gallery of Gillian), the event keeps its progress.
//
// First event: HAV-EVT-02, the thing in the tomb (a demon comes out of the tomb of
// the graveyard and attacks the cows of the pasture: the hero protects them).
// Bench only: NELFEPLAY_EVENEMENT=evt02[:delay_s[:duration_s]] opens it once the hero
// is in town (inactive in a normal game: RetroArch never sets it).
// Modified from upstream DevilutionX: see docs/NELFEPLAY.md.
#pragma once

#include <string>
#include <vector>

#include "DiabloUI/ui_flags.hpp"

#include "engine/point.hpp"

namespace devilution {

struct Monster;
struct Surface;

// Every game loop iteration of the haven (RetroHavenUpdate), with the place of the hero.
void RetroEventsUpdate(const char *place);
// The haven game ends: the monsters of an event go with the level, the module forgets them.
void RetroEventsGameEnded();
// Monsters of an event live in the town level now: the town runs ProcessMonsters.
bool RetroEventsTownMonsters();
// In the town, a monster index (dMonster - 1, pcursmonst) of an event monster, not a townsperson:
// drawn as a monster. RetroEventsTarget: one the hero may target and strike (alive, not fading).
bool RetroEventsIsMonster(int monsterId);
bool RetroEventsTarget(int monsterId);
// The hero shows his weapon in the town (an event is on): UsesTownLooks is false.
bool RetroEventsArmed();
// A spell refused in the town although the hero is armed (golem, teleport, chain lightning...), and
// a combat spell allowed in the town during an event (firebolt, lightning, fireball...).
bool RetroEventsRefusesSpell(int spellId);
bool RetroEventsAllowsSpell(int spellId);
// The hero may fall in the town (SyncPlrKill keeps one life point there otherwise).
bool RetroEventsAllowsDeath();
// An event monster never steps out of the zone of its event (DirOK).
bool RetroEventsMayStep(const Monster &monster, Point to);
// ProcessMonsters, once the enemy of the monster is set: the event leads its monsters (the demon
// goes for the cows until the hero takes him on, the fading ones stand still).
void RetroEventsAim(Monster &monster);
// An event monster drops nothing (the reward is the event's, once per occurrence).
bool RetroEventsNoLoot(const Monster &monster);
// Draws an event monster of the town (unique colours, light of the hour, fade out). False: not one.
bool RetroEventsDrawMonster(const Surface &out, Point position, const Monster &monster);
// The name shown for an event monster (the unique renamed), empty: its own.
std::string RetroEventsMonsterName(int monsterId);
// The line of the event (12/12): its parts in order (title in the colour of its kind, cows, time left, presence),
// empty outside an event. The haven UI draws them on one line above the panel (retro_havre_ui.cpp).
struct RetroEventBannerPart {
	std::string text;
	UiFlags color;
};
std::vector<RetroEventBannerPart> RetroEventsBanner();

} // namespace devilution
