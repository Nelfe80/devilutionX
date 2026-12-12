// NelfePlay (10/12) : expedition SOLO sans relance de RetroArch. Modified from upstream DevilutionX: see docs/NELFEPLAY.md.
#include "platform/libretro/retro_expedition.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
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
#include "platform/libretro/retro_json.hpp"
#include "platform/libretro/retro_party_codec.h"
#include "platform/libretro/retro_quetes.h"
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
	std::map<std::string, std::string> haven; // (12/12) quetes du havre : id -> etape (compte, a rendre, rendue)
	uint64_t at = 0;
};

// (12/12, ecran de fin d'expedition) L'etape d'une quete du havre, pour voir celles qui ont avance pendant l'expedition.
std::string HavenStep(const RetroQuetesJournalLine &line)
{
	return line.progress + (line.toReturn ? "|R" : "") + (line.done ? "|D" : "");
}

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
	std::vector<std::string> uniques; // (12/12) uniques tues pendant l'expedition, dans l'ordre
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
	for (const RetroQuetesJournalLine &line : RetroQuetesJournal())
		if (!line.id.empty()) s.haven[line.id] = HavenStep(line);
	return s;
}

// (12/12) Les uniques qui meurent sous les yeux du heros (mode Death le temps de leur chute), une fois chacun.
void NoteUniqueDeaths(std::vector<std::string> &uniques)
{
	for (size_t i = 0; i < ActiveMonsterCount; i++) {
		const Monster &monster = Monsters[ActiveMonsters[i]];
		if (!monster.isUnique() || (monster.mode != MonsterMode::Death && monster.hitPoints > 0)) continue;
		const std::string name(monster.name());
		if (name.empty() || std::find(uniques.begin(), uniques.end(), name) != uniques.end()) continue;
		uniques.push_back(name);
		RetroCoreLogInfo("Expedition: unique " + name + " slain.");
	}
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
		shown.curs = item._iCurs; // l'icone de l'inventaire (ecran de fin, 12/12)
		recap.items.push_back(shown);
	};
	for (const Item &item : player.InvBody) consider(item);
	for (int i = 0; i < player._pNumInv; i++) consider(player.InvList[i]);
	for (const Item &item : player.SpdList) consider(item);
	if (!player.HoldItem.isEmpty()) consider(player.HoldItem);
}

// (12/12) Objets du recapitulatif en JSON : nom, qualite et icone (`curs`, item_cursor_graphic de l'inventaire).
std::string ItemsJson(const std::vector<RetroRecapItem> &items)
{
	static constexpr const char *Qualities[] = { "normal", "magic", "unique" };
	std::string json = "[";
	for (size_t i = 0; i < items.size(); i++) {
		if (i > 0) json += ',';
		json += "{\"name\":" + party::JsonText(items[i].name) + ",\"quality\":\"" + Qualities[std::clamp(items[i].quality, 0, 2)] + "\"";
		if (items[i].curs >= 0) json += ",\"curs\":" + std::to_string(items[i].curs);
		json += "}";
	}
	return json + "]";
}

std::string UniquesJson(const std::vector<std::string> &uniques)
{
	std::string json = "\"uniques\":[";
	for (size_t i = 0; i < uniques.size(); i++) json += (i > 0 ? "," : "") + party::JsonText(uniques[i]);
	return json + "]";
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
	// (12/12) Quetes du havre qui ont avance pendant l'expedition (monstres, objets, a rendre) : titre, genre, etape.
	for (const RetroQuetesJournalLine &line : RetroQuetesJournal()) {
		if (line.id.empty() || line.done) continue;
		const auto was = E.before.haven.find(line.id);
		if (was != E.before.haven.end() && was->second == HavenStep(line)) continue;
		if (was == E.before.haven.end() && !line.toReturn && line.progress.empty()) continue;
		RetroRecapQuest quest;
		quest.label = line.title;
		quest.kind = static_cast<int>(line.kind);
		quest.state = line.toReturn ? "return" : "progress";
		quest.progress = line.progress;
		r.quests.push_back(quest);
	}
	r.uniques = E.uniques;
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
	E.uniques.clear();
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
	NoteUniqueDeaths(E.uniques);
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
	json += ",\"items\":" + ItemsJson(r.items) + ",\"items_more\":" + std::to_string(r.itemsMore) + ",\"quests\":[";
	for (size_t i = 0; i < r.quests.size(); i++) {
		if (i > 0) json += ',';
		json += "{";
		if (!r.quests[i].label.empty()) json += "\"label\":" + party::JsonText(r.quests[i].label) + ",";
		if (!r.quests[i].labelKey.empty()) json += "\"label_key\":" + party::JsonText(r.quests[i].labelKey) + ",";
		if (r.quests[i].kind >= 0) json += "\"kind\":" + std::to_string(r.quests[i].kind) + ",";
		if (!r.quests[i].progress.empty()) json += "\"progress\":" + party::JsonText(r.quests[i].progress) + ",";
		if (!r.quests[i].reward.empty()) json += "\"reward\":" + party::JsonText(r.quests[i].reward) + ",";
		json += "\"state\":" + party::JsonText(r.quests[i].state) + "}";
	}
	json += "]," + UniquesJson(r.uniques);
	if (!r.questTitle.empty()) {
		json += ",\"quest_title\":" + party::JsonText(r.questTitle) + ",\"quest_kind\":" + std::to_string(r.questKind);
		if (!r.giver.empty()) json += ",\"giver\":" + party::JsonText(r.giver);
		if (!r.note.empty()) json += ",\"note\":" + party::JsonText(r.note);
	}
	json += "}";
	return json;
}

