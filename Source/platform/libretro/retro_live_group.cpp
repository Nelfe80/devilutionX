// NelfePlay (11/12) : groupe du havre parti en expedition SANS relancer RetroArch. Modified from upstream DevilutionX: see
// docs/NELFEPLAY.md.
//
// Le havre est une partie SOLO du moteur. Quand le lanceur (l'API) ecrit haven/live_order.json "join" et que RetroArch a
// allume le netplay a chaud (hote : NETPLAY_HOST ; membre : NETPLAY_CONNECT), le cœur quitte la partie du havre (heros
// exporte), joue l'expedition en partie MULTIJOUEUR dans le meme processus (entree automatique du groupe, heros personnel
// = celui du havre, etage de depart de la porte), puis revient au havre SOLO avec le heros de l'expedition. Le reseau est
// porte par le module generique nelfeplay_netplay_live (C, sans dependance au moteur).
#include "platform/libretro/retro_live_group.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>
#include <system_error>

#include <SDL.h>

#include "DiabloUI/diabloui.h"
#include "diablo.h"
#include "dvlnet/retro_provider.h"
#include "gamemenu.h"
#include "gmenu.h"
#include "multi.h"
#include "pfile.h"
#include "player.h"
#include "plrmsg.h"
#include "levels/gendung.h"
#include "menu.h"
#include "platform/libretro/retro_havre_ui.h"
#include "platform/libretro/nelfeplay_netplay_live.h"
#include "platform/libretro/retro_checkpoint.h"
#include "platform/libretro/retro_checkpoint_store.h"
#include "platform/libretro/retro_frontend.h"
#include "platform/libretro/retro_haven.h"
#include "platform/libretro/retro_json.hpp"
#include "platform/libretro/retro_party.h"
#include "platform/libretro/retro_party_codec.h"
#include "utils/paths.h"

