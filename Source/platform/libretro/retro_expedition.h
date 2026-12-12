#pragma once

// NelfePlay (10/12) : expedition SOLO sans relance de RetroArch.
//
// Decision du user : parti SEUL du havre (portail d'etage, escaliers de la cathedrale), on ne quitte plus RetroArch. Le havre
// est une partie solo du moteur : le heros y descend dans le vrai donjon de CETTE partie (etage 1, 5, 9 ou 13 selon la porte),
// les niveaux visites restent ceux de la seance (dossier haven\native), et il revient au havre par le portail de ville,
// l'escalier de l'etage 1 ou une chute (reveille a la taverne, rien perdu). Le heros reste celui du havre : verrou, battement
// et depot de l'API inchanges (hero.out reecrit a chaque changement, aussi dans le donjon).
//
// Drapeau : haven\player.ini `expedition=inplace` (pose par une API qui suit ce contrat). Absent : l'ancien chemin
// (portal.json, l'API ferme le havre et lance une aventure). Avec un groupe : party_cmd (choose, launch), jamais ici.
//
// Fichiers (dossier d'echange du havre, ecriture atomique), contrat E:\claude_travail\temp\interieurs\transition\ETUDE.md :
// - expedition.json (coeur -> API, cumulatif) : l'expedition en cours ou la derniere, et son recapitulatif au retour ;
// - recap.json (API -> coeur) : recapitulatif d'une expedition jouee ailleurs (groupe, relance) ; montre une fois, puis
//   renomme recap.seen.json par le coeur.

#include <cstdint>
#include <string>
#include <vector>

namespace devilution {

struct RetroRecapItem {
	std::string name;
	int quality = 0; // 0 normal, 1 magique, 2 unique
	int curs = -1;   // (12/12) icone de l'inventaire (item_cursor_graphic, `curs` du JSON) ; -1 : retrouvee par le nom
};

struct RetroRecapQuest {
	std::string label;    // deja traduit (coeur) ou texte libre
	std::string labelKey; // cle haven.* (API), traduite par l'interface
	std::string state;    // "done", "active", "return" (a rendre), "progress" (avancee), ou libre
	int kind = -1;        // (12/12) genre d'une quete du havre (HavenQuestKind) ; -1 : quete du jeu
	std::string progress; // (12/12) compte de l'etape (« 3/8 »), vide sinon
	std::string reward;   // (12/12) recompense recue, deja traduite (« 500 or, 400 exp. »), vide sinon
};

// Le recapitulatif d'une expedition (format v1 de recap.json et de expedition.json "recap").
struct RetroRecap {
	std::string id;
	std::string source = "core"; // "core" (sans relance) ou "api"
	std::string end;             // "town_portal", "stairs", "death", "quit", "group_return", ou vide
	std::string door;            // "portal_1", "portal_5", "portal_9", "portal_13", "town_portal"
	int startLevel = 0;
	int deepest = 0;
	int levelBefore = 0, levelAfter = 0;
	int64_t xpBefore = 0, xpAfter = 0;
	int64_t goldBefore = 0, goldAfter = 0;
	int kills = -1;      // -1 : inconnu
	int durationS = -1;  // -1 : inconnu
	std::vector<RetroRecapItem> items;
	int itemsMore = 0;   // objets nouveaux au-dela de la liste
	std::vector<RetroRecapQuest> quests;
	std::vector<std::string> uniques; // (12/12) monstres uniques tues, noms traduits (`uniques` du JSON)
	// (12/12) Fin d'une quete du havre (source "quest", ecran de recompense) : son titre, son genre, le donneur, et ce qui
	// change une fois rendue (service, etal). Vides pour une expedition.
	std::string questTitle;
	int questKind = -1;
	std::string giver;
	std::string note;
};

// Vrai si la porte d'etage peut faire descendre le heros sans relance (havre actif, drapeau, pas de groupe).
bool RetroExpeditionInPlace();
// La porte (portail d'etage ou escalier de la cathedrale) : depart sans relance. True : la descente est lancee.
bool RetroExpeditionStart(int firstLevel, const char *door);
// Le heros est dans le donjon de l'expedition (arrive, pas encore revenu au havre).
bool RetroExpeditionUnderway();
// Chaque tour de boucle, le heros etant dans un niveau qui n'est pas un lieu du havre (donjon, niveau de quete).
void RetroExpeditionInDungeon();
// Le heros est de retour dans un lieu du havre (ville, interieur) : fin, recapitulatif, panneau.
void RetroExpeditionBackInHaven();
// Chute dans le donjon (le heros se reveille a la taverne) : cause de la fin.
void RetroExpeditionFell();
// La partie s'arrete (sortie de RetroArch) pendant une expedition : expedition.json "abandoned".
void RetroExpeditionGameEnded();
// recap -> JSON (v1), pour expedition.json et les bancs.
std::string RetroRecapJson(const RetroRecap &recap);
// (12/12) recap.json lu (forme de l'API ou du coeur, ETUDE.md contrat v1 ; champs inconnus = absents) -> recap. Le heros
// charge donne l'avant et l'apres manquants. False : ni `id`, ni `session`, ni `t` (fichier sans identite).
namespace haven_json {
struct JsonValue;
}
bool RetroRecapParse(const haven_json::JsonValue &root, RetroRecap &recap);

// Expedition SOLO RELANCEE (aventure a un joueur, chemin de l'API sans `expedition=inplace`, 10/12) : l'avant de la partie
// d'aventure, puis ce que hero.json en dit a chaque publication (`kills`, `items_new`, `items_more`, `deepest`).
void RetroExpeditionAdventureBegin();
void RetroExpeditionAdventureLevel(int level);
std::string RetroExpeditionAdventureJson(); // ",\"kills\":n,..." ; vide si la partie n'a pas commence

} // namespace devilution
