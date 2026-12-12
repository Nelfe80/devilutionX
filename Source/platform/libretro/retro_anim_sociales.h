#pragma once
// NelfePlay : animations sociales du havre (11/12). Poses et gestes dessines PAR-DESSUS l'allure native : aucun etat du
// jeu ne change (le heros reste en PM_STAND, rien sur le reseau, rien dans la sauvegarde), seule l'image choisie au dessin
// change. Les feuilles sont des fichiers CLX des assets du coeur (nelfeplay\social\heros\<classe>_<armure>_<nom>.clx,
// nelfeplay\social\habitants\<habitant>_<nom>.clx), chargees a la demande ; une feuille absente = l'allure native reste.
// Les feuilles des heros sont dessinees SANS arme : pendant une pose sociale l'arme disparait, elle revient avec
// l'attente native. Contrat pour les autres modules : E:\claude_travail\temp\interieurs\anim_sociales\API_ANIM_SOCIALES.md.

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "engine/clx_sprite.hpp"
#include "engine/displacement.hpp"
#include "engine/point.hpp"
#include "engine/surface.hpp"

namespace devilution {

struct Player;

// ---------------------------------------------------------------- API (heros)
// Joue l'animation sociale `nom` sur un heros, dans sa direction (_pdir, suivie a chaque image).
// - `nom` = une feuille (« dance_a », « clap », « wave_hello »...) : une fois (boucle faux, puis retour a l'attente
//   native, ou a la pose de base en cours) ou en boucle jusqu'a RetroAnimSocialeFin ;
// - `nom` = une pose en trois temps (« sit_chair », « sit_ground », « kneel » : <nom>_down, <nom>_idle, <nom>_up) :
//   entree une fois, puis attente en boucle jusqu'a RetroAnimSocialeFin (boucle est ignore).
// msParImage : 0 = cadence du brief (boucles d'attente 200 ms par image, gestes et transitions 100 ms).
// Faux (rien ne change) si la feuille manque pour la classe et l'armure du heros, si elle est reservee a une autre classe
// (lute_play : Voleur et Barde ; hammer_anvil : Guerrier et Barbare), si le heros n'est pas debout et immobile, ou si un
// geste debout est demande pendant une pose assise (seuls sit_drink et sleep_table vont sur une chaise).
bool RetroAnimSociale(const Player &player, std::string_view nom, bool boucle, int msParImage = 0);
// Termine la pose : transition de sortie (<nom>_up) si elle existe et si `transition`, sinon retour immediat a l'attente.
void RetroAnimSocialeFin(const Player &player, bool transition = true);
// La pose en cours (« sit_chair », « dance_a »...), vide sinon ; le geste ponctuel en cours passe avant la pose de base.
std::string RetroAnimSocialeEnCours(const Player &player);
// Vrai si la feuille (ou les trois de la pose) existe pour ce heros, sans rien jouer.
bool RetroAnimSocialeDisponible(const Player &player, std::string_view nom);
// Gestes automatiques d'une pose de base (boire une gorgee assis, toutes les 20 a 35 s) : allumes par defaut.
void RetroAnimSocialeGestesAuto(bool actifs);

// ---------------------------------------------------------------- API (habitants)
// `habitant` = identifiant du village (« gillian », « ogden », « wirt », « garda »...).
// - `nom` = un geste (<habitant>_<nom>, ex. « pour_cider », « serve ») : joue a l'arret, une fois ou en boucle ; le
//   geste passe avant la tenue du meme nom ;
// - sinon `nom` qui a une marche ou une attente propre (<habitant>_walk_<nom>, <habitant>_idle_<nom>, <habitant>_<nom>_walk,
//   <habitant>_<nom>_idle, ex. « tray », « bucket », « mug ») ou `nom` = « <t>_walk » / « <t>_idle » (« serve_walk ») :
//   TENUE persistante, sa marche et son attente remplacent les natives (sans attente propre : attente native).
// Regle d'office : Gillian porte son plateau (« tray ») quand elle sert dans la taverne.
bool RetroAnimSocialeHabitant(std::string_view habitant, std::string_view nom, bool boucle, int msParImage = 0);
// Retire le geste en cours, sinon la tenue.
void RetroAnimSocialeHabitantFin(std::string_view habitant);
// Hauteur en pixels a ajouter au dessin de l'habitant (Gillian sur la table : dance_table, bow_table = 25), 0 sinon.
int RetroAnimSocialeHauteurHabitant(std::string_view habitant);
// Image en cours (comptee a partir de 1, comme INTEGRATION.md) du geste ou de la pose de l'habitant, 0 sans animation sociale.
// Evenements de la livraison du 11/12 : gillian serve image 5 (couvert pose), ogden set_mug_table image 5 (chope sur la table).
int RetroAnimSocialeImageHabitant(std::string_view habitant);
// Duree en ms du geste `nom` de l'habitant joue une fois a la cadence par defaut (100 ms par image), 0 si la feuille manque
// (12/12, service du comptoir : enchainer remplir la chope puis la tendre, poser la chope au bon moment).
uint32_t RetroAnimSocialeDureeHabitant(std::string_view habitant, std::string_view nom);

// Figurant : un personnage dessine seulement (aucun objet, aucune collision, rien sur le reseau) dans un lieu (« town »
// ou l'id d'un interieur), feuille d'habitant `feuille` (« celia_walk », « villageoise_idle »...). de == a : il reste sur
// la case et joue sa feuille en boucle (direction `dir`) ; sinon il va et vient de `de` a `a` (msParCase par case,
// direction de sa marche). Au plus 16 figurants ; le meme id remplace l'ancien.
bool RetroAnimSocialeFigurant(std::string_view id, std::string_view feuille, std::string_view lieu, Point de, Point a, int msParCase = 600, int dir = 0);
void RetroAnimSocialeFigurantRetire(std::string_view id);

// ---------------------------------------------------------------- points d'appel (moteur)
void RetroAnimSocialesUpdate(const char *lieu); // chaque tour de boucle du havre (RetroHavenUpdate)
void RetroAnimSocialesReset();                  // changement de niveau, fin de la partie
// DrawPlayer : remplace l'image du heros pendant une pose (vrai si remplacee).
bool RetroAnimSocialeSpriteJoueur(const Player &player, ClxSprite &sprite);
// Fantome du havre (retro_haven.cpp) : assis (seated) = pose « sit_chair » ; `anim` = pose ou geste annonce par l'API
// (ghosts.json, facultatif). Rend l'image a dessiner, sinon rien (allure native).
std::optional<ClxSprite> RetroAnimSocialeSpriteFantome(const std::string &id, int heroClass, int gfx, int dir, bool assis, const std::string &anim, bool auBar = false);
// Habitant du village vivant (retro_village.cpp PoseSprite) : marche (progressMs sur walkMs) ou arret.
std::optional<ClxSprite> RetroAnimSocialeSpriteHabitant(const std::string &habitant, const std::string &lieu, bool marche, int dir, int progressMs, int walkMs);
// Habitant natif hors du village vivant (scrollrt.cpp) : seulement quand un module l'a demande.
std::optional<ClxSprite> RetroAnimSocialeSpriteTowner(const std::string &habitant);
// RetroHavenDrawGhosts : les figurants du lieu sur cette case.
void RetroAnimSocialesDrawFigurants(const Surface &out, const char *lieu, Point tilePosition, Point targetBufferPosition);

} // namespace devilution