namespace devilution {
namespace {

using haven_json::JsonReader;
using haven_json::JsonValue;
using haven_json::NumberOr;
using haven_json::TextOr;

enum class Stage {
	Solo,      // haven game, no order
	Waiting,   // order "join" read, waiting for the RetroArch session
	Switching, // the haven game is ending for the group game
	Group,     // in the group game (lobby, then the game)
	Returning  // the group game is ending, back to the haven
};

struct Order {
	int rev = 0;
	std::string action; // join | leave
	std::string id;     // expedition id (same on every borne of the group)
	std::string role;   // host | client (checked against RetroArch, informative)
	int players = 2;
	int seat = 1;
	std::string owner;
	int startLevel = 0;
	std::string difficulty = "normal";
};

struct LiveState {
	bool haven = false;
	std::filesystem::path save;     // devilutionx-nelfeplay/diablo
	std::filesystem::path havenDir; // save/haven
	std::vector<std::string> content;
	Stage stage = Stage::Solo;
	Order order;      // last order read
	int handledRev = 0;
	std::filesystem::file_time_type orderTime {};
	uintmax_t orderSize = 0;
	uint32_t lastOrderCheck = 0;
	uint32_t waitingSince = 0;
	uint32_t lastStatus = 0;
	bool groupPlayed = false;
	std::filesystem::path expedition; // save/haven/live/<id>
	std::filesystem::path leaveHero;  // haven export when leaving
	std::filesystem::path returnHero; // archive the haven installs on return
	std::string heroClass;
	std::string returnWhy;     // why this borne leaves the group game itself: order, menu, menu_end_all, order_lobby
	uint32_t sessionLostAt = 0; // the RetroArch session stopped during the group game (host gone)
	uint32_t groupSince = 0;    // the group game runs (first iteration)
	bool deadHinted = false;    // the "wait for a resurrection" hint was shown for this death
	std::string notice;         // text key shown once the haven runs again
	uint32_t noticeAt = 0;
} L;

// Longest wait of a member whose host is gone: the native timeout drops a silent host after 20 s; past 30 s the member
// leaves the group game whatever happens (user, 11/12: "30 s, then back alone with his gains").
constexpr uint32_t HostLostWaitMs = 30000;

const char *StageName(Stage stage)
{
	switch (stage) {
	case Stage::Solo: return "solo";
	case Stage::Waiting: return "waiting";
	case Stage::Switching: return "switching";
	case Stage::Group: return "group";
	case Stage::Returning: return "returning";
	}
	return "solo";
}

uint64_t EpochMs()
{
	return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count());
}

void SetStage(Stage stage, const std::string &why = {})
{
	if (L.stage != stage) RetroCoreLogInfo(std::string("Live: ") + StageName(L.stage) + " -> " + StageName(stage) + (why.empty() ? "" : " (" + why + ")"));
	L.stage = stage;
	npl_set_phase(StageName(stage));
	npl_set_detail(("id=" + L.order.id + (why.empty() ? "" : ";" + why)).c_str());
}

std::string SafeId(const std::string &id)
{
	std::string out;
	for (char c : id)
		if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-' || c == '_') out += c;
	return out.substr(0, 48);
}

// haven/live_order.json, re-read when its date or size changes (twice a second at most).
void ReadOrder(uint32_t now)
{
	if (now - L.lastOrderCheck < 500) return;
	L.lastOrderCheck = now;
	const auto path = L.havenDir / "live_order.json";
	std::error_code error;
	const auto time = std::filesystem::last_write_time(path, error);
	if (error) return;
	const auto size = std::filesystem::file_size(path, error);
	if (error || (time == L.orderTime && size == L.orderSize)) return;
	try {
		const auto bytes = checkpoint::ReadFile(path, 16 * 1024);
		const std::string text(bytes.begin(), bytes.end());
		JsonValue root;
		JsonReader reader(text);
		if (!reader.Parse(root) || root.kind != JsonValue::Object) return; // half written: next time
		L.orderTime = time;
		L.orderSize = size;
		Order order;
		order.rev = NumberOr(root, "rev", 0);
		order.action = TextOr(root, "action");
		order.id = SafeId(TextOr(root, "id"));
		order.role = TextOr(root, "role");
		order.players = std::clamp(NumberOr(root, "players", 2), 1, 4);
		order.seat = std::clamp(NumberOr(root, "seat", 1), 1, 4);
		order.owner = TextOr(root, "owner");
		if (const JsonValue *game = root.Get("game"); game != nullptr && game->kind == JsonValue::Object) {
			order.startLevel = NumberOr(*game, "start_level", 0);
			const std::string difficulty = TextOr(*game, "difficulty");
			if (!difficulty.empty()) order.difficulty = difficulty;
		}
		if (order.rev <= L.handledRev) return;
		L.order = order;
		RetroCoreLogInfo("Live: order rev " + std::to_string(order.rev) + " " + order.action + " id " + order.id);
	} catch (const std::exception &e) {
		RetroCoreLogInfo(std::string("Live: live_order.json unreadable: ") + e.what());
	}
}

std::string IniValue(const std::filesystem::path &ini, const std::string &key)
{
	try {
		std::error_code error;
		if (!std::filesystem::is_regular_file(ini, error)) return {};
		const auto bytes = checkpoint::ReadFile(ini, 8192);
		const std::string text(bytes.begin(), bytes.end());
		size_t start = 0;
		while (start < text.size()) {
			size_t end = text.find('\n', start);
			if (end == std::string::npos) end = text.size();
			std::string line = text.substr(start, end - start);
			while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
			if (line.rfind(key + "=", 0) == 0) return line.substr(key.size() + 1);
			start = end + 1;
		}
	} catch (const std::exception &) {
	}
	return {};
}

void WriteText(const std::filesystem::path &path, const std::string &text)
{
	checkpoint::AtomicWrite(path, checkpoint::Bytes(text.begin(), text.end()));
}

// Haven game: the order is "join" and RetroArch runs a session: the haven game ends for the group game.
void LeaveHaven()
{
	const std::string id = L.order.id.empty() ? "group" : L.order.id;
	L.expedition = L.havenDir / "live" / id;
	std::error_code error;
	// One expedition folder at a time: the former ones are of no use any more.
	for (const auto &entry : std::filesystem::directory_iterator(L.havenDir / "live", error))
		if (entry.is_directory(error) && entry.path() != L.expedition) std::filesystem::remove_all(entry.path(), error);
	std::filesystem::create_directories(L.expedition / "adventure" / "heroes", error);
	L.heroClass = party::ClassName(static_cast<uint8_t>(MyPlayer->_pClass));
	const std::string exported = RetroHavenLeaveForGroup();
	if (exported.empty()) throw std::runtime_error("the haven hero could not be exported");
	L.leaveHero = L.havenDir / "live" / "leave.in";
	std::filesystem::copy_file(exported, L.leaveHero, std::filesystem::copy_options::overwrite_existing);
	std::filesystem::copy_file(exported, L.expedition / "adventure" / "heroes" / (L.heroClass + ".in"), std::filesystem::copy_options::overwrite_existing);
	L.returnHero = L.leaveHero; // nothing played yet: the haven hero comes back as it left
	const auto ini = L.havenDir / "player.ini";
	std::string owner = L.order.owner.empty() ? IniValue(ini, "id") : L.order.owner;
	std::string name = IniValue(ini, "name");
	if (name.empty()) name = MyPlayer->_pName;
	if (owner.empty()) owner = name;
	std::string text = "id=" + owner + "\nname=" + name + "\nseat=" + std::to_string(L.order.seat) + "\nhero_class=" + L.heroClass + "\n";
	if (L.order.startLevel > 0) text += "start_level=" + std::to_string(L.order.startLevel) + "\n";
	WriteText(L.expedition / "adventure" / "player.ini", text);
	L.groupPlayed = false;
	SetStage(Stage::Switching, npl_role() == NPL_ROLE_HOST ? "host" : "client");
	gamemenu_quit_game(false); // ends the haven game loop (gbRunGame = false, gbRunGameResult = false)
}

} // namespace

