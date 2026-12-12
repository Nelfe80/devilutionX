// NelfePlay haven: the living village in the game. Modified from upstream DevilutionX: see docs/NELFEPLAY.md.
#include "platform/libretro/retro_village.h"
#include "platform/libretro/retro_anim_sociales.h"

#include "platform/libretro/retro_frontend.h"
#include "platform/libretro/retro_haven.h"
#include "platform/libretro/retro_musique.h"
#include "platform/libretro/retro_havre_ui.h"
#include "platform/libretro/retro_quetes.h"
#include "platform/libretro/retro_village_core.h"
#include "platform/libretro/retro_ville_jour.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <vector>

#include "diablo.h"
#include "diablo_msg.hpp"
#include "engine.h"
#include "engine/assets.hpp"
#include "engine/load_cel.hpp"
#include "engine/load_file.hpp"
#include "engine/palette.h"
#include "engine/path.h"
#include "lighting.h"
#include "engine/render/clx_render.hpp"
#include "levels/gendung.h"
#include "minitext.h"
#include "player.h"
#include "stores.h"
#include "towners.h"
#include "utils/language.h"
#include "utils/ui_fwd.h"
#include "platform/libretro/retro_havre_ui.h"

namespace devilution {
namespace {

constexpr const char *VillageAsset = "nelfeplay\\village.json";
constexpr int64_t SnapMs = 10 * 60 * 1000; // farther behind than this: back on the common day

struct Live {
	const village::Actor *actor = nullptr;
	std::vector<village::Segment> day;
	int64_t eff = -1;   // ms since the anchor where the actor is (the common day minus its lag)
	village::Pose pose;
	int towner = -1;    // its Towners entry in the town, -1: none
	TalkID talk = TalkID::None;
	bool talking = false;
	bool still = false;  // did not move this frame (waits for the hero, about to talk): idle pose
	std::array<uint8_t, 256> trn {}; // its colours (recolor), identity without
	bool hasTrn = false;
	int faceHero = -1;  // facing while it talks
	std::optional<OwnedClxSpriteList> idle;
	std::optional<OwnedClxSpriteSheet> walk;
	bool spritesTried = false;
	int line = 0;       // next line of a person without a store menu
	// What the journal said last (place, waiting for the hero, talking).
	std::string loggedPlace = "?";
	bool loggedWait = false, loggedTalk = false;
	bool waitsHero = false; // the hero holds the tile it walks into: it makes way (the hero may step through it)
	// Where it was drawn last frame: a tile changed without walking is a jump (journal).
	std::string seenPlace = "?";
	Point seenTile;
	bool placed = false; // set on the common day this frame (start, new day, out of sight)
};

struct SwapLive {
	const village::Swap *swap = nullptr;
	int shown = -1; // spot where the person is drawn
	std::optional<OwnedClxSpriteList> idle; // drawn in an interior
	bool spritesTried = false;
};

struct VillageState {
	bool read = false;
	bool ok = false;
	village::Village data;
	std::vector<Live> live;
	std::vector<SwapLive> swaps;
	std::string date;
	int64_t last = -1;  // ms since the anchor at the previous update
	// Clock: forced hour and speed for the test benches.
	bool clockSet = false;
	int64_t realStart = 0, virtualStart = 0;
	int speed = 1;
	std::string talkingId;
	uint32_t talkUntil = 0;
	// The counter of the tavern (12/12): a person who serves the hero stops and turns to him until attendUntil.
	std::string attendId;
	Point attendTile { -1, -1 };
	uint32_t attendUntil = 0;
	// Where each person of the hero's interior was drawn this frame (top middle of its sprite), for the bubble of its line.
	struct Head {
		std::string id;
		Point at;
		uint32_t when = 0;
	};
	std::vector<Head> drawnHeads;
	std::string hoverId; // outlined (under the cursor or the gamepad target)
	bool heroBoxed = false; // the hero has no free tile around him (this frame)
	// Day light of the town: the palette of the file (night) and the level laid on it.
	std::array<SDL_Color, 256> townNight {};
	bool townNightRead = false;
	int dayLevel = -1;  // 0 night .. 64 day
	int lastSecondsOfDay = 0;
	// warm[k][i]: the colour i of the town lit by k steps (1-3) of the light of a window (warm[0] = itself).
	std::array<std::array<uint8_t, 256>, 4> warm {};
	std::array<uint8_t, 256> dayTrn {}; // the people (128-255) toward the lit colours of the town
	std::array<uint8_t, 256> dayMonsterTrn {}; // the monsters of an event: their own ramps, lighter (12/12)
};
VillageState V;

int64_t RealUnixMs()
{
	using namespace std::chrono;
	return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

// UTC ms of the village clock. NELFEPLAY_VILLAGE_HEURE=HH:MM[:SS] sets the
// hour of Paris at the start (the day stays today), NELFEPLAY_VILLAGE_VITESSE=n
// runs it n times faster (benches only).
int64_t VillageUnixMs()
{
	if (!V.clockSet) {
		V.clockSet = true;
		V.realStart = RealUnixMs();
		V.virtualStart = V.realStart;
		if (const char *text = std::getenv("NELFEPLAY_VILLAGE_HEURE"); text != nullptr && *text != '\0') {
			int h = 0, m = 0, s = 0;
			if (std::sscanf(text, "%d:%d:%d", &h, &m, &s) >= 2 && h >= 0 && h < 24 && m >= 0 && m < 60) {
				// The hour of the GAME, reached by going back at most one game day.
				const int64_t want = static_cast<int64_t>(h * 3600 + m * 60 + s) * 1000;
				const int scale = std::max(1, V.data.scale);
				if (scale > 1) {
					const int64_t now = village::GameTimeAt(V.realStart, V.data.anchorS, scale).gameMsOfDay;
					const int64_t back = ((now - want) % (86400LL * 1000) + 86400LL * 1000) % (86400LL * 1000);
					V.virtualStart = V.realStart - (back + scale - 1) / scale;
				} else {
					const village::Clock now = village::ParisClock(V.realStart / 1000);
					V.virtualStart = V.realStart - V.realStart % 1000 + want - now.secondsOfDay * 1000LL;
				}
				RetroCoreLogInfo(std::string("Village: clock forced to ") + text + " (game hour).");
			}
		}
		if (const char *text = std::getenv("NELFEPLAY_VILLAGE_VITESSE"); text != nullptr && *text != '\0') {
			V.speed = std::clamp(std::atoi(text), 1, 600);
			RetroCoreLogInfo("Village: clock speed x" + std::to_string(V.speed) + ".");
		}
	}
	return V.virtualStart + (RealUnixMs() - V.realStart) * V.speed;
}

TalkID TalkOf(const std::string &text)
{
	if (text == "barmaid") return TalkID::Barmaid;
	if (text == "smith") return TalkID::Smith;
	if (text == "tavern") return TalkID::Tavern;
	if (text == "healer") return TalkID::Healer;
	if (text == "witch") return TalkID::Witch;
	if (text == "storyteller") return TalkID::Storyteller;
	if (text == "drunk") return TalkID::Drunk;
	if (text == "boy") return TalkID::Boy;
	return TalkID::None;
}

int TownerOf(const std::string &id)
{
	_talker_id type;
	if (id == "gillian") type = TOWN_BMAID;
	else if (id == "ogden") type = TOWN_TAVERN;
	else if (id == "griswold") type = TOWN_SMITH;
	else return -1;
	const Towner *towner = GetTowner(type);
	return towner != nullptr ? static_cast<int>(towner - Towners) : -1;
}

void Read()
{
	V.read = true;
	try {
		if (!FindAsset(VillageAsset).ok()) {
			RetroCoreLogInfo("Village: no village.json, the townspeople stay in their places.");
			return;
		}
		size_t size = 0;
		auto data = LoadFileInMem<char>(VillageAsset, &size);
		std::string error;
		if (!village::ParseVillage(std::string(data.get(), size), V.data, error)) {
			RetroCoreLogInfo("Village: village.json refused: " + error);
			return;
		}
	} catch (const std::exception &e) {
		RetroCoreLogInfo(std::string("Village: village.json unreadable: ") + e.what());
		return;
	}
	for (const village::Actor &actor : V.data.actors) {
		Live live;
		live.actor = &actor;
		live.talk = TalkOf(actor.talk);
		V.live.push_back(std::move(live));
	}
	for (const village::Swap &swap : V.data.swaps) {
		SwapLive live;
		live.swap = &swap;
		V.swaps.push_back(std::move(live));
	}
	V.ok = true;
	RetroCoreLogInfo("Village: " + std::to_string(V.live.size()) + " townspeople, " + std::to_string(V.swaps.size()) + " out of sight.");
}

void LoadSprites(Live &live)
{
	if (live.spritesTried || HeadlessMode) return;
	live.spritesTried = true;
	for (int i = 0; i < 256; ++i) live.trn[i] = static_cast<uint8_t>(i);
	for (const auto &[from, to] : live.actor->recolor)
		for (int i = 0; i < 16; ++i) live.trn[from + i] = static_cast<uint8_t>(to + i);
	live.hasTrn = !live.actor->recolor.empty();
	try {
		if (!live.actor->idle.empty()) live.idle = LoadCel(live.actor->idle.c_str(), 96);
		if (!live.actor->walk.empty()) live.walk = LoadCelSheet(live.actor->walk.c_str(), 96);
	} catch (const std::exception &e) {
		RetroCoreLogInfo("Village: sprites of " + live.actor->id + " not loaded: " + e.what());
	}
}

// The day changes at the anchor: every actor back on the common day.
void Rebuild(const std::string &date)
{
	V.date = date;
	for (Live &live : V.live) {
		std::string error;
		live.day = village::BuildDay(V.data, *live.actor, date, &error);
		if (live.day.empty()) RetroCoreLogInfo("Village: day refused: " + error);
		live.eff = -1;
		live.seenPlace = "?";
	}
	RetroCoreLogInfo("Village: day of " + date + ".");
}

// The hero has no free tile around him (walls, objects, people): boxed in.
bool HeroBoxedIn(const char *heroPlace)
{
	if (MyPlayer == nullptr) return false;
	const Point hero = MyPlayer->position.tile;
	const bool inTown = std::strcmp(heroPlace, "town") == 0;
	for (int dx = -1; dx <= 1; ++dx) {
		for (int dy = -1; dy <= 1; ++dy) {
			const Point n = hero + Displacement { dx, dy };
			if (n == hero || !InDungeonBounds(n) || !IsTileWalkable(n)) continue;
			if (inTown ? dMonster[n.x][n.y] != 0 : RetroHavenEdgeBlocks(hero, n)) continue;
			if (dx != 0 && dy != 0 && RetroHavenDiagonalPass(hero, n) == false && (IsTileSolid(hero + Displacement { dx, 0 }) || IsTileSolid(hero + Displacement { 0, dy }))) continue;
			return false;
		}
	}
	return true;
}

bool HeroIn(const char *place, Point tile, const char *heroPlace)
{
	if (MyPlayer == nullptr || std::strcmp(place, heroPlace) != 0) return false;
	return MyPlayer->position.tile == tile || MyPlayer->position.future == tile;
}

Point P(const village::Tile &t) { return { t.x, t.y }; }

int TileDistance(Point a, Point b) { return std::max(std::abs(a.x - b.x), std::abs(a.y - b.y)); }

// Wants to stop where it is: it talks with the hero, or the hero walks to it to talk.
bool WantsStop(const Live &live)
{
	if (live.talking) return true;
	return live.towner >= 0 && MyPlayer != nullptr && MyPlayer->destAction == ACTION_TALK && MyPlayer->destParam1 == live.towner;
}

bool SeenInTown(Point tile, bool inTown);

// The hero may see it: in his place, and in the town, on his screen (or a margin).
bool InSight(const village::Pose &pose, const char *heroPlace)
{
	if (pose.place.empty() || std::strcmp(pose.place.c_str(), heroPlace) != 0) return false;
	if (pose.place != "town") return true;
	return SeenInTown(P(pose.tile), true) || (pose.walking && SeenInTown(P(pose.from), true));
}

// A townsperson never changes tile without walking (user, 10/12): blocked, it
// waits in its rest pose; far off the common day, it goes back on it only out
// of the hero's sight; beside a hero shut in, it leaves its stop and walks on
// (interiors: the hero may also step through it, RetroHavenEdgeBlocks).
void Advance(Live &live, int64_t now, int64_t dt, const char *heroPlace)
{
	if (live.day.empty()) return;
	const int walkMs = V.data.walkMs;
	if (live.eff < 0) {
		live.eff = now;
		live.placed = true;
	}
	if (now - live.eff > SnapMs || live.eff > now + SnapMs) {
		village::Pose was, should;
		village::PoseAt(V.data, *live.actor, live.day, live.eff, was);
		village::PoseAt(V.data, *live.actor, live.day, now, should);
		if (!InSight(was, heroPlace) && !InSight(should, heroPlace)) {
			RetroCoreLogInfo("Village: " + live.actor->id + " back on the common day out of sight (lag " + std::to_string((now - live.eff) / 1000) + " s).");
			live.eff = now;
			live.placed = true;
		}
	}
	int64_t eff = live.eff;
	village::Pose here;
	village::PoseAt(V.data, *live.actor, live.day, eff, here);
	// Never the one who shuts the hero in (user, 09/12): at a stop beside him, it
	// leaves now, from the same tile (ahead of the day, its next stops wait for it).
	if (dt > 0 && V.heroBoxed && !here.walking && !here.place.empty() && std::strcmp(here.place.c_str(), heroPlace) == 0 && MyPlayer != nullptr
	    && !live.talking && TileDistance(P(here.tile), MyPlayer->position.tile) <= 1 && here.segmentEnd > eff && here.segmentEnd - now <= SnapMs) {
		RetroCoreLogInfo("Village: " + live.actor->id + " leaves its stop, the hero is shut in.");
		eff = here.segmentEnd;
		village::PoseAt(V.data, *live.actor, live.day, eff, here);
	}
	live.waitsHero = false;
	if (WantsStop(live)) {
		// The first safe moment: the end of the step in progress.
		if (here.walking) eff = std::min(eff + dt, eff - here.progressMs + walkMs - 1);
	} else {
		// Ahead of the common day: it walks on and waits at its stops.
		int64_t next = eff > now ? (here.walking ? eff + dt : eff) : std::min(eff + dt, now);
		village::Pose ahead;
		village::PoseAt(V.data, *live.actor, live.day, next, ahead);
		// The tile it would step into holds the hero: it waits at the end of its step, in its rest pose, as long as he stays.
		// Coming through a door onto the tile where the hero stands counts too: it waits behind the door.
		const bool entering = here.place.empty() || here.place != ahead.place;
		const bool blocked = ahead.walking && ((ahead.tile != here.tile && HeroIn(ahead.place.c_str(), P(ahead.tile), heroPlace))
		                                          || (entering && HeroIn(ahead.place.c_str(), P(ahead.from), heroPlace)));
		if (blocked) {
			if (here.walking) next = std::min(next, eff - here.progressMs + walkMs - 1);
			else next = eff;
		}
		live.waitsHero = blocked;
		if (dt > 0 && blocked != live.loggedWait) {
			live.loggedWait = blocked;
			RetroCoreLogInfo("Village: " + live.actor->id + (blocked ? " waits for the hero at " + std::to_string(ahead.tile.x) + "," + std::to_string(ahead.tile.y) : std::string(" walks on")) + ".");
		}
		eff = next;
		// Late at a stop: the stop is shortened (it stands still, nothing shows).
		village::Pose at;
		village::PoseAt(V.data, *live.actor, live.day, eff, at);
		if (!at.walking && !at.place.empty() && eff < now) eff += std::min(now - eff, std::max<int64_t>(0, at.segmentEnd - 1000 - eff));
	}
	live.still = dt > 0 && eff == live.eff;
	live.eff = eff;
	village::PoseAt(V.data, *live.actor, live.day, eff, live.pose);
	// Never a tile changed without walking (user, 10/12): one tile at most, a place only through a door.
	if (!live.placed && live.seenPlace != "?") {
		const bool samePlace = live.pose.place == live.seenPlace;
		if ((samePlace && !live.pose.place.empty() && TileDistance(P(live.pose.tile), live.seenTile) > 1)
		    || (!samePlace && !live.pose.place.empty() && !live.seenPlace.empty()))
			RetroCoreLogInfo("Village: JUMP " + live.actor->id + " " + live.seenPlace + " " + std::to_string(live.seenTile.x) + "," + std::to_string(live.seenTile.y) + " -> " + live.pose.place + " "
			    + std::to_string(live.pose.tile.x) + "," + std::to_string(live.pose.tile.y) + " (lag " + std::to_string((now - eff) / 1000) + " s).");
	}
	live.placed = false;
	live.seenPlace = live.pose.place;
	live.seenTile = P(live.pose.tile);
	if (live.pose.place != live.loggedPlace) {
		live.loggedPlace = live.pose.place;
		RetroCoreLogInfo("Village: " + live.actor->id + (live.pose.place.empty() ? std::string(" passes a door") : " in " + live.pose.place + " " + std::to_string(live.pose.tile.x) + "," + std::to_string(live.pose.tile.y))
		    + " (lag " + std::to_string((now - eff) / 1000) + " s).");
	}
	if (live.talking != live.loggedTalk) {
		live.loggedTalk = live.talking;
		RetroCoreLogInfo("Village: " + live.actor->id + (live.talking ? " stops to talk" : " goes on") + " at " + std::to_string(live.pose.tile.x) + "," + std::to_string(live.pose.tile.y)
		    + " (lag " + std::to_string((now - eff) / 1000) + " s).");
	}
}

// A Towners entry moved to a tile of the town (or out of the map).
void PlaceTowner(int index, bool shown, Point want)
{
	Towner &towner = Towners[index];
	const int mark = index + 1;
	if (!shown) want = { 0, 0 };
	if (towner.position == want) return;
	if (InDungeonBounds(towner.position) && dMonster[towner.position.x][towner.position.y] == mark)
		dMonster[towner.position.x][towner.position.y] = 0;
	if (shown && InDungeonBounds(want) && dMonster[want.x][want.y] == 0) {
		dMonster[want.x][want.y] = mark;
		towner.position = want;
	} else {
		towner.position = { 0, 0 };
	}
}

// Its Towners entry follows it in the town; away, it leaves the map.
void SyncTowner(const Live &live)
{
	if (live.towner >= 0) PlaceTowner(live.towner, live.pose.place == "town", P(live.pose.tile));
}

// A tile of the town the local hero may see (screen and a margin for tall sprites).
bool SeenInTown(Point tile, bool inTown)
{
	if (!inTown) return false;
	const int dx = tile.x - ViewPosition.x, dy = tile.y - ViewPosition.y;
	const int sx = (dx - dy) * 32, sy = (dx + dy) * 16;
	return std::abs(sx) <= gnScreenWidth / 2 + 96 && sy >= -static_cast<int>(gnViewportHeight) / 2 - 160 && sy <= gnViewportHeight / 2 + 96;
}

int SwapTowner(const std::string &id)
{
	_talker_id type;
	if (id == "wirt") type = TOWN_PEGBOY;
	else if (id == "pepin") type = TOWN_HEALER;
	else if (id == "farnham") type = TOWN_DRUNK;
	else if (id == "cain") type = TOWN_STORY;
	else return -1;
	const Towner *towner = GetTowner(type);
	return towner != nullptr ? static_cast<int>(towner - Towners) : -1;
}

bool SpotSeen(const village::SwapSpot &spot, const char *heroPlace, bool inTown)
{
	if (spot.place == "town") return SeenInTown(P(spot.tile), inTown);
	return spot.place == heroPlace;
}

void UpdateSwaps(int secondsOfDay, const char *heroPlace, bool inTown)
{
	for (SwapLive &s : V.swaps) {
		const int want = village::SwapSpotAt(*s.swap, secondsOfDay);
		if (want < 0) continue;
		if (s.shown < 0) s.shown = want;
		if (want != s.shown && V.talkingId != s.swap->id && !SpotSeen(s.swap->spots[s.shown], heroPlace, inTown)
		    && !SpotSeen(s.swap->spots[want], heroPlace, inTown)) {
			RetroCoreLogInfo("Village: " + s.swap->id + " goes to the " + s.swap->spots[want].name + " (" + s.swap->spots[want].place + ").");
			s.shown = want;
		}
		const village::SwapSpot &spot = s.swap->spots[s.shown];
		if (inTown) {
			const int index = SwapTowner(s.swap->id);
			if (index >= 0) PlaceTowner(index, spot.place == "town", P(spot.tile));
		} else if (spot.place == heroPlace && !s.spritesTried && !HeadlessMode) {
			s.spritesTried = true;
			try {
				s.idle = LoadCel(s.swap->idle.c_str(), 96);
			} catch (const std::exception &e) {
				RetroCoreLogInfo("Village: sprite of " + s.swap->id + " not loaded: " + e.what());
			}
		}
	}
}

Displacement Slide(const village::Pose &pose)
{
	if (!pose.walking) return { 0, 0 };
	const int dx = pose.tile.x - pose.from.x, dy = pose.tile.y - pose.from.y;
	const int left = V.data.walkMs - pose.progressMs;
	return { -(dx - dy) * 32 * left / V.data.walkMs, -(dx + dy) * 16 * left / V.data.walkMs };
}

std::optional<ClxSprite> PoseSprite(const Live &live, bool idleNative)
{
	const village::Pose &pose = live.pose;
	// Walks only on its way; anywhere it stands (a stop, a talk, waiting for the
	// hero) it takes its idle animation (user, 09/12).
	const bool walking = live.walk && pose.walking && !live.talking && !live.still && pose.dir >= 0;
	// Social animations (11/12): an outfit (Gillian's tray while she serves) or a gesture asked by a module.
	if (std::optional<ClxSprite> social = RetroAnimSocialeSpriteHabitant(live.actor->id, pose.place, walking, pose.dir, pose.progressMs, V.data.walkMs)) return social;
	if (walking) {
		const ClxSpriteList list = (*live.walk)[static_cast<size_t>(pose.dir)];
		const uint32_t frame = static_cast<uint32_t>(pose.progressMs) * list.numSprites() / static_cast<uint32_t>(V.data.walkMs);
		return list[std::min(frame, list.numSprites() - 1)];
	}
	if (idleNative || !live.idle) return std::nullopt;
	const ClxSpriteList list = *live.idle;
	const uint32_t count = std::max<uint32_t>(1, list.numSprites());
	const uint32_t step = (SDL_GetTicks() / 150U) % (2 * count);
	return list[step < count ? step : 2 * count - 1 - step];
}

Displacement OffsetAt(const Live &live, const village::Tile &tile)
{
	for (const village::Offset &o : live.actor->offsets)
		if (o.place == live.pose.place && o.tile == tile) return { o.dx, o.dy };
	return { 0, 0 };
}

// The drawing offset of a place (a post hides it): reached along the step into
// the tile and left along the step out of it, never a jump between walk and rest.
Displacement DataOffset(const Live &live)
{
	const village::Pose &pose = live.pose;
	if (!pose.walking) return OffsetAt(live, pose.tile);
	const Displacement in = OffsetAt(live, pose.tile), out = OffsetAt(live, pose.from);
	const int p = std::clamp(pose.progressMs, 0, V.data.walkMs), w = V.data.walkMs;
	return { (out.deltaX * (w - p) + in.deltaX * p) / w, (out.deltaY * (w - p) + in.deltaY * p) / w };
}

// ---------------------------------------------------------------- talk (user, 09/12)
// Our own townspeople talk like those of the game: their menu, Gossip, the
// line spoken in English and the text scrolling in the language of the player.
struct FolkLine {
	const char *text;  // English (msgid), translated when shown
	SfxID sfx;         // a voice of the game, or None
	const char *voice; // or a voice of our assets (nelfeplay\voices), or nullptr
};
struct Folk {
	const char *id;
	const char *title; // the head of its menu
	const char *name;  // "Talk to <name>"
	std::vector<FolkLine> lines;
};

const std::vector<Folk> &FolkList()
{
	static const std::vector<Folk> list = {
		// The priest (cut content of Diablo): his line that stands without his cut
		// quests, in a voice made for NelfePlay (user, 10/12: the recorded ones replaced).
		{ "tremain", N_("Tremain the Priest"), N_("Tremain"), {
		      { N_("All I can do now is pray for us all."), SfxID::None, "nelfeplay\\voices\\tremain_00.wav" },
		  } },
		// The cook of the Rising Sun (our own): voices made for NelfePlay (English).
		{ "garda", N_("Garda the Cook"), N_("Garda"), {
		      { N_("The stew has been on the fire since dawn. Ogden says it is the same stew as last week. I say a pot that never runs dry is a blessing, in times like these."), SfxID::None, "nelfeplay\\voices\\garda_01.wav" },
		      { N_("Ogden counts the barrels, and I count the bowls. Fewer bowls come back every week. Those who go down into the cathedral do not come up hungry, if they come up at all."), SfxID::None, "nelfeplay\\voices\\garda_02.wav" },
		      { N_("Mind the floor, I have just scrubbed it. Mud, ash, and worse. I do not ask what you bring back from below. I only ask that you leave it at the door."), SfxID::None, "nelfeplay\\voices\\garda_03.wav" },
		      { N_("Gillian works too hard. Between her grandmother and the tables, she never sits down. Somebody has to feed that girl, and I would rather it be me."), SfxID::None, "nelfeplay\\voices\\garda_04.wav" },
		      { N_("I came to Tristram to cook for travellers. Now the only travellers are those who come to die in the labyrinth. Eat something first. It is the least I can do."), SfxID::None, "nelfeplay\\voices\\garda_05.wav" },
		      { N_("When old Cain tells his tales by the hearth, the whole room falls silent. I keep a bowl warm for him. Stories are hungry work, he says."), SfxID::None, "nelfeplay\\voices\\garda_06.wav" },
		  } },
	};
	return list;
}

const Folk *FindFolk(const std::string &id)
{
	for (const Folk &folk : FolkList())
		if (id == folk.id) return &folk;
	return nullptr;
}

const Folk *TalkingFolk = nullptr;

// ---------------------------------------------------------------- Tremain (lot 10a)
// His 8 lines (Tremain0..7 of the game, cut content: the game keeps them
// commented in textdat.cpp, so they are ours here, translated in our .po).
const char *const TremainText[8] = {
	N_("All I can do now is pray for us all."),
	N_("I seek a champion to undertake a serious duty, and the people of this town speak well of your courage and skill. The Archbishop Lazarus, once King Leoric's most trusted advisor and a member of our order, has taken the path of evil. Not long ago, Lazarus led a party of simple townsfolk into the labyrinth to find the king's missing son, Albrecht. Only a few of them escaped with their lives. Curse me for a fool! I should have suspected his veiled treachery then! For I have learned that it was Lazarus himself who kidnapped Leoric's son and has since hidden him within the labyrinth. I still don't understand why the Archbishop has turned to the darkness, or what his interest is in Albrecht. Unless... he means to sacrifice him at the full moon. That must be what he has planned! The survivors of his rescue party say that Lazarus was last seen in the deepest bowels of the labyrinth, some sixteen levels beneath the Cathedral. You must hurry, and save the prince from the sacrificial blade of this demented fiend!"),
	N_("Why do you delay?! Time is of the essence! The prince and the people of this kingdom are counting on you!"),
	N_("So, Lazarus has paid the price for his betrayal and justice is served! For your services this day, I bestow this mace unto you. Its name is Lightforge, and it is the holiest of our order's artifacts. As I am the last of this order, I entrust it to you. May the Light guide you."),
	N_("This is terrible! Lazarus will surely burn in Hell for his horrific deed! Although the boy that you describe may not be our prince, I believe that Albrecht may yet be in danger. Whatever vile power lies beneath the ground, has assuredly secured its foothold in our world. All I can do now is pray for us all."),
	N_("I have had a most disturbing experience that I must share with you, my friend. Earlier today, I was called upon to help one of the men that escaped from the labyrinth. He was deranged, violent, and kept lashing out at all of those who tried to calm him. I suspected that he was possessed by some sort of demonic entity, and so began to drive the evil from within him. After many hours, I was able to exorcise a demon who called himself Fleshdoom, but the hellion fled into the labyrinth. You may think that I am mad, but after speaking with the man and battling with Fleshdoom, I believe that the labyrinth has somehow become a gateway to the underworld. As you descend deeper, you may find yourself upon the doorstep of Hell itself. Finally, the man who was possessed retained memories of an ancient demonblade named Shadowfang. If you find the demon Fleshdoom, beware this foul sword. While I fear the dangers below grow even greater, you must find Fleshdoom and slay him. Bring the sword to me and I can destroy it, but do not wield it. For its power can corrupt, absolutely."),
	N_("Fleshdoom's demise is a great good to the world, yet Shadowfang remains! It must be found and destroyed! Do not attempt to use the demonblade, champion. It will corrupt and madden any mortal who wields it. I alone can end its dark evil."),
	N_("Light be praised! You found the cursed demonblade! Only its destruction can ensure the safety of us all! Wait... what treachery is this?! Ow, it burns! Hellfire, consuming me! You must take this, to the Hellforge and cast it in before-NOOOOOOO!"),
};

// His state for this hero, read from haven\player.ini (kept by the API): tremain=vivant|mort,
// tremain.dites=1,5,4,3, lazarus=tue, fleshdoom=tue, shadowfang=porte (until lot 10b gives the
// sword itself), profondeur=<deepest level reached>, lightforge=donnee.
struct TremainState {
	bool read = false;
	bool dead = false;
	std::vector<int> said;
	std::vector<int> saidThisVisit;
	bool lazarusDead = false, fleshdoomDead = false, carriesShadowfang = false, lightforgeGiven = false;
	int depth = 0;
	bool Said(int k) const { return std::find(said.begin(), said.end(), k) != said.end(); }
	bool SaidThisVisit(int k) const { return std::find(saidThisVisit.begin(), saidThisVisit.end(), k) != saidThisVisit.end(); }
};
TremainState Tremain;

void ReadTremain()
{
	// HAV-TRE-02 (L1) : Lazarus tue dans la partie du havre (state.out.json de la session) compte tout de suite.
	if (Tremain.read && !Tremain.lazarusDead && RetroHavenStateValue("lazarus") == "tue") Tremain.lazarusDead = true;
	if (Tremain.read) return;
	Tremain.read = true;
	Tremain.dead = RetroHavenIniValue("tremain") == "mort";
	const std::string said = RetroHavenIniValue("tremain.dites");
	for (size_t i = 0; i < said.size(); ++i)
		if (said[i] >= '0' && said[i] <= '7') Tremain.said.push_back(said[i] - '0');
	Tremain.lazarusDead = RetroHavenIniValue("lazarus") == "tue";
	Tremain.fleshdoomDead = RetroHavenIniValue("fleshdoom") == "tue";
	Tremain.carriesShadowfang = RetroHavenIniValue("shadowfang") == "porte";
	Tremain.lightforgeGiven = RetroHavenIniValue("lightforge") == "donnee";
	Tremain.depth = std::atoi(RetroHavenIniValue("profondeur").c_str());
	RetroCoreLogInfo("Village: tremain " + std::string(Tremain.dead ? "dead" : "alive") + ", depth " + std::to_string(Tremain.depth)
	    + ", lines said " + said + ".");
}

// The keys of Tremain (CONTRAT_ETAT_HAVRE.md 3) given to the haven, which writes the whole set to
// haven\state.out.json (the API merges them, monotonic) ; never "vivant" nor an empty key.
void EmitState(const std::string &, const std::string &)
{
	std::vector<int> quest;
	for (const int s : Tremain.said)
		if (s == 1 || s == 3 || s == 4 || s == 5 || s == 7) quest.push_back(s);
	std::sort(quest.begin(), quest.end());
	quest.erase(std::unique(quest.begin(), quest.end()), quest.end());
	std::string said;
	for (const int s : quest) said += (said.empty() ? "" : ",") + std::to_string(s);
	if (Tremain.dead) RetroHavenSetState("tremain", "mort");
	if (!said.empty()) RetroHavenSetState("tremain.dites", said);
	if (Tremain.lightforgeGiven) RetroHavenSetState("lightforge", "donnee");
	if (Tremain.dead) RetroHavenSetState("state.cathedral", "apres_tremain");
}

void TremainSay(int k)
{
	if (!Tremain.Said(k)) {
		Tremain.said.push_back(k);
		if (k == 1 || k == 3 || k == 4 || k == 5 || k == 7) EmitState("tremain.dites", std::to_string(k));
	}
	Tremain.saidThisVisit.push_back(k);
	RetroCoreLogInfo("Village: tremain says line " + std::to_string(k) + ".");
	// His voice made for NelfePlay (user, 10/12: the recorded ones replaced); the text
	// scrolls at the pace of our file (lines 1 and 5 last 68 and 78 s).
	const std::string voice = std::string("nelfeplay\\voices\\tremain_0") + std::to_string(k) + ".wav";
	SfxID sfx = RetroStreamSfx(voice);
	if (sfx == SfxID::None) sfx = static_cast<SfxID>(static_cast<int>(SfxID::Tremain0) + k);
	InitQTextLine(_(TremainText[k]), sfx);
}

// Tremain comme Gillian (decision du user, 11/12) : ses sujets se montrent avant que le heros soit assez profond ; choisis
// trop tot, il dit une replique d'attente courte (texte de l'interface en fr, en, es ; voix NelfePlay a venir,
// nelfeplay\voices\tremain_attente_<etage>.wav) SANS marquer sa replique comme dite : le sujet reste a prendre.
constexpr int LazarusDepth = 9;    // les cavernes
constexpr int FleshdoomDepth = 11; // plus bas dans les cavernes

void TremainWait(int depth)
{
	const std::string key = depth >= FleshdoomDepth ? "tremain_wait_11" : "tremain_wait_caves";
	SfxID sfx = RetroStreamSfx("nelfeplay\\voices\\tremain_attente_" + std::to_string(depth) + ".wav");
	RetroCoreLogInfo("Village: tremain waits, depth " + std::to_string(Tremain.depth) + " below " + std::to_string(depth) + (sfx == SfxID::None ? " (no voice)." : "."));
	InitQTextLine(RetroHavenUiText(key), sfx);
}
std::string LastLine; // never the same line twice in a row

// A pick of the haven, never from the game's random numbers (the game stays the same on every borne).
uint32_t LocalPick(uint32_t count)
{
	static uint32_t state = static_cast<uint32_t>(RealUnixMs()) | 1U;
	state ^= state << 13;
	state ^= state >> 17;
	state ^= state << 5;
	return count == 0 ? 0 : state % count;
}

template <typename T, typename Text>
size_t PickOther(const std::vector<T> &items, Text text)
{
	if (items.size() <= 1) return 0;
	size_t k = LocalPick(static_cast<uint32_t>(items.size()));
	if (LastLine == text(items[k])) k = (k + 1 + LocalPick(static_cast<uint32_t>(items.size() - 1))) % items.size();
	return k;
}

// Day light of the town from the hour of Paris, 0 (night, the native town) to
// 64 (day): night until 06:00, dawn until 07:30, day until 18:30, dusk until 20:00.
int DayLevel(int s)
{
	constexpr int DawnFrom = 6 * 3600, DawnTo = 7 * 3600 + 1800, DuskFrom = 18 * 3600 + 1800, DuskTo = 20 * 3600;
	auto ramp = [](int x, int a, int b) {
		const int t = (x - a) * 64 / (b - a);
		return t * t * (3 * 64 - 2 * t) / (64 * 64); // smoothstep on 0..64
	};
	if (s < DawnFrom || s >= DuskTo) return 0;
	if (s < DawnTo) return ramp(s, DawnFrom, DawnTo);
	if (s < DuskFrom) return 64;
	return 64 - ramp(s, DuskFrom, DuskTo);
}

SDL_Color DayColor(const SDL_Color &c, int level)
{
	// Brighter and warmer by day (the night is the town as Diablo draws it).
	auto mix = [level](int v, int day) { return static_cast<Uint8>(v + (VilleJourSoftTop(day) - v) * level / 64); };
	SDL_Color out = c;
	// Full sunny day (user, 09/12): about two and a half times the light of the night, a little warmer.
	out.r = mix(c.r, c.r * 240 / 100 + 20);
	out.g = mix(c.g, c.g * 225 / 100 + 14);
	out.b = mix(c.b, c.b * 180 / 100 + 6);
	return out;
}

void LayDayLight(int level, bool show)
{
	V.dayLevel = level;
	// Only the colours of the town tiles (1-127): the panel and the interface
	// (128-255) keep theirs.
	for (int i = 1; i < 128; ++i) orig_palette[i] = DayColor(V.townNight[i], level);
	// The people of the town (128-255) are drawn through a translation toward
	// their colour in the sun (retro_ville_jour.cpp: hue first, no yellow patches).
	VilleJourPeopleTrn(V.townNight, orig_palette, level, V.dayTrn);
	VilleJourMonsterTrn(V.townNight, level, V.dayMonsterTrn);
	// The half transparency (text boxes) on the palette as lit now.
	VilleJourBlendTable(V.townNight, orig_palette);
	if (!show) return;
	ApplyGamma(logical_palette, orig_palette, 256);
	system_palette = logical_palette;
	palette_update();
}

village::GameTime GameNow()
{
	return village::GameTimeAt(VillageUnixMs(), V.data.anchorS, V.data.scale);
}

int SecondsOfDayNow()
{
	return GameNow().secondsOfDay;
}

} // namespace

bool VillageActive() { return V.ok; }

std::string VillageGameDay()
{
	if (!V.ok) return {};
	return GameNow().day;
}

// Events of the village (lot L5): the game clock as game ms since 1970 (UTC ms x scale), -1 without the village.
int64_t VillageGameMs()
{
	if (!V.ok) return -1;
	const int scale = std::max(1, V.data.scale);
	if (scale > 1) return VillageUnixMs() * scale;
	const int64_t unixMs = VillageUnixMs();
	const village::Clock clock = village::ParisClock(unixMs / 1000);
	return clock.days * 86400000LL + clock.secondsOfDay * 1000LL + ((unixMs % 1000) + 1000) % 1000;
}

int VillageClockScale()
{
	return V.ok ? std::max(1, V.data.scale) : 1;
}

void VillageTownLoaded()
{
	if (!RetroHavenActive()) return;
	VillageUpdate("town");
	RetroCoreLogInfo("Village: town set before its first frame.");
}

int VillageHourLevel()
{
	if (!V.read) Read();
	if (!V.ok) return 64;
	return DayLevel(SecondsOfDayNow());
}

int VillageDayLevel()
{
	if (!V.ok || !V.townNightRead || leveltype != DTYPE_TOWN || setlevel) return 0;
	return V.dayLevel;
}

const uint8_t *VillageDayTrn()
{
	if (!V.ok || !V.townNightRead || V.dayLevel <= 0 || leveltype != DTYPE_TOWN || setlevel) return nullptr;
	return V.dayTrn.data();
}

const uint8_t *VillageDayMonsterTrn()
{
	return VillageDayTrn() != nullptr ? V.dayMonsterTrn.data() : nullptr;
}

const uint8_t *VillageDayTrnOver(const uint8_t *own)
{
	const uint8_t *day = VillageDayMonsterTrn();
	if (day == nullptr || own == nullptr) return day != nullptr ? day : own;
	static std::array<uint8_t, 256> both;
	for (int i = 0; i < 256; ++i) both[i] = day[own[i]];
	return both.data();
}

void VillageTownPalette()
{
	if (!RetroHavenActive() || HeadlessMode) return;
	if (!V.read) Read();
	if (!V.ok) return;
	V.townNight = orig_palette;
	V.townNightRead = true;
	// The light of a window (11/12, user on the 1249 package: the pools were more orange and saturated than the yellow of
	// the painted windows; then the master on the 1249c bench: with only the window colours as candidates, the dark grass
	// of the night kept its own colour and most pools vanished). k steps blend each colour of the town tiles towards the
	// hue of the painted windows, brighter on a bright ground (alpha 0.30, 0.55, 0.78 towards 110, 78, 40: on the night
	// grass 24, 33, 33 the three steps give 47, 49, 33 then 99, 66, 24 then 120, 66, 41; lab dessin_v2.py chaudes),
	// then the nearest colour of the town palette, the hot oranges 21, 33, 53 and the pinks 15, 29, 47 left out (too
	// saturated). A colour of another palette keeps itself.
	static constexpr float Alpha[4] = { 0.0f, 0.30f, 0.55f, 0.78f };
	static constexpr uint8_t TooHot[] = { 15, 21, 29, 33, 47, 53 };
	for (int k = 0; k < 4; k++)
		for (int i = 0; i < 256; i++) V.warm[k][i] = static_cast<uint8_t>(i);
	const SDL_Color &probe = V.townNight[24];
	const bool townPalette = probe.r > probe.g && probe.g > probe.b;
	for (int k = 1; k <= 3 && townPalette; k++) {
		for (int i = 1; i < 128; i++) {
			const SDL_Color &c = V.townNight[i];
			const float lum = (3.0f * c.r + 4.0f * c.g + c.b) / 8.0f;
			const float gain = 0.6f + 1.4f * lum / 64.0f;
			const float tr = c.r * (1 - Alpha[k]) + 110.0f * gain * Alpha[k];
			const float tg = c.g * (1 - Alpha[k]) + 78.0f * gain * Alpha[k];
			const float tb = c.b * (1 - Alpha[k]) + 40.0f * gain * Alpha[k];
			float best = 1e30f;
			for (int j = 1; j < 128; j++) {
				if (std::find(std::begin(TooHot), std::end(TooHot), j) != std::end(TooHot)) continue;
				const SDL_Color &d = V.townNight[j];
				const float e = 3.0f * (d.r - tr) * (d.r - tr) + 4.0f * (d.g - tg) * (d.g - tg) + 3.0f * (d.b - tb) * (d.b - tb);
				if (e < best) {
					best = e;
					V.warm[k][i] = static_cast<uint8_t>(j);
				}
			}
		}
	}
	LayDayLight(DayLevel(SecondsOfDayNow()), false);
	RetroCoreLogInfo("Village: town light " + std::to_string(V.dayLevel) + "/64.");
}

namespace {

// The light of the windows of the town (v2, 11/12, user on the 1249 package, captures 186 to 191: the pools were
// detached from the walls, flat ovals, more orange than the windows, as strong under a door as under a big window).
// Each lit window throws a trapezoid of light on the ground, from the VISIBLE foot of its wall (the strip of grass at
// the foot of a house belongs to the house's tiles, drawn with it: the pools started a tile too far) straight out
// along the normal of the wall, widening, fading with the distance, in three dithered steps (Bayer 4 x 4 fixed to the
// world), as wide as the opening at the wall; a door with a lit transom gives a short faint glow, a dormer a faint one.
// No light on a solid tile out of the wall's own foot, nor behind one (line of sight from the foot of the window, tile
// by tile): never on the other side of a wall, never through a barrel. Places (lab temp\interieurs\fix_1249\labo:
// pieds.py, table_v2.py, the visible feet measured on the town render): floor coordinates, the centre of the tile X,Y
// at (X, Y); face of the wall: normal +X (false) or +Y (true), the wall at that coordinate (c), the visible foot (pied,
// < 0: inside the solid edge tile), the opening centred on lat along the wall, half width hw.
enum class Kind : uint8_t { Window, Upper, Door, Gable };
struct WindowLight {
	bool faceY;
	float c, foot, lat, hw;
	Kind kind;
	int16_t pixels; // lit pixels of the painted window (its size)
	bool alwaysLit; // lit by day as well (the night only dims it)
};
constexpr WindowLight WindowLights[] = {
		{ true, 52.5f, -0.40f, 27.647f, 0.406f, Kind::Window, 159, false }, // window 27,52
		{ false, 30.5f, -0.55f, 50.153f, 0.156f, Kind::Door, 52, false }, // window 30,50
		{ true, 68.5f, -0.70f, 39.581f, 0.391f, Kind::Gable, 59, false }, // window 38,65
		{ false, 42.5f, -0.20f, 65.816f, 0.438f, Kind::Door, 312, false }, // window 42,65
		{ true, 46.5f, -0.70f, 47.581f, 0.391f, Kind::Gable, 70, false }, // window 46,43
		{ true, 64.5f, -0.85f, 51.275f, 0.391f, Kind::Upper, 139, false }, // window 47,59
		{ true, 46.5f, -0.70f, 51.581f, 0.391f, Kind::Gable, 72, false }, // window 50,43
		{ true, 64.5f, -0.80f, 50.122f, 0.438f, Kind::Upper, 70, false }, // window 50,64
		{ true, 80.5f, -0.30f, 52.231f, 0.453f, Kind::Window, 301, false }, // window 52,80
		{ false, 54.5f, -0.30f, 78.638f, 0.359f, Kind::Window, 106, false }, // window 53,78
		{ false, 54.5f, -0.20f, 43.816f, 0.438f, Kind::Door, 306, false }, // window 54,43
		{ false, 54.5f, -0.35f, 76.072f, 0.469f, Kind::Window, 454, false }, // window 54,75
		{ false, 56.5f, -0.70f, 58.691f, 0.438f, Kind::Window, 248, false }, // window 56,58
		{ false, 56.5f, -0.70f, 58.769f, 0.359f, Kind::Upper, 348, false }, // window 56,59
		{ false, 56.5f, -0.70f, 59.878f, 0.406f, Kind::Window, 257, false }, // window 56,60
		{ true, 82.5f, -0.70f, 69.581f, 0.391f, Kind::Gable, 92, false }, // window 69,82
		{ true, 72.5f, -0.20f, 71.941f, 0.312f, Kind::Window, 155, false }, // window 71,72
		{ false, 72.5f, -0.20f, 79.816f, 0.438f, Kind::Door, 310, false }, // window 72,79
		{ false, 74.5f, -0.55f, 68.153f, 0.156f, Kind::Door, 40, false }, // window 74,68
		{ false, 71.5f, -0.45f, 58.644f, 0.359f, Kind::Window, 155, true }, // window 70,57
};
constexpr int WindowLightCount = static_cast<int>(sizeof(WindowLights) / sizeof(WindowLights[0]));
static_assert(WindowLightCount <= 32, "a bit per window in GlowState::footOf");

struct LightShape {
	float depth, peak, spread; // reach from the foot (tiles), steps at the foot, widening (tiles per tile)
};

LightShape ShapeOf(const WindowLight &w)
{
	switch (w.kind) {
	// (11/12, 1249c) stronger than the first v2 (the pools hardly showed through the dither at 23:00): a window gives a
	// full step pool at its foot; a door gives a short glow sized by its lit pixels (a small fanlight: faint, an open
	// lit door: a short pool).
	case Kind::Upper: return { 2.6f, 2.8f, 0.55f };
	case Kind::Door: {
		const float d = std::clamp((w.pixels - 40) / 270.0f, 0.0f, 1.0f);
		return { 0.9f + 0.8f * d, 1.6f + 1.4f * d, 0.35f };
	}
	case Kind::Gable: return { 2.0f, 2.2f, 0.55f };
	case Kind::Window: break;
	}
	const float s = std::clamp((w.pixels - 60) / 240.0f, 0.0f, 1.0f);
	return { 2.6f * (0.8f + 0.2f * s), 3.4f * (0.8f + 0.2f * s), 0.5f };
}

struct GlowState {
	bool built = false;
	// Tiles lit by each window (free and in sight of its foot), and the solid tiles of its foot (drawn with the house).
	std::vector<std::vector<uint16_t>> seen;
	std::array<uint32_t, MAXDUNX * MAXDUNY> footOf {}; // bit n: the strip of grass of window n is drawn by this tile
	// The pass of the frame: where the floor was, the strength, the snapshot of a foot tile before its cell.
	int strength = 0;
	Displacement worldToScreen {};
	std::vector<uint8_t> before;
	Rectangle beforeRect {};
};
GlowState Glow;

bool Solid(int x, int y)
{
	return x < 0 || y < 0 || x >= MAXDUNX || y >= MAXDUNY || TileHasAny(dPiece[x][y], TileProperties::Solid);
}

uint16_t TileKey(int x, int y) { return static_cast<uint16_t>(x * MAXDUNY + y); }

void BuildGlow()
{
	Glow.built = true;
	Glow.seen.assign(WindowLightCount, {});
	Glow.footOf.fill(0);
	for (int n = 0; n < WindowLightCount; n++) {
		const WindowLight &w = WindowLights[n];
		const LightShape shape = ShapeOf(w);
		const int edge = static_cast<int>(std::floor(w.c - 0.5f + 0.5f)); // the solid row (or column) of the wall's foot
		const float reach = w.foot + shape.depth;
		const float side = w.hw + shape.spread * shape.depth + 0.6f;
		for (int l = static_cast<int>(std::floor(w.lat - side)); l <= static_cast<int>(std::ceil(w.lat + side)); l++) {
			const int fx = w.faceY ? l : edge, fy = w.faceY ? edge : l;
			if (fx >= 0 && fy >= 0 && fx < MAXDUNX && fy < MAXDUNY && Solid(fx, fy)) Glow.footOf[fx * MAXDUNY + fy] |= 1u << n;
			for (int d = 1; d <= static_cast<int>(std::ceil(reach)) + 1; d++) {
				const int tx = w.faceY ? l : edge + d, ty = w.faceY ? edge + d : l;
				if (Solid(tx, ty)) continue;
				// Line of sight from the foot of the window (just out of the wall) to the centre of the tile.
				const float sx = w.faceY ? w.lat : w.c + 0.05f, sy = w.faceY ? w.c + 0.05f : w.lat;
				bool open = true;
				for (int i = 1; i < 8 && open; i++) {
					const float u = i / 8.0f;
					const int qx = static_cast<int>(std::floor(sx + (tx - sx) * u + 0.5f));
					const int qy = static_cast<int>(std::floor(sy + (ty - sy) * u + 0.5f));
					if (qx == tx && qy == ty) continue;
					const bool behindWall = w.faceY ? qy <= w.c : qx <= w.c;
					if (!behindWall && Solid(qx, qy)) open = false;
				}
				if (open) Glow.seen[n].push_back(TileKey(tx, ty));
			}
		}
	}
}

// Steps of light of one window at this point of the world (pixel centre): floor = a pixel of the floor pass (a tile
// in sight of the window, out of the wall), else a pixel of the foot strip of its house (drawn with the house).
float LightOf(int n, float wx, float wy, bool floor)
{
	const WindowLight &w = WindowLights[n];
	const float fx = (wx - 32.0f) / 64.0f + (wy - 16.0f) / 32.0f;
	const float fy = (wy - 16.0f) / 32.0f - (wx - 32.0f) / 64.0f;
	const float d = (w.faceY ? fy : fx) - w.c;
	const float r = d - w.foot;
	if (r < 0) return 0;
	const LightShape shape = ShapeOf(w);
	if (r >= shape.depth) return 0;
	const float across = std::abs((w.faceY ? fx : fy) - w.lat);
	const float side = std::clamp((w.hw + shape.spread * r + 0.05f - across) / (0.15f + 0.35f * r), 0.0f, 1.0f);
	if (side <= 0) return 0;
	if (floor) {
		if (d < 0) return 0;
		const int tx = static_cast<int>(std::floor(fx + 0.5f)), ty = static_cast<int>(std::floor(fy + 0.5f));
		const std::vector<uint16_t> &seen = Glow.seen[n];
		if (std::find(seen.begin(), seen.end(), TileKey(tx, ty)) == seen.end()) return 0;
	}
	return shape.peak * std::pow(1.0f - r / shape.depth, 1.6f) * side;
}

// Strength of a window now (0 to 64): the windows the day tiles put out fade with their dither (VilleJourWindowsLit),
// the one lit by day (Griswold's house by the forge) and the native town (no day tiles) follow the night (10/12).
int StrengthOf(int n)
{
	const int night = 64 - std::clamp(V.dayLevel, 0, 64);
	const int windowsLit = VilleJourWindowsLit(V.dayLevel);
	return WindowLights[n].alwaysLit || windowsLit < 0 ? night : windowsLit;
}

constexpr uint8_t GlowBayer[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };

// Sum of the lights (steps) -> 0 to 3 warm steps, dithered by a Bayer 4 x 4 fixed to the world (no crawl when the view
// scrolls).
void LightPixel(uint8_t *p, float steps, int wx, int wy)
{
	if (*p >= 128 || steps <= 0) return;
	const int step = std::min(3, static_cast<int>(steps * 16.0f + GlowBayer[wy & 3][wx & 3]) / 16);
	if (step > 0) *p = V.warm[step][*p];
}

bool GlowActive()
{
	return V.ok && leveltype == DTYPE_TOWN && !setlevel && V.townNightRead && Glow.strength > 0;
}

} // namespace

void VillageDrawTownGlow(const Surface &out, Point firstTile, Point firstTarget)
{
	Glow.strength = 0;
	if (!V.ok || leveltype != DTYPE_TOWN || setlevel || !V.townNightRead) return;
	if (!Glow.built) BuildGlow();
	// World (centre of the floor of the tile X,Y at ((X - Y) * 32 + 32, (X + Y) * 16 + 16)) to the screen.
	Glow.worldToScreen = Displacement { firstTarget.x - (firstTile.x - firstTile.y) * 32, firstTarget.y - (firstTile.x + firstTile.y) * 16 - 32 };
	std::array<int, WindowLightCount> strength {};
	std::array<Rectangle, WindowLightCount> box {};
	for (int n = 0; n < WindowLightCount; n++) {
		strength[n] = StrengthOf(n);
		Glow.strength = std::max(Glow.strength, strength[n]);
		if (strength[n] <= 0) continue;
		const WindowLight &w = WindowLights[n];
		const LightShape shape = ShapeOf(w);
		// Box of the trapezoid on the screen.
		float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f;
		for (const float r : { 0.0f, shape.depth }) {
			for (const float s : { -1.0f, 1.0f }) {
				const float l = w.lat + s * (w.hw + shape.spread * r + 0.5f);
				const float d = w.c + w.foot + r;
				const float fx = w.faceY ? l : d, fy = w.faceY ? d : l;
				const float x = (fx - fy) * 32 + 32, y = (fx + fy) * 16 + 16;
				minX = std::min(minX, x), maxX = std::max(maxX, x), minY = std::min(minY, y), maxY = std::max(maxY, y);
			}
		}
		const int x0 = std::max(0, static_cast<int>(minX) - 2 + Glow.worldToScreen.deltaX);
		const int x1 = std::min(out.w(), static_cast<int>(maxX) + 3 + Glow.worldToScreen.deltaX);
		const int y0 = std::max(0, static_cast<int>(minY) - 2 + Glow.worldToScreen.deltaY);
		const int y1 = std::min(out.h(), static_cast<int>(maxY) + 3 + Glow.worldToScreen.deltaY);
		if (x0 < x1 && y0 < y1) box[n] = Rectangle { { x0, y0 }, Size { x1 - x0, y1 - y0 } };
	}
	if (Glow.strength <= 0) return;
	// The floor of the free tiles. A pixel in two boxes is lit once (by the first box that holds it), with the light of
	// every window that reaches it: overlapping pools add up, never a warm step laid on a warm step.
	for (int n = 0; n < WindowLightCount; n++) {
		if (box[n].size.width <= 0) continue;
		for (int y = box[n].position.y; y < box[n].position.y + box[n].size.height; y++) {
			for (int x = box[n].position.x; x < box[n].position.x + box[n].size.width; x++) {
				bool done = false;
				for (int m = 0; m < n && !done; m++) done = box[m].size.width > 0 && box[m].contains(Point { x, y });
				if (done) continue;
				const int wx = x - Glow.worldToScreen.deltaX, wy = y - Glow.worldToScreen.deltaY;
				float steps = 0;
				for (int m = n; m < WindowLightCount; m++) {
					if (box[m].size.width <= 0 || !box[m].contains(Point { x, y })) continue;
					steps += LightOf(m, wx + 0.5f, wy + 0.5f, true) * strength[m] / 64.0f;
				}
				LightPixel(out.at(x, y), steps, wx, wy);
			}
		}
	}
}

void VillageTownGlowBeforeCell(const Surface &out, Point tile, Point target)
{
	Glow.beforeRect = {};
	if (!GlowActive() || tile.x < 0 || tile.y < 0 || tile.x >= MAXDUNX || tile.y >= MAXDUNY) return;
	if (Glow.footOf[tile.x * MAXDUNY + tile.y] == 0) return;
	// The foot strip of a house: the cell draws it; what it draws there (and only that) gets the light afterwards.
	const int x0 = std::max(0, target.x), x1 = std::min(out.w(), target.x + 64);
	const int y0 = std::max(0, target.y - 48), y1 = std::min(out.h(), target.y + 2);
	if (x0 >= x1 || y0 >= y1) return;
	Glow.beforeRect = Rectangle { { x0, y0 }, Size { x1 - x0, y1 - y0 } };
	Glow.before.resize(static_cast<size_t>((x1 - x0) * (y1 - y0)));
	for (int y = y0; y < y1; y++) std::memcpy(&Glow.before[static_cast<size_t>((y - y0) * (x1 - x0))], out.at(x0, y), static_cast<size_t>(x1 - x0));
}

void VillageTownGlowAfterCell(const Surface &out, Point tile)
{
	const Rectangle rect = Glow.beforeRect;
	if (rect.size.width <= 0 || !GlowActive()) return;
	Glow.beforeRect = {};
	const uint32_t feet = Glow.footOf[tile.x * MAXDUNY + tile.y];
	for (int y = rect.position.y; y < rect.position.y + rect.size.height; y++) {
		const uint8_t *was = &Glow.before[static_cast<size_t>((y - rect.position.y) * rect.size.width)];
		for (int x = rect.position.x; x < rect.position.x + rect.size.width; x++) {
			uint8_t *p = out.at(x, y);
			if (*p == was[x - rect.position.x]) continue; // not drawn by this cell (or the same colour: nothing to do)
			const int wx = x - Glow.worldToScreen.deltaX, wy = y - Glow.worldToScreen.deltaY;
			float steps = 0;
			for (int n = 0; n < WindowLightCount; n++)
				if ((feet & (1u << n)) != 0) steps += LightOf(n, wx + 0.5f, wy + 0.5f, false) * StrengthOf(n) / 64.0f;
			LightPixel(p, steps, wx, wy);
		}
	}
}

void VillageUpdate(const char *place)
{
	if (!V.read) Read();
	if (!V.ok) return;
	const village::GameTime clock = GameNow();
	if (clock.day != V.date) Rebuild(clock.day);
	static std::string lastPlace;
	if (lastPlace != place) {
		lastPlace = place;
		Tremain.saidThisVisit.clear();
	}
	const int64_t now = clock.msSinceAnchor;
	// Half a step at most per frame: a slow frame never moves anyone two tiles (it lags, then catches up at its stops).
	const int64_t dt = V.last >= 0 && now >= V.last ? std::min<int64_t>(now - V.last, std::max(50, V.data.walkMs / 2)) : 0;
	V.last = now;
	const bool inTown = std::strcmp(place, "town") == 0;
	const bool menu = stextflag != TalkID::None || qtextflag || SDL_GetTicks() < V.talkUntil;
	if (!menu) V.talkingId.clear();
	// A store or a quest text opened in the town: the nearest townsperson talks.
	if (menu && V.talkingId.empty() && inTown && MyPlayer != nullptr) {
		int best = 3;
		for (Live &live : V.live) {
			if (live.pose.place != "town") continue;
			const int distance = TileDistance(MyPlayer->position.tile, P(live.pose.tile));
			if (distance < best) {
				best = distance;
				V.talkingId = live.actor->id;
			}
		}
	}
	UpdateSwaps(clock.secondsOfDay, place, inTown);
	// The light of the town follows the hour (a step of 1/64 at most every frame).
	if (inTown && V.townNightRead && !HeadlessMode) {
		const int level = DayLevel(clock.secondsOfDay);
		if (level != V.dayLevel) LayDayLight(level, true);
	}
	// Computed with the townspeople blocking (the flag off), then the hero may step through them.
	V.heroBoxed = false;
	V.heroBoxed = HeroBoxedIn(place);
	for (Live &live : V.live) {
		live.towner = inTown ? TownerOf(live.actor->id) : -1;
		live.talking = !V.talkingId.empty() && V.talkingId == live.actor->id;
		const bool attends = !V.attendId.empty() && V.attendId == live.actor->id && static_cast<int32_t>(V.attendUntil - SDL_GetTicks()) > 0;
		if (attends) live.talking = true; // it stops at the end of its step, like for a talk
		Advance(live, now, dt, place);
		if (attends && !live.pose.walking && live.pose.place == place)
			live.pose.dir = village::DirectionOf(V.attendTile.x - live.pose.tile.x, V.attendTile.y - live.pose.tile.y);
		if (live.talking && MyPlayer != nullptr) live.faceHero = village::DirectionOf(MyPlayer->position.tile.x - live.pose.tile.x, MyPlayer->position.tile.y - live.pose.tile.y);
		if (live.pose.place == place && !live.spritesTried) LoadSprites(live);
		if (inTown) SyncTowner(live);
	}
}

bool VillageTownerSprite(int towner, ClxSprite &sprite, Displacement &offset)
{
	if (!V.ok) return false;
	for (const Live &live : V.live) {
		if (live.towner != towner || live.pose.place != "town") continue;
		const std::optional<ClxSprite> chosen = PoseSprite(live, true);
		if (!chosen) return false;
		sprite = *chosen;
		offset = Displacement { -CalculateWidth2(96), 0 } + Slide(live.pose);
		return true;
	}
	return false;
}

void VillageDrawInterior(const Surface &out, const char *place, Point tile, Point target)
{
	if (!V.ok) return;
	for (const Live &live : V.live) {
		if (live.pose.place != place || P(live.pose.tile) != tile) continue;
		const std::optional<ClxSprite> sprite = PoseSprite(live, false);
		if (!sprite) continue;
		// Hauteur d'une animation sociale (Gillian qui danse sur la table : +25 px, livraison du 11/12).
		const Point at = target + Displacement { -CalculateWidth2(96), -RetroAnimSocialeHauteurHabitant(live.actor->id) } + Slide(live.pose) + DataOffset(live);
		{
			const Point head = at + Displacement { sprite->width() / 2, -sprite->height() };
			auto it = std::find_if(V.drawnHeads.begin(), V.drawnHeads.end(), [&](const VillageState::Head &h) { return h.id == live.actor->id; });
			if (it == V.drawnHeads.end()) V.drawnHeads.push_back({ live.actor->id, head, SDL_GetTicks() });
			else *it = { live.actor->id, head, SDL_GetTicks() };
		}
		if (V.hoverId == live.actor->id) ClxDrawOutlineSkipColorZero(out, RetroHavenUiOutline(live.actor->id, 166), at, *sprite);
		if (live.hasTrn) {
			// Its colours, then the light of the room (like a unique monster).
			std::array<uint8_t, 256> lit;
			for (int i = 0; i < 256; ++i) lit[i] = LightTables[LightTableIndex][live.trn[i]];
			ClxDrawTRN(out, at, *sprite, lit.data());
		} else {
			ClxDrawLight(out, at, *sprite);
		}
	}
	for (const SwapLive &s : V.swaps) {
		if (s.shown < 0 || !s.idle) continue;
		const village::SwapSpot &spot = s.swap->spots[s.shown];
		if (spot.place != place || P(spot.tile) != tile) continue;
		const ClxSpriteList list = *s.idle;
		const uint32_t count = std::max<uint32_t>(1, list.numSprites());
		const uint32_t step = (SDL_GetTicks() / 150U) % (2 * count);
		const ClxSprite sprite = list[step < count ? step : 2 * count - 1 - step];
		const Point at = target + Displacement { -CalculateWidth2(96), 0 };
		if (V.hoverId == s.swap->id) ClxDrawOutlineSkipColorZero(out, RetroHavenUiOutline(s.swap->id, 166), at, sprite);
		ClxDrawLight(out, at, sprite);
	}
}

std::vector<VillageFolk> VillageFolkIn(const char *place)
{
	std::vector<VillageFolk> out;
	if (!V.ok) return out;
	for (const Live &live : V.live)
		if (live.pose.place == place) out.push_back({ live.actor->id, P(live.pose.tile) });
	for (const SwapLive &s : V.swaps)
		if (s.shown >= 0 && s.swap->spots[s.shown].place == place) out.push_back({ s.swap->id, P(s.swap->spots[s.shown].tile) });
	return out;
}

void VillageSetHover(const std::string &id)
{
	V.hoverId = id;
}

const char *VillageFolkName(const std::string &id)
{
	// The names of the game (towners.cpp), and ours in the same manner.
	if (id == "gillian") return N_("Gillian the Barmaid");
	if (id == "ogden") return N_("Ogden the Tavern owner");
	if (id == "griswold") return N_("Griswold the Blacksmith");
	if (id == "pepin") return N_("Pepin the Healer");
	if (id == "farnham") return N_("Farnham the Drunk");
	if (id == "cain") return N_("Cain the Elder");
	if (id == "wirt") return N_("Wirt the Peg-legged boy");
	if (id == "adria") return N_("Adria the Witch");
	if (const Folk *folk = FindFolk(id)) return folk->title;
	return nullptr;
}

bool VillageHeroBoxed() { return V.ok && V.heroBoxed; }

bool VillageBlocksHero(const char *place, Point tile)
{
	if (!V.ok || V.heroBoxed) return false;
	for (const Live &live : V.live)
		if (!live.waitsHero && live.pose.place == place && (P(live.pose.tile) == tile || (live.pose.walking && P(live.pose.from) == tile))) return true;
	for (const SwapLive &s : V.swaps)
		if (s.shown >= 0 && s.swap->spots[s.shown].place == place && P(s.swap->spots[s.shown].tile) == tile) return true;
	return false;
}

bool VillageOccupies(const char *place, Point tile)
{
	if (!V.ok) return false;
	for (const Live &live : V.live)
		if (live.pose.place == place && (P(live.pose.tile) == tile || (live.pose.walking && P(live.pose.from) == tile))) return true;
	for (const SwapLive &s : V.swaps)
		if (s.shown >= 0 && s.swap->spots[s.shown].place == place && P(s.swap->spots[s.shown].tile) == tile) return true;
	return false;
}

bool VillageCanTalk(Point hero, Point folk)
{
	const int dx = folk.x - hero.x, dy = folk.y - hero.y;
	if (std::max(std::abs(dx), std::abs(dy)) <= 1) return true;
	if ((std::abs(dx) == 2 && dy == 0) || (dx == 0 && std::abs(dy) == 2)) {
		const Point counter = hero + Displacement { dx / 2, dy / 2 };
		return IsTileSolid(counter) || !IsTileWalkable(counter);
	}
	return false;
}

bool VillageNativeTalk(const std::string &id, Point tile)
{
	_talker_id type;
	if (id == "gillian") type = TOWN_BMAID;
	else if (id == "ogden") type = TOWN_TAVERN;
	else if (id == "griswold") type = TOWN_SMITH;
	else if (id == "pepin") type = TOWN_HEALER;
	else if (id == "farnham") type = TOWN_DRUNK;
	else if (id == "cain") type = TOWN_STORY;
	else if (id == "wirt") type = TOWN_PEGBOY;
	else if (id == "adria") type = TOWN_WITCH;
	else return false;
	Towner *towner = GetTowner(type);
	if (towner == nullptr || towner->talk == nullptr || MyPlayer == nullptr) return false;
	const Point home = towner->position;
	towner->position = tile;
	towner->talk(*MyPlayer, *towner);
	towner->position = home;
	return true;
}

bool VillageTalkInInterior(const char *place, Point hero)
{
	if (!V.ok) return false;
	constexpr int range = 2;
	// The nearest in tiles, then in straight line (behind a counter, two people
	// two tiles away: the one in front of the hero).
	auto weight = [&hero](Point p) { return TileDistance(hero, p) * 1000 + (p.x - hero.x) * (p.x - hero.x) + (p.y - hero.y) * (p.y - hero.y); };
	Live *nearest = nullptr;
	int best = (range + 1) * 1000;
	for (Live &live : V.live) {
		if (live.pose.place != place || !VillageCanTalk(hero, P(live.pose.tile))) continue;
		const int distance = weight(P(live.pose.tile));
		if (distance < best) {
			best = distance;
			nearest = &live;
		}
	}
	const SwapLive *nearSwap = nullptr;
	for (const SwapLive &s : V.swaps) {
		if (s.shown < 0 || s.swap->spots[s.shown].place != place || !VillageCanTalk(hero, P(s.swap->spots[s.shown].tile))) continue;
		const int distance = weight(P(s.swap->spots[s.shown].tile));
		if (distance < best) {
			best = distance;
			nearSwap = &s;
			nearest = nullptr;
		}
	}
	if (nearSwap != nullptr) return VillageTalkTo(place, nearSwap->swap->id, hero);
	if (nearest == nullptr) return false;
	return VillageTalkTo(place, nearest->actor->id, hero);
}

bool VillageTalkTo(const char *place, const std::string &id, Point hero)
{
	if (!V.ok || MyPlayer == nullptr) return false;
	for (const SwapLive &s : V.swaps) {
		if (s.swap->id != id || s.shown < 0 || s.swap->spots[s.shown].place != place) continue;
		MyPlayer->_pdir = GetDirection(hero, P(s.swap->spots[s.shown].tile));
		V.talkingId = id;
		// The way of the town (TalkToTowner -> talk()), quests included (user, 09/12).
		if (VillageNativeTalk(id, P(s.swap->spots[s.shown].tile))) return true;
		const TalkID talk = TalkOf(s.swap->talk);
		if (talk != TalkID::None) StartStore(talk);
		return true;
	}
	for (const Live &live : V.live) {
		if (live.actor->id != id || live.pose.place != place) continue;
		MyPlayer->_pdir = GetDirection(hero, P(live.pose.tile));
		V.talkingId = id;
		if (VillageNativeTalk(id, P(live.pose.tile))) return true;
		if (live.talk != TalkID::None) StartStore(live.talk);
		else RetroFolkOpen(id);
		return true;
	}
	return false;
}

void VillageAttend(const std::string &id, Point tile, uint32_t ms)
{
	if (ms == 0) {
		if (V.attendId == id) V.attendId.clear();
		return;
	}
	V.attendId = id;
	V.attendTile = tile;
	V.attendUntil = SDL_GetTicks() + ms;
}

bool VillageDrawnAt(const std::string &id, Point &head)
{
	for (const VillageState::Head &h : V.drawnHeads)
		if (h.id == id && SDL_GetTicks() - h.when <= 250) {
			head = h.at;
			return true;
		}
	return false;
}

bool VillageOwnerAtDoor(const char *interior, Point door)
{
	const char *owner = nullptr;
	_talker_id native = NUM_TOWNER_TYPES;
	if (std::strcmp(interior, "forge") == 0) owner = "griswold", native = TOWN_SMITH;
	else if (std::strcmp(interior, "healer") == 0) owner = "pepin", native = TOWN_HEALER;
	else if (std::strcmp(interior, "witch") == 0) owner = "adria", native = TOWN_WITCH;
	else if (std::strcmp(interior, "gillian") == 0) owner = "gillian", native = TOWN_BMAID;
	else return false;
	if (leveltype != DTYPE_TOWN || setlevel) return false;
	auto near = [&door](Point p) { return TileDistance(p, door) <= 2; };
	if (V.ok) {
		for (const Live &live : V.live)
			if (live.actor->id == owner) return live.pose.place == "town" && (near(P(live.pose.tile)) || (live.pose.walking && near(P(live.pose.from))));
		for (const SwapLive &s : V.swaps)
			if (s.swap->id == owner && s.shown >= 0) return s.swap->spots[s.shown].place == "town" && near(P(s.swap->spots[s.shown].tile));
	}
	// Not moved by the village: the native townsperson where the town put it.
	const Towner *towner = GetTowner(native);
	return towner != nullptr && towner->position != Point { 0, 0 } && near(towner->position);
}

bool RetroFolkKnown(const std::string &id)
{
	return FindFolk(id) != nullptr;
}

void RetroFolkOpen(const std::string &id)
{
	TalkingFolk = FindFolk(id);
	if (TalkingFolk == nullptr) return;
	RetroCoreLogInfo("Village: talk to " + id + ".");
	StartStore(TalkID::NelfeFolk);
}

std::string RetroFolkTitle()
{
	return TalkingFolk != nullptr ? std::string(_(TalkingFolk->title)) : std::string();
}

std::string RetroFolkName()
{
	return TalkingFolk != nullptr ? std::string(_(TalkingFolk->name)) : std::string();
}

std::vector<RetroFolkQuestLine> RetroFolkQuestLines()
{
	if (TalkingFolk == nullptr) return {};
	return RetroFolkQuestLinesOf(TalkingFolk->id);
}

std::vector<RetroFolkQuestLine> RetroFolkQuestLinesOf(const std::string &id)
{
	std::vector<RetroFolkQuestLine> lines;
	if (id != "tremain") {
		RetroQuetesAppendTopics(id, lines); // NelfePlay : quetes du havre (L1), tout habitant
		return lines;
	}
	ReadTremain();
	if (Tremain.dead) return lines;
	// Lazarus (lines 1, 2, then 4 and 3 once he is dead), shown from the start (11/12, like Gillian): to take until line
	// 1 is said, which needs the caves (TremainWait before); given, the topic stays in grey (10/12).
	{
		HavenQuestState state = HavenQuestState::Taken;
		if (!Tremain.Said(1)) state = HavenQuestState::ToTake;
		else if (Tremain.lightforgeGiven) state = HavenQuestState::Done;
		else if (Tremain.lazarusDead) state = HavenQuestState::ToReturn;
		lines.push_back({ std::string(_("Archbishop Lazarus")), 1, HavenQuestKind::Story, state, "tre02" });
	}
	// Fleshdoom (lines 5, 6, 7), once Lazarus was spoken of (11/12: no longer waiting for the depth, line 5 needs level
	// 11, TremainWait before); to return with Shadowfang, the old key or the blade dropped in the crypt and carried by
	// the hero (lot 10b, same test as line 7 in RetroFolkQuest).
	if (Tremain.Said(1)) {
		HavenQuestState state = HavenQuestState::Taken;
		if (!Tremain.Said(5)) state = HavenQuestState::ToTake;
		else if (Tremain.carriesShadowfang || RetroHavenCarriesShadowfang()) state = HavenQuestState::ToReturn;
		lines.push_back({ std::string(_("Fleshdoom")), 2, HavenQuestKind::Story, state, "tre03" });
	}
	RetroQuetesAppendTopics(id, lines); // NelfePlay : quetes du havre (L1), livraison a Tremain
	return lines;
}

void RetroFolkQuest(int action)
{
	if (action >= RetroQuetesActionBase) { // NelfePlay : quetes du havre (L1)
		if (TalkingFolk != nullptr) RetroQuetesTopicChosen(TalkingFolk->id, action);
		return;
	}
	ReadTremain();
	if (Tremain.dead) return;
	if (action == 1 && Tremain.lightforgeGiven) return; // a grey topic: nothing more to say
	if (action == 1) {
		if (!Tremain.Said(1) && Tremain.depth < LazarusDepth) TremainWait(LazarusDepth);
		else if (!Tremain.Said(1)) TremainSay(1);
		else if (!Tremain.lazarusDead) TremainSay(2);
		else if (!Tremain.Said(4) || Tremain.SaidThisVisit(4)) TremainSay(4); // 4 at the first visit, 3 at the next one
		else {
			TremainSay(3);
			if (!Tremain.lightforgeGiven) RetroMusiqueMoment(); // the end of Lazarus' story: the introduction, once
			Tremain.lightforgeGiven = true;
			EmitState("lightforge", "donnee"); // the mace itself: lot 10c
		}
	} else if (action == 2) {
		// Shadowfang on the hero (dropped by Fleshdoom in the crypt, lot 10b) or the old key; Fleshdoom slain in this
		// session (state.out.json) or before (player.ini).
		const bool carries = Tremain.carriesShadowfang || RetroHavenCarriesShadowfang();
		const bool slain = Tremain.fleshdoomDead || RetroHavenStateValue("fleshdoom") == "tue";
		if (!Tremain.Said(5) && Tremain.depth < FleshdoomDepth) TremainWait(FleshdoomDepth);
		else if (!Tremain.Said(5)) TremainSay(5);
		else if (carries) {
			TremainSay(7);
			if (!Tremain.dead) RetroMusiqueMoment(); // Tremain's death: the introduction (music of the places, 11/12)
			Tremain.dead = true;
			EmitState("tremain", "mort");
			RetroCoreLogInfo("Haven: shadowfang back to the hero (lot 10b)."); // not a key of the contract
		} else if (slain) TremainSay(6);
		else TremainSay(5);
	}
}

bool RetroFolkGone(const std::string &id)
{
	if (id != "tremain") return false;
	ReadTremain();
	return Tremain.dead;
}

void RetroFolkGossip()
{
	if (TalkingFolk == nullptr || TalkingFolk->lines.empty()) return;
	const FolkLine &line = TalkingFolk->lines[PickOther(TalkingFolk->lines, [](const FolkLine &l) { return std::string(l.text); })];
	LastLine = line.text;
	SfxID sfx = line.sfx;
	if (line.voice != nullptr) sfx = RetroStreamSfx(line.voice);
	RetroCoreLogInfo(std::string("Village: ") + TalkingFolk->id + " says \"" + line.text + "\"" + (sfx == SfxID::None ? " (no voice)." : "."));
	InitQTextLine(_(line.text), sfx);
}

_speech_id RetroNextGossip(_talker_id talker, _speech_id previous)
{
	// The gossip of each townsperson of the game: the same lists as towners.cpp.
	static const std::vector<_speech_id> Smith { TEXT_GRISWOLD2, TEXT_GRISWOLD3, TEXT_GRISWOLD4, TEXT_GRISWOLD5, TEXT_GRISWOLD6, TEXT_GRISWOLD7, TEXT_GRISWOLD8, TEXT_GRISWOLD9, TEXT_GRISWOLD10, TEXT_GRISWOLD12, TEXT_GRISWOLD13 };
	static const std::vector<_speech_id> Tavern { TEXT_OGDEN2, TEXT_OGDEN3, TEXT_OGDEN4, TEXT_OGDEN5, TEXT_OGDEN6, TEXT_OGDEN8, TEXT_OGDEN9, TEXT_OGDEN10 };
	static const std::vector<_speech_id> Witch { TEXT_ADRIA2, TEXT_ADRIA3, TEXT_ADRIA4, TEXT_ADRIA5, TEXT_ADRIA6, TEXT_ADRIA7, TEXT_ADRIA8, TEXT_ADRIA9, TEXT_ADRIA10, TEXT_ADRIA12, TEXT_ADRIA13 };
	static const std::vector<_speech_id> Barmaid { TEXT_GILLIAN2, TEXT_GILLIAN3, TEXT_GILLIAN4, TEXT_GILLIAN5, TEXT_GILLIAN6, TEXT_GILLIAN7, TEXT_GILLIAN9, TEXT_GILLIAN10 };
	static const std::vector<_speech_id> Boy { TEXT_WIRT2, TEXT_WIRT3, TEXT_WIRT4, TEXT_WIRT5, TEXT_WIRT6, TEXT_WIRT7, TEXT_WIRT8, TEXT_WIRT9, TEXT_WIRT11, TEXT_WIRT12 };
	static const std::vector<_speech_id> Healer { TEXT_PEPIN2, TEXT_PEPIN3, TEXT_PEPIN4, TEXT_PEPIN5, TEXT_PEPIN6, TEXT_PEPIN7, TEXT_PEPIN9, TEXT_PEPIN10, TEXT_PEPIN11 };
	static const std::vector<_speech_id> Story { TEXT_STORY2, TEXT_STORY3, TEXT_STORY4, TEXT_STORY5, TEXT_STORY6, TEXT_STORY7, TEXT_STORY9, TEXT_STORY10, TEXT_STORY11 };
	static const std::vector<_speech_id> Drunk { TEXT_FARNHAM2, TEXT_FARNHAM3, TEXT_FARNHAM4, TEXT_FARNHAM5, TEXT_FARNHAM6, TEXT_FARNHAM8, TEXT_FARNHAM9, TEXT_FARNHAM10, TEXT_FARNHAM11, TEXT_FARNHAM12, TEXT_FARNHAM13 };
	const std::vector<_speech_id> *list = nullptr;
	switch (talker) {
	case TOWN_SMITH: list = &Smith; break;
	case TOWN_TAVERN: list = &Tavern; break;
	case TOWN_WITCH: list = &Witch; break;
	case TOWN_BMAID: list = &Barmaid; break;
	case TOWN_PEGBOY: list = &Boy; break;
	case TOWN_HEALER: list = &Healer; break;
	case TOWN_STORY: list = &Story; break;
	case TOWN_DRUNK: list = &Drunk; break;
	default: return previous;
	}
	size_t k = LocalPick(static_cast<uint32_t>(list->size()));
	if ((*list)[k] == previous) k = (k + 1 + LocalPick(static_cast<uint32_t>(list->size() - 1))) % list->size();
	return (*list)[k];
}

bool VillageReplacesFolk(const std::string &id)
{
	if (!V.read) Read();
	if (!V.ok) return false;
	for (const Live &live : V.live)
		if (live.actor->id == id) return true;
	for (const SwapLive &s : V.swaps)
		if (s.swap->id == id) return true;
	return false;
}

} // namespace devilution
