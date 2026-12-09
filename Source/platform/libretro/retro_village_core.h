// NelfePlay haven: the living village, pure part (Paris clock, day of each
// townsperson, pose at an instant). No engine state: unit tested alone.
// Modified from upstream DevilutionX: see docs/NELFEPLAY.md.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace devilution {
namespace village {

// Local time of Paris from a UTC instant, without a time zone database:
// UTC+1, UTC+2 from the last Sunday of March 01:00 UTC to the last Sunday of
// October 01:00 UTC (rule of the European Union).
struct Clock {
	int year = 1970, month = 1, day = 1;
	int64_t days = 0;      // local date, in days since 1970-01-01
	int secondsOfDay = 0;  // local time of day
	bool summer = false;
};
Clock ParisClock(int64_t unixSeconds);
int64_t DaysFromCivil(int year, int month, int day);
void CivilFromDays(int64_t days, int &year, int &month, int &day);

struct Tile {
	int x = 0, y = 0;
	bool operator==(const Tile &o) const { return x == o.x && y == o.y; }
	bool operator!=(const Tile &o) const { return !(*this == o); }
};

// A route: legs walked tile by tile in one place, each followed by an optional
// passage (door 1 s, or a hidden service passage) to the next place.
struct Leg {
	std::string place;
	std::vector<Tile> tiles; // first = start tile
	int portalMs = 0;
	bool hidden = false;
};
struct Route {
	std::vector<Leg> legs;
	int64_t ms = 0;
};

constexpr int RestWait = -1; // the wait that closes a timed loop, or the whole span

struct Stop {
	std::string place;
	Tile tile;
	int waitMs = 0;   // RestWait: see Routine::restMs
	int facing = -1;  // Direction (0 South .. 7 SouthEast), -1: idle pose
};
struct Routine {
	std::string id;
	int64_t restMs = -1;      // >= 0: rest of a timed loop; -1: the rest of the span
	std::vector<Stop> stops;
	std::vector<Route> routes; // routes[i]: stop i -> stop i+1 (loop)
};
struct Transfer {
	int from = 0, to = 0;
	std::vector<Route> routes; // from each stop of "from" to the first stop of "to"
};
struct Offset {
	std::string place;
	Tile tile;
	int dx = 0, dy = 0;
};
struct Span {
	int fromS = 0, toS = 0; // local time of day (seconds)
	int routine = 0;
};
struct Actor {
	std::string id, name, idle, walk, talk;
	std::vector<Offset> offsets;
	// Colour translation of its sprites (like the unique monsters of the game):
	// ramps of 16 colours, [first of the ramp, first of its replacement].
	std::vector<std::pair<int, int>> recolor;
	std::vector<Span> spans;
	std::vector<Routine> routines;
	std::vector<Transfer> transfers;
};
// A person who changes place at fixed hours, only out of sight (Wirt).
struct SwapSpot {
	std::string name;
	std::string place;
	Tile tile;
};
struct Swap {
	std::string id, talk, idle;
	std::vector<SwapSpot> spots;
	std::vector<Span> hours; // Span::routine = index of the spot
};
int SwapSpotAt(const Swap &swap, int secondsOfDay); // -1: none

struct Village {
	int anchorS = 4 * 3600;
	int varyPermille = 200;
	int walkMs = 500;
	// Game hours run this many times faster than Paris (12: a game day lasts
	// 2 real hours). Hours of spans and swaps are game hours; waits and routes
	// are real ms (the lab divides the waits), walks keep their real speed.
	int scale = 1;
	std::vector<Actor> actors;
	std::vector<Swap> swaps;
};

// Reads the compiled village (assets nelfeplay/village.json); false and a
// reason when anything is wrong (the village then stays native).
bool ParseVillage(const std::string &text, Village &out, std::string &error);
bool ParseRoute(const std::string &text, int walkMs, Route &out);

// One day of an actor, from the anchor (local time) to the next anchor.
struct Segment {
	int64_t begin = 0, end = 0; // ms since the anchor
	int routine = -1;
	int stop = -1;              // at a stop (route == nullptr)
	const Route *route = nullptr;
};
std::vector<Segment> BuildDay(const Village &village, const Actor &actor, const std::string &date, std::string *error = nullptr);

// Where the actor is at ms since the anchor.
struct Pose {
	std::string place;   // empty: in a passage (drawn nowhere)
	Tile tile;           // tile occupied (arrival tile of the step in progress)
	Tile from;           // tile left by the step in progress (== tile at a stop)
	int progressMs = 0;  // into the step (0 .. walkMs)
	int dir = -1;        // facing, -1: idle pose
	bool walking = false;
	int routine = -1, stop = -1; // stop index at a stop, -1 while walking
	int64_t segmentEnd = 0;
};
bool PoseAt(const Village &village, const Actor &actor, const std::vector<Segment> &day, int64_t ms, Pose &out);

// Day of the anchor (YYYY-MM-DD) and ms since the anchor for a local clock.
std::string AnchorDate(const Clock &clock, int anchorS);
int64_t MsSinceAnchor(const Clock &clock, int msOfSecond, int anchorS);

// The game clock. Scale 1: the time of Paris. Scale > 1: (UTC ms x scale)
// modulo 24 h, a fixed anchor in UTC, the same on every borne and without a
// jump at the changes of summer time. A game day lasts 86400 / scale real
// seconds; it starts at the anchor (game time).
struct GameTime {
	std::string day;          // key of the game day: YYYY-MM-DD (scale 1), g<number of the game day since 1970> (scale > 1)
	int64_t msSinceAnchor = 0; // real ms since the anchor of that game day
	int secondsOfDay = 0;      // game time of day
	int64_t gameMsOfDay = 0;   // game time of day, ms
};
GameTime GameTimeAt(int64_t unixMs, int anchorS, int scale);

uint32_t Fnv1a(const std::string &text);
int64_t VaryWait(int64_t ms, uint32_t hash, int permille);
int DirectionOf(int dx, int dy);
int DirectionFromText(const std::string &text);

} // namespace village
} // namespace devilution
