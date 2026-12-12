// NelfePlay haven: events of the village (lot L5, brick B11). See retro_evenements.h.
// Modified from upstream DevilutionX: see docs/NELFEPLAY.md.
#include "platform/libretro/retro_evenements.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <SDL.h>
#include <fmt/format.h>

#include "DiabloUI/ui_flags.hpp"
#include "control.h"
#include "cursor.h"
#include "dead.h"
#include "diablo.h"
#include "diablo_msg.hpp"
#include "effects.h"
#include "engine.h"
#include "engine/assets.hpp"
#include "engine/load_file.hpp"
#include "engine/path.h"
#include "engine/random.hpp"
#include "engine/render/clx_render.hpp"
#include "engine/render/text_render.hpp"
#include "engine/palette.h"
#include "inv.h"
#include "levels/gendung.h"
#include "lighting.h"
#include "monster.h"
#include "player.h"
#include "playerdat.hpp"
#include "spelldat.h"
#include "towners.h"
#include "utils/language.h"
#include "platform/libretro/retro_evenements_core.h"
#include "platform/libretro/retro_frontend.h"
#include "platform/libretro/retro_haven.h"
#include "platform/libretro/retro_musique.h"
#include "platform/libretro/retro_village.h"

namespace devilution {

namespace {

using evenements::Occurrence;

// The monsters of an event take the indices from here up: the townspeople of the town own 0 to 15
// (dMonster of the town holds towner + 1).
constexpr int MonsterBase = 32;
constexpr int CowHitPoints = 3;     // catalogue HAV-EVT-02: 3 abstract life points a cow
constexpr int BiteMs = 6000;        // -1 for 6 seconds of bite
constexpr int PresenceMs = 60000;   // 60 s in the zone open the right to the reward
constexpr int FadeSteps = 15;       // fade out of the monsters left at the end, one light level a step
constexpr int FadeStepMs = 70;

// ------------------------------------------------------------------ texts (fr, en, es)
struct Text {
	const char *key;
	const char *en;
	const char *fr;
	const char *es;
};

const Text Texts[] = {
	{ "evt02_title", "The Thing in the Tomb", "Le démon du tombeau", "El demonio de la tumba" },
	{ "evt02_demon", "The Tomb Prowler", "Le Rôdeur de la Tombe", "El Merodeador de la Tumba" },
	{ "evt02_garda", "The cows! Someone save the cows!", "Les vaches ! Qu'on sauve les vaches !", "¡Las vacas! ¡Que alguien salve las vacas!" },
	{ "evt02_ogden", "Something dug out of the old tomb. Again.", "Quelque chose est encore sorti du vieux tombeau.", "Algo ha salido otra vez de la vieja tumba." },
	{ "evt02_cows", "Cows: {}/{}", "Vaches : {}/{}", "Vacas: {}/{}" },
	{ "evt02_cow_lost", "A cow is lost!", "Une vache est perdue !", "¡Se ha perdido una vaca!" },
	{ "evt02_win", "The demon is slain. The cows are safe!", "Le démon est abattu. Les vaches sont sauvées !", "El demonio ha caído. ¡Las vacas están a salvo!" },
	{ "evt02_win_time", "The demon crawls back into its tomb. The cows are safe.", "Le démon regagne son tombeau. Les vaches sont sauvées.", "El demonio vuelve a su tumba. Las vacas están a salvo." },
	{ "evt02_fail", "The demon took the cows. The pasture stays empty until 6:00.", "Le démon a emporté les vaches. Le pâturage restera vide jusqu'à 6 h.", "El demonio se llevó las vacas. El pasto quedará vacío hasta las 6:00." },
	{ "evt_calm", "Calm returns to the village.", "Le calme revient sur le village.", "La calma vuelve a la aldea." },
	{ "evt_time", "Ends in {}:{:02}", "Fin dans {}:{:02}", "Termina en {}:{:02}" },
	{ "evt_presence", "Presence {}/60 s", "Présence {}/60 s", "Presencia {}/60 s" },
	{ "evt_reward", "+{} experience, +{} gold", "+{} expérience, +{} or", "+{} experiencia, +{} oro" },
	{ "evt_rank1", "Rank: Pasture Warden", "Rang : Gardien du pâturage", "Rango: Guardián del pasto" },
	{ "evt_rank2", "Rank: Seasoned Warden", "Rang : Gardien éprouvé", "Rango: Guardián curtido" },
	{ "evt_rank3", "Rank: Warden of the Haven", "Rang : Gardien du havre", "Rango: Guardián del refugio" },
};

int LanguageIndex()
{
	static int cached = -1;
	if (cached < 0) {
		const std::string_view code = GetLanguageCode();
		cached = code.starts_with("fr") ? 1 : code.starts_with("es") ? 2 : 0;
	}
	return cached;
}

std::string T(std::string_view key)
{
	for (const Text &text : Texts)
		if (key == text.key) return LanguageIndex() == 1 ? text.fr : LanguageIndex() == 2 ? text.es : text.en;
	return std::string(key);
}

// ------------------------------------------------------------------ the zone of an event
struct Rect {
	int x0, y0, x1, y1;
	bool Contains(Point p) const { return p.x >= x0 && p.x <= x1 && p.y >= y0 && p.y <= y1; }
};

// HAV-EVT-02: the tomb of the graveyard (the mausoleum north of the town, its door to the south-west)
// and the pasture of the cows to the east of it (cows at 56,14, 58,16, 59,20). Measured on the map of
// the town (labo ville_zoom.py, evenements_l5\carte\tombeau.png).
const Rect Evt02Zone[] = { { 42, 10, 64, 26 } };
const Point Evt02Tomb { 48, 22 };

bool InZone(Point p)
{
	for (const Rect &r : Evt02Zone)
		if (r.Contains(p)) return true;
	return false;
}

// Combat mode is per zone (user, 11/12): only who stands in the zone touched by the event (or right at its edge,
// to strike a leashed monster) draws his weapon; elsewhere in the town life goes on.
constexpr int ArmedMargin = 3;
// Hysteresis of one tile (integration 1249d): the weapon comes out at 3 tiles from the edge and goes back only past 4,
// so a hero walking along the limit no longer draws and sheathes several times in a row.
constexpr int SheatheMargin = ArmedMargin + 1;

bool NearZone(Point p, int margin = ArmedMargin)
{
	for (const Rect &r : Evt02Zone)
		if (p.x >= r.x0 - margin && p.x <= r.x1 + margin && p.y >= r.y0 - margin && p.y <= r.y1 + margin) return true;
	return false;
}

// ------------------------------------------------------------------ state
enum class Role : uint8_t { Demon, Servant };
enum class Phase : uint8_t { None, Active, Fading, Done };
enum class Result : uint8_t { None, Victory, Saved, Failure };

struct EventMonster {
	int id = -1;              // index in Monsters while the town is loaded, -1 otherwise
	Role role = Role::Servant;
	_monster_id type = MT_INVALID;
	int hpPermille = 1000;    // kept while the hero is out of the town
	Point at {};
	bool dead = false;
	int fade = 0;             // 0: none, 1..FadeSteps: fading out
};

struct Cow {
	int towner = -1;
	Point home {};
	int hp = CowHitPoints;
	int biteMs = 0;
	bool hidden = false;
};

struct Pending {
	uint32_t at;
	int what; // 0 moo and stone, 1 Garda, 2 Ogden
};

constexpr const char *TrialFile = "nelfeplay\\essai_evenement.txt";

struct EventState {
	bool envRead = false;
	std::string forcedId;
	int forcedDelayS = 5;
	int forcedDurationS = 0;
	bool forcedDone = false;
	std::optional<Occurrence> forced;
	bool trialFile = false; // force par assets\nelfeplay\essai_evenement.txt : rien dans l'etat du heros

