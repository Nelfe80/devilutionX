// NelfePlay haven mode. Modified from upstream DevilutionX: see docs/NELFEPLAY.md.
#include "platform/libretro/retro_haven.h"
#include "platform/libretro/retro_checkpoint_store.h"
#include "platform/libretro/retro_frontend.h"
#include "platform/libretro/retro_party.h"
#include "platform/libretro/retro_party_codec.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <SDL.h>

#include "DiabloUI/ui_flags.hpp"
#include "diablo.h"
#include "diablo_msg.hpp"
#include "engine.h"
#include "engine/render/clx_render.hpp"
#include "engine/render/text_render.hpp"
#include "engine/assets.hpp"
#include "engine/load_cel.hpp"
#include "engine/load_file.hpp"
#include "engine/palette.h"
#include "interfac.h"
#include "inv.h"
#include "levels/drlg_l1.h"
#include "levels/dun_tile.hpp"
#include "levels/gendung.h"
#include "levels/trigs.h"
#include "objects.h"
#include "lighting.h"
#include "msg.h"
#include "pack.h"
#include "pfile.h"
#include "player.h"
#include "stores.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace devilution {
namespace {

using checkpoint::Bytes;

constexpr uint32_t MeIntervalMs = 250;
constexpr uint32_t GhostPollMs = 100;
constexpr uint32_t HeroCheckMs = 250;
constexpr uint32_t HeroSettleMs = 1000;
constexpr size_t MaxGhosts = 64;
constexpr float GhostSpeed = 2.5F; // tiles per second, the town walking speed
constexpr float GhostSnap = 6.0F;  // farther than this: jump

struct Ghost {
	std::string id;
	std::string name;
	uint8_t heroClass = 0;
	int level = 0;
	int targetX = 0, targetY = 0;
	uint8_t dir = 0;
	bool moving = false;
	int gfx = -1;
	float x = 0, y = 0;
	bool placed = false;
	uint32_t updated = 0;
	uint8_t shownDir = 0;
	bool walking = false;
	bool invitesYou = false; // this ghost invited the local hero (from the launcher)
	bool inGroup = false;    // this ghost is in the local hero's haven group
	std::string place = "town"; // "town" or "tavern": drawn only in the same place
	std::string table;          // tavern seat taken by this ghost (empty: none)
	int seat = 0;
	bool seated = false;
};

// Rising Sun Tavern layout (assets nelfeplay/rising_sun_tavern.json).
struct TavernTable {
	std::string id;
	Point center { -1, -1 };
	std::vector<Point> seats;
};
struct TavernLayout {
	bool read = false;
	bool ok = false;
	std::string map;
	Point spawn;
	Point townDoor;
	Point townReturn;
	std::vector<Point> exits;
	int ambientLight = 3;
	std::string palette; // fixed palette of the room (empty: the random one of the tileset)
	std::vector<TavernTable> tables;
	std::vector<std::pair<std::string, Point>> folk; // tavern folk: id ("ogden", "gillian", "farnham") and tile
};

struct Label {
	Point position;
	std::string name;
	bool invitesYou = false;
	bool inGroup = false;
};

struct HavenState {
	bool active = false;
	std::filesystem::path root;   // savePath/haven
	std::filesystem::path native; // savePath/haven/native
	bool inGame = false;
	bool exported = false; // exit export done
	uint32_t exports = 0;
	uint32_t lastMe = 0;
	uint32_t lastPoll = 0;
	uint32_t lastTick = 0;
	uint32_t lastHeroCheck = 0;
	uint64_t heroPrint = 0;
	bool heroDirty = false;
	uint32_t heroChangedAt = 0;
	std::filesystem::file_time_type ghostsTime {};
	uintmax_t ghostsSize = 0;
	std::vector<Ghost> ghosts;
	std::vector<Label> labels;
	int lastPortal = -1;
	uint32_t lastPortalAt = 0;
	std::string state;
	std::string place; // where the hero is: "town", "tavern" or "" (loading)
	// Tavern seat reserved by the hero (walking to it, then seated).
	int seatTable = -1;
	int seatNumber = 0;
	bool seated = false;
	uint32_t seatReservedAt = 0;
};

HavenState H;
TavernLayout Tavern;

struct GhostLook {
	std::unique_ptr<Player> model;
};
std::map<int, GhostLook> Looks; // key: class << 8 | gfx

uint64_t EpochMs()
{
	return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
	    std::chrono::system_clock::now().time_since_epoch())
	                                 .count());
}

// Light atomic write for the frequent small files: temporary then replace,
// no flush to disk. A failed replace (reader holding the file) skips a beat.
bool QuickAtomicWrite(const std::filesystem::path &path, const std::string &text)
{
	try {
		const std::filesystem::path temporary = path.string() + ".tmp";
		{
			std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
			file.write(text.data(), static_cast<std::streamsize>(text.size()));
			if (!file) return false;
		}
#ifdef _WIN32
		return MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
#else
		std::filesystem::rename(temporary, path);
		return true;
#endif
	} catch (const std::exception &) {
		return false;
	}
}

// Reads without blocking the launcher's replace of the file.
bool ReadShared(const std::filesystem::path &path, std::string &out, size_t limit)
{
#ifdef _WIN32
	HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
	    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (file == INVALID_HANDLE_VALUE) return false;
	LARGE_INTEGER size {};
	if (!GetFileSizeEx(file, &size) || size.QuadPart < 0 || static_cast<uint64_t>(size.QuadPart) > limit) {
		CloseHandle(file);
		return false;
	}
	out.resize(static_cast<size_t>(size.QuadPart));
	DWORD read = 0;
	const bool ok = out.empty() || (::ReadFile(file, out.data(), static_cast<DWORD>(out.size()), &read, nullptr) && read == out.size());
	CloseHandle(file);
	return ok;
#else
	std::ifstream file(path, std::ios::binary);
	if (!file) return false;
	out.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
	return out.size() <= limit;
#endif
}

void WriteStatus(const std::string &state, const std::string &error = {})
{
	if (H.root.empty()) return;
	H.state = state;
	std::string json = "{\"t\":" + std::to_string(EpochMs()) + ",\"state\":\"" + state + "\"";
	if (!error.empty()) json += ",\"error\":" + party::JsonText(error);
	json += "}\n";
	QuickAtomicWrite(H.root / "status.json", json);
}