void RetroLiveGroupConfigure(const std::string &savePath, const std::vector<std::string> &contentFiles, bool haven)
{
	L = LiveState {};
	L.haven = haven;
	L.save = std::filesystem::u8path(savePath);
	L.havenDir = L.save / "haven";
	L.content = contentFiles;
	if (!haven) return;
	std::error_code error;
	// An order or a status of an earlier session never starts anything.
	for (const char *stale : { "live_order.json", "live_status.json" })
		std::filesystem::remove(L.havenDir / stale, error);
	std::filesystem::create_directories(L.havenDir / "live", error);
	npl_set_phase("solo");
}

namespace {

// Events of the session (journal), live_status.json (250 ms at most, 2 s at least) and the order of the launcher.
void Pump(uint32_t now)
{
	npl_event event;
	while (npl_next_event(&event)) {
		static const char *const Names[] = { "none", "started", "stopped", "peer joined", "peer left" };
		RetroCoreLogInfo(std::string("Live: netplay ") + Names[event.type >= 0 && event.type <= 4 ? event.type : 0] + " (client "
		    + std::to_string(event.client_id) + ", session " + std::to_string(event.session) + ", role " + std::to_string(npl_role()) + ")");
		if (event.type == NPL_EVENT_STOPPED && L.stage == Stage::Group && L.returnWhy.empty() && L.sessionLostAt == 0)
			L.sessionLostAt = std::max<uint32_t>(1, now);
	}
	if (now - L.lastStatus >= 250) {
		L.lastStatus = now;
		npl_write_status((L.havenDir / "live_status.json").string().c_str(), EpochMs(), 2000);
	}
	ReadOrder(now);
}

// This borne leaves the group game itself (order of the launcher, menu). A dead hero gets up first, with full life and
// mana as when it falls in the haven (retro_haven.cpp, "wakes up in the tavern"): the haven never receives a corpse, and
// a fall costs nothing (RetroLiveGroupDeathKeepsAll).
void LeaveGroupGame(const std::string &why)
{
	if (L.stage != Stage::Group) return;
	L.returnWhy = why;
	if (MyPlayer != nullptr && (MyPlayerIsDead || MyPlayer->_pHitPoints <= 0)) {
		MyPlayerIsDead = false;
		SetPlayerHitPoints(*MyPlayer, MyPlayer->_pMaxHP);
		MyPlayer->_pMana = MyPlayer->_pMaxMana;
		MyPlayer->_pManaBase = MyPlayer->_pMaxManaBase;
		MyPlayer->_pInvincible = false;
		RetroCoreLogInfo("Live: the fallen hero gets up to go home");
	}
	SetStage(Stage::Returning, why);
	gamemenu_quit_game(false);
}

// Bench only (environment NELFEPLAY_LIVE_ESSAI, never set by RetroArch nor the launcher): "mort:<expedition id>" kills the
// hero of this borne 15 s after that group game started, to prove the native death and the return of a fallen member.
void TestHook(uint32_t now)
{
	static const char *test = SDL_getenv("NELFEPLAY_LIVE_ESSAI"); // the OS environment (the CRT copy may predate it)
	if (test == nullptr || std::string(test) != "mort:" + L.order.id || L.groupSince == 0 || now - L.groupSince < 15000) return;
	if (MyPlayer == nullptr || MyPlayerIsDead || MyPlayer->_pmode == PM_DEATH || leveltype == DTYPE_TOWN) return;
	static uint32_t killedForGroup = 0;
	if (killedForGroup == L.groupSince) return;
	killedForGroup = L.groupSince;
	RetroCoreLogInfo("Live: bench hook, the hero falls");
	SyncPlrKill(*MyPlayer, DeathReason::MonsterOrTrap);
}

} // namespace