namespace {
struct AdventureSolo {
	bool begun = false;
	int deepest = 0;
	Snapshot before;
	std::vector<std::string> uniques; // (12/12) uniques tues, publies dans hero.json (`uniques`)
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
	if (A.begun) NoteUniqueDeaths(A.uniques);
}

std::string RetroExpeditionAdventureJson()
{
	if (!A.begun || MyPlayer == nullptr) return {};
	RetroRecap r;
	NewItems(A.before, r);
	int kills = 0;
	for (const int count : MonsterKillCounts) kills += count;
	std::string json = ",\"kills\":" + std::to_string(std::max(0, kills - A.before.kills)) + ",\"items_new\":" + ItemsJson(r.items) + "," + UniquesJson(A.uniques);
	json += ",\"items_more\":" + std::to_string(r.itemsMore) + ",\"deepest\":" + std::to_string(A.deepest)
	    + ",\"level_before\":" + std::to_string(A.before.level) + ",\"experience_before\":" + std::to_string(A.before.xp)
	    + ",\"gold_before\":" + std::to_string(A.before.gold);
	return json;
}

// ---------------------------------------------------------------- lecture de recap.json (12/12, sortie de retro_havre_ui.cpp)
// Deux formes (ETUDE.md, contrat v1) : celle de l'API (before/after/gained/depth/items_new, champs inconnus = null) et
// celle du coeur (hero.level_before..., items, deepest). Un champ absent ou null ne s'affiche pas. En plus depuis le 12/12
// (facultatifs, ignores par un coeur plus ancien) : `curs` d'un objet, `uniques`, `kind`/`progress`/`reward` d'une quete.
bool RetroRecapParse(const haven_json::JsonValue &root, RetroRecap &r)
{
	using haven_json::JsonValue;
	using haven_json::NumberOr;
	using haven_json::TextOr;
	const auto int64Or = [](const JsonValue &object, const char *key, int64_t fallback) {
		const JsonValue *value = object.Get(key);
		return value != nullptr && value->kind == JsonValue::Number ? static_cast<int64_t>(value->number) : fallback;
	};
	r = {};
	r.id = TextOr(root, "id");
	if (r.id.empty() && (root.Get("session") != nullptr || root.Get("t") != nullptr)) r.id = "api-" + TextOr(root, "session") + "-" + TextOr(root, "t");
	if (r.id.empty()) return false;
	r.source = TextOr(root, "source");
	if (r.source.empty()) r.source = "api";
	r.end = TextOr(root, "end");
	if (r.end.empty()) r.end = "group_return";
	r.door = TextOr(root, "door");
	r.startLevel = NumberOr(root, "start_level", 0);
	r.deepest = NumberOr(root, "deepest", NumberOr(root, "depth", 0));
	r.durationS = NumberOr(root, "duration_s", -1);
	r.kills = NumberOr(root, "kills", -1);
	const Player *hero = MyPlayer;
	const int heroLevel = hero != nullptr ? hero->getCharacterLevel() : 0;
	const int64_t heroXp = hero != nullptr ? static_cast<int64_t>(hero->_pExperience) : 0;
	const int64_t heroGold = hero != nullptr ? static_cast<int64_t>(hero->_pGold) : 0;
	r.levelBefore = r.levelAfter = heroLevel;
	r.xpBefore = r.xpAfter = heroXp;
	r.goldBefore = r.goldAfter = heroGold;
	if (const JsonValue *before = root.Get("before"); before != nullptr && before->kind == JsonValue::Object) {
		// Forme de l'API : apres = `after`, sinon le heros charge (celui qui vient d'etre depose).
		const JsonValue *after = root.Get("after");
		const bool hasAfter = after != nullptr && after->kind == JsonValue::Object;
		r.levelAfter = hasAfter ? NumberOr(*after, "level", heroLevel) : heroLevel;
		r.xpAfter = hasAfter ? int64Or(*after, "experience", heroXp) : heroXp;
		r.goldAfter = hasAfter ? int64Or(*after, "gold", heroGold) : heroGold;
		r.levelBefore = NumberOr(*before, "level", r.levelAfter);
		r.xpBefore = int64Or(*before, "experience", r.xpAfter);
		r.goldBefore = int64Or(*before, "gold", r.goldAfter);
	} else if (const JsonValue *own = root.Get("hero"); own != nullptr && own->kind == JsonValue::Object && own->Get("level_before") != nullptr) {
		r.levelBefore = NumberOr(*own, "level_before", heroLevel);
		r.levelAfter = NumberOr(*own, "level_after", r.levelBefore);
		r.xpBefore = int64Or(*own, "xp_before", heroXp);
		r.xpAfter = int64Or(*own, "xp_after", r.xpBefore);
		r.goldBefore = int64Or(*own, "gold_before", heroGold);
		r.goldAfter = int64Or(*own, "gold_after", r.goldBefore);
	}
	const JsonValue *items = root.Get("items_new");
	if (items == nullptr || items->kind != JsonValue::Array) items = root.Get("items");
	if (items != nullptr && items->kind == JsonValue::Array) {
		for (const JsonValue &item : items->items) {
			if (r.items.size() >= 8) {
				r.itemsMore++;
				continue;
			}
			if (item.kind == JsonValue::String) {
				r.items.push_back({ item.text, 0, -1 });
			} else if (item.kind == JsonValue::Object) {
				const std::string quality = TextOr(item, "quality");
				r.items.push_back({ TextOr(item, "name"), quality == "unique" ? 2 : quality == "magic" ? 1 : 0, NumberOr(item, "curs", -1) });
			}
		}
	}
	r.itemsMore += NumberOr(root, "items_more", 0);
	auto addQuest = [&](const JsonValue &quest, const char *state) {
		if (r.quests.size() >= 8) return;
		if (quest.kind == JsonValue::String && !quest.text.empty()) {
			// Cle de l'API (« lazarus », « fleshdoom ») : traduite par l'ecran ; quetes de l'histoire.
			RetroRecapQuest q;
			q.labelKey = quest.text;
			q.state = state;
			q.kind = 0;
			r.quests.push_back(q);
		} else if (quest.kind == JsonValue::Object) {
			const std::string own = TextOr(quest, "state");
			RetroRecapQuest q;
			q.label = TextOr(quest, "label");
			q.labelKey = TextOr(quest, "label_key");
			q.state = own.empty() ? state : own;
			q.kind = NumberOr(quest, "kind", -1);
			q.progress = TextOr(quest, "progress");
			q.reward = TextOr(quest, "reward");
			r.quests.push_back(q);
		}
	};
	if (const JsonValue *quests = root.Get("quests"); quests != nullptr) {
		if (quests->kind == JsonValue::Array) {
			for (const JsonValue &quest : quests->items) addQuest(quest, "done");
		} else if (quests->kind == JsonValue::Object) {
			if (const JsonValue *done = quests->Get("completed"); done != nullptr && done->kind == JsonValue::Array)
				for (const JsonValue &quest : done->items) addQuest(quest, "done");
			if (const JsonValue *started = quests->Get("started"); started != nullptr && started->kind == JsonValue::Array)
				for (const JsonValue &quest : started->items) addQuest(quest, "active");
		}
	}
	if (const JsonValue *uniques = root.Get("uniques"); uniques != nullptr && uniques->kind == JsonValue::Array)
		for (const JsonValue &name : uniques->items)
			if (name.kind == JsonValue::String && !name.text.empty() && r.uniques.size() < 12) r.uniques.push_back(name.text);
	r.questTitle = TextOr(root, "quest_title");
	r.questKind = NumberOr(root, "quest_kind", -1);
	r.giver = TextOr(root, "giver");
	r.note = TextOr(root, "note");
	return true;
}

} // namespace devilution
