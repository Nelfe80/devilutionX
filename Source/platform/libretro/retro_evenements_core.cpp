// NelfePlay haven: events of the village (lot L5), pure part. See retro_evenements_core.h.
// Modified from upstream DevilutionX: see docs/NELFEPLAY.md.
#include "platform/libretro/retro_evenements_core.h"

#include <algorithm>

namespace devilution {
namespace evenements {

namespace {

constexpr uint8_t J(int d) { return static_cast<uint8_t>(1U << (d - 1)); }

int64_t FloorDiv(int64_t a, int64_t b)
{
	int64_t q = a / b;
	if ((a % b != 0) && ((a < 0) != (b < 0))) --q;
	return q;
}

int64_t FloorMod(int64_t a, int64_t b)
{
	return a - FloorDiv(a, b) * b;
}

// Catalogue 5.3 (one week of the game = 7 game days = 14 real hours at the scale 12 of the village: one game day =
// 2 real hours, one game hour = 5 real minutes). Priorities: Long Night 5, Siege 4, Demon of the tomb 3, the others 1.
// (11/12, decision of the user: the events come back MORE OFTEN.) A small event lasts 210 game minutes (17 min 30 s
// real) and takes one of the daily SLOTS, which never touch each other nor the two big nights:
//   S0 01:00-04:30   S1 06:30-10:00   S2 11:00-14:30   S3 15:30-19:00   S4 21:00-00:30
//   big: evt01 J4 22:00-02:00 (240 min, 20 real min), evt10 J7 20:00-06:00 (600 min, 50 real min), once a game week
//   each (every 14 real hours). No slot is used twice on a day, so no two events ever overlap.
// The demon of the tomb (the only one coded) holds S4 every day but J4 and J7, and S2 on J4 and J7: it comes back
// every 1 h 10 to 2 h 50 real. The others (not coded yet) share the remaining slots, two or three times a game week.
// One entry per (event, slot): an id may have two entries (never on the same day: the key "g<day>" stays unique).
const std::vector<EventDef> Table = {
	{ "evt02", "HAV-EVT-02", J(1) | J(2) | J(3) | J(5) | J(6), 21 * 60, 210, 3, 1, 0, true }, // the thing in the tomb (cows), S4
	{ "evt02", "HAV-EVT-02", J(4) | J(7), 11 * 60, 210, 3, 1, 0, true },                     // the same, S2 on the big nights' days
	{ "evt01", "HAV-EVT-01", J(4), 22 * 60, 240, 4, 1, 0, false },                           // the night of the risen (L6), big
	{ "evt10", "HAV-EVT-10", J(7), 20 * 60, 600, 5, 1, 0, false },                           // the long night (L6), big
	{ "evt05", "HAV-EVT-05", J(2) | J(6), 1 * 60, 210, 1, 1, 0, false },                     // midnight at the graves (L6), S0
	{ "evt07", "HAV-EVT-07", J(3) | J(7), 1 * 60, 210, 1, 1, 0, false },                     // the room that remembers, S0
	{ "evt06", "HAV-EVT-06", J(1) | J(4), 6 * 60 + 30, 210, 1, 1, 0, false },                // the beast of the barns, S1
	{ "evt03", "HAV-EVT-03", J(2) | J(6), 6 * 60 + 30, 210, 1, 1, 0, false },                // the white hour (fog, L6), S1
	{ "evt12", "HAV-EVT-12", J(1) | J(3) | J(6), 11 * 60, 210, 1, 1, 0, false },             // the peddler on the road, S2
	{ "evt04", "HAV-EVT-04", J(2) | J(5), 11 * 60, 210, 1, 1, 0, false },                    // the pilgrim's eyes (L6), S2
	{ "evt11", "HAV-EVT-11", J(1) | J(5), 15 * 60 + 30, 210, 1, 1, 0, false },               // the barn afire, S3
	{ "evt09", "HAV-EVT-09", J(3) | J(6), 15 * 60 + 30, 210, 1, 1, 0, false },               // the harvest fire (L6), S3
	{ "evt08", "HAV-EVT-08", J(2) | J(7), 15 * 60 + 30, 210, 1, 1, 0, false },               // where is Celia (Hellfire, L9), S3
};

bool Scheduled(const EventDef &def, int64_t day)
{
	if ((def.weekdays & J(WeekDay(day))) == 0) return false;
	if (def.everyWeeks > 1 && FloorMod(WeekNumber(day), def.everyWeeks) != def.weekPhase) return false;
	return true;
}

Occurrence Make(const EventDef &def, int64_t day)
{
	Occurrence o;
	o.def = &def;
	o.day = day;
	o.startGameMs = day * DayMs + def.startMinute * 60000LL;
	o.endGameMs = o.startGameMs + def.durationMinutes * 60000LL;
	o.key = "g" + std::to_string(day);
	return o;
}

} // namespace

const std::vector<EventDef> &Calendar()
{
	return Table;
}

const EventDef *FindEvent(std::string_view id)
{
	for (const EventDef &def : Table)
		if (id == def.id) return &def;
	return nullptr;
}

int WeekDay(int64_t day)
{
	return static_cast<int>(FloorMod(day, 7)) + 1;
}

int64_t WeekNumber(int64_t day)
{
	return FloorDiv(day, 7);
}

std::optional<Occurrence> OccurrenceAt(int64_t gameMs)
{
	const int64_t today = FloorDiv(gameMs, DayMs);
	std::optional<Occurrence> best;
	// An event may have started the day before (it crosses midnight: the long night lasts ten hours).
	for (int64_t day = today - 1; day <= today; ++day) {
		for (const EventDef &def : Table) {
			if (!def.ready || !Scheduled(def, day)) continue;
			const Occurrence o = Make(def, day);
			if (gameMs < o.startGameMs || gameMs >= o.endGameMs) continue;
			if (!best || def.priority > best->def->priority
			    || (def.priority == best->def->priority && o.startGameMs < best->startGameMs))
				best = o;
		}
	}
	return best;
}

std::optional<Occurrence> NextOccurrence(int64_t gameMs)
{
	const int64_t today = FloorDiv(gameMs, DayMs);
	std::optional<Occurrence> best;
	for (int64_t day = today; day <= today + 7; ++day) {
		for (const EventDef &def : Table) {
			if (!def.ready || !Scheduled(def, day)) continue;
			const Occurrence o = Make(def, day);
			if (o.startGameMs <= gameMs) continue;
			if (!best || o.startGameMs < best->startGameMs) best = o;
		}
	}
	return best;
}

Occurrence ForcedOccurrence(const EventDef &def, int64_t startGameMs, int64_t durationGameMs)
{
	Occurrence o;
	o.def = &def;
	o.day = FloorDiv(startGameMs, DayMs);
	o.startGameMs = startGameMs;
	o.endGameMs = startGameMs + std::max<int64_t>(durationGameMs, 1000);
	o.key = "banc" + std::to_string(startGameMs / 1000);
	return o;
}

int TierForLevel(int level)
{
	if (level <= 8) return 1;
	if (level <= 16) return 2;
	if (level <= 24) return 3;
	return 4;
}

int WaveSize(int base, int heroes)
{
	heroes = std::clamp(heroes, 1, 4);
	// ceil(base x (7 + 3 N) / 10), in integers.
	const int tenths = base * (7 + 3 * heroes);
	return std::clamp((tenths + 9) / 10, 0, MaxAlive);
}

uint32_t Seed(int64_t day, std::string_view eventId, int wave)
{
	// FNV-1a of "<day>/<id>/<wave>", like the village (retro_village_core Fnv1a).
	const std::string text = std::to_string(day) + "/" + std::string(eventId) + "/" + std::to_string(wave);
	uint32_t hash = 2166136261U;
	for (const unsigned char c : text) {
		hash ^= c;
		hash *= 16777619U;
	}
	return hash;
}

int RankOf(int successes)
{
	if (successes >= 10) return 3;
	if (successes >= 5) return 2;
	if (successes >= 1) return 1;
	return 0;
}

} // namespace evenements
} // namespace devilution
