#pragma once

// NelfePlay (11/12) : le COFFRE du heros dans le havre (la cachette native de DevilutionX, « Access Storage » de Gillian),
// range AVEC le heros (decision du user du 05/12, confirmee le 09/12) : un coffre par heros, jamais un coffre de la borne.
//
// Contrat (E:\claude_travail\temp\interieurs\coffre\CONTRAT_COFFRE.md) :
// - l'API pose `stash=on` dans haven/player.ini quand elle sait porter le coffre (sinon il reste ferme, comme avant) ;
// - haven/stash.in = le coffre du heros (archive native de la cachette, forme MULTIJOUEUR : entree mpstashitems, mot de
//   passe multijoueur, comme hero.out) ; absent avec `stash=on` = coffre vide (heros neuf ou jamais servi) ;
// - le coeur ecrit haven/stash.out (meme forme) AVANT chaque hero.out du havre, et hero.json gagne
//   `"stash":{"sha256","size","gold","items","pages"}` : le couple (hero.out, stash.out) se depose ensemble ;
// - stash.in illisible : coffre FERME pour la seance et jamais exporte (le coffre du site n'est jamais ecrase par un vide).
//
// La partie du havre est solo : le coffre y vit sous sa forme solo (haven/native/stash.sv, efface a chaque entree, donc
// jamais celui d'un autre heros). Les sauvegardes Diablo du joueur ne sont jamais lues ni ecrites.

#include <cstdint>
#include <filesystem>
#include <string>

namespace devilution {

struct Player;

// Moteur, RetroHavenInstallHero, AVANT le chargement de la partie (LoadStash lit ensuite haven/native/stash.sv).
void RetroCoffreInstall(const std::filesystem::path &havenRoot, bool carried);
// Retour du groupe a chaud (integration 1249d, retro_live_group.cpp) : le coffre de la SEANCE est garde tel quel (forme solo
// haven/native/stash.sv ecrite a l'export du depart, stash.out, etat ouvert ou ferme) ; stash.in, plus ancien, n'est pas relu.
void RetroCoffreResume();
// Gillian ouvre le coffre : l'API le porte et stash.in etait lisible.
bool RetroCoffreOpen();
// Empreinte du contenu du coffre (or, objets, cases) ; 0 quand il est ferme.
uint64_t RetroCoffrePrint();
// Coffre ouvert : ecrit la forme solo (haven/native) puis haven/stash.out ; rend le morceau de hero.json
// `,"stash":{...}` (vide quand le coffre est ferme). Lance une exception en cas d'echec (rien n'est alors depose).
std::string RetroCoffreExport();
// Ouvre la cachette (Gillian « Access Storage », coffre pose a l'etage de la taverne) ; fermee : le message natif du havre.
void RetroCoffreOpenPanel();

// A chaque chargement de niveau du havre (LoadGameLevel, apres FreeGameMem) : les images du panneau de la cachette
// rechargees si le coffre est ouvert (un panneau reste ouvert d'un lieu a l'autre).
void RetroCoffreLevelLoaded();
// Sortie du havre : un objet tenu au curseur, que le sac ne prend pas, retourne au coffre ouvert.
bool RetroCoffrePlaceHeld(Player &player);

} // namespace devilution
