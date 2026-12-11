#pragma once

// NelfePlay (11/12) : quetes du havre, lot L2, brique B4 (CATALOGUE_QUETES_HAVRE.md §1.4) : la RECOLTE et les points a
// examiner, montres a CE heros seulement.
//
// Module a part, portable (DamnationX) : il ne sait rien des quetes. Le moteur des quetes (retro_quetes.cpp) lui donne, a
// chaque rafraichissement, les « champs » vivants du heros (points du jour deja tires par la graine (jour de quete, heros,
// quete), deja pris ou non, fenetre horaire tenue) ; ce module les DESSINE au sol (sprite et contour dore au survol), les
// nomme au survol (cadre d'info du jeu), les fait prendre au clic ou au bouton d'action (le heros y marche, puis un geste
// d'une seconde, immobile) et rend la main au moteur des quetes a chaque point pris. Les autres joueurs ne voient rien :
// rien n'est pose dans la carte du jeu (ni objet, ni dItem), rien ne part sur le reseau.
//
// Points d'appel (une ligne chacun) : scrollrt.cpp (dessin par case), cursor.cpp (survol souris et effacement), control.cpp
// (cadre d'info), diablo.cpp (clic gauche), plrctrls.cpp (cible de la manette, bouton d'action), retro_quetes.cpp (mise a jour).

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "engine/point.hpp"

namespace devilution {

struct Surface;

struct RecolteObjet {
	Point tile;
	int index = 0;     // rang du point candidat (bit du masque d'etat du moteur des quetes)
	bool fait = false; // deja pris ou examine : dessine `spriteFait` s'il y en a un, plus de survol
};

struct RecolteChamp {
	std::string id;    // id court de la quete (« gar01 », « d04 »)
	std::string place; // « town », un interieur du havre, ou « donjon<n> »
	std::vector<RecolteObjet> objets;
	std::vector<std::string> sprites; // assets sans « .cel » ; variante = rang % taille ; vide : rien de dessine (tombe du decor)
	uint16_t largeur = 96;
	int imageMs = 150;
	std::string spriteFait; // dessine sur un point fait (cierge allume) ; vide : le point disparait
	uint16_t largeurFait = 64;
	std::string nom;  // survol, traduit (« Herbe du verger »)
	std::string aide; // seconde ligne du survol, traduite (« Cueillir »)
	bool surPierre = false; // le point est une case pleine (tombe) : survol dessus, geste depuis une case voisine
	bool actif = true;      // prenable maintenant (quete prise, dans sa fenetre horaire)
	int gesteMs = 1000;
};

// Le moteur des quetes branche ses deux rappels (fournir les champs, un point vient d'etre pris).
void RetroRecolteBrancher(std::function<std::vector<RecolteChamp>()> fournir, std::function<void(const std::string &champ, int index)> pris);
// A chaque tour de la boucle du havre : champs relus (4 fois par seconde), marche puis geste en cours.
void RetroRecolteUpdate();
// Les champs ont change (quete prise, rendue, point pris) : relus au prochain tour.
void RetroRecolteInvalider();
// Dessin d'une case (apres les objets au sol, avant les joueurs).
void RetroRecolteDraw(const Surface &out, Point tilePosition, Point targetBufferPosition);
// Survol : souris (case du curseur), manette (le point prenable le plus proche, 2 cases au plus), effacement.
void RetroRecolteClearHover();
bool RetroRecolteHoverAt(Point cursorTile);
bool RetroRecolteHoverGamepad(int portee = 2); // manette : le point actif le plus proche a `portee` cases ; vrai s'il y en a un
bool RetroRecolteHovered();
std::string RetroRecolteHoverName();
std::string RetroRecolteHoverHint();
// Clic gauche ou bouton d'action sur le point survole : y aller puis le prendre. True : utilise.
bool RetroRecolteClick();
// Le heros marche vers un point ou fait son geste (la manette le laisse faire).
bool RetroRecolteBusy();
// Points prenables du lieu (carte TAB).
std::vector<Point> RetroRecoltePointsIci();

} // namespace devilution
