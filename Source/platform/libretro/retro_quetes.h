#pragma once

// NelfePlay (11/12) : quetes du havre, lot L1 (CATALOGUE_QUETES_HAVRE.md §1, §3.2, §8).
//
// Moteur des quetes simples du havre, separe du reste pour pouvoir le porter (DamnationX) :
//   B1  etat de quete PAR HEROS : une cle `state.q.<id>` par quete, ecrite comme les autres faits du havre
//       (RetroHavenSetState -> haven\state.out.json ; l'API la garde et la rend dans player.ini) ;
//   B2  compteurs de monstres par famille ou unique (crochet de MonsterDeath) ;
//   B5  objets de quete et recompenses : remise idempotente, place verifiee dans le sac, sinon le donneur garde ;
//   B14 journal (journal natif du havre, bouton QUETES) et sujets « Parler a X » (signaux deja codes, sans marqueur) ;
//   B15 services et marchands qui changent (plat du jour, onguent, ajustement, ratelier, piece du jour de Wirt).
// Le contenu (les quetes du lot, leurs textes FR/EN/ES) vit dans retro_quetes_l1.cpp ; le moteur dans retro_quetes.cpp.
// Le reste du coeur n'a que des points d'appel courts (« NelfePlay : quetes du havre »).
//
// Valeur de `state.q.<id>` : « e.a.b.c.j » (entiers, `^[a-z0-9_,.]{0,64}$` du contrat) : e etape (absent ou 0 : pas prise,
// 1 prise, 2 rendue), a monstres tues, b objets ramasses (ou destinataires servis, masque de bits), c essais manques (chance
// qui monte, §1.3), j dernier jour de jeu d'un service journalier. Fusion par l'API : « dernier ecrit » (cles `state.*`).

#include <string>
#include <vector>

#include "platform/libretro/retro_village.h"

namespace devilution {

struct Monster;

// Un monstre vient de mourir (MonsterDeath) : compteurs des quetes prises par le heros du havre.
void RetroQuetesMonsterKilled(const Monster &monster);
// Chaque tour de la boucle du havre (ville, interieurs, donjon de l'expedition sur place).
void RetroQuetesUpdate();
// Sujets des quetes L1 d'un habitant (« Parler a X »), ajoutes a ceux du havre (Gillian, Tremain).
void RetroQuetesAppendTopics(const std::string &npc, std::vector<RetroFolkQuestLine> &lines);
// Premier numero d'action des sujets L1 : RetroHavenTopicChosen et RetroFolkQuest les renvoient ici.
constexpr int RetroQuetesActionBase = 100;
// Sujet L1 choisi chez cet habitant. True : traite (le menu natif est ferme ou remplace par la reponse).
bool RetroQuetesTopicChosen(const std::string &npc, int action);
// Lignes du journal (quetes L1 prises, a rendre, rendues).
// (11/12, journal facon WoW) Un objectif de la fiche : libelle traduit, compteur (need 0 : sans compteur), coche.
struct RetroQuetesObjective {
	std::string text;
	int have = 0;
	int need = 0;
	bool done = false;
};
struct RetroQuetesJournalLine {
	std::string title;
	std::string objective;
	HavenQuestKind kind = HavenQuestKind::Simple;
	bool toReturn = false;
	bool done = false;
	// Fiche (presentation seulement : lu de la definition et de l'etat, aucune logique de quete ici).
	std::string id;        // court (« ogd02 ») : cle du suivi
	std::string giver;     // habitant (ids de RetroHavenTownerId)
	std::string giverName; // « Ogden »
	std::string story;     // la replique de prise (recit)
	std::string after;     // ce qui change une fois rendue (service, etal), vide sinon
	std::string progress;  // court, pour la liste et le suivi : « 3/8 », « Farnham 3/4 » ; vide : rien
	int gold = 0, xp = 0;
	std::string rewardItem; // nom traduit, « 3 x Potion de mana »
	bool daily = false;     // journaliere ou hebdomadaire
	std::vector<RetroQuetesObjective> objectives;
};
std::vector<RetroQuetesJournalLine> RetroQuetesJournal();
// Les boutiques de la ville viennent d'etre garnies (SetupTownStores) : offres gagnees par les quetes de CE heros.
void RetroQuetesStoresReady();

// Nombre de quetes du havre prises en meme temps (titre du journal « n/20 »).
int RetroQuetesActivesMax();

} // namespace devilution
