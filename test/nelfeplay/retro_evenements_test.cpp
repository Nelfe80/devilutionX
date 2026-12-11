// NelfePlay haven: tests of the calendar of the events of the village (lot L5).
// g++ -std=c++20 -I Source test/nelfeplay/retro_evenements_test.cpp Source/platform/libretro/retro_evenements_core.cpp
#include "platform/libretro/retro_evenements_core.h"

#include <cstdio>
#include <string>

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
	// J1 (day 7) and J5 (day 11) at 21:00, for 1 h 30 of game.
	auto o = OccurrenceAt(At(7, 21, 0));
	Check(o && std::string(o->def->id) == "evt02" && o->key == "g7", "the demon at J1 21:00");
	o = OccurrenceAt(At(7, 22, 29));
	Check(o && std::string(o->def->id) == "evt02", "still there at 22:29");
	Check(!OccurrenceAt(At(7, 22, 30)), "gone at 22:30");
	Check(!OccurrenceAt(At(7, 20, 59)), "not yet at 20:59");
	o = OccurrenceAt(At(11, 21, 45));
	Check(o && std::string(o->def->id) == "evt02" && o->key == "g11", "the demon at J5 too");
	Check(!OccurrenceAt(At(8, 21, 10)), "not on J2");
	Check(o && o->endGameMs - o->startGameMs == 90 * 60000LL, "lasts 1 h 30 of game");
}

void TestNext()
{
	auto n = NextOccurrence(At(7, 12, 0));
	Check(n && n->startGameMs == At(7, 21, 0), "next one the same evening");
	n = NextOccurrence(At(7, 23, 0));
	Check(n && n->startGameMs == At(11, 21, 0), "then J5");
}

void TestOnlyReady()
{
	// The peddler (J1 16:00) is in the table but not coded: never opens.
	Check(!OccurrenceAt(At(7, 16, 30)), "a planned event not coded never opens");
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
	TestOnlyReady();
	TestTierAndWaves();
	TestSeedAndRank();
	TestForced();
	if (failures == 0) std::printf("retro_evenements_test: all passed\n");
	return failures == 0 ? 0 : 1;
}
