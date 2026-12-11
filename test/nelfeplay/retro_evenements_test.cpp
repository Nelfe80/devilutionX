// NelfePlay haven: tests of the calendar of the events of the village (lot L5).
// g++ -std=c++20 -I Source test/nelfeplay/retro_evenements_test.cpp Source/platform/libretro/retro_evenements_core.cpp
#include "platform/libretro/retro_evenements_core.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

using namespace devilution::evenements;

namespace {

int failures = 0;

void Check(bool ok, const std::string &what)
{
	if (!ok) {
		++failures;
		std::printf("FAIL %s\n", what.c_str());
	}
}

int64_t At(int64_t day, int hh, int mm)
{
	return day * DayMs + (hh * 60 + mm) * 60000LL;
}

void TestWeek()
{
	Check(WeekDay(0) == 1, "day 0 is J1");
	Check(WeekDay(6) == 7, "day 6 is J7");
	Check(WeekDay(7) == 1, "day 7 is J1 again");
	Check(WeekDay(-1) == 7, "the day before day 0 is J7");
	Check(WeekNumber(13) == 1 && WeekNumber(14) == 2 && WeekNumber(-1) == -1, "week numbers");
}

void TestDemon()
{
	// (11/12) Every day: S4 21:00 on J1, J2, J3, J5, J6 ; S2 11:00 on J4 and J7 ; 210 min of game (17 min 30 s real).
	auto o = OccurrenceAt(At(7, 21, 0));
	Check(o && std::string(o->def->id) == "evt02" && o->key == "g7", "the demon at J1 21:00");
	o = OccurrenceAt(At(8, 0, 29));
	Check(o && std::string(o->def->id) == "evt02" && o->key == "g7", "still there at 00:29 the next day");
	Check(!OccurrenceAt(At(8, 0, 30)), "gone at 00:30");
	Check(!OccurrenceAt(At(7, 20, 59)), "not yet at 20:59");
	o = OccurrenceAt(At(8, 21, 45));
	Check(o && std::string(o->def->id) == "evt02" && o->key == "g8", "the demon at J2 too");
	Check(o && o->endGameMs - o->startGameMs == 210 * 60000LL, "lasts 3 h 30 of game");
	// J4 (day 10) and J7 (day 13): at 11:00, never at 21:00 (the big nights).
	o = OccurrenceAt(At(10, 11, 0));
	Check(o && std::string(o->def->id) == "evt02" && o->key == "g10", "the demon at J4 11:00");
	Check(!OccurrenceAt(At(10, 21, 30)), "not at J4 21:00");
	o = OccurrenceAt(At(13, 14, 29));
	Check(o && std::string(o->def->id) == "evt02" && o->key == "g13", "the demon at J7 until 14:29");
	Check(!OccurrenceAt(At(13, 21, 30)), "not at J7 21:00");
}

void TestNext()
{
	auto n = NextOccurrence(At(7, 12, 0));
	Check(n && n->startGameMs == At(7, 21, 0), "next one the same evening");
	n = NextOccurrence(At(7, 23, 0));
	Check(n && n->startGameMs == At(8, 21, 0), "then J2");
	n = NextOccurrence(At(9, 23, 0));
	Check(n && n->startGameMs == At(10, 11, 0), "then J4 at 11:00");
}

// No two entries of the table ever overlap (all of them, coded or not), over a whole game week and the next day.
void TestNoOverlap()
{
	struct Span {
		int64_t a, b;
		std::string id;
	};
	std::vector<Span> spans;
	for (int64_t day = 7; day <= 15; ++day)
		for (const EventDef &def : Calendar()) {
			if ((def.weekdays & (1U << (WeekDay(day) - 1))) == 0) continue;
			const int64_t a = day * DayMs + def.startMinute * 60000LL;
			spans.push_back({ a, a + def.durationMinutes * 60000LL, def.id });
		}
	for (size_t i = 0; i < spans.size(); ++i)
		for (size_t k = i + 1; k < spans.size(); ++k)
			Check(spans[i].b <= spans[k].a || spans[k].b <= spans[i].a, "no overlap " + spans[i].id + " / " + spans[k].id);
	// The demon comes back every 1 h 10 to 2 h 50 real (14 to 34 game hours) over two game weeks.
	int64_t last = -1, widest = 0, narrowest = INT64_MAX;
	for (int64_t t = At(7, 0, 0); t < At(21, 0, 0); t += 60000LL) {
		auto o = OccurrenceAt(t);
		if (!o || o->startGameMs != t) continue;
		if (last >= 0) {
			widest = std::max(widest, t - last);
			narrowest = std::min(narrowest, t - last);
		}
		last = t;
	}
	Check(widest <= 34 * 60 * 60000LL && narrowest >= 14 * 60 * 60000LL, "the demon every 14 to 34 game hours");
}

void TestOnlyReady()
{
	// The peddler (J1 11:00) is in the table but not coded: never opens.
	Check(!OccurrenceAt(At(7, 11, 30)), "a planned event not coded never opens");
	const EventDef *peddler = FindEvent("evt12");
	Check(peddler != nullptr && !peddler->ready, "the peddler is in the table");
}

void TestTierAndWaves()
{
	Check(TierForLevel(1) == 1 && TierForLevel(8) == 1 && TierForLevel(9) == 2 && TierForLevel(16) == 2, "tiers 1 and 2");
	Check(TierForLevel(17) == 3 && TierForLevel(24) == 3 && TierForLevel(25) == 4 && TierForLevel(50) == 4, "tiers 3 and 4");
	Check(WaveSize(2, 1) == 2, "two servants alone");
	Check(WaveSize(2, 4) == 4, "four servants at four (ceil 3.8)");
	Check(WaveSize(6, 1) == 6 && WaveSize(6, 2) == 8 && WaveSize(14, 4) == 14, "waves of the siege and the cap of 14");
}

void TestSeedAndRank()
{
	Check(Seed(7, "evt02", 0) == Seed(7, "evt02", 0), "same seed on every borne");
	Check(Seed(7, "evt02", 0) != Seed(11, "evt02", 0), "another day, another draw");
	Check(RankOf(0) == 0 && RankOf(1) == 1 && RankOf(4) == 1 && RankOf(5) == 2 && RankOf(10) == 3, "ranks at 1, 5, 10");
}

void TestForced()
{
	const EventDef *demon = FindEvent("evt02");
	const Occurrence o = ForcedOccurrence(*demon, At(3, 10, 0), 90 * 60000LL);
	Check(o.def == demon && o.key.rfind("banc", 0) == 0 && o.endGameMs - o.startGameMs == 90 * 60000LL, "a bench occurrence");
}

} // namespace

int main()
{
	TestWeek();
	TestDemon();
	TestNext();
	TestNoOverlap();
	TestOnlyReady();
	TestTierAndWaves();
	TestSeedAndRank();
	TestForced();
	if (failures == 0) std::printf("retro_evenements_test: all passed\n");
	return failures == 0 ? 0 : 1;
}
