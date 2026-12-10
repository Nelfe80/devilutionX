// NelfePlay (10/12) : expedition SOLO sans relance de RetroArch. Modified from upstream DevilutionX: see docs/NELFEPLAY.md.
#include "platform/libretro/retro_expedition.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <tuple>

#include <SDL.h>

#include "diablo.h"
#include "diablo_msg.hpp"
#include "items.h"
#include "levels/gendung.h"
#include "monster.h"
#include "portal.h"
#include "player.h"
#include "quests.h"
#include "platform/libretro/retro_frontend.h"
#include "platform/libretro/retro_haven.h"
#include "platform/libretro/retro_havre_ui.h"
#include "platform/libretro/retro_party_codec.h"
#include "utils/language.h"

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

using ItemKey = std::tuple<int, uint32_t, uint16_t>; // IDidx, graine, creation : un objet precis

struct Snapshot {
	int level = 0;
	int64_t xp = 0;
	int64_t gold = 0;
	int kills = 0;
	std::set<ItemKey> items;
	std::array<int, MAXQUESTS> quests {};
	uint64_t at = 0;
};

struct ExpeditionState {
	int seq = 0;            // expeditions de la seance (1, 2...)
	bool departing = false; // la porte est franchie, le niveau se charge
	bool underway = false;  // le heros est dans le donjon
	std::string door;
	int startLevel = 0;
	int deepest = 0;
	int lastLevel = -1;
	bool fell = false;
	Snapshot before;
	uint64_t startedAt = 0;
};

ExpeditionState E;

uint64_t EpochMs()
{
	return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
	    std::chrono::system_clock::now().time_since_epoch())
	                                 .count());
}

bool WriteAtomic(const std::filesystem::path &path, const std::string &text)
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

void AddItem(std::set<ItemKey> &set, const Item &item)
{
	if (item.isEmpty() || item._itype == ItemType::Gold) return;
	set.emplace(static_cast<int>(item.IDidx), item._iSeed, item._iCreateInfo);
}

Snapshot Take()
{
	Snapshot s;
	s.at = EpochMs();
	if (MyPlayer == nullptr) return s;
	const Player &player = *MyPlayer;
	s.level = player.getCharacterLevel();
	s.xp = player._pExperience;
	s.gold = player._pGold;
	for (const int count : MonsterKillCounts) s.kills += count;
	for (const Item &item : player.InvBody) AddItem(s.items, item);
	for (int i = 0; i < player._pNumInv; i++) AddItem(s.items, player.InvList[i]);
	for (const Item &item : player.SpdList) AddItem(s.items, item);
	if (!player.HoldItem.isEmpty()) AddItem(s.items, player.HoldItem);
	for (int i = 0; i < MAXQUESTS; i++) s.quests[i] = static_cast<int>(Quests[i]._qactive);
	return s;
}

void NewItems(const Snapshot &before, RetroRecap &recap)
{
	if (MyPlayer == nullptr) return;
	const Player &player = *MyPlayer;
	std::set<ItemKey> listed;
	auto consider = [&](const Item &item) {
		if (item.isEmpty() || item._itype == ItemType::Gold) return;
		const ItemKey key { static_cast<int>(item.IDidx), item._iSeed, item._iCreateInfo };
		if (before.items.count(key) != 0 || !listed.insert(key).second) return;
		if (recap.items.size() >= 8) {
			recap.itemsMore++;
			return;
		}
		RetroRecapItem shown;
		shown.name = std::string(item.getName().str());
		shown.quality = item._iMagical == ITEM_QUALITY_UNIQUE ? 2 : item._iMagical == ITEM_QUALITY_MAGIC ? 1 : 0;
		recap.items.push_back(shown);
	};
	for (const Item &item : player.InvBody) consider(item);
	for (int i = 0; i < player._pNumInv; i++) consider(player.InvList[i]);
	for (const Item &item : player.SpdList) consider(item);
	if (!player.HoldItem.isEmpty()) consider(player.HoldItem);
}

RetroRecap MakeRecap(const char *end)
{
	const Snapshot after = Take();
	RetroRecap r;
	r.id = "exp-" + std::to_string(E.startedAt) + "-" + std::to_string(E.seq);
	r.source = "core";
	r.end = end;
	r.door = E.door;
	r.startLevel = E.startLevel;
	r.deepest = E.deepest;
	r.levelBefore = E.before.level;
	r.levelAfter = after.level;
	r.xpBefore = E.before.xp;
	r.xpAfter = after.xp;
	r.goldBefore = E.before.gold;
	r.goldAfter = after.gold;
	r.kills = std::max(0, after.kills - E.before.kills);
	r.durationS = static_cast<int>((after.at - E.startedAt) / 1000);
	NewItems(E.before, r);
	for (int i = 0; i < MAXQUESTS; i++) {
		const int was = E.before.quests[i], now = after.quests[i];
		if (was == now) continue;
		const char *state = now == QUEST_DONE ? "done" : now == QUEST_ACTIVE && (was == QUEST_INIT || was == QUEST_NOTAVAIL) ? "active" : nullptr;
		if (state == nullptr || QuestsData[i]._qlstr == nullptr) continue;
		RetroRecapQuest quest;
		quest.label = std::string(_(QuestsData[i]._qlstr));
		quest.state = state;
		r.quests.push_back(quest);
	}
	return r;
}

