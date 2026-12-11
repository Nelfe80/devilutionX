// NelfePlay haven: events of the village (lot L5), pure part. The calendar of
// the events, the tier of the monsters and the size of the waves, all a
// function of the common game clock (the same on every borne, no network),
// like the day of the townspeople (retro_village_core). No engine state:
// unit tested alone (test/nelfeplay/retro_evenements_test.cpp).
// Catalogue: E:\claude_travail\temp\interieurs\quetes\CATALOGUE_QUETES_HAVRE.md, 5.
// Modified from upstream DevilutionX: see docs/NELFEPLAY.md.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace devilution {
namespace evenements {

constexpr int64_t DayMs = 86400LL * 1000;
constexpr int64_t HourMs = 3600LL * 1000;

// One event of the calendar of the village (catalogue 5.3).
struct EventDef {
	const char *id;       // short id, used in the keys of the hero's state ("evt02")
	const char *code;     // catalogue id ("HAV-EVT-02")
	uint8_t weekdays;     // bit d-1 for the game weekday d (J1 .. J7)
	int startMinute;      // game time of day it starts, in minutes (21:00 = 1260)
	int durationMinutes;  // game minutes it lasts (it may cross midnight)
	int priority;         // the higher wins a clash (Long Night, Siege, Demon, the others)
	int everyWeeks;       // 1: every week ; n: the weeks whose number modulo n is weekPhase
	int weekPhase;
	bool ready;           // coded in the core: only these ever open
};

// The whole table of the catalogue (5.3), the events not coded yet included (ready = false).
const std::vector<EventDef> &Calendar();
const EventDef *FindEvent(std::string_view id);

// An event happening for the village: one occurrence of a calendar entry.
struct Occurrence {
	const EventDef *def = nullptr;
	int64_t day = 0;          // game day number of its start (game ms since 1970 / DayMs)
	int64_t startGameMs = 0;  // game ms since 1970 (UTC ms x scale)
	int64_t endGameMs = 0;
	std::string key;          // "g<day>" : one occurrence of one event, kept in the hero's state
};

// Game weekday of a game day: 1 (J1) to 7 (J7). Day 0 of the game clock (1970-01-01 game) is J1.
int WeekDay(int64_t day);
int64_t WeekNumber(int64_t day);
// The occurrence of a ready event that holds this instant of the game clock, if any.
// One major event at a time: the highest priority wins a clash, ties by the earliest start.
std::optional<Occurrence> OccurrenceAt(int64_t gameMs);
// The next occurrence of a ready event that starts after this instant (for the logs and the bench).
std::optional<Occurrence> NextOccurrence(int64_t gameMs);
// The occurrence of one event starting at a given instant (bench: an event forced now).
Occurrence ForcedOccurrence(const EventDef &def, int64_t startGameMs, int64_t durationGameMs);

// Tier of the monsters from the median level of the heroes present (catalogue 5.1, point 4):
// T1 level 1 to 8, T2 9 to 16, T3 17 to 24, T4 25 and more.
int TierForLevel(int level);
// Size of a wave: ceil(base x (0.7 + 0.3 x N)) for N heroes present (1 to 4), 14 living monsters at most.
int WaveSize(int base, int heroes);
constexpr int MaxAlive = 14;
// Seed of a draw of an occurrence (spawn points, kinds): the same on every borne.
uint32_t Seed(int64_t day, std::string_view eventId, int wave);

// Rank of the guardian (catalogue 5.1, point 8): titles at 1, 5 and 10 successes. 0: none yet.
int RankOf(int successes);

} // namespace evenements
} // namespace devilution