// ---------------------------------------------------------------- JSON (reader for ghosts.json)
struct JsonValue {
	enum Kind { Null, Bool, Number, String, Array, Object } kind = Null;
	bool boolean = false;
	double number = 0;
	std::string text;
	std::vector<JsonValue> items;
	std::vector<std::pair<std::string, JsonValue>> fields;
	const JsonValue *Get(const char *key) const
	{
		for (const auto &field : fields)
			if (field.first == key) return &field.second;
		return nullptr;
	}
};

class JsonReader {
public:
	explicit JsonReader(const std::string &text)
	    : s_(text)
	{
	}
	bool Parse(JsonValue &out)
	{
		if (!Value(out, 0)) return false;
		Space();
		return i_ == s_.size();
	}

private:
	const std::string &s_;
	size_t i_ = 0;
	void Space()
	{
		while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\t' || s_[i_] == '\r' || s_[i_] == '\n' || static_cast<unsigned char>(s_[i_]) == 0xEF || static_cast<unsigned char>(s_[i_]) == 0xBB || static_cast<unsigned char>(s_[i_]) == 0xBF)) ++i_;
	}
	bool Literal(const char *word)
	{
		const size_t n = std::strlen(word);
		if (s_.compare(i_, n, word) != 0) return false;
		i_ += n;
		return true;
	}
	bool Str(std::string &out)
	{
		if (i_ >= s_.size() || s_[i_] != '"') return false;
		++i_;
		while (i_ < s_.size()) {
			char c = s_[i_++];
			if (c == '"') return true;
			if (c != '\\') {
				out.push_back(c);
				continue;
			}
			if (i_ >= s_.size()) return false;
			c = s_[i_++];
			switch (c) {
			case 'n': out.push_back('\n'); break;
			case 't': out.push_back('\t'); break;
			case 'r': out.push_back('\r'); break;
			case 'b': out.push_back('\b'); break;
			case 'f': out.push_back('\f'); break;
			case 'u': {
				if (i_ + 4 > s_.size()) return false;
				const unsigned code = static_cast<unsigned>(std::strtoul(s_.substr(i_, 4).c_str(), nullptr, 16));
				i_ += 4;
				out.push_back(code < 0x80 ? static_cast<char>(code) : '?');
				break;
			}
			default: out.push_back(c); break;
			}
		}
		return false;
	}
	bool Value(JsonValue &out, int depth)
	{
		if (depth > 8) return false;
		Space();
		if (i_ >= s_.size()) return false;
		const char c = s_[i_];
		if (c == '{') {
			out.kind = JsonValue::Object;
			++i_;
			Space();
			if (i_ < s_.size() && s_[i_] == '}') {
				++i_;
				return true;
			}
			for (;;) {
				Space();
				std::string key;
				if (!Str(key)) return false;
				Space();
				if (i_ >= s_.size() || s_[i_] != ':') return false;
				++i_;
				JsonValue value;
				if (!Value(value, depth + 1)) return false;
				out.fields.emplace_back(std::move(key), std::move(value));
				Space();
				if (i_ < s_.size() && s_[i_] == ',') {
					++i_;
					continue;
				}
				if (i_ < s_.size() && s_[i_] == '}') {
					++i_;
					return true;
				}
				return false;
			}
		}
		if (c == '[') {
			out.kind = JsonValue::Array;
			++i_;
			Space();
			if (i_ < s_.size() && s_[i_] == ']') {
				++i_;
				return true;
			}
			for (;;) {
				JsonValue value;
				if (!Value(value, depth + 1)) return false;
				out.items.push_back(std::move(value));
				Space();
				if (i_ < s_.size() && s_[i_] == ',') {
					++i_;
					continue;
				}
				if (i_ < s_.size() && s_[i_] == ']') {
					++i_;
					return true;
				}
				return false;
			}
		}
		if (c == '"') {
			out.kind = JsonValue::String;
			return Str(out.text);
		}
		if (Literal("true")) {
			out.kind = JsonValue::Bool;
			out.boolean = true;
			return true;
		}
		if (Literal("false")) {
			out.kind = JsonValue::Bool;
			return true;
		}
		if (Literal("null")) return true;
		const char *begin = s_.c_str() + i_;
		char *end = nullptr;
		out.number = std::strtod(begin, &end);
		if (end == begin) return false;
		out.kind = JsonValue::Number;
		i_ += static_cast<size_t>(end - begin);
		return true;
	}
};

int NumberOr(const JsonValue &object, const char *key, int fallback)
{
	const JsonValue *value = object.Get(key);
	return value != nullptr && value->kind == JsonValue::Number ? static_cast<int>(std::lround(value->number)) : fallback;
}

std::string TextOr(const JsonValue &object, const char *key)
{
	const JsonValue *value = object.Get(key);
	if (value == nullptr) return {};
	if (value->kind == JsonValue::String) return value->text;
	if (value->kind == JsonValue::Number) return std::to_string(static_cast<long long>(value->number));
	return {};
}

// Where the hero stands: "town", "tavern", or empty (between two levels).
const char *CurrentPlace()
{
	if (setlevel)
		return setlvlnum == SL_NELFE_TAVERN ? "tavern" : "";
	return leveltype == DTYPE_TOWN ? "town" : "";
}

int ClassFromText(const std::string &text)
{
	if (text == "warrior") return 0;
	if (text == "rogue") return 1;
	if (text == "sorcerer") return 2;
	return -1;
}