void WriteExpedition(const char *state, const RetroRecap *recap = nullptr)
{
	const auto root = RetroHavenFolder();
	if (root.empty()) return;
	std::string json = "{\"v\":1,\"t\":" + std::to_string(EpochMs()) + ",\"seq\":" + std::to_string(E.seq) + ",\"state\":\"" + state
	    + "\",\"door\":" + party::JsonText(E.door) + ",\"start_level\":" + std::to_string(E.startLevel)
	    + ",\"level\":" + std::to_string(E.underway && !setlevel ? static_cast<int>(currlevel) : 0) + ",\"deepest\":" + std::to_string(E.deepest)
	    + ",\"started_t\":" + std::to_string(E.startedAt);
	if (recap != nullptr) json += ",\"recap\":" + RetroRecapJson(*recap);
	json += "}\n";
	WriteAtomic(root / "expedition.json", json);
}

std::string DoorOf(int firstLevel)
{
	return "portal_" + std::to_string(firstLevel <= 1 ? 1 : firstLevel);
}

// La profondeur atteinte, gardee par l'API au maximum (state.out.json, cle `profondeur`, 0..16).
void NoteDepth(int level)
{
	if (level <= 0 || level > 16) return;
	const int known = std::atoi(RetroHavenStateValue("profondeur").c_str());
	if (level > known) RetroHavenSetState("profondeur", std::to_string(level));
}

void Begin(const std::string &door, int firstLevel)
{
	E.seq++;
	E.door = door;
	E.startLevel = firstLevel;
	E.deepest = 0;
	E.lastLevel = -1;
	E.fell = false;
	E.before = Take();
	E.startedAt = E.before.at;
}

} // namespace

bool RetroExpeditionInPlace()
{
	if (!RetroHavenActive() || gbIsMultiplayer || MyPlayer == nullptr) return false;
	if (RetroHavenIniValue("expedition") != "inplace") return false;
	// Un groupe de plusieurs heros part ensemble (party_cmd, relance du netplay) ; un groupe d'un seul est une expedition solo.
	return RetroHavenUiPartySize() <= 1;
}

bool RetroExpeditionStart(int firstLevel, const char *door)
{
	if (!RetroExpeditionInPlace() || E.departing || E.underway) return false;
	Player &player = *MyPlayer;
	const int level = firstLevel <= 1 ? 1 : firstLevel;
	Begin(door != nullptr ? door : DoorOf(level), level);
	E.departing = true;
	WriteExpedition("descending");
	RetroCoreLogInfo("Expedition: " + E.door + " in place, down to level " + std::to_string(level) + " (no relaunch).");
	// Comme les escaliers et les raccourcis de la ville : l'etage 1 par la descente, 5, 9 et 13 par le raccourci.
	if (level == 1)
		StartNewLvl(player, WM_DIABNEXTLVL, 1);
	else
		StartNewLvl(player, WM_DIABTOWNWARP, level);
	return true;
}

bool RetroExpeditionUnderway()
{
	return E.underway || E.departing;
}

void RetroExpeditionInDungeon()
{
	if (MyPlayer == nullptr) return;
	if (!E.underway) {
		if (!E.departing) {
			// Arrivee sans la porte : le portail de ville repris depuis le havre (redescente).
			if (RetroHavenIniValue("expedition") != "inplace") return;
			Begin("town_portal", setlevel ? 0 : static_cast<int>(currlevel));
		}
		E.departing = false;
		E.underway = true;
		RetroCoreLogInfo("Expedition: hero in the dungeon, level " + std::to_string(static_cast<int>(currlevel)) + (setlevel ? " (set level)" : "") + ".");
	}
	const int level = setlevel ? -1 : static_cast<int>(currlevel);
	if (level != E.lastLevel) {
		E.lastLevel = level;
		if (level > E.deepest) {
			E.deepest = level;
			NoteDepth(level);
		}
		WriteExpedition("underway");
	}
}

