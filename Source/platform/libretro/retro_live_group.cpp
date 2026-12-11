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
#include "gamemenu.h"
#include "multi.h"
#include "pfile.h"
#include "player.h"
#include "levels/gendung.h"
#include "menu.h"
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
} L;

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
	}
	if (now - L.lastStatus >= 250) {
		L.lastStatus = now;
		npl_write_status((L.havenDir / "live_status.json").string().c_str(), EpochMs(), 2000);
	}
	ReadOrder(now);
}

} // namespace

bool RetroLiveGroupLobbyTick()
{
	if (!L.haven || L.stage != Stage::Group) return false;
	Pump(SDL_GetTicks());
	// "leave" while the group is still gathering (nobody came, the player gave up): the lobby ends, the haven comes back.
	if (L.order.rev > L.handledRev && L.order.action == "leave") {
		L.handledRev = L.order.rev;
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
			if (L.order.rev > L.handledRev && L.order.action == "leave") {
				L.handledRev = L.order.rev;
				SetStage(Stage::Returning, "order");
				gamemenu_quit_game(false);
			}
		}
	} catch (const RetroCoreShutdown &) {
		throw;
	} catch (const std::exception &e) {
		RetroCoreLogInfo(std::string("Live: ") + e.what());
		SetStage(Stage::Solo, "error");
	}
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
	SetStage(Stage::Solo, L.groupPlayed ? "returned" : "not_played");
	UiInitialize();
	return true;
}

std::string RetroLiveGroupReturnHero()
{
	std::error_code error;
	if (L.returnHero.empty() || !std::filesystem::is_regular_file(L.returnHero, error)) return {};
	return L.returnHero.string();
}

} // namespace devilution