// ---------------------------------------------------------------- ghosts
void PollGhosts(uint32_t now)
{
	std::error_code error;
	const auto path = H.root / "ghosts.json";
	const auto time = std::filesystem::last_write_time(path, error);
	if (error) {
		// No file: no ghost. The launcher removes the file to clear the town.
		if (!H.ghosts.empty() && !std::filesystem::exists(path, error)) H.ghosts.clear();
		return;
	}
	const auto size = std::filesystem::file_size(path, error);
	if (error || (time == H.ghostsTime && size == H.ghostsSize)) return;
	std::string text;
	if (!ReadShared(path, text, 256 * 1024)) return;
	JsonValue root;
	if (!JsonReader(text).Parse(root) || root.kind != JsonValue::Object) return;
	const JsonValue *list = root.Get("ghosts");
	if (list == nullptr || list->kind != JsonValue::Array) return;
	H.ghostsTime = time;
	H.ghostsSize = size;
	std::vector<Ghost> next;
	for (const auto &item : list->items) {
		if (next.size() >= MaxGhosts) break;
		if (item.kind != JsonValue::Object) continue;
		const int heroClass = ClassFromText(TextOr(item, "class"));
		const int x = NumberOr(item, "x", -1), y = NumberOr(item, "y", -1);
		if (heroClass < 0 || x < 0 || y < 0 || x >= MAXDUNX || y >= MAXDUNY) continue;
		std::string id = TextOr(item, "id");
		if (id.empty()) id = TextOr(item, "name");
		Ghost ghost;
		for (const auto &old : H.ghosts)
			if (old.id == id) ghost = old;
		ghost.id = id;
		ghost.name = party::SanitizeName(TextOr(item, "name"));
		ghost.heroClass = static_cast<uint8_t>(heroClass);
		ghost.level = NumberOr(item, "level", 0);
		ghost.targetX = x;
		ghost.targetY = y;
		ghost.dir = static_cast<uint8_t>(std::clamp(NumberOr(item, "dir", 0), 0, 7));
		const JsonValue *moving = item.Get("moving");
		ghost.moving = moving != nullptr && moving->kind == JsonValue::Bool && moving->boolean;
		const JsonValue *invites = item.Get("invites_you");
		ghost.invitesYou = invites != nullptr && invites->kind == JsonValue::Bool && invites->boolean;
		const JsonValue *group = item.Get("in_group");
		ghost.inGroup = group != nullptr && group->kind == JsonValue::Bool && group->boolean;
		const int gfx = NumberOr(item, "gfx", -1);
		ghost.gfx = gfx >= 0 && (gfx >> 4) <= 2 && (gfx & 0xF) <= 8 ? gfx : -1;
		// Place (absent: town, the format before the tavern). A ghost that
		// changed place appears at its new position, it never slides there.
		std::string place = TextOr(item, "place");
		if (place != "tavern") place = "town";
		if (ghost.placed && ghost.place != place) ghost.placed = false;
		ghost.place = std::move(place);
		ghost.table = ghost.place == "tavern" ? TextOr(item, "table") : std::string();
		ghost.seat = ghost.table.empty() ? 0 : NumberOr(item, "seat", 0);
		const JsonValue *seated = item.Get("seated");
		ghost.seated = !ghost.table.empty() && seated != nullptr && seated->kind == JsonValue::Bool && seated->boolean;
		ghost.updated = now;
		if (!ghost.placed) {
			ghost.x = static_cast<float>(x);
			ghost.y = static_cast<float>(y);
			ghost.shownDir = ghost.dir;
			ghost.placed = true;
		}
		next.push_back(std::move(ghost));
	}
	H.ghosts = std::move(next);
}

uint8_t DirectionOf(float dx, float dy)
{
	// Native directions: 0 S, 1 SW, 2 W, 3 NW, 4 N, 5 NE, 6 E, 7 SE.
	// Dungeon +x is screen south-east, +y is screen south-west.
	const float limit = 0.4F * std::max(std::abs(dx), std::abs(dy));
	const int sx = dx > limit ? 1 : (dx < -limit ? -1 : 0);
	const int sy = dy > limit ? 1 : (dy < -limit ? -1 : 0);
	static constexpr uint8_t Table[3][3] = {
		// sy = -1, 0, +1
		{ 4, 3, 2 }, // sx = -1 : N, NW, W
		{ 5, 0, 1 }, // sx =  0 : NE, -, SW
		{ 6, 7, 0 }, // sx = +1 : E, SE, S
	};
	if (sx == 0 && sy == 0) return 0;
	return Table[sx + 1][sy + 1];
}

void MoveGhosts(uint32_t now)
{
	const float seconds = H.lastTick == 0 ? 0.0F : std::min(0.25F, static_cast<float>(now - H.lastTick) / 1000.0F);
	H.lastTick = now;
	for (Ghost &ghost : H.ghosts) {
		const float dx = static_cast<float>(ghost.targetX) - ghost.x;
		const float dy = static_cast<float>(ghost.targetY) - ghost.y;
		const float distance = std::sqrt(dx * dx + dy * dy);
		if (distance > GhostSnap) {
			ghost.x = static_cast<float>(ghost.targetX);
			ghost.y = static_cast<float>(ghost.targetY);
			ghost.walking = false;
			ghost.shownDir = ghost.dir;
			continue;
		}
		if (distance > 0.02F) {
			const float step = std::min(distance, GhostSpeed * seconds);
			ghost.x += dx / distance * step;
			ghost.y += dy / distance * step;
			ghost.walking = true;
			if (distance > 0.1F) ghost.shownDir = DirectionOf(dx, dy);
		} else {
			ghost.x = static_cast<float>(ghost.targetX);
			ghost.y = static_cast<float>(ghost.targetY);
			// The launcher says "moving" between two updates: keep walking briefly.
			ghost.walking = ghost.moving && now - ghost.updated < 350;
			ghost.shownDir = ghost.dir;
		}
	}
}

int DefaultGfx(uint8_t heroClass)
{
	switch (heroClass) {
	case 0: return static_cast<int>(PlayerWeaponGraphic::SwordShield);
	case 1: return static_cast<int>(PlayerWeaponGraphic::Bow);
	default: return static_cast<int>(PlayerWeaponGraphic::Staff);
	}
}

Player *LookFor(const Ghost &ghost)
{
	if (HeadlessMode || *CurrentPlace() == '\0') return nullptr;
	const int gfx = ghost.gfx >= 0 ? ghost.gfx : DefaultGfx(ghost.heroClass);
	const int key = ghost.heroClass << 8 | gfx;
	auto found = Looks.find(key);
	if (found == Looks.end()) {
		if (Looks.size() >= 24) return nullptr;
		GhostLook look;
		look.model = std::make_unique<Player>();
		look.model->_pClass = static_cast<HeroClass>(ghost.heroClass);
		look.model->_pgfxnum = static_cast<uint8_t>(gfx);
		try {
			LoadPlrGFX(*look.model, player_graphic::Stand);
			LoadPlrGFX(*look.model, player_graphic::Walk);
		} catch (const std::exception &) {
			return nullptr;
		}
		found = Looks.emplace(key, std::move(look)).first;
	}
	Player &model = *found->second.model;
	if (!model.AnimationData[static_cast<size_t>(player_graphic::Stand)].sprites
	    || !model.AnimationData[static_cast<size_t>(player_graphic::Walk)].sprites)
		return nullptr;
	return &model;
}

