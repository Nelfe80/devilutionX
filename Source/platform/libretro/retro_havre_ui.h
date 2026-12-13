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

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include <SDL.h>

#include "controls/controller_buttons.h"
#include "engine/point.hpp"
#include "engine/size.hpp"
#include "platform/libretro/retro_village.h"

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
// Apres le texte tape (12/12) : la liste des messages rapides ou des canaux deroulee dans le panneau, sur le champ.
void RetroHavenUiDrawTalkOver(const Surface &out);
// Bouton bulle « afficher / masquer » de la discussion, dans le panneau natif (apres lui) ; clic de la souris.
void RetroHavenUiDrawPanel(const Surface &out);
// Plan ouvert au havre (12/12) : le nom du lieu que le plan ecrit a la place de sa ligne du niveau (vide : hors havre).
std::string RetroHavenUiAutomapPlace();
bool RetroHavenUiChatOpen(); // discussion depliee ou saisie ouverte : les messages natifs flottants se taisent
// (13/12) Bulle de parole d'un personnage, w x h pixels, au-dessus de sa tete (head : haut du sprite, dans la vue de
// view) : entierement dans la vue, jamais sur le bloc du haut a gauche (nom du lieu, groupe) ni sur les lignes du plan
// ouvert (a droite du bloc si la pointe atteint encore le personnage, sinon dessous). tipX : pointe, dans la bulle, au
// plus pres du personnage ; tip faux : la bulle a du couvrir la tete, pas de pointe. Toute bulle de personnage s'en sert.
struct RetroHavenBubble {
	Point at;
	int tipX = 0;
	bool tip = true;
};
RetroHavenBubble RetroHavenUiPlaceBubble(Size view, Point head, int w, int h);
bool RetroHavenUiPanelClick(Point mouse);
// Marche sur un portail du havre : avec un groupe, la porte est proposee au
// groupe (party_cmd choose) au lieu du depart direct. true : geste traite.
bool RetroHavenUiPortal(int firstLevel);
// Taille du groupe du havre (0 : aucun groupe) ; l'expedition sur place (retro_expedition) ne part que seul.
int RetroHavenUiPartySize();
// Recapitulatif d'une expedition (panneau dore natif, ferme par A, ENTREE ou ECHAP).
struct RetroRecap;
void RetroHavenUiShowRecap(const RetroRecap &recap);
// Porte d'expedition proposee par un autre lieu (galerie de Gillian, Fleshdoom).
bool RetroHavenUiProposeDoor(const std::string &door, int requiredLevel);
// Message d'une porte refusee seul, faute de niveau (« Il te faut le niveau 5 pour descendre. »), dans la langue du jeu.
std::string RetroHavenUiLevelNeeded(int requiredLevel);
// Dialogue a choix (definition dans le coeur, ex. "gillian.approche") : seul,
// le heros choisit puis confirme ; en groupe, le chef ouvre le vote. Touches des magasins de DevilutionX (10/12) :
// A ou Entree choisit, B ou Echap revient ; clic = choisir. back : rappele quand le joueur revient (B, Echap,
// « Je reviens ») : le menu d'ou le dialogue s'est ouvert (« Parler a Gillian »).
void RetroHavenUiOpenChoice(const std::string &id, std::function<void()> back = {});
// Option retenue (seul : confirmee ; groupe : vote.json "confirmed").
void RetroHavenUiOnChoice(std::function<void(const std::string &id, const std::string &option)> callback);

// Journal de quetes du havre dans le journal natif (bouton QUETES) : quetes du
// havre (etat du heros) puis celles du jeu ; ENTREE relit l'objectif courant.
void RetroHavenUiQuestlogStart();
bool RetroHavenUiDrawQuestLog(const Surface &out); // true : liste dessinee par le havre
bool RetroHavenUiQuestlogMove(int step);
bool RetroHavenUiQuestlogEnter();
// Journal du havre (11/12) : la fiche revient a la liste (B, Echap) ; clic dans le panneau du journal.
bool RetroHavenUiQuestlogBack();
bool RetroHavenUiQuestlogClick(Point mouse);
// Signaux des quetes (decision du user, 10/12 : AUCUN marqueur flottant « ! » ni « ? ») : sujets dans « Parler a X »
// au-dessus de Potins (stores.cpp), salut a l'approche (sous-titre, une fois par quete et par heros ; rappel une fois
// par jour de jeu), ligne sous le nom au survol, contour de survol et rune de la carte (TAB) a la couleur du genre.
// Couleurs des objets de Diablo : histoire or, simple bleu, classe violet, journaliere vert, evenement orange feu ;
// pleine clarte = a rendre ; sujet epuise en gris. Indices de la palette existante seulement.
std::string RetroHavenUiText(std::string_view key);                        // un texte de l'interface, dans la langue du jeu
std::string RetroHavenUiGillianTaken(int captains);                     // reponse de Gillian, expedition en cours (n/10)
const uint8_t *RetroHavenUiPentTrn(HavenQuestKind kind, HavenQuestState state); // pentacles d'un sujet
uint8_t RetroHavenUiOutline(const std::string &npc, uint8_t native);       // contour de survol d'un habitant
std::string RetroHavenUiHoverQuest(const std::string &npc);                // « A besoin d'aide » / « Attend ton retour », vide sinon
struct RetroHavenRune {
	Point tile;
	uint8_t color;
};
std::vector<RetroHavenRune> RetroHavenUiRunes(); // carte (TAB) : habitants du lieu avec une quete a prendre ou a rendre

} // namespace devilution
