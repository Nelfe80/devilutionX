#pragma once

// NelfePlay (12/12) : le COMPTOIR de la taverne sans tabourets (demande du user : « quand on sera sur une tuile proche du
// bar, on s'avancera vers le bar et on restera la ; la barman nous servira une petite biere avec une petite phrase »).
// retro_haven.cpp mene le heros a une place debout du comptoir (table "stand" de la disposition) ; ce module fait le
// SERVICE, une fois par passage : qui tient le comptoir (Ogden derriere lui, sinon Gillian qui passe avec son plateau, a
// 3 cases au plus) s'arrete et se tourne vers le heros (VillageAttend), remplit la chope (ogden_fill_mug) puis la tend
// (<habitant>_hand_item) ; a mi-geste la chope apparait sur le comptoir devant le heros (RetroTaverneServed : calque
// "at" de la table) et il dit une petite phrase : bulle au-dessus de lui (texte dans la langue du jeu) et voix anglaise.
// Phrases : nelfeplay\havre_saluts.tsv, genre « d » (cle <habitant>_d<n>), tirees au hasard sans repetition immediate ;
// voix nelfeplay\voices\salut_<cle>_<langue>.wav puis salut_<cle>.wav, muette si absente (la bulle reste).
// Rien ne part sur le reseau : les autres bornes voient le heros debout a sa place (me.json "table":"bar","seated":true).

#include <cstdint>
#include <string>

#include "engine/point.hpp"

namespace devilution {

struct Surface;

// La place du heros local au comptoir, chaque image dans un interieur ; `at` faux : il n'y est pas (le service s'arrete).
struct RetroComptoirPlace {
	bool at = false;
	std::string table; // id de la table "stand" (« bar »)
	int seat = 0;      // 1..n
	Point hero;        // case de la place
	Point counter;     // case du comptoir devant lui (place + "face")
};
void RetroComptoirUpdate(uint32_t now, const char *place, const RetroComptoirPlace &counter);
// RetroHavenDrawNames : la bulle de la phrase au-dessus de celui qui sert (zoomed : vue agrandie x2).
void RetroComptoirDrawBubble(const Surface &out, bool zoomed);

} // namespace devilution