void FreeLooks()
{
	for (auto &[key, look] : Looks)
		ResetPlayerGFX(*look.model);
	Looks.clear();
}

// ---------------------------------------------------------------- tavern folk
// Ogden, Gillian and Farnham inside the tavern: their own town sprites (the
// game's files, loaded from the player's DIABDAT.MPQ), standing still, and
// their native talk menus (StartStore). Positions come from the layout.
struct TavernNpc {
	std::string id;
	Point tile;
	TalkID talk = TalkID::None;
	const char *cel = nullptr;
	int frames = 1;
	int delayMs = 150;
	std::optional<OwnedClxSpriteList> sprites;
};
std::vector<TavernNpc> TavernFolk;

bool NpcKind(const std::string &id, TavernNpc &npc)
{
	if (id == "ogden") {
		npc.talk = TalkID::Tavern;
		npc.cel = "towners\\twnf\\twnfn";
		npc.frames = 16;
		npc.delayMs = 150;
	} else if (id == "gillian") {
		npc.talk = TalkID::Barmaid;
		npc.cel = "towners\\townwmn1\\wmnn";
		npc.frames = 18;
		npc.delayMs = 300;
	} else if (id == "farnham") {
		npc.talk = TalkID::Drunk;
		npc.cel = "towners\\drunk\\twndrunk";
		npc.frames = 18;
		npc.delayMs = 150;
	} else {
		return false;
	}
	npc.id = id;
	return true;
}

void FreeTavernFolk()
{
	TavernFolk.clear();
}

void LoadTavernFolk(const std::vector<std::pair<std::string, Point>> &folk)
{
	FreeTavernFolk();
	if (HeadlessMode) return;
	for (const auto &[id, tile] : folk) {
		TavernNpc npc;
		if (!NpcKind(id, npc)) continue;
		npc.tile = tile;
		try {
			npc.sprites = LoadCel(npc.cel, 96);
		} catch (const std::exception &e) {
			RetroCoreLogInfo(std::string("Haven: tavern folk not loaded: ") + e.what());
			continue;
		}
		TavernFolk.push_back(std::move(npc));
	}
}

void DrawTavernFolk(const Surface &out, Point tilePosition, Point targetBufferPosition)
{
	const uint32_t now = SDL_GetTicks();
	for (const TavernNpc &npc : TavernFolk) {
		if (npc.tile != tilePosition || !npc.sprites) continue;
		const ClxSpriteList list = *npc.sprites;
		const uint32_t count = std::max<uint32_t>(1, std::min<uint32_t>(list.numSprites(), npc.frames));
		// Back and forth through the idle frames, like the town animation.
		const uint32_t step = (now / static_cast<uint32_t>(npc.delayMs)) % (2 * count);
		const uint32_t frame = step < count ? step : 2 * count - 1 - step;
		ClxDrawLight(out, targetBufferPosition + Displacement { -CalculateWidth2(96), 0 }, list[frame]);
	}
}

const TavernNpc *NpcNear(Point hero, int range)
{
	const TavernNpc *nearest = nullptr;
	int best = range + 1;
	for (const TavernNpc &npc : TavernFolk) {
		const int distance = std::max(std::abs(npc.tile.x - hero.x), std::abs(npc.tile.y - hero.y));
		if (distance < best) {
			best = distance;
			nearest = &npc;
		}
	}
	return nearest;
}

// ---------------------------------------------------------------- tavern
constexpr const char *TavernLayoutAsset = "nelfeplay\\rising_sun_tavern.json";

bool PointFrom(const JsonValue *value, Point &out, size_t first = 0)
{
	if (value == nullptr || value->kind != JsonValue::Array || value->items.size() < first + 2) return false;
	const JsonValue &x = value->items[first];
	const JsonValue &y = value->items[first + 1];
	if (x.kind != JsonValue::Number || y.kind != JsonValue::Number) return false;
	out = { static_cast<int>(std::lround(x.number)), static_cast<int>(std::lround(y.number)) };
	return out.x > 0 && out.y > 0 && out.x < MAXDUNX - 1 && out.y < MAXDUNY - 1;
}

// The layout travels with the map in our assets. Read once; anything wrong
// keeps the tavern closed (the door is then not added to the town).
const TavernLayout &ReadTavern()
{
	if (Tavern.read) return Tavern;
	Tavern.read = true;
	try {
		if (!FindAsset(TavernLayoutAsset).ok()) {
			RetroCoreLogInfo("Haven: no tavern in the assets, its door stays closed.");
			return Tavern;
		}
		size_t size = 0;
		auto data = LoadFileInMem<char>(TavernLayoutAsset, &size);
		const std::string text(data.get(), size);
		JsonValue root;
		if (!JsonReader(text).Parse(root) || root.kind != JsonValue::Object) throw std::runtime_error("unreadable layout");
		Tavern.map = TextOr(root, "map");
		if (Tavern.map.empty() || !FindAsset(Tavern.map).ok()) throw std::runtime_error("map missing");
		if (!PointFrom(root.Get("spawn"), Tavern.spawn) || !PointFrom(root.Get("town_door"), Tavern.townDoor)
		    || !PointFrom(root.Get("town_return"), Tavern.townReturn))
			throw std::runtime_error("spawn or door missing");
		Tavern.ambientLight = std::clamp(NumberOr(root, "ambient_light", 3), 0, 15);
		Tavern.palette = TextOr(root, "palette");
		if (!Tavern.palette.empty() && !FindAsset(Tavern.palette).ok()) Tavern.palette.clear();
		if (const JsonValue *exits = root.Get("exits"); exits != nullptr && exits->kind == JsonValue::Array) {
			for (const auto &item : exits->items) {
				Point exit;
				if (Tavern.exits.size() < MAXTRIGGERS && PointFrom(&item, exit)) Tavern.exits.push_back(exit);
			}
		}
		if (const JsonValue *tables = root.Get("tables"); tables != nullptr && tables->kind == JsonValue::Array) {
			for (const auto &item : tables->items) {
				if (item.kind != JsonValue::Object) continue;
				TavernTable table;
				table.id = TextOr(item, "id");
				PointFrom(item.Get("center"), table.center);
				if (const JsonValue *seats = item.Get("seats"); seats != nullptr && seats->kind == JsonValue::Array) {
					for (const auto &seat : seats->items) {
						Point tile;
						if (PointFrom(&seat, tile)) table.seats.push_back(tile);
					}
				}
				if (!table.id.empty() && !table.seats.empty()) Tavern.tables.push_back(std::move(table));
			}
		}
		if (const JsonValue *folk = root.Get("folk"); folk != nullptr && folk->kind == JsonValue::Array) {
			for (const auto &item : folk->items) {
				Point tile;
				if (item.kind == JsonValue::Object && PointFrom(item.Get("at"), tile)) Tavern.folk.emplace_back(TextOr(item, "id"), tile);
			}
		}
		if (Tavern.exits.empty() || Tavern.tables.empty()) throw std::runtime_error("no exit or no table");
		Tavern.ok = true;
	} catch (const std::exception &e) {
		Tavern.ok = false;
		RetroCoreLogInfo(std::string("Haven: tavern layout refused: ") + e.what());
	}
	return Tavern;
}

