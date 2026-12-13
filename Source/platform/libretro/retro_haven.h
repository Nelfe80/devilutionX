#pragma once

// NelfePlay haven mode (devilutionx_nelfeplay_mode = haven).
//
// One player, alone in Tristram, with the NelfePlay hero given by the
// launcher (haven/hero.in, a native multiplayer hero archive). The other
// heroes present in the haven are drawn as ghosts from haven/ghosts.json:
// sprite of their class, name above, no collision, no interaction. The core
// writes haven/me.json (position, about 4 times a second), haven/hero.out and
// haven/hero.json (the hero after every notable change and at exit), and
// haven/portal.json when the hero steps on a dungeon entrance, which stays
// closed. Contract: E:\claude_travail\temp\havre\CONTRAT.md (NelfePlay).

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "engine/clx_sprite.hpp"
#include "engine/displacement.hpp"
#include "engine/point.hpp"
#include "platform/libretro/retro_village.h"

namespace devilution {

struct Surface;
struct Player;

// Frontend thread, from retro_load_game. savePath is the game save folder
// (devilutionx-nelfeplay/diablo); the exchange folder is savePath/haven.
void RetroHavenConfigure(const std::string &savePath, bool active);
bool RetroHavenActive();
// Native save folder of the haven session (savePath/haven/native).
std::string RetroHavenNativePath();

// Engine thread.
// Installs hero.in as the native single player hero of this session and
// returns its save number. Fatal (with a message) when hero.in is unusable.
uint32_t RetroHavenInstallHero();
void RetroHavenUpdate();     // every game loop iteration
void RetroHavenGameEnded();  // when the game loop ends (exports the hero)
void RetroHavenStopping();   // RetroArch is unloading the core (exports the hero)
// Netplay a chaud (11/12, retro_live_group.cpp): leave the haven game for a group game in the same process (hero exported,
// status "group", haven inactive; returns the path of hero.out, empty if nothing was exported), then come back to it.
std::string RetroHavenLeaveForGroup();
void RetroHavenBackFromGroup();
// Adventure: after each group save, the local hero (native multiplayer archive)
// is also published as adventure/hero.out + hero.json, the haven format.
void RetroHavenPublishAdventureHero(const std::string &directory, const std::string &heroArchive, const char *reason = "save", const std::string &extra = {});
// A town trigger under the standing hero. Returns true: the trigger is a
// closed portal, handled here (portal.json, message, step back).
bool RetroHavenPortal(int dungeonLevel, Point stepBack);
// Expedition sans relance (10/12) : le heros est dans un niveau du donjon (ou de quete) de la partie du havre, hors des
// lieux du havre (ville, interieurs) : ses escaliers et portails sont ceux du jeu.
bool RetroHavenInDungeon();
bool RetroHavenWarpOpen(int dungeonLevel);
// Gamepad action button in town: a ghost within 2 tiles (and not farther than
// the targeted town character) is invited, or its invitation accepted
// (interact.json). Returns true when the action was used on a ghost.
bool RetroHavenInteract(int townerDistance);
// Renderer: ghosts standing on this tile, then their names over the view.
void RetroHavenDrawGhosts(const Surface &out, Point tilePosition, Point targetBufferPosition);
void RetroHavenDrawNames(const Surface &out, bool zoomed);

// Interiors of the haven: the Rising Sun Tavern, its upstairs rooms and the
// houses of Tristram (forge, healer, witch, Gillian). Each is a set level
// (SL_NELFE_TAVERN .. SL_NELFE_LAST_INTERIOR) built from our assets: a layout
// (nelfeplay/<name>.json) and its map (.dun), in the cathedral tileset with,
// optionally, its own tiles, palette and furniture. Its door stands in its
// parent place (the town, or another interior: the tavern stairs lead to the
// upstairs), its exits lead back in front of that door. No monster, item,
// quest or combat; ghosts whose place is the interior's id are drawn there;
// invisible seats (A near one = sit down), exported in me.json.
bool RetroHavenInInterior();  // the hero is in an interior of the haven
bool RetroHavenInTavern();    // the hero is in the tavern (ground floor)
bool RetroHavenPeaceful();    // interior: no attack, town rules for spells
bool RetroHavenItemLevel(int level); // multiplayer level number of a haven interior (item messages)
bool RetroHavenDropWalk();           // (1249h) a CMD_WALKXY of the hero sent before a change of place: ignored
bool RetroHavenRefusesSpell(int spell); // interior: town portal never, other spells as the room's rules say
bool RetroHavenTownLike();    // town or interior: town looks of the heroes
// CheckTriggers: the hero stands on the door of an interior of the place he
// is in (town or interior) and is not talking: he enters. True when handled.
bool RetroHavenCheckDoors();
// CheckTriggers, the hero WALKING (11/12, retour du user : il traversait le battant de la cathedrale) : son pas mene a
// la porte d'un interieur, ou a une sortie de l'interieur ou il est, et ce pas est le dernier de son chemin : il entre
// (ou sort) des le depart du pas, depuis la case devant la porte. True when handled.
bool RetroHavenCheckDoorAhead();
// Back in Tristram from an interior: the hero turned towards the street (from the door to its return tile).
void RetroHavenFaceStreet();
// An exit of the current interior: back to its parent place, in front of its door.
void RetroHavenLeaveInterior();
// Shops of Tristram: the "Enter" line of a store menu (TalkID as an int:
// Smith, Healer, Witch, Barmaid). Shown in town when the house is open;
// choosing it closes the menu and enters the house (the owner stays outside).
bool RetroHavenStoreDoor(int talk);
void RetroHavenEnterFromStore(int talk);
// LoadSetMap of an interior: loads the map, its exits, its light, and makes
// every object of it inert (no selection, no breaking, no trap); then places
// the furniture of the layout (dressed map objects, free objects, floor decor).
void RetroHavenLoadInterior();
// LoadGameLevel, after LoadLvlGFX: in an interior, the layout's own tiles
// (<tiles>.cel + <tiles>.min, our assets) are joined to the cathedral's and
// redraw its pieces; nothing changes anywhere else.
void RetroHavenInteriorTiles();
Point RetroHavenInteriorReturn(); // town tile in front of the door (house of an interior)
// Gamepad action in an interior: seat, folk or ghost. Always consumes the action.
bool RetroHavenInteriorAction();
// Lot 11 (user: as close as possible to the game): the people of an interior
// (tavern folk, Tremain, townspeople of the village) are shown like the
// townspeople of the game: their name in the panel when under the cursor (or
// the gamepad target), outline 166, no floating name. A click talks to them.
void RetroHavenClearFolkHover();
bool RetroHavenHoverFolkAt(Point cursorTile); // mouse: true when a person is under the cursor
void RetroHavenHoverFolkGamepad();            // gamepad: the person the action would talk to
std::string RetroHavenFolkHoverName();        // translated, empty: none
std::string RetroHavenFolkHoverId();          // id of the person under the cursor ("tremain"), empty: none
bool RetroHavenClickFolk();                   // left click on the person under the cursor
bool RetroHavenWalkingToTalk();               // the hero walks to a person to talk to it (the gamepad lets him)
// A value of haven\player.ini ("key=value"), empty when missing (state of the hero kept by the API).
std::string RetroHavenIniValue(const std::string &key);
bool RetroHavenCarriesShadowfang(); // Shadowfang sur le heros (portee, au sac ou tenue), lot 10b
// A fact of the haven for the API (CONTRAT_ETAT_HAVRE.md 4.1): the key joins the set the haven owns (an
// empty value leaves it out), the WHOLE set is rewritten atomically to haven\state.out.json:
// {"t": <ms epoch>, "keys": {...}}. A "state.<interior>" key also holds for the rest of the session.
void RetroHavenSetState(const std::string &key, const std::string &value);
// Renderer, interior decor of the layout (generic: any interior level built
// from a layout). A void tile (megatile listed in "void", or outside the map)
// is drawn black and holds nothing: the outside of the room never shows. The
// floor decor (furniture with "layer": "floor": rugs) is drawn once the whole
// floor is down and before any wall, object or hero: always under the heroes.
bool RetroHavenVoidTile(Point tile);
bool RetroHavenVoidActive(); // the level being drawn has void tiles
// The interior shown is a generated view cut into one piece per tile (layout
// "view"): every tile is drawn like floor and foliage (its two bottom blocks
// with the floor, the rest just before the objects and heroes of the tile), so
// a hero behind a tall piece of furniture is hidden and one before it is not.
bool RetroHavenViewInterior();
// The view lights its tiles (5th value of "view"): the hero, the folk, the
// ghosts and the objects take the light of their tile, the view is drawn as
// painted, and the flames of the view ("flames") play their loop.
bool RetroHavenViewLit();
// The darkest light a hero, folk or object of a lit view may take (light
// level of the game); LightsMax elsewhere (no floor).
int RetroHavenLightFloor();
// Walls on the lines of the grid (layout "edges": partitions, railings, inner
// walls): true when the step from a tile to an adjacent one crosses such a
// line, or, for a diagonal step, when one of them touches the corner it cuts.
// Steps, paths and monsters all ask it; false outside such an interior.
// A fall in the haven (town, interiors, galleries) drops nothing (user, 10/12).
bool RetroHavenDeathKeepsAll(const Player &player);
// The local hero fell in the haven: no death menu, he wakes up in the tavern with all he had
// (RetroHavenUpdate). False: not in the haven, the game's own death.
bool RetroHavenHeroFell();
bool RetroHavenEdgeBlocks(Point from, Point to);
// A diagonal step of the room allowed although a side tile is solid (layout
// "passes": the plan is finer than the tiles); false elsewhere.
bool RetroHavenDiagonalPass(Point from, Point to);
void RetroHavenDrawFloorDecor(const Surface &out, Point firstTile, Point firstTarget);
// Drawing offset in pixels of an object of an interior (furniture "offset"):
// zero everywhere else. Only where the sprite is drawn moves.
struct Object;
Displacement RetroHavenObjectOffset(const Object &object);
// Taverne v2 (12/12) : le heros local assis a une place ecartee de sa table est dessine avec le decalage de la place.
Displacement RetroHavenPlayerOffset(const Player &player);
// (retours 226b) Correction du dessin du heros (s'ajoute a la position de son image) : quand, sur place, son dessin change
// de feuille (allure native <-> pose sociale) ou de decalage de place, ses pieds restent ou ils etaient, puis rejoignent
// leur place en 4 tours de jeu.
Displacement RetroHavenHeroFeetSmoothing(const Player &player, ClxSprite sprite, bool social, Point spritePosition);
void RetroHavenFeetSmoothingTick(); // chaque tour de jeu (RetroHavenUpdate)
// Taverne v2 (12/12) : un clic sur une place libre (tabouret, chaise) s'y assied ; la place passe avant l'habitant.
bool RetroHavenClickSeat(Point tile);
// Le coffre du heros pose dans un interieur (furniture "use": "stash", 11/12) : vise sous le nom « Chest », il ouvre la cachette.
bool RetroHavenIsStashChest(const Object &object);
bool RetroHavenOperateStashChest(const Player &player, const Object &object);

// Interfaces du havre (retro_havre_ui.cpp, NelfePlay 10/12) : lecture seule.
struct RetroHavenGhostView {
	std::string id;
	std::string name;
	int heroClass = 0;
	int level = 0;
	int gfx = -1;
	int x = 0, y = 0;
	bool inGroup = false;
	bool invitesYou = false;
};
std::filesystem::path RetroHavenFolder(); // dossier d'echange (savePath/haven), vide hors havre
std::string RetroHavenPlaceId();  // "town", un interieur, ou vide
std::string RetroHavenStateValue(const std::string &key); // cle de la session (state.out.json), sinon player.ini
// Numero qui change a chaque cle de l'etat du heros posee et a chaque relecture de player.ini (12/12) : un calcul tire de
// l'etat (journal, suivi des quetes) se refait seulement quand il change.
uint64_t RetroHavenStateVersion();
// Ecrit le dernier me.json en attente et arrete le fil qui l'ecrit (fin de partie, StopEngine) ; sans effet s'il ne tourne pas.
void RetroHavenStopWriter();
std::vector<RetroHavenGhostView> RetroHavenGhostsHere(); // fantomes du meme lieu que le heros
// Portrait de classe (sprite du jeu, debout, vers le sud) dans un carre ; false : rien dessine.
bool RetroHavenDrawPortrait(const Surface &out, Point topLeft, int size, int heroClass, int gfx, int headDrop);
// Signaux des quetes du havre (10/12) : sujets de quete d'un habitant (Parler a X, au-dessus de Potins), Tremain
// (retro_village) et Gillian ; sujet choisi (le menu natif se ferme sur la reponse du havre).
std::vector<RetroFolkQuestLine> RetroHavenTopicsOf(const std::string &id);
void RetroHavenTopicChosen(const std::string &id, int action);
// Les habitants du lieu du heros (interieur, ou village : ceux du village vivant et ceux du jeu), avec leur case.
struct HavenFolkAt {
	std::string id;
	Point tile;
};
std::vector<HavenFolkAt> RetroHavenFolkAround();
std::string RetroHavenTownerId(int towner); // "gillian" pour TOWN_BMAID, vide sinon

} // namespace devilution
