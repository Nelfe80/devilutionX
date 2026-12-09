// NelfePlay haven: tests of the living village (Paris clock, day of each
// townsperson). With two arguments (compiled village.json and the positions
// the lab compiler expects), checks that the core rebuilds the same day.
#include "platform/libretro/retro_village_core.h"

#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>
#include <string>

using namespace devilution::village;

namespace {

int failures = 0;

void Check(bool ok, const std::string &what)
{
	if (!ok) {
		++failures;
		std::printf("FAIL %s\n", what.c_str());
	}
}

int64_t Utc(int y, int m, int d, int hh, int mm, int ss)
{
	return DaysFromCivil(y, m, d) * 86400 + hh * 3600 + mm * 60 + ss;
}

void TestClock()
{
	// Summer time 2026: from 29 March 01:00 UTC to 25 October 01:00 UTC.
	Clock c = ParisClock(Utc(2026, 3, 29, 0, 59, 59));
	Check(!c.summer && c.secondsOfDay == 1 * 3600 + 59 * 60 + 59, "winter before the change of March");
	c = ParisClock(Utc(2026, 3, 29, 1, 0, 0));
	Check(c.summer && c.secondsOfDay == 3 * 3600, "summer at 03:00 local");
	c = ParisClock(Utc(2026, 10, 25, 0, 59, 59));
	Check(c.summer && c.secondsOfDay == 2 * 3600 + 59 * 60 + 59, "summer before the change of October");
	c = ParisClock(Utc(2026, 10, 25, 1, 0, 0));
	Check(!c.summer && c.secondsOfDay == 2 * 3600, "winter at 02:00 local");
	c = ParisClock(Utc(2026, 12, 8, 23, 30, 0));
	Check(c.day == 9 && c.month == 12 && c.secondsOfDay == 30 * 60, "next local day after 23:00 UTC in winter");
	Check(AnchorDate(c, 4 * 3600) == "2026-12-08", "before 04:00 the day of the anchor is the day before");
	Check(MsSinceAnchor(c, 250, 4 * 3600) == (20LL * 3600 + 30 * 60) * 1000 + 250, "ms since the anchor");
	// Game clock x12 from Paris midnight, anchor 04:00 of the game (00:20 of Paris, then every 2 hours).
	GameTime g = GameTimeAt(c, 0, 4 * 3600, 12);
	Check(g.secondsOfDay == 6 * 3600 && g.day == "2026-12-09/0" && g.msSinceAnchor == 10LL * 60 * 1000, "game time at 00:30 of Paris");
	g = GameTimeAt(ParisClock(Utc(2026, 12, 8, 23, 10, 0)), 0, 4 * 3600, 12);
	Check(g.secondsOfDay == 2 * 3600 && g.day == "2026-12-08/11" && g.msSinceAnchor == 110LL * 60 * 1000, "game time at 00:10 of Paris (last cycle of the day before)");
	g = GameTimeAt(ParisClock(Utc(2026, 12, 9, 11, 25, 0)), 0, 4 * 3600, 12);
	Check(g.secondsOfDay == 5 * 3600 && g.day == "2026-12-09/6" && g.msSinceAnchor == 5LL * 60 * 1000, "game time at 12:25 of Paris");
	g = GameTimeAt(c, 250, 4 * 3600, 1);
	Check(g.day == "2026-12-08" && g.msSinceAnchor == (20LL * 3600 + 30 * 60) * 1000 + 250, "scale 1 = the Paris day");
	c = ParisClock(Utc(2027, 3, 28, 1, 0, 0));
	Check(c.summer, "summer 2027 from 28 March");
	Check(DirectionOf(1, 1) == 0 && DirectionOf(-1, 0) == 3 && DirectionOf(1, -1) == 6, "directions");
	Check(VaryWait(10000, 0, 200) == 8000 && VaryWait(10000, 0xFFFFFFFFU, 200) == 11999, "variation +-20 %");
	Check(Fnv1a("a") == 0xE40C292CU, "fnv-1a");
}

void TestDay(const char *villagePath, const char *expectedPath)
{
	std::ifstream in(villagePath, std::ios::binary);
	std::stringstream text;
	text << in.rdbuf();
	Village village;
	std::string error;
	Check(ParseVillage(text.str(), village, error), "parse village: " + error);
	if (village.actors.empty()) return;
	for (const Swap &swap : village.swaps) {
		if (swap.id == "wirt")
			Check(SwapSpotAt(swap, 7 * 3600 + 600) == 0 && SwapSpotAt(swap, 7 * 3600 + 45 * 60) == 1 && SwapSpotAt(swap, 3 * 3600) == 0,
			    "hours of wirt (fountain at 07:10, cross at 07:45, fountain at night)");
		if (swap.id == "pepin")
			Check(SwapSpotAt(swap, 12 * 3600) == 0 && SwapSpotAt(swap, 23 * 3600) == 1 && SwapSpotAt(swap, 3 * 3600) == 1 && swap.spots[1].place == "healer",
			    "hours of pepin (outside by day, at home at night)");
		if (swap.id == "cain")
			Check(SwapSpotAt(swap, 8 * 3600) == 0 && SwapSpotAt(swap, 13 * 3600) == 1 && SwapSpotAt(swap, 20 * 3600) == 2 && swap.spots[2].place == "tavern",
			    "hours of cain (his place, the cathedral, the tavern in the evening)");
		if (swap.id == "farnham")
			Check(SwapSpotAt(swap, 10 * 3600) == 1 && SwapSpotAt(swap, 16 * 3600) == 2 && SwapSpotAt(swap, 21 * 3600) == 3 && SwapSpotAt(swap, 3 * 3600) == 0,
			    "hours of farnham (inn, tree, tavern, outside)");
	}
	std::ifstream expected(expectedPath);
	std::string line, date;
	std::getline(expected, line);
	{
		const size_t at = line.find("jour ");
		date = at != std::string::npos ? line.substr(at + 5, line.find(' ', at + 5) - at - 5) : "";
	}
	std::map<std::string, std::vector<Segment>> days;
	for (const Actor &actor : village.actors) {
		days[actor.id] = BuildDay(village, actor, date, &error);
		Check(!days[actor.id].empty(), "day of " + actor.id + ": " + error);
	}
	int lines = 0, wrong = 0;
	while (std::getline(expected, line)) {
		std::istringstream fields(line);
		long long ms;
		std::string id, place;
		int x, y;
		if (!(fields >> ms >> id >> place >> x >> y)) continue;
		++lines;
		const Actor *actor = nullptr;
		for (const Actor &a : village.actors)
			if (a.id == id) actor = &a;
		Pose pose;
		const bool ok = actor != nullptr && PoseAt(village, *actor, days[id], ms, pose);
		const bool same = ok && (place == "-" ? pose.place.empty() : pose.place == place && pose.tile.x == x && pose.tile.y == y);
		if (!same) {
			if (++wrong <= 10)
				std::printf("  %lld %s: lab %s %d,%d core %s %d,%d\n", ms, id.c_str(), place.c_str(), x, y, pose.place.c_str(), pose.tile.x, pose.tile.y);
		}
	}
	Check(lines > 0 && wrong == 0, "day rebuilt like the lab (" + std::to_string(wrong) + " of " + std::to_string(lines) + " positions differ)");
	std::printf("%d positions compared\n", lines);
}

} // namespace

int main(int argc, char **argv)
{
	TestClock();
	if (argc >= 3) TestDay(argv[1], argv[2]);
	std::printf(failures == 0 ? "retro_village_test: OK\n" : "retro_village_test: %d FAILED\n", failures);
	return failures == 0 ? 0 : 1;
}
