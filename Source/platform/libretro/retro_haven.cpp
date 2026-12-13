// NelfePlay haven mode. Modified from upstream DevilutionX: see docs/NELFEPLAY.md.
#include "platform/libretro/retro_haven.h"
#include "platform/libretro/retro_anim_sociales.h"
#include "platform/libretro/retro_havre_ui.h"
#include "platform/libretro/retro_perf.h"
#include "platform/libretro/retro_expedition.h"
#include "platform/libretro/retro_quetes.h"
#include "platform/libretro/retro_checkpoint_store.h"
#include "platform/libretro/retro_coffre.h"
#include "platform/libretro/retro_frontend.h"
#include "platform/libretro/retro_party.h"
#include "platform/libretro/retro_party_codec.h"
#include "platform/libretro/retro_musique.h"
#include "platform/libretro/retro_village.h"
#include "platform/libretro/retro_ambiance.h"
#include "platform/libretro/retro_evenements.h"
#include "platform/libretro/retro_json.hpp"
#include "platform/libretro/retro_live_group.h"
#include "platform/libretro/retro_taverne.h"
#include "platform/libretro/retro_comptoir.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <SDL.h>
#include <fmt/format.h>

#include "DiabloUI/ui_flags.hpp"
#include "cursor.h"
#include "diablo.h"
#include "diablo_msg.hpp"
#include "effects.h"
#include "items.h"
#include "engine/backbuffer_state.hpp"
#include "gamemenu.h"
#include "engine.h"
#include "engine/render/clx_render.hpp"
#include "engine/render/text_render.hpp"
#include "engine/assets.hpp"
#include "engine/path.h"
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
#include "minitext.h"
#include "monster.h"
#include "msg.h"
#include "pack.h"
#include "pfile.h"
#include "player.h"
#include "stores.h"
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
// Taverne v2 (12/12) : une case gardee libre (cle "keep_clear" d'un interieur) est remplacee par la case libre la plus proche.
Point KeptClear(const std::string &place, Point tile);
namespace {

using checkpoint::Bytes;

constexpr uint32_t MeIntervalMs = 250;
constexpr uint32_t GhostPollMs = 100;
constexpr uint32_t HeroCheckMs = 250;
constexpr uint32_t HeroSettleMs = 1000;
constexpr uint32_t ExpeditionExportMs = 10000; // en expedition, hero.out au plus toutes les 10 s (la vie change sans cesse au combat)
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
	std::string place = "town"; // "town" or an interior id ("tavern", "forge"...): drawn only in the same place
	std::string table;          // interior seat taken by this ghost (empty: none)
	int seat = 0;
	bool seated = false;
	std::string anim; // social animation announced for this ghost (ghosts.json "anim", optional, 11/12)
	// Taverne v2 (11/12, ghosts.json de l'API) : ami du heros local (amitie mutuelle du site), moderateur, assis en virtuel
	// a la table des amis (dans son canal, sans place).
	bool isFriend = false;
	bool moderator = false;
	bool isVirtual = false;
};

// Layout of an interior (assets nelfeplay/<name>.json: the tavern, its
// upstairs rooms, the houses of Tristram).
struct InteriorTable {
	std::string id;
	Point center { -1, -1 };
	std::vector<Point> seats;
	// (12/12, comptoir sans tabourets, demande du user) "stand": true : places DEBOUT contre un comptoir. "face" : [dx, dy]
	// vers le comptoir (le heros s'y tourne) ; "approach" : cases proches cote salle ou le heros qui s'arrete est mene seul
	// a la place libre la plus proche (UpdateCounterApproach). Les places gardent leur table et leur numero (canal BAR,
	// vocal de proximite, me.json : "seated" vrai = a sa place au comptoir).
	bool stand = false;
	Displacement face { 0, 0 };
	std::vector<Point> approach;
};
// A piece of furniture drawn with our own sprite (nelfeplay/.../objects).
// Three ways to stand, chosen by the tile "at":
// - a native object of the map stands there: it carries the furniture (the
//   carrier keeps its type; the furniture gives the look, the animation and,
//   when it says so, the solidity and the extra tiles it takes);
// - no object there: a FREE object is made for it (inert type, never selected,
//   opened, broken or trapped), so the layout places anything anywhere;
// - "layer": "floor": floor decor (rugs), no object at all, drawn after the
//   floor and before everything else, so heroes always walk over it.
// "light" (1-15) adds a fixed light at the tile, baked with the room light.
struct InteriorFurniture {
	Point at { -1, -1 };
	std::string sprite;        // asset path without ".cel" (empty: keep the native look)
	int width = 96;            // sprite width in pixels (the tile is centred in it)
	int frames = 1;            // animation frames (1: still)
	int delay = 1;             // game ticks per frame
	int frame = 1;             // first frame shown
	int solid = -1;            // -1: the carrier's, 0: walkable, 1: blocks
	bool pre = false;          // drawn before the heroes of its tile (stools, benches)
	int lit = -1;              // -1: the carrier's, 0: full bright, 1: darkened by the light
	std::vector<Displacement> blocks; // extra tiles taken, from the anchor (behind it: smaller x + y)
	int light = 0;             // radius of a fixed light at the tile (0: none)
	bool floor = false;        // floor decor (no object, under everything)
	// Pixels added to where the sprite is drawn (never to its tile or the
	// tiles it takes): a wall hanging pushed into the plane of its wall, a
	// hearth set into the wall behind it.
	Displacement offset { 0, 0 };
	// "use": "stash" (11/12) : le COFFRE du heros (retro_coffre.cpp) ; l'objet se vise et s'ouvre comme un objet du jeu (souris ou
	// manette), sous le nom natif « Chest », et ouvre la cachette au lieu de lacher un objet.
	bool stash = false;
	// "id" (11/12, taverne v2) : nom stable du meuble, auquel les calques de retro_taverne.cpp s'accrochent.
	std::string id;
};
struct InteriorLayout {
	bool read = false;
	bool ok = false;
	std::string map;
	Point spawn;
	// The door stands in the parent place ("town", or the id of another
	// interior); "back" is the tile of the parent place in front of it, where
	// the exits lead. Tavern keys: town_door, town_return.
	std::string parent = "town";
	Point door;
	Point back;
	// A WIDE entry (11/12, user: the forge of Griswold is entered by going under its awning): "door_tiles" lists the
	// tiles that open the door besides "door" itself (the band under the awning); each one is taken on the step that
	// goes onto it, even in the middle of a walk. A narrow door (cathedral, tavern, houses) has none.
	std::vector<Point> doorTiles;
	std::vector<Point> exits;
	int ambientLight = 3;
	// "combat": true : dungeon rules in this interior (attacks, spells, barrels broken by a blow); the other
	// interiors keep town rules (the tavern cellar only, decision of 08/12)
	bool combat = false;
	std::string palette; // fixed palette of the room (empty: the random one of the tileset)
	// "palette_tint" [r, g, b] in percent, applied to that palette when the room loads (the dark crypt of Fleshdoom:
	// the cathedral's palette from the player's files, darkened here, no palette file of ours).
	std::array<int, 3> tint { 100, 100, 100 };
	// Palette our own tiles and furniture are painted in (its indices 0-127
	// differ from the cathedral's, 128-255 stay the game's): used only when our
	// tiles loaded, else "palette" (the cathedral's blocks need the cathedral's).
	std::string tilesPalette;
	std::vector<InteriorTable> tables;
	struct Folk {
		std::string id;
		Point tile;
		Displacement offset { 0, 0 }; // "offset" [dx, dy] : screen pixels from the tile (a barman pressed to his counter)
	};
	std::vector<Folk> folk; // interior folk: id ("ogden", "gillian", "farnham"), tile and offset
	// Rooms of a quest gallery (layout "rooms", lot 10b): the targets of each room, taken off the map
	// at the next visit once killed (in this order), and its escort, each one from a number of players.
	struct GalleryRoom {
		std::vector<Point> targets;
		std::vector<int> targetFrom; // [x, y, players]: a target there only from that many players (1 by default)
		std::vector<std::pair<Point, int>> escorts;
	};
	std::vector<GalleryRoom> rooms;
	// Own tiles of the room: <tiles>.cel (new blocks) + <tiles>.min (pieces of
	// the cathedral redrawn with them). Empty or missing: the cathedral's.
	std::string tiles;
	std::vector<InteriorFurniture> furniture;
	// Megatiles of the map that are the outside of the room (the fill around
	// it): drawn black, like the tiles outside the map. Empty: none.
	std::vector<int> voidMegatiles;
	// Generated view of the room (one picture cut into one piece per tile by
	// the lab): the piece each tile shows (its own, numbered past the
	// cathedral's, drawn from <tiles>) and whether it blocks. With a view, every
	// tile outside it is void, and the room is drawn as floor and foliage.
	struct ViewPiece {
		Point at;
		uint16_t piece;
		bool solid;
		uint8_t light; // light of the tile drawn from the view (0 bright .. 15 dark), 255: none
	};
	std::vector<ViewPiece> view;
	// Flames of the view (layout "flames"): a loop of frames, each one the
	// pieces its tiles show (the view repainted at the window of the flame),
	// played at fps; the light within glow tiles of "at" flickers with it.
	struct Flame {
		Point at;
		int fps;
		float glow;
		std::vector<Point> tiles;
		std::vector<std::vector<uint16_t>> frames;
	};
	std::vector<Flame> flames;
	// Partitions of the view seen through (layout "screens", 08/12): when the
	// local hero stands on one of the "when" tiles (behind the partition), its
	// "tiles" show their "pieces" (the partition dithered over what it hides),
	// like the see-through walls of Diablo.
	struct Screen {
		std::vector<Point> tiles;
		std::vector<uint16_t> pieces;
		std::vector<Point> when;
		// "when_seated" (taverne v2, 12/12) : la partition passe aussi en trame quand QUELQU'UN (le heros ou un fantome) est
		// assis a l'une de ces places (l'escalier peint devant la table des amis).
		std::vector<Point> whenSeated;
	};
	std::vector<Screen> screens;
	// "keep_clear" (12/12) : cases ou aucun fantome a l'arret ne se tient (le coffre de la cachette et sa case d'ouverture) :
	// il est montre sur la case libre la plus proche.
	std::vector<Point> keepClear;
	// Light of the heroes, folk and objects of a lit view: never darker than
	// light_floor (0 bright .. 14), and the hero's own halo (radius, 0: none).
	int lightFloor = 4;
	// Fixed lights of a view (windows, 08/12): "lights" [{"at": [x, y], "radius": r}], baked in the room light.
	std::vector<std::pair<Point, int>> lights;
	// Closed gates of a view ("gates" [{"at": [x, y]}], 08/12) : the action next to one says it is closed (the key and
	// the way to the level behind come with the quest).
	std::vector<Point> gates;
	int heroLight = 2;
	// Objects of the game in a view (barrels, buckets, pots, sacks): never
	// painted, the object of the map keeps its type and behaviour (a barrel
	// breaks, a sack opens like a small chest) and takes our sprite, drawn
	// in the palette of the room with the frames of the native one.
	struct Thing {
		Point at;
		std::string sprite;
		int width;
	};
	std::vector<Thing> things;
	// Lines of the grid that block (partitions, railings, inner walls; an
	// inner door is a line left out): [x, y, side] with side N, E, S or W of
	// the tile, kept as the line east (bit 1) or south (bit 2) of a tile.
	std::vector<std::pair<Point, uint8_t>> edges;
	// Ways down from an interior (layout "portals", the two stairs of the
	// cathedral): stepping on one of its tiles asks for the dungeon like the
	// church door of the haven did (portal.json, first level "level"), and the
	// hero walks back to "back".
	struct Portal {
		std::string id;
		// 0: a way down not yet linked to a level of the dungeon: "message" is
		// shown, nothing is asked, the hero walks back.
		int level = 1;
		std::string message;
		std::vector<Point> tiles;
		Point back;
	};
	std::vector<Portal> portals;
	// Diagonal steps allowed although a side tile is solid (layout "passes"
	// [[x0, y0, x1, y1]]): the plan of the room is finer than the tiles (a
	// gap between a stall and a brazier); the lab checks the way is clear.
	std::vector<std::pair<Point, Point>> passes;
	// Points to examine (layout "examine" [{"at": [x, y], "text": "..."}]): the
	// action within one tile shows the text (English, translated by the
	// catalogue of the game); several in reach take turns.
	struct Examine {
		Point at;
		std::string text;
	};
	std::vector<Examine> examine;
	// Other states of the same room (layout "states" {"name": "<asset of its
	// layout>"}, the default one has none): chosen when the hero enters, from
	// player.ini "state.<id>=<name>", kept for the visit.
	std::vector<std::pair<std::string, std::string>> states;
	// Store menu that offers to enter (talk id of the owner standing outside:
	// Smith, Healer, Witch, Barmaid), TalkID::None: none.
	TalkID talk = TalkID::None;
};

// The interiors, in the order of their set levels (SL_NELFE_TAVERN first).
struct InteriorDef {
	_setlevels level;
	const char *id;     // place in me.json and ghosts.json
	const char *layout; // asset of its layout
};
constexpr InteriorDef InteriorDefs[] = {
	{ SL_NELFE_TAVERN, "tavern", "nelfeplay\\rising_sun_tavern.json" },
	{ SL_NELFE_UPSTAIRS, "upstairs", "nelfeplay\\rising_sun_upstairs.json" },
	{ SL_NELFE_FORGE, "forge", "nelfeplay\\griswold_forge.json" },
	{ SL_NELFE_HEALER, "healer", "nelfeplay\\pepin_house.json" },
	{ SL_NELFE_WITCH, "witch", "nelfeplay\\adria_shack.json" },
	{ SL_NELFE_GILLIAN, "gillian", "nelfeplay\\gillian_house.json" },
	{ SL_NELFE_CELLAR, "cellar", "nelfeplay\\rising_sun_cellar.json" },
	{ SL_NELFE_CATHEDRAL, "cathedral", "nelfeplay\\tristram_cathedral.json" },
	{ SL_NELFE_ADRIA_CELLAR, "adria_cellar", "nelfeplay\\adria_cellar.json" },
	{ SL_NELFE_GALERIE, "galerie", "nelfeplay\\gillian_galerie.json" },
	{ SL_NELFE_CRYPTE, "crypte", "nelfeplay\\fleshdoom_crypte.json" },
};
constexpr size_t InteriorCount = std::size(InteriorDefs);
static_assert(InteriorCount == SL_NELFE_LAST_INTERIOR - SL_NELFE_FIRST_INTERIOR + 1, "one layout per interior level");
static_assert(SL_NELFE_LAST_INTERIOR < NUMLEVELS, "interior levels fit the per-level tables");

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
	uint32_t lastHeroExport = 0;
	std::filesystem::file_time_type ghostsTime {};
	uintmax_t ghostsSize = 0;
	std::vector<Ghost> ghosts;
	std::vector<Label> labels;
	int lastPortal = -1;
	uint32_t lastPortalAt = 0;
	std::string state;
	std::string place; // where the hero is: "town", an interior id, or "" (loading)
	// A store opened while the hero stood on this door: the door waits until he
	// steps off it (he came to talk, not to enter).
	Point doorHold { -1, -1 };
	// Tile where the hero last stood (CheckTriggers): a way is taken only by stepping onto it.
	Point standLast { -1, -1 };
	Point aheadLast { -1, -1 }; // the door or exit taken from the tile in front of it (RetroHavenCheckDoorAhead)
	std::string aheadPlace; // where aheadLast was taken: back in another place it no longer counts (11/12)
	// Interior seat reserved by the hero (walking to it, then seated).
	int seatTable = -1;
	int seatNumber = 0;
	bool seated = false;
	uint32_t seatReservedAt = 0;
	// Comptoir (12/12) : le heros arrete sur une case d'approche est mene a une place libre, seulement s'il est arme : il
	// l'est hors des cases du comptoir, desarme quand il quitte une place (un seul geste le libere, jamais repris en
	// passant par les cases voisines) ; immobile depuis counterStillSince sur counterStillTile.
	bool counterArmed = true;
	Point counterStillTile { -1, -1 };
	uint32_t counterStillSince = 0;
	bool counterFullLogged = false;
	// (13/12, retour du user : « quand je suis au bar il faudrait que j'avance d'un pas en sa direction ») : la place du
	// comptoir tenue ou quittee (case et decalage `seat_offsets` vers le comptoir) ; le decalage se prend le long du dernier
	// pas vers la place et se rend le long du premier pas qui la quitte (RetroHavenPlayerOffset), jamais d'un coup.
	Point counterAnchor { -1, -1 };
	Displacement counterNudge { 0, 0 };
	// Gillian's gallery (lot 10b): skeleton captains on the map at this visit (-1: not there yet), those
	// killed at earlier visits (taken off the map), the most killed in all.
	int galleryPlaced = -1;
	int galleryBase = 0;
	int galleryKilled = 0;
	// Per room at this visit: its captains on the map (monster slots) and the captains left out for a smaller
	// party (`stand`), which count as killed once the room's captains are dead (10/12, WoW-like scaling).
	struct GalleryRoomLive {
		std::vector<int> captains;
		int stand = 0;
	};
	std::vector<GalleryRoomLive> galleryLive;
	// The crypt of Fleshdoom (lot 10b): the boss on the map at this visit (monster slot, -1: not yet),
	// his cry heard, his death counted.
	int cryptBoss = -1;
	bool cryptPrepared = false;
	bool cryptYelled = false;
	bool cryptDone = false;
	// The hero fell in the haven: when he wakes up in the tavern (0: he did not).
	uint32_t reviveAt = 0;
	// Person of an interior under the cursor or targeted by the gamepad (its id).
	std::string hoverFolk;
	Point hoverTile { -1, -1 };
	// Keys of the haven for the API (state.out.json), and the states of interiors set during this session.
	std::map<std::string, std::string> ownedKeys;
	std::map<std::string, std::string> sessionStates;
	// Person the hero walks to, to talk to it on arrival (like CMD_TALKXY of the town).
	std::string pendingTalk;
	Point pendingTile { -1, -1 };
	uint32_t pendingAt = 0;
};

HavenState H;

// (1249h, retour du user : « en remontant du cellier, la case 20,25 le renvoyait en bas ») Un pas demande dans l'ancien
// lieu (CMD_WALKXY de la manette ou du clic, vers la sortie) est mis en attente pendant le chargement du nouveau lieu
// puis rejoue LA-BAS avec les memes coordonnees : du cellier (sortie 22,26) a la taverne (arrivee 20,25), il menait sur
// la trappe 21,26 et le heros redescendait. Au depart d'une porte du havre et a l'arrivee, le chemin et l'action sont
// vides, et un CMD_WALKXY du heros est ignore tant que le changement de lieu est en cours et pendant les 4 premiers tours
// de jeu du nouveau lieu (les messages mis en attente pendant le chargement y sont rejoues ; des tours et non des ms : le
// banc sans ecran joue plus vite que le temps reel).
bool WalkDropPending = false;
uint32_t WalkDropPendingAt = 0;
int WalkDropTicks = 0;

void ForgetWalk()
{
	if (MyPlayer == nullptr) return;
	ClrPlrPath(*MyPlayer);
	MyPlayer->destAction = ACTION_NONE;
}

void BeginPlaceChange()
{
	ForgetWalk();
	WalkDropPending = true;
	WalkDropPendingAt = SDL_GetTicks();
}
InteriorLayout Interiors[InteriorCount];
// Other states of the interiors (layout "states"), read when first chosen, by
// asset; and the state of each interior for the current visit (nullptr: its
// default layout).
std::map<std::string, InteriorLayout> InteriorStates;
std::array<const InteriorLayout *, InteriorCount> InteriorState {};
// Tile where the hero appears in the interior being loaded, instead of its
// spawn: going down the tavern stairs from the upstairs rooms.
std::optional<Point> InteriorSpawn;

// Index of the interior of a set level, -1: not an interior.
int InteriorIndex(_setlevels level)
{
	return IsNelfeInterior(level) ? static_cast<int>(level - SL_NELFE_FIRST_INTERIOR) : -1;
}

int InteriorIndex(std::string_view id)
{
	for (size_t i = 0; i < InteriorCount; i++)
		if (id == InteriorDefs[i].id) return static_cast<int>(i);
	return -1;
}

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

// me.json (4 times a second) is written by a small writer thread (12/12, slowdowns of the haven): the engine thread only
// hands the text over. Its atomic write (temporary file, then rename) held the engine thread 3 ms at each write and up to
// 60 ms now and then (busy disk, antivirus), a hitch of several frames. Only the last text waits; it is written before
// the thread stops (RetroHavenStopWriter: end of the game, StopEngine). Never destroyed (a joinable std::thread in a
// static at the unloading of the DLL would end the process).
struct MeWriter {
	std::mutex lock;
	std::condition_variable wake;
	std::thread thread;
	std::filesystem::path path;
	std::string text;
	bool pending = false;
	bool stop = false;
};

MeWriter &Writer()
{
	static MeWriter *writer = new MeWriter();
	return *writer;
}

void WriterLoop()
{
	MeWriter &w = Writer();
	std::unique_lock<std::mutex> guard(w.lock);
	while (true) {
		w.wake.wait(guard, [&] { return w.pending || w.stop; });
		if (w.pending) {
			const std::filesystem::path path = w.path;
			const std::string text = std::move(w.text);
			w.pending = false;
			guard.unlock();
			QuickAtomicWrite(path, text);
			guard.lock();
		} else {
			return;
		}
	}
}

void PostMe(const std::filesystem::path &path, std::string text)
{
	MeWriter &w = Writer();
	{
		const std::lock_guard<std::mutex> guard(w.lock);
		w.path = path;
		w.text = std::move(text);
		w.pending = true;
		if (!w.thread.joinable()) {
			w.stop = false;
			try {
				w.thread = std::thread(WriterLoop);
			} catch (const std::exception &) {
				w.pending = false; // no thread: written here, as before
				QuickAtomicWrite(w.path, w.text);
				return;
			}
		}
	}
	w.wake.notify_one();
}

