#pragma once

// NelfePlay (12/12) : ecran de fin d'expedition et de fin de quete du havre. Modified from upstream DevilutionX: see
// docs/NELFEPLAY.md.
//
// Demande du user (12/12) : un ecran de stats coherent avec nos interfaces. Il prend le PANNEAU GAUCHE, meme gabarit que
// le journal de quetes du havre (cadre de pierre natif data\quest.cel, colonne de 257 pixels a partir de x 32, titre a
// y 28, aide finie a y 322, intertitres de 22 pixels : texte a +3, filet a +17), le jeu reste visible a droite :
//   titre (« Fin de l'expédition », ou « Quête accomplie : <nom> »), sous-titre (étage atteint ou chute, durée ; donneur),
//   EXPÉRIENCE (niveau, niveaux gagnés, barre avant/après), OR, OBJETS (icônes de l'inventaire teintées par rareté, nom
//   au survol ou à la croix), MONSTRES (tués, uniques nommés), QUÊTES (couleur du genre, étape, récompense), aide.
// Les sections vides ne s'affichent pas ; ce qui ne tient pas se resserre (bande d'objets, quetes « et N autres »),
// jamais coupe. Dessin seul : retro_havre_ui.cpp ne garde que des appels courts (lecture de recap.json, points d'appel).

#include <cstdint>
#include <functional>
#include <string>

#include <SDL.h>

#include "controls/controller_buttons.h"
#include "engine/point.hpp"

namespace devilution {

struct Surface;
struct RetroRecap;

// Montre un recapitulatif (les panneaux natifs se ferment). onClose : appele une fois a la fermeture (recap.json renomme).
void RetroRecapUiShow(const RetroRecap &recap, std::function<void(const RetroRecap &)> onClose = {});
// Fin d'une quete du havre : montre des que le dialogue du donneur (texte de quete, boutique) est ferme.
void RetroRecapUiQueue(const RetroRecap &recap);
bool RetroRecapUiOpen();
void RetroRecapUiClose();
// Chaque tour de la boucle du havre : un recapitulatif en attente s'ouvre quand plus rien ne parle (busy : dialogue
// ou mode social du havre ouverts).
void RetroRecapUiUpdate(bool busy);
void RetroRecapUiDraw(const Surface &out);
// Manette (bouton deja traduit) et clavier : A, ENTREE, ECHAP, ESPACE ferment ; croix et fleches gauche / droite
// parcourent les objets. Tout est consomme tant que l'ecran est ouvert.
void RetroRecapUiPad(ControllerButton button);
void RetroRecapUiKey(SDL_Keycode key);
// Clic gauche : sur un objet, son nom ; ailleurs, ferme (comme le texte d'une quete). True : consomme.
bool RetroRecapUiClick(Point mouse);

// Ce que le heros avait avant une recompense (niveau, experience, or) : l'avant de l'ecran de fin de quete.
struct RetroRecapBefore {
	int level = 0;
	int64_t xp = 0;
	int64_t gold = 0;
};
RetroRecapBefore RetroRecapHeroNow();
// La recompense en clair dans la langue du jeu (« 500 pièces d'or, 400 d'expérience, Potion de mana »).
std::string RetroRecapRewardText(int gold, int xp, const std::string &item);
// L'icone de l'inventaire d'un objet de base (nom de itemdat, non traduit) ; -1 : inconnu.
int RetroRecapBaseItemCurs(const char *baseName);

} // namespace devilution
