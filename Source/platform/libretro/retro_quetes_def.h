#pragma once

// NelfePlay (11/12) : definition d'une quete simple du havre (moteur retro_quetes.cpp, contenu retro_quetes_l1.cpp).
// Interne aux quetes : le reste du coeur passe par retro_quetes.h.

#include <cstdint>
#include <string_view>
#include <vector>

#include "monstdat.h"
#include "platform/libretro/retro_village.h"

namespace devilution {
namespace quetes {

enum class Type : uint8_t {
	Chasse,    // tuer N monstres d'une famille, rapporter M objets qu'ils portent (chance qui monte, §1.1 et §1.3)
	Livraison, // porter un objet a des habitants (§1.5)
	Objets,    // remettre N objets du sac (WRT-03 : objets magiques non identifies)
};

// Service rendu chaque jour de jeu par le donneur une fois la quete rendue (B15).
enum class Service : uint8_t { Aucun, PlatDuJour, Onguent, Ajustement };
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
};

const std::vector<Def> &Lot1();

// Textes du lot (FR, EN, ES ; anglais sinon). Cle « <id>.<quoi> » ou generique ; la cle elle-meme si absente.
std::string_view Texte(std::string_view key);
bool TexteExiste(std::string_view key);

} // namespace quetes
} // namespace devilution