void RetroExpeditionBackInHaven()
{
	if (!E.underway) {
		E.departing = false;
		return;
	}
	const char *end = E.fell ? "death" : "town_portal";
	if (!E.fell && MyPlayer != nullptr && E.lastLevel == 1 && !Portals[MyPlayerId].open) end = "stairs";
	const RetroRecap recap = MakeRecap(end);
	E.underway = false;
	E.departing = false;
	E.fell = false;
	WriteExpedition("returned", &recap);
	RetroCoreLogInfo("Expedition: back in the haven (" + recap.end + "), deepest level " + std::to_string(recap.deepest) + ", "
	    + std::to_string(recap.kills) + " kills, level " + std::to_string(recap.levelBefore) + " -> " + std::to_string(recap.levelAfter) + ".");
	RetroHavenUiShowRecap(recap);
}

void RetroExpeditionFell()
{
	if (E.underway) E.fell = true;
}

void RetroExpeditionGameEnded()
{
	if (!E.underway && !E.departing) return;
	const RetroRecap recap = MakeRecap("quit");
	E.underway = E.departing = false;
	WriteExpedition("abandoned", &recap);
	RetroCoreLogInfo("Expedition: the game ends during the expedition.");
}

std::string RetroRecapJson(const RetroRecap &r)
{
	std::string json = "{\"v\":1,\"id\":" + party::JsonText(r.id) + ",\"t\":" + std::to_string(EpochMs()) + ",\"source\":" + party::JsonText(r.source)
	    + ",\"end\":" + party::JsonText(r.end) + ",\"door\":" + party::JsonText(r.door) + ",\"start_level\":" + std::to_string(r.startLevel)
	    + ",\"deepest\":" + std::to_string(r.deepest);
	if (r.durationS >= 0) json += ",\"duration_s\":" + std::to_string(r.durationS);
	json += ",\"hero\":{\"level_before\":" + std::to_string(r.levelBefore) + ",\"level_after\":" + std::to_string(r.levelAfter)
	    + ",\"xp_before\":" + std::to_string(r.xpBefore) + ",\"xp_after\":" + std::to_string(r.xpAfter)
	    + ",\"gold_before\":" + std::to_string(r.goldBefore) + ",\"gold_after\":" + std::to_string(r.goldAfter) + "}";
	if (r.kills >= 0) json += ",\"kills\":" + std::to_string(r.kills);
	static constexpr const char *Qualities[] = { "normal", "magic", "unique" };
	json += ",\"items\":[";
	for (size_t i = 0; i < r.items.size(); i++) {
		if (i > 0) json += ',';
		json += "{\"name\":" + party::JsonText(r.items[i].name) + ",\"quality\":\"" + Qualities[std::clamp(r.items[i].quality, 0, 2)] + "\"}";
	}
	json += "],\"items_more\":" + std::to_string(r.itemsMore) + ",\"quests\":[";
	for (size_t i = 0; i < r.quests.size(); i++) {
		if (i > 0) json += ',';
		json += "{";
		if (!r.quests[i].label.empty()) json += "\"label\":" + party::JsonText(r.quests[i].label) + ",";
		if (!r.quests[i].labelKey.empty()) json += "\"label_key\":" + party::JsonText(r.quests[i].labelKey) + ",";
		json += "\"state\":" + party::JsonText(r.quests[i].state) + "}";
	}
	json += "]}";
	return json;
}

namespace {
struct AdventureSolo {
	bool begun = false;
	int deepest = 0;
	Snapshot before;
};
AdventureSolo A;
} // namespace

void RetroExpeditionAdventureBegin()
{
	A = {};
	A.begun = true;
	A.before = Take();
}

void RetroExpeditionAdventureLevel(int level)
{
	if (A.begun && level > A.deepest) A.deepest = level;
}

std::string RetroExpeditionAdventureJson()
{
	if (!A.begun || MyPlayer == nullptr) return {};
	RetroRecap r;
	NewItems(A.before, r);
	int kills = 0;
	for (const int count : MonsterKillCounts) kills += count;
	static constexpr const char *Qualities[] = { "normal", "magic", "unique" };
	std::string json = ",\"kills\":" + std::to_string(std::max(0, kills - A.before.kills)) + ",\"items_new\":[";
	for (size_t i = 0; i < r.items.size(); i++) {
		if (i > 0) json += ',';
		json += "{\"name\":" + party::JsonText(r.items[i].name) + ",\"quality\":\"" + Qualities[std::clamp(r.items[i].quality, 0, 2)] + "\"}";
	}
	json += "],\"items_more\":" + std::to_string(r.itemsMore) + ",\"deepest\":" + std::to_string(A.deepest)
	    + ",\"level_before\":" + std::to_string(A.before.level) + ",\"experience_before\":" + std::to_string(A.before.xp)
	    + ",\"gold_before\":" + std::to_string(A.before.gold);
	return json;
}

} // namespace devilution