int TileDistance(Point a, Point b)
{
	return std::max(std::abs(a.x - b.x), std::abs(a.y - b.y));
}

Point GhostTile(const Ghost &ghost)
{
	return { static_cast<int>(std::lround(ghost.x)), static_cast<int>(std::lround(ghost.y)) };
}

bool SeatTaken(int table, int seat)
{
	const TavernTable &t = Tavern.tables[table];
	const Point tile = t.seats[seat - 1];
	for (const Ghost &ghost : H.ghosts) {
		if (ghost.place != "tavern") continue;
		if ((ghost.table == t.id && ghost.seat == seat) || GhostTile(ghost) == tile) return true;
	}
	for (const TavernNpc &npc : TavernFolk)
		if (npc.tile == tile) return true;
	return false;
}

void ReleaseSeat()
{
	if (H.seatTable >= 0)
		RetroCoreLogInfo("Haven: seat released (" + Tavern.tables[H.seatTable].id + " " + std::to_string(H.seatNumber) + ").");
	H.seatTable = -1;
	H.seatNumber = 0;
	H.seated = false;
}

std::string SeatName(int table)
{
	const std::string &id = Tavern.tables[table].id;
	if (id == "bar") return "at the bar";
	const size_t digits = id.find_first_of("123456789");
	return "at table " + (digits == std::string::npos ? id : id.substr(digits));
}

// The reserved seat follows the hero: reached = seated, facing the table;
// left = released; never reached in 8 s = released.
void UpdateSeat(uint32_t now)
{
	if (H.seatTable < 0 || MyPlayer == nullptr) return;
	Player &player = *MyPlayer;
	const TavernTable &table = Tavern.tables[H.seatTable];
	const Point tile = table.seats[H.seatNumber - 1];
	if (!H.seated) {
		if (player.position.tile == tile && player._pmode == PM_STAND) {
			H.seated = true;
			if (table.center.x >= 0) StartStand(player, GetDirection(tile, table.center));
			InitDiabloMsg("You sit down " + SeatName(H.seatTable) + ".");
			RetroCoreLogInfo("Haven: seated (" + table.id + " " + std::to_string(H.seatNumber) + ").");
		} else if (now - H.seatReservedAt > 8000 && player._pmode == PM_STAND) {
			ReleaseSeat();
		}
	} else if (player.position.tile != tile) {
		ReleaseSeat();
	}
}

void Sit(int table, int seat)
{
	H.seatTable = table;
	H.seatNumber = seat;
	H.seated = false;
	H.seatReservedAt = SDL_GetTicks();
	const Point tile = Tavern.tables[table].seats[seat - 1];
	if (MyPlayer->position.tile != tile)
		NetSendCmdLoc(MyPlayerId, true, CMD_WALKXY, tile);
	RetroCoreLogInfo("Haven: seat reserved (" + Tavern.tables[table].id + " " + std::to_string(seat) + ").");
}

// The hero leaves the tavern as if from its door: exported heroes are always
// in town (the tavern is a haven place, never a dungeon level elsewhere).
struct TownPose {
	Player *player = nullptr;
	uint8_t level = 0;
	bool setLevel = false;
	Point tile;
	TownPose()
	{
		if (MyPlayer == nullptr || CurrentPlace() != std::string_view("tavern") || !Tavern.ok) return;
		player = MyPlayer;
		level = player->plrlevel;
		setLevel = player->plrIsOnSetLevel;
		tile = player->position.tile;
		player->plrlevel = 0;
		player->plrIsOnSetLevel = false;
		player->position.tile = Tavern.townReturn;
	}
	~TownPose()
	{
		if (player == nullptr) return;
		player->plrlevel = level;
		player->plrIsOnSetLevel = setLevel;
		player->position.tile = tile;
	}
};

// ---------------------------------------------------------------- hero export
uint64_t HeroPrint(const Player &player)
{
	PlayerPack pack;
	PackPlayer(pack, player);
	// Situation fields change while walking: not a change of the hero.
	pack.dwLowDateTime = pack.dwHighDateTime = 0;
	pack.destAction = pack.destParam1 = pack.destParam2 = 0;
	pack.plrlevel = pack.px = pack.py = pack.targx = pack.targy = 0;
	uint64_t hash = 1469598103934665603ULL;
	const auto *bytes = reinterpret_cast<const uint8_t *>(&pack);
	for (size_t i = 0; i < sizeof(pack); ++i) {
		hash ^= bytes[i];
		hash *= 1099511628211ULL;
	}
	return hash;
}

// hero.out (exact native archive bytes) then hero.json (its readable summary).
void PublishHero(const std::filesystem::path &directory, const Bytes &bytes, const char *reason, uint32_t exportNumber)
{
	if (MyPlayer == nullptr || bytes.empty()) throw std::runtime_error("Haven: empty hero export.");
	const Player &player = *MyPlayer;
	checkpoint::AtomicWrite(directory / "hero.out", bytes);
	std::string json = "{\"t\":" + std::to_string(EpochMs()) + ",\"export\":" + std::to_string(exportNumber)
	    + ",\"reason\":\"" + reason + "\",\"sha256\":\"" + party::HexDigest(checkpoint::Hash(bytes)) + "\",\"size\":"
	    + std::to_string(bytes.size()) + ",\"name\":" + party::JsonText(player._pName) + ",\"class\":\""
	    + party::ClassName(static_cast<uint8_t>(player._pClass)) + "\",\"level\":" + std::to_string(player.getCharacterLevel())
	    + ",\"experience\":" + std::to_string(player._pExperience) + ",\"gold\":" + std::to_string(player._pGold) + "}\n";
	checkpoint::AtomicWrite(directory / "hero.json", Bytes(json.begin(), json.end()));
}

