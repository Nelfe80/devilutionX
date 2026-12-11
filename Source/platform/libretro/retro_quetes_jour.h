#pragma once

// NelfePlay (11/12) : quetes du havre, lot L2, brique B10 (CATALOGUE_QUETES_HAVRE.md §1.8, §7) : le jour et la semaine de
// QUETE, l'heure de jeu, le tirage semé des journalieres du jour et des points de recolte (B4). Partie PURE (aucun etat du
// moteur, testee seule : test/nelfeplay/retro_quetes_jour_test.cpp), plus deux lectures de l'horloge commune du village.
//
// Horloge : celle du village (retro_village, 12 fois plus rapide que l'heure reelle, ancree en UTC, la meme sur toutes les
// bornes). Le jour de QUETE change a 6 h de jeu (catalogue §7 : remise a zero des journalieres a 6 h, toutes bornes) ; le
// jour du village (VillageGameDay, ancre 04:00) sert aux habitants et aux services du lot L1. Semaine = 7 jours de quete
// (14 h reelles), le jour 0 de l'horloge est J1 (meme convention que les evenements du lot L5).

#include <cstdint>
#include <string_view>
#include <vector>

namespace devilution {
namespace quetes {

constexpr int64_t JourMs = 86400LL * 1000;
constexpr int64_t HeureMs = 3600LL * 1000;
constexpr int64_t RemiseMs = 6 * HeureMs; // 6 h de jeu

// Jour de quete d'un instant de l'horloge de jeu (ms de jeu depuis 1970) : change a 6 h de jeu.
int JourDeQuete(int64_t gameMs);
// Semaine de quete (7 jours de quete) et jour de la semaine (1 a 7).
int SemaineDeQuete(int jour);
int JourDeLaSemaine(int jour);
// Minute de jeu dans la journee (0 a 1439).
int MinuteDeJeu(int64_t gameMs);
// La minute est dans la fenetre [de, a) (en minutes de jeu ; a < de : la fenetre passe minuit ; de < 0 : toujours).
bool DansFenetre(int minute, int de, int a);
// FNV-1a 32 bits (la meme graine sur toutes les bornes).
uint32_t Graine(std::string_view texte);
// k indices distincts parmi n, tires par la graine (melange de Fisher-Yates, generateur xorshift32), dans l'ordre du tirage.
std::vector<int> Tirage(uint32_t graine, int n, int k);
// Les journalieres proposees ce jour de quete (§7) : `proposees` indices de la reserve, tires par la graine du jour, au moins
// une quete de village et une de donjon quand la reserve en a ; rendus dans l'ordre de la reserve.
std::vector<int> JournalieresDuJour(int jour, const std::vector<bool> &village, int proposees = 3);

} // namespace quetes

// Moteur : le jour de quete, la semaine et la minute de jeu maintenant (horloge du village) ; -1 sans le village.
int RetroQuetesJour();
int RetroQuetesSemaine();
int RetroQuetesMinute();

} // namespace devilution
