#pragma once

// NelfePlay : interfaces du havre (10/12, branche feat/havre-interfaces).
//
// Cadre GROUPE n/4, liste PROCHES et son menu, invitation recue (30 s),
// discussion integree (onglets TOUS, ZONE, GROUPE, PRIVE ; saisie dans la
// barre de discussion native de Diablo), dialogue a choix du groupe (voix,
// confirmation du chef), porte d'expedition proposee par le chef.
// Tout vit dans ce module ; le moteur n'a que des points d'appel courts
// marques « NelfePlay : interfaces du havre ».
//
// Fichiers d'echange (dossier haven\, CONTRAT_GROUPE_HAVRE.md) :
//   lus    : party.json, vote.json, chat_in.json, inspect.json (API -> coeur)
//   ecrits : party_cmd.json, vote_cmd.json, chat_out.json (coeur -> API,
//            {"v":1,"cmds":[{"seq":n,...}]}, les 16 dernieres, atomiques)
// Manette : START + Y ouvre le mode social (croix, A valide, B revient),
// START + B replie ou deplie la discussion. Clavier : O = mode social,
// ENTREE = ecrire, TAB = canal, ECHAP = replier.

#include <functional>
#include <string>

#include <SDL.h>

#include "controls/controller_buttons.h"
#include "engine/point.hpp"

namespace devilution {

struct Surface;

bool RetroHavenUiChatAvailable();                 // havre actif : la discussion native de Diablo y sert
void RetroHavenUiUpdate();                        // chaque tour de la boucle de jeu (lecture des fichiers ~250 ms)
void RetroHavenUiDraw(const Surface &out);        // DrawView, apres les messages des joueurs
bool RetroHavenUiModal();                         // mode social ou dialogue : la manette est captee, le heros ne marche pas
bool RetroHavenUiPadButton(ControllerButton button, bool up); // true : bouton consomme
bool RetroHavenUiPressKey(SDL_Keycode key);       // true : touche consommee (apres la saisie native)
bool RetroHavenUiSendTyped(const char *text);     // ENTREE dans la barre de discussion : true = envoye par le havre
// Touche pendant la saisie du havre (avant la barre native) : 0 rien, 1 traitee, 2 envoyer le texte tape et garder la
// saisie ouverte. ECHAP ferme la liste des messages rapides puis replie ; fleche haut champ vide : la liste.
int RetroHavenUiTalkKey(SDL_Keycode key, bool empty);
// Gillian tant que le heros n'a pas le niveau de sa galerie (« Reviens quand tu auras le niveau 5. »).
std::string RetroHavenUiGillianLow(int requiredLevel);
// Barre de saisie dans la zone de description (maquette « discussion integree », 10/12) : selecteur de canal, cadre
// du champ, aide ; dessinee AVANT le texte tape, dont elle donne la place (text, textWidth, textHeight). true : havre.
bool RetroHavenUiDrawTalk(const Surface &out, Point &text, int &textWidth, int &textHeight);
// Bouton bulle « afficher / masquer » de la discussion, dans le panneau natif (apres lui) ; clic de la souris.
void RetroHavenUiDrawPanel(const Surface &out);
bool RetroHavenUiChatOpen(); // discussion depliee ou saisie ouverte : les messages natifs flottants se taisent
bool RetroHavenUiPanelClick(Point mouse);
// Marche sur un portail du havre : avec un groupe, la porte est proposee au
// groupe (party_cmd choose) au lieu du depart direct. true : geste traite.
bool RetroHavenUiPortal(int firstLevel);
// Porte d'expedition proposee par un autre lieu (galerie de Gillian, Fleshdoom).
bool RetroHavenUiProposeDoor(const std::string &door, int requiredLevel);
// Message d'une porte refusee seul, faute de niveau (« Il te faut le niveau 5 pour descendre. »), dans la langue du jeu.
std::string RetroHavenUiLevelNeeded(int requiredLevel);
// Dialogue a choix (definition dans le coeur, ex. "gillian.approche") : seul,
// le heros choisit puis confirme ; en groupe, le chef ouvre le vote.
void RetroHavenUiOpenChoice(const std::string &id);
// Option retenue (seul : confirmee ; groupe : vote.json "confirmed").
void RetroHavenUiOnChoice(std::function<void(const std::string &id, const std::string &option)> callback);

// Journal de quetes du havre dans le journal natif (bouton QUETES) : quetes du
// havre (etat du heros) puis celles du jeu ; ENTREE relit l'objectif courant.
void RetroHavenUiQuestlogStart();
bool RetroHavenUiDrawQuestLog(const Surface &out); // true : liste dessinee par le havre
bool RetroHavenUiQuestlogMove(int step);
bool RetroHavenUiQuestlogEnter();
// Un habitant d'un interieur vient d'etre dessine (tete a l'ecran) : marqueur « ! » ou « ? » au-dessus.
void RetroHavenUiFolkDrawn(const std::string &id, Point head);

} // namespace devilution