	std::optional<Occurrence> occ;
	Phase phase = Phase::None;
	Result result = Result::None;
	int tier = 1;
	bool spawned = false;   // monsters live in the town level now
	bool everSpawned = false;
	bool announced = false;
	std::vector<EventMonster> monsters;
	std::vector<Cow> cows;
	int cowsAtStart = 0;
	int targetCow = -1;
	int presenceMs = 0;
	bool struck = false;    // the hero hurt the demon
	uint32_t engagedUntil = 0;
	int lastDemonHp = -1;
	uint32_t lastTick = 0;
	uint32_t fadeTick = 0;
	uint32_t traceTick = 0;
	std::vector<Pending> pending;
	bool armed = false;
	bool inTown = false;
	std::string place;
	// Cows absent after a failure (mask of the cows, until that game instant).
	int absentMask = 0;
	int64_t absentUntilGameMs = 0;
	bool absentRead = false;
} E;

void Log(const std::string &line)
{
	RetroCoreLogInfo("Events: " + line);
}

bool TownLoaded()
{
	return leveltype == DTYPE_TOWN && !setlevel && MyPlayer != nullptr;
}

int StateNumber(const std::string &key)
{
	const std::string value = RetroHavenStateValue(key);
	return value.empty() ? 0 : std::atoi(value.c_str());
}

// ------------------------------------------------------------------ cows
// The cows of the pasture: their Towners entries and their tiles, seen when the town is loaded
// (a lost cow is hidden by moving its entry out of the map, like a townsperson of the village away).
struct CowHome {
	int towner = -1;
	Point home {};
};
std::vector<CowHome> CowHomes;

void SeeCows()
{
	if (!TownLoaded()) return;
	size_t k = 0;
	for (int i = 0; i < NUM_TOWNERS; ++i) {
		if (Towners[i]._ttype != TOWN_COW) continue;
		if (k >= CowHomes.size()) CowHomes.push_back({ i, Towners[i].position });
		if (Towners[i].position != Point { 0, 0 }) CowHomes[k] = { i, Towners[i].position };
		++k;
	}
}

void ReadCows()
{
	SeeCows();
	E.cows.clear();
	for (const CowHome &h : CowHomes) {
		Cow cow;
		cow.towner = h.towner;
		cow.home = h.home;
		cow.hidden = Towners[h.towner].position == Point { 0, 0 };
		E.cows.push_back(cow);
	}
}

// The four tiles of a cow (its south tile and the three above, towners.cpp InitCows).
std::array<Point, 4> CowTiles(Point home)
{
	return { home, home + Direction::NorthWest, home + Direction::NorthEast, home + Direction::North };
}

void HideCow(Cow &cow)
{
	if (!TownLoaded() || cow.towner < 0) return;
	const int id = cow.towner + 1;
	for (const Point t : CowTiles(cow.home))
		if (InDungeonBounds(t) && std::abs(dMonster[t.x][t.y]) == id) dMonster[t.x][t.y] = 0;
	// Out of reach of the gamepad (CheckTownersNearby reads the position of the towners).
	Towners[cow.towner].position = { 0, 0 };
	cow.hidden = true;
}

void ShowCow(Cow &cow)
{
	if (!TownLoaded() || cow.towner < 0 || cow.home == Point { 0, 0 } || Towners[cow.towner].position != Point { 0, 0 }) return;
	const int id = cow.towner + 1;
	const auto tiles = CowTiles(cow.home);
	for (const Point t : tiles)
		if (dMonster[t.x][t.y] != 0) return; // a monster stands there yet: next time
	Towners[cow.towner].position = cow.home;
	dMonster[tiles[0].x][tiles[0].y] = static_cast<int16_t>(id);
	for (size_t k = 1; k < tiles.size(); ++k)
		dMonster[tiles[k].x][tiles[k].y] = static_cast<int16_t>(-id);
	cow.hidden = false;
}

int CowsAlive()
{
	int n = 0;
	for (const Cow &cow : E.cows)
		if (cow.hp > 0) ++n;
	return n;
}

// The cows to save: all but one (catalogue: 4 of 6; the town of Diablo has 3 cows: 2 of 3).
int CowsNeeded()
{
	return std::max(1, E.cowsAtStart - (E.cowsAtStart + 2) / 3);
}

void ReadAbsentCows()
{
	if (E.absentRead) return;
	E.absentRead = true;
	// "<mask>@<game second>": the cows lost by this hero, until 6:00 of the game after the failure.
	const std::string value = RetroHavenStateValue("state.evt.evt02.vaches_perdues");
	const size_t at = value.find('@');
	if (at == std::string::npos) return;
	E.absentMask = std::atoi(value.substr(0, at).c_str());
	E.absentUntilGameMs = std::atoll(value.substr(at + 1).c_str()) * 1000;
}

// Outside an event: the cows this hero lost stay away until their hour, then come back.
void KeepAbsentCows(int64_t gameMs)
{
	ReadAbsentCows();
	if (!TownLoaded() || E.phase == Phase::Active || E.phase == Phase::Fading) return;
	SeeCows();
	const bool away = gameMs < E.absentUntilGameMs;
	for (size_t k = 0; k < CowHomes.size(); ++k) {
		Cow cow;
		cow.towner = CowHomes[k].towner;
		cow.home = CowHomes[k].home;
		const bool lost = away && (E.absentMask & (1 << k)) != 0;
		const bool hidden = Towners[cow.towner].position == Point { 0, 0 };
		if (lost && !hidden) HideCow(cow);
		else if (!lost && hidden) ShowCow(cow);
	}
}

// ------------------------------------------------------------------ monsters of the town
bool IsOurs(int id)
{
	return id >= MonsterBase && id < static_cast<int>(MaxMonsters);
}

EventMonster *Tracked(int id)
{
	if (!IsOurs(id)) return nullptr;
	for (EventMonster &m : E.monsters)
		if (m.id == id) return &m;
	return nullptr;
}

EventMonster *Demon()
{
	for (EventMonster &m : E.monsters)
		if (m.role == Role::Demon) return &m;
	return nullptr;
}

// A free monster index at or above MonsterBase, brought to the slot AddMonster takes next.
bool PrepareSlot()
{
	if (ActiveMonsterCount >= MaxMonsters) return false;
	for (size_t k = ActiveMonsterCount; k < MaxMonsters; ++k) {
		if (ActiveMonsters[k] >= MonsterBase) {
			std::swap(ActiveMonsters[k], ActiveMonsters[ActiveMonsterCount]);
			return true;
		}
	}
	return false;
}

size_t LoadType(_monster_id type)
{
	const size_t index = AddMonsterType(type, PLACE_SPECIAL);
	CMonster &monsterType = LevelMonsterTypes[index];
	if (monsterType.animData == nullptr) InitMonsterGFX(monsterType);
	return index;
}

int FindUnique(std::string_view name)
{
	for (size_t u = 0; u < UniqueMonstersData.size(); ++u)
		if (UniqueMonstersData[u].mName == name) return static_cast<int>(u);
	return -1;
}

bool FreeTile(Point p)
{
	return InDungeonBounds(p) && InZone(p) && IsTileWalkable(p) && dMonster[p.x][p.y] == 0 && dPlayer[p.x][p.y] == 0;
}

std::optional<Point> PlaceNear(Point wanted, int radius)
{
	return FindClosestValidPosition([](Point p) { return FreeTile(p); }, wanted, 0, radius);
}

// Tier of the demon (catalogue HAV-EVT-02: T1 Dark One or Shadowcrow, T2 Horned Demon with the colours of
// the Mud Runner, T3 Black Knight, T4 Balrog): existing uniques of the game, renamed. A hero of level 1 to 4
// meets Pukerat (a Fallen One), Shadowcrow would kill him (decision of the agent, 11/12, to tune at the bench).
const char *DemonUnique(int tier, int level)
{
	switch (tier) {
	case 1: return level <= 4 ? "Pukerat the Unclean" : "Shadowcrow";
	case 2: return "Breakspine";
	case 3: return "Lionskull the Bent";
	default: return "Blackskull";
	}
}

_monster_id ServantType(int tier, int level)
{
	if (tier == 1) return level <= 4 ? MT_RFALLSP : MT_DFALLSP; // Fallen Ones, then Carvers
	return MT_BFALLSP;                                          // Dark Ones
}

Monster *AddEventMonster(Point at, size_t typeIndex)
{
	if (!PrepareSlot()) return nullptr;
	Monster *monster = AddMonster(at, Direction::South, typeIndex, true);
	if (monster == nullptr) return nullptr;
	monster->activeForTicks = UINT8_MAX;
	monster->flags |= MFLAG_SEARCH;
	monster->enemy = MyPlayerId;
	return monster;
}

void Spawn()
{
	if (!TownLoaded() || E.phase != Phase::Active) return;
	const Player &hero = *MyPlayer;
	const int level = hero.getCharacterLevel();
	const int unique = FindUnique(DemonUnique(E.tier, level));
	if (unique < 0) {
		Log(std::string("demon unique missing: ") + DemonUnique(E.tier, level) + ", no monster.");
		E.spawned = E.everSpawned = true;
		return;
	}
	const uint32_t saved = GetLCGEngineState();
	// The same draw on every borne (life points of the servants): a seed of the occurrence.
	SetRndSeed(evenements::Seed(E.occ->day, E.occ->def->id, 0));

	if (E.monsters.empty()) {
		EventMonster demon;
		demon.role = Role::Demon;
		demon.type = UniqueMonstersData[unique].mtype;
		demon.at = Evt02Tomb;
		E.monsters.push_back(demon);
		const int servants = evenements::WaveSize(2, 1);
		for (int i = 0; i < servants; ++i) {
			EventMonster servant;
			servant.role = Role::Servant;
			servant.type = ServantType(E.tier, level);
			servant.at = Evt02Tomb + Displacement { (i % 2) == 0 ? -1 : 1, 1 + i / 2 };
			E.monsters.push_back(servant);
		}
	}
	int placed = 0;
	for (EventMonster &m : E.monsters) {
		m.id = -1;
		if (m.dead) continue;
		const std::optional<Point> at = PlaceNear(m.at, 6);
		if (!at) continue;
		const size_t typeIndex = LoadType(m.type);
		Monster *monster = AddEventMonster(*at, typeIndex);
		if (monster == nullptr) continue;
		if (m.role == Role::Demon) {
			UniqueMonsterData data = UniqueMonstersData[unique];
			data.monsterPack = UniqueMonsterPack::None; // the servants of the event come on their own
			PrepareUniqueMonst(*monster, static_cast<UniqueMonsterType>(unique), typeIndex, 0, data);
			// Straight melee: walk to the cow (or the hero) and strike (Sneak hides, Rhino charges past).
			monster->ai = MonsterAIID::SkeletonMelee;
			monster->intelligence = std::max<uint8_t>(monster->intelligence, 2);
			if (monster->lightId != NO_LIGHT) {
				AddUnLight(monster->lightId);
				monster->lightId = NO_LIGHT;
			}
		}
		if (m.hpPermille < 1000)
			monster->hitPoints = std::max(64, static_cast<int>(static_cast<int64_t>(monster->maxHitPoints) * m.hpPermille / 1000));
		m.id = static_cast<int>(monster - Monsters);
		++placed;
	}
	InitCorpses(); // the town has no corpses of its own: those of the event monsters
	E.lastDemonHp = -1;
	SetRndSeed(saved);
	E.spawned = true;
	if (!E.everSpawned) {
		E.everSpawned = true;
		PlaySfxLoc(SfxID::Sarcophagus, Evt02Tomb); // the stone of the tomb moves
	}
	Log(fmt::format("{} monsters in the town (tier {}, demon {}).", placed, E.tier, DemonUnique(E.tier, level)));
}

// The town level forgets its monsters (the hero left it): what they were is kept for his return.
void ForgetSpawn()
{
	for (EventMonster &m : E.monsters) m.id = -1;
	E.spawned = false;
}

void ClearSquaresOf(int id)
{
	const Monster &monster = Monsters[id];
	for (const Point base : { monster.position.tile, monster.position.future, monster.position.old }) {
		for (int dx = -1; dx <= 1; ++dx) {
			for (int dy = -1; dy <= 1; ++dy) {
				const Point p = base + Displacement { dx, dy };
				if (InDungeonBounds(p) && std::abs(dMonster[p.x][p.y]) == id + 1) dMonster[p.x][p.y] = 0;
			}
		}
	}
}

// Takes the invalid monsters of the event out of the active list (DeleteMonsterList leaves the first
// MAX_PLRS slots to the golems of a dungeon; the town has none).
void PurgeInvalid()
{
	for (size_t i = 0; i < ActiveMonsterCount;) {
		const int id = ActiveMonsters[i];
		if (IsOurs(id) && Monsters[id].isInvalid) {
			if (pcursmonst == id) pcursmonst = -1;
			ActiveMonsterCount--;
			std::swap(ActiveMonsters[i], ActiveMonsters[ActiveMonsterCount]);
		} else {
			++i;
		}
	}
}

void RemoveMonster(EventMonster &m)
{
	if (m.id < 0) return;
	Monster &monster = Monsters[m.id];
	ClearSquaresOf(m.id);
	monster.hitPoints = 0;
	monster.isInvalid = true;
	if (pcursmonst == m.id) pcursmonst = -1;
	m.id = -1;
}

// ------------------------------------------------------------------ armed hero
void RefreshLooks()
{
	Player &hero = *MyPlayer;
	InitPlayerGFX(hero);
	SetPlrAnims(hero);
	StartStand(hero, hero._pdir);
}

void UpdateArmed()
{
	const bool eventOn = E.inTown && E.spawned && (E.phase == Phase::Active || E.phase == Phase::Fading);
	const bool want = eventOn && NearZone(MyPlayer->position.tile, E.armed ? SheatheMargin : ArmedMargin);
	if (want == E.armed) return;
	Player &hero = *MyPlayer;
	if (hero._pmode != PM_STAND || hero._pHitPoints <= 0) return; // at a standing moment only
	E.armed = want;
	RefreshLooks();
	Log(want ? "the hero draws his weapon." : "the hero sheathes his weapon.");
}

// ------------------------------------------------------------------ announces and messages
void Say(const char *voice, const char *textKey, Point from)
{
	const SfxID sfx = RetroStreamSfx(std::string("nelfeplay\\voices\\") + voice);
	if (sfx != SfxID::None) PlaySfxLoc(sfx, from, false);
	InitDiabloMsg(T(textKey));
	Log(std::string("line ") + textKey + (sfx == SfxID::None ? " (no voice, " : " (voice, ") + voice + ").");
}

void Announce(uint32_t now)
{
	E.announced = true;
	E.pending.push_back({ now, 0 });
	E.pending.push_back({ now + 1500, 1 });
	E.pending.push_back({ now + 8000, 2 });
}

void RunPending(uint32_t now)
{
	for (size_t i = 0; i < E.pending.size();) {
		if (now < E.pending[i].at) {
			++i;
			continue;
		}
		const int what = E.pending[i].what;
		E.pending.erase(E.pending.begin() + static_cast<std::ptrdiff_t>(i));
		if (!E.inTown) continue;
		switch (what) {
		case 0: {
			// The bell of the village (3 strokes) when we have one, then the cows low.
			const SfxID bell = RetroStreamSfx("nelfeplay\\sounds\\cloche_village.wav");
			if (bell != SfxID::None) PlaySFX(bell);
			const Point cow = E.cows.empty() ? Evt02Tomb : E.cows[0].home;
			PlaySfxLoc(SfxID::Cow2, cow);
			Log(std::string("announce: ") + (bell == SfxID::None ? "no bell sound, " : "bell, ") + "the cows low.");
			break;
		}
		case 1: Say("evt02_garda.wav", "evt02_garda", MyPlayer->position.tile); break;
		case 2: Say("evt02_ogden.wav", "evt02_ogden", MyPlayer->position.tile); break;
		}
	}
}

// ------------------------------------------------------------------ the event
void Begin(const Occurrence &occ, uint32_t now)
{
	E.occ = occ;
	E.phase = Phase::Active;
	E.result = Result::None;
	E.monsters.clear();
	E.spawned = E.everSpawned = E.announced = E.struck = false;
	E.presenceMs = 0;
	E.engagedUntil = 0;
	E.lastDemonHp = -1;
	E.targetCow = -1;
	E.pending.clear();
	E.tier = evenements::TierForLevel(MyPlayer->getCharacterLevel());
	ReadCows();
	// The cows this hero lost before and that are not back yet take no part.
	ReadAbsentCows();
	const int64_t gameMs = VillageGameMs();
	for (size_t k = 0; k < E.cows.size(); ++k)
		if ((E.absentMask & (1 << k)) != 0 && gameMs < E.absentUntilGameMs) E.cows[k].hp = 0;
	E.cowsAtStart = CowsAlive();
	Log(fmt::format("{} ({}) opens, occurrence {}, tier {}, {} cows, {} real s left.", occ.def->code, occ.def->id, occ.key, E.tier,
	    E.cowsAtStart, std::max<int64_t>(0, (occ.endGameMs - gameMs) / VillageClockScale() / 1000)));
	RetroMusiqueEvenement(occ.def->priority >= 4 ? 2 : 1); // the music of the haven: Caves, Hell for a great one
	if (E.inTown) Announce(now);
}

int RewardExperience(const Player &hero)
{
	const unsigned level = hero.getCharacterLevel();
	const uint32_t next = GetNextExperienceThresholdForLevel(level);
	const uint32_t here = level > 1 ? GetNextExperienceThresholdForLevel(level - 1) : 0;
	if (next <= here) return 0; // the last level
	return static_cast<int>(std::max<uint32_t>(10, (next - here) / 4));
}

int RewardGold(int tier)
{
	static constexpr int Gold[] = { 100, 250, 500, 1000 };
	return Gold[std::clamp(tier, 1, 4) - 1];
}

int64_t NextSixOClock(int64_t gameMs)
{
	const int64_t day = gameMs >= 0 ? gameMs / evenements::DayMs : (gameMs - evenements::DayMs + 1) / evenements::DayMs;
	int64_t six = day * evenements::DayMs + 6 * evenements::HourMs;
	if (six <= gameMs) six += evenements::DayMs;
	return six;
}

void Finish(Result result)
{
	RetroMusiqueEvenement(0); // back to the music of the place
	E.result = result;
	E.phase = Phase::Fading;
	E.fadeTick = SDL_GetTicks();
	for (EventMonster &m : E.monsters)
		if (!m.dead && m.id >= 0) m.fade = 1;
	const bool present = E.presenceMs >= PresenceMs || E.struck || (E.inTown && InZone(MyPlayer->position.tile));
	// Essai force par le fichier d'essai : joue et recompense comme l'autre, mais AUCUNE cle d'etat (ni fait, ni
	// reussites, ni echecs, ni vaches perdues) : il se rejoue a la seance suivante.
	const bool trial = E.trialFile && E.occ->key.rfind("banc", 0) == 0;
	const auto setState = [trial](const std::string &key, const std::string &value) {
		if (!trial) RetroHavenSetState(key, value);
	};
	if (trial) Log("trial event: nothing kept in the hero's state.");
	setState("state.evt.evt02.fait", E.occ->key);
	Log(fmt::format("{} ends: {}, {} cows of {} saved, presence {} s{}.", E.occ->def->code,
	    result == Result::Victory ? "victory" : result == Result::Saved ? "cows saved at the end" : "failure", CowsAlive(), E.cowsAtStart,
	    E.presenceMs / 1000, present ? "" : " (not present: no result for this hero)"));
	if (!present) {
		if (E.inTown) InitDiabloMsg(T("evt_calm"));
		return;
	}
	if (result == Result::Failure) {
		int mask = 0;
		for (size_t k = 0; k < E.cows.size(); ++k)
			if (E.cows[k].hp <= 0) mask |= 1 << k;
		const int64_t until = NextSixOClock(VillageGameMs());
		setState("state.evt.evt02.vaches_perdues", fmt::format("{}@{}", mask, until / 1000));
		E.absentMask = mask;
		E.absentUntilGameMs = until;
		setState("state.evt.evt02.echecs", std::to_string(StateNumber("state.evt.evt02.echecs") + 1));
		InitDiabloMsg(T("evt02_fail"));
		return;
	}
	Player &hero = *MyPlayer;
	const int experience = RewardExperience(hero);
	const int gold = RewardGold(E.tier);
	hero.addExperience(static_cast<uint32_t>(experience));
	const int left = AddGoldToInventory(hero, gold);
	const int successes = StateNumber("state.evt.evt02.reussites") + 1;
	const int all = StateNumber("state.evt.reussites") + 1;
	setState("state.evt.evt02.reussites", std::to_string(successes));
	setState("state.evt.reussites", std::to_string(all));
	InitDiabloMsg(T(result == Result::Victory ? "evt02_win" : "evt02_win_time"));
	InitDiabloMsg(fmt::format(fmt::runtime(T("evt_reward")), experience, gold - left));
	if (evenements::RankOf(all) != evenements::RankOf(all - 1)) {
		setState("state.evt.rang", std::to_string(evenements::RankOf(all)));
		InitDiabloMsg(T(fmt::format("evt_rank{}", evenements::RankOf(all))));
	}
	Log(fmt::format("reward: {} experience, {} gold ({} left over), successes {} (all events {}).", experience, gold, left, successes, all));
}

void Close()
{
	RetroMusiqueEvenement(0);
	for (EventMonster &m : E.monsters) RemoveMonster(m);
	PurgeInvalid();
	if (TownLoaded()) {
		std::memset(dCorpse, 0, sizeof(dCorpse)); // the town has no corpse of its own
		// The cows back at their place, but those this hero lost (until 6:00 of the game).
		const int64_t gameMs = VillageGameMs();
		for (size_t k = 0; k < E.cows.size(); ++k) {
			const bool away = (E.absentMask & (1 << k)) != 0 && gameMs < E.absentUntilGameMs;
			if (!away) ShowCow(E.cows[k]); // a cow still under a falling monster comes back with KeepAbsentCows
		}
	}
	E.spawned = false;
	E.phase = Phase::Done;
	Log("the zone closes, the village is peaceful again.");
}

// The demon goes for the nearest living cow; a cow loses a life point for 6 seconds of bite.
int ChooseCow(Point from)
{
	int best = -1;
	int bestDistance = 1 << 20;
	for (size_t k = 0; k < E.cows.size(); ++k) {
		if (E.cows[k].hp <= 0) continue;
		const int d = from.WalkingDistance(E.cows[k].home);
		if (d < bestDistance) {
			bestDistance = d;
			best = static_cast<int>(k);
		}
	}
	return best;
}

void CowBitten(int k)
{
	Cow &cow = E.cows[static_cast<size_t>(k)];
	cow.hp--;
	PlaySfxLoc(SfxID::Cow1, cow.home);
	Log(fmt::format("cow {} bitten, {} life point(s) left.", k, cow.hp));
	if (cow.hp > 0) return;
	PlaySfxLoc(SfxID::Cow2, cow.home);
	HideCow(cow);
	if (E.inTown) InitDiabloMsg(T("evt02_cow_lost"));
	Log(fmt::format("cow {} lost.", k));
	E.targetCow = -1;
}

Point NearestCowTile(int k, Point from)
{
	Point best = E.cows[static_cast<size_t>(k)].home;
	int bestDistance = 1 << 20;
	for (const Point t : CowTiles(E.cows[static_cast<size_t>(k)].home)) {
		const int d = from.WalkingDistance(t);
		if (d < bestDistance) {
			bestDistance = d;
			best = t;
		}
	}
	return best;
}

bool DemonEngaged(uint32_t now)
{
	return now < E.engagedUntil;
}

void UpdateCows(int dt, uint32_t now)
{
	EventMonster *demon = Demon();
	if (demon == nullptr || demon->dead) return;
	if (E.targetCow < 0 || E.cows[static_cast<size_t>(E.targetCow)].hp <= 0) E.targetCow = ChooseCow(E.spawned && demon->id >= 0 ? Point(Monsters[demon->id].position.tile) : demon->at);
	if (E.targetCow < 0) return;
	Cow &cow = E.cows[static_cast<size_t>(E.targetCow)];
	bool biting = false;
	if (E.spawned && demon->id >= 0) {
		const Monster &monster = Monsters[demon->id];
		const Point at = monster.position.tile;
		const Point tile = NearestCowTile(E.targetCow, at);
		biting = !DemonEngaged(now) && monster.mode == MonsterMode::MeleeAttack && std::max(std::abs(at.x - tile.x), std::abs(at.y - tile.y)) <= 1;
	} else if (!E.spawned) {
		biting = E.everSpawned || !E.inTown; // the hero is away: the demon bites on
	}
	if (!biting) return;
	cow.biteMs += dt;
	if (cow.biteMs >= BiteMs) {
		cow.biteMs -= BiteMs;
		CowBitten(E.targetCow);
	}
}

void TrackMonsters(uint32_t now)
{
	for (EventMonster &m : E.monsters) {
		if (m.id < 0 || m.dead) continue;
		const Monster &monster = Monsters[m.id];
		if (monster.hitPoints >> 6 <= 0 || monster.mode == MonsterMode::Death || monster.isInvalid) {
			m.dead = true;
			if (m.role == Role::Demon) Log("the demon is slain.");
			if (monster.isInvalid) m.id = -1;
			continue;
		}
		m.at = monster.position.tile;
		m.hpPermille = static_cast<int>(static_cast<int64_t>(monster.hitPoints) * 1000 / std::max(1, monster.maxHitPoints));
		if (m.role == Role::Demon) {
			if (E.lastDemonHp >= 0 && monster.hitPoints < E.lastDemonHp) {
				E.struck = true;
				E.engagedUntil = now + 8000;
			}
			E.lastDemonHp = monster.hitPoints;
			if (MyPlayer->_pHitPoints > 0 && monster.position.tile.WalkingDistance(MyPlayer->position.tile) <= 4)
				E.engagedUntil = std::max(E.engagedUntil, now + 3000);
		}
	}
	// A monster that died finishes its fall, then goes (isInvalid): its index is free again.
	for (EventMonster &m : E.monsters)
		if (m.dead && m.id >= 0 && Monsters[m.id].isInvalid) m.id = -1;
	PurgeInvalid();
}

void UpdateFade(uint32_t now)
{
	if (now - E.fadeTick < FadeStepMs) return;
	E.fadeTick = now;
	bool left = false;
	for (EventMonster &m : E.monsters) {
		if (m.id < 0 || m.fade == 0) continue;
		if (m.fade >= FadeSteps) {
			RemoveMonster(m);
			continue;
		}
		++m.fade;
		left = true;
	}
	// The dead ones finish their fall before the zone closes.
	for (const EventMonster &m : E.monsters)
		if (m.id >= 0 && m.dead && !Monsters[m.id].isInvalid) left = true;
	if (!left) Close();
}

void ReadEnvironment()
{
	if (E.envRead) return;
	E.envRead = true;
	const char *text = std::getenv("NELFEPLAY_EVENEMENT");
	std::string value = text != nullptr ? text : "";
	if (value.empty()) {
		// (11/12, demande du user) DECLENCHEUR D'ESSAI sans variable d'environnement : le fichier
		// assets\nelfeplay\essai_evenement.txt (pose a la main, jamais dans un paquet livre), meme syntaxe
		// « id:delai:duree ». L'evenement force part une fois par seance et ne compte pas dans l'etat du heros.
		if (!FindAsset(TrialFile).ok()) return;
		size_t size = 0;
		auto data = LoadFileInMem<char>(TrialFile, &size);
		if (data == nullptr) return;
		value.assign(data.get(), size);
		while (!value.empty() && (value.back() == '\n' || value.back() == '\r' || value.back() == ' ' || value.back() == '\t')) value.pop_back();
		while (!value.empty() && (value.front() == ' ' || value.front() == '\t' || static_cast<unsigned char>(value.front()) == 0xEF || static_cast<unsigned char>(value.front()) == 0xBB || static_cast<unsigned char>(value.front()) == 0xBF)) value.erase(0, 1);
		if (const size_t eol = value.find_first_of("\r\n"); eol != std::string::npos) value.resize(eol);
		if (value.empty()) return;
		E.trialFile = true;
		Log("trial file " + std::string(TrialFile) + " read: \"" + value + "\" (not kept in the hero's state).");
	}
	const size_t c1 = value.find(':');
	E.forcedId = value.substr(0, c1);
	if (c1 != std::string::npos) {
		const size_t c2 = value.find(':', c1 + 1);
		E.forcedDelayS = std::atoi(value.substr(c1 + 1, c2 == std::string::npos ? std::string::npos : c2 - c1 - 1).c_str());
		if (c2 != std::string::npos) E.forcedDurationS = std::atoi(value.substr(c2 + 1).c_str());
	}
	Log("bench: event " + E.forcedId + " forced " + std::to_string(E.forcedDelayS) + " s after the hero is in town"
	    + (E.forcedDurationS > 0 ? ", for " + std::to_string(E.forcedDurationS) + " real s." : "."));
}

std::optional<Occurrence> Current(int64_t gameMs)
{
	ReadEnvironment();
	if (!E.forcedId.empty() && !E.forcedDone && !E.forced && E.inTown) {
		const evenements::EventDef *def = evenements::FindEvent(E.forcedId);
		if (def == nullptr) {
			Log("bench: unknown event " + E.forcedId + ".");
			E.forcedDone = true;
		} else {
			const int scale = VillageClockScale();
			const int64_t start = gameMs + static_cast<int64_t>(E.forcedDelayS) * 1000 * scale;
			const int64_t duration = E.forcedDurationS > 0 ? static_cast<int64_t>(E.forcedDurationS) * 1000 * scale : def->durationMinutes * 60000LL;
			E.forced = evenements::ForcedOccurrence(*def, start, duration);
		}
	}
	if (E.forced) {
		if (gameMs >= E.forced->startGameMs && gameMs < E.forced->endGameMs) return E.forced;
		if (gameMs >= E.forced->endGameMs) {
			E.forced.reset();
			E.forcedDone = true;
		}
	}
	return evenements::OccurrenceAt(gameMs);
}

void DrawLine(const Surface &out, const std::string &text, int x, int y, int w, UiFlags flags)
{
	DrawString(out, text, Rectangle { { x, y }, Size { w, 12 } }, { .flags = flags | UiFlags::AlignCenter, .spacing = 1 });
}

} // namespace

void RetroEventsUpdate(const char *place)
{
	if (!RetroHavenActive() || MyPlayer == nullptr) return;
	const uint32_t now = SDL_GetTicks();
	int dt = E.lastTick == 0 ? 0 : static_cast<int>(now - E.lastTick);
	E.lastTick = now;
	dt = std::clamp(dt, 0, 200);
	if (PauseMode != 0) dt = 0;

	const std::string here = place == nullptr ? "" : place;
	if (here != E.place) {
		if (E.place == "town") {
			ForgetSpawn();
			E.armed = false;
		}
		E.place = here;
	}
	E.inTown = here == "town" && TownLoaded();

	const int64_t gameMs = VillageGameMs();
	if (gameMs < 0) return; // no village, no clock: no event
	if (E.inTown) KeepAbsentCows(gameMs);

	const std::optional<Occurrence> current = Current(gameMs);
	if (E.occ && (!current || current->key != E.occ->key || current->def != E.occ->def)) {
		// The occurrence is over for the village.
		if (E.phase == Phase::Active) Finish(CowsAlive() >= CowsNeeded() ? Result::Saved : Result::Failure);
		if (E.phase == Phase::Done) E.occ.reset(), E.phase = Phase::None;
	}
	if (!E.occ && current && !here.empty()) {
		// Once per occurrence and per hero: an occurrence already played by this hero stays calm for him.
		if (RetroHavenStateValue(std::string("state.evt.") + current->def->id + ".fait") != current->key) Begin(*current, now);
	}
	if (!E.occ) return;

	if (E.inTown && !E.announced && E.phase == Phase::Active) Announce(now);
	RunPending(now);

	switch (E.phase) {
	case Phase::Active: {
		if (E.spawned && now - E.traceTick >= 5000) {
			// Trace of the fight every 5 s (benches): where the demon is, what it does, what it aims at.
			E.traceTick = now;
			std::string line = fmt::format("trace: hero {},{}", MyPlayer->position.tile.x, MyPlayer->position.tile.y);
			for (const EventMonster &m : E.monsters) {
				if (m.id < 0) continue;
				const Monster &monster = Monsters[m.id];
				line += fmt::format(" | {} {},{} mode {} hp {} aim {},{} active {}", m.role == Role::Demon ? "demon" : "servant", monster.position.tile.x, monster.position.tile.y,
				    static_cast<int>(monster.mode), monster.hitPoints >> 6, monster.enemyPosition.x, monster.enemyPosition.y, monster.activeForTicks);
			}
			line += fmt::format(" | cow {} engaged {}", E.targetCow, DemonEngaged(now) ? 1 : 0);
			Log(line);
		}
		if (E.inTown && !E.spawned) Spawn();
		if (E.spawned) TrackMonsters(now);
		if (E.inTown && MyPlayer->_pHitPoints > 0 && InZone(MyPlayer->position.tile)) E.presenceMs += dt;
		UpdateCows(dt, now);
		const EventMonster *demon = Demon();
		if (demon != nullptr && demon->dead) Finish(Result::Victory);
		else if (CowsAlive() < CowsNeeded()) Finish(Result::Failure);
		else if (gameMs >= E.occ->endGameMs) Finish(Result::Saved);
		break;
	}
	case Phase::Fading:
		if (E.spawned) {
			TrackMonsters(now);
			UpdateFade(now);
		} else {
			Close();
		}
		break;
	default:
		break;
	}
	if (E.inTown) UpdateArmed();
}

void RetroEventsGameEnded()
{
	ForgetSpawn();
	E.armed = false;
	E.place.clear();
}

bool RetroEventsTownMonsters()
{
	return E.spawned && TownLoaded();
}

bool RetroEventsIsMonster(int monsterId)
{
	return E.spawned && IsOurs(monsterId) && TownLoaded();
}

bool RetroEventsTarget(int monsterId)
{
	if (!RetroEventsIsMonster(monsterId)) return false;
	const EventMonster *m = Tracked(monsterId);
	const Monster &monster = Monsters[monsterId];
	return m != nullptr && m->fade == 0 && !monster.isInvalid && monster.hitPoints >> 6 > 0;
}

bool RetroEventsArmed()
{
	return E.armed && TownLoaded();
}

bool RetroEventsAllowsSpell(int spellId)
{
	if (!RetroEventsArmed()) return false;
	switch (static_cast<SpellID>(spellId)) {
	case SpellID::Firebolt:
	case SpellID::Lightning:
	case SpellID::Flash:
	case SpellID::FireWall:
	case SpellID::ManaShield:
	case SpellID::Fireball:
	case SpellID::FlameWave:
	case SpellID::Nova:
	case SpellID::Inferno:
	case SpellID::ChargedBolt:
	case SpellID::HolyBolt:
		return true;
	default:
		return false;
	}
}

bool RetroEventsRefusesSpell(int spellId)
{
	if (!RetroEventsArmed()) return false;
	return !GetSpellData(static_cast<SpellID>(spellId)).isAllowedInTown() && !RetroEventsAllowsSpell(spellId);
}

bool RetroEventsAllowsDeath()
{
	return E.spawned && TownLoaded();
}

bool RetroEventsMayStep(const Monster &monster, Point to)
{
	if (!E.spawned || !TownLoaded()) return true;
	const int id = static_cast<int>(&monster - Monsters);
	if (!IsOurs(id)) return true;
	return InZone(to) || !InZone(monster.position.tile);
}

void RetroEventsAim(Monster &monster)
{
	if (!E.spawned || !TownLoaded()) return;
	const int id = static_cast<int>(&monster - Monsters);
	EventMonster *m = Tracked(id);
	if (m == nullptr) return;
	if (m->fade > 0) {
		monster.activeForTicks = 0; // it fades where it stands
		return;
	}
	monster.activeForTicks = UINT8_MAX;
	const uint32_t now = SDL_GetTicks();
	const Player &hero = *MyPlayer;
	const bool heroUp = hero._pHitPoints > 0 && hero.isOnActiveLevel();
	if (m->role == Role::Demon) {
		if (heroUp && DemonEngaged(now)) {
			monster.position.last = hero.position.future; // he fights the hero (the town is never "visible")
			return;
		}
		if (E.targetCow < 0) E.targetCow = ChooseCow(monster.position.tile);
		if (E.targetCow < 0) return;
		const Point tile = NearestCowTile(E.targetCow, monster.position.tile);
		monster.enemyPosition = tile;
		monster.position.last = tile;
		return;
	}
	// The servants harass the hero once he is near (or in the zone), else they keep with the demon.
	if (heroUp && (InZone(hero.position.tile) || monster.position.tile.WalkingDistance(hero.position.tile) <= 10)) {
		monster.position.last = hero.position.future;
		return;
	}
	const EventMonster *demon = Demon();
	if (demon != nullptr && !demon->dead && demon->id >= 0) {
		monster.enemyPosition = Monsters[demon->id].position.tile;
		monster.position.last = monster.enemyPosition;
	}
}

bool RetroEventsNoLoot(const Monster &monster)
{
	return E.spawned && TownLoaded() && IsOurs(static_cast<int>(&monster - Monsters));
}

bool RetroEventsDrawMonster(const Surface &out, Point position, const Monster &monster)
{
	if (!TownLoaded()) return false;
	const int id = static_cast<int>(&monster - Monsters);
	if (!IsOurs(id)) return false;
	const ClxSprite sprite = monster.animInfo.currentSprite();
	const EventMonster *m = Tracked(id);
	if (m != nullptr && m->fade > 0) {
		ClxDrawTRN(out, position, sprite, LightTables[std::min<int>(m->fade, static_cast<int>(LightTables.size()) - 1)].data());
		return true;
	}
	if (monster.isUnique() && monster.uniqueMonsterTRN != nullptr) {
		ClxDrawTRN(out, position, sprite, monster.uniqueMonsterTRN.get());
		return true;
	}
	if (const uint8_t *day = VillageDayTrn(); day != nullptr) {
		ClxDrawTRN(out, position, sprite, day);
		return true;
	}
	ClxDraw(out, position, sprite);
	return true;
}

std::string RetroEventsMonsterName(int monsterId)
{
	const EventMonster *m = Tracked(monsterId);
	if (m == nullptr || !TownLoaded() || m->role != Role::Demon) return {};
	return T("evt02_demon");
}

void RetroEventsDraw(const Surface &out)
{
	if (!E.occ || E.phase != Phase::Active || !E.inTown || MyPlayer == nullptr) return;
	const int w = 230;
	const int x = (out.w() - w) / 2;
	const int y = 50;
	const int rows = E.presenceMs < PresenceMs && !E.struck ? 4 : 3;
	DrawHalfTransparentRectTo(out, x, y, w, 8 + rows * 13);
	DrawLine(out, T("evt02_title"), x, y + 4, w, UiFlags::ColorOrange);
	// The cows: one mark a life point (3 a cow), grey when lost.
	const std::string cows = fmt::format(fmt::runtime(T("evt02_cows")), CowsAlive(), E.cowsAtStart);
	DrawLine(out, cows, x, y + 17, w / 2, UiFlags::ColorWhite);
	int bx = x + w / 2 + 6;
	for (const Cow &cow : E.cows) {
		for (int p = 0; p < CowHitPoints; ++p) {
			const uint8_t color = cow.hp > p ? PAL16_ORANGE + 6 : PAL16_BEIGE + 12;
			FillRect(out, bx, y + 20, 8, 6, color);
			bx += 10;
		}
		bx += 6;
	}
	const int64_t leftS = std::max<int64_t>(0, (E.occ->endGameMs - VillageGameMs()) / VillageClockScale() / 1000);
	DrawLine(out, fmt::format(fmt::runtime(T("evt_time")), leftS / 60, leftS % 60), x, y + 30, w, UiFlags::ColorWhite);
	if (rows == 4)
		DrawLine(out, fmt::format(fmt::runtime(T("evt_presence")), E.presenceMs / 1000), x, y + 43, w, UiFlags::ColorWhitegold);
}

} // namespace devilution