void ExportHero(const char *reason)
{
	if (MyPlayer == nullptr) return;
	const auto staging = H.native / "export.sv";
	{
		const TownPose pose;
		pfile_libretro_export_multiplayer_hero(staging.string());
	}
	const Bytes bytes = checkpoint::ReadFile(staging, 4 * 1024 * 1024);
	std::error_code error;
	std::filesystem::remove(staging, error);
	PublishHero(H.root, bytes, reason, ++H.exports);
	H.heroPrint = HeroPrint(*MyPlayer);
	H.heroDirty = false;
	RetroCoreLogInfo(std::string("Haven: hero exported (") + reason + ", " + std::to_string(bytes.size()) + " bytes).");
}

void ExitExport()
{
	if (!H.active || !H.inGame || H.exported || MyPlayer == nullptr) return;
	H.exported = true;
	try {
		Player &player = *MyPlayer;
		// An item held on the cursor goes back to the bag before leaving.
		if (!player.HoldItem.isEmpty() && AutoPlaceItemInInventory(player, player.HoldItem, true))
			player.HoldItem.clear();
		ExportHero("exit");
	} catch (const std::exception &e) {
		RetroCoreLogInfo(std::string("Haven: exit export failed: ") + e.what());
	}
	WriteStatus("exited");
}

void WriteMe(uint32_t now)
{
	const Player &player = *MyPlayer;
	std::string json = "{\"t\":" + std::to_string(EpochMs()) + ",\"x\":" + std::to_string(player.position.tile.x)
	    + ",\"y\":" + std::to_string(player.position.tile.y) + ",\"dir\":" + std::to_string(static_cast<int>(player._pdir))
	    + ",\"moving\":" + (player.isWalking() ? "true" : "false") + ",\"gfx\":" + std::to_string(player._pgfxnum)
	    + ",\"level\":" + std::to_string(player.getCharacterLevel()) + ",\"class\":\""
	    + party::ClassName(static_cast<uint8_t>(player._pClass)) + "\",\"place\":\"" + CurrentPlace() + "\"";
	// Tavern: the seat reserved (walking to it) or taken (seated), for the
	// proximity voice: same table = full volume.
	if (H.seatTable >= 0)
		json += ",\"table\":" + party::JsonText(Tavern.tables[H.seatTable].id) + ",\"seat\":" + std::to_string(H.seatNumber)
		    + ",\"seated\":" + (H.seated ? "true" : "false");
	json += "}\n";
	if (QuickAtomicWrite(H.root / "me.json", json)) H.lastMe = now;
}

} // namespace

void RetroHavenConfigure(const std::string &savePath, bool active)
{
	H = HavenState {};
	Tavern = TavernLayout {};
	H.active = active;
	if (!active) return;
	H.root = std::filesystem::u8path(savePath) / "haven";
	H.native = H.root / "native";
	std::error_code error;
	std::filesystem::create_directories(H.native, error);
	for (const char *stale : { "me.json", "portal.json", "hero.out", "hero.json" })
		std::filesystem::remove(H.root / stale, error);
	WriteStatus("loading");
}

bool RetroHavenActive() { return H.active; }
std::string RetroHavenNativePath() { return H.native.string(); }

uint32_t RetroHavenInstallHero()
{
	const auto heroIn = H.root / "hero.in";
	std::error_code error;
	if (!std::filesystem::is_regular_file(heroIn, error)) {
		WriteStatus("error", "No hero.in for the haven.");
		RetroCoreFatal("NelfePlay haven: no hero to bring into town (hero.in is missing).");
	}
	// player.ini name= : the launcher may rename the hero (site renaming).
	std::string rename;
	try {
		const auto ini = H.root / "player.ini";
		if (std::filesystem::is_regular_file(ini, error)) {
			const Bytes bytes = checkpoint::ReadFile(ini, 4096);
			std::string text(bytes.begin(), bytes.end());
			size_t start = 0;
			while (start < text.size()) {
				size_t end = text.find('\n', start);
				if (end == std::string::npos) end = text.size();
				std::string line = text.substr(start, end - start);
				while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
				if (line.rfind("name=", 0) == 0) rename = RetroPartySanitizeName(line.substr(5));
				start = end + 1;
			}
		}
	} catch (const std::exception &) {
		rename.clear();
	}
	std::string message;
	if (!pfile_libretro_import_multiplayer_hero(heroIn.string(), 0, rename, message)) {
		WriteStatus("error", message);
		RetroCoreFatal(message);
	}
	RetroCoreLogInfo("Haven: hero.in installed" + (rename.empty() ? std::string() : " as " + rename) + ".");
	return 0;
}

void RetroHavenUpdate()
{
	if (!H.active || !gbRunGame || MyPlayer == nullptr || *CurrentPlace() == '\0') return;
	const uint32_t now = SDL_GetTicks();
	if (H.place != CurrentPlace()) {
		H.place = CurrentPlace();
		ReleaseSeat();
		RetroCoreLogInfo("Haven: hero in " + H.place + ".");
	}
	if (H.place == "tavern") UpdateSeat(now);
	if (!H.inGame) {
		H.inGame = true;
		WriteStatus("town");
		try {
			ExportHero("start");
		} catch (const std::exception &e) {
			RetroCoreLogInfo(std::string("Haven: start export failed: ") + e.what());
		}
		H.lastHeroCheck = now;
	}
	if (now - H.lastPoll >= GhostPollMs) {
		H.lastPoll = now;
		PollGhosts(now);
	}
	MoveGhosts(now);
	if (now - H.lastMe >= MeIntervalMs) WriteMe(now);
	if (now - H.lastHeroCheck >= HeroCheckMs) {
		H.lastHeroCheck = now;
		const uint64_t print = HeroPrint(*MyPlayer);
		if (print != H.heroPrint) {
			if (!H.heroDirty || print != H.heroPrint) H.heroChangedAt = now;
			H.heroDirty = true;
			H.heroPrint = print;
		} else if (H.heroDirty && now - H.heroChangedAt >= HeroSettleMs && MyPlayer->HoldItem.isEmpty()) {
			try {
				ExportHero("change");
			} catch (const std::exception &e) {
				RetroCoreLogInfo(std::string("Haven: export failed: ") + e.what());
				H.heroChangedAt = now;
			}
		}
	}
}

