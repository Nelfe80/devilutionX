// NelfePlay haven: the living village, pure part. Modified from upstream DevilutionX: see docs/NELFEPLAY.md.
#include "platform/libretro/retro_village_core.h"

#include "platform/libretro/retro_json.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace devilution {
namespace village {
namespace {

using haven_json::JsonReader;
using haven_json::JsonValue;

constexpr int64_t DayMs = 86400LL * 1000;

// Day of the week, 0 = Sunday, of days since 1970-01-01 (a Thursday).
int WeekDay(int64_t days)
{
	const int64_t w = (days + 4) % 7;
	return static_cast<int>(w < 0 ? w + 7 : w);
}

int64_t LastSunday(int year, int month)
{
	const int lastDay = month == 3 || month == 10 ? 31 : 30;
	const int64_t days = DaysFromCivil(year, month, lastDay);
	return days - WeekDay(days);
}

bool TimeOfDay(const std::string &text, int &seconds)
{
	int h = 0, m = 0;
	if (std::sscanf(text.c_str(), "%d:%d", &h, &m) != 2 || h < 0 || h > 24 || m < 0 || m > 59) return false;
	seconds = h * 3600 + m * 60;
	return true;
}

const JsonValue *Field(const JsonValue &object, const char *key, JsonValue::Kind kind)
{
	const JsonValue *value = object.Get(key);
	return value != nullptr && value->kind == kind ? value : nullptr;
}

std::string Text(const JsonValue &object, const char *key)
{
	const JsonValue *value = Field(object, key, JsonValue::String);
	return value != nullptr ? value->text : std::string();
}

} // namespace

int64_t DaysFromCivil(int year, int month, int day)
{
	// Howard Hinnant's days_from_civil.
	year -= month <= 2 ? 1 : 0;
	const int64_t era = (year >= 0 ? year : year - 399) / 400;
	const unsigned yoe = static_cast<unsigned>(year - era * 400);
	const unsigned doy = (153 * (month > 2 ? month - 3 : month + 9) + 2) / 5 + day - 1;
	const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
	return era * 146097 + static_cast<int64_t>(doe) - 719468;
}

void CivilFromDays(int64_t days, int &year, int &month, int &day)
{
	days += 719468;
	const int64_t era = (days >= 0 ? days : days - 146096) / 146097;
	const unsigned doe = static_cast<unsigned>(days - era * 146097);
	const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
	const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
	const unsigned mp = (5 * doy + 2) / 153;
	day = static_cast<int>(doy - (153 * mp + 2) / 5 + 1);
	month = static_cast<int>(mp < 10 ? mp + 3 : mp - 9);
	year = static_cast<int>(yoe) + static_cast<int>(era * 400) + (month <= 2 ? 1 : 0);
}

Clock ParisClock(int64_t unixSeconds)
{
	int64_t utcDays = unixSeconds / 86400;
	if (unixSeconds % 86400 < 0) --utcDays;
	int y, m, d;
	CivilFromDays(utcDays, y, m, d);
	const int64_t summerBegins = LastSunday(y, 3) * 86400 + 3600;
	const int64_t summerEnds = LastSunday(y, 10) * 86400 + 3600;
	Clock clock;
	clock.summer = unixSeconds >= summerBegins && unixSeconds < summerEnds;
	const int64_t local = unixSeconds + (clock.summer ? 7200 : 3600);
	clock.days = local / 86400;
	if (local % 86400 < 0) --clock.days;
	clock.secondsOfDay = static_cast<int>(local - clock.days * 86400);
	CivilFromDays(clock.days, clock.year, clock.month, clock.day);
	return clock;
}

std::string AnchorDate(const Clock &clock, int anchorS)
{
	int y, m, d;
	CivilFromDays(clock.days - (clock.secondsOfDay < anchorS ? 1 : 0), y, m, d);
	char text[16];
	std::snprintf(text, sizeof(text), "%04d-%02d-%02d", y, m, d);
	return text;
}

int64_t MsSinceAnchor(const Clock &clock, int msOfSecond, int anchorS)
{
	int64_t s = clock.secondsOfDay - anchorS;
	if (s < 0) s += 86400;
	return s * 1000 + msOfSecond;
}

GameTime GameTimeAt(int64_t unixMs, int anchorS, int scale)
{
	GameTime out;
	if (scale <= 1) {
		// The day of Paris itself.
		const Clock clock = ParisClock(unixMs / 1000 - (unixMs % 1000 < 0 ? 1 : 0));
		const int msOfSecond = static_cast<int>(((unixMs % 1000) + 1000) % 1000);
		out.day = AnchorDate(clock, anchorS);
		out.msSinceAnchor = MsSinceAnchor(clock, msOfSecond, anchorS);
		out.secondsOfDay = clock.secondsOfDay;
		out.gameMsOfDay = clock.secondsOfDay * 1000LL + msOfSecond;
		return out;
	}
	// A fixed anchor in UTC (user, 09/12): no jump at the changes of summer time.
	// Offset 0: noon of the game falls at 11:00 UTC (noon of Paris in winter), and
	// at every odd hour of UTC.
	const int64_t game = unixMs * scale; // game ms since 1970-01-01 00:00 UTC
	out.gameMsOfDay = ((game % DayMs) + DayMs) % DayMs;
	out.secondsOfDay = static_cast<int>(out.gameMsOfDay / 1000);
	const int64_t sinceAnchor = game - anchorS * 1000LL;
	int64_t n = sinceAnchor / DayMs;
	if (sinceAnchor % DayMs < 0) --n;
	out.day = "g" + std::to_string(n); // the number of the game day (seed of the +-20 %)
	out.msSinceAnchor = (sinceAnchor - n * DayMs) / scale;
	return out;
}

uint32_t Fnv1a(const std::string &text)
{
	uint32_t h = 0x811C9DC5U;
	for (const unsigned char c : text) {
		h ^= c;
		h *= 0x01000193U;
	}
	return h;
}

int64_t VaryWait(int64_t ms, uint32_t hash, int permille)
{
	// ms - ms * v / 1000 + ms * v * 2 h / (1000 * 2^32), floors of non-negative
	// numbers (same formula in the lab compiler).
	const uint64_t up = static_cast<uint64_t>(ms) * static_cast<uint64_t>(permille) * 2ULL * hash;
	return ms - ms * permille / 1000 + static_cast<int64_t>(up / (1000ULL << 32));
}

int DirectionOf(int dx, int dy)
{
	dx = (dx > 0) - (dx < 0);
	dy = (dy > 0) - (dy < 0);
	static constexpr int Table[3][3] = {
		// dy = -1, 0, 1 for dx = -1
		{ 4, 3, 2 },
		{ 5, -1, 1 },
		{ 6, 7, 0 },
	};
	return Table[dx + 1][dy + 1];
}

int DirectionFromText(const std::string &text)
{
	static const char *const Names[] = { "S", "SW", "W", "NW", "N", "NE", "E", "SE" };
	for (int i = 0; i < 8; ++i)
		if (text == Names[i]) return i;
	return -1;
}

bool ParseRoute(const std::string &text, int walkMs, Route &out)
{
	out = {};
	size_t i = 0;
	while (i < text.size()) {
		size_t bar = text.find('|', i);
		if (bar == std::string::npos) bar = text.size();
		const std::string part = text.substr(i, bar - i);
		i = bar + 1;
		const size_t colon = part.find(':');
		if (colon == std::string::npos || colon == 0) return false;
		Leg leg;
		leg.place = part.substr(0, colon);
		std::string tiles = part.substr(colon + 1);
		if (const size_t slash = tiles.find('/'); slash != std::string::npos) {
			std::string portal = tiles.substr(slash + 1);
			tiles.resize(slash);
			if (!portal.empty() && portal.back() == 'h') {
				leg.hidden = true;
				portal.pop_back();
			}
			leg.portalMs = std::atoi(portal.c_str());
			if (leg.portalMs < 0) return false;
		}
		size_t j = 0;
		while (j < tiles.size()) {
			size_t space = tiles.find(' ', j);
			if (space == std::string::npos) space = tiles.size();
			Tile tile;
			if (std::sscanf(tiles.substr(j, space - j).c_str(), "%d,%d", &tile.x, &tile.y) != 2) return false;
			if (!leg.tiles.empty()) {
				const Tile &last = leg.tiles.back();
				if (std::abs(last.x - tile.x) > 1 || std::abs(last.y - tile.y) > 1 || last == tile) return false;
			}
			leg.tiles.push_back(tile);
			j = space + 1;
		}
		if (leg.tiles.empty()) return false;
		out.ms += static_cast<int64_t>(leg.tiles.size() - 1) * walkMs + leg.portalMs;
		out.legs.push_back(std::move(leg));
	}
	return true;
}

bool ParseVillage(const std::string &text, Village &out, std::string &error)
{
	out = {};
	JsonValue root;
	if (!JsonReader(text).Parse(root) || root.kind != JsonValue::Object) {
		error = "unreadable village";
		return false;
	}
	if (Text(root, "schema") != "nelfeplay.village/1") {
		error = "unknown schema";
		return false;
	}
	if (!TimeOfDay(Text(root, "anchor"), out.anchorS)) {
		error = "bad anchor";
		return false;
	}
	if (const JsonValue *v = Field(root, "vary_permille", JsonValue::Number)) out.varyPermille = std::clamp(static_cast<int>(v->number), 0, 900);
	if (const JsonValue *v = Field(root, "walk_ms", JsonValue::Number)) out.walkMs = std::clamp(static_cast<int>(v->number), 100, 5000);
	if (const JsonValue *v = Field(root, "scale", JsonValue::Number)) {
		out.scale = static_cast<int>(v->number);
		if (out.scale < 1 || out.scale > 24 || 86400 % out.scale != 0 || (out.anchorS * 1000LL) % out.scale != 0) {
			error = "bad scale";
			return false;
		}
	}
	const JsonValue *actors = Field(root, "actors", JsonValue::Array);
	if (actors == nullptr) {
		error = "no actors";
		return false;
	}
	for (const JsonValue &a : actors->items) {
		Actor actor;
		actor.id = Text(a, "id");
		actor.name = Text(a, "name");
		actor.idle = Text(a, "idle");
		actor.walk = Text(a, "walk");
		actor.talk = Text(a, "talk");
		if (actor.id.empty()) {
			error = "actor without id";
			return false;
		}
		const std::string who = actor.id + ": ";
		if (const JsonValue *offsets = Field(a, "offsets", JsonValue::Array)) {
			for (const JsonValue &o : offsets->items) {
				if (o.kind != JsonValue::Array || o.items.size() != 5 || o.items[0].kind != JsonValue::String) continue;
				Offset offset;
				offset.place = o.items[0].text;
				offset.tile = { static_cast<int>(o.items[1].number), static_cast<int>(o.items[2].number) };
				offset.dx = std::clamp(static_cast<int>(o.items[3].number), -32, 32);
				offset.dy = std::clamp(static_cast<int>(o.items[4].number), -16, 16);
				actor.offsets.push_back(offset);
			}
		}
		if (const JsonValue *recolor = Field(a, "recolor", JsonValue::Array)) {
			for (const JsonValue &r : recolor->items) {
				if (r.kind != JsonValue::Array || r.items.size() != 2) continue;
				const int from = static_cast<int>(r.items[0].number), to = static_cast<int>(r.items[1].number);
				if (from < 0 || to < 0 || from + 16 > 256 || to + 16 > 256) continue;
				actor.recolor.emplace_back(from, to);
			}
		}
		const JsonValue *routines = Field(a, "routines", JsonValue::Array);
		if (routines == nullptr || routines->items.empty()) {
			error = who + "no routines";
			return false;
		}
		for (const JsonValue &r : routines->items) {
			Routine routine;
			routine.id = Text(r, "id");
			if (const JsonValue *v = Field(r, "rest_ms", JsonValue::Number)) routine.restMs = static_cast<int64_t>(v->number);
			const JsonValue *stops = Field(r, "stops", JsonValue::Array);
			const JsonValue *routes = Field(r, "routes", JsonValue::Array);
			if (stops == nullptr || routes == nullptr || stops->items.empty() || routes->items.size() != stops->items.size()) {
				error = who + routine.id + ": stops and routes";
				return false;
			}
			for (const JsonValue &s : stops->items) {
				if (s.kind != JsonValue::Array || s.items.size() != 5 || s.items[0].kind != JsonValue::String) {
					error = who + routine.id + ": bad stop";
					return false;
				}
				Stop stop;
				stop.place = s.items[0].text;
				stop.tile = { static_cast<int>(s.items[1].number), static_cast<int>(s.items[2].number) };
				stop.waitMs = static_cast<int>(s.items[3].number);
				stop.facing = s.items[4].kind == JsonValue::String ? DirectionFromText(s.items[4].text) : -1;
				if (stop.waitMs != RestWait && stop.waitMs < 0) {
					error = who + routine.id + ": bad wait";
					return false;
				}
				routine.stops.push_back(stop);
			}
			for (size_t i = 0; i < routes->items.size(); ++i) {
				Route route;
				if (routes->items[i].kind != JsonValue::String || !ParseRoute(routes->items[i].text, out.walkMs, route)) {
					error = who + routine.id + ": bad route " + std::to_string(i);
					return false;
				}
				// A route of a loop leads from its stop to the next one.
				if (!route.legs.empty()) {
					const Stop &from = routine.stops[i];
					const Stop &to = routine.stops[(i + 1) % routine.stops.size()];
					if (route.legs.front().place != from.place || route.legs.front().tiles.front() != from.tile
					    || route.legs.back().place != to.place || route.legs.back().tiles.back() != to.tile) {
						error = who + routine.id + ": route " + std::to_string(i) + " does not join its stops";
						return false;
					}
				}
				routine.routes.push_back(std::move(route));
			}
			actor.routines.push_back(std::move(routine));
		}
		const int count = static_cast<int>(actor.routines.size());
		const JsonValue *spans = Field(a, "spans", JsonValue::Array);
		if (spans == nullptr || spans->items.empty()) {
			error = who + "no spans";
			return false;
		}
		for (const JsonValue &s : spans->items) {
			Span span;
			if (s.kind != JsonValue::Array || s.items.size() != 3 || s.items[0].kind != JsonValue::String || s.items[1].kind != JsonValue::String
			    || !TimeOfDay(s.items[0].text, span.fromS) || !TimeOfDay(s.items[1].text, span.toS)) {
				error = who + "bad span";
				return false;
			}
			span.routine = static_cast<int>(s.items[2].number);
			if (span.routine < 0 || span.routine >= count) {
				error = who + "span routine";
				return false;
			}
			actor.spans.push_back(span);
		}
		if (const JsonValue *transfers = Field(a, "transfers", JsonValue::Array)) {
			for (const JsonValue &t : transfers->items) {
				Transfer transfer;
				const JsonValue *from = Field(t, "from", JsonValue::Number);
				const JsonValue *to = Field(t, "to", JsonValue::Number);
				const JsonValue *routes = Field(t, "routes", JsonValue::Array);
				if (from == nullptr || to == nullptr || routes == nullptr) {
					error = who + "bad transfer";
					return false;
				}
				transfer.from = static_cast<int>(from->number);
				transfer.to = static_cast<int>(to->number);
				if (transfer.from < 0 || transfer.from >= count || transfer.to < 0 || transfer.to >= count
				    || routes->items.size() != actor.routines[transfer.from].stops.size()) {
					error = who + "transfer routines";
					return false;
				}
				for (const JsonValue &r : routes->items) {
					Route route;
					if (r.kind != JsonValue::String || !ParseRoute(r.text, out.walkMs, route)) {
						error = who + "bad transfer route";
						return false;
					}
					transfer.routes.push_back(std::move(route));
				}
				actor.transfers.push_back(std::move(transfer));
			}
		}
		out.actors.push_back(std::move(actor));
	}
	if (const JsonValue *swaps = Field(root, "swaps", JsonValue::Array)) {
		for (const JsonValue &w : swaps->items) {
			Swap swap;
			swap.id = Text(w, "id");
			swap.talk = Text(w, "talk");
			swap.idle = Text(w, "idle");
			const JsonValue *spots = Field(w, "spots", JsonValue::Array);
			const JsonValue *hours = Field(w, "hours", JsonValue::Array);
			if (swap.id.empty() || spots == nullptr || hours == nullptr) {
				error = "bad swap";
				return false;
			}
			for (const JsonValue &s : spots->items) {
				if (s.kind != JsonValue::Array || s.items.size() != 4 || s.items[0].kind != JsonValue::String || s.items[1].kind != JsonValue::String) {
					error = swap.id + ": bad spot";
					return false;
				}
				swap.spots.push_back({ s.items[0].text, s.items[1].text, { static_cast<int>(s.items[2].number), static_cast<int>(s.items[3].number) } });
			}
			for (const JsonValue &h : hours->items) {
				Span span;
				if (h.kind != JsonValue::Array || h.items.size() != 3 || h.items[0].kind != JsonValue::String || h.items[1].kind != JsonValue::String
				    || !TimeOfDay(h.items[0].text, span.fromS) || !TimeOfDay(h.items[1].text, span.toS)) {
					error = swap.id + ": bad hours";
					return false;
				}
				span.routine = static_cast<int>(h.items[2].number);
				if (span.routine < 0 || span.routine >= static_cast<int>(swap.spots.size())) {
					error = swap.id + ": bad spot index";
					return false;
				}
				swap.hours.push_back(span);
			}
			out.swaps.push_back(std::move(swap));
		}
	}
	return true;
}

int SwapSpotAt(const Swap &swap, int secondsOfDay)
{
	for (const Span &span : swap.hours) {
		const bool inside = span.fromS <= span.toS ? secondsOfDay >= span.fromS && secondsOfDay < span.toS
		                                           : secondsOfDay >= span.fromS || secondsOfDay < span.toS;
		if (inside) return span.routine;
	}
	return -1;
}

std::vector<Segment> BuildDay(const Village &village, const Actor &actor, const std::string &date, std::string *error)
{
	std::vector<Segment> day;
	auto fail = [&](const std::string &why) {
		if (error != nullptr) *error = actor.id + ": " + why;
		day.clear();
		return day;
	};
	// Spans in ms since the anchor, sorted; the span over the anchor is cut in two.
	struct Norm {
		int64_t begin, end;
		int routine;
	};
	std::vector<Norm> spans;
	const int64_t DayMs = village::DayMs / village.scale; // one game day in real ms
	for (const Span &s : actor.spans) {
		int length = ((s.toS - s.fromS) % 86400 + 86400) % 86400;
		if (length == 0) length = 86400;
		const int begin = ((s.fromS - village.anchorS) % 86400 + 86400) % 86400;
		spans.push_back({ begin * 1000LL / village.scale, (begin + static_cast<int64_t>(length)) * 1000 / village.scale, s.routine });
	}
	std::stable_sort(spans.begin(), spans.end(), [](const Norm &a, const Norm &b) { return a.begin < b.begin; });
	if (spans.front().begin != 0) {
		const Norm last = spans.back();
		if (last.end <= DayMs) return fail("spans do not cover the anchor");
		spans.pop_back();
		spans.insert(spans.begin(), { 0, last.end - DayMs, last.routine });
		spans.push_back({ last.begin, DayMs, last.routine });
	}
	for (size_t k = 1; k < spans.size(); ++k)
		if (spans[k].begin != spans[k - 1].end) return fail("gap or overlap between spans");
	if (spans.back().end != DayMs) return fail("the day is not 24 hours");

	int64_t t = 0;
	int prevRoutine = -1, prevStop = 0;
	for (size_t k = 0; k < spans.size(); ++k) {
		const int64_t b = spans[k].end;
		const Routine &r = actor.routines[spans[k].routine];
		if (prevRoutine >= 0) {
			const Transfer *transfer = nullptr;
			for (const Transfer &tr : actor.transfers)
				if (tr.from == prevRoutine && tr.to == spans[k].routine) transfer = &tr;
			if (transfer == nullptr) return fail("missing transfer " + std::to_string(prevRoutine) + " -> " + std::to_string(spans[k].routine));
			const Route &route = transfer->routes[prevStop];
			if (route.ms > 0) {
				day.push_back({ t, t + route.ms, spans[k].routine, -1, &route });
				t += route.ms;
			}
		}
		size_t i = 0;
		int cycle = 0;
		for (;;) {
			const Stop &s = r.stops[i];
			int64_t wait;
			if (s.waitMs == RestWait) {
				wait = r.restMs >= 0 ? r.restMs : b - t;
			} else {
				const std::string key = date + "|" + actor.id + "|" + std::to_string(k) + "|" + std::to_string(cycle) + "|" + std::to_string(i);
				wait = VaryWait(s.waitMs, Fnv1a(key), village.varyPermille);
			}
			if (s.waitMs != RestWait || r.restMs >= 0) wait = std::max<int64_t>(wait, 1000);
			const int64_t end = std::min(t + wait, b);
			if (end > t) day.push_back({ t, end, spans[k].routine, static_cast<int>(i), nullptr });
			t = std::max(t, end);
			if (t >= b) break;
			const Route &route = r.routes[i];
			if (route.ms > 0) day.push_back({ t, t + route.ms, spans[k].routine, -1, &route });
			t += route.ms;
			i = (i + 1) % r.stops.size();
			if (i == 0) ++cycle;
			if (t >= b) break;
		}
		prevRoutine = spans[k].routine;
		prevStop = static_cast<int>(i);
	}
	return day;
}

bool PoseAt(const Village &village, const Actor &actor, const std::vector<Segment> &day, int64_t ms, Pose &out)
{
	out = {};
	if (day.empty()) return false;
	auto it = std::upper_bound(day.begin(), day.end(), ms, [](int64_t v, const Segment &s) { return v < s.end; });
	if (it == day.end()) it = day.end() - 1;
	const Segment &seg = *it;
	out.routine = seg.routine;
	out.segmentEnd = seg.end;
	if (seg.route == nullptr) {
		const Stop &stop = actor.routines[seg.routine].stops[seg.stop];
		out.place = stop.place;
		out.tile = out.from = stop.tile;
		out.dir = stop.facing;
		out.stop = seg.stop;
		return true;
	}
	int64_t u = std::max<int64_t>(0, ms - seg.begin);
	for (const Leg &leg : seg.route->legs) {
		const int64_t walk = static_cast<int64_t>(leg.tiles.size() - 1) * village.walkMs;
		if (u < walk) {
			const size_t k = static_cast<size_t>(u / village.walkMs);
			out.place = leg.place;
			out.from = leg.tiles[k];
			out.tile = leg.tiles[k + 1];
			out.progressMs = static_cast<int>(u % village.walkMs);
			out.dir = DirectionOf(out.tile.x - out.from.x, out.tile.y - out.from.y);
			out.walking = true;
			return true;
		}
		u -= walk;
		if (u < leg.portalMs) return true; // in a passage: drawn nowhere
		u -= leg.portalMs;
	}
	const Leg &last = seg.route->legs.back();
	out.place = last.place;
	out.tile = out.from = last.tiles.back();
	return true;
}

} // namespace village
} // namespace devilution
