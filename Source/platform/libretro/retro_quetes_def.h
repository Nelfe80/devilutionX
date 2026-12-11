#pragma once

// NelfePlay (11/12) : definition d'une quete simple du havre (moteur retro_quetes.cpp, contenu retro_quetes_l1.cpp).
// Interne aux quetes : le reste du coeur passe par retro_quetes.h.

#include <cstdint>
#include <string_view>
#include <vector>

#include "engine/point.hpp"
#include "monstdat.h"
#include "platform/libretro/retro_village.h"

namespace devilution {
namespace quetes {

enum class Type : uint8_t {
	Chasse,    // tuer N monstres d'une famille, rapporter M objets qu'ils portent (chance qui monte, §1.1 et §1.3)
	Livraison, // porter un objet a des habitants (§1.5)
	Objets,    // remettre N objets du sac (WRT-03 : objets magiques non identifies)
	Recolte,   // lot L2, B4 : ramasser N objets aux points du jour (tires par jour de quete, heros, quete), vus de CE heros (§1.4)
	Examen,    // lot L2, B4 sans butin : examiner N points fixes (tombes, cierges) ; un point examine le reste
};

// Service rendu chaque jour de jeu par le donneur une fois la quete rendue (B15).
enum class Service : uint8_t { Aucun, PlatDuJour, Onguent, Ajustement, Bouillon /* L2 : 3 potions de soin (Garda) */ };
// Offre d'un marchand qui change pour CE heros une fois la quete rendue (B15).
enum class Etal : uint8_t { Aucun, GammePepin, RatelierGriswold, PieceDuJourWirt };

struct Def {
	const char *id;    // court, dans la cle d'etat state.q.<id> et les sujets (« ogd02 »)
	const char *code;  // identifiant du catalogue (« HAV-OGD-02 »)
	const char *giver; // habitant qui donne et reprend (ids de RetroHavenTownerId : ogden, pepin, griswold, wirt...)
	HavenQuestKind kind;
	int minLevel;
	Type type;
	std::vector<_monster_id> family; // Chasse : monstres qui comptent (et qui portent l'objet)
	const char *unique;              // Chasse : unique de la bande (nom de unique_monstdat), son objet est sur ; nullptr
	int kills;                       // Chasse : monstres a tuer (0 : seulement des objets)
	int items;                       // Chasse : objets a rapporter ; Objets : objets a remettre
	int chanceStep;                  // Chasse : % gagnes par monstre eligible sans objet (16 : 16, 32, 48... 100)
	bool itemPerKill;                // Chasse : chaque monstre tue donne son objet (pointes de fleches)
	std::vector<const char *> recipients; // Livraison
	int gold;
	int xp;
	const char *rewardItem; // nom de base d'un objet du jeu remis au retour (itemdat), nullptr : aucun
	Service service;
	Etal etal;
	// Lot L2 (11/12) : champs ajoutes a la fin, valeurs par defaut = comportement du lot L1.
	const char *champ = nullptr; // Recolte, Examen : champ de points (ChampDef)
	int actifs = 0;              // Recolte : points tires chaque jour de quete parmi les candidats (0 : tous)
	int fenetreDe = -1;          // fenetre de jeu en minutes [de, a) ou les points se montrent (-1 : toujours)
	int fenetreA = -1;
	bool journaliere = false;    // B10 : remise a zero au jour de quete suivant (6 h de jeu), proposee selon le tirage du jour
	bool hebdomadaire = false;   // B10 : remise a zero a la semaine de quete suivante (7 jours de quete)
	bool village = true;         // journaliere : de village (sinon de donjon), pour le tirage du jour (§7)
	const char *prerequis = nullptr; // id d'une quete du havre RENDUE par ce heros (d04 : adr02)
	int maxLevel = 0;            // niveau du heros au-dela duquel elle n'est plus offerte (0 : aucun)
	int rewardCount = 1;         // exemplaires de rewardItem (potions)
	int etageMin = 0;            // Chasse : seuls les etages du donjon de etageMin a etageMax comptent (0 : partout) ;
	int etageMax = 0;            //   famille vide = tout monstre
};

// Un champ de points de recolte ou d'examen (lot L2, B4).
struct ChampDef {
	const char *id;
	const char *place;                // « town » ou un interieur
	std::vector<Point> points;        // points candidats fixes (cases)
	std::vector<const char *> sprites; // assets sans « .cel », variante = rang % taille (vide : rien, la tombe du decor)
	uint16_t largeur;
	int imageMs;
	const char *spriteFait; // dessine une fois le point fait (nullptr : le point disparait)
	uint16_t largeurFait;
	bool surPierre;         // case pleine (tombe) : le heros se tient a cote
};
const ChampDef *TrouverChamp(std::string_view id);

// Toutes les quetes du havre connues du moteur (L1, L2, journalieres), dans un ordre FIXE (les actions des sujets en dependent).
const std::vector<Def> &Toutes();
const std::vector<Def> &Lot2();
// Textes de tous les lots (L2 puis L1).
std::string_view TexteTous(std::string_view key);
bool TexteTousExiste(std::string_view key);

const std::vector<Def> &Lot1();

// Textes du lot (FR, EN, ES ; anglais sinon). Cle « <id>.<quoi> » ou generique ; la cle elle-meme si absente.
std::string_view Texte(std::string_view key);
bool TexteExiste(std::string_view key);

} // namespace quetes
} // namespace devilution