void RetroHavenGameEnded()
{
	if (!H.active) return;
	ExitExport();
	H.inGame = false;
	H.ghosts.clear();
	FreeLooks();
	FreeTavernFolk();
	// The haven is one game: leaving it ends the session.
	gbRunGameResult = false;
}

void RetroHavenStopping()
{
	ExitExport();
}

void RetroHavenPublishAdventureHero(const std::string &directory, const std::string &heroArchive)
{
	static uint32_t exports = 0;
	try {
		PublishHero(std::filesystem::u8path(directory), checkpoint::ReadFile(std::filesystem::u8path(heroArchive), 4 * 1024 * 1024), "save", ++exports);
	} catch (const std::exception &e) {
		RetroCoreLogInfo(std::string("Adventure: hero.out not written: ") + e.what());
	}
}

bool RetroHavenInteract(int townerDistance)
{
	const char *place = CurrentPlace();
	if (!H.active || MyPlayer == nullptr || *place == '\0' || H.ghosts.empty()) return false;
	const Point hero = MyPlayer->position.tile;
	const Ghost *nearest = nullptr;
	int best = 3;
	for (const Ghost &ghost : H.ghosts) {
		if (ghost.place != place) continue;
		const int distance = std::max(std::abs(static_cast<int>(std::lround(ghost.x)) - hero.x), std::abs(static_cast<int>(std::lround(ghost.y)) - hero.y));
		if (distance < best) {
			best = distance;
			nearest = &ghost;
		}
	}
	// A town character nearer than every ghost keeps the action (talk, trade).
	if (nearest == nullptr || best > townerDistance) return false;
	const std::string name = nearest->name.empty() ? std::string("this hero") : nearest->name;
	if (nearest->inGroup) {
		InitDiabloMsg(name + " is in your group.");
		return true;
	}
	const char *action = nearest->invitesYou ? "accept" : "invite";
	const std::string json = "{\"t\":" + std::to_string(EpochMs()) + ",\"action\":\"" + action + "\",\"hero_id\":"
	    + party::JsonText(nearest->id) + "}\n";
	QuickAtomicWrite(H.root / "interact.json", json);
	InitDiabloMsg(nearest->invitesYou ? "You accepted " + name + "'s invitation." : "Invitation sent to " + name + ".");
	RetroCoreLogInfo(std::string("Haven: ") + action + " " + nearest->id + ".");
	return true;
}

bool RetroHavenWarpOpen(int dungeonLevel)
{
	if (MyPlayer == nullptr) return false;
	const int level = MyPlayer->getCharacterLevel();
	switch (dungeonLevel) {
	case 5: return level >= 8;
	case 9: return level >= 13;
	case 13: return level >= 17;
	default: return false;
	}
}

bool RetroHavenPortal(int dungeonLevel, Point stepBack)
{
	if (!H.active || MyPlayer == nullptr) return false;
	const char *portal = dungeonLevel <= 1 ? "cathedral" : dungeonLevel <= 5 ? "catacombs" : dungeonLevel <= 9 ? "caves" : "hell";
	const int first = dungeonLevel <= 1 ? 1 : dungeonLevel;
	const uint32_t now = SDL_GetTicks();
	if (H.lastPortal != first || now - H.lastPortalAt > 2000) {
		const std::string json = "{\"t\":" + std::to_string(EpochMs()) + ",\"portal\":\"" + portal + "\",\"level\":" + std::to_string(first) + "}\n";
		QuickAtomicWrite(H.root / "portal.json", json);
		InitDiabloMsg("The dungeon is closed here. Waiting for your group...");
		RetroCoreLogInfo(std::string("Haven: portal ") + portal + ".");
	}
	H.lastPortal = first;
	H.lastPortalAt = now;
	NetSendCmdLoc(MyPlayerId, true, CMD_WALKXY, stepBack);
	return true;
}

void RetroHavenDrawGhosts(const Surface &out, Point tilePosition, Point targetBufferPosition)
{
	const char *place = CurrentPlace();
	if (H.active && place == std::string_view("tavern")) DrawTavernFolk(out, tilePosition, targetBufferPosition);
	if (!H.active || H.ghosts.empty() || *place == '\0') return;
	const uint32_t now = SDL_GetTicks();
	for (const Ghost &ghost : H.ghosts) {
		if (ghost.place != place) continue;
		const int tileX = static_cast<int>(std::lround(ghost.x));
		const int tileY = static_cast<int>(std::lround(ghost.y));
		if (tileX != tilePosition.x || tileY != tilePosition.y) continue;
		Player *model = LookFor(ghost);
		if (model == nullptr) continue;
		const auto graphic = ghost.walking ? player_graphic::Walk : player_graphic::Stand;
		const ClxSpriteList list = model->AnimationData[static_cast<size_t>(graphic)].spritesForDirection(static_cast<Direction>(ghost.shownDir & 7));
		const uint32_t frames = std::max<uint32_t>(1, list.numSprites());
		const uint32_t frame = (now / (ghost.walking ? 50U : 150U)) % frames;
		const ClxSprite sprite = list[frame];
		const float fx = ghost.x - static_cast<float>(tileX);
		const float fy = ghost.y - static_cast<float>(tileY);
		const Displacement slide { static_cast<int>(std::lround((fx - fy) * (TILE_WIDTH / 2))), static_cast<int>(std::lround((fx + fy) * (TILE_HEIGHT / 2))) };
		const Point position = targetBufferPosition + slide + Displacement { -CalculateWidth2(sprite.width()), 0 };
		const int light = LightTableIndex;
		if (LightTableIndex >= LightsMax) LightTableIndex = 0;
		// Lit like a player of the town; the name above tells the ghost apart.
		ClxDrawLight(out, position, sprite);
		LightTableIndex = light;
		if (H.labels.size() < MaxGhosts) {
			std::string label = ghost.name;
			if (ghost.level > 0) label += " (" + std::to_string(ghost.level) + ")";
			H.labels.push_back({ targetBufferPosition + slide + Displacement { 0, -sprite.height() + 14 }, std::move(label), ghost.invitesYou, ghost.inGroup });
		}
	}
}