bool RetroLiveGroupLobbyTick()
{
	if (!L.haven || L.stage != Stage::Group) return false;
	Pump(SDL_GetTicks());
	// "leave" while the group is still gathering (nobody came, the player gave up): the lobby ends, the haven comes back.
	if (L.order.rev > L.handledRev && L.order.action == "leave") {
		L.handledRev = L.order.rev;
		L.returnWhy = "order_lobby";
		SetStage(Stage::Returning, "order_lobby");
		return true;
	}
	return false;
}

void RetroLiveGroupUpdate()
{
	if (!L.haven) return;
	const uint32_t now = SDL_GetTicks();
	Pump(now);
	if (!gbRunGame || MyPlayer == nullptr) return;
	try {
		if (!gbIsMultiplayer && RetroHavenActive()) {
			// Back from a group: why, once the haven shows again.
			if (!L.notice.empty() && now >= L.noticeAt) {
				EventPlrMsg(RetroHavenUiText(L.notice), UiFlags::ColorWhitegold);
				L.notice.clear();
			}
			if (L.order.rev > L.handledRev && L.order.action == "join") {
				if (L.stage == Stage::Solo) {
					L.waitingSince = now;
					SetStage(Stage::Waiting);
				}
				if (npl_role() != NPL_ROLE_OFF) {
					L.handledRev = L.order.rev;
					LeaveHaven();
				} else if (now - L.waitingSince > 90000) {
					L.handledRev = L.order.rev;
					SetStage(Stage::Solo, "no_netplay_session");
				}
			}
			return;
		}
		if (gbIsMultiplayer && L.stage == Stage::Group) {
			L.groupPlayed = true;
			if (L.groupSince == 0) L.groupSince = now;
			if (L.order.rev > L.handledRev && L.order.action == "leave") {
				L.handledRev = L.order.rev;
				LeaveGroupGame("order");
				return;
			}
			// Host gone (RetroArch session stopped): the native layer ends the game at once; never wait past 30 s.
			if (L.sessionLostAt != 0 && now - L.sessionLostAt > HostLostWaitMs) {
				RetroCoreLogInfo("Live: the host is gone for 30 s, back to the haven alone");
				gamemenu_quit_game(false);
				return;
			}
			// Native multiplayer death: the hero waits for a Resurrection; Return to Haven (menu) is open at any time.
			if (MyPlayerIsDead && !L.deadHinted) {
				L.deadHinted = true;
				EventPlrMsg(RetroHavenUiText("live_dead"), UiFlags::ColorWhitegold);
			} else if (!MyPlayerIsDead) {
				L.deadHinted = false;
			}
			TestHook(now);
		}
	} catch (const RetroCoreShutdown &) {
		throw;
	} catch (const std::exception &e) {
		RetroCoreLogInfo(std::string("Live: ") + e.what());
		SetStage(Stage::Solo, "error");
	}
}

namespace {

void MenuReturn(bool /*bActivate*/);
void MenuEndForAll(bool /*bActivate*/);
void MenuCancel(bool /*bActivate*/);
void MenuOptions(bool bActivate) { gamemenu_options(bActivate); }

// Labels in the language of the game (table of retro_havre_ui.cpp), kept alive for the menu (pointers).
std::string LabelOptions, LabelReturn, LabelEndAll, LabelCancel;

TMenuItem GroupMenu[] = {
	{ GMENU_ENABLED, nullptr, &MenuOptions },
	{ GMENU_ENABLED, nullptr, &MenuReturn },
	{ GMENU_ENABLED, nullptr, nullptr },
};
TMenuItem ConfirmMenu[] = {
	{ GMENU_ENABLED, nullptr, &MenuEndForAll },
	{ GMENU_ENABLED, nullptr, &MenuCancel },
	{ GMENU_ENABLED, nullptr, nullptr },
};

void SetLabels()
{
	LabelOptions = "Options"; // native label, translated by the engine (gettext) like the other menus
	LabelReturn = RetroHavenUiText("live_menu_return");
	LabelEndAll = RetroHavenUiText("live_menu_end_all");
	LabelCancel = RetroHavenUiText("live_menu_cancel");
	GroupMenu[0].pszStr = LabelOptions.c_str();
	GroupMenu[1].pszStr = LabelReturn.c_str();
	ConfirmMenu[0].pszStr = LabelEndAll.c_str();
	ConfirmMenu[1].pszStr = LabelCancel.c_str();
}

void MenuReturn(bool /*bActivate*/)
{
	if (npl_role() == NPL_ROLE_HOST) {
		// The leader's return ends the expedition of the whole party (user, 11/12): said, then confirmed.
		EventPlrMsg(RetroHavenUiText("live_end_all_warning"), UiFlags::ColorWhitegold);
		gmenu_set_items(ConfirmMenu, nullptr);
		return;
	}
	gamemenu_off();
	LeaveGroupGame("menu");
}

void MenuEndForAll(bool /*bActivate*/)
{
	gamemenu_off();
	LeaveGroupGame("menu_end_all");
}

void MenuCancel(bool /*bActivate*/)
{
	gamemenu_off();
}

} // namespace

