// NelfePlay libretro adaptation. Modified from upstream DevilutionX.
// See docs/NELFEPLAY.md and LICENSE.md.
#include "platform/libretro/retro_party.h"
#include "platform/libretro/retro_live_group.h"
#include "platform/libretro/retro_checkpoint.h"
#include "platform/libretro/retro_checkpoint_store.h"
#include "platform/libretro/retro_party_codec.h"
#include "platform/libretro/retro_frontend.h"
#include "platform/libretro/retro_haven.h"
#include "platform/libretro/retro_expedition.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <stdexcept>
#include <vector>

#include <SDL.h>

#include "DiabloUI/diabloui.h"
#include "diablo.h"
#include "interfac.h"
#include "levels/gendung.h"
#include "menu.h"
#include "msg.h"
#include "dvlnet/retro_netpacket.h"
#include "multi.h"
#include "pfile.h"
#include "player.h"
#include "storm/storm_net.hpp"

namespace devilution {
namespace {
using namespace checkpoint;
using namespace party;

// RetroArch 1.22 sizes each netplay socket buffer for a core with the
// MUST_INITIALIZE serialization quirk to NETPLAY_MAX_STALL_FRAMES * 16 bytes
// (960). A Netpacket command larger than that buffer is never parsed and stalls
// the whole connection, native turns included. Keep every party packet small.
constexpr size_t ChunkBytes = 640;
constexpr size_t WindowBytes = 8 * ChunkBytes;
constexpr uint32_t PeriodicMs = 5 * 60 * 1000;
constexpr uint32_t LevelSaveMs = 2 * 60 * 1000;
constexpr uint32_t FirstSaveMs = 10 * 1000;
constexpr uint32_t RetryMs = 20 * 1000;

// Name records shared with the party messages.
void PutName(Writer &w, const std::string &name)
{
	std::array<uint8_t, 32> fixed {};
	std::memcpy(fixed.data(), name.data(), std::min<size_t>(31, name.size()));
	w.Array(fixed);
}
void PutOwner(Writer &w, const std::string &owner)
{
	const auto size = std::min<size_t>(owner.size(), MaxOwner);
	w.U8(static_cast<uint8_t>(size));
	w.Raw(owner.data(), size);
}
std::string GetOwner(Reader &r)
{
	const uint8_t size = r.U8();
	if (size > MaxOwner) throw std::runtime_error("Invalid party identity.");
	std::string owner(size, '\0');
	r.Raw(owner.data(), size);
	return owner;
}
std::string GetName(Reader &r)
{
	const auto fixed = r.Array<32>();
	if (fixed[31] != 0) throw std::runtime_error("Invalid party hero name.");
	return std::string(reinterpret_cast<const char *>(fixed.data()));
}

// ---------------------------------------------------------------------------
// Party messages and chunked transfers
// ---------------------------------------------------------------------------
enum class Msg : uint8_t { Hello = 1,
	Plan,
	Chunk,
	Ack,
	Ready,
	Go,
	Part,
	Refuse,
	Bundle,
	Lobby }; // nelfeplay.7: host -> guests, setup state, cursor and ready count

Bytes PartyMessage(Msg type)
{
	Writer w;
	w.Raw("NPP1", 4);
	w.U8(static_cast<uint8_t>(type));
	return w.data;
}

struct Outgoing {
	uint16_t client = 0;
	uint32_t id = 0;
	Bytes header;
	Bytes data;
	size_t sent = 0, acked = 0;
	uint32_t progressTick = 0;
	uint32_t started = 0;
	bool background = false; // shared group file: a few chunks per game frame only
};
struct Incoming {
	uint16_t client = 0;
	uint32_t id = 0;
	Msg kind = Msg::Plan;
	Digest sha {};
	Bytes data;
	size_t expected = 0;
	Id checkpoint {};
	uint8_t slot = 0;
	bool resume = false;
	bool complete = false;
	uint32_t started = 0;
	uint32_t generation = 0;
};

struct GuestInfo {
	uint16_t client = 0;
	uint8_t seat = 1;
	int heroClass = -1;
	std::string name;
	std::string owner;
	std::string takesOver;
	std::string branch;
	bool seatFromLauncher = false;
	// NelfePlay heroes this player brings (Hello, nelfeplay heroes): the class
	// it wants (-1 none) and, per class, the print of its personal hero.
	int forcedClass = -1;
	std::vector<std::pair<uint8_t, Digest>> offers;
	uint8_t startLevel = 0; // start_level= of this player (the haven's portal may be any player's)
	uint8_t slot = 0;
	bool assigned = false;
	bool ready = false;
	uint32_t arrival = 0;
};

enum class PartyPhaseKind : uint32_t { Off = 0,
	Lobby,
	Transfer,
	Joining,
	Playing,
	Resuming,
	Error };

// A personal NelfePlay hero given by the launcher (adventure/heroes/<class>.in).
struct HeroOffer {
	uint8_t heroClass = 0;
	std::filesystem::path path;
	std::string name;
	Digest print {}; // persistent content, position excluded
	std::string sha;  // SHA-256 of the file
};

struct PartyState {
	RetroPartyConfig config;
	std::filesystem::path save;
	std::filesystem::path adventure;
	std::filesystem::path checkpoints;
	std::atomic<uint32_t> phase { 0 };
	std::atomic<uint32_t> generation { 0 };
	std::atomic<uint32_t> resumeKind { 0 }; // 0 new party, 1 exact world, 2 heroes only
	std::atomic<uint32_t> saves { 0 };
	bool consumed = false;
	bool disabled = false;
	bool heroChosen = false;
	bool host = false;
	uint32_t nextBlob = 1;
	std::deque<Outgoing> outgoing;
	std::map<std::pair<uint16_t, uint32_t>, Incoming> incoming;
	std::map<uint16_t, GuestInfo> guests;
	std::optional<Bundle> bundle; // last bundle known to the host
	// Host plan
	bool planExact = false;
	uint8_t planMask = 1;
	uint8_t hostSlot = 0;
	GameSettings planGame;
	bool planHasGame = false;
	// Guest lobby
	bool goReceived = false;
	bool readySent = false;
	uint8_t assignedSlot = 0;
	uint8_t planHostSlot = 0;
	// Shared group file (guests)
	uint32_t bundlesReceived = 0;
	std::string receivedSha;
	uint32_t receivedMs = 0;
	// Lobby screens and the host's setup (nelfeplay.7)
	bool lobbyActive = false;      // between RetroPartyPrepare and the end of the lobby
	bool pumping = false;          // PartyPump re-entrance guard
	uint8_t lobbyTarget = 2;       // host: players awaited in the lobby
	uint32_t lobbyStart = 0;
	uint8_t hostSetup = 0;         // host: 0 setting up, 1 choosing its hero, 2 done (guests choose)
	int hostFocus = -1;            // host: class under the cursor of its class list
	uint32_t lobbySentAt = 0;
	std::array<uint8_t, 4> lobbySent { 0xFF, 0xFF, 0xFF, 0xFF };
	uint8_t seenSetup = 0;         // guest: the host's setup state
	int seenFocus = -1;            // guest: the class under the host's cursor
	uint8_t seenReady = 0, seenExpected = 0;
	std::optional<Bytes> pendingPlan; // guest: verified plan, installed once the host is done
	uint8_t pendingSlot = 0;
	// Host: expected players from adventure/roster.json (0 = option)
	uint8_t rosterOccupied = 0;
	bool rosterFork = false;
	// In game
	uint32_t gameStart = 0;
	uint32_t lastSave = 0;
	uint32_t lastAttempt = 0;
	bool resumePending = false;
	uint32_t resumeAttempts = 0;
	uint32_t observedCheckpointGeneration = 0;
	bool autoRequestInFlight = false;
	bool levelChanged = false;
	std::array<int, 4> lastLevels { -1, -1, -1, -1 };
	bool requestPending = false;
	uint32_t requestAttempts = 0;
	std::string requestResult = "none";
	std::filesystem::file_time_type handledRequest {};
	std::string lastReason = "start";
	std::string lastError;
	// Host collection of the parts of one committed checkpoint
	std::optional<Id> collecting;
	std::map<uint8_t, SeatPart> parts;
	uint32_t collectStart = 0;
	// NelfePlay heroes and start level
	bool offersLoaded = false;
	std::vector<HeroOffer> offers;
	std::string heroSource; // personal, same, adventure, new
	std::string heroSha;    // SHA-256 of the personal hero file used (personal, same)
	uint8_t planStartLevel = 0; // host decides, sent with the plan; 0 = town
	bool startWarpDone = false;
	uint32_t startWarpSeen = 0;
} P;

uint32_t PartyNow() { return SDL_GetTicks(); }

void PartyNote(const std::string &text) { RetroCoreNotify(text); }

net::RetroNetTransport &Transport() { return net::RetroNetBridge(); }

bool SendParty(uint16_t client, const Bytes &bytes)
{
	return Transport().QueueParty(Transport().State().generation, client, bytes);
}

void StartTransfer(uint16_t client, Msg header, Bytes data, const std::function<void(Writer &)> &extra, bool background = false)
{
	Outgoing out;
	out.client = client;
	out.id = P.nextBlob++;
	out.progressTick = PartyNow();
	out.started = PartyNow();
	out.background = background;
	Writer w;
	w.data = PartyMessage(header);
	w.U32(out.id);
	w.U32(static_cast<uint32_t>(data.size()));
	w.Array(Hash(data));
	if (extra) extra(w);
	out.data = std::move(data);
	out.header = w.data;
	SendParty(client, w.data);
	RetroCoreLogInfo("party: sending " + std::to_string(static_cast<int>(header)) + " #" + std::to_string(out.id) + " (" + std::to_string(out.data.size()) + " bytes) to client " + std::to_string(client));
	P.outgoing.push_back(std::move(out));
}

// Background transfers (the shared group file) send at most this many chunks
// per game frame, all clients together, so the game's own packets keep
// priority in RetroArch's 960-byte netplay buffer.
constexpr unsigned BackgroundChunksPerPump = 2;

void PumpOutgoing()
{
	unsigned backgroundBudget = BackgroundChunksPerPump;
	for (auto it = P.outgoing.begin(); it != P.outgoing.end();) {
		auto &out = *it;
		const auto peers = Transport().Peers();
		const bool alive = Transport().State().client == 0 ? std::find(peers.begin(), peers.end(), out.client) != peers.end() : Transport().State().active;
		if (!alive || out.acked >= out.data.size()) {
			if (alive && out.background)
				RetroCoreLogInfo("party: group file sent to client " + std::to_string(out.client) + " (" + std::to_string(out.data.size()) + " bytes in "
				    + std::to_string(PartyNow() - out.started) + " ms)");
			it = P.outgoing.erase(it);
			continue;
		}
		if (PartyNow() - out.progressTick > 3000) {
			out.sent = out.acked; // lost to backpressure: resend from the acknowledged offset
			out.progressTick = PartyNow();
			if (out.acked == 0) SendParty(out.client, out.header); // the receiver ignores a repeated header
		}
		while (out.sent < out.data.size() && out.sent - out.acked < WindowBytes && (!out.background || backgroundBudget != 0)) {
			if (out.background) --backgroundBudget;
			const size_t count = std::min(ChunkBytes, out.data.size() - out.sent);
			Writer w;
			w.data = PartyMessage(Msg::Chunk);
			w.U32(out.id);
			w.U32(static_cast<uint32_t>(out.sent));
			w.Raw(out.data.data() + out.sent, count);
			if (!SendParty(out.client, w.data)) break;
			out.sent += count;
		}
		++it;
	}
}


// ---------------------------------------------------------------------------
// Local files
// ---------------------------------------------------------------------------
std::filesystem::path BundlePath() { return P.adventure / "group.npa"; }
std::filesystem::path StatusPath() { return P.adventure / "status.json"; }
std::filesystem::path RequestPath() { return P.adventure / "save.request"; }

void WriteStatus()
{
	if (!P.config.adventure) return;
	try {
		std::string json = "{\n  \"format\": 1,\n  \"core\": \"1.6.0-dev-nelfeplay.9\",\n";
		json += "  \"role\": " + JsonText(P.host ? "host" : "guest") + ",\n";
		json += "  \"seat\": " + std::to_string(P.config.seat) + ",\n";
		json += "  \"player\": " + JsonText(P.config.owner) + ",\n";
		json += "  \"takes_over\": " + JsonText(P.config.takesOver) + ",\n";
		json += "  \"branch\": " + JsonText(P.config.branch) + ",\n";
		json += "  \"parent_branch\": " + JsonText(P.config.parentBranch) + ",\n";
		json += "  \"hero_source\": " + JsonText(P.heroSource) + ",\n";
		json += "  \"start_level\": " + std::to_string(P.planStartLevel) + ",\n";
		if (!P.host) {
			json += "  \"bundle_received\": " + std::to_string(P.bundlesReceived) + ",\n";
			json += "  \"bundle_sha256\": " + JsonText(P.receivedSha) + ",\n";
			json += "  \"bundle_receive_ms\": " + std::to_string(P.receivedMs) + ",\n";
		}
		json += "  \"phase\": " + std::to_string(P.phase.load()) + ",\n";
		json += "  \"resume\": " + JsonText(P.resumeKind == 1 ? "exact" : P.resumeKind == 2 ? "heroes" : "new") + ",\n";
		json += "  \"generation\": " + std::to_string(P.generation.load()) + ",\n";
		json += "  \"saves_this_session\": " + std::to_string(P.saves.load()) + ",\n";
		json += "  \"reason\": " + JsonText(P.lastReason) + ",\n";
		json += "  \"request\": " + JsonText(P.requestPending ? "pending" : P.requestResult) + ",\n";
		json += "  \"last_error\": " + JsonText(P.lastError) + ",\n";
		if (P.host && P.bundle) {
			std::error_code error;
			const auto size = std::filesystem::file_size(BundlePath(), error);
			if (!error) {
				json += "  \"bundle\": \"group.npa\",\n";
				json += "  \"bundle_size\": " + std::to_string(size) + ",\n";
				json += "  \"bundle_sha256\": " + JsonText(HexDigest(HashFile(BundlePath()))) + ",\n";
			}
			json += "  \"players\": " + std::to_string(P.bundle->hasWorld ? P.bundle->world.size() : 0) + ",\n";
			json += "  \"seats\": [";
			bool first = true;
			for (const auto &part : P.bundle->world) {
				const auto found = std::find_if(P.bundle->roster.begin(), P.bundle->roster.end(), [&](const RosterEntry &e) { return e.seat == part.seat; });
				json += first ? "\n" : ",\n";
				first = false;
				json += "    {\"seat\": " + std::to_string(part.seat) + ", \"slot\": " + std::to_string(part.slot) + ", \"player\": " + JsonText(part.owner) + ", \"heritage\": " + JsonText(part.heritage);
				if (found != P.bundle->roster.end())
					json += ", \"name\": " + JsonText(found->name) + ", \"class\": " + JsonText(ClassName(found->heroClass)) + ", \"level\": " + std::to_string(found->level);
				json += "}";
			}
			json += first ? "],\n" : "\n  ],\n";
			json += "  \"roster\": [";
			first = true;
			for (const auto &entry : P.bundle->roster) {
				json += first ? "\n" : ",\n";
				first = false;
				json += "    {\"seat\": " + std::to_string(entry.seat) + ", \"player\": " + JsonText(entry.owner) + ", \"heritage\": " + JsonText(entry.heritage) + ", \"name\": " + JsonText(entry.name) + ", \"class\": " + JsonText(ClassName(entry.heroClass)) + ", \"level\": " + std::to_string(entry.level) + "}";
			}
			json += first ? "],\n" : "\n  ],\n";
		}
		json += "  \"tick\": " + std::to_string(sgdwGameLoops) + "\n}\n";
		AtomicWrite(StatusPath(), Bytes(json.begin(), json.end()));
	} catch (const std::exception &) {
		// Status is informative only; never stop the game for it.
	}
}

std::optional<Bundle> ReadBundle()
{
	std::error_code error;
	if (!P.config.adventure || !std::filesystem::is_regular_file(BundlePath(), error)) return std::nullopt;
	try {
		return DecodeBundle(ReadFile(BundlePath(), MaxRaw));
	} catch (const std::exception &e) {
		P.lastError = std::string("group.npa refused: ") + e.what();
		PartyNote("NelfePlay: the saved party could not be read; starting a new party.");
		return std::nullopt;
	}
}

uint32_t FindHeroSlot(const std::string &name, int heroClass)
{
	for (uint32_t slot = 0; slot < MAX_CHARACTERS; ++slot) {
		std::string found;
		uint8_t cls = 0, level = 0;
		if (pfile_libretro_hero_identity(slot, found, cls, level) && found == name && (heroClass < 0 || cls == heroClass))
			return slot;
	}
	return MAX_CHARACTERS;
}

uint32_t FreeHeroSlot()
{
	for (uint32_t slot = 0; slot < MAX_CHARACTERS; ++slot) {
		std::error_code error;
		if (!std::filesystem::exists(std::filesystem::u8path(pfile_libretro_hero_path(slot)), error)) return slot;
	}
	return MAX_CHARACTERS;
}

// ---------------------------------------------------------------------------
// NelfePlay personal heroes (adventure/heroes/<class>.in, written by the
// launcher; the native multiplayer hero archive, the format of group.npa).
// A player plays HIS hero of the class he plays: the class of his hero in the
// adventure, the class chosen in game for a newcomer, or hero_class= when the
// launcher says which hero comes (the haven's portal). The exact world is
// kept only when every personal hero is the world's hero (same persistent
// content); otherwise a new game with today's heroes (no graft).
// ---------------------------------------------------------------------------
std::filesystem::path HeroesDirectory() { return P.adventure / "heroes"; }

std::optional<std::pair<uint8_t, Digest>> ArchivePrint(const std::filesystem::path &path, std::string *name = nullptr)
{
	std::string found;
	uint8_t heroClass = 0, level = 0;
	std::vector<uint8_t> persistent;
	if (!pfile_libretro_multiplayer_hero_info(path.string(), found, heroClass, level, persistent)) return std::nullopt;
	if (name != nullptr) *name = found;
	return std::make_pair(heroClass, Hash(persistent));
}

const HeroOffer *FindOffer(int heroClass)
{
	for (const auto &offer : P.offers)
		if (offer.heroClass == heroClass) return &offer;
	return nullptr;
}

void LoadOffers()
{
	if (P.offersLoaded) return;
	P.offersLoaded = true;
	P.offers.clear();
	if (!P.config.adventure || gbIsHellfire) {
		P.config.forcedClass = -1;
		return;
	}
	for (uint8_t heroClass = 0; heroClass < 3; ++heroClass) {
		const auto path = HeroesDirectory() / (std::string(ClassName(heroClass)) + ".in");
		std::error_code error;
		if (!std::filesystem::is_regular_file(path, error)) continue;
		try {
			HeroOffer offer;
			const auto print = ArchivePrint(path, &offer.name);
			if (!print || print->first != heroClass) {
				RetroCoreLogInfo("heroes: " + path.filename().string() + " refused (not a multiplayer hero of that class)");
				continue;
			}
			offer.heroClass = heroClass;
			offer.path = path;
			offer.print = print->second;
			offer.sha = HexDigest(Hash(ReadFile(path, 4 * 1024 * 1024)));
			RetroCoreLogInfo("heroes: personal " + std::string(ClassName(heroClass)) + " " + offer.name + " offered (" + offer.sha.substr(0, 8) + ")");
			P.offers.push_back(std::move(offer));
		} catch (const std::exception &e) {
			RetroCoreLogInfo("heroes: " + path.filename().string() + " refused: " + e.what());
		}
	}
	if (P.config.forcedClass >= 0 && FindOffer(P.config.forcedClass) == nullptr) {
		RetroCoreLogInfo("heroes: hero_class without its hero, ignored");
		P.config.forcedClass = -1;
	}
}

// Installs this player's personal hero of that class, if the launcher gave one.
bool InstallOffer(int heroClass)
{
	const HeroOffer *offer = FindOffer(heroClass);
	if (offer == nullptr) return false;
	const Bytes bytes = ReadFile(offer->path, 4 * 1024 * 1024);
	uint32_t slot = FindHeroSlot(offer->name, offer->heroClass);
	if (slot >= MAX_CHARACTERS) slot = FreeHeroSlot();
	if (slot >= MAX_CHARACTERS) throw std::runtime_error("No free hero slot for the NelfePlay hero.");
	AtomicWrite(std::filesystem::u8path(pfile_libretro_hero_path(slot)), bytes);
	std::string name;
	uint8_t cls = 0, level = 0;
	if (!pfile_libretro_hero_identity(slot, name, cls, level) || name != offer->name || cls != offer->heroClass)
		throw std::runtime_error("The NelfePlay hero could not be verified.");
	gSaveNumber = slot;
	P.heroChosen = true;
	P.heroSource = "personal";
	P.heroSha = offer->sha;
	RetroCoreLogInfo("heroes: personal hero " + name + " (" + ClassName(cls) + ", level " + std::to_string(level) + ") installed");
	return true;
}

// adventure/heroes/installed.json: which hero this player plays, for the launcher.
void WriteInstalledHero(bool exact)
{
	if (!P.config.adventure) return;
	try {
		std::string name;
		uint8_t cls = 0, level = 0;
		if (!pfile_libretro_hero_identity(gSaveNumber, name, cls, level)) return;
		std::error_code error;
		std::filesystem::create_directories(HeroesDirectory(), error);
		const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
		std::string json = "{\"t\":" + std::to_string(now) + ",\"source\":" + JsonText(P.heroSource.empty() ? "adventure" : P.heroSource)
		    + ",\"class\":\"" + ClassName(cls) + "\",\"name\":" + JsonText(name) + ",\"level\":" + std::to_string(level)
		    + ",\"sha256_in\":" + JsonText(P.heroSha) + ",\"exact\":" + (exact ? "true" : "false")
		    + ",\"start_level\":" + std::to_string(P.planStartLevel) + "}\n";
		AtomicWrite(HeroesDirectory() / "installed.json", Bytes(json.begin(), json.end()));
	} catch (const std::exception &) {
		// Informative for the launcher; never stops the party.
	}
}

// Install a roster hero as a native hero file and select it.
void InstallHero(const RosterEntry &entry)
{
	uint32_t slot = FindHeroSlot(entry.name, entry.heroClass);
	if (slot >= MAX_CHARACTERS) slot = FreeHeroSlot();
	if (slot >= MAX_CHARACTERS) throw std::runtime_error("No free hero slot in this adventure.");
	AtomicWrite(std::filesystem::u8path(pfile_libretro_hero_path(slot)), entry.hero);
	if (!entry.stash.empty()) AtomicWrite(std::filesystem::u8path(pfile_libretro_stash_path()), entry.stash);
	std::string name;
	uint8_t cls = 0, level = 0;
	if (!pfile_libretro_hero_identity(slot, name, cls, level) || name != entry.name || cls != entry.heroClass)
		throw std::runtime_error("The installed hero could not be verified.");
	gSaveNumber = slot;
	P.heroChosen = true;
}

// Select this player's own hero (by name), or create one.
void ChooseLocalHero()
{
	const std::string name = P.config.heroName.empty() ? "player" : P.config.heroName;
	uint32_t slot = FindHeroSlot(name, P.config.heroClass);
	if (slot < MAX_CHARACTERS) {
		// This player's hero kept in the adventure folder: his personal hero of that class comes instead.
		std::string found;
		uint8_t cls = 0, level = 0;
		if (pfile_libretro_hero_identity(slot, found, cls, level) && InstallOffer(cls)) return;
	}
	if (slot >= MAX_CHARACTERS) {
		HeroClass heroClass = HeroClass::Warrior;
		if (P.config.heroClass >= 0)
			heroClass = static_cast<HeroClass>(P.config.heroClass);
		else {
			PartyNote("Choose the class of your new hero.");
			RetroCoreSetBanner({}); // this player has the hand
			if (P.host) {
				// The guests mirror this list (Msg::Lobby) until the host is done.
				P.hostSetup = 1;
				P.hostFocus = static_cast<int>(HeroClass::Warrior);
			}
			heroClass = UiSelHeroClassDialog(pfile_ui_set_class_stats);
		}
		if (gbIsSpawn) heroClass = HeroClass::Warrior;
		// NelfePlay heroes: the chosen class brings the personal hero of that class.
		if (InstallOffer(static_cast<int>(heroClass))) return;
		slot = pfile_libretro_create_hero(name, heroClass);
		if (slot >= MAX_CHARACTERS) throw std::runtime_error("No free hero slot for a new hero.");
		P.heroSource = "new";
	}
	gSaveNumber = slot;
	P.heroChosen = true;
}

void WriteSeatCheckpoint(const Id &id, uint8_t slot, const Bytes &manifest, const Bytes &metadata, const Bytes &engine)
{
	const auto directory = SeatDirectory(P.checkpoints, id, slot);
	std::error_code error;
	if (std::filesystem::exists(directory / "manifest.bin", error)) {
		try {
			if (ReadFile(directory / "manifest.bin", 4096) == manifest && ReadFile(directory / "metadata.bin", 4096) == metadata && ReadFile(directory / "engine.bin") == engine)
				return;
		} catch (const std::exception &) {
		}
	}
	std::filesystem::remove_all(directory, error);
	std::filesystem::create_directories(directory);
	WriteFile(directory / "metadata.bin", metadata);
	WriteFile(directory / "engine.bin", engine);
	WriteFile(directory / "manifest.bin", manifest);
}

// A new game: the class this player plays (hero_class=, else his hero's class
// in the adventure) brings his personal hero of that class, if any.
bool InstallPersonalHero(const SeatPackage &package)
{
	if (package.resume) return false; // the exact world restores the world's hero (no graft)
	const int wanted = P.config.forcedClass >= 0 ? P.config.forcedClass : package.hero ? package.hero->heroClass : -1;
	return wanted >= 0 && InstallOffer(wanted);
}

void InstallPackage(const SeatPackage &package, uint8_t slot)
{
	LoadOffers();
	P.heroSource.clear();
	P.heroSha.clear();
	if (InstallPersonalHero(package)) {
	} else if (package.hero) {
		InstallHero(*package.hero);
		P.heroSource = "adventure";
		// The exact world kept the world's hero: the host checked it is this player's personal hero, unchanged.
		if (const HeroOffer *offer = package.resume ? FindOffer(package.hero->heroClass) : nullptr) {
			P.heroSource = "same";
			P.heroSha = offer->sha;
		}
	} else
		ChooseLocalHero();
	WriteInstalledHero(package.resume);
	if (package.resume) {
		WriteSeatCheckpoint(package.checkpoint, slot, package.manifest, package.metadata, package.engine);
		if (P.host) WriteLatest(P.checkpoints, slot, package.checkpoint); // the host coordinates from its own seat
	}
}

void Prune(const std::optional<Id> &keep)
{
	try {
		std::error_code error;
		std::vector<std::pair<std::filesystem::file_time_type, std::filesystem::path>> dirs;
		for (const auto &entry : std::filesystem::directory_iterator(P.checkpoints, error)) {
			const auto name = entry.path().filename().string();
			if (!entry.is_directory() || name.size() != 32) continue;
			if (keep && name == Hex(*keep)) continue;
			dirs.emplace_back(entry.last_write_time(), entry.path());
		}
		std::sort(dirs.begin(), dirs.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
		for (size_t i = 2; i < dirs.size(); ++i)
			std::filesystem::remove_all(dirs[i].second, error);
	} catch (const std::exception &) {
	}
}

bool PeerAlive(uint16_t client)
{
	const auto peers = Transport().Peers();
	return std::find(peers.begin(), peers.end(), client) != peers.end();
}

// ---------------------------------------------------------------------------
// Inbound party traffic (both roles, lobby and in game)
// ---------------------------------------------------------------------------
void OnComplete(Incoming &in);

void HandleParty(const net::RetroNetEvent &event)
{
	const Bytes &bytes = event.data;
	if (bytes.size() < 5 || std::memcmp(bytes.data(), "NPP1", 4) != 0) return;
	Reader r { bytes };
	r.offset = 5;
	const auto type = static_cast<Msg>(bytes[4]);
	const bool host = Transport().State().client == 0;
	switch (type) {
	case Msg::Hello: {
		if (!host || P.phase.load() != static_cast<uint32_t>(PartyPhaseKind::Lobby)) return;
		if (r.U8() != 3) return;
		GuestInfo info;
		info.client = event.client;
		info.seat = r.U8();
		const uint8_t cls = r.U8();
		info.heroClass = cls == 0xFF ? -1 : cls;
		info.name = RetroPartySanitizeName(GetName(r));
		info.owner = GetOwner(r);
		info.takesOver = GetOwner(r);
		info.branch = GetOwner(r);
		info.seatFromLauncher = r.U8() != 0;
		const auto content = r.Array<32>();
		if (content != RetroCheckpointContentHash()) {
			Writer w;
			w.data = PartyMessage(Msg::Refuse);
			const std::string text = "This borne loads a different DIABDAT.MPQ or mode than the host.";
			w.Raw(text.data(), text.size());
			SendParty(event.client, w.data);
			return;
		}
		// NelfePlay heroes (optional tail, ignored by older hosts): the class
		// the player wants, then the print of each personal hero it brings.
		if (r.offset < bytes.size()) {
			const uint8_t forced = r.U8();
			info.forcedClass = forced == 0xFF ? -1 : forced;
			const uint8_t count = r.U8();
			if (count > 6) return;
			for (uint8_t i = 0; i < count; ++i) {
				const uint8_t heroClass = r.U8();
				info.offers.emplace_back(heroClass, r.Array<32>());
			}
			info.startLevel = r.U8();
		}
		if (info.seat < 1 || info.seat > 4) info.seat = 4;
		const auto found = P.guests.find(event.client);
		info.arrival = found == P.guests.end() ? PartyNow() : found->second.arrival;
		P.guests[event.client] = info;
		return;
	}
	case Msg::Plan:
	case Msg::Bundle:
	case Msg::Part: {
		if ((type != Msg::Part) == host) return;
		Incoming in;
		in.client = event.client;
		in.kind = type;
		in.id = r.U32();
		in.expected = r.U32();
		in.sha = r.Array<32>();
		in.started = PartyNow();
		if (in.expected > MaxBlob) return;
		if (P.incoming.count({ event.client, in.id }) != 0) return; // repeated header
		if (type == Msg::Bundle) {
			in.generation = r.U32();
		} else if (type == Msg::Plan) {
			in.slot = r.U8();
			in.resume = r.U8() != 0;
			P.planHostSlot = r.U8();
			if (in.slot > 3 || P.planHostSlot > 3 || in.slot == P.planHostSlot) return;
			P.assignedSlot = in.slot;
			// Optional tail: the dungeon level a new game starts on (0 = town).
			P.planStartLevel = r.offset < bytes.size() ? r.U8() : 0;
		} else {
			in.checkpoint = r.Array<16>();
		}
		in.data.reserve(in.expected);
		P.incoming.emplace(std::make_pair(event.client, in.id), std::move(in));
		return;
	}
	case Msg::Chunk: {
		const uint32_t id = r.U32();
		const uint32_t offset = r.U32();
		auto found = P.incoming.find({ event.client, id });
		if (found == P.incoming.end()) return;
		auto &in = found->second;
		if (!in.complete && offset == in.data.size() && bytes.size() - r.offset <= in.expected - in.data.size())
			in.data.insert(in.data.end(), bytes.begin() + r.offset, bytes.end());
		Writer w;
		w.data = PartyMessage(Msg::Ack);
		w.U32(id);
		w.U32(static_cast<uint32_t>(in.data.size()));
		SendParty(event.client, w.data);
		if (!in.complete && in.data.size() == in.expected) {
			in.complete = true;
			OnComplete(in);
		}
		return;
	}
	case Msg::Ack: {
		const uint32_t id = r.U32();
		const uint32_t received = r.U32();
		for (auto &out : P.outgoing) {
			if (out.client == event.client && out.id == id && received > out.acked && received <= out.data.size()) {
				out.acked = received;
				out.sent = std::max(out.sent, out.acked);
				out.progressTick = PartyNow();
			}
		}
		return;
	}
	case Msg::Ready: {
		if (!host) return;
		const auto found = P.guests.find(event.client);
		if (found == P.guests.end()) return;
		if (r.U8() == 1) {
			found->second.ready = true;
		} else {
			P.lastError = "A player could not install the saved party: " + std::string(bytes.begin() + r.offset, bytes.end());
			PartyNote("NelfePlay: " + P.lastError);
		}
		return;
	}
	case Msg::Go:
		if (!host) P.goReceived = true;
		return;
	case Msg::Refuse:
		if (!host) {
			P.lastError = std::string(bytes.begin() + r.offset, bytes.end());
			PartyNote("NelfePlay: " + P.lastError);
			P.phase = static_cast<uint32_t>(PartyPhaseKind::Error);
		}
		return;
	case Msg::Lobby: {
		if (host || r.U8() != 1) return;
		const uint8_t setup = r.U8();
		const uint8_t focus = r.U8();
		const uint8_t ready = r.U8();
		const uint8_t expected = r.U8();
		if (setup > 2) return;
		P.seenSetup = setup;
		P.seenFocus = focus == 0xFF ? -1 : focus;
		P.seenReady = ready;
		P.seenExpected = expected;
		return;
	}
	}
}

// Host, nelfeplay.7: tell the guests where the host's setup is (and its cursor),
// on every change and four times a second (a lost or late state heals itself).
void HostLobbyTick()
{
	if (!P.host || !P.lobbyActive) return;
	uint8_t ready = P.hostSetup == 2 ? 1 : 0;
	uint8_t expected = 1;
	bool planned = false;
	for (const auto &[client, info] : P.guests) {
		if (!info.assigned) continue;
		planned = true;
		++expected;
		if (info.ready) ++ready;
	}
	if (!planned) {
		expected = P.lobbyTarget;
		ready = static_cast<uint8_t>(std::min<size_t>(P.guests.size() + 1, 4));
	}
	const std::array<uint8_t, 4> state { P.hostSetup, static_cast<uint8_t>(P.hostFocus < 0 ? 0xFF : P.hostFocus), ready, expected };
	if (state == P.lobbySent && PartyNow() - P.lobbySentAt < 250) return;
	Writer w;
	w.data = PartyMessage(Msg::Lobby);
	w.U8(1);
	for (const uint8_t value : state)
		w.U8(value);
	for (const auto &[client, info] : P.guests)
		if (PeerAlive(client)) SendParty(client, w.data);
	P.lobbySent = state;
	P.lobbySentAt = PartyNow();
}

void PumpIncoming()
{
	net::RetroNetEvent event;
	const auto generation = Transport().State().generation;
	for (unsigned i = 0; i < 256 && Transport().TakeParty(generation, event); ++i) {
		try {
			HandleParty(event);
		} catch (const std::exception &) {
			// A malformed party packet is ignored; the sender retransmits.
		}
	}
}

void PartyPump()
{
	if (P.pumping) return; // never nested (the present hook runs inside dialogs)
	P.pumping = true;
	try {
		DvlNet_PumpCheckpointControl();
		PumpIncoming();
		HostLobbyTick();
		PumpOutgoing();
	} catch (...) {
		P.pumping = false;
		throw;
	}
	P.pumping = false;
}

// ---------------------------------------------------------------------------
// Host: building and writing the bundle
// ---------------------------------------------------------------------------
// The hero kept for a player: by identity first; by place only when that
// place's hero has no known owner among the players present.
std::optional<RosterEntry> RosterFor(const std::string &owner, uint8_t seat, const std::vector<std::string> &present, const std::string &takesOver = {})
{
	if (!P.bundle) return std::nullopt;
	// A replacement plays the absent player's hero (adventure branches).
	if (!takesOver.empty())
		for (const auto &entry : P.bundle->roster)
			if (entry.owner == takesOver) return entry;
	if (!owner.empty())
		for (const auto &entry : P.bundle->roster)
			if (entry.owner == owner) return entry;
	for (const auto &entry : P.bundle->roster) {
		if (entry.seat != seat) continue;
		if (!entry.owner.empty() && std::find(present.begin(), present.end(), entry.owner) != present.end()) continue;
		if (!entry.owner.empty() && !owner.empty()) continue;
		return entry;
	}
	return std::nullopt;
}

std::string SameKey(const RosterEntry &entry) { return entry.owner.empty() ? "#" + std::to_string(entry.seat) : entry.owner; }

void FinishCollection()
{
	if (!P.collecting) return;
	const auto peer = net::GetCheckpointPeerState();
	for (uint8_t slot = 0; slot < 4; ++slot)
		if ((peer.playerMask & (1U << slot)) != 0 && P.parts.count(slot) == 0) return;
	Bundle bundle;
	bundle.generation = (P.bundle ? P.bundle->generation : 0) + 1;
	bundle.build = CurrentBuild();
	bundle.content = RetroCheckpointContentHash();
	bundle.mode = (gbIsSpawn ? 1 : 0) | (gbIsHellfire ? 2 : 0);
	bundle.game = { static_cast<uint8_t>(sgGameInitInfo.nDifficulty), sgGameInitInfo.nTickRate, sgGameInitInfo.bRunInTown,
		sgGameInitInfo.bTheoQuest, sgGameInitInfo.bCowQuest, sgGameInitInfo.bFriendlyFire, sgGameInitInfo.fullQuests };
	bundle.hasWorld = true;
	bundle.branch = P.config.branch;
	bundle.checkpoint = *P.collecting;
	for (const auto &[slot, part] : P.parts) {
		if (part.manifest != P.parts.begin()->second.manifest) {
			P.lastError = "Seat parts disagree on the group manifest.";
			P.collecting.reset();
			P.parts.clear();
			return;
		}
		bundle.world.push_back({ part.hero.owner, part.hero.heritage, slot, part.hero.seat, part.metadata, part.engine });
		bundle.roster.push_back(part.hero);
	}
	bundle.manifest = P.parts.begin()->second.manifest;
	for (size_t i = 0; i < bundle.world.size(); ++i) {
		if (static_cast<size_t>(bundle.world[i].slot) != i) {
			P.lastError = "Seat parts are not contiguous.";
			P.collecting.reset();
			P.parts.clear();
			return;
		}
	}
	// Heroes of absent seats stay in the adventure for a later session.
	if (P.bundle) {
		for (const auto &entry : P.bundle->roster) {
			// A hero taken over in this branch now belongs to its new player.
			if (std::none_of(bundle.roster.begin(), bundle.roster.end(), [&](const RosterEntry &e) {
				    return SameKey(e) == SameKey(entry) || (entry.owner.empty() && e.seat == entry.seat)
				        || (!entry.owner.empty() && e.heritage == entry.owner);
			    }))
				bundle.roster.push_back(entry);
		}
	}
	std::sort(bundle.roster.begin(), bundle.roster.end(), [](const RosterEntry &a, const RosterEntry &b) { return a.seat < b.seat; });
	try {
		const Bytes file = EncodeBundle(bundle);
		DecodeBundle(file); // never publish what we could not read back
		AtomicWrite(BundlePath(), file);
		RetroCoreLogInfo("party: group.npa generation " + std::to_string(bundle.generation) + " written (" + std::to_string(file.size()) + " bytes, " + std::to_string(bundle.world.size()) + " seats)");
		P.generation = bundle.generation;
		P.bundle = std::move(bundle);
		++P.saves;
		P.lastSave = PartyNow();
		P.levelChanged = false;
		P.lastError.clear();
		if (P.requestPending) {
			P.requestPending = false;
			P.requestResult = "done";
			P.lastReason = "request";
		}
		Prune(P.collecting);
		WriteStatus();
		// Every player keeps the same complete file (decision of 03/12).
		for (const auto &[client, info] : P.guests) {
			if (!info.assigned || !PeerAlive(client)) continue;
			const uint32_t generation = P.generation;
			StartTransfer(client, Msg::Bundle, file, [&](Writer &w) { w.U32(generation); }, true);
		}
	} catch (const std::exception &e) {
		P.lastError = std::string("Cannot write group.npa: ") + e.what();
		WriteStatus();
	}
	P.collecting.reset();
	P.parts.clear();
}

void OnComplete(Incoming &in)
{
	const bool valid = Hash(in.data) == in.sha;
	RetroCoreLogInfo("party: received " + std::to_string(static_cast<int>(in.kind)) + " #" + std::to_string(in.id) + " (" + std::to_string(in.data.size()) + " bytes) from client " + std::to_string(in.client) + (valid ? " verified" : " CORRUPTED"));
	if (in.kind == Msg::Plan) {
		// nelfeplay.7: never install here. Installing may open the class list,
		// a dialog that must not run inside the party pump, and the guest
		// waits for the host's setup first (GuestLobby). The ack has gone.
		if (!valid) {
			Writer w;
			w.data = PartyMessage(Msg::Ready);
			w.U8(0);
			const std::string text = "transfer verification failed";
			w.Raw(text.data(), text.size());
			SendParty(in.client, w.data);
			P.readySent = true;
		} else {
			P.pendingPlan = std::move(in.data);
			P.pendingSlot = in.slot;
			P.readySent = false; // a new plan (lobby restarted) is installed again
		}
	} else if (in.kind == Msg::Bundle) {
		try {
			if (!valid) throw std::runtime_error("transfer verification failed");
			auto bundle = DecodeBundle(in.data); // checks the SHA-256 the file carries
			if (P.config.adventure) {
				AtomicWrite(BundlePath(), in.data); // never a partial file over the previous one
				P.generation = bundle.generation;
				P.bundle = std::move(bundle);
				++P.bundlesReceived;
				P.receivedSha = HexDigest(Hash(in.data));
				P.receivedMs = PartyNow() - in.started;
				RetroCoreLogInfo("party: group file generation " + std::to_string(P.generation) + " received (" + std::to_string(in.data.size()) + " bytes in "
				    + std::to_string(P.receivedMs) + " ms)");
				WriteStatus();
			}
		} catch (const std::exception &e) {
			P.lastError = std::string("Shared group file refused: ") + e.what();
			WriteStatus();
		}
	} else if (in.kind == Msg::Part && valid) {
		try {
			auto part = DecodePart(in.data);
			if (P.collecting && part.checkpoint == *P.collecting) {
				P.parts[part.slot] = std::move(part);
				FinishCollection();
			}
		} catch (const std::exception &e) {
			P.lastError = std::string("Invalid seat part: ") + e.what();
		}
	}
	P.incoming.erase({ in.client, in.id });
}

SeatPart ReadLocalPart(const Id &id, uint8_t slot)
{
	const auto directory = SeatDirectory(P.checkpoints, id, slot);
	SeatPart part;
	part.checkpoint = id;
	part.slot = slot;
	part.manifest = ReadFile(directory / "manifest.bin", 4096);
	part.metadata = ReadFile(directory / "metadata.bin", 4096);
	part.engine = ReadFile(directory / "engine.bin");
	part.hero.seat = P.config.seat;
	part.hero.owner = P.config.owner;
	part.hero.heritage = P.config.takesOver;
	part.hero.hero = ReadFile(directory / "hero.sv", 4 * 1024 * 1024);
	std::error_code error;
	if (std::filesystem::is_regular_file(directory / "stash.sv", error))
		part.hero.stash = ReadFile(directory / "stash.sv", 8 * 1024 * 1024);
	if (MyPlayer == nullptr) throw std::runtime_error("No local hero.");
	part.hero.name = MyPlayer->_pName;
	part.hero.heroClass = static_cast<uint8_t>(MyPlayer->_pClass);
	part.hero.level = MyPlayer->getCharacterLevel();
	return part;
}

// ---------------------------------------------------------------------------
// Host plan
// ---------------------------------------------------------------------------
struct Participant {
	GuestInfo *guest = nullptr; // nullptr: the host itself
	std::string owner;
	uint8_t seat = 1;
	uint32_t arrival = 0;
	uint8_t slot = 0;
	std::string takesOver;
	bool seatFromLauncher = false;
};

std::vector<Participant> Participants()
{
	std::vector<Participant> all { { nullptr, P.config.owner, P.config.seat, 0, 0, P.config.takesOver, P.config.seatFromLauncher } };
	for (auto &[client, info] : P.guests)
		all.push_back({ &info, info.owner, info.seat, info.arrival, 0, info.takesOver, info.seatFromLauncher });
	return all;
}

// The hero the saved world holds on a native seat (as PackageFor gives it).
const RosterEntry *WorldHeroAt(uint8_t slot)
{
	if (!P.bundle || slot >= P.bundle->world.size()) return nullptr;
	const auto &part = P.bundle->world[slot];
	const RosterEntry *found = nullptr;
	for (const auto &entry : P.bundle->roster)
		if ((!part.owner.empty() && entry.owner == part.owner) || (part.owner.empty() && entry.seat == part.seat)) found = &entry;
	return found;
}

std::optional<Digest> WorldHeroPrint(const RosterEntry &entry)
{
	try {
		std::error_code error;
		std::filesystem::create_directories(HeroesDirectory(), error);
		const auto temporary = HeroesDirectory() / "world-hero.tmp";
		AtomicWrite(temporary, entry.hero);
		const auto print = ArchivePrint(temporary);
		std::filesystem::remove(temporary, error);
		if (print && print->first == entry.heroClass) return print->second;
	} catch (const std::exception &) {
	}
	return std::nullopt;
}

// Why the saved world cannot come back with this player's hero of today
// (empty: it can, the world's hero is his personal hero unchanged, or he has
// none of that class). No graft: a changed hero means a new game.
std::string PersonalHeroConflict(const Participant &p)
{
	const RosterEntry *world = WorldHeroAt(p.slot);
	if (world == nullptr) return {};
	const std::string who = p.owner.empty() ? "seat " + std::to_string(p.seat) : p.owner;
	const int forced = p.guest != nullptr ? p.guest->forcedClass : P.config.forcedClass;
	if (forced >= 0 && forced != world->heroClass) return who + " brings a hero of another class";
	std::vector<std::pair<uint8_t, Digest>> offers;
	if (p.guest != nullptr)
		offers = p.guest->offers;
	else
		for (const auto &offer : P.offers)
			offers.emplace_back(offer.heroClass, offer.print);
	for (const auto &[heroClass, print] : offers) {
		if (heroClass != world->heroClass) continue;
		const auto worldPrint = WorldHeroPrint(*world);
		if (!worldPrint || *worldPrint != print) return who + "'s hero changed since this world was saved";
	}
	return {};
}

uint8_t ValidStartLevel(uint8_t level)
{
	if (level == 0) return 0;
	if (level == 1 || level == 5 || level == 9 || level == 13 || (gbIsHellfire && (level == 17 || level == 21))) return level;
	RetroCoreLogInfo("party: start_level " + std::to_string(level) + " is not a dungeon entrance, the game starts in town");
	return 0;
}

// Native seats: every player takes back the seat he held in the saved world,
// whoever hosts now (matched by identity, else by place). Otherwise the seats
// follow the places of the room. The host may sit on any native seat.
void BuildPlan()
{
	auto all = Participants();
	if (all.size() > 4) all.resize(4);
	P.planExact = false;
	const bool compatible = P.bundle && P.bundle->hasWorld && P.bundle->build == CurrentBuild()
	    && P.bundle->content == RetroCheckpointContentHash() && P.bundle->world.size() == all.size();
	const auto mapBy = [&](auto key) {
		std::array<bool, 4> used {};
		for (auto &p : all) {
			bool found = false;
			for (const auto &part : P.bundle->world) {
				if (!used[part.slot] && key(p, part)) {
					used[part.slot] = found = true;
					p.slot = part.slot;
					break;
				}
			}
			if (!found) return false;
		}
		return true;
	};
	// nelfeplay.6: the launcher gives every player his stable place in the
	// adventure branch. Same set of occupied places as the saved world = the
	// exact world, each place on its saved native seat (a replacement plays
	// the absent player's hero there); another set = a new game.
	const bool launcherSeats = std::all_of(all.begin(), all.end(), [](const Participant &p) { return p.seatFromLauncher; });
	if (compatible && launcherSeats) {
		if (mapBy([](const Participant &p, const WorldPart &w) { return p.seat == w.seat; }))
			P.planExact = true;
	} else if (compatible) {
		std::vector<std::string> names;
		for (const auto &p : all)
			names.push_back(p.owner);
		std::sort(names.begin(), names.end());
		// Identities must be distinct, or two machines could swap their seats.
		const bool distinct = std::adjacent_find(names.begin(), names.end()) == names.end();
		const bool owners = distinct && std::all_of(all.begin(), all.end(), [](const Participant &p) { return !p.owner.empty(); })
		    && std::all_of(P.bundle->world.begin(), P.bundle->world.end(), [](const WorldPart &w) { return !w.owner.empty(); });
		if (owners && mapBy([](const Participant &p, const WorldPart &w) { return p.owner == w.owner; }))
			P.planExact = true;
		else if (mapBy([](const Participant &p, const WorldPart &w) { return p.seat == w.seat; }))
			P.planExact = true;
	}
	// NelfePlay heroes: the world comes back only with every player's hero of today.
	if (P.planExact) {
		for (const auto &p : all) {
			const std::string why = PersonalHeroConflict(p);
			if (why.empty()) continue;
			P.planExact = false;
			RetroCoreLogInfo("party: saved world not restored, " + why + "; new game with today's heroes");
			break;
		}
	}
	if (!P.planExact) {
		std::stable_sort(all.begin(), all.end(), [](const Participant &a, const Participant &b) {
			return a.seat != b.seat ? a.seat < b.seat : a.arrival < b.arrival;
		});
		for (size_t i = 0; i < all.size(); ++i)
			all[i].slot = static_cast<uint8_t>(i);
	}
	P.planMask = 0;
	for (const auto &p : all) {
		P.planMask |= 1U << p.slot;
		if (p.guest == nullptr) {
			P.hostSlot = p.slot;
		} else {
			p.guest->slot = p.slot;
			p.guest->assigned = true;
		}
	}
	Transport().ClearReservations();
	Transport().SetHostSlot(P.hostSlot);
	for (const auto &p : all)
		if (p.guest != nullptr) Transport().ReserveSlot(p.guest->client, p.slot);
	P.planHasGame = P.bundle.has_value();
	if (P.bundle) P.planGame = P.bundle->game;
	P.resumeKind = P.planExact ? 1 : (P.bundle && !P.bundle->roster.empty() ? 2 : 0);
	// A new game may start on the level of the haven's portal; the exact world starts where it was.
	// The player who crossed the portal may be any of them, not only the host.
	uint8_t wantedLevel = P.config.startLevel;
	for (const auto &[client, info] : P.guests)
		if (info.assigned) wantedLevel = std::max(wantedLevel, info.startLevel);
	P.planStartLevel = P.planExact ? 0 : ValidStartLevel(wantedLevel);
	if (P.planStartLevel != 0) RetroCoreLogInfo("party: the new game starts on dungeon level " + std::to_string(P.planStartLevel));
	std::string text = "party: plan " + std::string(P.planExact ? "exact" : "new") + ", host seat " + std::to_string(P.config.seat) + " -> native " + std::to_string(P.hostSlot);
	for (const auto &p : all)
		if (p.guest != nullptr) text += ", seat " + std::to_string(p.seat) + " -> native " + std::to_string(p.slot);
	RetroCoreLogInfo(text);
}

SeatPackage PackageFor(uint8_t slot, const std::string &owner, uint8_t seat, const std::string &takesOver = {})
{
	SeatPackage package;
	std::vector<std::string> present { P.config.owner };
	for (const auto &[client, info] : P.guests)
		present.push_back(info.owner);
	if (P.planExact) {
		const auto &part = P.bundle->world[slot];
		package.resume = true;
		package.checkpoint = P.bundle->checkpoint;
		package.manifest = P.bundle->manifest;
		package.metadata = part.metadata;
		package.engine = part.engine;
		// The hero saved with this native seat (its identity is in the manifest).
		for (const auto &entry : P.bundle->roster)
			if ((!part.owner.empty() && entry.owner == part.owner) || (part.owner.empty() && entry.seat == part.seat)) package.hero = entry;
		return package;
	}
	package.hero = RosterFor(owner, seat, present, takesOver);
	return package;
}

std::string Count(unsigned value, unsigned total) { return "(" + std::to_string(value) + "/" + std::to_string(total) + ")"; }

// nelfeplay.7: the lobby screen of this machine. RetroArch notifications are
// off in a NelfePlay launch (video_font_enable = false): the core draws the
// waiting state into the image itself, banner on top.
void PresentLobby()
{
	std::string banner;
	std::string line;
	std::string hint;
	if (P.host) {
		if (P.phase.load() == static_cast<uint32_t>(PartyPhaseKind::Lobby)) {
			banner = "WAITING FOR PLAYERS " + Count(static_cast<unsigned>(std::min<size_t>(P.guests.size() + 1, 4)), P.lobbyTarget);
			if (PartyNow() - P.lobbyStart > 60000 && !P.guests.empty()) hint = "START: BEGIN WITHOUT THE MISSING PLAYERS";
		} else if (P.hostSetup < 2) {
			banner = "STARTING THE PARTY";
		} else {
			unsigned ready = 1, expected = 1;
			for (const auto &[client, info] : P.guests) {
				if (!info.assigned) continue;
				++expected;
				if (info.ready) ++ready;
			}
			banner = "WAITING FOR PLAYERS " + Count(ready, expected);
			line = "YOUR HERO IS READY";
		}
	} else if (!P.readySent) {
		banner = "HOST IS SETTING UP THE GAME - PLEASE WAIT";
		line = "JOINING THE HOST'S PARTY";
	} else {
		banner = P.seenExpected != 0 ? "WAITING FOR PLAYERS " + Count(P.seenReady, P.seenExpected) : "WAITING FOR PLAYERS";
		line = "YOUR HERO IS READY";
	}
	RetroCoreSetBanner(banner);
	RetroCoreLobbyFrame(line, hint);
}

bool WaitLoop(const std::function<bool()> &done, uint32_t timeoutMs, const std::function<void()> &every = {})
{
	const uint32_t start = PartyNow();
	uint32_t lastNote = 0;
	while (!done()) {
		if (RetroCoreIsUnloading()) RetroCoreExit(0);
		if (!net::RetroNetIsActive()) return false;
		if (RetroLiveGroupLobbyTick()) return false; // groupe du havre a chaud : etat, abandon (retro_live_group.cpp)
		PartyPump();
		if (every && PartyNow() - lastNote > 3000) {
			lastNote = PartyNow();
			every();
		}
		if (timeoutMs != 0 && PartyNow() - start > timeoutMs) return false;
		PresentLobby(); // one frame: paced by retro_run, as SDL_Delay(8) was before
	}
	return true;
}

// adventure/roster.json (host only, written by the launcher): the number of
// occupied places of the branch. Players are still identified by their own
// player.ini; this file only says how many to wait for.
void ReadRoster()
{
	try {
		std::error_code error;
		const auto path = P.adventure / "roster.json";
		if (!std::filesystem::is_regular_file(path, error)) return;
		const auto bytes = ReadFile(path, 64 * 1024);
		const std::string text(bytes.begin(), bytes.end());
		const auto occupied = text.find("\"occupied\"");
		if (occupied == std::string::npos) return;
		const auto open = text.find('[', occupied);
		const auto close = text.find(']', open);
		if (open == std::string::npos || close == std::string::npos) return;
		uint8_t count = 0;
		for (size_t at = text.find("\"seat\"", open); at != std::string::npos && at < close; at = text.find("\"seat\"", at + 6))
			++count;
		// 1 to 4 places: a haven expedition may be played alone (user, 09/12).
		if (count >= 1 && count <= 4) P.rosterOccupied = count;
		P.rosterFork = text.find("\"fork\":true") != std::string::npos || text.find("\"fork\": true") != std::string::npos;
		RetroCoreLogInfo("party: roster.json, " + std::to_string(count) + " occupied places" + (P.rosterFork ? ", new branch" : ""));
	} catch (const std::exception &) {
	}
}

bool HostLobby()
{
	P.host = true;
	P.bundle = ReadBundle();
	if (P.bundle) P.generation = P.bundle->generation;
	if (P.bundle && !P.bundle->branch.empty() && !P.config.branch.empty() && P.bundle->branch != P.config.branch && P.bundle->branch != P.config.parentBranch)
		RetroCoreLogInfo("party: group.npa belongs to branch " + P.bundle->branch + ", neither this branch nor its parent; it is used as given");
	ReadRoster();
	const uint32_t start = PartyNow();
	for (;;) {
		P.phase = static_cast<uint32_t>(PartyPhaseKind::Lobby);
		P.guests.clear();
		Transport().ClearReservations();
		const uint8_t expected = std::clamp<uint8_t>(P.rosterOccupied != 0 ? P.rosterOccupied : P.config.expectedPlayers, 1, 4);
		// Alone (1 expected): the host begins at once, nobody to wait for.
		P.lobbyTarget = expected;
		P.lobbyStart = start;
		P.hostSetup = 0;
		P.hostFocus = -1;
		const bool gathered = WaitLoop(
		    [&] {
			    for (auto it = P.guests.begin(); it != P.guests.end();)
				    it = PeerAlive(it->first) ? std::next(it) : P.guests.erase(it);
			    if (P.guests.size() + 1 >= expected) return true;
			    // After a minute, START on the host begins with the players present.
			    return PartyNow() - start > 60000 && !P.guests.empty() && RetroCoreFrontendButton(3);
		    },
		    0,
		    [&] {
			    std::string text = "NelfePlay: waiting for players (" + std::to_string(P.guests.size() + 1) + "/" + std::to_string(expected) + ")";
			    if (PartyNow() - start > 60000 && !P.guests.empty()) text += " - START: begin without the missing players";
			    PartyNote(text);
		    });
		if (!gathered) return false;
		BuildPlan();
		P.phase = static_cast<uint32_t>(PartyPhaseKind::Transfer);
		std::vector<std::pair<uint16_t, uint32_t>> plans;
		for (auto &[client, info] : P.guests) {
			if (!info.assigned) continue;
			const auto package = PackageFor(info.slot, info.owner, info.seat, info.takesOver);
			const uint8_t slot = info.slot;
			const bool resume = P.planExact;
			StartTransfer(client, Msg::Plan, EncodePackage(package), [&](Writer &w) {
				w.U8(slot);
				w.U8(resume ? 1 : 0);
				w.U8(P.hostSlot);
				w.U8(P.planStartLevel);
			});
			plans.emplace_back(client, P.nextBlob - 1);
		}
		// nelfeplay.7: every plan is delivered (acknowledged) BEFORE the host's
		// own setup. Until nelfeplay.6 the host opened its class list right
		// after the plan's header, and the plan's data only left once the host
		// had chosen (no pump during a DiabloUI dialog): the guests waited in
		// the dark (two-borne test of 04/12).
		const uint32_t sentAt = PartyNow();
		const bool delivered = WaitLoop(
		    [&] {
			    for (const auto &[client, id] : plans) {
				    if (!PeerAlive(client)) continue;
				    for (const auto &out : P.outgoing)
					    if (out.client == client && out.id == id) return false;
			    }
			    return true;
		    },
		    15000);
		RetroCoreLogInfo(std::string("party: plans ") + (delivered ? "delivered" : "not all delivered") + " in " + std::to_string(PartyNow() - sentAt) + " ms, host setup begins");
		InstallPackage(PackageFor(P.hostSlot, P.config.owner, P.config.seat, P.config.takesOver), P.hostSlot);
		// The guests now install their hero (and choose a class if they have none).
		P.hostSetup = 2;
		P.hostFocus = -1;
		RetroCoreLogInfo("party: host setup done, the guests choose their heroes");
		PartyNote(P.planExact ? "NelfePlay: restoring the saved party..." : (P.resumeKind == 2 ? "NelfePlay: new game with the adventure's heroes..." : "NelfePlay: starting the party..."));
		const bool ready = WaitLoop(
		    [&] {
			    bool all = true;
			    for (const auto &[client, info] : P.guests) {
				    if (!info.assigned) continue;
				    if (!PeerAlive(client)) return true; // someone left: back to the lobby
				    all = all && info.ready;
			    }
			    return all;
		    },
		    600000);
		bool everyoneHere = true;
		for (const auto &[client, info] : P.guests)
			if (info.assigned && !PeerAlive(client)) everyoneHere = false;
		if (ready && everyoneHere) return true;
		P.outgoing.clear();
		PartyNote("NelfePlay: a player left while preparing the party; waiting again.");
	}
}

// Guest, nelfeplay.7: the host's class list, redrawn from Msg::Lobby.
int MirrorFocus()
{
	if (RetroCoreIsUnloading()) RetroCoreExit(0);
	if (!net::RetroNetIsActive() || P.seenSetup != 1 || P.phase.load() == static_cast<uint32_t>(PartyPhaseKind::Error)) return -2;
	return P.seenFocus;
}

void MirrorHostSetup()
{
	RetroCoreSetBanner("HOST IS SETTING UP THE GAME - PLEASE WAIT");
	RetroCoreLogInfo("party: mirroring the host's class list");
	UiSelHeroClassMirror(pfile_ui_set_class_stats, MirrorFocus);
	RetroCoreLogInfo("party: the host's class list closed");
}

// Guest: install the plan received earlier, then tell the host.
void InstallPendingPlan()
{
	Writer w;
	w.data = PartyMessage(Msg::Ready);
	try {
		InstallPackage(DecodePackage(*P.pendingPlan), P.pendingSlot);
		w.U8(1);
	} catch (const std::exception &e) {
		w.U8(0);
		const std::string text = e.what();
		w.Raw(text.data(), std::min<size_t>(text.size(), 200));
	}
	P.pendingPlan.reset();
	SendParty(0, w.data); // the host is client 0
	P.readySent = true;
}

bool GuestLobby()
{
	P.host = false;
	P.phase = static_cast<uint32_t>(PartyPhaseKind::Lobby);
	uint32_t lastHello = 0;
	return WaitLoop(
	           [&] {
		           if (P.phase.load() == static_cast<uint32_t>(PartyPhaseKind::Error)) return true;
		           if (!P.goReceived && PartyNow() - lastHello > 500) {
			           lastHello = PartyNow();
			           Writer w;
			           w.data = PartyMessage(Msg::Hello);
			           w.U8(3);
			           w.U8(P.config.seat);
			           w.U8(P.config.heroClass < 0 ? 0xFF : static_cast<uint8_t>(P.config.heroClass));
			           PutName(w, P.config.heroName);
			           PutOwner(w, P.config.owner);
			           PutOwner(w, P.config.takesOver);
			           PutOwner(w, P.config.branch);
			           w.U8(P.config.seatFromLauncher ? 1 : 0);
			           w.Array(RetroCheckpointContentHash());
			           w.U8(P.config.forcedClass < 0 ? 0xFF : static_cast<uint8_t>(P.config.forcedClass));
			           w.U8(static_cast<uint8_t>(P.offers.size()));
			           for (const auto &offer : P.offers) {
				           w.U8(offer.heroClass);
				           w.Array(offer.print);
			           }
			           w.U8(P.config.startLevel);
			           SendParty(0, w.data);
		           }
		           // nelfeplay.7: the host sets up the game first; its screen is
		           // redrawn here, read only, under the banner.
		           if (P.seenSetup == 1 && !P.readySent) MirrorHostSetup();
		           // Then this player installs its hero (choosing a class if it has none).
		           if (P.pendingPlan && !P.readySent && P.seenSetup == 2) InstallPendingPlan();
		           if (P.readySent) P.phase = static_cast<uint32_t>(PartyPhaseKind::Transfer);
		           return P.goReceived && P.readySent;
	           },
	           0,
	           [&] { PartyNote(P.readySent ? "NelfePlay: ready, waiting for the host..." : "NelfePlay: joining the host's party..."); })
	    && P.phase.load() != static_cast<uint32_t>(PartyPhaseKind::Error);
}

void ApplyGameSettings(GameData *gameData)
{
	if (P.planHasGame) {
		gameData->nDifficulty = static_cast<_difficulty>(P.planGame.difficulty);
		gameData->nTickRate = P.planGame.tickRate;
		gameData->bRunInTown = P.planGame.runInTown;
		gameData->bTheoQuest = P.planGame.theoQuest;
		gameData->bCowQuest = P.planGame.cowQuest;
		gameData->bFriendlyFire = P.planGame.friendlyFire;
		gameData->fullQuests = P.planGame.fullQuests;
	} else {
		gameData->nDifficulty = static_cast<_difficulty>(std::min<uint8_t>(P.config.difficulty, 2));
	}
}

bool IsLevelTransitionIdle()
{
	return gbRunGame && MyPlayer != nullptr && !gbGameDestroyed && gbBufferMsgs == 0;
}

void TrackLevels()
{
	for (size_t i = 0; i < std::min<size_t>(4, Players.size()); ++i) {
		const int level = Players[i].plractive ? static_cast<int>(Players[i].plrlevel) + (Players[i].plrIsOnSetLevel ? 100 : 0) : -1;
		if (P.lastLevels[i] != level) {
			if (P.lastLevels[i] != -1 && level != -1) P.levelChanged = true;
			P.lastLevels[i] = level;
		}
	}
}

// A new game that starts on a dungeon level (start_level, the haven's portal):
// every player, host and guests, goes there by itself once it stands in town,
// the way the town's stairs and shortcuts take one player (native CMD_NEWLVL).
// The levels come from the shared game seed: everyone arrives on the same one.
void StartLevelWarp()
{
	if (P.startWarpDone || P.planStartLevel == 0) return;
	if (!IsLevelTransitionIdle()) return;
	if (MyPlayer->plrlevel != 0 || leveltype != DTYPE_TOWN) {
		P.startWarpDone = true; // already elsewhere (restored or moved): nothing to do
		return;
	}
	if (MyPlayer->_pmode != PM_STAND) return;
	const uint32_t now = PartyNow();
	if (P.startWarpSeen == 0) P.startWarpSeen = now;
	if (now - P.startWarpSeen < 500) return; // let the arrival in town settle
	P.startWarpDone = true;
	const int level = P.planStartLevel;
	RetroCoreLogInfo("party: new game, going to dungeon level " + std::to_string(level));
	StartNewLvl(*MyPlayer, level == 1 ? WM_DIABNEXTLVL : WM_DIABTOWNWARP, level);
}

void HostInGame()
{
	const uint32_t now = PartyNow();
	const auto peer = net::GetCheckpointPeerState();
	// Automatic entry knows the planned seats; a manual party saves any complete group.
	const uint8_t wanted = P.config.autoEntry ? P.planMask : peer.playerMask;
	const bool groupComplete = peer.joined && peer.playerMask == wanted && (wanted == 3 || wanted == 7 || wanted == 15);
	const uint32_t status = RetroCheckpointStatus();
	const uint32_t checkpointGeneration = RetroCheckpointGeneration();

	// Outcome of an automatic operation started earlier.
	if (P.autoRequestInFlight && RetroCheckpointIdle()) {
		P.autoRequestInFlight = false;
		if (status == 6 && checkpointGeneration != P.observedCheckpointGeneration) {
			P.resumePending = false;
			P.phase = static_cast<uint32_t>(PartyPhaseKind::Playing);
			P.lastSave = now;
			WriteStatus();
		} else if (status == 7) {
			P.lastAttempt = now;
			if (P.requestPending && ++P.requestAttempts >= 6) {
				P.requestPending = false;
				P.requestResult = "failed";
				P.lastError = "save request failed after several attempts";
				WriteStatus();
			}
		}
		P.observedCheckpointGeneration = checkpointGeneration;
	}
	if (!RetroCheckpointIdle() || P.collecting) {
		if (P.collecting && now - P.collectStart > 120000) {
			P.lastError = "A player's part of the group save did not arrive.";
			P.collecting.reset();
			P.parts.clear();
			WriteStatus();
		}
		return;
	}
	if (!groupComplete || !IsLevelTransitionIdle()) return;
	if (P.gameStart == 0) P.gameStart = now;

	if (P.resumePending) {
		if (now - P.gameStart < 3000 || now - P.lastAttempt < 5000) return;
		if (++P.resumeAttempts > 8) {
			P.resumePending = false;
			P.resumeKind = 2;
			P.lastError = "The saved world could not be restored; the heroes continue in a new game.";
			PartyNote("NelfePlay: " + P.lastError);
			WriteStatus();
			return;
		}
		P.phase = static_cast<uint32_t>(PartyPhaseKind::Resuming);
		P.lastAttempt = now;
		P.autoRequestInFlight = true;
		P.observedCheckpointGeneration = checkpointGeneration;
		RetroCheckpointRequestAuto(true);
		return;
	}
	if (!P.config.adventure) return;

	std::error_code error;
	// A request is taken once per written file, even when the writer still
	// holds it open and the removal fails (Windows sharing).
	if (!P.requestPending && std::filesystem::exists(RequestPath(), error)) {
		const auto written = std::filesystem::last_write_time(RequestPath(), error);
		std::filesystem::remove(RequestPath(), error);
		if (written != P.handledRequest) {
			P.handledRequest = written;
			P.requestPending = true;
			P.requestAttempts = 0;
			P.requestResult = "pending";
			WriteStatus();
		}
	}
	std::string reason;
	if (P.requestPending)
		reason = "request";
	else if (P.saves == 0 && now - P.gameStart >= FirstSaveMs && P.resumeKind != 1)
		reason = "start";
	else if (now - std::max(P.lastSave, P.gameStart) >= PeriodicMs)
		reason = "timer";
	else if (P.levelChanged && now - std::max(P.lastSave, P.gameStart) >= LevelSaveMs)
		reason = "level";
	if (reason.empty() || (now - P.lastAttempt < RetryMs && reason != "request") || now - P.lastAttempt < 3000) return;
	RetroCoreLogInfo("party: automatic group save (" + reason + ")");
	P.lastReason = reason;
	P.lastAttempt = now;
	P.autoRequestInFlight = true;
	P.observedCheckpointGeneration = checkpointGeneration;
	RetroCheckpointRequestAuto(false);
}

// Expedition SOLO relancee (10/12) : un seul joueur, donc jamais de sauvegarde de groupe (groupComplete exige 3, 7 ou 15) ;
// le heros est publie au retour en ville (town, death apres une chute) et a la fin de la partie (quit).
struct SoloAdventure {
	bool begun = false;
	bool inTown = false;
	bool fell = false;
	bool exited = false;
} Solo;

bool SoloAdventureActive()
{
	return P.config.adventure && P.config.expectedPlayers <= 1 && gbIsMultiplayer && MyPlayer != nullptr && !P.adventure.empty();
}

void SoloHeroExport(const char *reason)
{
	try {
		const auto staging = P.adventure / "solo-hero.sv";
		pfile_libretro_write_local_hero(staging.string());
		RetroHavenPublishAdventureHero(P.adventure.string(), staging.string(), reason, RetroExpeditionAdventureJson());
		std::error_code error;
		std::filesystem::remove(staging, error);
		RetroCoreLogInfo(std::string("party: solo expedition, hero.out published (") + reason + ").");
	} catch (const std::exception &e) {
		RetroCoreLogInfo(std::string("party: solo expedition, hero.out not written: ") + e.what());
	}
}

void SoloTrack()
{
	if (!gbRunGame || !SoloAdventureActive() || !IsLevelTransitionIdle()) return;
	const bool town = leveltype == DTYPE_TOWN;
	if (!Solo.begun) {
		Solo.begun = true;
		Solo.inTown = town;
		RetroExpeditionAdventureBegin();
	}
	if (!town && !setlevel) RetroExpeditionAdventureLevel(currlevel);
	if (MyPlayer->_pmode == PM_DEATH || (MyPlayer->_pHitPoints >> 6) <= 0) Solo.fell = true;
	if (town && !Solo.inTown) {
		SoloHeroExport(Solo.fell ? "death" : "town");
		Solo.fell = false;
	}
	Solo.inTown = town;
}

} // namespace

void RetroPartySoloHeroExit()
{
	if (!Solo.begun || Solo.exited || !SoloAdventureActive()) return;
	Solo.exited = true;
	SoloHeroExport(Solo.fell ? "death" : "quit");
}

std::string RetroPartySanitizeName(const std::string &name)
{
	return party::SanitizeName(name);
}

void RetroPartyConfigure(const std::string &savePath, const RetroPartyConfig &config)
{
	P.config = config;
	P.save = std::filesystem::u8path(savePath);
	P.adventure = P.save / "adventure";
	// The launcher may name the player of this machine: adventure/player.ini
	// with "id=" (stable identity, used to give every player back his seat and
	// hero) and "name=" (hero name). Without it the frontend user name serves.
	std::string name = config.heroName;
	std::string owner = config.heroName;
	try {
		std::error_code error;
		const auto ini = P.adventure / "player.ini";
		if (std::filesystem::is_regular_file(ini, error)) {
			const auto bytes = ReadFile(ini, 4096);
			std::string text(bytes.begin(), bytes.end());
			size_t start = 0;
			while (start < text.size()) {
				size_t end = text.find('\n', start);
				if (end == std::string::npos) end = text.size();
				std::string line = text.substr(start, end - start);
				while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
				if (line.rfind("id=", 0) == 0) owner = line.substr(3);
				else if (line.rfind("name=", 0) == 0) name = line.substr(5);
				else if (line.rfind("seat=", 0) == 0 && line.size() == 6 && line[5] >= '1' && line[5] <= '4') {
					P.config.seat = static_cast<uint8_t>(line[5] - '0');
					P.config.seatFromLauncher = true;
				} else if (line.rfind("takes_over=", 0) == 0) P.config.takesOver = line.substr(11, MaxOwner);
				else if (line.rfind("branch=", 0) == 0) P.config.branch = line.substr(7, MaxOwner);
				else if (line.rfind("parent_branch=", 0) == 0) P.config.parentBranch = line.substr(14, MaxOwner);
				else if (config.adventure && line.rfind("hero_class=", 0) == 0) {
					for (uint8_t heroClass = 0; heroClass < 3; ++heroClass)
						if (line.substr(11) == ClassName(heroClass)) P.config.forcedClass = heroClass;
				} else if (config.adventure && line.rfind("start_level=", 0) == 0) {
					const std::string value = line.substr(12);
					if (!value.empty() && value.size() <= 2 && std::all_of(value.begin(), value.end(), [](char c) { return c >= '0' && c <= '9'; }))
						P.config.startLevel = static_cast<uint8_t>(std::stoi(value));
				}
				start = end + 1;
			}
		}
	} catch (const std::exception &) {
	}
	P.config.owner = owner.substr(0, MaxOwner);
	P.config.heroName = RetroPartySanitizeName(name);
	if (P.config.heroName.empty()) P.config.heroName = RetroPartySanitizeName(owner);
	if (P.config.heroName.empty()) P.config.heroName = "player";
	P.checkpoints = P.save / "checkpoints";
	// Netplay a chaud (11/12) : une seconde partie de groupe dans le meme processus repart d'un etat vierge.
	P.heroChosen = P.host = false;
	P.outgoing.clear();
	P.incoming.clear();
	P.guests.clear();
	P.bundle.reset();
	P.planExact = P.planHasGame = P.goReceived = P.readySent = P.lobbyActive = P.pumping = false;
	P.planMask = 1;
	P.hostSlot = P.assignedSlot = P.planHostSlot = P.hostSetup = P.seenSetup = P.seenReady = P.seenExpected = 0;
	P.hostFocus = P.seenFocus = -1;
	P.lobbySent = { 0xFF, 0xFF, 0xFF, 0xFF };
	P.pendingPlan.reset();
	P.collecting.reset();
	P.parts.clear();
	P.resumePending = P.autoRequestInFlight = P.levelChanged = P.requestPending = false;
	P.lastLevels = { -1, -1, -1, -1 };
	P.heroSource.clear();
	P.heroSha.clear();
	P.lastError.clear();
	P.phase = 0;
	P.consumed = false;
	P.disabled = false;
	P.offersLoaded = false;
	P.offers.clear();
	P.planStartLevel = 0;
	P.startWarpDone = false;
	P.startWarpSeen = 0;
	if (P.config.adventure) {
		std::error_code error;
		std::filesystem::create_directories(P.adventure, error);
	}
}

bool RetroPartyAutoEntry() { return P.config.autoEntry && !P.disabled; }

// Netplay a chaud (11/12) : fin de la partie du groupe, retour au havre solo : plus d'entree automatique ni de suivi.
void RetroPartyDisable()
{
	P.config.autoEntry = false;
	P.config.adventure = false;
	P.disabled = true;
	P.phase = 0;
}

bool RetroPartyWaitForNetwork()
{
	const uint32_t start = PartyNow();
	while (!net::RetroNetIsActive()) {
		if (RetroCoreIsUnloading()) RetroCoreExit(0);
		if (PartyNow() - start > 30000) {
			P.disabled = true;
			PartyNote("NelfePlay: no RetroArch netplay session; automatic party entry is disabled.");
			return false;
		}
		SDL_Delay(20);
	}
	return true;
}

bool RetroPartyPrepare(GameData *gameData)
{
	if (P.consumed) return false;
	P.consumed = true;
	// nelfeplay.7: lobby screens, the banner and the pump of the present hook
	// last exactly as long as the lobby.
	struct LobbyScope {
		LobbyScope() { P.lobbyActive = true; }
		~LobbyScope()
		{
			P.lobbyActive = false;
			RetroCoreSetBanner({});
		}
	};
	LoadOffers(); // before the Hello (guest) and the plan (host)
	try {
		bool ok = false;
		{
			const LobbyScope scope;
			ok = net::RetroNetIsHost() ? HostLobby() : GuestLobby();
		}
		if (!ok) {
			P.phase = static_cast<uint32_t>(PartyPhaseKind::Error);
			if (P.lastError.empty()) P.lastError = "The party could not be prepared.";
			PartyNote("NelfePlay: " + P.lastError);
			WriteStatus();
			return false;
		}
		if (P.host) ApplyGameSettings(gameData);
		P.phase = static_cast<uint32_t>(PartyPhaseKind::Joining);
		if (!SNetInitializeProvider(SELCONN_RETRO, gameData)) return false;
		return true;
	} catch (const RetroCoreShutdown &) {
		throw;
	} catch (const std::exception &e) {
		P.phase = static_cast<uint32_t>(PartyPhaseKind::Error);
		P.lastError = e.what();
		PartyNote(std::string("NelfePlay: ") + e.what());
		WriteStatus();
		return false;
	}
}

bool RetroPartyEnterGame(GameData *gameData, int *playerId)
{
	if (P.host) {
		ApplyGameSettings(gameData);
		if (!SNetCreateGame(nullptr, nullptr, reinterpret_cast<char *>(gameData), sizeof(*gameData), playerId)) return false;
		for (const auto &[client, info] : P.guests)
			if (info.assigned) SendParty(client, PartyMessage(Msg::Go));
		P.resumePending = P.planExact;
	} else {
		Transport().SetHostSlot(P.planHostSlot);
		bool joined = false;
		for (int attempt = 0; attempt < 6 && !joined; ++attempt) {
			if (RetroCoreIsUnloading()) RetroCoreExit(0);
			char address[] = ""; // the RetroArch session is the address
			joined = SNetJoinGame(address, nullptr, playerId);
		}
		if (!joined) return false;
		RetroCoreLogInfo("party: joined native seat " + std::to_string(*playerId) + ", host seat " + std::to_string(P.planHostSlot));
	}
	P.phase = static_cast<uint32_t>(P.resumePending ? PartyPhaseKind::Resuming : PartyPhaseKind::Playing);
	P.gameStart = 0;
	P.lastSave = 0;
	P.lastAttempt = 0;
	P.lastLevels = { -1, -1, -1, -1 };
	WriteStatus();
	return true;
}

bool RetroPartyHeroChosen() { return P.heroChosen; }

void RetroPartyPresentHook()
{
	if (!P.lobbyActive || P.pumping || !net::RetroNetIsActive()) return;
	try {
		PartyPump();
	} catch (const std::exception &e) {
		P.lastError = e.what();
	}
}

void RetroPartyDialogFocus(int heroClass)
{
	if (P.host && P.hostSetup == 1) P.hostFocus = heroClass;
}

void RetroPartyUpdate()
{
	if (!P.config.autoEntry && !P.config.adventure) return;
	SoloTrack();
	if (!net::RetroNetIsActive()) return;
	try {
		PartyPump();
		if (!gbRunGame || !gbIsMultiplayer) return;
		StartLevelWarp();
		TrackLevels();
		if (net::RetroNetIsHost()) HostInGame();
	} catch (const RetroCoreShutdown &) {
		throw;
	} catch (const std::exception &e) {
		P.lastError = e.what();
	}
}

void RetroPartyCheckpointReleased(bool resume, const std::string &checkpointId, uint8_t seat)
{
	if (!P.config.adventure || resume) return;
	try {
		const Id id = ParseId(checkpointId);
		auto part = ReadLocalPart(id, seat);
		if (net::RetroNetIsHost()) {
			P.collecting = id;
			P.parts.clear();
			P.collectStart = PartyNow();
			P.parts[seat] = std::move(part);
			FinishCollection();
		} else {
			StartTransfer(0, Msg::Part, EncodePart(part), [&](Writer &w) { w.Array(id); });
			Prune(id);
		}
	} catch (const std::exception &e) {
		P.lastError = std::string("Cannot send this seat's part: ") + e.what();
		WriteStatus();
	}
}

void RetroPartyStageExtras(const std::filesystem::path &staging)
{
	if (!P.config.adventure) return;
	pfile_libretro_write_local_hero((staging / "hero.sv").string());
	pfile_libretro_write_local_stash((staging / "stash.sv").string());
	// NelfePlay heroes: the launcher reads this player's hero after each save.
	RetroHavenPublishAdventureHero(P.adventure.string(), (staging / "hero.sv").string());
}

uint32_t RetroPartyPhase() { return P.phase.load(); }
uint32_t RetroPartyFlags()
{
	return (P.config.autoEntry ? 1U : 0U) | (P.config.adventure ? 2U : 0U) | (P.host ? 4U : 0U);
}
uint32_t RetroPartyBundleGeneration() { return P.generation.load(); }
uint32_t RetroPartyResumeKind() { return P.resumeKind.load(); }
uint32_t RetroPartySaveCount() { return P.saves.load(); }
uint32_t RetroPartyLocalSeat() { return P.config.seat; }

} // namespace devilution