void RetroHavenDrawNames(const Surface &out, bool zoomed)
{
	if (!H.active) return;
	for (const Label &label : H.labels) {
		Point position = label.position;
		if (zoomed) position = { position.x * 2, position.y * 2 };
		if (position.y < 0 || position.y > out.h() - 12) continue;
		// Group members in blue; a ghost who invites you carries a mark above its name.
		const UiFlags color = label.inGroup ? UiFlags::ColorBlue : UiFlags::ColorWhitegold;
		DrawString(out, label.name, Rectangle { position + Displacement { -80, 0 }, Size { 160, 12 } },
		    { .flags = UiFlags::AlignCenter | color | UiFlags::Outlined });
		if (label.invitesYou && position.y >= 14)
			DrawString(out, "! Invites you !", Rectangle { position + Displacement { -80, -14 }, Size { 160, 12 } },
			    { .flags = UiFlags::AlignCenter | UiFlags::ColorRed | UiFlags::Outlined });
	}
	H.labels.clear();
}

bool RetroHavenInTavern()
{
	return H.active && setlevel && setlvlnum == SL_NELFE_TAVERN;
}

bool RetroHavenPeaceful()
{
	return RetroHavenInTavern();
}

bool RetroHavenTownLike()
{
	return H.active && (RetroHavenInTavern() || (!setlevel && leveltype == DTYPE_TOWN));
}

bool RetroHavenTavernAvailable()
{
	return H.active && !gbIsMultiplayer && ReadTavern().ok;
}

void RetroHavenAddTownTriggers()
{
	if (!RetroHavenTavernAvailable() || numtrigs >= MAXTRIGGERS) return;
	trigs[numtrigs].position = Tavern.townDoor;
	trigs[numtrigs]._tmsg = WM_DIABSETLVL;
	trigs[numtrigs]._tlvl = SL_NELFE_TAVERN;
	numtrigs++;
}

void RetroHavenEnterTavern()
{
	if (!RetroHavenTavernAvailable() || MyPlayer == nullptr) return;
	ReleaseSeat();
	Player &player = *MyPlayer;
	// Rebuilt from the map at every visit: nothing of a former visit is kept.
	player._pSLvlVisited[SL_NELFE_TAVERN] = false;
	setlvltype = DTYPE_CATHEDRAL;
	RetroCoreLogInfo("Haven: entering the tavern.");
	StartNewLvl(player, WM_DIABSETLVL, SL_NELFE_TAVERN);
}

Point RetroHavenTavernReturn()
{
	return ReadTavern().ok ? Tavern.townReturn : Point { 55, 64 };
}

void RetroHavenLoadTavern()
{
	const TavernLayout &layout = ReadTavern();
	if (!layout.ok) RetroCoreFatal("NelfePlay haven: the tavern map is missing from the assets.");
	setlvltype = DTYPE_CATHEDRAL;
	LoadL1Dungeon(layout.map.c_str(), layout.spawn);
	if (layout.palette.empty() || HeadlessMode)
		LoadRndLvlPal(DTYPE_CATHEDRAL);
	else
		LoadPalette(layout.palette.c_str());
	// The vestibule leads back to Tristram.
	numtrigs = 0;
	for (const Point exit : layout.exits) {
		trigs[numtrigs].position = exit;
		trigs[numtrigs]._tmsg = WM_DIABRTNLVL;
		trigs[numtrigs]._tlvl = 0;
		numtrigs++;
	}
	trigflag = false;
	// Furniture is made of native objects: none can be selected, opened,
	// broken or trapped here.
	for (int i = 0; i < ActiveObjectCount; i++) {
		Object &object = Objects[ActiveObjects[i]];
		object._oSelFlag = 0;
		if (object._oBreak == 1) object._oBreak = 0;
		object._oTrapFlag = false;
	}
	// A lit room: an even ambient light everywhere, like the town.
	for (int x = 0; x < MAXDUNX; x++) {
		for (int y = 0; y < MAXDUNY; y++) {
			dLight[x][y] = static_cast<uint8_t>(layout.ambientLight);
			dFlags[x][y] |= DungeonFlag::Lit;
		}
	}
	LoadTavernFolk(layout.folk);
	RetroCoreLogInfo("Haven: tavern loaded (" + std::to_string(ActiveObjectCount) + " objects, " + std::to_string(numtrigs) + " exits, "
	    + std::to_string(TavernFolk.size()) + " tavern folk).");
}

bool RetroHavenTavernAction()
{
	if (!RetroHavenInTavern() || MyPlayer == nullptr || !Tavern.ok) return false;
	const Point hero = MyPlayer->position.tile;
	if (H.seated) {
		// From a seat, the action speaks to a nearby ghost, then to the tavern
		// folk across the table or the counter, or stands up.
		if (RetroHavenInteract(99)) return true;
		if (const TavernNpc *npc = NpcNear(hero, 3); npc != nullptr) {
			StartStore(npc->talk);
			return true;
		}
		ReleaseSeat();
		InitDiabloMsg("You stand up.");
		return true;
	}
	int bestTable = -1, bestSeat = 0, bestDistance = 99;
	bool takenNearby = false;
	for (size_t t = 0; t < Tavern.tables.size(); t++) {
		for (size_t s = 0; s < Tavern.tables[t].seats.size(); s++) {
			const int distance = TileDistance(hero, Tavern.tables[t].seats[s]);
			if (distance > 2 || distance >= bestDistance) continue;
			if (SeatTaken(static_cast<int>(t), static_cast<int>(s) + 1)) {
				takenNearby = true;
				continue;
			}
			bestTable = static_cast<int>(t);
			bestSeat = static_cast<int>(s) + 1;
			bestDistance = distance;
		}
	}
	// A seat at hand first, then the tavern folk next to the hero (their own
	// talk menu), then a ghost within 2 tiles, then a seat 2 tiles away.
	if (bestTable >= 0 && bestDistance <= 1) {
		Sit(bestTable, bestSeat);
		return true;
	}
	if (const TavernNpc *npc = NpcNear(hero, 3); npc != nullptr) {
		MyPlayer->_pdir = GetDirection(hero, npc->tile);
		StartStore(npc->talk);
		return true;
	}
	if (RetroHavenInteract(99)) return true;
	if (bestTable >= 0) {
		Sit(bestTable, bestSeat);
		return true;
	}
	if (takenNearby) InitDiabloMsg("This seat is taken.");
	return true;
}

} // namespace devilution
