#pragma once

// NelfePlay (11/12) : la TAVERNE V2 du havre (salle du Soleil Levant, sprites du user du 11/12, decisions du user du 11/12).
// Module a part, points d'appel courts dans retro_haven.cpp et scrollrt.cpp. Tout vient du bloc "tavern" de la disposition
// (assets nelfeplay/rising_sun_tavern.json) et des cles ajoutees aux tables et aux meubles :
// - meuble "id" : nom stable du meuble (les calques s'y accrochent) ;
// - table "channel" : "table" (canal prive TABLE, 3 au plus), "bar" (canal BAR, un moderateur present l'entend sans
//   s'asseoir), "friends" (table des amis) ; "visible" : places visibles (3) ; "fill": "order" : places 1, 2, 3 dans l'ordre
//   d'arrivee (la premiere libre, jamais la plus proche) ;
// - table "service" : par place, les calques poses quand quelqu'un s'attable (assiette, chope pleine puis vide), accroches
//   a un meuble ("on" = son id) avec un decalage de dessin, ou poses sur une case ("at", 12/12 : le comptoir peint) ;
// - table "stand" (12/12) : places debout au comptoir ; la chope du heros local vient du barman (retro_comptoir.cpp,
//   RetroTaverneServed), celle d'un fantome de la minuterie ; elle disparait des qu'on quitte la place ;
// - table "free" : par place, le calque de la PLACE LIBRE qui invite (table des amis), pose a la prochaine place libre tant
//   que la table n'est pas pleine ;
// - "tavern" : "folk_walkthrough" (Ogden et les gens de la salle se traversent), "zones" (cuisine, bar, salle : la zone du
//   heros va dans me.json, pour le combat par zone), "swap" (variantes d'un meuble : la table principale degagee),
//   "dress" (12/12 : petits objets toujours poses sur un meuble, bougies, plateaux du comptoir : meubles garnis) ;
// - table "seat_offsets" : par place, le decalage de dessin du tabouret ecarte et de la personne qui s'y assied.
// Les gestes non livres (Gillian qui sert, Ogden qui remplit, danses, applaudir) sont des POINTS D'APPEL : en attendant,
// une minuterie pose les couverts (voir RetroTaverneServeur*).

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "engine/clx_sprite.hpp"
#include "engine/point.hpp"

namespace devilution {

struct Surface;
struct Object;
namespace haven_json {
struct JsonValue;
}

// Lecture : appele par ParseInterior pour chaque interieur (index de InteriorDefs) avec la racine de sa disposition.
// Lit les cles v2 des tables ("channel", "visible", "fill", "service", "free"), le bloc "tavern" et les "id" des meubles.
void RetroTaverneParse(size_t interior, const haven_json::JsonValue &root);
void RetroTaverneForget();

// Chargement d'un niveau du havre : RetroTaverneLevelReset au debut (tout est oublie), RetroTaverneEnter apres la pose
// des meubles (id du meuble -> index de son objet), avec le chargeur de sprites du havre.
using RetroTaverneLoader = std::function<std::optional<ClxSpriteList>(const std::string &path, int width)>;
void RetroTaverneLevelReset();
void RetroTaverneEnter(size_t interior, const std::vector<std::pair<std::string, int>> &furnitureObjects, const RetroTaverneLoader &load);

// Une personne assise (fantome ou heros local), chaque image.
struct RetroTaverneSitter {
	std::string table;
	int seat = 0;
	bool seated = false; // faux : place reservee, le heros y marche
	bool mine = false;   // le heros local
};
// Chaque image dans un interieur : qui est assis ou, et s'il y a un moderateur dans la salle.
void RetroTaverneUpdate(uint32_t now, const std::vector<RetroTaverneSitter> &sitters, bool moderatorHere, const std::string &moderatorName);

// scrollrt.cpp, DrawObject : les calques du meuble (couverts, chope, place libre), dessines juste apres lui, au meme point.
void RetroTaverneDrawLayers(const Surface &out, const Object &object, Point screenPosition);
// scrollrt.cpp, DrawDungeon (12/12) : les calques poses sur une CASE (service "at" : la chope du comptoir sans tabourets),
// dessines apres la case et avant les personnages qui s'y tiennent.
void RetroTaverneDrawTile(const Surface &out, Point tile, Point targetBufferPosition);

// Les gens de la salle (Ogden...) se traversent (decision du user du 11/12, taverne seulement).
bool RetroTaverneFolkWalkthrough();
// Une salle de la taverne v2 est chargee (la place passe avant l'habitant, decision du user du 12/12).
bool RetroTaverneActive();
// Decalage de dessin d'une personne assise a cette place (table "seat_offsets", 12/12 : les tabourets caches derriere la
// table ronde sont ecartes vers l'exterieur, le heros assis avec eux) ; {0, 0} sinon.
Displacement RetroTaverneSeatOffset(const std::string &table, int seat);

// Choix de la place a une table (RetroHavenInteriorAction). taken(seat 1..n) ; friendSeated : un ami du heros y est assis ;
// anyoneSeated : quelqu'un y est assis.
struct RetroTaverneSeatChoice {
	enum Kind { Nearest, Seat, Virtual, Full, FriendsOnly } kind = Nearest;
	int seat = 0;
};
RetroTaverneSeatChoice RetroTaverneChooseSeat(const std::string &table, int seats, const std::function<bool(int)> &taken, bool friendSeated,
    bool anyoneSeated);

// Canal d'une table : "table", "bar", "friends" ; vide : pas de canal (table d'un autre interieur, ancienne disposition).
std::string RetroTaverneChannel(const std::string &table);
// Canal du heros local (discussion, onglet TABLE de retro_havre_ui.cpp) : "table", "bar", "friends" quand il est assis a une
// table v2 ou rejoint la table des amis en virtuel ; vide sinon.
std::string RetroTaverneHeroChannelKind();
// La table rejointe en virtuel (table des amis pleine), vide sinon ; quittee a plus de 3 cases ou hors de la salle.
const std::string &RetroTaverneVirtualTable();
void RetroTaverneJoinVirtual(const std::string &table, Point center);
void RetroTaverneLeaveVirtual();
void RetroTaverneHeroMoved(Point hero);
// Zone de la case (bloc "tavern" "zones") : "kitchen", "bar", "hall"... ; vide hors taverne v2.
std::string RetroTaverneZone(Point tile);
// Le morceau de me.json de la taverne : ,"channel":"tavern.<table>","virtual":true,"zone":"..." (vide hors taverne v2).
std::string RetroTaverneMeJson(const std::string &place, const std::string &seatTable, bool seated, Point hero);

// ---- points d'appel des gestes non livres (11/12 : sprites demandes au user, voir docs/NELFEPLAY.md) ----
// Gillian vient servir (serve_walk, serve) : rendre vrai quand un serveur anime prend la commande ; il appelle alors
// RetroTaverneServed a l'image ou sa main touche le plateau. Faux (aujourd'hui) : la minuterie pose les couverts.
bool RetroTaverneServeurPrend(const std::string &table, int seat);
void RetroTaverneServed(const std::string &table, int seat);
// Gillian danse sur la table principale (climb_table, dance_table, climb_down) : la table passe en variante degagee le
// temps de la danse (cle "swap" du bloc "tavern"). Aucun appelant tant que la danse n'est pas livree.
void RetroTaverneDegager(const std::string &furniture, bool degagee);

} // namespace devilution