void StopWriter()
{
	MeWriter &w = Writer();
	{
		const std::lock_guard<std::mutex> guard(w.lock);
		if (!w.thread.joinable()) return;
		w.stop = true;
	}
	w.wake.notify_one();
	w.thread.join();
	const std::lock_guard<std::mutex> guard(w.lock);
	w.thread = std::thread();
	w.stop = false;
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

using haven_json::JsonReader;
using haven_json::JsonValue;
using haven_json::NumberOr;
using haven_json::TextOr;

// Where the hero stands: "town", an interior id, or empty (between two levels,
// or a level that is not a haven place).
const char *CurrentPlace()
{
	if (setlevel) {
		const int index = InteriorIndex(setlvlnum);
		return index >= 0 ? InteriorDefs[index].id : "";
	}
	return leveltype == DTYPE_TOWN ? "town" : "";
}

// Layout of the interior the hero is in (read and valid), nullptr elsewhere.
const InteriorLayout *Here()
{
	if (!H.active || !setlevel) return nullptr;
	const int index = InteriorIndex(setlvlnum);
	if (index < 0 || !Interiors[index].ok) return nullptr;
	if (InteriorState[index] != nullptr) return InteriorState[index];
	return &Interiors[index];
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
		// Place (absent or unknown: town, the format before the interiors). A
		// ghost that changed place appears at its new position, it never slides.
		std::string place = TextOr(item, "place");
		if (InteriorIndex(place) < 0) place = "town";
		if (ghost.placed && ghost.place != place) ghost.placed = false;
		ghost.place = std::move(place);
		ghost.table = ghost.place != "town" ? TextOr(item, "table") : std::string();
		ghost.seat = ghost.table.empty() ? 0 : NumberOr(item, "seat", 0);
		const JsonValue *seated = item.Get("seated");
		ghost.seated = !ghost.table.empty() && seated != nullptr && seated->kind == JsonValue::Bool && seated->boolean;
		ghost.anim = TextOr(item, "anim"); // facultatif : pose ou geste social (retro_anim_sociales.cpp), inconnu = rien
		const auto flag = [&](const char *key) {
			const JsonValue *v = item.Get(key);
			return v != nullptr && v->kind == JsonValue::Bool && v->boolean;
		};
		ghost.isFriend = flag("friend");
		ghost.moderator = flag("moderator");
		ghost.isVirtual = !ghost.table.empty() && flag("virtual");
		if (ghost.isVirtual) ghost.seated = false; // en virtuel : dans le canal de la table, jamais a une place
		if (!ghost.moving) {
			const Point kept = KeptClear(ghost.place, { ghost.targetX, ghost.targetY });
			ghost.targetX = kept.x;
			ghost.targetY = kept.y;
		}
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
	Displacement offset { 0, 0 };
	TalkID talk = TalkID::None;
	const char *cel = nullptr;
	const char *name = nullptr; // shown above him when the hero is near (translated when drawn)
	const char *line = nullptr; // what he says when spoken to, without a store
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
	} else if (id == "tremain") {
		// The priest of the cathedral (cut content of Diablo: its sprite is in
		// the player's DIABDAT.MPQ, never shipped). His menu and his recorded
		// line are those of the village (RetroFolkOpen, user, 09/12).
		npc.talk = TalkID::None;
		npc.cel = "towners\\priest\\priest8";
		npc.frames = 33;
		npc.delayMs = 150;
		npc.name = N_("Tremain");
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

template <typename FolkList>
void LoadTavernFolk(const FolkList &folk)
{
	FreeTavernFolk();
	if (HeadlessMode) return;
	for (const auto &f : folk) {
		TavernNpc npc;
		if (!NpcKind(f.id, npc)) continue;
		// A person the living village moves is drawn by the village, never twice.
		if (VillageReplacesFolk(f.id)) continue;
		// Tremain died (lot 10): he is no longer in his cathedral.
		if (RetroFolkGone(f.id)) continue;
		npc.tile = f.tile;
		npc.offset = f.offset;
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
		// Tremain dies when his last line ends (lot 10): no longer drawn.
		if (RetroFolkGone(npc.id) && !qtextflag) continue;
		const ClxSpriteList list = *npc.sprites;
		const uint32_t count = std::max<uint32_t>(1, std::min<uint32_t>(list.numSprites(), npc.frames));
		// Back and forth through the idle frames, like the town animation.
		const uint32_t step = (now / static_cast<uint32_t>(npc.delayMs)) % (2 * count);
		const uint32_t frame = step < count ? step : 2 * count - 1 - step;
		const Point at = targetBufferPosition + Displacement { -CalculateWidth2(96), 0 } + npc.offset;
		// Under the cursor or targeted: the outline of the townspeople of the game (no floating name, lot 11).
		if (H.hoverFolk == npc.id) ClxDrawOutlineSkipColorZero(out, RetroHavenUiOutline(npc.id, 166), at, list[frame]);
		ClxDrawLight(out, at, list[frame]);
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

// ---------------------------------------------------------------- interiors
bool PointFrom(const JsonValue *value, Point &out, size_t first = 0)
{
	if (value == nullptr || value->kind != JsonValue::Array || value->items.size() < first + 2) return false;
	const JsonValue &x = value->items[first];
	const JsonValue &y = value->items[first + 1];
	if (x.kind != JsonValue::Number || y.kind != JsonValue::Number) return false;
	out = { static_cast<int>(std::lround(x.number)), static_cast<int>(std::lround(y.number)) };
	return out.x > 0 && out.y > 0 && out.x < MAXDUNX - 1 && out.y < MAXDUNY - 1;
}

TalkID TalkFromText(const std::string &text)
{
	if (text == "smith") return TalkID::Smith;
	if (text == "healer") return TalkID::Healer;
	if (text == "witch") return TalkID::Witch;
	if (text == "barmaid") return TalkID::Barmaid;
	return TalkID::None;
}

// The layout travels with the map in our assets. Read once; anything wrong
// keeps the interior closed (its door does nothing).
// The layout of an interior (or of one of its states) read from an asset;
// anything wrong leaves it not ok.
void ParseInterior(size_t index, const char *asset, InteriorLayout &layout)
{
	const std::string name = InteriorDefs[index].id;
	try {
		if (!FindAsset(asset).ok()) {
			RetroCoreLogInfo("Haven: no " + name + " in the assets, its door stays closed.");
			return;
		}
		size_t size = 0;
		auto data = LoadFileInMem<char>(asset, &size);
		const std::string text(data.get(), size);
		JsonValue root;
		if (!JsonReader(text).Parse(root) || root.kind != JsonValue::Object) throw std::runtime_error("unreadable layout");
		layout.map = TextOr(root, "map");
		if (layout.map.empty() || !FindAsset(layout.map).ok()) throw std::runtime_error("map missing");
		if (const std::string parent = TextOr(root, "parent"); !parent.empty()) layout.parent = parent;
		if (layout.parent != "town" && (InteriorIndex(layout.parent) < 0 || InteriorDefs[InteriorIndex(layout.parent)].id == name))
			throw std::runtime_error("unknown parent " + layout.parent);
		// The tavern says town_door/town_return; the other interiors door/return.
		const bool door = PointFrom(root.Get("door"), layout.door) || PointFrom(root.Get("town_door"), layout.door);
		const bool back = PointFrom(root.Get("return"), layout.back) || PointFrom(root.Get("town_return"), layout.back);
		if (!PointFrom(root.Get("spawn"), layout.spawn) || !door || !back)
			throw std::runtime_error("spawn or door missing");
		if (const JsonValue *band = root.Get("door_tiles"); band != nullptr && band->kind == JsonValue::Array)
			for (const auto &item : band->items)
				if (Point at; PointFrom(&item, at) && at != layout.door) layout.doorTiles.push_back(at);
		layout.ambientLight = std::clamp(NumberOr(root, "ambient_light", 3), 0, 15);
		if (const JsonValue *c = root.Get("combat"); c != nullptr && c->kind == JsonValue::Bool) layout.combat = c->boolean;
		if (const JsonValue *rooms = root.Get("rooms"); rooms != nullptr && rooms->kind == JsonValue::Array) {
			for (const auto &item : rooms->items) {
				InteriorLayout::GalleryRoom room;
				if (const JsonValue *t = item.Get("targets"); t != nullptr && t->kind == JsonValue::Array)
					for (const auto &p : t->items)
						if (Point at; PointFrom(&p, at)) {
							room.targets.push_back(at);
							room.targetFrom.push_back(p.items.size() > 2 && p.items[2].kind == JsonValue::Number ? static_cast<int>(p.items[2].number) : 1);
						}
				if (const JsonValue *e = item.Get("escorts"); e != nullptr && e->kind == JsonValue::Array)
					for (const auto &p : e->items)
						if (Point at; PointFrom(&p, at)) room.escorts.push_back({ at, p.items.size() > 2 && p.items[2].kind == JsonValue::Number ? static_cast<int>(p.items[2].number) : 1 });
				layout.rooms.push_back(std::move(room));
			}
		}
		if (const JsonValue *t = root.Get("palette_tint"); t != nullptr && t->kind == JsonValue::Array && t->items.size() == 3)
			for (size_t c = 0; c < 3; c++)
				if (t->items[c].kind == JsonValue::Number) layout.tint[c] = std::clamp(static_cast<int>(t->items[c].number), 0, 200);
		layout.palette = TextOr(root, "palette");
		if (!layout.palette.empty() && !FindAsset(layout.palette).ok()) layout.palette.clear();
		layout.tilesPalette = TextOr(root, "tiles_palette");
		if (!layout.tilesPalette.empty() && !FindAsset(layout.tilesPalette).ok()) {
			RetroCoreLogInfo("Haven: " + name + " tiles palette missing (" + layout.tilesPalette + ").");
			layout.tilesPalette.clear();
		}
		layout.talk = TalkFromText(TextOr(root, "talk"));
		if (const JsonValue *exits = root.Get("exits"); exits != nullptr && exits->kind == JsonValue::Array) {
			for (const auto &item : exits->items) {
				Point exit;
				if (layout.exits.size() < MAXTRIGGERS && PointFrom(&item, exit)) layout.exits.push_back(exit);
			}
		}
		if (const JsonValue *tables = root.Get("tables"); tables != nullptr && tables->kind == JsonValue::Array) {
			for (const auto &item : tables->items) {
				if (item.kind != JsonValue::Object) continue;
				InteriorTable table;
				table.id = TextOr(item, "id");
				PointFrom(item.Get("center"), table.center);
				if (const JsonValue *seats = item.Get("seats"); seats != nullptr && seats->kind == JsonValue::Array) {
					for (const auto &seat : seats->items) {
						Point tile;
						if (PointFrom(&seat, tile)) table.seats.push_back(tile);
					}
				}
				if (const JsonValue *stand = item.Get("stand"); stand != nullptr && stand->kind == JsonValue::Bool) table.stand = stand->boolean;
				if (const JsonValue *face = item.Get("face"); face != nullptr && face->kind == JsonValue::Array && face->items.size() >= 2
				    && face->items[0].kind == JsonValue::Number && face->items[1].kind == JsonValue::Number)
					table.face = { std::clamp(static_cast<int>(std::lround(face->items[0].number)), -1, 1),
						std::clamp(static_cast<int>(std::lround(face->items[1].number)), -1, 1) };
				if (const JsonValue *approach = item.Get("approach"); approach != nullptr && approach->kind == JsonValue::Array) {
					for (const auto &at : approach->items) {
						Point tile;
						if (PointFrom(&at, tile)) table.approach.push_back(tile);
					}
				}
				if (table.stand && table.face == Displacement { 0, 0 }) table.stand = false; // sans "face", une table ordinaire
				if (!table.id.empty() && !table.seats.empty()) layout.tables.push_back(std::move(table));
			}
		}
		if (const JsonValue *folk = root.Get("folk"); folk != nullptr && folk->kind == JsonValue::Array) {
			for (const auto &item : folk->items) {
				Point tile;
				if (item.kind != JsonValue::Object || !PointFrom(item.Get("at"), tile)) continue;
				Displacement offset { 0, 0 };
				if (const JsonValue *o = item.Get("offset"); o != nullptr && o->kind == JsonValue::Array && o->items.size() >= 2
				    && o->items[0].kind == JsonValue::Number && o->items[1].kind == JsonValue::Number) {
					offset = { std::clamp(static_cast<int>(std::lround(o->items[0].number)), -32, 32),
						std::clamp(static_cast<int>(std::lround(o->items[1].number)), -16, 16) };
				}
				layout.folk.push_back({ TextOr(item, "id"), tile, offset });
			}
		}
		layout.tiles = TextOr(root, "tiles");
		if (const JsonValue *furniture = root.Get("furniture"); furniture != nullptr && furniture->kind == JsonValue::Array) {
			for (const auto &item : furniture->items) {
				if (item.kind != JsonValue::Object) continue;
				InteriorFurniture f;
				if (!PointFrom(item.Get("at"), f.at)) continue;
				f.sprite = TextOr(item, "sprite");
				f.width = std::clamp(NumberOr(item, "width", 96), 64, 256);
				f.frames = std::clamp(NumberOr(item, "frames", 1), 1, 64);
				f.delay = std::clamp(NumberOr(item, "delay", 1), 1, 100);
				f.frame = std::clamp(NumberOr(item, "frame", 1), 1, f.frames);
				f.solid = std::clamp(NumberOr(item, "solid", -1), -1, 1);
				f.pre = NumberOr(item, "pre", 0) != 0;
				f.lit = std::clamp(NumberOr(item, "lit", -1), -1, 1);
				f.light = std::clamp(NumberOr(item, "light", 0), 0, 15);
				f.floor = TextOr(item, "layer") == "floor";
				f.stash = TextOr(item, "use") == "stash";
				f.id = TextOr(item, "id");
				if (const JsonValue *offset = item.Get("offset"); offset != nullptr && offset->kind == JsonValue::Array && offset->items.size() >= 2
				    && offset->items[0].kind == JsonValue::Number && offset->items[1].kind == JsonValue::Number) {
					f.offset = { std::clamp(static_cast<int>(std::lround(offset->items[0].number)), -96, 96),
						std::clamp(static_cast<int>(std::lround(offset->items[1].number)), -96, 96) };
				}
				if (const JsonValue *blocks = item.Get("blocks"); blocks != nullptr && blocks->kind == JsonValue::Array) {
					for (const auto &block : blocks->items) {
						if (block.kind != JsonValue::Array || block.items.size() < 2 || block.items[0].kind != JsonValue::Number
						    || block.items[1].kind != JsonValue::Number)
							continue;
						const Displacement d { static_cast<int>(std::lround(block.items[0].number)), static_cast<int>(std::lround(block.items[1].number)) };
						if (std::abs(d.deltaX) <= 4 && std::abs(d.deltaY) <= 4 && (d.deltaX != 0 || d.deltaY != 0)) f.blocks.push_back(d);
					}
				}
				layout.furniture.push_back(std::move(f));
			}
		}
		if (const JsonValue *voids = root.Get("void"); voids != nullptr && voids->kind == JsonValue::Array) {
			for (const auto &item : voids->items)
				if (item.kind == JsonValue::Number && item.number >= 1 && item.number <= 65535) layout.voidMegatiles.push_back(static_cast<int>(item.number));
		}
		if (const JsonValue *view = root.Get("view"); view != nullptr && view->kind == JsonValue::Array) {
			for (const auto &item : view->items) {
				if (item.kind != JsonValue::Array || item.items.size() < 4) continue;
				bool numbers = true;
				for (size_t k = 0; k < 4; k++) numbers = numbers && item.items[k].kind == JsonValue::Number;
				if (!numbers) continue;
				const int x = static_cast<int>(item.items[0].number), y = static_cast<int>(item.items[1].number);
				const int piece = static_cast<int>(item.items[2].number);
				if (x < 0 || y < 0 || x >= MAXDUNX || y >= MAXDUNY || piece < 1 || piece >= MAXTILES) throw std::runtime_error("view piece out of range");
				const bool lit = item.items.size() >= 5 && item.items[4].kind == JsonValue::Number;
				const uint8_t light = lit ? static_cast<uint8_t>(std::clamp(static_cast<int>(item.items[4].number), 0, LightsMax - 1)) : 255;
				layout.view.push_back({ Point { x, y }, static_cast<uint16_t>(piece), item.items[3].number != 0, light });
			}
			if (layout.view.empty() || layout.tiles.empty()) throw std::runtime_error("view without pieces or tiles");
		}
		layout.lightFloor = std::clamp(NumberOr(root, "light_floor", 4), 0, LightsMax - 1);
		if (const JsonValue *gates = root.Get("gates"); gates != nullptr && gates->kind == JsonValue::Array) {
			for (const auto &item : gates->items) {
				Point at;
				if (item.kind == JsonValue::Object && PointFrom(item.Get("at"), at)) layout.gates.push_back(at);
			}
		}
		if (const JsonValue *lights = root.Get("lights"); lights != nullptr && lights->kind == JsonValue::Array) {
			for (const auto &item : lights->items) {
				Point at;
				if (item.kind == JsonValue::Object && PointFrom(item.Get("at"), at))
					layout.lights.emplace_back(at, std::clamp(NumberOr(item, "radius", 6), 1, 14));
			}
		}
		layout.heroLight = std::clamp(NumberOr(root, "hero_light", 2), 0, 15);
		if (const JsonValue *things = root.Get("things"); things != nullptr && things->kind == JsonValue::Array) {
			for (const auto &item : things->items) {
				InteriorLayout::Thing thing;
				if (item.kind != JsonValue::Object || !PointFrom(item.Get("at"), thing.at)) continue;
				thing.sprite = TextOr(item, "sprite");
				thing.width = std::clamp(NumberOr(item, "width", 96), 64, 256);
				if (!thing.sprite.empty()) layout.things.push_back(std::move(thing));
			}
		}
		if (const JsonValue *flames = root.Get("flames"); flames != nullptr && flames->kind == JsonValue::Array) {
			for (const auto &item : flames->items) {
				if (item.kind != JsonValue::Object) continue;
				InteriorLayout::Flame flame;
				if (!PointFrom(item.Get("at"), flame.at)) continue;
				flame.fps = std::clamp(NumberOr(item, "fps", 8), 1, 30);
				const JsonValue *glow = item.Get("glow");
				flame.glow = glow != nullptr && glow->kind == JsonValue::Number ? static_cast<float>(std::clamp(glow->number, 0.0, 8.0)) : 2.0F;
				if (const JsonValue *tiles = item.Get("tiles"); tiles != nullptr && tiles->kind == JsonValue::Array) {
					for (const auto &t : tiles->items) {
						Point tile;
						if (!PointFrom(&t, tile) || tile.x < 0 || tile.y < 0 || tile.x >= MAXDUNX || tile.y >= MAXDUNY) throw std::runtime_error("flame tile out of range");
						flame.tiles.push_back(tile);
					}
				}
				if (const JsonValue *frames = item.Get("frames"); frames != nullptr && frames->kind == JsonValue::Array) {
					for (const auto &f : frames->items) {
						if (f.kind != JsonValue::Array || f.items.size() != flame.tiles.size()) throw std::runtime_error("flame frame of another size");
						std::vector<uint16_t> pieces;
						for (const auto &v : f.items) {
							const int piece = v.kind == JsonValue::Number ? static_cast<int>(v.number) : 0;
							if (piece < 1 || piece >= MAXTILES) throw std::runtime_error("flame piece out of range");
							pieces.push_back(static_cast<uint16_t>(piece));
						}
						flame.frames.push_back(std::move(pieces));
					}
				}
				if (!flame.frames.empty() && !flame.tiles.empty()) layout.flames.push_back(std::move(flame));
			}
		}
		if (const JsonValue *screens = root.Get("screens"); screens != nullptr && screens->kind == JsonValue::Array) {
			for (const auto &item : screens->items) {
				if (item.kind != JsonValue::Object) continue;
				InteriorLayout::Screen screen;
				auto points = [](const JsonValue *list, std::vector<Point> &out) {
					if (list == nullptr || list->kind != JsonValue::Array) return;
					for (const auto &t : list->items) {
						Point tile;
						if (!PointFrom(&t, tile)) throw std::runtime_error("screen tile out of range");
						out.push_back(tile);
					}
				};
				points(item.Get("tiles"), screen.tiles);
				points(item.Get("when"), screen.when);
				points(item.Get("when_seated"), screen.whenSeated);
				if (const JsonValue *pieces = item.Get("pieces"); pieces != nullptr && pieces->kind == JsonValue::Array) {
					for (const auto &v : pieces->items) {
						const int piece = v.kind == JsonValue::Number ? static_cast<int>(v.number) : 0;
						if (piece < 1 || piece >= MAXTILES) throw std::runtime_error("screen piece out of range");
						screen.pieces.push_back(static_cast<uint16_t>(piece));
					}
				}
				if (screen.pieces.size() != screen.tiles.size()) throw std::runtime_error("screen pieces and tiles differ");
				if (!screen.tiles.empty() && (!screen.when.empty() || !screen.whenSeated.empty())) layout.screens.push_back(std::move(screen));
			}
		}
		if (const JsonValue *clear = root.Get("keep_clear"); clear != nullptr && clear->kind == JsonValue::Array) {
			for (const auto &t : clear->items) {
				Point tile;
				if (PointFrom(&t, tile)) layout.keepClear.push_back(tile);
			}
		}
		if (const JsonValue *edges = root.Get("edges"); edges != nullptr && edges->kind == JsonValue::Array) {
			for (const auto &item : edges->items) {
				if (item.kind != JsonValue::Array || item.items.size() < 3 || item.items[0].kind != JsonValue::Number
				    || item.items[1].kind != JsonValue::Number || item.items[2].kind != JsonValue::String)
					continue;
				Point at { static_cast<int>(item.items[0].number), static_cast<int>(item.items[1].number) };
				const std::string &side = item.items[2].text;
				// West and north are the east and south lines of the neighbour.
				if (side == "W") at.x--;
				if (side == "N") at.y--;
				const uint8_t bit = (side == "E" || side == "W") ? 1 : ((side == "S" || side == "N") ? 2 : 0);
				if (bit == 0 || at.x < 0 || at.y < 0 || at.x >= MAXDUNX - 1 || at.y >= MAXDUNY - 1) throw std::runtime_error("edge out of range");
				layout.edges.emplace_back(at, bit);
			}
		}
		if (const JsonValue *portals = root.Get("portals"); portals != nullptr && portals->kind == JsonValue::Array) {
			for (const auto &item : portals->items) {
				if (item.kind != JsonValue::Object) continue;
				InteriorLayout::Portal portal;
				portal.id = TextOr(item, "id");
				portal.level = std::clamp(NumberOr(item, "level", 1), 0, 16);
				if (!PointFrom(item.Get("back"), portal.back)) throw std::runtime_error("portal without its way back");
				if (const JsonValue *tiles = item.Get("tiles"); tiles != nullptr && tiles->kind == JsonValue::Array) {
					for (const auto &t : tiles->items) {
						Point tile;
						if (!PointFrom(&t, tile)) throw std::runtime_error("portal tile out of range");
						if (tile == portal.back) throw std::runtime_error("portal tile on its way back");
						portal.tiles.push_back(tile);
					}
				}
				portal.message = TextOr(item, "message");
				if (portal.level == 0 && portal.message.empty()) portal.message = "...";
				if (!portal.tiles.empty()) layout.portals.push_back(std::move(portal));
			}
		}
		if (const JsonValue *passes = root.Get("passes"); passes != nullptr && passes->kind == JsonValue::Array) {
			for (const auto &item : passes->items) {
				Point from, to;
				if (!PointFrom(&item, from, 0) || !PointFrom(&item, to, 2)) continue;
				if (std::abs(from.x - to.x) != 1 || std::abs(from.y - to.y) != 1) continue;
				layout.passes.emplace_back(from, to);
			}
		}
		if (const JsonValue *examine = root.Get("examine"); examine != nullptr && examine->kind == JsonValue::Array) {
			for (const auto &item : examine->items) {
				InteriorLayout::Examine point;
				if (item.kind != JsonValue::Object || !PointFrom(item.Get("at"), point.at)) continue;
				point.text = TextOr(item, "text");
				if (!point.text.empty()) layout.examine.push_back(std::move(point));
			}
		}
		if (const JsonValue *states = root.Get("states"); states != nullptr && states->kind == JsonValue::Object) {
			for (const auto &[state, asset] : states->fields)
				if (asset.kind == JsonValue::String && !asset.text.empty()) layout.states.emplace_back(state, asset.text);
		}
		// The tavern keeps its former rule: tables are part of its layout (not
		// yet those of a generated view).
		if (layout.exits.empty() || (index == 0 && layout.tables.empty() && layout.view.empty())) throw std::runtime_error("no exit or no table");
		layout.ok = true;
		if (asset == InteriorDefs[index].layout) RetroTaverneParse(index, root); // taverne v2 : canaux, couverts, zones
	} catch (const std::exception &e) {
		layout.ok = false;
		RetroCoreLogInfo("Haven: " + name + " layout refused: " + e.what());
	}
}

const InteriorLayout &ReadInterior(size_t index)
{
	InteriorLayout &layout = Interiors[index];
	if (layout.read) return layout;
	layout.read = true;
	ParseInterior(index, InteriorDefs[index].layout, layout);
	return layout;
}

// An interior can be entered when its layout is valid and its parent place too
// (the upstairs rooms need the tavern).
bool InteriorAvailable(size_t index)
{
	if (!H.active || gbIsMultiplayer) return false;
	for (int depth = 0; depth < static_cast<int>(InteriorCount); depth++) {
		const InteriorLayout &layout = ReadInterior(index);
		if (!layout.ok) return false;
		if (layout.parent == "town") return true;
		index = static_cast<size_t>(InteriorIndex(layout.parent));
	}
	return false; // a loop of parents
}

// The town tile in front of the house that holds this interior (the tavern
// for its upstairs rooms): where an exported hero stands.
Point TownTileOf(size_t index)
{
	for (int depth = 0; depth < static_cast<int>(InteriorCount); depth++) {
		const InteriorLayout &layout = ReadInterior(index);
		if (!layout.ok) break;
		if (layout.parent == "town") return layout.back;
		index = static_cast<size_t>(InteriorIndex(layout.parent));
	}
	return { 55, 64 };
}

int TileDistance(Point a, Point b)
{
	return std::max(std::abs(a.x - b.x), std::abs(a.y - b.y));
}

Point GhostTile(const Ghost &ghost)
{
	return { static_cast<int>(std::lround(ghost.x)), static_cast<int>(std::lround(ghost.y)) };
}

// Seats are those of the interior the hero is in: a seat reserved there is
// released as soon as the hero changes place (RetroHavenUpdate).
bool SeatTaken(const InteriorLayout &room, int table, int seat)
{
	const InteriorTable &t = room.tables[table];
	const Point tile = t.seats[seat - 1];
	const char *place = CurrentPlace();
	for (const Ghost &ghost : H.ghosts) {
		if (ghost.place != place) continue;
		if ((ghost.table == t.id && ghost.seat == seat) || GhostTile(ghost) == tile) return true;
	}
	for (const TavernNpc &npc : TavernFolk)
		if (npc.tile == tile) return true;
	return false;
}

// (retours 226, user : « quand je me releve d'une chaise, le sprite n'est plus cale sur la chaise ») Une place decalee
// (seat_offsets : chaise_principale [28,0], table ronde [0,-12]...) dessine le heros avec ce decalage tant qu'il est
// assis ; ReleaseSeat le remettait a zero AVANT la transition du lever (sit_chair_up) : le lever sautait de 28 px hors
// de la chaise. Le decalage de la place quittee est garde pendant toute la transition, puis ramene a zero en
// LeaveSeatRamp tours de jeu (pas de saut) ; parti en marchant (pas de transition), il revient a zero de la meme facon.
Displacement LeaveSeatOffset { 0, 0 };
int LeaveSeatTicks = 0; // -1 : transition du lever en cours ; > 0 : retour a zero ; 0 : rien
constexpr int LeaveSeatRamp = 4;

// standUp : le heros se leve sur place (bouton d'action) : il joue la transition sit_chair_up (11/12).
void ReleaseSeat(bool standUp = false)
{
	const InteriorLayout *room = Here();
	if (H.seated && MyPlayer != nullptr && room != nullptr && H.seatTable >= 0 && H.seatTable < static_cast<int>(room->tables.size())) {
		LeaveSeatOffset = RetroTaverneSeatOffset(room->tables[H.seatTable].id, H.seatNumber);
		LeaveSeatTicks = LeaveSeatOffset == Displacement { 0, 0 } ? 0 : -1;
		// Comptoir (table stand) : le recul se fait pendant le premier pas (counterNudge), pas de retour en douceur en plus.
		if (room->tables[H.seatTable].stand) LeaveSeatTicks = 0;
	}
	if (H.seatTable >= 0 && room != nullptr && H.seatTable < static_cast<int>(room->tables.size()))
		RetroCoreLogInfo("Haven: seat released (" + room->tables[H.seatTable].id + " " + std::to_string(H.seatNumber) + ").");
	else if (H.seatTable >= 0)
		RetroCoreLogInfo("Haven: seat released.");
	// Une place du comptoir quittee : pas de nouvelle approche avant d'etre sorti des cases du comptoir (12/12).
	if (H.seatTable >= 0 && room != nullptr && H.seatTable < static_cast<int>(room->tables.size()) && room->tables[H.seatTable].stand)
		H.counterArmed = false;
	H.seatTable = -1;
	H.seatNumber = 0;
	H.seated = false;
	if (MyPlayer != nullptr) RetroAnimSocialeFin(*MyPlayer, standUp); // parti en marchant : pas de transition
	if (LeaveSeatTicks < 0 && (MyPlayer == nullptr || RetroAnimSocialeEnCours(*MyPlayer).empty())) LeaveSeatTicks = LeaveSeatRamp;
}

// The message of a seat taken, in the language of the game.
std::string SeatMessage(const InteriorLayout &room, int table)
{
	const std::string &id = room.tables[table].id;
	if (id == "bar") return std::string(_("You sit down at the bar."));
	if (RetroTaverneChannel(id) == "friends") return std::string(_("You sit down at the friends' table."));
	const size_t digits = id.find_first_of("123456789");
	return fmt::format(fmt::runtime(_("You sit down at table {:s}.")), digits == std::string::npos ? id : id.substr(digits));
}

// The reserved seat follows the hero: reached = seated, facing the table;
// left = released; never reached in 8 s = released.
void UpdateSeat(uint32_t now)
{
	const InteriorLayout *room = Here();
	if (H.seatTable < 0 || MyPlayer == nullptr || room == nullptr) return;
	Player &player = *MyPlayer;
	const InteriorTable &table = room->tables[H.seatTable];
	const Point tile = table.seats[H.seatNumber - 1];
	if (!H.seated) {
		if (table.stand && player.position.tile == tile && player._pmode == PM_STAND) {
			// Comptoir (12/12) : debout a sa place, tourne vers le comptoir, au repos (aucune feuille « accoude » livree) ;
			// pas de message : le service du barman suit (retro_comptoir.cpp).
			H.seated = true;
			StartStand(player, GetDirection(tile, tile + table.face));
			RetroCoreLogInfo("Haven: at the counter (" + table.id + " " + std::to_string(H.seatNumber) + ").");
			return;
		}
		if (table.stand && player.position.tile != tile && player._pmode == PM_STAND && player.walkpath[0] == WALK_NONE
		    && now - H.seatReservedAt > 400) {
			// Le joueur a pris la main pendant la marche vers le comptoir : la place est rendue tout de suite.
			ReleaseSeat();
			return;
		}
		if (player.position.tile == tile && player._pmode == PM_STAND) {
			H.seated = true;
			if (table.center.x >= 0) StartStand(player, GetDirection(tile, table.center));
			InitDiabloMsg(SeatMessage(*room, H.seatTable));
			// Animation sociale (11/12) : il s'assoit vraiment (sit_chair, puis une gorgee de temps en temps) si sa classe et son
			// armure ont les feuilles ; sinon l'allure native, debout tourne vers la table, comme avant. Au bar : le tabouret haut
			// (sit_barstool, livraison du 11/12, dessine face au comptoir, direction NO), sinon la chaise.
			const bool auBar = table.id == "bar";
			if (auBar) StartStand(player, Direction::NorthWest);
			if (!(auBar && RetroAnimSociale(player, "sit_barstool", true))) RetroAnimSociale(player, "sit_chair", true);
			RetroCoreLogInfo("Haven: seated (" + table.id + " " + std::to_string(H.seatNumber) + ").");
		} else if (now - H.seatReservedAt > 8000 && player._pmode == PM_STAND) {
			ReleaseSeat();
		}
	} else if (player.position.tile != tile) {
		ReleaseSeat();
	}
}

void Sit(const InteriorLayout &room, int table, int seat)
{
	H.seatTable = table;
	H.seatNumber = seat;
	H.seated = false;
	H.seatReservedAt = SDL_GetTicks();
	const Point tile = room.tables[table].seats[seat - 1];
	if (room.tables[table].stand) {
		H.counterAnchor = tile;
		H.counterNudge = RetroTaverneSeatOffset(room.tables[table].id, seat);
	}
	if (MyPlayer->position.tile != tile) {
		// The automatic walk of the gamepad: a plain walk command (CMD_WALKXY)
		// is stopped as soon as the stick rests (WalkInDir), before any step.
		MakePlrPath(*MyPlayer, tile, true);
		MyPlayer->destAction = ACTION_WALK;
	}
	RetroCoreLogInfo("Haven: seat reserved (" + room.tables[table].id + " " + std::to_string(seat) + ").");
}

// Comptoir (12/12, demande du user : « quand on sera sur une tuile proche du bar, on s'avancera vers le bar et on restera
// la ») : le heros qui s'ARRETE sur une case d'approche d'une table "stand" (ou sur une de ses places libres) y est mene
// seul, a la place libre la plus proche (a egalite la plus droite). Seulement s'il est arme (venu de plus loin) et immobile
// depuis 350 ms, sans menu ouvert ni marche commandee. Le geste de depart le libere (UpdateSeat) et le desarme.
void UpdateCounterApproach(const InteriorLayout &room, uint32_t now)
{
	if (MyPlayer == nullptr || H.seatTable >= 0) return;
	const Player &player = *MyPlayer;
	const Point hero = player.position.tile;
	int table = -1;
	for (size_t t = 0; t < room.tables.size() && table < 0; t++) {
		const InteriorTable &candidate = room.tables[t];
		if (!candidate.stand) continue;
		if (std::find(candidate.approach.begin(), candidate.approach.end(), hero) != candidate.approach.end()
		    || std::find(candidate.seats.begin(), candidate.seats.end(), hero) != candidate.seats.end())
			table = static_cast<int>(t);
	}
	if (table < 0) {
		if (!H.counterArmed) RetroCoreLogInfo("Haven: counter approach armed again.");
		H.counterArmed = true;
		H.counterFullLogged = false;
		H.counterStillTile = { -1, -1 };
		return;
	}
	if (!H.counterArmed) return;
	const bool still = player._pmode == PM_STAND && player.walkpath[0] == WALK_NONE && player.destAction == ACTION_NONE
	    && stextflag == TalkID::None && !qtextflag && H.pendingTalk.empty() && !RetroHavenUiModal();
	if (!still) {
		H.counterStillTile = { -1, -1 };
		return;
	}
	if (H.counterStillTile != hero) {
		H.counterStillTile = hero;
		H.counterStillSince = now;
		return;
	}
	if (now - H.counterStillSince < 350) return;
	const InteriorTable &counter = room.tables[table];
	int best = 0;
	long long bestKey = 1LL << 60;
	for (size_t s = 0; s < counter.seats.size(); s++) {
		if (SeatTaken(room, table, static_cast<int>(s) + 1)) continue;
		const Point seat = counter.seats[s];
		const int dx = seat.x - hero.x, dy = seat.y - hero.y;
		const long long key = TileDistance(hero, seat) * 1000LL + dx * dx + dy * dy;
		if (key < bestKey) {
			bestKey = key;
			best = static_cast<int>(s) + 1;
		}
	}
	if (best == 0) {
		if (!H.counterFullLogged) RetroCoreLogInfo("Haven: counter " + counter.id + " full, no place for the hero.");
		H.counterFullLogged = true;
		return;
	}
	RetroCoreLogInfo("Haven: counter approach from " + std::to_string(hero.x) + "," + std::to_string(hero.y) + " -> " + counter.id + " "
	    + std::to_string(best) + ".");
	Sit(room, table, best);
}

// La place du comptoir tenue par le heros local (table "stand", atteinte), nullptr sinon.
const InteriorTable *HeroCounter()
{
	const InteriorLayout *room = Here();
	if (room == nullptr || !H.seated || H.seatTable < 0 || H.seatTable >= static_cast<int>(room->tables.size())) return nullptr;
	const InteriorTable &table = room->tables[H.seatTable];
	return table.stand ? &table : nullptr;
}

bool StandTableHere(const std::string &id)
{
	const InteriorLayout *room = Here();
	if (room == nullptr) return false;
	for (const InteriorTable &table : room->tables)
		if (table.id == id) return table.stand;
	return false;
}

// Taverne v2 (11/12) : qui est assis ou (fantomes du lieu et heros local), moderateur present dans la salle, table des
// amis rejointe en virtuel ; retro_taverne.cpp en tire les couverts, la place libre et le signal du moderateur.
void UpdateTaverne(uint32_t now)
{
	const InteriorLayout *room = Here();
	if (room == nullptr || MyPlayer == nullptr) return;
	const char *place = CurrentPlace();
	std::vector<RetroTaverneSitter> sitters;
	bool moderator = false;
	std::string moderatorName;
	for (const Ghost &ghost : H.ghosts) {
		if (ghost.place != place) continue;
		if (ghost.moderator && !moderator) {
			moderator = true;
			moderatorName = ghost.name;
		}
		if (!ghost.table.empty() && !ghost.isVirtual && ghost.seat > 0) sitters.push_back({ ghost.table, ghost.seat, ghost.seated, false });
	}
	if (H.seatTable >= 0 && H.seatTable < static_cast<int>(room->tables.size()))
		sitters.push_back({ room->tables[H.seatTable].id, H.seatNumber, H.seated, true });
	RetroTaverneUpdate(now, sitters, moderator, moderatorName);
	RetroTaverneHeroMoved(MyPlayer->position.tile);
	// Comptoir (12/12) : le barman sert le heros arrive a sa place (chope et petite phrase, retro_comptoir.cpp).
	RetroComptoirPlace counter;
	if (const InteriorTable *table = HeroCounter(); table != nullptr) {
		counter.at = true;
		counter.table = table->id;
		counter.seat = H.seatNumber;
		counter.hero = MyPlayer->position.tile;
		counter.counter = counter.hero + table->face;
	}
	RetroComptoirUpdate(now, place, counter);
}

// The hero leaves an interior as if from the door of its house: exported heroes
// are always in town (an interior is a haven place, never a dungeon level elsewhere).
struct TownPose {
	Player *player = nullptr;
	uint8_t level = 0;
	bool setLevel = false;
	Point tile;
	TownPose()
	{
		if (MyPlayer == nullptr || Here() == nullptr) return;
		const Point street = TownTileOf(static_cast<size_t>(InteriorIndex(setlvlnum)));
		player = MyPlayer;
		level = player->plrlevel;
		setLevel = player->plrIsOnSetLevel;
		tile = player->position.tile;
		player->plrlevel = 0;
		player->plrIsOnSetLevel = false;
		player->position.tile = street;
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

// Le heros ET son coffre (11/12) : un depot au changement de l'un ou de l'autre.
uint64_t HavenPrint(const Player &player)
{
	return HeroPrint(player) ^ (RetroCoffrePrint() * 0x9E3779B97F4A7C15ULL);
}

// hero.out (exact native archive bytes) then hero.json (its readable summary).
void PublishHero(const std::filesystem::path &directory, const Bytes &bytes, const char *reason, uint32_t exportNumber, const std::string &extra = {})
{
	if (MyPlayer == nullptr || bytes.empty()) throw std::runtime_error("Haven: empty hero export.");
	const Player &player = *MyPlayer;
	checkpoint::AtomicWrite(directory / "hero.out", bytes);
	std::string json = "{\"t\":" + std::to_string(EpochMs()) + ",\"export\":" + std::to_string(exportNumber)
	    + ",\"reason\":\"" + reason + "\",\"sha256\":\"" + party::HexDigest(checkpoint::Hash(bytes)) + "\",\"size\":"
	    + std::to_string(bytes.size()) + ",\"name\":" + party::JsonText(player._pName) + ",\"class\":\""
	    + party::ClassName(static_cast<uint8_t>(player._pClass)) + "\",\"level\":" + std::to_string(player.getCharacterLevel())
	    + ",\"experience\":" + std::to_string(player._pExperience) + ",\"gold\":" + std::to_string(player._pGold) + extra + "}\n";
	checkpoint::AtomicWrite(directory / "hero.json", Bytes(json.begin(), json.end()));
}

void ExportHero(const char *reason)
{
	if (MyPlayer == nullptr) return;
	// Une pile d'or passee au coffre par la manette (TransferItemToStash) laisse _pGold en retard jusqu'au prochain calcul :
	// l'or du heros exporte (hero.json, site) est recompte sur le sac.
	MyPlayer->_pGold = CalculateGold(*MyPlayer);
	// Le coffre d'abord (stash.out), puis le heros : hero.json cite le coffre ecrit avec lui (couple depose ensemble).
	const std::string stash = RetroCoffreExport();
	const auto staging = H.native / "export.sv";
	{
		const TownPose pose;
		pfile_libretro_export_multiplayer_hero(staging.string());
	}
	const Bytes bytes = checkpoint::ReadFile(staging, 4 * 1024 * 1024);
	std::error_code error;
	std::filesystem::remove(staging, error);
	PublishHero(H.root, bytes, reason, ++H.exports, stash);
	H.heroPrint = HavenPrint(*MyPlayer);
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
		if (!player.HoldItem.isEmpty() && (AutoPlaceItemInInventory(player, player.HoldItem, true) || RetroCoffrePlaceHeld(player)))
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
	    + party::ClassName(static_cast<uint8_t>(player._pClass)) + "\",\"place\":\"" + (*CurrentPlace() == '\0' && RetroExpeditionUnderway() ? "expedition" : CurrentPlace()) + "\"";
	// Interior: the seat reserved (walking to it) or taken (seated), for the
	// proximity voice: same table = full volume.
	if (const InteriorLayout *room = Here(); room != nullptr && H.seatTable >= 0)
		json += ",\"table\":" + party::JsonText(room->tables[H.seatTable].id) + ",\"seat\":" + std::to_string(H.seatNumber)
		    + ",\"seated\":" + (H.seated ? "true" : "false");
	// Pose sociale en cours (11/12), pour que les autres bornes la montrent sur le fantome (ghosts.json "anim") ; absente sinon.
	if (const std::string anim = RetroAnimSocialeEnCours(player); !anim.empty()) json += ",\"anim\":\"" + anim + "\"";
	// Taverne v2 : canal de la table (ou du bar, ou de la table des amis rejointe en virtuel) et zone de la salle.
	if (const InteriorLayout *room = Here(); room != nullptr)
		json += RetroTaverneMeJson(CurrentPlace(), H.seatTable >= 0 ? room->tables[H.seatTable].id : std::string(), H.seated, player.position.tile);
	json += "}\n";
	PostMe(H.root / "me.json", std::move(json));
	H.lastMe = now;
}

} // namespace

void RetroHavenConfigure(const std::string &savePath, bool active)
{
	StopWriter();
	H = HavenState {};
	RetroAnimSocialesReset();
	for (InteriorLayout &layout : Interiors) layout = InteriorLayout {};
	RetroTaverneForget();
	InteriorSpawn.reset();
	H.active = active;
	if (!active) return;
	H.root = std::filesystem::u8path(savePath) / "haven";
	H.native = H.root / "native";
	std::error_code error;
	std::filesystem::create_directories(H.native, error);
	for (const char *stale : { "me.json", "portal.json", "hero.out", "hero.json", "state.out.json", "expedition.json" })
		std::filesystem::remove(H.root / stale, error);
	WriteStatus("loading");
}

bool RetroHavenActive() { return H.active; }
std::string RetroHavenNativePath() { return H.native.string(); }

uint32_t RetroHavenInstallHero()
{
	// Netplay a chaud (11/12) : de retour du groupe, le heros de l'expedition (retro_live_group.cpp), sinon hero.in.
	const std::string back = RetroLiveGroupReturnHero();
	const auto heroIn = back.empty() ? H.root / "hero.in" : std::filesystem::u8path(back);
	std::error_code error;
	if (!std::filesystem::is_regular_file(heroIn, error)) {
		WriteStatus("error", "No hero.in for the haven.");
		RetroCoreFatal("NelfePlay haven: no hero to bring into town (hero.in is missing).");
	}
	// player.ini name= : the launcher may rename the hero (site renaming). stash=on : the launcher carries the stash (11/12).
	std::string rename;
	bool stashCarried = false;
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
				if (line == "stash=on") stashCarried = true;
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
	// Groupe a chaud (integration 1249d) : de retour du groupe, le coffre de la seance reste (stash.in est plus ancien que
	// ce que le heros y a range avant de partir ; l'API ne depose qu'a la sortie du havre).
	if (back.empty()) RetroCoffreInstall(H.root, stashCarried);
	else RetroCoffreResume();
	return 0;
}

namespace {
void UpdateViewLight(uint32_t now);
} // namespace

void RetroHavenPendingTalk();

// ---------------------------------------------------------------- Gillian's gallery (lot 10b, G1)
namespace {
std::string HavenIniValue(const std::string &key);
void EnterInterior(size_t index, std::optional<Point> spawn);

// A number of haven/player.ini or of this session (state.out.json), 0 if none.
int GillianNumber(const std::string &key)
{
	int value = std::atoi(HavenIniValue(key).c_str());
	if (const auto it = H.ownedKeys.find(key); it != H.ownedKeys.end()) value = std::max(value, std::atoi(it->second.c_str()));
	return value;
}

// Level asked of the heroes of a group for the gallery (door proposed by the leader).
constexpr int GalleryRequiredLevel = 5;

// Gillian's quest (HAV-GIL-01, the opening of a story chain: gold), a topic of her talk from level 1 (user, 10/12):
// the steps 1 to 4 of her story (G3 of the plan of lot 10) were never written, nothing ever set gillian.etape on a
// borne, so the quest could not be had. To take until she sent the hero (gillian.approche), taken until the ten
// captains, then to return; given back, the topic stays in grey (state.gillian.rendue).
RetroFolkQuestLine GillianTopic()
{
	RetroFolkQuestLine line { RetroHavenUiText("q_gillian"), 1, HavenQuestKind::Story, HavenQuestState::ToTake, "gil01" };
	if (GillianNumber("gillian.capitaines") >= 10)
		line.state = RetroHavenStateValue("state.gillian.rendue") == "1" ? HavenQuestState::Done : HavenQuestState::ToReturn;
	else if (!RetroHavenStateValue("gillian.approche").empty())
		line.state = HavenQuestState::Taken;
	return line;
}

void GillianChoice(const std::string &id, const std::string &option)
{
	if (id != "gillian.approche" || (option != "quiet" && option != "answer")) return;
	RetroHavenSetState("gillian.approche", option);
	// Her story reaches its step 5 with the expedition accepted (what the gate of the cellar asked before).
	if (GillianNumber("gillian.etape") < 5) RetroHavenSetState("gillian.etape", "5");
	RetroCoreLogInfo("Haven: Gillian's expedition accepted, approach " + option + ".");
}

// The gate of the tavern cellar opens on the gallery once Gillian's story reached its step 5
// (the key of Ogden) and she sent the hero (gillian.approche): the hero goes through. False: still closed.
bool GalleryGateOpens(Point gate)
{
	if (std::strcmp(CurrentPlace(), "cellar") != 0) return false;
	const int step = GillianNumber("gillian.etape");
	const int gallery = InteriorIndex(std::string_view("galerie"));
	// Only gillian.approche (her topic, accepted) opens it: gillian.etape is no longer asked (10/12).
	if (gallery < 0 || !InteriorAvailable(static_cast<size_t>(gallery))) return false;
	if (RetroHavenStateValue("gillian.approche").empty()) {
		RetroCoreLogInfo("Haven: the gate stays closed, Gillian has not sent the hero yet (gillian.approche).");
		return false;
	}
	if (RetroHavenUiProposeDoor("gillian", GalleryRequiredLevel)) return true; // with a group: proposed to the group
	// Alone, the level is asked at the gate too, like a WoW dungeon (10/12): never anywhere else.
	if (MyPlayer != nullptr && MyPlayer->getCharacterLevel() < GalleryRequiredLevel) {
		InitDiabloMsg(RetroHavenUiLevelNeeded(GalleryRequiredLevel));
		RetroCoreLogInfo("Haven: the gate stays closed, level " + std::to_string(MyPlayer->getCharacterLevel()) + " below "
		    + std::to_string(GalleryRequiredLevel) + ".");
		return true;
	}
	RetroCoreLogInfo("Haven: the gate at " + std::to_string(gate.x) + "," + std::to_string(gate.y) + " opens on Gillian's gallery (step " + std::to_string(step) + ").");
	EnterInterior(static_cast<size_t>(gallery), std::nullopt);
	return true;
}

// The skeletons of the gallery, of the level it asks (floor 4 to 5, like a WoW dungeon, 10/12): the
// captains (targets) are of the captain family, their escort of the axe family; the map says which ones.
bool IsGalleryCaptain(_monster_id type)
{
	return type == MT_WSKELSD || type == MT_TSKELSD || type == MT_RSKELSD || type == MT_XSKELSD;
}

bool IsGalleryEscort(_monster_id type)
{
	return type == MT_WSKELAX || type == MT_TSKELAX || type == MT_RSKELAX || type == MT_XSKELAX;
}

// A monster of the map taken off before the hero sees it (a target killed at an earlier visit).
bool TakeOffMap(Point at, bool (*family)(_monster_id))
{
	const int id = dMonster[at.x][at.y];
	if (id <= 0) return false;
	Monster &monster = Monsters[id - 1];
	if (!family(monster.type().type) || monster.isInvalid) return false;
	M_ClearSquares(monster);
	monster.isInvalid = true;
	return true;
}

// Players of the gallery: the haven is played alone today (its group is framed by the API, contract to come).
int GalleryPlayers()
{
	return 1;
}

// The gallery as the hero finds it (WoW dungeon, 10/12): the captains killed at earlier visits are
// gone, room by room, with the escort of a room left empty; each room keeps the escort of the players.
void PrepareGallery(const InteriorLayout &layout)
{
	int left = H.galleryBase;
	int escorts = 0;
	int standing = 0;
	const int players = GalleryPlayers();
	H.galleryLive.clear();
	for (const InteriorLayout::GalleryRoom &room : layout.rooms) {
		bool empty = true;
		HavenState::GalleryRoomLive live;
		for (size_t t = 0; t < room.targets.size(); t++) {
			const Point at = room.targets[t];
			if (left > 0) { // killed at an earlier visit (or counted for a smaller party): gone
				TakeOffMap(at, IsGalleryCaptain);
				left--;
				continue;
			}
			empty = false;
			// A captain for a bigger party (WoW-like, 10/12): off the map, it counts once the room is cleared.
			if ((t < room.targetFrom.size() ? room.targetFrom[t] : 1) > players) {
				TakeOffMap(at, IsGalleryCaptain);
				live.stand++;
				standing++;
				continue;
			}
			if (const int id = dMonster[at.x][at.y]; id > 0) live.captains.push_back(id - 1);
		}
		H.galleryLive.push_back(std::move(live));
		for (const auto &[at, from] : room.escorts) {
			if ((empty || from > players) && TakeOffMap(at, IsGalleryEscort)) continue;
			escorts++;
		}
	}
	RetroCoreLogInfo("Haven: gallery prepared, " + std::to_string(H.galleryBase) + " captains killed before, "
	    + std::to_string(escorts) + " escorts for " + std::to_string(players) + " player(s), " + std::to_string(standing)
	    + " captains left out for the party size.");
}

// The skeleton captains of the gallery: each one killed counts for the hero across visits
// (gillian.capitaines, 0 to 10, never lower, state.out.json).
int CaptainsAlive()
{
	int alive = 0;
	for (size_t i = 0; i < ActiveMonsterCount; i++) {
		const Monster &monster = Monsters[ActiveMonsters[i]];
		if (IsGalleryCaptain(monster.type().type) && !monster.isInvalid && monster.hitPoints > 0 && monster.mode != MonsterMode::Death) alive++;
	}
	return alive;
}

void UpdateGallery()
{
	if (H.place != "galerie") {
		H.galleryPlaced = -1;
		return;
	}
	// The place changes before the level is loaded (StartNewLvl): wait for the monsters of the map.
	if (H.galleryPlaced < 0) {
		const InteriorLayout *layout = Here();
		if (CaptainsAlive() == 0 || layout == nullptr) return;
		H.galleryBase = H.galleryKilled = std::min(10, GillianNumber("gillian.capitaines"));
		PrepareGallery(*layout);
		H.galleryPlaced = CaptainsAlive(); // those taken off no longer count (isInvalid)
		RetroCoreLogInfo("Haven: gallery, " + std::to_string(H.galleryPlaced) + " skeleton captains.");
		return;
	}
	// The captains left out for the party size count once their room's captains are all dead.
	int credit = 0;
	for (const HavenState::GalleryRoomLive &live : H.galleryLive) {
		if (live.stand == 0 || live.captains.empty()) continue;
		const bool cleared = std::all_of(live.captains.begin(), live.captains.end(), [](int slot) {
			const Monster &monster = Monsters[slot];
			return monster.isInvalid || monster.hitPoints <= 0 || monster.mode == MonsterMode::Death;
		});
		if (cleared) credit += live.stand;
	}
	const int killed = std::min(10, H.galleryBase + H.galleryPlaced - CaptainsAlive() + credit);
	if (killed <= H.galleryKilled) return;
	H.galleryKilled = killed;
	RetroCoreLogInfo("Haven: gallery, captain killed (" + std::to_string(killed) + "/10).");
	RetroHavenSetState("gillian.capitaines", std::to_string(std::max(killed, GillianNumber("gillian.capitaines"))));
	if (killed == 10) RetroCoreLogInfo("Haven: gallery cleared.");
}

// ---------------------------------------------------------------- crypt of Fleshdoom (lot 10b)
// Fleshdoom's quest gallery (decision of the user of 09/12, choices of the master agent of 10/12): a grate of the
// cathedral opens on the crypt under Tremain's chapel once Tremain spoke of him (line 5 in tremain.dites) and while
// he lives (fleshdoom != tue) ; level 12 asked alone as in a group, like Gillian's gallery. The crypt is drawn with
// the cathedral's tiles ; the boss is a Black Knight of its map made the unique "Fleshdoom" (our unique_monstdat.tsv),
// his escort is scaled to the party (2 alone, one more per player, 4 at most: "escorts" [x, y, players]). His death
// writes fleshdoom=tue and drops Shadowfang once per hero.
constexpr int CryptRequiredLevel = 12;

bool CryptGateOpens(Point gate)
{
	if (std::strcmp(CurrentPlace(), "cathedral") != 0) return false;
	const int crypt = InteriorIndex(std::string_view("crypte"));
	if (crypt < 0 || !InteriorAvailable(static_cast<size_t>(crypt))) return false;
	if (RetroHavenStateValue("tremain.dites").find('5') == std::string::npos) {
		RetroCoreLogInfo("Haven: the crypt stays closed, Tremain has not spoken of Fleshdoom yet.");
		return false;
	}
	if (RetroHavenStateValue("fleshdoom") == "tue") {
		InitDiabloMsg(RetroHavenUiText("crypt_silent"));
		RetroCoreLogInfo("Haven: the crypt stays closed, Fleshdoom is dead.");
		return true;
	}
	if (RetroHavenUiProposeDoor("fleshdoom", CryptRequiredLevel)) return true; // with a group: proposed to the group
	if (MyPlayer != nullptr && MyPlayer->getCharacterLevel() < CryptRequiredLevel) {
		InitDiabloMsg(RetroHavenUiLevelNeeded(CryptRequiredLevel));
		RetroCoreLogInfo("Haven: the crypt stays closed, level " + std::to_string(MyPlayer->getCharacterLevel()) + " below "
		    + std::to_string(CryptRequiredLevel) + ".");
		return true;
	}
	RetroCoreLogInfo("Haven: the grate at " + std::to_string(gate.x) + "," + std::to_string(gate.y) + " opens on Fleshdoom's crypt.");
	EnterInterior(static_cast<size_t>(crypt), std::nullopt);
	return true;
}

bool IsCryptKnight(_monster_id type)
{
	return type == MT_NBLACK || type == MT_RTBLACK || type == MT_BTBLACK || type == MT_RBLACK;
}

int FindUniqueMonster(std::string_view name)
{
	for (size_t u = 0; u < UniqueMonstersData.size(); ++u)
		if (UniqueMonstersData[u].mName == name) return static_cast<int>(u);
	return -1;
}

int FindUniqueItem(std::string_view name)
{
	for (size_t u = 0; u < UniqueItems.size(); ++u)
		if (UniqueItems[u].UIName == name) return static_cast<int>(u);
	return -1;
}

// Shadowfang dropped where Fleshdoom fell, a quest unique of its own base (IDI_SHADOWFANG, so that a save keeps it).
void DropShadowfang(Point at)
{
	const int uid = FindUniqueItem("Shadowfang");
	if (uid < 0) {
		RetroCoreLogInfo("Haven: Shadowfang missing from the item tables.");
		return;
	}
	const Item *item = SpawnQuestUnique(static_cast<_unique_items>(uid), at);
	if (item == nullptr) return;
	RetroCoreLogInfo("Haven: Shadowfang dropped at " + std::to_string(item->position.x) + "," + std::to_string(item->position.y) + ".");
}

void PrepareCrypt(const InteriorLayout &layout)
{
	const int players = GalleryPlayers();
	int escorts = 0;
	H.cryptBoss = -1;
	for (const InteriorLayout::GalleryRoom &room : layout.rooms) {
		for (const Point at : room.targets)
			if (const int id = dMonster[at.x][at.y]; id > 0 && H.cryptBoss < 0) H.cryptBoss = id - 1;
		for (const auto &[at, from] : room.escorts) {
			if (from > players && TakeOffMap(at, IsCryptKnight)) continue;
			escorts++;
		}
	}
	// The knights of the crypt brought to the level it asks (12, like a WoW dungeon, 10/12): their kind is of
	// floor 12 to 14 for heroes of level 20, so they lose to-hit, armor and damage (relative: the difficulty stays).
	int scaled = 0;
	for (size_t i = 0; i < ActiveMonsterCount; i++) {
		Monster &knight = Monsters[ActiveMonsters[i]];
		if (knight.isInvalid || !IsCryptKnight(knight.type().type) || static_cast<int>(ActiveMonsters[i]) == H.cryptBoss) continue;
		knight.toHit = static_cast<uint16_t>(std::max(10, static_cast<int>(knight.toHit) - 70));
		knight.armorClass = static_cast<uint8_t>(std::max(0, static_cast<int>(knight.armorClass) - 40));
		knight.minDamage = static_cast<uint8_t>(knight.minDamage * 3 / 5);
		knight.maxDamage = static_cast<uint8_t>(knight.maxDamage * 3 / 5);
		scaled++;
	}
	const int unique = FindUniqueMonster("Fleshdoom");
	if (H.cryptBoss >= 0 && unique >= 0) {
		Monster &boss = Monsters[H.cryptBoss];
		PrepareUniqueMonst(boss, static_cast<UniqueMonsterType>(unique), boss.levelType, 0, UniqueMonstersData[unique]);
	}
	RetroCoreLogInfo("Haven: crypt prepared, Fleshdoom " + std::string(H.cryptBoss >= 0 && unique >= 0 ? "on the map" : "MISSING")
	    + ", " + std::to_string(escorts) + " knights of his escort for " + std::to_string(players) + " player(s), "
	    + std::to_string(scaled) + " knights brought to level 12.");
}

void UpdateCrypt()
{
	if (H.place != "crypte") {
		H.cryptPrepared = H.cryptYelled = H.cryptDone = false;
		H.cryptBoss = -1;
		return;
	}
	const InteriorLayout *layout = Here();
	if (layout == nullptr || MyPlayer == nullptr) return;
	if (!H.cryptPrepared) {
		// The place changes before the level is loaded: wait for the monsters of the map (the boss tile).
		const bool loaded = std::any_of(layout->rooms.begin(), layout->rooms.end(), [](const InteriorLayout::GalleryRoom &room) {
			return std::any_of(room.targets.begin(), room.targets.end(), [](Point at) { return dMonster[at.x][at.y] > 0; });
		});
		if (!loaded) return;
		H.cryptPrepared = true;
		PrepareCrypt(*layout);
		return;
	}
	if (H.cryptBoss < 0 || H.cryptDone) return;
	const Monster &boss = Monsters[H.cryptBoss];
	const bool dead = boss.isInvalid || boss.hitPoints <= 0 || boss.mode == MonsterMode::Death;
	// His cry when he first sees the hero (the voice of the haven, like Tremain's).
	if (!H.cryptYelled && !dead && boss.position.tile.WalkingDistance(MyPlayer->position.tile) <= 7) {
		H.cryptYelled = true;
		const SfxID sfx = RetroStreamSfx("nelfeplay\\voices\\fleshdoom_01.wav");
		if (sfx != SfxID::None) PlaySFX(sfx);
		InitDiabloMsg(RetroHavenUiText("fleshdoom_yell"));
		RetroCoreLogInfo("Haven: Fleshdoom cries out" + std::string(sfx == SfxID::None ? " (no voice)." : "."));
	}
	if (!dead) return;
	H.cryptDone = true;
	const bool before = RetroHavenStateValue("fleshdoom") == "tue";
	RetroHavenSetState("fleshdoom", "tue");
	RetroCoreLogInfo("Haven: Fleshdoom slain.");
	if (!before) DropShadowfang(boss.position.tile);
}

// The hero fell in the haven (user, 10/12): he wakes up in the tavern, whole, with all he had.
void ReviveInTavern(uint32_t now)
{
	if (H.reviveAt == 0 || now < H.reviveAt) return;
	H.reviveAt = 0;
	Player &player = *MyPlayer;
	if (player._pHitPoints > 0) return;
	MyPlayerIsDead = false;
	gamemenu_off();
	ClrPlrPath(player);
	player.destAction = ACTION_NONE;
	player._pInvincible = false;
	dFlags[player.position.tile.x][player.position.tile.y] &= ~DungeonFlag::DeadPlayer;
	SetPlayerHitPoints(player, player._pMaxHP);
	player._pMana = player._pMaxMana;
	player._pManaBase = player._pMaxManaBase;
	player._pmode = PM_STAND;
	CalcPlrInv(player, true);
	StartStand(player, player._pdir);
	RedrawEverything();
	const int tavern = InteriorIndex(std::string_view("tavern"));
	RetroCoreLogInfo("Haven: the hero wakes up in the tavern.");
	if (tavern >= 0) EnterInterior(static_cast<size_t>(tavern), std::nullopt);
}
// Distance (tiles, the larger of the two axes) from the hero to the nearest flame of the room, -1: none.
int NearestFlame()
{
	const InteriorLayout *room = Here();
	if (room == nullptr || !RetroHavenViewInterior() || MyPlayer == nullptr) return -1;
	int best = -1;
	for (const InteriorLayout::Flame &flame : room->flames) {
		const Point hero = MyPlayer->position.tile;
		const int d = std::max(std::abs(hero.x - flame.at.x), std::abs(hero.y - flame.at.y));
		if (best < 0 || d < best) best = d;
	}
	return best;
}
} // namespace

namespace {
// Le heros a change (empreinte stable depuis 1 s, rien sur le curseur) : hero.out reecrit (raison change).
void CheckHeroChange(uint32_t now)
{
	if (now - H.lastHeroCheck < HeroCheckMs) return;
	H.lastHeroCheck = now;
	const uint64_t print = HavenPrint(*MyPlayer);
	if (print != H.heroPrint) {
		if (!H.heroDirty || print != H.heroPrint) H.heroChangedAt = now;
		H.heroDirty = true;
		H.heroPrint = print;
	} else if (H.heroDirty && now - H.heroChangedAt >= HeroSettleMs && MyPlayer->HoldItem.isEmpty()
	    && (!RetroExpeditionUnderway() || now - H.lastHeroExport >= ExpeditionExportMs)) {
		H.lastHeroExport = now;
		try {
			ExportHero("change");
		} catch (const std::exception &e) {
			RetroCoreLogInfo(std::string("Haven: export failed: ") + e.what());
			H.heroChangedAt = now;
		}
	}
}
} // namespace

bool RetroHavenInDungeon()
{
	if (!H.active || MyPlayer == nullptr) return false;
	return setlevel ? InteriorIndex(setlvlnum) < 0 : leveltype != DTYPE_TOWN;
}

void RetroHavenUpdate()
{
	if (!H.active || !gbRunGame || MyPlayer == nullptr) return;
	if (LeaveSeatTicks > 0) LeaveSeatTicks--;
	RetroHavenFeetSmoothingTick();
	if (WalkDropTicks > 0) WalkDropTicks--;
	{
		const RetroPerfScope perf(PerfHvQuetes);
		RetroQuetesUpdate(); // NelfePlay : quetes du havre (L1)
	}
	// Expedition sans relance (10/12) : dans le donjon de la partie du havre, le heros reste celui du havre (hero.out, me.json
	// au lieu "expedition") ; il se releve a la taverne apres une chute.
	if (*CurrentPlace() == '\0') {
		RetroMusiqueUpdate("", MyPlayer->position.tile); // a dungeon: the haven's music fades out, the native track plays
		if (!H.inGame || !RetroHavenInDungeon()) return;
		const uint32_t now = SDL_GetTicks();
		RetroExpeditionInDungeon();
		if (!RetroExpeditionUnderway()) return;
		if (H.place != "expedition") {
			H.place = "expedition";
			ReleaseSeat();
			RetroCoreLogInfo("Haven: hero in the dungeon (expedition).");
		}
		ReviveInTavern(now);
		if (now - H.lastMe >= MeIntervalMs) WriteMe(now);
		CheckHeroChange(now);
		return;
	}
	const uint32_t now = SDL_GetTicks();
	RetroHavenPendingTalk();
	if (H.place != CurrentPlace()) {
		H.place = CurrentPlace();
		ReleaseSeat();
		RetroComptoirUpdate(now, H.place.c_str(), {}); // le service en cours s'arrete (barman rendu a sa journee, bulle retiree)
		RetroTaverneLeaveVirtual();
		RetroCoreLogInfo("Haven: hero in " + H.place + ".");
		// (1249h) toutes les portes du havre (ville, interieurs, etage, cellier, et les sorties natives) : le heros arrive
		// immobile, un pas de l'ancien lieu rejoue apres le chargement est oublie.
		ForgetWalk();
		WalkDropPending = false;
		WalkDropTicks = 4;
		if (RetroExpeditionUnderway()) RetroExpeditionBackInHaven();
	}
	if (Here() != nullptr) {
		const RetroPerfScope perf(PerfHvSiege);
		UpdateSeat(now);
		UpdateCounterApproach(*Here(), now);
		UpdateViewLight(now);
		UpdateTaverne(now);
	}
	{
		const RetroPerfScope perf(PerfHvMusique);
		// Ambience of the place (user, 10/12): the crackle of the nearest flame of a room (retro_ambiance.cpp).
		RetroAmbianceFire(NearestFlame());
		RetroMusiqueUpdate(H.place.c_str(), MyPlayer->position.tile); // music of the place (retro_musique.cpp, 11/12)
	}
	{
		const RetroPerfScope perf(PerfHvVillage);
		VillageUpdate(H.place.c_str());
	}
	{
		const RetroPerfScope perf(PerfHvAnims);
		RetroAnimSocialesUpdate(H.place.c_str()); // animations sociales (11/12)
	}
	{
		const RetroPerfScope perf(PerfHvGalerie);
		UpdateGallery();
		UpdateCrypt();
	}
	{
		const RetroPerfScope perf(PerfHvEvents);
		RetroEventsUpdate(H.place.c_str()); // lot L5 : evenements du village (zone de combat temporaire)
	}
	ReviveInTavern(now);
	// A door held by a talk opens again once the hero has stepped off it.
	if (H.doorHold.x >= 0 && MyPlayer->position.tile != H.doorHold) H.doorHold = { -1, -1 };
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
	{
		const RetroPerfScope perf(PerfHvFantomes);
		if (now - H.lastPoll >= GhostPollMs) {
			H.lastPoll = now;
			PollGhosts(now);
		}
		MoveGhosts(now);
	}
	const RetroPerfScope perf(PerfHvHeros);
	if (now - H.lastMe >= MeIntervalMs) WriteMe(now);
	CheckHeroChange(now);
}

void RetroHavenStopWriter()
{
	StopWriter();
}

void RetroHavenGameEnded()
{
	StopWriter(); // me.json written, the writer thread ended
	RetroPartySoloHeroExit(); // expedition solo relancee : hero.out a la fin de la partie
	RetroMusiqueGameEnded();
	if (!H.active) return;
	RetroExpeditionGameEnded();
	RetroEventsGameEnded();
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
	RetroPartySoloHeroExit();
	if (H.active && H.inGame) RetroExpeditionGameEnded(); // RetroArch ferme pendant une expedition : expedition.json abandoned
	ExitExport();
}

// Netplay a chaud (11/12, retro_live_group.cpp) : le heros quitte la partie du havre pour la partie du groupe, dans le
// meme processus. Export du heros (raison "group"), status "group" (jamais "exited" : le lanceur ne doit pas croire la
// seance finie), havre inactif le temps du groupe. Rend le chemin de hero.out, vide si rien n'a ete exporte.
std::string RetroHavenLeaveForGroup()
{
	if (!H.active || !H.inGame || MyPlayer == nullptr) return {};
	try {
		Player &player = *MyPlayer;
		if (!player.HoldItem.isEmpty() && (AutoPlaceItemInInventory(player, player.HoldItem, true) || RetroCoffrePlaceHeld(player)))
			player.HoldItem.clear();
		ExportHero("group");
	} catch (const std::exception &e) {
		RetroCoreLogInfo(std::string("Haven: group export failed: ") + e.what());
		return {};
	}
	H.exported = true;
	// (integration 1249d) un evenement du village en cours s'arrete pour ce heros comme a la fin de la partie du havre (lot
	// L5) : sans quoi ses numeros de monstres resteraient suivis dans la ville de la partie de groupe (habitants frappables).
	RetroEventsGameEnded();
	ReleaseSeat();
	WriteStatus("group");
	H.inGame = false;
	H.ghosts.clear();
	FreeLooks();
	FreeTavernFolk();
	H.active = false;
	RetroCoreLogInfo("Haven: left for the group game (same process).");
	return (H.root / "hero.out").string();
}

// Retour du groupe : le havre reprend (nouvelle partie solo, heros de RetroLiveGroupReturnHero) ; les cles et etats de la
// seance (ownedKeys, sessionStates) sont gardes, tout ce qui tient a la visite repart a zero.
void RetroHavenBackFromGroup()
{
	if (H.root.empty()) return;
	HavenState kept = std::move(H);
	H = HavenState {};
	H.root = kept.root;
	H.native = kept.native;
	H.exports = kept.exports;
	H.ownedKeys = std::move(kept.ownedKeys);
	H.sessionStates = std::move(kept.sessionStates);
	H.galleryKilled = kept.galleryKilled;
	H.cryptDone = kept.cryptDone;
	H.active = true;
	InteriorSpawn.reset();
	WriteStatus("loading");
	RetroCoreLogInfo("Haven: back from the group game.");
}

void RetroHavenPublishAdventureHero(const std::string &directory, const std::string &heroArchive, const char *reason, const std::string &extra)
{
	static uint32_t exports = 0;
	try {
		PublishHero(std::filesystem::u8path(directory), checkpoint::ReadFile(std::filesystem::u8path(heroArchive), 4 * 1024 * 1024), reason, ++exports, extra);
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
	const std::string name = nearest->name.empty() ? std::string(_("this hero")) : nearest->name;
	if (nearest->inGroup) {
		InitDiabloMsg(fmt::format(fmt::runtime(_("{:s} is in your group.")), name));
		return true;
	}
	const char *action = nearest->invitesYou ? "accept" : "invite";
	const std::string json = "{\"t\":" + std::to_string(EpochMs()) + ",\"action\":\"" + action + "\",\"hero_id\":"
	    + party::JsonText(nearest->id) + "}\n";
	QuickAtomicWrite(H.root / "interact.json", json);
	InitDiabloMsg(fmt::format(fmt::runtime(nearest->invitesYou ? _("You accepted the invitation of {:s}.") : _("Invitation sent to {:s}.")), name));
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
	// Expedition SOLO sans relance (10/12, drapeau expedition=inplace) : le heros descend dans le donjon de la partie du havre.
	if (RetroExpeditionStart(first, nullptr)) return true;
	// Interfaces du havre : avec un groupe, la porte est proposee au groupe (party_cmd choose), le chef lance ensuite.
	if (RetroHavenUiPortal(first)) {
		NetSendCmdLoc(MyPlayerId, true, CMD_WALKXY, stepBack);
		return true;
	}
	if (H.lastPortal != first || now - H.lastPortalAt > 2000) {
		const std::string json = "{\"t\":" + std::to_string(EpochMs()) + ",\"portal\":\"" + portal + "\",\"level\":" + std::to_string(first) + "}\n";
		QuickAtomicWrite(H.root / "portal.json", json);
		InitDiabloMsg(_("The dungeon is closed here. Waiting for your group..."));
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
	if (*place != '\0') RetroAnimSocialesDrawFigurants(out, place, tilePosition, targetBufferPosition); // figurants (11/12)
	if (Here() != nullptr) {
		DrawTavernFolk(out, tilePosition, targetBufferPosition);
		VillageDrawInterior(out, place, tilePosition, targetBufferPosition);
	}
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
		ClxSprite sprite = list[frame];
		// Animations sociales (11/12) : assis a une table, ou la pose annoncee par l'API ; jamais en marche.
		if (!ghost.walking) {
			// Au comptoir sans tabourets (table "stand", 12/12) : debout, l'allure native (ou la pose annoncee).
			const bool sits = ghost.seated && !StandTableHere(ghost.table);
			if (const std::optional<ClxSprite> social = RetroAnimSocialeSpriteFantome(ghost.id, ghost.heroClass, model->_pgfxnum, ghost.shownDir & 7, sits, ghost.anim, ghost.table == "bar")) sprite = *social;
		}
		const float fx = ghost.x - static_cast<float>(tileX);
		const float fy = ghost.y - static_cast<float>(tileY);
		Displacement slide { static_cast<int>(std::lround((fx - fy) * (TILE_WIDTH / 2))), static_cast<int>(std::lround((fx + fy) * (TILE_HEIGHT / 2))) };
		if (ghost.seated) slide += RetroTaverneSeatOffset(ghost.table, ghost.seat); // tabouret ecarte de la table (12/12)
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
			DrawString(out, _("! Invites you !"), Rectangle { position + Displacement { -80, -14 }, Size { 160, 12 } },
			    { .flags = UiFlags::AlignCenter | UiFlags::ColorRed | UiFlags::Outlined });
	}
	H.labels.clear();
	RetroComptoirDrawBubble(out, zoomed); // la petite phrase du barman, au-dessus de lui (12/12)
}

bool RetroHavenInInterior()
{
	return Here() != nullptr;
}

bool RetroHavenInTavern()
{
	return H.active && setlevel && setlvlnum == SL_NELFE_TAVERN;
}

bool RetroHavenPeaceful()
{
	if (!H.active || !setlevel || !IsNelfeInterior(setlvlnum)) return false;
	const InteriorLayout *room = Here();
	return room == nullptr || !room->combat;
}

bool RetroHavenDropWalk()
{
	if (!H.active || gbIsMultiplayer) return false;
	const uint32_t now = SDL_GetTicks();
	if (WalkDropPending && now - WalkDropPendingAt > 5000) WalkDropPending = false; // un changement qui n'a pas eu lieu
	if (!WalkDropPending && WalkDropTicks <= 0) return false;
	RetroCoreLogInfo("Haven: a step asked in the former place is dropped.");
	return true;
}

bool RetroHavenItemLevel(int level)
{
	return H.active && level >= NUMLEVELS + SL_NELFE_FIRST_INTERIOR && level <= NUMLEVELS + SL_NELFE_LAST_INTERIOR;
}

bool RetroHavenRefusesSpell(int spellId)
{
	const auto spell = static_cast<SpellID>(spellId);
	// An interior is a set level of the haven: a town portal opened there would lead nowhere sensible.
	if (!H.active || !setlevel || !IsNelfeInterior(setlvlnum)) return false;
	if (spell == SpellID::TownPortal) return true;
	return RetroHavenPeaceful() && !GetSpellData(spell).isAllowedInTown();
}

bool RetroHavenTownLike()
{
	return H.active && (RetroHavenPeaceful() || (!setlevel && leveltype == DTYPE_TOWN));
}

namespace {

// haven/player.ini ("key=value" lines) read once, then again only when it changes on the disk (12/12, slowdowns of the
// haven: the tracker, the journal and the signals of the townsfolk asked it 30 to 60 times a frame, each time opening
// and reading the file). Its date and size are looked at most every IniCheckMs; the first line of a key wins, as before.
constexpr uint32_t IniCheckMs = 250;
uint64_t StateVersion = 1; // changes with any key of the hero (RetroHavenStateVersion)

struct IniCache {
	std::filesystem::path path;
	bool loaded = false;
	bool exists = false;
	std::filesystem::file_time_type time {};
	uintmax_t size = 0;
	uint32_t checkedAt = 0;
	std::map<std::string, std::string, std::less<>> values;
};

IniCache &PlayerIni()
{
	static IniCache cache;
	const auto ini = H.root / "player.ini";
	const uint32_t now = SDL_GetTicks();
	if (cache.loaded && cache.path == ini && now - cache.checkedAt < IniCheckMs) return cache;
	cache.checkedAt = now;
	std::error_code error;
	const bool exists = std::filesystem::is_regular_file(ini, error);
	std::filesystem::file_time_type time {};
	uintmax_t size = 0;
	if (exists) {
		time = std::filesystem::last_write_time(ini, error);
		size = std::filesystem::file_size(ini, error);
	}
	if (cache.loaded && cache.path == ini && cache.exists == exists && cache.time == time && cache.size == size) return cache;
	cache.loaded = true;
	cache.path = ini;
	cache.exists = exists;
	cache.time = time;
	cache.size = size;
	cache.values.clear();
	StateVersion++;
	if (!exists) return cache;
	try {
		const Bytes bytes = checkpoint::ReadFile(ini, 16384);
		const std::string text(bytes.begin(), bytes.end());
		size_t start = 0;
		while (start < text.size()) {
			size_t end = text.find('\n', start);
			if (end == std::string::npos) end = text.size();
			std::string line = text.substr(start, end - start);
			while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
			if (const size_t equal = line.find('='); equal != std::string::npos && equal > 0)
				cache.values.emplace(line.substr(0, equal), line.substr(equal + 1)); // the first line of a key wins
			start = end + 1;
		}
	} catch (const std::exception &) {
		cache.values.clear();
	}
	return cache;
}

// A value of haven/player.ini ("key=value" lines), empty if missing.
std::string HavenIniValue(const std::string &key)
{
	const RetroPerfScope perf(PerfIni);
	static std::mutex lock; // the engine thread reads it; the lock keeps any other reader safe
	const std::lock_guard<std::mutex> guard(lock);
	const IniCache &ini = PlayerIni();
	const auto it = ini.values.find(key);
	return it != ini.values.end() ? it->second : std::string();
}

// The state of an interior for this visit: player.ini "state.<id>=<name>" when
// its layout knows that state and its layout reads well, else the default one.
void ChooseInteriorState(size_t index)
{
	InteriorState[index] = nullptr;
	const InteriorLayout &base = ReadInterior(index);
	if (!base.ok || base.states.empty()) return;
	// A state set during this session (the trap of Adria opened) before the one the API wrote.
	const auto session = H.sessionStates.find(InteriorDefs[index].id);
	const std::string wanted = session != H.sessionStates.end() ? session->second : HavenIniValue(std::string("state.") + InteriorDefs[index].id);
	if (wanted.empty()) return;
	for (const auto &[state, asset] : base.states) {
		if (state != wanted) continue;
		auto [it, added] = InteriorStates.try_emplace(asset);
		if (added) {
			it->second.read = true;
			ParseInterior(index, asset.c_str(), it->second);
		}
		if (it->second.ok) InteriorState[index] = &it->second;
		RetroCoreLogInfo(std::string("Haven: ") + InteriorDefs[index].id + " state " + state + (it->second.ok ? "." : " refused, the default one."));
		return;
	}
	RetroCoreLogInfo(std::string("Haven: ") + InteriorDefs[index].id + " has no state " + wanted + ", the default one.");
}

// Enters an interior; spawn: where the hero appears (empty: the spawn of its
// layout). Every visit rebuilds it from the map: nothing of a former visit is kept.
void EnterInterior(size_t index, std::optional<Point> spawn)
{
	if (!InteriorAvailable(index) || MyPlayer == nullptr) return;
	// Adria's cellar found: her trap stays open from now on (shack state "ouverte", 09/12).
	if (std::strcmp(InteriorDefs[index].id, "adria_cellar") == 0) RetroHavenSetState("state.witch", "ouverte");
	ChooseInteriorState(index);
	ReleaseSeat();
	H.doorHold = { -1, -1 };
	Player &player = *MyPlayer;
	const _setlevels level = InteriorDefs[index].level;
	player._pSLvlVisited[level] = false;
	setlvltype = DTYPE_CATHEDRAL;
	InteriorSpawn = spawn;
	BeginPlaceChange();
	RetroCoreLogInfo(std::string("Haven: entering the ") + InteriorDefs[index].id + ".");
	StartNewLvl(player, WM_DIABSETLVL, level);
}

} // namespace

namespace {

// The door of an interior, or one of the tiles of its wide entry (door_tiles).
bool IsDoorOf(const InteriorLayout &layout, Point tile)
{
	return layout.door == tile || std::find(layout.doorTiles.begin(), layout.doorTiles.end(), tile) != layout.doorTiles.end();
}

bool InDoorBand(const InteriorLayout &layout, Point tile)
{
	return std::find(layout.doorTiles.begin(), layout.doorTiles.end(), tile) != layout.doorTiles.end();
}

} // namespace

bool RetroHavenCheckDoors()
{
	if (!H.active || gbIsMultiplayer || MyPlayer == nullptr) return false;
	const char *place = CurrentPlace();
	if (*place == '\0') return false;
	const Point tile = MyPlayer->position.tile;
	// A door, a stair or an exit is taken by stepping onto it, never by standing
	// on it (user, 10/12: the tavern stairs looped): standing still, nothing.
	const bool entered = tile != H.standLast;
	H.standLast = tile;
	H.aheadLast = { -1, -1 }; // standing: the next step towards a door counts again
	if (!entered) return true;
	// The ways down of an interior (the stairs of the cathedral): the request for
	// the dungeon of the former church door, and the hero walks back (08/12).
	if (const InteriorLayout *room = Here(); room != nullptr) {
		for (const InteriorLayout::Portal &portal : room->portals) {
			if (std::find(portal.tiles.begin(), portal.tiles.end(), tile) == portal.tiles.end()) continue;
			if (portal.level <= 0) {
				// A way down not linked to the dungeon yet: its message, and back.
				if (SDL_GetTicks() - H.lastPortalAt > 2000) {
					InitDiabloMsg(std::string(_(portal.message.c_str())));
					RetroCoreLogInfo("Haven: stairs " + portal.id + " of the " + place + " not linked yet.");
				}
				H.lastPortalAt = SDL_GetTicks();
				NetSendCmdLoc(MyPlayerId, true, CMD_WALKXY, portal.back);
				return true;
			}
			if (H.lastPortal != portal.level || SDL_GetTicks() - H.lastPortalAt > 2000)
				RetroCoreLogInfo("Haven: stairs " + portal.id + " of the " + place + ".");
			RetroHavenPortal(portal.level, portal.back);
			return true;
		}
	}
	for (size_t i = 0; i < InteriorCount; i++) {
		if (!InteriorAvailable(i)) continue;
		const InteriorLayout &layout = Interiors[i];
		if (layout.parent != place || !IsDoorOf(layout, tile)) continue;
		// The hero came to talk to the owner (store or quest text open while he
		// stands on the door): the door waits until he steps off it.
		if (stextflag != TalkID::None || qtextflag) {
			if (H.doorHold != tile) RetroCoreLogInfo(std::string("Haven: door of the ") + InteriorDefs[i].id + " held (talk).");
			H.doorHold = tile;
			return true;
		}
		if (H.doorHold == tile) return true;
		// The owner stands in front of the house: the hero talks to him, he does not enter (user, 09/12).
		if (layout.parent == "town" && VillageOwnerAtDoor(InteriorDefs[i].id, layout.door)) {
			if (H.doorHold != tile) RetroCoreLogInfo(std::string("Haven: door of the ") + InteriorDefs[i].id + " held (its owner is in front of it).");
			H.doorHold = tile;
			return true;
		}
		EnterInterior(i, std::nullopt);
		return true;
	}
	return false;
}

bool RetroHavenCheckDoorAhead()
{
	if (!H.active || gbIsMultiplayer || MyPlayer == nullptr) return false;
	const Player &player = *MyPlayer;
	const Point ahead = player.position.future;
	// Only the last step of the walk (a click on the door, or the pad pushed towards it): a path that goes on beyond
	// the door does not go in, as before (the door was taken when the hero stood on it). A wide entry (door_tiles,
	// the band under the forge awning) is taken by any step that goes into it, from a tile outside it.
	if (!player.isWalking() || ahead == player.position.tile) return false;
	const bool lastStep = player.walkpath[0] == WALK_NONE;
	const char *place = CurrentPlace();
	if (*place == '\0') return false;
	// The same step, already handled; only in the same place (11/12, bench: out of the tavern without standing still,
	// the first step back towards its door was swallowed and the hero walked onto the door).
	if (ahead == H.aheadLast && H.aheadPlace == place) return true;
	if (const InteriorLayout *room = Here(); room != nullptr) {
		if (lastStep && std::find(room->exits.begin(), room->exits.end(), ahead) != room->exits.end()) {
			RetroCoreLogInfo(std::string("Haven: exit of the ") + place + " from the tile in front of it.");
			H.aheadPlace = place;
			RetroHavenLeaveInterior();
			H.aheadLast = ahead;
			return true;
		}
	}
	for (size_t i = 0; i < InteriorCount; i++) {
		if (!InteriorAvailable(i)) continue;
		const InteriorLayout &layout = Interiors[i];
		if (layout.parent != place || !IsDoorOf(layout, ahead)) continue;
		if (!lastStep && !(InDoorBand(layout, ahead) && !IsDoorOf(layout, player.position.tile))) continue;
		// Talking, or the owner in front of his house: as RetroHavenCheckDoors, the door waits (the hero steps on it).
		if (stextflag != TalkID::None || qtextflag) return false;
		if (layout.parent == "town" && VillageOwnerAtDoor(InteriorDefs[i].id, layout.door)) return false;
		RetroCoreLogInfo(std::string("Haven: door of the ") + InteriorDefs[i].id + " from the tile in front of it.");
		H.aheadPlace = place;
		EnterInterior(i, std::nullopt);
		H.aheadLast = ahead;
		return true;
	}
	return false;
}

void RetroHavenLeaveInterior()
{
	const InteriorLayout *room = Here();
	if (room == nullptr || MyPlayer == nullptr) return;
	ReleaseSeat();
	if (room->parent == "town") {
		RetroCoreLogInfo("Haven: back to Tristram.");
		BeginPlaceChange();
		StartNewLvl(*MyPlayer, WM_DIABRTNLVL, 0);
		return;
	}
	// Back to the parent interior, in front of the door of this one.
	EnterInterior(static_cast<size_t>(InteriorIndex(room->parent)), room->back);
}

bool RetroHavenStoreDoor(int talk)
{
	if (!H.active || gbIsMultiplayer || setlevel || leveltype != DTYPE_TOWN || talk == static_cast<int>(TalkID::None)) return false;
	// Only when the owner stands in front of the house (2 tiles of its door): elsewhere or inside,
	// the house opens by its door and the menu does not offer it (user, 09/12).
	for (size_t i = 0; i < InteriorCount; i++)
		if (InteriorAvailable(i) && Interiors[i].parent == "town" && static_cast<int>(Interiors[i].talk) == talk)
			return VillageOwnerAtDoor(InteriorDefs[i].id, Interiors[i].door);
	return false;
}

void RetroHavenEnterFromStore(int talk)
{
	if (!RetroHavenStoreDoor(talk)) return;
	for (size_t i = 0; i < InteriorCount; i++) {
		if (!InteriorAvailable(i) || Interiors[i].parent != "town" || static_cast<int>(Interiors[i].talk) != talk) continue;
		RetroCoreLogInfo(std::string("Haven: store door of the ") + InteriorDefs[i].id + ".");
		EnterInterior(i, std::nullopt);
		return;
	}
}

// Back in Tristram from an interior (11/12, user): the hero stands on the tile in front of its door, turned
// towards the street (from the door to that tile), no longer facing south whatever the house.
void RetroHavenFaceStreet()
{
	if (!H.active || gbIsMultiplayer || MyPlayer == nullptr || leveltype != DTYPE_TOWN) return;
	int index = InteriorIndex(setlvlnum);
	for (int depth = 0; index >= 0 && depth < static_cast<int>(InteriorCount); depth++) {
		const InteriorLayout &layout = ReadInterior(static_cast<size_t>(index));
		if (!layout.ok) return;
		if (layout.parent == "town") {
			if (MyPlayer->position.tile != layout.back || layout.door == layout.back) return;
			const Direction dir = GetDirection(layout.door, layout.back);
			MyPlayer->_pdir = dir;
			NewPlrAnim(*MyPlayer, player_graphic::Stand, dir);
			RetroCoreLogInfo(std::string("Haven: back from the ") + InteriorDefs[index].id + ", facing the street.");
			return;
		}
		index = InteriorIndex(layout.parent);
	}
}

Point RetroHavenInteriorReturn()
{
	const int index = InteriorIndex(setlvlnum);
	return index >= 0 ? TownTileOf(static_cast<size_t>(index)) : Point { 55, 64 };
}

namespace {

// ---------------------------------------------------------------- tavern graphics
// Sprites of the tavern furniture, kept until the next visit (objects point at them).
std::vector<std::pair<std::string, OwnedClxSpriteList>> TavernSprites;
// Our tiles were joined for the level being loaded (RetroHavenTavernTiles):
// the tavern then takes the palette they are painted in.
bool TavernOwnTiles = false;

uint32_t ReadLe32(const std::byte *p)
{
	return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16)
	    | (static_cast<uint32_t>(p[3]) << 24);
}

void WriteLe32(std::byte *p, uint32_t v)
{
	for (int i = 0; i < 4; i++) p[i] = static_cast<std::byte>((v >> (8 * i)) & 0xFF);
}

uint16_t ReadLe16(const std::byte *p)
{
	return static_cast<uint16_t>(static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8));
}

std::optional<ClxSpriteList> TavernSprite(const std::string &path, int width)
{
	const std::string key = path + "#" + std::to_string(width);
	for (const auto &[name, list] : TavernSprites)
		if (name == key) return ClxSpriteList(list);
	if (!FindAsset(path + ".cel").ok()) {
		RetroCoreLogInfo("Haven: tavern sprite missing: " + path + ".cel");
		return std::nullopt;
	}
	try {
		TavernSprites.emplace_back(key, LoadCel(path.c_str(), static_cast<uint16_t>(width)));
	} catch (const std::exception &e) {
		RetroCoreLogInfo(std::string("Haven: tavern sprite refused: ") + path + ": " + e.what());
		return std::nullopt;
	}
	return ClxSpriteList(TavernSprites.back().second);
}

// Floor decor of the level (rugs): drawn by RetroHavenDrawFloorDecor.
struct FloorDecor {
	Point at;
	ClxSpriteList sprites;
	int width = 64;
	int frames = 1;
	int delay = 1;
	bool lit = true;
	Displacement offset { 0, 0 };
};
std::vector<FloorDecor> TavernFloorDecor;
// Drawing offset of each object of the level (furniture "offset"), by object
// index; reset with the floor decor at every level load.
std::array<Displacement, MAXOBJECTS> TavernObjectOffset {};
bool TavernOffsetsActive = false;
std::array<bool, MAXOBJECTS> StashChests {}; // objets « use: stash » du niveau (remis a zero a chaque chargement)
// Void tiles of the level (outside the room): black, nothing drawn on them.
bool TavernVoidActive = false;
std::array<std::array<bool, MAXDUNY>, MAXDUNX> TavernVoid {};
// The room shown is a generated view cut into pieces (layout "view"), set by
// RetroHavenLoadInterior once its pieces are in place.
bool ViewActive = false;
// A view that lights its tiles (5th value of "view"): heroes, folk and
// objects take the brighter of the painted light of their tile and the
// dynamic light of the engine (the hero's halo, spells, the flames of the
// view made lights of the game), never darker than the floor.
bool ViewLit = false;
int ViewLightFloor = LightsMax - 1;
int ViewHeroLight = 0;
// What the light of the room was baked for (HourKey), -1: a room that keeps its light.
int RoomHourKey = -1;
// Frame shown by each flame of the room (-1: none yet), and its light.
std::vector<int> FlameFrame;
// Screens of the view: the pieces their tiles show when off (read at entry), and whether each one is on.
std::vector<std::vector<uint16_t>> ScreenBase;
std::vector<bool> ScreenOn;
// (1249h) Each tile of a screen is on or off by itself: the screen says WHEN (a "when" tile), the tile says WHETHER it
// stands in front of the place that triggers it (ScreenTileHides).
std::vector<std::vector<bool>> ScreenTileOn;
std::vector<int> FlameLights;
// Lines of the grid that block in the interior loaded (layout "edges"): bit 1
// the line east of the tile, bit 2 the line south of it.
bool EdgesActive = false;
// Diagonal steps of the room allowed past a solid side tile (layout "passes").
std::vector<std::pair<Point, Point>> DiagonalPasses;
std::array<std::array<uint8_t, MAXDUNY>, MAXDUNX> EdgeLines {};

bool EdgeLine(int x, int y, uint8_t bit)
{
	return x >= 0 && y >= 0 && x < MAXDUNX && y < MAXDUNY && (EdgeLines[x][y] & bit) != 0;
}

// The light tables of the game shade along the ramps of 16 colours of its
// palettes (MakeLightTable); the first half of the palette of a view has no
// such ramps (an object shaded by them turns black). In a view that lights
// its tiles, each level takes the colour of the palette nearest to the
// colour darkened; level 0 stays the identity (the view as painted).
void ViewLightTables()
{
	if (HeadlessMode) return;
	for (int level = 1; level < LightsMax; level++) {
		const int keep = 15 - level; // out of 15
		auto &table = LightTables[level];
		table[0] = 0;
		for (int c = 1; c < 256; c++) {
			const int r = orig_palette[c].r * keep / 15, g = orig_palette[c].g * keep / 15, b = orig_palette[c].b * keep / 15;
			int best = 0, bestDistance = 3 * 255 * 255 + 1;
			for (int n = 0; n < 255; n++) { // 255 darkens at any light: never a target
				const int dr = orig_palette[n].r - r, dg = orig_palette[n].g - g, db = orig_palette[n].b - b;
				const int distance = 3 * dr * dr + 4 * dg * dg + 2 * db * db;
				if (distance < bestDistance) {
					bestDistance = distance;
					best = n;
				}
			}
			table[c] = static_cast<uint8_t>(best);
		}
	}
}

// Radius of the light of the game made for a flame: its glow (in tiles) less
// one, the falloff of the game reaching one tile further than its radius.
uint8_t FlameRadius(const InteriorLayout::Flame &flame)
{
	return static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(flame.glow)) - 1, 1, 14));
}

// The hour seen from inside (user, 10/12: "or else the inside of the house must darken too"): a room of the town (its
// parent is the town, or it has windows: the "lights" of its layout) follows the light of the hour of the game, the
// one of the town outside. By day it is the room as laid out (ambient_light, daylight by its windows); at night its
// ambient light is NightDim levels darker and its windows give no light: only the flames, the fixed lights of its
// furniture and the hero's halo light it. Between them (dawn, dusk), the dimness and the radius of the windows follow
// the light level. The cellars, the gallery and the crypt keep their own light.
constexpr int NightDim = 4;

bool InsideMap(Point tile);

bool FollowsHour(const InteriorLayout &layout)
{
	return !layout.lights.empty() || layout.parent == "town";
}

int RoomHourLevel(const InteriorLayout &layout)
{
	return FollowsHour(layout) ? std::clamp(VillageHourLevel(), 0, 64) : 64;
}

int HourAmbient(const InteriorLayout &layout, int day)
{
	return std::clamp(layout.ambientLight + (NightDim * (64 - day) + 32) / 64, 0, LightsMax - 2);
}

int HourWindowRadius(int radius, int day)
{
	return (radius * day + 32) / 64;
}

// What the light of the room depends on: its ambient light and the radius of its windows.
int HourKey(const InteriorLayout &layout, int day)
{
	return HourAmbient(layout, day) * 64 + (layout.lights.empty() ? 0 : HourWindowRadius(16, day));
}

// The light of the room before the lights of the game (written in dLight; the engine saves it as dPreLight).
void BakeRoomLight(const InteriorLayout &layout, bool view, int day)
{
	const auto ambient = static_cast<uint8_t>(HourAmbient(layout, day));
	for (int x = 0; x < MAXDUNX; x++)
		for (int y = 0; y < MAXDUNY; y++)
			dLight[x][y] = ambient;
	if (!view) return;
	for (const InteriorLayout::ViewPiece &tile : layout.view) {
		if (tile.light == 255) continue;
		dLight[tile.at.x][tile.at.y] = std::min(dLight[tile.at.x][tile.at.y], tile.light);
	}
	for (const auto &[at, radius] : layout.lights) {
		const int r = HourWindowRadius(radius, day);
		if (r > 0 && InsideMap(at)) DoLighting(at, static_cast<uint8_t>(r), {});
	}
}

// In a room, the hour goes on: its light is baked again when it changes, then the lights of the game are laid on it.
void FollowTheHour(const InteriorLayout &room)
{
	if (!FollowsHour(room) || RoomHourKey < 0) return;
	const int day = RoomHourLevel(room);
	const int key = HourKey(room, day);
	if (key == RoomHourKey) return;
	RoomHourKey = key;
	BakeRoomLight(room, true, day);
	for (const InteriorFurniture &f : room.furniture)
		if (f.light > 0 && InsideMap(f.at)) DoLighting(f.at, static_cast<uint8_t>(f.light), {});
	SavePreLighting();
	UpdateLighting = true; // ProcessLightList lays every light of the game (flames, the hero) on the new light
	RetroCoreLogInfo("Haven: light of the hour " + std::to_string(day) + "/64 in the room (ambient " + std::to_string(HourAmbient(room, day)) + ").");
}

// (1249h) A tile of a screen stands in front of a hero (or a seat) at `at` when its piece can cover him: it is drawn
// after him, 1 to 9 rows of 16 px further down the screen (a piece is 160 px high), in his column or a neighbouring one
// (a piece is 64 px wide, one column is 32 px, the hero about 48 px wide).
bool ScreenTileHides(Point tile, Point at)
{
	const int rows = (tile.x + tile.y) - (at.x + at.y);
	const int columns = (tile.x - tile.y) - (at.x - at.y);
	return rows >= 1 && rows <= 9 && columns >= -1 && columns <= 1;
}

// Every game frame in an interior with a view: the flames play their loop
// (the pieces of their tiles change), the light around each flame flickers
// one level with it, and the hero takes the light of his tile.
void UpdateViewLight(uint32_t now)
{
	const InteriorLayout *room = Here();
	if (room == nullptr || !ViewActive) return;
	if (ViewLit) FollowTheHour(*room);
	// The hero's halo in a lit view: its own radius (none at 0); the game
	// sets it back after a change of equipment, so it is kept every frame.
	if (ViewLit && MyPlayer->lightId != NO_LIGHT) {
		if (ViewHeroLight == 0) {
			AddUnLight(MyPlayer->lightId);
			MyPlayer->lightId = NO_LIGHT;
		} else if (Lights[MyPlayer->lightId].radius != ViewHeroLight) {
			ChangeLightRadius(MyPlayer->lightId, static_cast<uint8_t>(ViewHeroLight));
		}
	}
	// Partitions seen through while the hero stands behind them.
	if (ScreenOn.size() == room->screens.size() && MyPlayer != nullptr) {
		const Point here = MyPlayer->position.tile;
		const Point next = MyPlayer->position.future;
		// Les places prises (heros local assis, fantomes du lieu assis) : "when_seated".
		std::vector<Point> seatedTiles;
		if (H.seated && H.seatTable >= 0 && H.seatTable < static_cast<int>(room->tables.size()) && H.seatNumber >= 1
		    && H.seatNumber <= static_cast<int>(room->tables[H.seatTable].seats.size()))
			seatedTiles.push_back(room->tables[H.seatTable].seats[H.seatNumber - 1]);
		for (const Ghost &ghost : H.ghosts)
			if (ghost.seated && ghost.place == CurrentPlace()) seatedTiles.push_back({ ghost.targetX, ghost.targetY });
		// 12/12 soir (1249h, capture 219 du user : « quand je passe derriere le poteau pres de Tremain, la lumiere
		// s'eteint un instant ») : une trame groupe TOUS les supports d'une classe (cathedrale : les quatre piliers est, de
		// 49,42 pres de Tremain a 49,51 pres de l'entree). Passer derriere le pilier 49,42 mettait aussi en trame le pilier
		// 49,45 au milieu de la vue, eclaire en orange par le brasier et le halo du heros : la moitie de ses pixels laissait
		// voir le sol sombre, la lumiere semblait s'eteindre. Desormais chaque case d'une trame ne passe en trame que si
		// elle est DEVANT la place qui la declenche (ScreenTileHides) ; les autres restent pleines.
		bool anyChange = false;
		for (size_t i = 0; i < room->screens.size(); i++) {
			const InteriorLayout::Screen &screen = room->screens[i];
			std::vector<Point> triggers;
			if (std::find(screen.when.begin(), screen.when.end(), here) != screen.when.end()) triggers.push_back(here);
			if (next != here && std::find(screen.when.begin(), screen.when.end(), next) != screen.when.end()) triggers.push_back(next);
			for (const Point seat : seatedTiles)
				if (std::find(screen.whenSeated.begin(), screen.whenSeated.end(), seat) != screen.whenSeated.end()) triggers.push_back(seat);
			// Une place dont aucune case n'est devant elle (cas du dessin, ex. etage de la taverne 21,23 : le heros sous
			// le support) garde l'ancienne regle : toute la trame.
			bool whole = false;
			for (const Point trigger : triggers) {
				bool one = false;
				for (const Point tile : screen.tiles) one = one || ScreenTileHides(tile, trigger);
				whole = whole || !one;
			}
			bool any = false;
			for (size_t k = 0; k < screen.tiles.size() && k < ScreenTileOn[i].size(); k++) {
				bool on = whole;
				for (const Point trigger : triggers) on = on || ScreenTileHides(screen.tiles[k], trigger);
				any = any || on;
				if (on == ScreenTileOn[i][k]) continue;
				ScreenTileOn[i][k] = on;
				dPiece[screen.tiles[k].x][screen.tiles[k].y] = on ? screen.pieces[k] : ScreenBase[i][k];
				anyChange = true;
			}
			ScreenOn[i] = any;
		}
		// Une case de flamme rendue a sa piece de depart : la flamme y remet son image du moment au tour suivant.
		if (anyChange) std::fill(FlameFrame.begin(), FlameFrame.end(), -1);
	}
	if (FlameFrame.size() != room->flames.size()) return;
	for (size_t i = 0; i < room->flames.size(); i++) {
		const InteriorLayout::Flame &flame = room->flames[i];
		// A phase per flame, so that two flames never beat together.
		const int frame = static_cast<int>((now * static_cast<uint32_t>(flame.fps) / 1000 + i * 3) % flame.frames.size());
		if (frame == FlameFrame[i]) continue;
		FlameFrame[i] = frame;
		for (size_t k = 0; k < flame.tiles.size(); k++) {
			// A partition seen through holds the tile: the flame waits there.
			bool screened = false;
			for (size_t i2 = 0; i2 < room->screens.size() && i2 < ScreenTileOn.size() && !screened; i2++)
				for (size_t k2 = 0; k2 < room->screens[i2].tiles.size() && k2 < ScreenTileOn[i2].size() && !screened; k2++)
					screened = ScreenTileOn[i2][k2] && room->screens[i2].tiles[k2] == flame.tiles[k];
			if (!screened) dPiece[flame.tiles[k].x][flame.tiles[k].y] = flame.frames[frame][k];
		}
		// The light of the flame breathes with its loop (radius one tile larger
		// on some frames): a light of the game, added to the painted light.
		if (i < FlameLights.size() && FlameLights[i] != NO_LIGHT) {
			constexpr uint8_t Breath[] = { 0, 1, 0, 0, 1, 1, 0, 1 };
			ChangeLightRadius(FlameLights[i], static_cast<uint8_t>(FlameRadius(flame) + Breath[frame & 7]));
		}
	}
}

std::string TileText(Point tile)
{
	return std::to_string(tile.x) + "," + std::to_string(tile.y);
}

bool InsideMap(Point tile)
{
	return tile.x > 0 && tile.y > 0 && tile.x < MAXDUNX - 1 && tile.y < MAXDUNY - 1;
}

// A free object for a piece of furniture standing where the map has none: the
// same slot bookkeeping as AddObject, but no native setup (no graphics of a
// native type to load, no logic): OBJ_SKPILE is a type no code acts upon, and
// every field the engine reads is set here.
Object *AddFreeObject(Point tile)
{
	if (ActiveObjectCount >= MAXOBJECTS || dObject[tile.x][tile.y] != 0) return nullptr;
	const int oi = AvailableObjects[0];
	AvailableObjects[0] = AvailableObjects[MAXOBJECTS - 1 - ActiveObjectCount];
	ActiveObjects[ActiveObjectCount] = oi;
	ActiveObjectCount++;
	dObject[tile.x][tile.y] = static_cast<int8_t>(oi + 1);
	Object &object = Objects[oi];
	object = Object {};
	object._otype = OBJ_SKPILE;
	object.position = tile;
	object._oAnimFlag = false;
	object._oAnimDelay = 1000;
	object._oAnimLen = 1;
	object._oAnimFrame = 1;
	object._oAnimWidth = 96;
	object._oSolidFlag = true;
	object._oMissFlag = false;
	object.applyLighting = true;
	object._oDelFlag = false;
	object._oBreak = 0;
	object._oSelFlag = 0;
	object._oPreFlag = false;
	object._oTrapFlag = false;
	object._oDoorFlag = false;
	object._olid = NO_LIGHT;
	object._oVar1 = -1; // no light managed by the object itself
	return &object;
}

// The furniture of the layout: map objects dressed, free objects made, floor
// decor listed, fixed lights baked into the room light (before
// SavePreLighting, which LoadGameLevel calls after LoadSetMap).
// Taverne v2 : index de l'objet de chaque meuble nomme ("id"), pour les calques (retro_taverne.cpp).
std::vector<std::pair<std::string, int>> TavernFurnitureIds;

void PlaceTavernFurniture(const std::vector<InteriorFurniture> &list)
{
	TavernSprites.clear();
	TavernFurnitureIds.clear();
	TavernSprites.reserve(list.size());
	TavernFloorDecor.clear();
	int dressed = 0, made = 0, decor = 0, lights = 0;
	for (const InteriorFurniture &f : list) {
		if (!InsideMap(f.at)) continue;
		if (f.light > 0) {
			DoLighting(f.at, static_cast<uint8_t>(f.light), {});
			lights++;
		}
		std::optional<ClxSpriteList> sprites;
		if (!f.sprite.empty() && !HeadlessMode) {
			sprites = TavernSprite(f.sprite, f.width);
			if (!sprites) continue;
		}
		if (f.floor) {
			if (!sprites) continue;
			TavernFloorDecor.push_back({ f.at, *sprites, f.width, std::min<int>(f.frames, static_cast<int>(sprites->numSprites())), f.delay, f.lit != 0, f.offset });
			decor++;
			continue;
		}
		const int id = dObject[f.at.x][f.at.y];
		Object *carrier = nullptr;
		if (id > 0 && Objects[id - 1].position == f.at) {
			carrier = &Objects[id - 1];
		} else if (id == 0 && (sprites || HeadlessMode)) {
			// A free object needs its own sprite (a native type's look is not loaded).
			carrier = AddFreeObject(f.at);
			if (carrier != nullptr) made++;
		}
		if (carrier == nullptr) {
			RetroCoreLogInfo("Haven: furniture refused at " + TileText(f.at) + " (tile taken, no sprite or too many objects).");
			continue;
		}
		Object &object = *carrier;
		const int objectId = dObject[f.at.x][f.at.y];
		if (f.offset != Displacement { 0, 0 }) {
			TavernObjectOffset[objectId - 1] = f.offset;
			TavernOffsetsActive = true;
		}
		int frames = f.frames;
		if (sprites) {
			object._oAnimData.emplace(*sprites);
			object._oAnimWidth = static_cast<uint16_t>(f.width);
			frames = std::min<int>(frames, static_cast<int>(sprites->numSprites()));
		}
		frames = std::max(frames, 1);
		object._oAnimLen = static_cast<uint32_t>(frames);
		object._oAnimFlag = frames > 1 ? 1 : 0;
		object._oAnimDelay = f.delay;
		object._oAnimCnt = 0;
		object._oAnimFrame = static_cast<uint32_t>(std::clamp(f.frame, 1, frames));
		if (f.solid >= 0) object._oSolidFlag = f.solid != 0;
		object._oPreFlag = f.pre;
		if (f.lit >= 0) object.applyLighting = f.lit != 0;
		if (f.stash && object._otype == OBJ_SKPILE) {
			object._oSelFlag = 1; // se vise (souris, manette) et s'actionne comme un objet du jeu
			StashChests[static_cast<size_t>(objectId - 1)] = true;
			RetroCoreLogInfo("Haven: stash chest at " + TileText(f.at) + ".");
		}
		for (const Displacement d : f.blocks) {
			const Point tile = f.at + d;
			if (!InsideMap(tile) || dObject[tile.x][tile.y] != 0) continue;
			dObject[tile.x][tile.y] = static_cast<int8_t>(-objectId);
		}
		if (!f.id.empty()) TavernFurnitureIds.emplace_back(f.id, objectId - 1);
		if (id != 0) dressed++;
	}
	if (!list.empty())
		RetroCoreLogInfo("Haven: tavern furniture: " + std::to_string(dressed) + " dressed, " + std::to_string(made) + " free, " + std::to_string(decor)
		    + " floor decor, " + std::to_string(lights) + " lights (" + std::to_string(list.size()) + " in the layout, " + std::to_string(ActiveObjectCount)
		    + " objects).");
}

// Objects of the game in a view: our sprite on the object of the map, which
// keeps its type, its frames and its behaviour (needs as many frames).
void DressThings(const std::vector<InteriorLayout::Thing> &things)
{
	int dressed = 0;
	for (const InteriorLayout::Thing &thing : things) {
		if (!InsideMap(thing.at) || HeadlessMode) continue;
		const int id = dObject[thing.at.x][thing.at.y];
		if (id <= 0 || Objects[id - 1].position != thing.at) {
			RetroCoreLogInfo("Haven: no object of the map at " + TileText(thing.at) + " for " + thing.sprite + ".");
			continue;
		}
		Object &object = Objects[id - 1];
		const std::optional<ClxSpriteList> sprites = TavernSprite(thing.sprite, thing.width);
		const uint32_t needed = std::max<uint32_t>(object._oAnimLen, object._oAnimFrame + (object.IsChest() ? 2 : 0));
		if (!sprites || sprites->numSprites() < needed) {
			RetroCoreLogInfo("Haven: sprite refused for the object at " + TileText(thing.at) + " (" + std::to_string(needed) + " frames needed).");
			continue;
		}
		object._oAnimData.emplace(*sprites);
		object._oAnimWidth = static_cast<uint16_t>(thing.width);
		dressed++;
	}
	if (!things.empty())
		RetroCoreLogInfo("Haven: objects of the game dressed: " + std::to_string(dressed) + " of " + std::to_string(things.size()) + ".");
}

// Void tiles: the listed megatiles of the map, and every tile outside it.
void MarkVoid(const std::vector<int> &megatiles)
{
	TavernVoidActive = !megatiles.empty();
	for (auto &column : TavernVoid) column.fill(false);
	if (!TavernVoidActive) return;
	int count = 0;
	for (int x = 0; x < MAXDUNX; x++) {
		for (int y = 0; y < MAXDUNY; y++) {
			const int mx = (x - 16) / 2, my = (y - 16) / 2;
			const bool outside = x < 16 || y < 16 || mx >= DMAXX || my >= DMAXY;
			if (outside || std::find(megatiles.begin(), megatiles.end(), static_cast<int>(dungeon[mx][my])) != megatiles.end()) {
				TavernVoid[x][y] = true;
				count++;
			}
		}
	}
	RetroCoreLogInfo("Haven: tavern void tiles: " + std::to_string(count) + ".");
}

} // namespace

bool RetroHavenIsStashChest(const Object &object)
{
	const ptrdiff_t index = &object - &Objects[0];
	return H.active && index >= 0 && index < MAXOBJECTS && StashChests[static_cast<size_t>(index)] && object._otype == OBJ_SKPILE;
}

bool RetroHavenOperateStashChest(const Player &player, const Object &object)
{
	if (!RetroHavenIsStashChest(object)) return false;
	if (&player == MyPlayer) {
		RetroCoreLogInfo("Haven: stash chest opened.");
		RetroCoffreOpenPanel();
	}
	return true;
}

Point KeptClear(const std::string &place, Point tile)
{
	const int index = InteriorIndex(place);
	if (index < 0 || !Interiors[index].ok) return tile;
	const InteriorLayout &room = Interiors[index];
	const auto kept = [&room](Point t) { return std::find(room.keepClear.begin(), room.keepClear.end(), t) != room.keepClear.end(); };
	if (room.keepClear.empty() || !kept(tile)) return tile;
	// La case libre (sol de la vue, hors cases gardees) la plus proche.
	Point best = tile;
	int bestWeight = 1 << 30;
	for (const InteriorLayout::ViewPiece &v : room.view) {
		if (v.solid || kept(v.at)) continue;
		const int dx = v.at.x - tile.x, dy = v.at.y - tile.y;
		const int weight = std::max(std::abs(dx), std::abs(dy)) * 100 + dx * dx + dy * dy;
		if (weight < bestWeight) {
			bestWeight = weight;
			best = v.at;
		}
	}
	return best;
}

Displacement RetroHavenPlayerOffset(const Player &player)
{
	const InteriorLayout *room = Here();
	if (room != nullptr && &player == MyPlayer && H.counterAnchor.x >= 0) {
		// Comptoir (13/12) : le heros s'avance vers le comptoir pendant le dernier pas vers sa place et recule pendant le
		// premier pas qui la quitte (progression de l'animation de marche, comme GetOffsetForWalking) ; immobile sur sa
		// place, le decalage entier. Ailleurs : rien, et la place quittee est oubliee.
		const Point anchor = H.counterAnchor;
		Displacement nudge { 0, 0 };
		if (player.isWalking()) {
			const int p = player.AnimInfo.getAnimationProgress();
			const int b = AnimationInfo::baseValueFraction;
			if (player.position.old == anchor && player.position.future != anchor)
				nudge = { H.counterNudge.deltaX * (b - p) / b, H.counterNudge.deltaY * (b - p) / b };
			else if (player.position.future == anchor)
				nudge = { H.counterNudge.deltaX * p / b, H.counterNudge.deltaY * p / b };
		} else if (player.position.tile == anchor) {
			nudge = H.counterNudge;
		}
		const bool held = H.seatTable >= 0 && H.seatTable < static_cast<int>(room->tables.size()) && room->tables[H.seatTable].stand;
		// Banc (variable NELFEPLAY_BANC_COMPTOIR, jamais en production) : chaque valeur nouvelle du decalage au journal.
		static const bool banc = [] { const char *v = std::getenv("NELFEPLAY_BANC_COMPTOIR"); return v != nullptr && *v != '\0' && *v != '0'; }();
		static Displacement dernier { 0, 0 };
		if (banc && nudge != dernier) {
			dernier = nudge;
			RetroCoreLogInfo("Haven: counter nudge " + std::to_string(nudge.deltaX) + "," + std::to_string(nudge.deltaY) + " (mode "
			    + std::to_string(static_cast<int>(player._pmode)) + ", progress " + std::to_string(player.AnimInfo.getAnimationProgress()) + ").");
		}
		if (nudge == Displacement { 0, 0 } && !held && !(player.isWalking() && (player.position.old == anchor || player.position.future == anchor)))
			H.counterAnchor = { -1, -1 };
		if (held || nudge != Displacement { 0, 0 }) return nudge;
	}
	if (room == nullptr || &player != MyPlayer) return { 0, 0 };
	if (!H.seated || H.seatTable < 0 || H.seatTable >= static_cast<int>(room->tables.size())) {
		// La place quittee : son decalage pendant le lever, puis ramene a zero (retours 226).
		// (226b) le decalage tient pendant toute la transition, puis tombe d'un coup : RetroHavenHeroFeetSmoothing garde les
		// pieds en place a ce moment (decalage et changement de feuille ensemble) et les ramene en douceur.
		if (LeaveSeatTicks < 0 && RetroAnimSocialeEnCours(player).empty()) LeaveSeatTicks = 0;
		if (LeaveSeatTicks < 0) return LeaveSeatOffset;
		return { 0, 0 };
	}
	return RetroTaverneSeatOffset(room->tables[H.seatTable].id, H.seatNumber);
}

// ---------------------------------------------------------------- pieds du heros sans saut (retours 226b)
// Mesure au banc (classe guerrier, armure legere, epee et bouclier) : la derniere image de sit_chair_up est calee a 2,5 px
// pres sur l'allure native DE LA VILLE (wldst), mais les interieurs du havre sont des niveaux « cathedrale » ou l'allure
// native est celle du donjon (wldas, en garde, bouclier leve) : pieds de 2 a 8 px a cote selon la direction ; avec la
// chute du decalage de la place, le heros sautait au dernier instant du lever. Au lieu de recaler chaque feuille sur
// chaque allure (arme, armure, classe), le dessin garde la position des PIEDS au moment du changement et la ramene.
namespace {

struct PiedsMesure {
	Displacement pieds { 0, 0 }; // pieds dans le repere de l'image (x depuis la gauche, y depuis le bas, vers le haut negatif)
	bool ok = false;
};

std::map<const uint8_t *, PiedsMesure> PiedsCache;

PiedsMesure MesurerPieds(ClxSprite sprite)
{
	auto it = PiedsCache.find(sprite.pixelData());
	if (it != PiedsCache.end()) return it->second;
	PiedsMesure r;
	const int w = sprite.width(), h = sprite.height();
	if (w > 0 && h > 0 && w <= 512 && h <= 512) {
		OwnedSurface s(w, h);
		ClxDraw(s, { 0, h - 1 }, sprite);
		int bas = -1;
		for (int y = h - 1; y >= 0 && bas < 0; y--)
			for (int x = 0; x < w; x++)
				if (s[{ x, y }] != 0) {
					bas = y;
					break;
				}
		if (bas >= 0) {
			int mini = w, maxi = -1;
			for (int y = std::max(0, bas - 5); y <= bas; y++)
				for (int x = 0; x < w; x++)
					if (s[{ x, y }] != 0) {
						mini = std::min(mini, x);
						maxi = std::max(maxi, x);
					}
			r.pieds = { (mini + maxi) / 2, bas - (h - 1) };
			r.ok = true;
		}
	}
	if (PiedsCache.size() > 4096) PiedsCache.clear();
	PiedsCache.emplace(sprite.pixelData(), r);
	return r;
}

struct Lissage {
	bool vu = false;
	Point case_ { -1, -1 };
	int niveau = -1;
	bool social = false;
	bool comptoir = false; // le comptoir (table « stand ») a son propre glissement, avec le pas : on n'y touche pas
	std::string pose;
	Displacement decalage { 0, 0 };
	Point pieds { 0, 0 };      // derniers pieds dessines (ecran), correction comprise
	Displacement depart { 0, 0 }; // correction au moment du changement
	int tours = 0;               // tours de jeu restants du retour
} Lisse;
constexpr int LissageTours = 4;

} // namespace

void RetroHavenFeetSmoothingTick()
{
	if (Lisse.tours > 0) Lisse.tours--;
}

Displacement RetroHavenHeroFeetSmoothing(const Player &player, ClxSprite sprite, bool social, Point spritePosition)
{
	if (!H.active || Here() == nullptr) {
		Lisse = {};
		return { 0, 0 };
	}
	const PiedsMesure m = MesurerPieds(sprite);
	const Displacement decalage = RetroHavenPlayerOffset(player);
	const std::string pose = social ? RetroAnimSocialeEnCours(player) : std::string();
	const Point brut = spritePosition + m.pieds;
	const bool surPlace = player._pmode == PM_STAND && Lisse.vu && Lisse.case_ == player.position.tile && Lisse.niveau == player.plrlevel;
	const bool comptoir = H.counterAnchor.x >= 0;
	const bool change = (social != Lisse.social || pose != Lisse.pose || decalage != Lisse.decalage) && !comptoir && !Lisse.comptoir;
	auto courante = [] {
		return Lisse.tours <= 0 ? Displacement { 0, 0 }
		                        : Displacement { Lisse.depart.deltaX * Lisse.tours / (LissageTours + 1), Lisse.depart.deltaY * Lisse.tours / (LissageTours + 1) };
	};
	// Banc (NELFEPLAY_BANC_PIEDS_SANS_LISSAGE) : mesure du saut sans la correction, jamais en production.
	static const bool sansLissage = [] { const char *v = std::getenv("NELFEPLAY_BANC_PIEDS_SANS_LISSAGE"); return v != nullptr && *v != '\0' && *v != '0'; }();
	if (surPlace && change && m.ok && !sansLissage) {
		const Displacement saut = Lisse.pieds - brut;
		if (std::abs(saut.deltaX) <= 48 && std::abs(saut.deltaY) <= 48 && (saut.deltaX != 0 || saut.deltaY != 0)) {
			Lisse.depart = saut;
			Lisse.tours = LissageTours + 1; // la premiere image garde les pieds exactement en place
			RetroCoreLogInfo("Haven: hero feet kept in place (" + std::to_string(saut.deltaX) + "," + std::to_string(saut.deltaY) + " px, "
			    + (social ? pose : std::string("native")) + ").");
		}
	}
	const Displacement c = courante();
	Lisse.vu = true;
	Lisse.case_ = player.position.tile;
	Lisse.niveau = player.plrlevel;
	Lisse.social = social;
	Lisse.comptoir = comptoir;
	Lisse.pose = pose;
	Lisse.decalage = decalage;
	if (m.ok) Lisse.pieds = brut + c;
	// Banc (NELFEPLAY_BANC_PIEDS) : la position des pieds dessines a chaque image, pour mesurer les sauts.
	static const bool banc = [] { const char *v = std::getenv("NELFEPLAY_BANC_PIEDS"); return v != nullptr && *v != '\0' && *v != '0'; }();
	if (banc && m.ok)
		RetroCoreLogInfo("Haven: feet " + std::to_string(brut.x + c.deltaX) + "," + std::to_string(brut.y + c.deltaY) + " (" + (social ? pose : std::string("native"))
		    + ", offset " + std::to_string(decalage.deltaX) + "," + std::to_string(decalage.deltaY) + ", mode " + std::to_string(static_cast<int>(player._pmode))
		    + ", tile " + std::to_string(player.position.tile.x) + "," + std::to_string(player.position.tile.y) + ").");
	return c;
}

Displacement RetroHavenObjectOffset(const Object &object)
{
	if (!TavernOffsetsActive) return { 0, 0 };
	const ptrdiff_t index = &object - &Objects[0];
	if (index < 0 || index >= MAXOBJECTS) return { 0, 0 };
	return TavernObjectOffset[static_cast<size_t>(index)];
}

bool RetroHavenVoidActive()
{
	return TavernVoidActive;
}

bool RetroHavenViewInterior()
{
	return ViewActive && Here() != nullptr;
}

bool RetroHavenViewLit()
{
	return ViewLit && RetroHavenViewInterior();
}

int RetroHavenLightFloor()
{
	return RetroHavenViewLit() ? ViewLightFloor : LightsMax;
}

bool RetroHavenEdgeBlocks(Point from, Point to)
{
	// A townsperson of the living village stands on the tile (in the town, the Towners of dMonster block).
	// The hero steps through one that waits for him, and through all when he is shut in
	// (user, 10/12: nobody jumps to free him, a narrow way never locks them both).
	if (H.active && setlevel && from != to) {
		const bool hero = MyPlayer != nullptr && from == MyPlayer->position.tile;
		if (hero ? VillageBlocksHero(CurrentPlace(), to) : VillageOccupies(CurrentPlace(), to)) return true;
		// A person of an interior (Tremain, Ogden) stands on his tile: nobody walks
		// through him (user, 10/12: "je traverse le pretre"). He never moves, so the
		// hero standing on his tile may always step off it.
		// Taverne v2 (user, 11/12) : les gens de la taverne se traversent ("folk_walkthrough").
		if (!RetroTaverneFolkWalkthrough())
			for (const TavernNpc &npc : TavernFolk)
				if (npc.tile == to && !RetroFolkGone(npc.id)) return true;
	}
	if (!EdgesActive) return false;
	const int dx = to.x - from.x, dy = to.y - from.y;
	if (std::abs(dx) > 1 || std::abs(dy) > 1) return false;
	// West and north tiles of the pair: the lines between them are theirs.
	const int x = std::min(from.x, to.x), y = std::min(from.y, to.y);
	if (dy == 0) return dx != 0 && EdgeLine(x, y, 1);
	if (dx == 0) return EdgeLine(x, y, 2);
	// A diagonal step cuts the corner of the four tiles: no line may touch it.
	return EdgeLine(x, y, 1) || EdgeLine(x, y + 1, 1) || EdgeLine(x, y, 2) || EdgeLine(x + 1, y, 2);
}

bool RetroHavenDeathKeepsAll(const Player &player)
{
	if (!H.active || gbIsMultiplayer) return false;
	// Expedition sans relance (10/12) : une chute dans le donjon ne coute rien non plus (comme le havre, mort sans perte facon WoW).
	if (&player == MyPlayer && RetroExpeditionUnderway()) return true;
	return player.isOnLevel(0) || (player.plrIsOnSetLevel && IsNelfeInterior(static_cast<_setlevels>(player.plrlevel)));
}

bool RetroHavenHeroFell()
{
	if (MyPlayer == nullptr || !RetroHavenDeathKeepsAll(*MyPlayer)) return false;
	H.reviveAt = std::max<uint32_t>(1, SDL_GetTicks() + 1500);
	RetroExpeditionFell();
	RetroCoreLogInfo("Haven: the hero fell in the " + H.place + ", nothing lost.");
	return true;
}

bool RetroHavenDiagonalPass(Point from, Point to)
{
	for (const auto &[a, b] : DiagonalPasses)
		if ((a == from && b == to) || (a == to && b == from)) return true;
	return false;
}

bool RetroHavenVoidTile(Point tile)
{
	return TavernVoidActive && tile.x >= 0 && tile.y >= 0 && tile.x < MAXDUNX && tile.y < MAXDUNY && TavernVoid[tile.x][tile.y];
}

void RetroHavenDrawFloorDecor(const Surface &out, Point firstTile, Point firstTarget)
{
	if (TavernFloorDecor.empty() || Here() == nullptr) return;
	const uint32_t tick = SDL_GetTicks() / 50; // 20 steps a second, like the game ticks
	for (const FloorDecor &decor : TavernFloorDecor) {
		// Screen position of the tile from the first tile of the view: one
		// step in x = (+32, +16), one step in y = (-32, +16).
		const int dx = decor.at.x - firstTile.x, dy = decor.at.y - firstTile.y;
		const Point target = firstTarget + Displacement { (dx - dy) * (TILE_WIDTH / 2), (dx + dy) * (TILE_HEIGHT / 2) };
		const ClxSprite sprite = decor.sprites[decor.frames > 1 ? (tick / static_cast<uint32_t>(decor.delay)) % static_cast<uint32_t>(decor.frames) : 0];
		const Point position = target + Displacement { -CalculateWidth2(decor.width), 0 } + decor.offset;
		if (position.x + decor.width < 0 || position.x >= out.w() || position.y < 0 || position.y - static_cast<int>(sprite.height()) >= out.h()) continue;
		const uint8_t light = dLight[decor.at.x][decor.at.y];
		if (light >= LightsMax) continue;
		if (decor.lit)
			ClxDrawTRN(out, position, sprite, LightTables[light].data());
		else
			ClxDraw(out, position, sprite);
	}
}

void RetroHavenInteriorTiles()
{
	TavernOwnTiles = false;
	if (H.active) RetroCoffreLevelLoaded();
	RetroTaverneLevelReset();
	// Every level load: no decor and no void until an interior places its own.
	TavernFloorDecor.clear();
	TavernVoidActive = false;
	ViewActive = false;
	ViewLit = false;
	ViewLightFloor = LightsMax - 1;
	FlameFrame.clear();
	FlameLights.clear();
	ScreenBase.clear();
	ScreenOn.clear();
	ScreenTileOn.clear();
	if (EdgesActive) {
		for (auto &column : EdgeLines) column.fill(0);
		EdgesActive = false;
	}
	DiagonalPasses.clear();
	TavernObjectOffset.fill(Displacement { 0, 0 });
	TavernOffsetsActive = false;
	StashChests.fill(false);
	const InteriorLayout *room = Here();
	if (room == nullptr || leveltype != DTYPE_CATHEDRAL || pDungeonCels == nullptr) return;
	const InteriorLayout &layout = *room;
	if (layout.tiles.empty()) return;
	const std::string celPath = layout.tiles + ".cel";
	const std::string minPath = layout.tiles + ".min";
	if (!FindAsset(celPath).ok() || !FindAsset(minPath).ok()) {
		RetroCoreLogInfo("Haven: tavern tiles missing (" + layout.tiles + "), the cathedral's are kept.");
		return;
	}
	try {
		size_t ownSize = 0, patchSize = 0;
		const std::unique_ptr<std::byte[]> own = LoadFileInMem<std::byte>(celPath.c_str(), &ownSize);
		const std::unique_ptr<std::byte[]> patch = LoadFileInMem<std::byte>(minPath.c_str(), &patchSize);
		if (own == nullptr || patch == nullptr || ownSize < 8 || patchSize < 10) throw std::runtime_error("short files");
		// Patch: "NPTM", version 1, blocks per piece (10), count, then per piece
		// its number and its blocks in the .MIN order. A frame number with bit
		// 0x800 is ours (1-based in <tiles>.cel); below, the cathedral's.
		if (std::memcmp(patch.get(), "NPTM", 4) != 0 || ReadLe16(patch.get() + 4) != 1) throw std::runtime_error("not a tile patch");
		const size_t blocks = ReadLe16(patch.get() + 6);
		const size_t count = ReadLe16(patch.get() + 8);
		if (blocks != static_cast<size_t>(MicroTileLen) || patchSize != 10 + count * (blocks + 1) * 2) throw std::runtime_error("patch size");
		// Joined frame table: the cathedral's frames, then ours.
		const std::byte *base = pDungeonCels.get();
		const uint32_t baseCount = ReadLe32(base);
		const uint32_t baseEnd = ReadLe32(base + 4 * (baseCount + 1));
		const uint32_t ownCount = ReadLe32(own.get());
		if (ownCount == 0 || ownSize < 4 * (ownCount + 2)) throw std::runtime_error("empty tile file");
		const uint32_t ownEnd = ReadLe32(own.get() + 4 * (ownCount + 1));
		if (ownEnd > ownSize || baseCount + ownCount > 0x0FFF) throw std::runtime_error("too many frames");
		const uint32_t baseHead = 4 * (baseCount + 2), ownHead = 4 * (ownCount + 2);
		const uint32_t total = baseCount + ownCount, head = 4 * (total + 2);
		const size_t size = head + (baseEnd - baseHead) + (ownEnd - ownHead);
		std::unique_ptr<std::byte[]> joined { new std::byte[size] };
		WriteLe32(joined.get(), total);
		for (uint32_t i = 0; i <= baseCount; i++)
			WriteLe32(joined.get() + 4 * (i + 1), ReadLe32(base + 4 * (i + 1)) - baseHead + head);
		const uint32_t ownShift = head + (baseEnd - baseHead);
		for (uint32_t i = 1; i <= ownCount; i++)
			WriteLe32(joined.get() + 4 * (baseCount + 1 + i), ReadLe32(own.get() + 4 * (i + 1)) - ownHead + ownShift);
		std::memcpy(joined.get() + head, base + baseHead, baseEnd - baseHead);
		std::memcpy(joined.get() + ownShift, own.get() + ownHead, ownEnd - ownHead);
		// Pieces redrawn: same numbering as the cathedral (map, solidity, automap unchanged).
		std::vector<std::pair<uint16_t, MICROS>> pieces;
		pieces.reserve(count);
		const std::byte *entry = patch.get() + 10;
		for (size_t n = 0; n < count; n++, entry += (blocks + 1) * 2) {
			const uint16_t piece = ReadLe16(entry);
			if (piece >= MAXTILES) throw std::runtime_error("piece out of range");
			MICROS micros = DPieceMicros[piece];
			for (size_t block = 0; block < blocks; block++) {
				uint16_t value = ReadLe16(entry + 2 * (1 + blocks - 2 + (block & 1) - (block & 0xE)));
				if ((value & 0x0800) != 0) {
					const uint32_t frame = value & 0x07FF;
					if (frame == 0 || frame > ownCount) throw std::runtime_error("frame out of range");
					value = static_cast<uint16_t>((value & 0xF000) | (baseCount + frame));
				} else if ((value & 0x0FFF) > baseCount) {
					throw std::runtime_error("cathedral frame out of range");
				}
				micros.mt[block] = LevelCelBlock { value };
			}
			pieces.emplace_back(piece, micros);
		}
		// Every check passed: frames and pieces change together.
		pDungeonCels = std::move(joined);
		for (const auto &[piece, micros] : pieces) DPieceMicros[piece] = micros;
		TavernOwnTiles = true;
		RetroCoreLogInfo("Haven: tavern tiles loaded (" + std::to_string(ownCount) + " frames, " + std::to_string(pieces.size()) + " pieces).");
	} catch (const std::exception &e) {
		// Nothing is written before every check passed: a refused file leaves the cathedral's.
		RetroCoreLogInfo(std::string("Haven: tavern tiles refused: ") + e.what());
	}
}

void RetroHavenLoadInterior()
{
	const int index = InteriorIndex(setlvlnum);
	if (index < 0 || !ReadInterior(static_cast<size_t>(index)).ok)
		RetroCoreFatal("NelfePlay haven: the map of this interior is missing from the assets.");
	const InteriorLayout &layout = InteriorState[index] != nullptr ? *InteriorState[index] : Interiors[index];
	const std::string name = InteriorDefs[index].id;
	// Rebuilt at every visit. From one interior to another (tavern <-> upstairs),
	// StartNewLvl has already set setlvlnum to the new one when the level being
	// left is saved: that save is filed under the new number and marks it as
	// visited, and LoadGameLevel would then load the objects of the room left.
	if (MyPlayer != nullptr) MyPlayer->_pSLvlVisited[setlvlnum] = false;
	setlvltype = DTYPE_CATHEDRAL;
	// The hero appears at the spawn of the room, or in front of the door he
	// came back through (the tavern stairs, from the upstairs rooms).
	LoadL1Dungeon(layout.map.c_str(), InteriorSpawn.value_or(layout.spawn));
	InteriorSpawn.reset();
	// Our tiles are painted in their own palette; without them (missing or
	// refused files) the cathedral's blocks keep the room's usual palette.
	// Every entry (stairs, portal, return from a save) goes through here.
	const std::string &palette = TavernOwnTiles && !layout.tilesPalette.empty() ? layout.tilesPalette : layout.palette;
	if (palette.empty() || HeadlessMode)
		LoadRndLvlPal(DTYPE_CATHEDRAL);
	else
		LoadPalette(palette.c_str());
	if (!HeadlessMode && layout.tint != std::array<int, 3> { 100, 100, 100 }) {
		for (SDL_Color &color : orig_palette) {
			color.r = static_cast<Uint8>(std::min(255, color.r * layout.tint[0] / 100));
			color.g = static_cast<Uint8>(std::min(255, color.g * layout.tint[1] / 100));
			color.b = static_cast<Uint8>(std::min(255, color.b * layout.tint[2] / 100));
		}
	}
	if (!HeadlessMode) RetroCoreLogInfo("Haven: " + name + " palette: " + (palette.empty() ? std::string("random cathedral") : palette) + ".");
	// The exits (vestibule, stairs) lead back to the parent place.
	numtrigs = 0;
	for (const Point exit : layout.exits) {
		trigs[numtrigs].position = exit;
		trigs[numtrigs]._tmsg = WM_DIABRTNLVL;
		trigs[numtrigs]._tlvl = 0;
		numtrigs++;
	}
	trigflag = false;
	// A generated view: each tile of the room shows its own piece (the view cut
	// by the lab), every other tile is void. Only with our tiles loaded (their
	// pieces carry the view); without them the room stays black.
	const bool view = !layout.view.empty() && TavernOwnTiles;
	if (!layout.view.empty() && !view) RetroCoreLogInfo("Haven: " + name + " view without its tiles, the room stays empty.");
	if (view) {
		for (auto &column : TavernVoid) column.fill(true);
		for (const InteriorLayout::ViewPiece &tile : layout.view) {
			dPiece[tile.at.x][tile.at.y] = tile.piece;
			SOLData[tile.piece] = tile.solid ? (TileProperties::Solid | TileProperties::BlockLight | TileProperties::BlockMissile) : TileProperties::None;
			dSpecial[tile.at.x][tile.at.y] = 0;
			TavernVoid[tile.at.x][tile.at.y] = false;
		}
		TavernVoidActive = true;
		ViewActive = true;
		// The pieces of a flame block like the tile they replace.
		for (const InteriorLayout::Flame &flame : layout.flames)
			for (const auto &frame : flame.frames)
				for (size_t k = 0; k < frame.size(); k++)
					SOLData[frame[k]] = SOLData[dPiece[flame.tiles[k].x][flame.tiles[k].y]];
		FlameFrame.assign(layout.flames.size(), -1);
		// The see-through pieces of a partition block like the tile they replace.
		ScreenBase.clear();
		for (const InteriorLayout::Screen &screen : layout.screens) {
			std::vector<uint16_t> base;
			for (size_t k = 0; k < screen.tiles.size(); k++) {
				base.push_back(static_cast<uint16_t>(dPiece[screen.tiles[k].x][screen.tiles[k].y]));
				SOLData[screen.pieces[k]] = SOLData[base.back()];
			}
			ScreenBase.push_back(std::move(base));
		}
		ScreenOn.assign(layout.screens.size(), false);
		ScreenTileOn.clear();
		for (const InteriorLayout::Screen &screen : layout.screens) ScreenTileOn.emplace_back(screen.tiles.size(), false);
	}
	// Partitions and railings stand on the lines of the grid, between two
	// walkable tiles: they block there (RetroHavenEdgeBlocks).
	for (const auto &[tile, bit] : layout.edges)
		EdgeLines[tile.x][tile.y] |= bit;
	EdgesActive = !layout.edges.empty();
	DiagonalPasses = layout.passes;
	// Furniture is made of native objects: none can be selected, opened,
	// broken or trapped here. In a view, the objects of the map are the
	// dynamic ones of the plan (barrels, buckets): they stay breakable, never
	// trapped, and hold nothing (no item, no skeleton: BreakBarrel).
	for (int i = 0; i < ActiveObjectCount; i++) {
		Object &object = Objects[ActiveObjects[i]];
		object._oTrapFlag = false;
		if (view && object._oBreak == 1) {
			object._oVar2 = 5;
			continue;
		}
		// A sack of the cellar is a small chest of the map: it opens.
		if (view && object.IsChest()) continue;
		object._oSelFlag = 0;
		if (object._oBreak == 1) object._oBreak = 0;
	}
	// A lit room: an even ambient light everywhere, like the town.
	for (int x = 0; x < MAXDUNX; x++)
		for (int y = 0; y < MAXDUNY; y++)
			dFlags[x][y] |= DungeonFlag::Lit;
	// A view (08/12): the room in full light, shaded like the dungeons of Diablo: the ambient light of the room
	// (its dimness, "ambient_light") everywhere, a painted light per tile if the layout gives one, the fixed
	// lights (windows) baked, then the lights of the game (flames, the hero's halo, spells). A room of the town
	// follows the hour (RoomHourLevel): darker at night, no daylight by its windows.
	RoomHourKey = -1;
	const int day = RoomHourLevel(layout);
	BakeRoomLight(layout, view, day);
	if (view) {
		RoomHourKey = HourKey(layout, day);
		if (FollowsHour(layout))
			RetroCoreLogInfo("Haven: " + name + " light of the hour " + std::to_string(day) + "/64 (ambient " + std::to_string(HourAmbient(layout, day))
			    + ", windows " + std::to_string(day * 100 / 64) + "%).");
	}
	if (view) {
		ViewLit = true;
		if (ViewLit) {
			ViewLightTables();
			ViewLightFloor = layout.lightFloor;
			ViewHeroLight = layout.heroLight;
			// The flames light the room as lights of the game (InitLighting
			// emptied the list before the map was loaded).
			for (const InteriorLayout::Flame &flame : layout.flames)
				FlameLights.push_back(AddLight(flame.at, FlameRadius(flame)));
		}
	}
	if (!view) MarkVoid(layout.voidMegatiles);
	LoadTavernFolk(layout.folk);
	PlaceTavernFurniture(layout.furniture);
	DressThings(layout.things);
	RetroTaverneEnter(static_cast<size_t>(index), TavernFurnitureIds, [](const std::string &path, int width) { return TavernSprite(path, width); });
	RetroCoreLogInfo("Haven: " + name + " loaded (" + std::to_string(ActiveObjectCount) + " objects, " + std::to_string(numtrigs) + " exits, "
	    + std::to_string(TavernFolk.size()) + " folk).");
}

namespace {

struct FolkSpot {
	std::string id;
	Point tile;
};

std::vector<FolkSpot> FolkHere()
{
	std::vector<FolkSpot> out;
	if (Here() == nullptr) return out;
	for (const TavernNpc &npc : TavernFolk)
		if (!RetroFolkGone(npc.id)) out.push_back({ npc.id, npc.tile });
	for (const VillageFolk &f : VillageFolkIn(CurrentPlace())) out.push_back({ f.id, f.tile });
	return out;
}

void SetFolkHover(const std::string &id, Point tile)
{
	H.hoverFolk = id;
	H.hoverTile = tile;
	VillageSetHover(id);
}

// A free seat within one tile of the hero (the action sits down before speaking to someone further away).
bool SeatAtHand(const InteriorLayout &room, Point hero)
{
	for (size_t t = 0; t < room.tables.size(); t++)
		for (size_t s = 0; s < room.tables[t].seats.size(); s++)
			if (TileDistance(hero, room.tables[t].seats[s]) <= 1 && !SeatTaken(room, static_cast<int>(t), static_cast<int>(s) + 1)) return true;
	return false;
}

bool TalkToFolk(const std::string &id, Point tile)
{
	if (MyPlayer == nullptr) return false;
	const Point hero = MyPlayer->position.tile;
	// Gillian's expedition is no longer offered at the first word: a topic of her talk (10/12).
	if (VillageTalkTo(CurrentPlace(), id, hero)) return true;
	for (const TavernNpc &npc : TavernFolk) {
		if (npc.id != id || npc.tile != tile) continue;
		MyPlayer->_pdir = GetDirection(hero, npc.tile);
		if (VillageNativeTalk(npc.id, npc.tile)) return true;
		if (npc.talk != TalkID::None) StartStore(npc.talk);
		else if (RetroFolkKnown(npc.id)) RetroFolkOpen(npc.id);
		return true;
	}
	return false;
}

// The person of an interior the hero may talk to from where he stands (the nearest).
const FolkSpot *TalkableFolk(const std::vector<FolkSpot> &folk, Point hero)
{
	const FolkSpot *best = nullptr;
	int bestWeight = 1 << 30;
	for (const FolkSpot &f : folk) {
		if (!VillageCanTalk(hero, f.tile)) continue;
		const int weight = (f.tile.x - hero.x) * (f.tile.x - hero.x) + (f.tile.y - hero.y) * (f.tile.y - hero.y);
		if (weight < bestWeight) {
			bestWeight = weight;
			best = &f;
		}
	}
	return best;
}

// Walks to a tile from where the hero may talk to this person (beside it, or
// across the counter), and talks on arrival.
bool WalkToTalk(const std::string &id, Point tile)
{
	if (MyPlayer == nullptr) return false;
	const Point hero = MyPlayer->position.tile;
	Point best { -1, -1 };
	int bestDistance = 1 << 30;
	for (int dx = -2; dx <= 2; dx++) {
		for (int dy = -2; dy <= 2; dy++) {
			const Point at = tile + Displacement { dx, dy };
			if (at == tile || !InDungeonBounds(at) || !VillageCanTalk(at, tile) || !IsTileWalkable(at)) continue;
			if (VillageOccupies(CurrentPlace(), at) || NpcNear(at, 0) != nullptr) continue;
			// A tile the hero can reach (not behind the counter).
			int8_t path[MaxPathLength];
			if (at != hero && FindPath([](Point p) { return PosOkPlayer(*MyPlayer, p); }, hero, at, path) <= 0) continue;
			const int distance = TileDistance(hero, at) * 100 + (at.x - hero.x) * (at.x - hero.x) + (at.y - hero.y) * (at.y - hero.y);
			if (distance < bestDistance) {
				bestDistance = distance;
				best = at;
			}
		}
	}
	if (best.x < 0) return false;
	H.pendingTalk = id;
	H.pendingTile = tile;
	H.pendingAt = SDL_GetTicks();
	RetroCoreLogInfo("Haven: walks to " + std::to_string(best.x) + "," + std::to_string(best.y) + " to talk to " + id + ".");
	if (best == hero) return true;
	NetSendCmdLoc(MyPlayerId, true, CMD_WALKXY, best);
	return true;
}

} // namespace

void RetroHavenClearFolkHover()
{
	if (!H.hoverFolk.empty()) SetFolkHover("", { -1, -1 });
}

bool RetroHavenHoverFolkAt(Point cursorTile)
{
	RetroHavenClearFolkHover();
	if (!H.active || Here() == nullptr) return false;
	// The tiles the game looks at for a townsperson under the cursor (a tall sprite stands one tile further).
	for (const Displacement d : { Displacement { 1, 1 }, Displacement { 1, 0 }, Displacement { 0, 1 }, Displacement { 0, 0 } }) {
		for (const FolkSpot &f : FolkHere()) {
			if (f.tile != cursorTile + d) continue;
			SetFolkHover(f.id, f.tile);
			return true;
		}
	}
	return false;
}

// (12/12, decision du user) Une PLACE libre a portee ou un OBJET voisin (le coffre du heros) passe avant l'habitant a
// cote : le clic ou A agit sur eux ; pour parler a l'habitant, on le vise (le heros tourne vers lui).
bool FacesFolk(Point hero, Point tile)
{
	return MyPlayer != nullptr && hero + MyPlayer->_pdir == tile;
}

// Assis (integration 1249f) : le heros regarde la table ou le comptoir ; il parle a l'habitant qu'il a en face (voisin, ou
// une case plus loin, de l'autre cote du comptoir), sinon le bouton d'action le leve (avant, Gillian venue servir a cote
// prenait le bouton et le heros ne se levait plus).
bool FacesFolkSeated(Point hero, Point tile)
{
	return MyPlayer != nullptr && (hero + MyPlayer->_pdir == tile || hero + MyPlayer->_pdir + MyPlayer->_pdir == tile);
}

const FolkSpot *FacedFolkSeated(const std::vector<FolkSpot> &folk, Point hero)
{
	for (const FolkSpot &f : folk)
		if (VillageCanTalk(hero, f.tile) && FacesFolkSeated(hero, f.tile)) return &f;
	return nullptr;
}

// Au comptoir (12/12) : la personne de l'autre cote du comptoir (du cote de "face"), a deux cases au plus, la plus proche.
const FolkSpot *CounterFolk(const std::vector<FolkSpot> &folk, Point hero)
{
	const InteriorTable *counter = HeroCounter();
	if (counter == nullptr) return nullptr;
	const FolkSpot *best = nullptr;
	int bestKey = 1 << 30;
	for (const FolkSpot &f : folk) {
		const int dx = f.tile.x - hero.x, dy = f.tile.y - hero.y;
		if (TileDistance(hero, f.tile) > 2 || dx * counter->face.deltaX + dy * counter->face.deltaY <= 0) continue;
		const int key = TileDistance(hero, f.tile) * 100 + dx * dx + dy * dy;
		if (key < bestKey) {
			bestKey = key;
			best = &f;
		}
	}
	return best;
}

bool ObjectAtHand(Point hero)
{
	return ObjectUnderCursor != nullptr && ObjectUnderCursor->_oSelFlag != 0 && TileDistance(hero, ObjectUnderCursor->position) <= 1;
}

void RetroHavenHoverFolkGamepad()
{
	RetroHavenClearFolkHover();
	const InteriorLayout *room = Here();
	if (!H.active || room == nullptr || MyPlayer == nullptr) return;
	const Point hero = MyPlayer->position.tile;
	const std::vector<FolkSpot> folk = FolkHere();
	// The person the action button speaks to: one the hero may talk to from
	// where he stands, else (no free seat at hand, not seated) the nearest within
	// 6 tiles, to whom he will walk like to a townsperson.
	const FolkSpot *best = H.seated ? FacedFolkSeated(folk, hero) : TalkableFolk(folk, hero);
	if (best == nullptr && HeroCounter() != nullptr) best = CounterFolk(folk, hero); // au comptoir : qui le tient (12/12)
	// Un objet voisin ou une place libre a portee garde la visee, sauf si le heros regarde l'habitant (12/12).
	// Regle unique (1249f) : de meme un objet voisin (le coffre) ne laisse pas viser un habitant plus loin.
	if (best != nullptr && !FacesFolk(hero, best->tile) && (ObjectAtHand(hero) || (!H.seated && SeatAtHand(*room, hero)))) return;
	if (best == nullptr && !H.seated && !SeatAtHand(*room, hero) && !ObjectAtHand(hero)) {
		int bestWeight = 1 << 30;
		for (const FolkSpot &f : folk) {
			const int distance = TileDistance(hero, f.tile);
			const int weight = distance * 1000 + (f.tile.x - hero.x) * (f.tile.x - hero.x) + (f.tile.y - hero.y) * (f.tile.y - hero.y);
			if (distance > 6 || weight >= bestWeight) continue;
			bestWeight = weight;
			best = &f;
		}
	}
	if (best == nullptr) return;
	const FolkSpot chosen = *best;
	SetFolkHover(chosen.id, chosen.tile);
}

std::string RetroHavenFolkHoverName()
{
	if (H.hoverFolk.empty()) return {};
	const char *name = VillageFolkName(H.hoverFolk);
	return name != nullptr ? std::string(_(name)) : std::string();
}

std::string RetroHavenFolkHoverId()
{
	return H.hoverFolk;
}

std::vector<RetroFolkQuestLine> RetroHavenTopicsOf(const std::string &id)
{
	if (!H.active) return {};
	if (id == "gillian") {
		std::vector<RetroFolkQuestLine> lines { GillianTopic() };
		RetroQuetesAppendTopics(id, lines); // NelfePlay : quetes du havre (L1)
		return lines;
	}
	return RetroFolkQuestLinesOf(id);
}

void RetroHavenTopicChosen(const std::string &id, int action)
{
	if (!H.active || MyPlayer == nullptr) return;
	if (RetroQuetesTopicChosen(id, action)) return; // NelfePlay : quetes du havre (L1), actions >= RetroQuetesActionBase
	if (id != "gillian") {
		RetroFolkQuest(action);
		return;
	}
	const RetroFolkQuestLine topic = GillianTopic();
	const int level = MyPlayer->getCharacterLevel();
	switch (topic.state) {
	case HavenQuestState::ToTake:
		stextflag = TalkID::None;
		// Below the level of her gallery she says so, the topic stays (user, 10/12: « reviens au niveau 5 »).
		if (level < GalleryRequiredLevel) {
			InitDiabloMsg(RetroHavenUiGillianLow(GalleryRequiredLevel));
			RetroCoreLogInfo("Haven: Gillian's topic, level " + std::to_string(level) + " below " + std::to_string(GalleryRequiredLevel) + ": come back later.");
			return;
		}
		RetroHavenUiOnChoice(GillianChoice); // set each time: the interfaces restart their state when the haven starts
		RetroHavenUiOpenChoice("gillian.approche", [] { StartStore(TalkID::Gossip); }); // B : retour a « Parler a Gillian » (StartTalk)
		RetroCoreLogInfo("Haven: Gillian proposes the expedition (gillian.approche).");
		return;
	case HavenQuestState::Taken:
		stextflag = TalkID::None;
		InitDiabloMsg(RetroHavenUiGillianTaken(std::min(10, GillianNumber("gillian.capitaines"))));
		RetroCoreLogInfo("Haven: Gillian's topic, expedition under way (" + std::to_string(std::min(10, GillianNumber("gillian.capitaines"))) + "/10 captains).");
		return;
	case HavenQuestState::ToReturn:
		stextflag = TalkID::None;
		InitDiabloMsg(RetroHavenUiText("gillian_thanks"));
		RetroHavenSetState("state.gillian.rendue", "1");
		RetroMusiqueMoment(); // the end of Gillian's story: the introduction
		RetroCoreLogInfo("Haven: Gillian's quest given back (state.gillian.rendue).");
		return;
	case HavenQuestState::Done:
		return;
	}
}

std::string RetroHavenTownerId(int towner)
{
	switch (towner) {
	case TOWN_SMITH: return "griswold";
	case TOWN_HEALER: return "pepin";
	case TOWN_TAVERN: return "ogden";
	case TOWN_STORY: return "cain";
	case TOWN_DRUNK: return "farnham";
	case TOWN_WITCH: return "adria";
	case TOWN_BMAID: return "gillian";
	case TOWN_PEGBOY: return "wirt";
	case TOWN_GIRL: return "celia";
	default: return {};
	}
}

std::vector<HavenFolkAt> RetroHavenFolkAround()
{
	std::vector<HavenFolkAt> out;
	if (!H.active) return out;
	if (Here() != nullptr) {
		for (const FolkSpot &f : FolkHere()) out.push_back({ f.id, f.tile });
		return out;
	}
	if (leveltype != DTYPE_TOWN || setlevel) return out;
	for (const VillageFolk &f : VillageFolkIn("town")) out.push_back({ f.id, f.tile });
	// The townspeople of the game the village does not move (Adria, Celia): where the town put them.
	for (const Towner &towner : Towners) {
		const std::string id = RetroHavenTownerId(towner._ttype);
		if (id.empty() || towner.position == Point { 0, 0 } || VillageReplacesFolk(id)) continue;
		if (std::any_of(out.begin(), out.end(), [&id](const HavenFolkAt &f) { return f.id == id; })) continue;
		out.push_back({ id, towner.position });
	}
	return out;
}

bool RetroHavenClickSeat(Point tile)
{
	const InteriorLayout *room = Here();
	if (room == nullptr || MyPlayer == nullptr || !H.hoverFolk.empty()) return false; // regle unique (1249f) : tout interieur
	for (size_t t = 0; t < room->tables.size(); t++) {
		for (size_t s = 0; s < room->tables[t].seats.size(); s++) {
			if (room->tables[t].seats[s] != tile) continue;
			if (H.seated && H.seatTable == static_cast<int>(t) && H.seatNumber == static_cast<int>(s) + 1) return true;
			if (SeatTaken(*room, static_cast<int>(t), static_cast<int>(s) + 1)) {
				InitDiabloMsg(_("This seat is taken."));
				return true;
			}
			if (H.seated) ReleaseSeat();
			Sit(*room, static_cast<int>(t), static_cast<int>(s) + 1);
			RetroCoreLogInfo("Haven: seat clicked (" + room->tables[t].id + " " + std::to_string(s + 1) + ").");
			return true;
		}
	}
	return false;
}

bool RetroHavenClickFolk()
{
	if (H.hoverFolk.empty() || MyPlayer == nullptr || Here() == nullptr) return false;
	const std::string id = H.hoverFolk;
	const Point tile = H.hoverTile;
	if (VillageCanTalk(MyPlayer->position.tile, tile)) return TalkToFolk(id, tile);
	WalkToTalk(id, tile);
	return true;
}

// Shadowfang carried by the hero (worn, in the bag or held): what Tremain's line 7 asks (lot 10b).
bool RetroHavenCarriesShadowfang()
{
	if (MyPlayer == nullptr) return false;
	const int uid = FindUniqueItem("Shadowfang");
	if (uid < 0) return false;
	const auto isIt = [uid](const Item &item) {
		return !item.isEmpty() && item._iMagical == ITEM_QUALITY_UNIQUE && item._iUid == uid && item.IDidx == IDI_SHADOWFANG;
	};
	const Player &player = *MyPlayer;
	if (isIt(player.HoldItem)) return true;
	for (const Item &item : player.InvBody)
		if (isIt(item)) return true;
	for (int i = 0; i < player._pNumInv; i++)
		if (isIt(player.InvList[i])) return true;
	return false;
}

std::string RetroHavenIniValue(const std::string &key)
{
	return HavenIniValue(key);
}

void RetroHavenSetState(const std::string &key, const std::string &value)
{
	if (!H.active) return;
	auto it = H.ownedKeys.find(key);
	if (value.empty() ? it == H.ownedKeys.end() : (it != H.ownedKeys.end() && it->second == value)) return;
	if (value.empty()) H.ownedKeys.erase(it);
	else H.ownedKeys[key] = value;
	StateVersion++;
	if (key.rfind("state.", 0) == 0) H.sessionStates[key.substr(6)] = value;
	std::string json = "{\"t\":" + std::to_string(EpochMs()) + ",\"keys\":{";
	bool first = true;
	for (const auto &[k, v] : H.ownedKeys) {
		json += std::string(first ? "" : ",") + "\"" + k + "\":\"" + v + "\"";
		first = false;
	}
	json += "}}";
	QuickAtomicWrite(H.root / "state.out.json", json);
	RetroCoreLogInfo("Haven: state " + key + "=" + value);
}

bool RetroHavenWalkingToTalk()
{
	return !H.pendingTalk.empty();
}

void RetroHavenPendingTalk()
{
	if (H.pendingTalk.empty() || MyPlayer == nullptr) return;
	if (Here() == nullptr || stextflag != TalkID::None || qtextflag) {
		H.pendingTalk.clear();
		return;
	}
	// The person may have moved: follow it.
	for (const FolkSpot &f : FolkHere())
		if (f.id == H.pendingTalk) H.pendingTile = f.tile;
	if (VillageCanTalk(MyPlayer->position.tile, H.pendingTile) && MyPlayer->_pmode == PM_STAND) {
		const std::string id = H.pendingTalk;
		H.pendingTalk.clear();
		TalkToFolk(id, H.pendingTile);
		return;
	}
	// Arrived where it could not talk, or gave up: forgotten.
	if (MyPlayer->_pmode == PM_STAND && MyPlayer->walkpath[0] == WALK_NONE && SDL_GetTicks() - H.pendingAt > 600) {
		RetroCoreLogInfo("Haven: could not reach " + H.pendingTalk + " to talk (hero at " + std::to_string(MyPlayer->position.tile.x) + "," + std::to_string(MyPlayer->position.tile.y) + ").");
		H.pendingTalk.clear();
	}
}

bool RetroHavenInteriorAction()
{
	const InteriorLayout *room = Here();
	if (room == nullptr || MyPlayer == nullptr) return false;
	const Point hero = MyPlayer->position.tile;
	if (H.seated) {
		// From a seat, the action speaks to a nearby ghost, then to the tavern
		// folk the hero faces (beside him or across the counter), or stands up.
		if (RetroHavenInteract(99)) return true;
		const std::vector<FolkSpot> folk = FolkHere();
		if (const FolkSpot *f = FacedFolkSeated(folk, hero); f != nullptr) {
			const FolkSpot chosen = *f;
			return TalkToFolk(chosen.id, chosen.tile);
		}
		// Au comptoir (12/12) : debout, rien a « lever » ; A parle a qui tient le comptoir en face (Ogden, deux cases au
		// plus), sinon l'action ordinaire. On part par un geste de deplacement.
		if (HeroCounter() != nullptr) {
			if (const FolkSpot *f = CounterFolk(folk, hero); f != nullptr) {
				const FolkSpot chosen = *f;
				return TalkToFolk(chosen.id, chosen.tile);
			}
			return false;
		}
		ReleaseSeat(true);
		InitDiabloMsg(_("You stand up."));
		return true;
	}
	int bestTable = -1, bestSeat = 0, bestDistance = 99;
	bool takenNearby = false;
	for (size_t t = 0; t < room->tables.size(); t++) {
		for (size_t s = 0; s < room->tables[t].seats.size(); s++) {
			const int distance = TileDistance(hero, room->tables[t].seats[s]);
			if (distance > 2 || distance >= bestDistance) continue;
			if (SeatTaken(*room, static_cast<int>(t), static_cast<int>(s) + 1)) {
				takenNearby = true;
				continue;
			}
			bestTable = static_cast<int>(t);
			bestSeat = static_cast<int>(s) + 1;
			bestDistance = distance;
		}
	}
	// Taverne v2 (11/12) : chaque table a portee (2 cases) propose sa place (1, 2, 3 dans l'ordre d'arrivee pour une
	// table "fill": "order" ; table des amis : ses convives et leurs amis, pleine = rejointe en virtuel ; sinon la place
	// libre la plus proche) ; on garde la table la plus proche (sa place la plus proche, a egalite la plus droite), une
	// place (ou la table des amis rejointe en virtuel) passant avant un refus a la meme distance, puis la place proposee
	// la plus proche (12/12 : avant, la premiere
	// table de la liste gagnait les egalites).
	enum class TableRefusal { None, Full, FriendsOnly, Virtual } refusal = TableRefusal::None;
	int v2Table = -1, v2Distance = 99, v2Seat = 0;
	long long v2Key = 1LL << 60;
	RetroTaverneSeatChoice::Kind v2Kind = RetroTaverneSeatChoice::Nearest;
	for (size_t t = 0; t < room->tables.size(); t++) {
		const InteriorTable &table = room->tables[t];
		if (RetroTaverneChannel(table.id).empty()) continue;
		const auto square = [&](Point seat) {
			const int dx = seat.x - hero.x, dy = seat.y - hero.y;
			return dx * dx + dy * dy;
		};
		int reach = 99, straight = 99;
		for (const Point seat : table.seats) {
			const int d = TileDistance(hero, seat);
			if (d < reach || (d == reach && square(seat) < straight)) {
				reach = d;
				straight = square(seat);
			}
		}
		if (reach > 2) continue;
		bool friendSeated = false, anyoneSeated = false;
		for (const Ghost &ghost : H.ghosts) {
			if (ghost.place != CurrentPlace() || ghost.table != table.id || ghost.isVirtual || ghost.seat <= 0) continue;
			anyoneSeated = true;
			if (ghost.isFriend) friendSeated = true;
		}
		const int index = static_cast<int>(t);
		RetroTaverneSeatChoice choice = RetroTaverneChooseSeat(table.id, static_cast<int>(table.seats.size()),
		    [&](int seat) { return SeatTaken(*room, index, seat); }, friendSeated, anyoneSeated);
		const auto keyOf = [&](Point seat, int extra) { return TileDistance(hero, seat) * 1000 + square(seat) + extra; };
		int distance = reach;
		if (choice.kind == RetroTaverneSeatChoice::Nearest) {
			// Table sans ordre (le bar) : la place libre la plus proche.
			int best = 0;
			for (size_t s = 0; s < table.seats.size(); s++) {
				if (SeatTaken(*room, index, static_cast<int>(s) + 1)) continue;
				if (best == 0 || keyOf(table.seats[s], 0) < keyOf(table.seats[best - 1], 0)) best = static_cast<int>(s) + 1;
			}
			if (best == 0) continue; // pleine : la boucle ordinaire le dit (place prise)
			choice = { RetroTaverneSeatChoice::Seat, best };
		}
		if (choice.kind == RetroTaverneSeatChoice::Seat) distance = TileDistance(hero, table.seats[choice.seat - 1]);
		// Rejoindre la table des amis en virtuel est une place comme une autre ; un refus (pleine, amis seulement) perd les egalites.
		const bool refused = choice.kind == RetroTaverneSeatChoice::Full || choice.kind == RetroTaverneSeatChoice::FriendsOnly;
		const long long key = reach * 1000000LL + (refused ? 100000LL : 0) + straight * 100LL + distance;
		if (key < v2Key) {
			v2Key = key;
			v2Table = index;
			v2Distance = distance;
			v2Seat = choice.seat;
			v2Kind = choice.kind;
		}
	}
	if (v2Table >= 0) {
		switch (v2Kind) {
		case RetroTaverneSeatChoice::Seat:
			bestTable = v2Table;
			bestSeat = v2Seat;
			bestDistance = v2Distance;
			break;
		case RetroTaverneSeatChoice::Virtual: refusal = TableRefusal::Virtual; break;
		case RetroTaverneSeatChoice::Full: refusal = TableRefusal::Full; break;
		case RetroTaverneSeatChoice::FriendsOnly: refusal = TableRefusal::FriendsOnly; break;
		case RetroTaverneSeatChoice::Nearest: break;
		}
		if (refusal != TableRefusal::None) bestTable = -1;
	}
	const auto refuse = [&]() {
		const InteriorTable &table = room->tables[v2Table];
		MyPlayer->_pdir = GetDirection(hero, table.center.x >= 0 ? table.center : table.seats.front());
		if (refusal == TableRefusal::Virtual) {
			RetroTaverneJoinVirtual(table.id, table.center.x >= 0 ? table.center : table.seats.front());
			InitDiabloMsg(_("The friends' table is full: you join it from here (chat and voice)."));
		} else if (refusal == TableRefusal::FriendsOnly) {
			InitDiabloMsg(_("This table is for the friends of its guests."));
		} else {
			InitDiabloMsg(_("This table is full."));
		}
		return true;
	};
	// A seat at hand first, then an object of the game right next to the hero
	// (barrel, bucket, pot, sack : the ordinary action breaks or opens it), then
	// the tavern folk next to the hero (their own talk menu), then a ghost
	// within 2 tiles, then a seat 2 tiles away ; else the ordinary action
	// (an object further away, an attack in a combat room).
	// REGLE UNIQUE (integration 1249f, decisions du user du 12/12 : 1249e et taverne v2) : dans tout interieur, A ou un clic
	// sur une place libre a portee l'occupe, sur un objet voisin (le coffre de la cachette, un tonneau) agit dessus, AVANT
	// l'habitant d'a cote ; pour parler a l'habitant on le VISE : on lui fait face (manette) ou on clique sur lui
	// (RetroHavenClickFolk). Le clic sur une place libre : RetroHavenClickSeat.
	// A townsperson right next to the hero is spoken to before the seat at hand (09/12: Cain at the hearth).
	// (12/12, decision du user) la place libre a portee et l'objet voisin passent AVANT l'habitant d'a cote, sauf si le
	// heros le regarde (on vise l'habitant pour lui parler) ; avant, l'habitant passait d'abord (Cain au foyer, 09/12).
	const std::vector<FolkSpot> folkHere = FolkHere();
	const FolkSpot *talkable = TalkableFolk(folkHere, hero);
	const bool seatAtHand = bestTable >= 0 && bestDistance <= 1;
	if (talkable != nullptr && (FacesFolk(hero, talkable->tile) || (!seatAtHand && !ObjectAtHand(hero)))) {
		const FolkSpot chosen = *talkable;
		return TalkToFolk(chosen.id, chosen.tile);
	}
	if (ObjectAtHand(hero) && FindObjectAtPosition(hero + MyPlayer->_pdir) == ObjectUnderCursor) // l'objet regarde avant la place
		return false;
	if (seatAtHand) {
		Sit(*room, bestTable, bestSeat);
		return true;
	}
	if (refusal != TableRefusal::None && v2Distance <= 1) return refuse();
	if (ObjectAtHand(hero))
		return false;
	// An item on the floor chosen by the gamepad: the ordinary action picks it up (08/12).
	if (pcursitem != -1)
		return false;
	// A point to examine within one tile: its text; several take turns.
	{
		static std::string lastExamined;
		static uint32_t lastExaminedAt = 0;
		std::vector<const InteriorLayout::Examine *> reach;
		for (const InteriorLayout::Examine &point : room->examine)
			if (TileDistance(hero, point.at) <= 1) reach.push_back(&point);
		if (!reach.empty()) {
			std::stable_sort(reach.begin(), reach.end(), [&](const auto *a, const auto *b) {
				return TileDistance(hero, a->at) < TileDistance(hero, b->at);
			});
			size_t next = 0;
			if (SDL_GetTicks() - lastExaminedAt < 8000) {
				for (size_t k = 0; k < reach.size(); k++)
					if (reach[k]->text == lastExamined) next = (k + 1) % reach.size();
			}
			lastExamined = reach[next]->text;
			lastExaminedAt = SDL_GetTicks();
			MyPlayer->_pdir = GetDirection(hero, reach[next]->at == hero ? hero + Direction::North : reach[next]->at);
			InitDiabloMsg(std::string(_(reach[next]->text.c_str())));
			RetroCoreLogInfo("Haven: examined " + reach[next]->text);
			return true;
		}
	}
	// A closed gate within reach (the one of the tavern cellar opens on Gillian's gallery at step 5).
	for (const Point &gate : room->gates) {
		if (TileDistance(hero, gate) <= 1) {
			MyPlayer->_pdir = GetDirection(hero, gate);
			if (GalleryGateOpens(gate) || CryptGateOpens(gate)) return true;
			InitDiabloMsg(_("The gate is closed."));
			return true;
		}
	}
	// The person targeted farther away: the hero walks to it and talks on arrival (like CMD_TALKXY).
	if (!H.hoverFolk.empty() && WalkToTalk(H.hoverFolk, H.hoverTile)) return true;
	if (RetroHavenInteract(99)) return true;
	if (bestTable >= 0) {
		Sit(*room, bestTable, bestSeat);
		return true;
	}
	if (refusal != TableRefusal::None) return refuse();
	if (takenNearby) {
		InitDiabloMsg(_("This seat is taken."));
		return true;
	}
	return false;
}

// ---------------------------------------------------------------- interfaces du havre (retro_havre_ui.cpp)
// Acces en lecture pour les cadres du groupe et des proches : le dossier
// d'echange, le lieu du heros, les fantomes du meme lieu, et un portrait de
// classe dessine avec le sprite du jeu (aucun art ajoute).
uint64_t RetroHavenStateVersion()
{
	if (H.active) HavenIniValue({}); // looks at player.ini (at most every IniCheckMs)
	return StateVersion;
}

std::string RetroHavenStateValue(const std::string &key)
{
	if (!H.active) return {};
	const auto owned = H.ownedKeys.find(key);
	if (owned != H.ownedKeys.end()) return owned->second;
	return HavenIniValue(key);
}

std::filesystem::path RetroHavenFolder()
{
	return H.active ? H.root : std::filesystem::path();
}

std::string RetroHavenPlaceId()
{
	return H.active ? std::string(CurrentPlace()) : std::string();
}

std::vector<RetroHavenGhostView> RetroHavenGhostsHere()
{
	std::vector<RetroHavenGhostView> out;
	const char *place = CurrentPlace();
	if (!H.active || *place == '\0') return out;
	for (const Ghost &ghost : H.ghosts) {
		if (ghost.place != place) continue;
		out.push_back({ ghost.id, ghost.name, ghost.heroClass, ghost.level, ghost.gfx,
		    static_cast<int>(std::lround(ghost.x)), static_cast<int>(std::lround(ghost.y)), ghost.inGroup, ghost.invitesYou });
	}
	return out;
}

bool RetroHavenDrawPortrait(const Surface &out, Point topLeft, int size, int heroClass, int gfx, int headDrop)
{
	if (!H.active || heroClass < 0 || heroClass > 2) return false;
	Ghost probe;
	probe.heroClass = static_cast<uint8_t>(heroClass);
	probe.gfx = gfx;
	Player *model = LookFor(probe);
	if (model == nullptr) return false;
	const ClxSpriteList list = model->AnimationData[static_cast<size_t>(player_graphic::Stand)].spritesForDirection(Direction::South);
	if (list.numSprites() == 0) return false;
	const ClxSprite sprite = list[0];
	if (topLeft.x < 0 || topLeft.y < 0 || topLeft.x + size > out.w() || topLeft.y + size > out.h()) return false;
	const Surface clip = out.subregion(topLeft.x, topLeft.y, size, size);
	// The head at the top of the frame: the feet fall below it, cut by the clip.
	ClxDraw(clip, Point { size / 2 - sprite.width() / 2, headDrop }, sprite);
	return true;
}

} // namespace devilution