bool RetroLiveGroupMenu()
{
	if (!L.haven || !gbIsMultiplayer || L.stage != Stage::Group) return false;
	SetLabels();
	gmenu_set_items(GroupMenu, nullptr);
	return true;
}

bool RetroLiveGroupRunPending()
{
	if (!L.haven || L.stage != Stage::Switching) return false;
	// The haven game ended for the group game: the same engine plays a multiplayer game. Native saves of the group
	// (multi_N.sv), checkpoints and the adventure folder live in the expedition folder, never with the haven's.
	const std::string expedition = L.expedition.string();
	paths::SetPrefPath(expedition);
	RetroCheckpointConfigure(expedition, L.content);
	RetroPartyConfig config;
	config.autoEntry = true;
	config.adventure = true; // personal hero (hero_class=) and start level (start_level=)
	config.expectedPlayers = static_cast<uint8_t>(L.order.players);
	config.seat = static_cast<uint8_t>(L.order.seat);
	config.difficulty = static_cast<uint8_t>(L.order.difficulty == "hell" ? 2 : L.order.difficulty == "nightmare" ? 1 : 0);
	RetroPartyConfigure(expedition, config);
	L.returnWhy.clear();
	L.sessionLostAt = 0;
	L.groupSince = 0;
	L.deadHinted = false;
	SetStage(Stage::Group, npl_role() == NPL_ROLE_HOST ? "host" : "client");
	UiInitialize();
	gbIsMultiplayer = true;
	StartGame(true, false); // lobby of the group, then the group game, until it ends
	// Back from the group: the hero this borne played comes home (native multiplayer save written at the end of the game).
	if (L.groupPlayed) {
		std::error_code error;
		const std::filesystem::path played = std::filesystem::u8path(pfile_libretro_hero_path(gSaveNumber));
		if (std::filesystem::is_regular_file(played, error)) {
			L.returnHero = L.havenDir / "live" / "return.in";
			std::filesystem::copy_file(played, L.returnHero, std::filesystem::copy_options::overwrite_existing, error);
			if (error) L.returnHero = L.leaveHero;
		}
	}
	RetroCoreLogInfo("Live: group game over (" + std::string(L.groupPlayed ? "played" : "not played") + "), back to the haven with "
	    + L.returnHero.filename().string());
	RetroPartyDisable();
	paths::SetPrefPath(RetroHavenNativePath());
	RetroCheckpointConfigure(L.save.string(), L.content);
	RetroHavenBackFromGroup();
	// Why the group game ended for this borne (free text of "detail", contract unchanged): itself (order, menu, the
	// leader's end for all), the leader who left the game (ended_by_host), or the RetroArch session lost (host_lost).
	std::string why = L.returnWhy;
	if (why.empty()) {
		const int end = net::RetroNetLastEnd();
		why = end == 1 ? "ended_by_host" : (end == 2 || end == 3 || L.sessionLostAt != 0) ? "host_lost" : "group_ended";
	}
	L.notice = why == "menu" ? "live_back_menu"
	    : why == "menu_end_all" ? "live_back_end"
	    : why == "ended_by_host" ? "live_back_ended"
	    : why == "host_lost" ? "live_back_lost"
	    : why == "group_ended" || why == "order" ? "live_back_end"
	                         : "";
	if (!L.groupPlayed) L.notice.clear();
	L.noticeAt = SDL_GetTicks() + 2500; // once the haven shows again
	RetroCoreLogInfo("Live: back to the haven, reason " + why);
	SetStage(Stage::Solo, std::string(L.groupPlayed ? "returned" : "not_played") + ";reason=" + why);
	L.returnWhy.clear();
	L.sessionLostAt = 0;
	UiInitialize();
	return true;
}

bool RetroLiveGroupDeathKeepsAll()
{
	return L.haven && gbIsMultiplayer && (L.stage == Stage::Group || L.stage == Stage::Returning);
}

std::string RetroLiveGroupReturnHero()
{
	std::error_code error;
	if (L.returnHero.empty() || !std::filesystem::is_regular_file(L.returnHero, error)) return {};
	return L.returnHero.string();
}

} // namespace devilution
