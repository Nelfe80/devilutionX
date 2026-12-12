// NelfePlay : interfaces du havre (voir retro_havre_ui.h).
// Contrat des fichiers : E:\claude_travail\temp\interieurs\groupe\CONTRAT_GROUPE_HAVRE.md.
// Maquette de reference : devilutionX\Tristram — discussion integree en trois ecrans.png.
#include "platform/libretro/retro_havre_ui.h"

#include "platform/libretro/retro_frontend.h"
#include "platform/libretro/retro_haven.h"
#include "platform/libretro/retro_anim_sociales.h"
#include "platform/libretro/retro_evenements.h"
#include "platform/libretro/retro_expedition.h"
#include "platform/libretro/retro_json.hpp"
#include "platform/libretro/retro_quetes.h"
#include "platform/libretro/retro_party_codec.h"
#include "platform/libretro/retro_taverne.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <climits>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

#include <fmt/format.h>

#include "DiabloUI/ui_flags.hpp"
#include "control.h"
#include "controls/game_controls.h"
#include "controls/plrctrls.h"
#include "diablo.h"
#include "diablo_msg.hpp"
#include "engine.h"
#include "engine/assets.hpp"
#include "engine/backbuffer_state.hpp"
#include "engine/load_cel.hpp"
#include "engine/load_clx.hpp"
#include "engine/load_file.hpp"
#include "engine/palette.h"
#include "engine/render/clx_render.hpp"
#include "engine/render/text_render.hpp"
#include "inv.h"
#include "player.h"
#include "plrmsg.h"
#include "qol/chatlog.h"
#include "qol/stash.h"
#include "quests.h"
#include "levels/gendung.h"
#include "levels/setmaps.h"
#include "panels/ui_panels.hpp"
#include "gmenu.h"
#include "stores.h"
#include "minitext.h"
#include "options.h"
#include "engine/sound_defs.hpp"
#include "utils/format_int.hpp"
#include "utils/ui_fwd.h"
#include "effects.h"
#include "utils/language.h"
#include "utils/ui_fwd.h"

namespace devilution {

namespace {

using haven_json::JsonReader;
using haven_json::JsonValue;
using haven_json::NumberOr;
using haven_json::TextOr;

// ---------------------------------------------------------------- textes (FR, EN, ES)
// Les textes de l'interface vivent ici (pas de .po a fusionner) ; la langue
// est celle du jeu (diablo.ini), l'anglais sinon.
struct Text {
	const char *key;
	const char *en;
	const char *fr;
	const char *es;
};

constexpr Text Texts[] = {
	// Recapitulatif d'expedition (10/12).
	{ "recap_title", "EXPEDITION OVER", "FIN DE L'EXPÉDITION", "FIN DE LA EXPEDICIÓN" },
	{ "recap_end_town_portal", "Back through the town portal.", "Retour par le portail de ville.", "Regreso por el portal de la ciudad." },
	{ "recap_end_stairs", "Back up the stairs.", "Retour par l'escalier.", "Regreso por la escalera." },
	{ "recap_end_death", "Fallen on level {}. You woke up at the tavern, nothing lost.", "Tombé à l'étage {}. Réveillé à la taverne, rien n'est perdu.", "Caído en el nivel {}. Despiertas en la taberna, sin perder nada." },
	{ "recap_end_quit", "The expedition was cut short.", "L'expédition a été interrompue.", "La expedición se interrumpió." },
	{ "recap_end_group_return", "Your party is back in the haven.", "Votre groupe est de retour au havre.", "Tu grupo ha vuelto al refugio." },
	{ "recap_end_solo_return", "You are back in the haven.", "Vous êtes de retour au havre.", "Has vuelto al refugio." },
	{ "recap_level", "Hero level", "Niveau du héros", "Nivel del héroe" },
	{ "recap_xp", "Experience gained", "Expérience gagnée", "Experiencia ganada" },
	{ "recap_gold", "Gold", "Or", "Oro" },
	{ "recap_depth", "Level reached", "Étage atteint", "Nivel alcanzado" },
	{ "recap_start", "Way down", "Départ", "Salida" },
	{ "recap_start_level", "level {}", "étage {}", "nivel {}" },
	{ "recap_kills", "Monsters slain", "Monstres tués", "Monstruos abatidos" },
	{ "recap_time", "Time", "Durée", "Duración" },
	{ "recap_items", "NEW ITEMS", "OBJETS TROUVÉS", "OBJETOS NUEVOS" },
	{ "recap_no_items", "None", "Aucun", "Ninguno" },
	{ "recap_more_items", "and {} more", "et {} de plus", "y {} más" },
	{ "recap_quests", "QUESTS", "QUÊTES", "MISIONES" },
	{ "recap_quest_done", "done", "terminée", "completada" },
	{ "recap_quest_active", "started", "commencée", "comenzada" },
	{ "recap_close", "A / ENTER / ESC: continue", "A / ENTRÉE / ÉCHAP : continuer", "A / INTRO / ESC: continuar" },
	{ "party", "PARTY {}/{}", "GROUPE {}/{}", "GRUPO {}/{}" },
	{ "nearby", "NEARBY - {}", "PROCHES - {}", "CERCA - {}" },
	{ "nobody", "NO ONE NEARBY", "PERSONNE ICI", "NADIE CERCA" },
	{ "more", "+ {}", "+ {}", "+ {}" },
	{ "invite", "INVITE TO PARTY", "INVITER AU GROUPE", "INVITAR AL GRUPO" },
	{ "whisper", "WHISPER", "CHUCHOTER", "SUSURRAR" },
	{ "inspect", "INSPECT", "INSPECTER", "INSPECCIONAR" },
	{ "close", "CLOSE", "FERMER", "CERRAR" },
	{ "kick", "REMOVE FROM PARTY", "EXCLURE", "EXPULSAR" },
	{ "promote", "MAKE LEADER", "NOMMER CHEF", "HACER LÍDER" },
	{ "leave", "LEAVE PARTY", "QUITTER LE GROUPE", "DEJAR EL GRUPO" },
	{ "mute", "MUTE", "MASQUER", "SILENCIAR" },
	{ "unmute", "UNMUTE", "DÉMASQUER", "MOSTRAR" },
	{ "report", "REPORT LAST MESSAGE", "SIGNALER SON MESSAGE", "DENUNCIAR MENSAJE" },
	{ "moved_away", "This player moved away.", "Ce joueur s'est éloigné.", "Este jugador se ha alejado." },
	{ "invites_you", "{} INVITES YOU:", "{} VOUS INVITE :", "{} TE INVITA:" },
	{ "invite_party", "PARTY {}/{}", "GROUPE {}/{}", "GRUPO {}/{}" },
	{ "accept", "ACCEPT", "ACCEPTER", "ACEPTAR" },
	{ "decline", "DECLINE", "REFUSER", "RECHAZAR" },
	{ "expires", "EXPIRES: {} S", "EXPIRATION : {} S", "CADUCA: {} S" },
	{ "hint_answer", "START+Y: ANSWER", "START+Y : RÉPONDRE", "START+Y: RESPONDER" },
	{ "tab_all", "ALL", "TOUS", "TODOS" },
	{ "tab_zone", "ZONE", "ZONE", "ZONA" },
	{ "tab_party", "PARTY", "GROUPE", "GRUPO" },
	{ "tab_private", "WHISPER", "PRIVÉ", "PRIVADO" },
	// Taverne v2 (11/12) : canal de la table ou le heros est assis (TABLE, BAR, AMIS), present seulement a une table.
	{ "tab_table", "TABLE", "TABLE", "MESA" },
	{ "tab_bar", "BAR", "BAR", "BARRA" },
	{ "tab_friends", "FRIENDS", "AMIS", "AMIGOS" },
	{ "not_at_table", "You are not seated at a table.", "Vous n'êtes assis à aucune table.", "No estás sentado a ninguna mesa." },
	{ "voice_off", "VOICE: OFF", "VOCAL : COUPÉ", "VOZ: APAGADA" },
	{ "voice_line", "VOICE: {} - {}", "VOCAL : {} - {}", "VOZ: {} - {}" },
	{ "voice_zone", "ZONE", "ZONE", "ZONA" },
	{ "voice_party", "PARTY", "GROUPE", "GRUPO" },
	{ "mic_on", "MIC ON", "MICRO OUVERT", "MICRO ABIERTO" },
	{ "mic_off", "MIC MUTED", "MICRO COUPÉ", "MICRO CERRADO" },
	{ "talk_hint", "ENTER: SEND   ESC: FOLD   TAB: CHANNEL", "ENTRÉE : ENVOYER   ÉCHAP : REPLIER   TAB : CANAL", "INTRO: ENVIAR   ESC: PLEGAR   TAB: CANAL" },
	{ "talk_zone", "ZONE: {} - {} HERE", "ZONE : {} - {} ICI", "ZONA: {} - {} AQUÍ" },
	{ "talk_party", "PARTY {}/{}", "GROUPE {}/{}", "GRUPO {}/{}" },
	{ "talk_noparty", "NO PARTY", "AUCUN GROUPE", "SIN GRUPO" },
	{ "talk_to", "TO {}", "À {}", "A {}" },
	{ "talk_noone", "CHOOSE SOMEONE (NEARBY)", "CHOISIR QUELQU'UN (PROCHES)", "ELIGE A ALGUIEN (CERCA)" },
	// PRIVE sans destinataire (11/12) : ni chuchotement recu, ni CHUCHOTER choisi dans le menu des proches.
	{ "private_noone", "No one to whisper to: choose WHISPER on a nearby player (START+Y).",
	    "Personne à qui écrire en privé : choisis CHUCHOTER sur un joueur proche (START+Y).",
	    "Nadie a quien susurrar: elige SUSURRAR en un jugador cercano (START+Y)." },
	{ "quick", "QUICK MESSAGES  (L/R: CHANNEL)", "MESSAGES RAPIDES  (L/R : CANAL)", "MENSAJES RÁPIDOS  (L/R: CANAL)" },
	// Messages rapides (liste du user, 10/12, dans cet ordre) : partent en texte, dans la langue de l'expediteur
	// (le contrat de chat_out ne porte que du texte).
	{ "q0", "Hello!", "Bonjour !", "¡Hola!" },
	{ "q1", "Looking for a group.", "Je cherche un groupe.", "Busco grupo." },
	{ "q2", "Can I join your group?", "Je peux rejoindre votre groupe ?", "¿Puedo unirme a vuestro grupo?" },
	{ "q3", "Is there a place left?", "Il reste une place ?", "¿Queda un sitio?" },
	{ "q4", "Shall we go?", "On part ?", "¿Nos vamos?" },
	{ "q5", "Ready!", "Prêt !", "¡Listo!" },
	{ "q6", "One moment.", "Un instant.", "Un momento." },
	{ "q7", "Wait for me!", "Attendez-moi !", "¡Esperadme!" },
	{ "q8", "I need help!", "Besoin d'aide !", "¡Necesito ayuda!" },
	{ "q9", "Well played!", "Bien joué !", "¡Bien jugado!" },
	{ "q10", "Thanks!", "Merci !", "¡Gracias!" },
	{ "q11", "I have to go, see you!", "Je dois y aller, à plus !", "Me tengo que ir, ¡hasta luego!" },
	// Bouton bulle et saisie dans le panneau (maquette « discussion integree », 10/12).
	{ "talk_hint_panel", "ENTER: SEND  ESC: FOLD", "ENTRÉE : ENVOYER  ÉCHAP : REPLIER", "INTRO: ENVIAR  ESC: PLEGAR" },
	{ "quick_selector", "MESSAGES", "MESSAGES", "MENSAJES" },
	{ "quick_list", "QUICK MESSAGES", "MESSAGES RAPIDES", "MENSAJES RÁPIDOS" },
	// (12/12) Listes deroulees dans le panneau, a la place du champ : leur aide.
	{ "talk_hint_quick", "ENTER: SEND  ESC: BACK", "ENTRÉE : ENVOYER  ÉCHAP : RETOUR", "INTRO: ENVIAR  ESC: VOLVER" },
	{ "talk_hint_channel", "ENTER: CHOOSE  ESC: BACK", "ENTRÉE : CHOISIR  ÉCHAP : RETOUR", "INTRO: ELEGIR  ESC: VOLVER" },
	// Tremain avant la profondeur de ses quetes (11/12, decision du user : comme Gillian) ; voix a venir
	// nelfeplay\voices\tremain_attente_9.wav et tremain_attente_11.wav (retro_village.cpp, TremainWait).
	{ "tremain_wait_caves", "Go deeper first, down to the caves. Then come back to me.",
	    "Descends d'abord plus bas, jusqu'aux cavernes. Reviens me voir ensuite.",
	    "Baja primero más hondo, hasta las cavernas. Luego vuelve a verme." },
	{ "tremain_wait_11", "Go deeper still, past the eleventh level. Then come back to me.",
	    "Descends plus bas encore, au-delà du onzième niveau. Reviens me voir ensuite.",
	    "Baja más hondo aún, más allá del undécimo nivel. Luego vuelve a verme." },
	// Gillian tant que le heros n'a pas le niveau de sa galerie (WoW : « ! » gris, la quete s'annonce sans s'ouvrir).
	{ "gillian_low", "Gillian: Come back when you are level {}. What lurks under the tavern is not for you yet.",
	    "Gillian : Reviens quand tu auras le niveau {}. Ce qui rôde sous la taverne n'est pas encore pour toi.",
	    "Gillian: Vuelve cuando tengas el nivel {}. Lo que acecha bajo la taberna aún no es para ti." },
	// Signaux des quetes (10/12) : reponses de Gillian (quete rendue, expedition en cours), ligne sous le nom au survol.
	// Les saluts a l'approche n'ont PAS de texte (user, 10/12) : seulement leur voix.
	{ "gillian_thanks", "Gillian: The whispers are gone. Thank you, from the bottom of my heart.",
	    "Gillian : Les murmures se sont tus. Merci, du fond du cœur.", "Gillian: Los susurros han cesado. Gracias, de todo corazón." },
	{ "hover_needs", "Needs help", "A besoin d'aide", "Necesita ayuda" },
	{ "hover_waits", "Awaits your return", "Attend ton retour", "Espera tu regreso" },
	{ "gillian_taken", "Gillian: The captains still whisper under the tavern ({}/10). Silence them, please.",
	    "Gillian : Les capitaines murmurent encore sous la taverne ({}/10). Fais-les taire, je t'en prie.",
	    "Gillian: Los capitanes aún susurran bajo la taberna ({}/10). Hazlos callar, por favor." },
	{ "social_hint", "START+Y: PARTY AND CHAT", "START+Y : GROUPE ET DISCUSSION", "START+Y: GRUPO Y CHAT" },
	{ "door", "DOOR: {}", "PORTE : {}", "PUERTA: {}" },
	{ "door_title", "DOOR:", "PORTE :", "PUERTA:" },
	{ "door_level", "LEVEL {} REQUIRED", "NIVEAU {} REQUIS", "NIVEL {} REQUERIDO" },
	{ "ready", "READY {}/{}", "PRÊTS {}/{}", "LISTOS {}/{}" },
	{ "go_in", "GO IN?", "ENTRER ?", "¿ENTRAR?" },
	{ "yes", "YES", "OUI", "SÍ" },
	{ "no", "NO", "NON", "NO" },
	{ "launch", "LAUNCH", "LANCER", "LANZAR" },
	{ "cancel", "CANCEL", "ANNULER", "CANCELAR" },
	{ "launching", "DEPARTING...", "DÉPART...", "SALIENDO..." },
	{ "blocked", "{}: LEVEL {}/{}", "{} : NIVEAU {}/{}", "{}: NIVEL {}/{}" },
	{ "door_proposed", "Door proposed to your party.", "Porte proposée au groupe.", "Puerta propuesta al grupo." },
	{ "leader_door", "Only the leader chooses the door.", "Seul le chef choisit la porte.", "Solo el líder elige la puerta." },
	{ "portal_1", "THE CATHEDRAL", "LA CATHÉDRALE", "LA CATEDRAL" },
	{ "portal_5", "THE CATACOMBS", "LES CATACOMBES", "LAS CATACUMBAS" },
	{ "portal_9", "THE CAVES", "LES CAVERNES", "LAS CUEVAS" },
	{ "portal_13", "HELL", "L'ENFER", "EL INFIERNO" },
	{ "gillian", "THE GALLERY", "LA GALERIE", "LA GALERÍA" },
	{ "fleshdoom", "FLESHDOOM'S LAIR", "LE REPAIRE DE FLESHDOOM", "LA GUARIDA DE FLESHDOOM" },
	{ "cellar", "THE CELLAR", "LE CELLIER", "LA BODEGA" },
	{ "group_choice", "PARTY CHOICE - FOR THIS EXPEDITION.", "CHOIX DU GROUPE - POUR CETTE EXPÉDITION.", "ELECCIÓN DEL GRUPO - PARA ESTA EXPEDICIÓN." },
	{ "own_choice", "YOUR CHOICE.", "CHOIX PERSONNEL.", "TU ELECCIÓN." },
	{ "votes", "{} VOTES", "{} VOIX", "{} VOTOS" },
	{ "vote1", "1 VOTE", "1 VOIX", "1 VOTO" },
	{ "answered", "{}/{} HAVE ANSWERED", "{}/{} ONT RÉPONDU", "{}/{} HAN RESPONDIDO" },
	{ "confirm", "CONFIRM CHOICE", "CONFIRMER LE CHOIX", "CONFIRMAR" },
	{ "leader_confirms", "Only the leader confirms.", "Seul le chef confirme.", "Solo el líder confirma." },
	{ "you_confirm", "Confirm your answer.", "Confirmez votre réponse.", "Confirma tu respuesta." },
	{ "leader_speaks", "The leader speaks for the party.", "Le chef parle pour le groupe.", "El líder habla por el grupo." },
	{ "choice_done", "Choice confirmed.", "Choix confirmé.", "Elección confirmada." },
	{ "vote_running", "PARTY VOTE: START+Y", "VOTE DU GROUPE : START+Y", "VOTO DEL GRUPO: START+Y" },
	{ "level_class", "LEVEL {} {}", "NIVEAU {} - {}", "NIVEL {} - {}" },
	{ "account", "ACCOUNT: {}", "COMPTE : {}", "CUENTA: {}" },
	{ "in_party", "IN YOUR PARTY", "DANS VOTRE GROUPE", "EN TU GRUPO" },
	{ "invite_sent", "Invitation sent to {}.", "Invitation envoyée à {}.", "Invitación enviada a {}." },
	{ "class0", "WARRIOR", "GUERRIER", "GUERRERO" },
	{ "class1", "ROGUE", "ROGUE", "PÍCARA" },
	{ "class2", "SORCERER", "SORCIER", "HECHICERO" },
	{ "class3", "MONK", "MOINE", "MONJE" },
	{ "class4", "BARD", "BARDE", "BARDO" },
	{ "class5", "BARBARIAN", "BARBARE", "BÁRBARO" },
	// (11/12, cible 204 du user) Habillage sans cadre au-dessus du jeu : lieu, groupe, proches (classe abregee, niveau).
	{ "nearby_dot", "NEARBY · {}", "PROCHES · {}", "CERCA · {}" },
	{ "cls0", "WAR", "GUE", "GUE" },
	{ "cls1", "ROG", "ARC", "PÍC" },
	{ "cls2", "SOR", "SOR", "HEC" },
	{ "cls3", "MNK", "MOI", "MON" },
	{ "cls4", "BRD", "BRD", "BRD" },
	{ "cls5", "BAR", "BAR", "BÁR" },
	{ "lvl_short", "L.{}", "N.{}", "N.{}" },
	{ "place_town", "Tristram", "Tristram", "Tristram" },
	{ "place_gallery", "Gillian's gallery", "La galerie de Gillian", "La galería de Gillian" },
	{ "place_crypt", "The crypt", "La crypte", "La cripta" },
	{ "tab_table", "TABLE", "TABLE", "MESA" },
	{ "tab_bar", "BAR", "BAR", "BARRA" },
	// (11/12) Journal de quetes facon WoW : liste par categorie, fiche, suivi a l'ecran (3 au plus).
	{ "jl_title", "QUEST LOG {}/{}", "JOURNAL DE QUÊTES {}/{}", "DIARIO DE MISIONES {}/{}" },
	{ "jl_cat0", "Story", "Histoire", "Historia" },
	{ "jl_cat1", "Quests", "Quêtes", "Misiones" },
	{ "jl_cat2", "Class", "Classe", "Clase" },
	{ "jl_cat3", "Daily", "Journalières", "Diarias" },
	{ "jl_cat4", "Events", "Événements", "Eventos" },
	{ "jl_cat5", "Completed", "Terminées", "Terminadas" },
	{ "jl_return", "to hand in", "à rendre", "a entregar" },
	{ "jl_done", "done", "terminée", "terminada" },
	{ "jl_hint", "A: OPEN   Y: TRACK   B: CLOSE", "A : FICHE   Y : SUIVRE   B : FERMER", "A: FICHA   Y: SEGUIR   B: CERRAR" },
	{ "jl_hint_sheet", "Y: TRACK   B: BACK", "Y : SUIVRE   B : RETOUR", "Y: SEGUIR   B: VOLVER" },
	{ "jl_given", "Given by {}, {}", "Donnée par {}, {}", "Dada por {}, {}" },
	{ "jl_given_short", "Given by {}", "Donnée par {}", "Dada por {}" },
	{ "jl_objectives", "OBJECTIVES", "OBJECTIFS", "OBJETIVOS" },
	{ "jl_reward", "REWARD", "RÉCOMPENSE", "RECOMPENSA" },
	{ "jl_gold", "{} gold", "{} pièces d'or", "{} de oro" },
	{ "jl_xp", "{} experience", "{} d'expérience", "{} de experiencia" },
	{ "jl_back_to", "Go back to {}", "Retourner voir {}", "Volver con {}" },
	{ "jl_tracked", "Tracked on screen.", "Suivie à l'écran.", "Seguida en pantalla." },
	{ "jl_track_full", "3 quests tracked at most.", "3 quêtes suivies au plus.", "3 misiones seguidas como máximo." },
	{ "jl_track", "TRACK", "SUIVRE", "SEGUIR" },
	{ "jl_untrack", "UNTRACK", "NE PLUS SUIVRE", "DEJAR DE SEGUIR" },
	{ "jl_back", "BACK", "RETOUR", "VOLVER" },
	{ "jl_kill_lazarus", "Slay Lazarus in the depths", "Tuer Lazarus dans les profondeurs", "Matar a Lázaro en las profundidades" },
	{ "jl_kill_fleshdoom", "Slay Fleshdoom", "Abattre Fleshdoom", "Abatir a Fleshdoom" },
	{ "jl_take_shadowfang", "Take back Shadowfang", "Reprendre Shadowfang", "Recuperar Shadowfang" },
	{ "jl_captains", "Skeleton captains silenced", "Capitaines squelettes réduits au silence", "Capitanes esqueleto silenciados" },
	{ "jl_lightforge", "Lightforge", "Lightforge", "Lightforge" },
	{ "jl_native", "A quest of the labyrinth.", "Une quête du labyrinthe.", "Una misión del laberinto." },
	// Journal du havre (etat du heros : player.ini et cles de la session).
	{ "q_lazarus", "Archbishop Lazarus", "L'archevêque Lazarus", "El arzobispo Lázaro" },
	{ "q_lazarus_go", "Tremain spoke of Lazarus, who led the people of Tristram into the labyrinth. Find him in the depths and slay him.",
	    "Tremain a parlé de Lazarus, qui a mené les gens de Tristram dans le labyrinthe. Trouvez-le dans les profondeurs et tuez-le.",
	    "Tremain habló de Lázaro, que llevó a la gente de Tristram al laberinto. Encuéntralo en las profundidades y mátalo." },
	{ "q_lazarus_back", "Lazarus is dead. Go back to Tremain in the cathedral.", "Lazarus est mort. Retournez voir Tremain à la cathédrale.",
	    "Lázaro ha muerto. Vuelve a ver a Tremain en la catedral." },
	{ "q_lazarus_done", "Lazarus is dead. Tremain gave you Lightforge.", "Lazarus est mort. Tremain vous a remis Lightforge.",
	    "Lázaro ha muerto. Tremain te entregó Lightforge." },
	{ "q_fleshdoom", "The Exorcism", "L'exorcisme", "El exorcismo" },
	{ "q_fleshdoom_go", "A survivor of Lazarus' band is possessed: Fleshdoom. Slay him and take back Shadowfang.",
	    "Un rescapé de la bande de Lazarus est possédé : Fleshdoom. Abattez-le et reprenez Shadowfang.",
	    "Un superviviente de la banda de Lázaro está poseído: Fleshdoom. Mátalo y recupera Shadowfang." },
	{ "q_fleshdoom_back", "Bring Shadowfang back to Tremain in the cathedral.", "Rapportez Shadowfang à Tremain, à la cathédrale.",
	    "Lleva Shadowfang a Tremain, en la catedral." },
	{ "q_fleshdoom_done", "Tremain has found peace.", "Tremain a trouvé la paix.", "Tremain ha encontrado la paz." },
	{ "q_gillian", "The Whispers Beneath the Haven", "Les murmures sous le Havre", "Los susurros bajo el Refugio" },
	{ "q_gillian_go", "Gillian hears whispers under the tavern. Go down through the gate of the cellar and silence the ten skeleton captains ({}/10).",
	    "Gillian entend des murmures sous la taverne. Descendez par la grille du cellier et faites taire les dix capitaines squelettes ({}/10).",
	    "Gillian oye susurros bajo la taberna. Baja por la reja de la bodega y silencia a los diez capitanes esqueleto ({}/10)." },
	{ "q_gillian_back", "The captains are silent. Go back to Gillian.", "Les capitaines se sont tus. Retournez voir Gillian.",
	    "Los capitanes callan. Vuelve con Gillian." },
	{ "q_gillian_done", "Gillian sleeps again.", "Gillian dort de nouveau.", "Gillian vuelve a dormir." },
	{ "q_done_header", "COMPLETED", "TERMINÉES", "TERMINADAS" },
	{ "q_none", "No quest yet.", "Aucune quête pour l'instant.", "Ninguna misión por ahora." },
	// Reponses de l'API (last_result, lignes systeme haven.*.result.*).
	{ "party_full", "The party is full.", "Le groupe est complet.", "El grupo está completo." },
	{ "not_leader", "Only the leader can do that.", "Seul le chef peut le faire.", "Solo el líder puede hacerlo." },
	{ "not_in_party", "No party.", "Pas de groupe.", "Sin grupo." },
	{ "unknown_hero", "This hero is unknown.", "Ce héros est inconnu.", "Héroe desconocido." },
	{ "not_nearby", "This hero is too far away.", "Ce héros est trop loin.", "Este héroe está demasiado lejos." },
	{ "already_in_party", "This hero is already in a party.", "Ce héros est déjà dans un groupe.", "Este héroe ya está en un grupo." },
	{ "level_too_low", "Level too low for this door.", "Niveau trop bas pour cette porte.", "Nivel demasiado bajo para esta puerta." },
	{ "offline", "This hero is offline.", "Ce héros n'est plus là.", "Este héroe no está conectado." },
	{ "expired", "The invitation has expired.", "L'invitation a expiré.", "La invitación ha caducado." },
	{ "refused", "The invitation was declined.", "L'invitation a été refusée.", "La invitación fue rechazada." },
	{ "rate_limited", "Too many messages: wait a moment.", "Trop de messages : patientez.", "Demasiados mensajes: espera." },
	{ "left_for_expedition", "You stay in the haven.", "Vous restez au havre.", "Te quedas en el refugio." },
	{ "not_ready", "Not everyone has answered.", "Tout le monde n'a pas répondu.", "No todos han respondido." },
	{ "kicked", "You were removed from the party.", "Vous avez été exclu du groupe.", "Te han expulsado del grupo." },
	{ "too_long", "Message too long.", "Message trop long.", "Mensaje demasiado largo." },
	{ "blocked_word", "Message refused.", "Message refusé.", "Mensaje rechazado." },
	{ "unknown_target", "No one by that name.", "Personne de ce nom.", "Nadie con ese nombre." },
	// (10/12) raisons que l'API et le site emettent aussi : memes formulations que le Data Pack (haven.party.result.*,
	// haven.chat.result.*) ; sans elles, la cle brute s'affichait.
	{ "door_unavailable", "This door is not open yet.", "Cette porte n'est pas encore ouverte.", "Esta puerta aún no está abierta." },
	{ "already_launched", "The expedition has already left.", "L'expédition est déjà partie.", "La expedición ya ha salido." },
	{ "not_enough_answers", "Not enough answers to confirm.", "Pas assez de réponses pour confirmer.", "No hay suficientes respuestas para confirmar." },
	{ "bad_members", "The party changed: choose again.", "Le groupe a changé : choisissez à nouveau.", "El grupo ha cambiado: elige de nuevo." },
	{ "unknown_invite", "This invitation has expired.", "Cette invitation a expiré.", "Esta invitación ha caducado." },
	{ "unknown_cmd", "Unknown command.", "Commande inconnue.", "Comando desconocido." },
	{ "only_masked", "This message cannot be sent.", "Ce message ne peut pas être envoyé.", "Este mensaje no se puede enviar." },
	{ "empty", "Nothing to send.", "Rien à envoyer.", "Nada que enviar." },
	{ "reported", "Message reported. Thank you.", "Message signalé. Merci.", "Mensaje denunciado. Gracias." },
	{ "unknown_message", "This message no longer exists.", "Ce message n'existe plus.", "Este mensaje ya no existe." },
	{ "not_member", "You are not in this party.", "Vous n'êtes pas dans ce groupe.", "No estás en este grupo." },
	{ "bad_request", "Request refused.", "Demande refusée.", "Solicitud rechazada." },
	// Porte refusee seul faute de niveau (arbitrage du 10/12, comme une instance de WoW).
	{ "level_needed", "You need level {} to go down.", "Il te faut le niveau {} pour descendre.", "Necesitas el nivel {} para bajar." },
	// Fleshdoom (lot 10b) : son cri a l'apparition (voix nelfeplay\voices\fleshdoom_01.wav), la crypte quand il est deja tombe.
	{ "fleshdoom_yell", "Fleshdoom: You came to pray. I came to feed.", "Fleshdoom : Tu es venu prier. Je suis venu me nourrir.",
	    "Fleshdoom: Viniste a rezar. Yo vine a alimentarme." },
	{ "crypt_silent", "The crypt is silent now.", "La crypte est silencieuse, maintenant.", "La cripta ya está en silencio." },
	// Libelles du vocal (label_key de chat_in.json, haven.chat.voice.*).
	{ "zone_live", "VOICE: ZONE, MIC ON", "VOCAL : ZONE, MICRO OUVERT", "VOZ: ZONA, MICRO ABIERTO" },
	{ "zone_muted", "VOICE: ZONE, MIC OFF", "VOCAL : ZONE, MICRO COUPÉ", "VOZ: ZONA, MICRO CERRADO" },
	{ "party_live", "VOICE: PARTY, MIC ON", "VOCAL : GROUPE, MICRO OUVERT", "VOZ: GRUPO, MICRO ABIERTO" },
	{ "party_muted", "VOICE: PARTY, MIC OFF", "VOCAL : GROUPE, MICRO COUPÉ", "VOZ: GRUPO, MICRO CERRADO" },
	// Groupe parti du havre a chaud (11/12) : menu du jeu de groupe et retour de chacun dans son havre.
	{ "live_menu_return", "Return to Haven", "Rentrer au havre", "Volver al refugio" },
	{ "live_menu_end_all", "End for everyone", "Fin pour tous", "Fin para todos" },
	{ "live_menu_cancel", "Cancel", "Annuler", "Cancelar" },
	{ "live_end_all_warning", "Returning will end the expedition for the whole party.", "Rentrer mettra fin à l'expédition de tout le groupe.",
	    "Volver terminará la expedición de todo el grupo." },
	{ "live_dead", "You fell. Wait for a resurrection, or return to the haven (ESC).", "Vous êtes tombé. Attendez d'être ranimé, ou rentrez au havre (ÉCHAP).",
	    "Has caído. Espera una resurrección, o vuelve al refugio (ESC)." },
	{ "live_back_menu", "You left the party. Back in the haven with your gains.", "Vous avez quitté le groupe. De retour au havre avec vos gains.",
	    "Has dejado el grupo. De vuelta al refugio con tus ganancias." },
	{ "live_back_end", "The expedition is over. Back in the haven with your gains.", "L'expédition est terminée. De retour au havre avec vos gains.",
	    "La expedición ha terminado. De vuelta al refugio con tus ganancias." },
	{ "live_back_ended", "The leader ended the expedition. Back in the haven with your gains.", "Le chef a mis fin à l'expédition. De retour au havre avec vos gains.",
	    "El líder terminó la expedición. De vuelta al refugio con tus ganancias." },
	{ "live_back_lost", "The leader no longer answers. Back in the haven with your gains.", "Le chef ne répond plus. De retour au havre avec vos gains.",
	    "El líder ya no responde. De vuelta al refugio con tus ganancias." },
};

int LanguageIndex()
{
	static int cached = -1;
	if (cached < 0) {
		const std::string_view code = GetLanguageCode();
		cached = code.starts_with("fr") ? 1 : code.starts_with("es") ? 2 : 0;
	}
	return cached;
}

std::string T(std::string_view key)
{
	for (const Text &text : Texts) {
		if (key == text.key) {
			const int language = LanguageIndex();
			return language == 1 ? text.fr : language == 2 ? text.es : text.en;
		}
	}
	return std::string(key);
}

template <typename... Args>
std::string Tf(std::string_view key, Args &&...args)
{
	return fmt::format(fmt::runtime(T(key)), std::forward<Args>(args)...);
}

// Une cle de l'API (haven.party.result.party_full, haven.door.portal_5...) : son dernier segment, traduit.
std::string KeyText(const std::string &key)
{
	const size_t dot = key.rfind('.');
	const std::string tail = dot == std::string::npos ? key : key.substr(dot + 1);
	const std::string text = T(tail);
	return text == tail && dot != std::string::npos ? key : text;
}

// Texte d'une definition de dialogue : anglais, francais, espagnol.
struct Words {
	const char *en;
	const char *fr;
	const char *es;
	std::string Get() const
	{
		const int language = LanguageIndex();
		return language == 1 ? fr : language == 2 ? es : en;
	}
};

// ---------------------------------------------------------------- dialogues a choix (definis dans le coeur)
struct ChoiceOption {
	const char *key;
	Words text;
	bool branch;              // false : question ou report, jamais remonte a l'API
	const Words *reply;       // question : reponse du personnage
};

constexpr Words GillianAskReply { "She always knocked three times on the cellar floor to call me. Only family knows it.",
	"Elle frappait toujours trois coups au plancher du cellier pour m'appeler. Seule la famille le sait.",
	"Siempre daba tres golpes en el suelo de la bodega para llamarme. Solo la familia lo sabe." };

struct ChoiceDef {
	const char *id;
	const char *quest;
	const char *speaker;
	Words line;
	std::vector<ChoiceOption> options;
};

const std::vector<ChoiceDef> &ChoiceDefs()
{
	static const std::vector<ChoiceDef> defs = {
		{ "gillian.approche", "gillian", "GILLIAN",
		    { "Three knocks would reassure my grandmother, but whatever prowls down there would hear them too.",
		        "Trois coups rassureraient ma grand-mère, mais ce qui rôde là-dessous les entendrait aussi.",
		        "Tres golpes tranquilizarían a mi abuela, pero lo que acecha ahí abajo también los oiría." },
		    {
		        { "quiet", { "We will move in silence.", "Nous avancerons sans bruit.", "Avanzaremos en silencio." }, true, nullptr },
		        { "answer", { "We will answer the three knocks.", "Nous répondrons aux trois coups.", "Responderemos a los tres golpes." }, true, nullptr },
		        { "ask", { "Why three knocks?", "Pourquoi trois coups ?", "¿Por qué tres golpes?" }, false, &GillianAskReply },
		        { "later", { "I'll be back.", "Je reviens.", "Volveré." }, false, nullptr },
		    } },
	};
	return defs;
}

const ChoiceDef *FindChoice(const std::string &id)
{
	for (const ChoiceDef &def : ChoiceDefs())
		if (id == def.id) return &def;
	return nullptr;
}

// ---------------------------------------------------------------- etat lu des fichiers
struct Member {
	std::string heroId, name;
	int heroClass = 0;
	int level = 0;
	bool leader = false, present = true, you = false;
	std::string place, ready;
};

struct Invite {
	std::string id, fromId, fromName, labelKey, labelArg;
	int fromClass = 0, partySize = 1, max = 4;
	int64_t expiresMs = 0;
};

struct Blocked {
	std::string heroId;
	int level = 0, required = 0;
};

struct Expedition {
	int rev = 0;
	std::string state, door, labelKey;
	int requiredLevel = 0, answered = 0, of = 0;
	std::map<std::string, std::string> answers;
	std::vector<Blocked> blocked;
	bool canConfirm = false;
};

struct Party {
	bool present = false;
	std::string id, you, leader;
	bool youLeader = false;
	int size = 0, max = 4;
	std::vector<Member> members;
};

struct VoteOption {
	std::string key;
	int votes = 0;
	bool mine = false;
};

struct Vote {
	bool present = false;
	int rev = 0;
	std::string id, quest, leading, state, confirmedOption;
	std::vector<VoteOption> options;
	int answered = 0, of = 0;
	bool youLeader = false;
};

struct ChatLine {
	std::string id, ch, fromId, fromName, toId, text;
	int64_t ts = 0;
	bool mine = false;
	bool local = false; // echo local en attente de l'API
	uint32_t shownAt = 0;
};

struct Inspect {
	std::string heroId, name, pseudo;
	int heroClass = 0, level = 0;
	bool inParty = false;
	uint32_t at = 0;
};

struct Watched {
	std::filesystem::file_time_type time {};
	uintmax_t size = 0;
};

enum class Section { Invite, Exped, Group, Near, Chat };
enum class Tab { All, Zone, Party, Private, Table };

struct CommandLog {
	const char *file;
	int seq = 0;
	std::vector<std::string> cmds; // objets JSON sans accolades finales deja fermes
};

struct UiState {
	bool started = false;
	std::filesystem::path root;
	uint32_t lastPoll = 0;
	std::map<std::string, Watched> watched;
	int partyRev = -1, voteRev = -1, chatRev = -1;
	bool partySeen = false;
	Party party;
	std::vector<Invite> invites;
	Expedition expedition;
	int lastResultSeq = -1;
	Vote vote;
	std::vector<ChatLine> chat;
	std::set<std::string> chatIds;
	std::string voiceChannel = "off", voiceMic = "off", voiceLabelKey;
	std::set<std::string> muted;
	Inspect inspect;
	std::set<std::string> declined;
	CommandLog partyCmds { "party_cmd.json" };
	CommandLog voteCmds { "vote_cmd.json" };
	CommandLog chatCmds { "chat_out.json" };

	// Proches : ordre stable, sortie a 14 cases (entree a 12) dehors.
	std::vector<std::string> nearOrder;

	// Mode social (manette ou O).
	bool social = false;
	Section section = Section::Near;
	int row = 0;
	bool menu = false;
	std::string menuTarget; // hero_id
	std::string menuName;
	int menuClass = 0, menuLevel = 0;
	bool menuIsMember = false;
	int menuRow = 0;
	bool targetGone = false;

	// Discussion.
	// Repliee par defaut (bandeau des messages recus seulement) ; ouverte par START tenu + B, par l'arrivee d'un
	// message d'un autre joueur, ou d'office avec un groupe ou quelqu'un de proche, tant que le joueur n'a pas choisi.
	bool chatShown = false;
	bool chatUserSet = false; // START tenu + B ou chuchotement : le choix du joueur prime
	bool chatByMessage = false;
	Tab tab = Tab::All;
	std::string privateTo, privateName; // destinataire du canal PRIVE
	std::string lastWhisperFrom, lastWhisperName;
	int unread = 0;
	int quickRow = 0;
	// Liste des messages rapides ouverte pendant la saisie (selecteur MESSAGES, fleche haut champ vide, manette).
	bool quickOpen = false;
	std::vector<std::pair<Rectangle, int>> quickRects; // lignes visibles de la liste (clic de la souris)
	// Liste des canaux du selecteur (12/12) : deroulee dans le panneau a la place du champ, comme les messages rapides.
	bool channelOpen = false;
	int channelRow = 0;
	std::vector<std::pair<Rectangle, int>> channelRects;
	std::vector<std::pair<Rectangle, int>> dialogRects; // lignes du dialogue a choix et CONFIRMER (clic de la souris)
	std::function<void()> dialogBack;                   // le menu d'ou le dialogue s'est ouvert (B y revient)
	uint32_t bubbleDownUntil = 0;                      // bouton bulle enfonce un instant apres le clic

	// Dialogue a choix.
	bool dialog = false;
	std::string dialogId;
	int dialogRow = 0;
	bool dialogLocalDone = false;   // seul : reponse choisie, en attente de confirmation
	std::string soloPick;
	const Words *reply = nullptr;   // reponse a une question
	std::string handledVote;        // vote deja applique (id + rev confirme)
	std::string laterVote;          // vote ferme par « Je reviens » (rouvrable)
	std::function<void(const std::string &, const std::string &)> onChoice;

	// Boutons de manette consommes a l'appui : le relachement l'est aussi.
	std::set<int> heldButtons;

	// Recapitulatif d'expedition (10/12) : ouvert, et venu de recap.json (renomme recap.seen.json a la fermeture).
	bool recapOpen = false;
	bool recapFromFile = false;
	RetroRecap recap;
	std::set<std::string> recapSeen;
};

UiState U;

constexpr int MaxNear = 3;
constexpr int PollMs = 250;
constexpr int MaxChat = 120;

int64_t EpochMs()
{
	return static_cast<int64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
	    std::chrono::system_clock::now().time_since_epoch())
	                                .count());
}

bool BoolOr(const JsonValue &object, const char *key, bool fallback)
{
	const JsonValue *value = object.Get(key);
	return value != nullptr && value->kind == JsonValue::Bool ? value->boolean : fallback;
}

int64_t Int64Or(const JsonValue &object, const char *key, int64_t fallback)
{
	const JsonValue *value = object.Get(key);
	return value != nullptr && value->kind == JsonValue::Number ? static_cast<int64_t>(value->number) : fallback;
}

int ClassOf(const std::string &text)
{
	static constexpr const char *Names[] = { "warrior", "rogue", "sorcerer", "monk", "bard", "barbarian" };
	for (int i = 0; i < 6; i++)
		if (text == Names[i]) return i;
	return 0;
}

std::string Upper(std::string text)
{
	for (char &c : text)
		if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
	return text;
}

// ---------------------------------------------------------------- fichiers
bool ReadSmall(const std::filesystem::path &path, std::string &out, size_t limit)
{
#ifdef _WIN32
	HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
	    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (file == INVALID_HANDLE_VALUE) return false;
	LARGE_INTEGER size {};
	if (!GetFileSizeEx(file, &size) || size.QuadPart < 0 || static_cast<uint64_t>(size.QuadPart) > limit) {
		CloseHandle(file);
		return false;
	}
	out.resize(static_cast<size_t>(size.QuadPart));
	DWORD read = 0;
	const bool ok = out.empty() || (::ReadFile(file, out.data(), static_cast<DWORD>(out.size()), &read, nullptr) && read == out.size());
	CloseHandle(file);
	return ok;
#else
	std::ifstream file(path, std::ios::binary);
	if (!file) return false;
	out.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
	return out.size() <= limit;
#endif
}

bool AtomicWrite(const std::filesystem::path &path, const std::string &text)
{
	try {
		const std::filesystem::path temporary = path.string() + ".tmp";
		{
			std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
			file.write(text.data(), static_cast<std::streamsize>(text.size()));
			if (!file) return false;
		}
#ifdef _WIN32
		return MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
#else
		std::filesystem::rename(temporary, path);
		return true;
#endif
	} catch (const std::exception &) {
		return false;
	}
}

// Lit un fichier s'il a change (date ou taille) ; false : absent, inchange ou illisible.
bool ReadIfChanged(const char *name, JsonValue &root, bool &gone)
{
	gone = false;
	std::error_code error;
	const auto path = U.root / name;
	const auto time = std::filesystem::last_write_time(path, error);
	if (error) {
		if (U.watched.count(name) != 0 && !std::filesystem::exists(path, error)) {
			U.watched.erase(name);
			gone = true;
		}
		return false;
	}
	const auto size = std::filesystem::file_size(path, error);
	if (error) return false;
	Watched &seen = U.watched[name];
	if (seen.time == time && seen.size == size) return false;
	std::string text;
	if (!ReadSmall(path, text, 256 * 1024)) return false;
	if (!JsonReader(text).Parse(root) || root.kind != JsonValue::Object) return false;
	seen.time = time;
	seen.size = size;
	return true;
}

void SendCommand(CommandLog &log, const std::string &fields)
{
	if (U.root.empty()) return;
	log.seq++;
	log.cmds.push_back("{\"seq\":" + std::to_string(log.seq) + ",\"t\":" + std::to_string(EpochMs()) + "," + fields + "}");
	if (log.cmds.size() > 16) log.cmds.erase(log.cmds.begin());
	std::string json = "{\"v\":1,\"t\":" + std::to_string(EpochMs()) + ",\"cmds\":[";
	for (size_t i = 0; i < log.cmds.size(); i++) {
		if (i > 0) json += ',';
		json += log.cmds[i];
	}
	json += "]}\n";
	AtomicWrite(U.root / log.file, json);
	RetroCoreLogInfo(std::string("Haven UI: ") + log.file + " " + fields);
}

std::string Field(const char *key, const std::string &value)
{
	return std::string("\"") + key + "\":" + party::JsonText(value);
}

void PartyCommand(const std::string &cmd, const std::string &extra = {})
{
	SendCommand(U.partyCmds, Field("cmd", cmd) + (extra.empty() ? "" : "," + extra));
}

void VoteCommand(const std::string &cmd, const std::string &extra)
{
	SendCommand(U.voteCmds, Field("cmd", cmd) + (extra.empty() ? "" : "," + extra));
}

void ChatCommand(const std::string &cmd, const std::string &extra)
{
	SendCommand(U.chatCmds, Field("cmd", cmd) + (extra.empty() ? "" : "," + extra));
}

// ---------------------------------------------------------------- discussion
// Un message systeme identique a un message systeme des 30 dernieres secondes ne s'empile pas (capture 193 du user,
// 11/12 : « CHOISIR QUELQU'UN (PROCHES) » trois fois) : l'ancien descend en bas du cadre, sans nouvel avis du jeu.
void AddSystemLine(const std::string &text)
{
	const int64_t now = EpochMs();
	for (auto it = U.chat.rbegin(); it != U.chat.rend(); ++it) {
		if (it->ch != "system" || it->text != text || now - it->ts > 30000) continue;
		ChatLine again = std::move(*it);
		U.chat.erase(std::next(it).base());
		again.ts = now;
		U.chat.push_back(std::move(again));
		return;
	}
	ChatLine line;
	line.id = "local_" + std::to_string(EpochMs()) + "_" + std::to_string(U.chat.size());
	line.ch = "system";
	line.text = text;
	line.ts = EpochMs();
	line.shownAt = SDL_GetTicks();
	U.chat.push_back(std::move(line));
	if (U.chat.size() > MaxChat) U.chat.erase(U.chat.begin());
	if (!U.chatShown) {
		EventPlrMsg(text, UiFlags::ColorWhitegold);
		U.unread++;
	}
	AddMessageToChatLog(text, nullptr, UiFlags::ColorWhitegold);
}

// Nom d'un heros connu (groupe, proches), sinon son identifiant.
std::string NameOf(const std::string &heroId);

// Taverne v2 : libelle du canal de la table du heros (TABLE, BAR, AMIS) ; TABLE par defaut.
std::string TableTabLabel()
{
	const std::string kind = RetroTaverneHeroChannelKind();
	return T(kind == "bar" ? "tab_bar" : (kind == "friends" ? "tab_friends" : "tab_table"));
}

UiFlags ChannelColor(const std::string &ch)
{
	if (ch == "party") return UiFlags::ColorBlue;
	if (ch == "private") return UiFlags::ColorOrange;
	if (ch == "table") return UiFlags::ColorYellow;
	if (ch == "system") return UiFlags::ColorGold;
	return UiFlags::ColorWhitegold;
}

std::string ChannelPrefix(const ChatLine &line)
{
	if (line.ch == "party") return "[" + T("tab_party") + "] ";
	if (line.ch == "private") {
		if (line.mine) return "[" + Tf("talk_to", line.toId.empty() ? U.privateName : NameOf(line.toId)) + "] ";
		return "[" + T("tab_private") + "] ";
	}
	if (line.ch == "system") return "";
	if (line.ch == "table") return "[" + TableTabLabel() + "] ";
	return "[" + T("tab_zone") + "] ";
}

void ReadChat()
{
	JsonValue root;
	bool gone = false;
	if (!ReadIfChanged("chat_in.json", root, gone)) return;
	const int rev = NumberOr(root, "rev", 0);
	if (rev != 0 && rev <= U.chatRev) return;
	U.chatRev = rev;
	if (const JsonValue *voice = root.Get("voice"); voice != nullptr && voice->kind == JsonValue::Object) {
		U.voiceChannel = TextOr(*voice, "channel");
		U.voiceMic = TextOr(*voice, "mic");
		U.voiceLabelKey = TextOr(*voice, "label_key");
	}
	U.muted.clear();
	if (const JsonValue *muted = root.Get("muted"); muted != nullptr && muted->kind == JsonValue::Array)
		for (const JsonValue &item : muted->items)
			if (item.kind == JsonValue::String) U.muted.insert(item.text);
	const JsonValue *messages = root.Get("messages");
	if (messages == nullptr || messages->kind != JsonValue::Array) return;
	for (const JsonValue &item : messages->items) {
		if (item.kind != JsonValue::Object) continue;
		ChatLine line;
		line.id = TextOr(item, "id");
		if (line.id.empty() || U.chatIds.count(line.id) != 0) continue;
		line.ch = TextOr(item, "ch");
		line.fromId = TextOr(item, "from_hero_id");
		line.fromName = party::SanitizeName(TextOr(item, "from_name"));
		line.toId = TextOr(item, "to_hero_id");
		line.text = TextOr(item, "text");
		if (line.text.size() > 200) line.text.resize(200);
		for (char &c : line.text)
			if (c == '\n' || c == '\r' || c == '\t') c = ' ';
		line.ts = Int64Or(item, "ts", EpochMs());
		line.mine = BoolOr(item, "mine", false);
		line.shownAt = SDL_GetTicks();
		if (line.ch == "system") line.text = KeyText(line.text);
		U.chatIds.insert(line.id);
		// Notre propre message revient de l'API : l'echo local s'efface.
		if (line.mine) {
			auto echo = std::find_if(U.chat.begin(), U.chat.end(), [&](const ChatLine &old) { return old.local && old.text == line.text; });
			if (echo != U.chat.end()) U.chat.erase(echo);
		}
		if (line.ch == "private" && !line.mine) {
			U.lastWhisperFrom = line.fromId;
			U.lastWhisperName = line.fromName;
			// Le dernier qui t'a chuchote devient le destinataire de PRIVE (11/12), comme un CHUCHOTER choisi apres lui.
			U.privateTo = line.fromId;
			U.privateName = line.fromName;
		}
		const bool hidden = U.muted.count(line.fromId) != 0;
		if (!hidden) {
			const std::string shown = (line.ch == "system" ? std::string() : ChannelPrefix(line) + line.fromName + " : ") + line.text;
			AddMessageToChatLog(shown, nullptr, ChannelColor(line.ch));
			if (!U.chatShown && !line.mine) {
				EventPlrMsg(shown, ChannelColor(line.ch));
				U.unread++;
			}
			if (!line.mine && line.ch != "system") U.chatByMessage = true;
		}
		U.chat.push_back(std::move(line));
	}
	std::stable_sort(U.chat.begin(), U.chat.end(), [](const ChatLine &a, const ChatLine &b) { return a.ts < b.ts; });
	while (U.chat.size() > MaxChat) {
		U.chatIds.erase(U.chat.front().id);
		U.chat.erase(U.chat.begin());
	}
}

// ---------------------------------------------------------------- groupe
void ReadParty()
{
	JsonValue root;
	bool gone = false;
	if (!ReadIfChanged("party.json", root, gone)) {
		if (gone) {
			U.party = {};
			U.invites.clear();
			U.expedition = {};
		}
		return;
	}
	const int rev = NumberOr(root, "rev", 0);
	if (rev != 0 && rev <= U.partyRev) return;
	U.partyRev = rev;
	U.partySeen = true;
	Party party;
	if (const JsonValue *p = root.Get("party"); p != nullptr && p->kind == JsonValue::Object) {
		party.present = true;
		party.id = TextOr(*p, "id");
		party.you = TextOr(*p, "you");
		party.leader = TextOr(*p, "leader");
		party.youLeader = BoolOr(*p, "you_leader", false);
		party.size = NumberOr(*p, "size", 0);
		party.max = NumberOr(*p, "max", 4);
		if (const JsonValue *members = p->Get("members"); members != nullptr && members->kind == JsonValue::Array) {
			for (const JsonValue &item : members->items) {
				if (item.kind != JsonValue::Object || party.members.size() >= 4) continue;
				Member member;
				member.heroId = TextOr(item, "hero_id");
				member.name = party::SanitizeName(TextOr(item, "name"));
				member.heroClass = ClassOf(TextOr(item, "class"));
				member.level = NumberOr(item, "level", 0);
				member.leader = BoolOr(item, "leader", false);
				member.present = BoolOr(item, "present", true);
				member.you = BoolOr(item, "you", false);
				member.place = TextOr(item, "place");
				member.ready = TextOr(item, "ready");
				party.members.push_back(std::move(member));
			}
		}
		if (party.size <= 0) party.size = static_cast<int>(party.members.size());
	}
	U.party = std::move(party);
	U.invites.clear();
	if (const JsonValue *invites = root.Get("invites"); invites != nullptr && invites->kind == JsonValue::Array) {
		for (const JsonValue &item : invites->items) {
			if (item.kind != JsonValue::Object || U.invites.size() >= 3) continue;
			Invite invite;
			invite.id = TextOr(item, "id");
			invite.fromId = TextOr(item, "from_hero_id");
			invite.fromName = party::SanitizeName(TextOr(item, "from_name"));
			invite.fromClass = ClassOf(TextOr(item, "from_class"));
			invite.partySize = NumberOr(item, "party_size", 1);
			invite.max = NumberOr(item, "max", 4);
			invite.labelKey = TextOr(item, "label_key");
			invite.labelArg = TextOr(item, "label_arg");
			invite.expiresMs = Int64Or(item, "expires_ms", EpochMs() + 30000);
			if (!invite.id.empty() && U.declined.count(invite.id) == 0) U.invites.push_back(std::move(invite));
		}
	}
	Expedition expedition;
	if (const JsonValue *e = root.Get("expedition"); e != nullptr && e->kind == JsonValue::Object) {
		expedition.rev = NumberOr(*e, "rev", 0);
		expedition.state = TextOr(*e, "state");
		expedition.door = TextOr(*e, "door");
		expedition.labelKey = TextOr(*e, "label_key");
		expedition.requiredLevel = NumberOr(*e, "required_level", 0);
		expedition.answered = NumberOr(*e, "answered", 0);
		expedition.of = NumberOr(*e, "of", 0);
		expedition.canConfirm = BoolOr(*e, "can_confirm", false);
		if (const JsonValue *answers = e->Get("answers"); answers != nullptr && answers->kind == JsonValue::Object)
			for (const auto &[hero, answer] : answers->fields)
				if (answer.kind == JsonValue::String) expedition.answers[hero] = answer.text;
		if (const JsonValue *blocked = e->Get("blocked"); blocked != nullptr && blocked->kind == JsonValue::Array)
			for (const JsonValue &item : blocked->items)
				if (item.kind == JsonValue::Object)
					expedition.blocked.push_back({ TextOr(item, "hero_id"), NumberOr(item, "level", 0), NumberOr(item, "required", 0) });
	}
	U.expedition = std::move(expedition);
	if (const JsonValue *result = root.Get("last_result"); result != nullptr && result->kind == JsonValue::Object) {
		const int seq = NumberOr(*result, "seq", -1);
		if (seq != U.lastResultSeq) {
			const bool first = U.lastResultSeq == -1 && seq > U.partyCmds.seq;
			U.lastResultSeq = seq;
			if (!first && !BoolOr(*result, "ok", true)) AddSystemLine(KeyText(TextOr(*result, "reason")));
		}
	}
}

void ReadInspect()
{
	JsonValue root;
	bool gone = false;
	if (!ReadIfChanged("inspect.json", root, gone)) return;
	Inspect inspect;
	inspect.heroId = TextOr(root, "hero_id");
	inspect.name = party::SanitizeName(TextOr(root, "name"));
	inspect.pseudo = TextOr(root, "pseudo");
	inspect.heroClass = ClassOf(TextOr(root, "class"));
	inspect.level = NumberOr(root, "level", 0);
	inspect.inParty = BoolOr(root, "in_party", false);
	inspect.at = SDL_GetTicks();
	if (!inspect.heroId.empty() && inspect.heroId == U.inspect.heroId) U.inspect = inspect;
}

void ReadVote()
{
	JsonValue root;
	bool gone = false;
	if (!ReadIfChanged("vote.json", root, gone)) {
		if (gone) U.vote = {};
		return;
	}
	const int rev = NumberOr(root, "rev", 0);
	if (rev != 0 && rev <= U.voteRev) return;
	U.voteRev = rev;
	Vote vote;
	if (const JsonValue *v = root.Get("vote"); v != nullptr && v->kind == JsonValue::Object) {
		vote.present = true;
		vote.rev = rev;
		vote.id = TextOr(*v, "id");
		vote.quest = TextOr(*v, "quest");
		vote.leading = TextOr(*v, "leading");
		vote.state = TextOr(*v, "state");
		vote.confirmedOption = TextOr(*v, "confirmed_option");
		vote.answered = NumberOr(*v, "answered", 0);
		vote.of = NumberOr(*v, "of", 0);
		vote.youLeader = BoolOr(*v, "you_leader", false);
		if (const JsonValue *options = v->Get("options"); options != nullptr && options->kind == JsonValue::Array)
			for (const JsonValue &item : options->items)
				if (item.kind == JsonValue::Object)
					vote.options.push_back({ TextOr(item, "key"), NumberOr(item, "votes", 0), BoolOr(item, "mine", false) });
	}
	U.vote = std::move(vote);
	if (!U.vote.present) return;
	const ChoiceDef *def = FindChoice(U.vote.id);
	if (def == nullptr) return;
	if (U.vote.state == "open" && !U.dialog && U.laterVote != U.vote.id) {
		// Meme scene chez tous : le dialogue s'ouvre quand le chef a ouvert le vote.
		U.dialog = true;
		U.dialogBack = nullptr;
		U.dialogId = U.vote.id;
		U.dialogRow = 0;
		U.reply = nullptr;
		U.social = false;
		U.menu = false;
	}
	if (U.vote.state == "confirmed") {
		const std::string done = U.vote.id + "#" + U.vote.confirmedOption;
		if (U.handledVote != done) {
			U.handledVote = done;
			if (U.dialog && U.dialogId == U.vote.id) U.dialog = false;
			InitDiabloMsg(T("choice_done"));
			RetroCoreLogInfo("Haven UI: choice " + U.vote.id + " = " + U.vote.confirmedOption + " (party).");
			if (U.onChoice) U.onChoice(U.vote.id, U.vote.confirmedOption);
		}
	}
	if (U.vote.state == "cancelled" && U.dialog && U.dialogId == U.vote.id) U.dialog = false;
}

// ---------------------------------------------------------------- proches
std::vector<RetroHavenGhostView> NearList()
{
	std::vector<RetroHavenGhostView> here = RetroHavenGhostsHere();
	// (12/12, agent maitre, cible 204) les membres du groupe ne figurent pas dans PROCHES : ils sont dans le cadre GROUPE.
	here.erase(std::remove_if(here.begin(), here.end(), [](const RetroHavenGhostView &g) {
		if (g.inGroup) return true;
		if (!U.party.present) return false;
		return std::any_of(U.party.members.begin(), U.party.members.end(), [&](const Member &m) { return m.heroId == g.id; });
	}), here.end());
	const bool outside = RetroHavenPlaceId() == "town";
	const Point hero = MyPlayer != nullptr ? Point { MyPlayer->position.tile.x, MyPlayer->position.tile.y } : Point { 0, 0 };
	std::vector<RetroHavenGhostView> kept;
	std::vector<std::string> order;
	for (const std::string &id : U.nearOrder) {
		auto found = std::find_if(here.begin(), here.end(), [&](const RetroHavenGhostView &g) { return g.id == id; });
		if (found == here.end()) continue;
		const int distance = std::max(std::abs(found->x - hero.x), std::abs(found->y - hero.y));
		if (outside && distance > 14) continue;
		kept.push_back(*found);
		order.push_back(id);
	}
	for (const RetroHavenGhostView &ghost : here) {
		if (std::find(order.begin(), order.end(), ghost.id) != order.end()) continue;
		const int distance = std::max(std::abs(ghost.x - hero.x), std::abs(ghost.y - hero.y));
		if (outside && distance > 12) continue;
		kept.push_back(ghost);
		order.push_back(ghost.id);
	}
	U.nearOrder = std::move(order);
	return kept;
}

// Les noms deja vus restent connus (un heros parti du lieu garde son nom dans la discussion).
std::map<std::string, std::string> KnownNames;

std::string NameOf(const std::string &heroId)
{
	for (const Member &member : U.party.members)
		if (member.heroId == heroId) return KnownNames[heroId] = member.name;
	for (const RetroHavenGhostView &ghost : RetroHavenGhostsHere())
		if (ghost.id == heroId) return KnownNames[heroId] = ghost.name;
	if (auto known = KnownNames.find(heroId); known != KnownNames.end()) return known->second;
	return heroId;
}

bool IsMember(const std::string &heroId)
{
	for (const Member &member : U.party.members)
		if (member.heroId == heroId) return true;
	return false;
}

// ---------------------------------------------------------------- dessin
constexpr int QuickCount = 12;  // messages rapides q0 a q11
constexpr int QuickVisible = 6; // lignes visibles du cadre (la liste defile)

// Geste du heros qui accompagne un message rapide (11/12, brief des heros §6) : Bonjour et « je dois y aller » = saluer,
// « On part ? » et « Je peux rejoindre » = faire signe, Un instant = main levee, Besoin d'aide = appel, Bien joue =
// applaudir, Merci = s'incliner. Debout seulement ; sans la feuille de sa classe et de son armure, rien.
void QuickGesture(int row)
{
	static constexpr const char *Gestes[QuickCount] = { "wave_hello", nullptr, "beckon", nullptr, "beckon", nullptr, "palm_stop", nullptr, "call_help", "clap", "bow", "wave_hello" };
	if (MyPlayer == nullptr || row < 0 || row >= QuickCount || Gestes[row] == nullptr) return;
	if (RetroAnimSociale(*MyPlayer, Gestes[row], false)) RetroCoreLogInfo(std::string("Haven UI: gesture ") + Gestes[row] + ".");
}
constexpr uint8_t GoldDark = PAL16_YELLOW + 10;
constexpr uint8_t GoldLight = PAL16_YELLOW + 3;

// Voile des cadres du havre (12/12, user sur la capture 215 du 1249f : un habitant derriere un fond noir « bizarre »,
// « l'effet de transparence n'est pas optimal ») : la table de demi-transparence du jeu, de jour, rend la MOITIE DE LA
// COULEUR DE NUIT de chaque indice (retro_ville_jour.cpp, choisie pour les tuiles) ; un habitant de jour est dessine par
// la table des personnages vers des indices 1-127 eclaires dont la couleur de nuit n'a rien a voir avec la sienne : sous
// le voile, il changeait de teinte. Ici chaque couleur AFFICHEE (logical_palette) s'assombrit vers la plus proche de sa
// fraction (0,5 un voile, 0,3 un cadre) parmi les couleurs affichees ; les tables suivent la palette (jour, nuit, autre
// niveau) et se refont quand elle change.
struct VeilTables {
	std::array<SDL_Color, 256> palette {};
	std::array<std::array<uint8_t, 256>, 2> lut {};
	bool ready = false;
};
VeilTables Veil;

const std::array<uint8_t, 256> &VeilLut(int level)
{
	bool same = Veil.ready;
	for (int i = 0; i < 256 && same; i++)
		same = Veil.palette[i].r == logical_palette[i].r && Veil.palette[i].g == logical_palette[i].g && Veil.palette[i].b == logical_palette[i].b;
	if (!same) {
		for (int i = 0; i < 256; i++) Veil.palette[i] = logical_palette[i];
		static constexpr float Fraction[2] = { 0.5F, 0.3F };
		for (int k = 0; k < 2; k++) {
			for (int i = 0; i < 256; i++) {
				const SDL_Color &c = Veil.palette[i];
				const float tr = c.r * Fraction[k], tg = c.g * Fraction[k], tb = c.b * Fraction[k];
				float best = 1e30F;
				uint8_t pick = 0;
				for (int j = 0; j < 256; j++) {
					const SDL_Color &d = Veil.palette[j];
					const float dr = d.r - tr, dg = d.g - tg, db = d.b - tb;
					const float e = 3.0F * dr * dr + 4.0F * dg * dg + 2.0F * db * db;
					if (e < best) {
						best = e;
						pick = static_cast<uint8_t>(j);
					}
				}
				Veil.lut[k][i] = pick;
			}
		}
		Veil.ready = true;
	}
	return Veil.lut[std::clamp(level, 0, 1)];
}

// level 0 : voile leger (moitie), 1 : fond d'un cadre (30 %).
void HavenVeil(const Surface &out, int x, int y, int w, int h, int level)
{
	const int x0 = std::max(0, x), y0 = std::max(0, y), x1 = std::min(out.w(), x + w), y1 = std::min(out.h(), y + h);
	if (x1 <= x0 || y1 <= y0) return;
	const std::array<uint8_t, 256> &lut = VeilLut(level);
	for (int py = y0; py < y1; py++) {
		uint8_t *pix = out.at(x0, py);
		for (int px = x0; px < x1; px++, pix++) *pix = lut[*pix];
	}
}

void Frame(const Surface &out, Rectangle rect, bool focused)
{
	if (rect.position.x < 0 || rect.position.y < 0 || rect.position.x + rect.size.width > out.w() || rect.position.y + rect.size.height > out.h()) return;
	HavenVeil(out, rect.position.x, rect.position.y, rect.size.width, rect.size.height, 1);
	const uint8_t color = focused ? GoldLight : GoldDark;
	const int x = rect.position.x, y = rect.position.y, w = rect.size.width, h = rect.size.height;
	DrawHorizontalLine(out, { x, y }, w, color);
	DrawHorizontalLine(out, { x, y + h - 1 }, w, color);
	DrawVerticalLine(out, { x, y }, h, color);
	DrawVerticalLine(out, { x + w - 1, y }, h, color);
}

// Texte trop long : coupe au dernier caractere entier qui tient, suivi de "..", jamais de chevauchement.
std::string Fit(const std::string &text, int width)
{
	if (GetLineWidth(text, GameFont12, 1) <= width) return text;
	std::string cut = text;
	while (!cut.empty()) {
		size_t end = cut.size() - 1;
		while (end > 0 && (static_cast<unsigned char>(cut[end]) & 0xC0) == 0x80) end--;
		cut.resize(end);
		while (!cut.empty() && cut.back() == ' ') cut.pop_back();
		if (GetLineWidth(cut + "..", GameFont12, 1) <= width) return cut + "..";
	}
	return cut;
}

void Line(const Surface &out, const std::string &text, Point at, int width, UiFlags flags)
{
	DrawString(out, Fit(text, width), Rectangle { at, Size { width, 12 } }, { .flags = flags, .spacing = 1 });
}

void Spinner(const Surface &out, Point at)
{
	if (pSPentSpn2Cels) ClxDraw(out, at + Displacement { 0, 11 }, (*pSPentSpn2Cels)[PentSpn2Spin()]);
}

void Button(const Surface &out, Rectangle rect, const std::string &text, bool focused, bool enabled)
{
	Frame(out, rect, focused);
	// Bouton impossible en rouge, comme un objet inutilisable de Diablo.
	const UiFlags color = !enabled ? UiFlags::ColorRed : focused ? UiFlags::ColorWhite : UiFlags::ColorGold;
	DrawString(out, Fit(text, rect.size.width - 4), Rectangle { rect.position + Displacement { 2, (rect.size.height - 12) / 2 }, Size { rect.size.width - 4, 12 } },
	    { .flags = color | UiFlags::AlignCenter, .spacing = 1 });
}

void Portrait(const Surface &out, Point at, int heroClass, int gfx)
{
	constexpr int Size = 22;
	Frame(out, Rectangle { at, devilution::Size { Size + 2, Size + 2 } }, false);
	if (!RetroHavenDrawPortrait(out, at + Displacement { 1, 1 }, Size, heroClass, gfx, 74)) {
		static constexpr const char *Letters[] = { "W", "R", "S", "M", "B", "B" };
		DrawString(out, Letters[std::clamp(heroClass, 0, 5)], Rectangle { at + Displacement { 1, 6 }, devilution::Size { Size, 12 } },
		    { .flags = UiFlags::ColorGold | UiFlags::AlignCenter });
	}
}

std::string DoorName(const std::string &door, const std::string &labelKey)
{
	const std::string named = T(door);
	if (named != door) return named;
	return labelKey.empty() ? Upper(door) : KeyText(labelKey);
}

// Lignes du menu d'un heros (proche ou membre).
enum class MenuItem { Invite, Whisper, Inspect, Kick, Promote, Leave, Mute, Report, Close };

std::vector<MenuItem> MenuItems()
{
	std::vector<MenuItem> items;
	const bool self = U.party.present && U.menuTarget == U.party.you;
	if (self) {
		items.push_back(MenuItem::Leave);
		items.push_back(MenuItem::Close);
		return items;
	}
	if (!U.menuIsMember) items.push_back(MenuItem::Invite);
	items.push_back(MenuItem::Whisper);
	items.push_back(MenuItem::Inspect);
	if (U.menuIsMember && U.party.youLeader) {
		items.push_back(MenuItem::Promote);
		items.push_back(MenuItem::Kick);
	}
	items.push_back(MenuItem::Mute);
	items.push_back(MenuItem::Report);
	items.push_back(MenuItem::Close);
	return items;
}

bool MenuEnabled(MenuItem item)
{
	switch (item) {
	case MenuItem::Invite:
		// Regles du contrat (5.1) : chef ou hors groupe, groupe non plein, heros encore proche.
		if (U.targetGone) return false;
		if (U.party.present && (!U.party.youLeader || U.party.size >= U.party.max)) return false;
		return true;
	case MenuItem::Inspect: return !U.targetGone;
	case MenuItem::Report: {
		for (const ChatLine &line : U.chat)
			if (line.fromId == U.menuTarget) return true;
		return false;
	}
	default: return true;
	}
}

std::string MenuLabel(MenuItem item)
{
	switch (item) {
	case MenuItem::Invite: return T("invite");
	case MenuItem::Whisper: return T("whisper");
	case MenuItem::Inspect: return T("inspect");
	case MenuItem::Kick: return T("kick");
	case MenuItem::Promote: return T("promote");
	case MenuItem::Leave: return T("leave");
	case MenuItem::Mute: return T(U.muted.count(U.menuTarget) != 0 ? "unmute" : "mute");
	case MenuItem::Report: return T("report");
	case MenuItem::Close: return T("close");
	}
	return {};
}

// Les sections que le mode social peut viser, dans l'ordre de la croix.
std::vector<Section> Sections()
{
	std::vector<Section> sections;
	if (!U.invites.empty()) sections.push_back(Section::Invite);
	if (U.party.present && U.expedition.state == "proposed") sections.push_back(Section::Exped);
	if (U.party.present) sections.push_back(Section::Group);
	// (11/12, retour du user) PROCHES n'existe a l'ecran que s'il y a du monde : sans personne, rien a viser.
	if (!NearList().empty()) sections.push_back(Section::Near);
	sections.push_back(Section::Chat);
	return sections;
}

bool Focused(Section section)
{
	return U.social && U.section == section;
}

// ---------------------------------------------------------------- petite police (11/12, cible 204 du user)
// Les minuscules de la police 12 de Diablo sont des petites capitales (le journal natif : « Les clients du fond ») : un
// texte mis en minuscules s'ecrit en petites capitales d'environ 7 pixels de haut, la petite police de la cible. Pose
// directement sur le jeu (aucun cadre, aucun fond), avec un contour noir d'un pixel (Outlined) pour rester lisible.
std::string Small(std::string_view text)
{
	std::string out;
	out.reserve(text.size());
	for (size_t i = 0; i < text.size(); i++) {
		const unsigned char c = static_cast<unsigned char>(text[i]);
		if (c >= 'A' && c <= 'Z') {
			out += static_cast<char>(c + 32);
		} else if ((c == 0xC3 || c == 0xC5) && i + 1 < text.size()) {
			const unsigned char d = static_cast<unsigned char>(text[i + 1]);
			out += static_cast<char>(c);
			if (c == 0xC3) out += static_cast<char>(d >= 0x80 && d <= 0x9E && d != 0x97 ? d + 0x20 : d); // À..Þ -> à..þ
			else out += static_cast<char>(d == 0x92 ? 0x93 : d);                                          // Œ -> œ
			i++;
		} else {
			out += static_cast<char>(c);
		}
	}
	return out;
}

constexpr int SmallPitch = 11; // une ligne de petite police

int SmallWidth(std::string_view text)
{
	return GetLineWidth(Small(text), GameFont12, 1);
}

void SmallLine(const Surface &out, std::string_view text, Point at, int width, UiFlags flags)
{
	DrawString(out, Fit(Small(text), width), Rectangle { at, Size { width, 12 } }, { .flags = flags | UiFlags::Outlined, .spacing = 1 });
}

// Curseur des listes sans cadre (cible 204 : « ✚ INVITER AU GROUPE ») : une petite croix doree de 5 x 5, ombre noire.
void CrossCursor(const Surface &out, Point at)
{
	for (int pass = 0; pass < 2; pass++) {
		const uint8_t color = pass == 0 ? 0 : GoldLight;
		const int d = pass == 0 ? 1 : 0;
		DrawHorizontalLine(out, at + Displacement { d, 2 + d }, 5, color);
		DrawVerticalLine(out, at + Displacement { 2 + d, d }, 5, color);
	}
}

// Nom du lieu en haut a gauche (cible 204 : « Taverne du Soleil Levant, étage »), police doree, sans cadre.
std::string PlaceName()
{
	if (!setlevel) return leveltype == DTYPE_TOWN ? T("place_town") : std::string();
	// Galerie et crypte comprises depuis le 12/12 (« Galerie sous le Havre », « Crypte de Fleshdoom », setmaps.cpp).
	if (IsNelfeInterior(setlvlnum)) return std::string(_(QuestLevelNames[setlvlnum]));
	return {};
}

int DrawPlaceName(const Surface &out)
{
	const std::string name = PlaceName();
	if (name.empty()) return 6;
	DrawString(out, Fit(name, 300), Rectangle { { 8, 5 }, Size { 300, 14 } }, { .flags = UiFlags::ColorGold | UiFlags::Outlined, .spacing = 1 });
	return 22;
}

// GROUPE n/4 sous le lieu, sans cadre : portraits et noms (cible 204).
constexpr int GroupPitch = 25;
int GroupTop = 22;

int DrawGroup(const Surface &out, int top)
{
	GroupTop = top;
	if (!U.party.present) return top;
	const bool exped = U.expedition.state == "proposed" || U.expedition.state == "launching";
	const int x = 8, w = 176;
	const int rows = static_cast<int>(U.party.members.size());
	const bool focusGroup = Focused(Section::Group) || Focused(Section::Exped);
	SmallLine(out, Tf("party", U.party.size, U.party.max), { x, top }, w, focusGroup ? UiFlags::ColorWhite : UiFlags::ColorGold);
	const int listTop = top + 13;
	for (int i = 0; i < rows; i++) {
		const Member &member = U.party.members[i];
		const int ry = listTop + i * GroupPitch;
		const bool focus = Focused(Section::Group) && U.row == i;
		Portrait(out, { x, ry }, member.heroClass, -1);
		UiFlags color = focus ? UiFlags::ColorWhite : member.leader ? UiFlags::ColorGold : UiFlags::ColorWhitegold;
		if (!member.present) color = UiFlags::ColorBlack;
		std::string line = member.name;
		if (exped) {
			auto answer = U.expedition.answers.find(member.heroId);
			const std::string a = answer != U.expedition.answers.end() ? answer->second : member.ready;
			line += a == "yes" ? "  " + T("yes") : a == "no" ? "  " + T("no") : "  ...";
		}
		if (focus) CrossCursor(out, { x + 28, ry + 9 });
		SmallLine(out, line, { x + (focus ? 36 : 30), ry + 7 }, w - 36, color);
	}
	int ey = listTop + rows * GroupPitch + 2;
	if (exped) {
		SmallLine(out, T("door_title") + " " + DoorName(U.expedition.door, U.expedition.labelKey), { x, ey }, w + 60, UiFlags::ColorGold);
		ey += SmallPitch;
		if (U.expedition.state == "launching")
			SmallLine(out, T("launching"), { x, ey }, w, UiFlags::ColorWhite);
		else
			SmallLine(out, Tf("door_level", U.expedition.requiredLevel), { x, ey }, w, UiFlags::ColorWhitegold);
		ey += SmallPitch;
		for (const Blocked &blocked : U.expedition.blocked) {
			SmallLine(out, Tf("blocked", NameOf(blocked.heroId), blocked.level, blocked.required), { x, ey }, w + 60, UiFlags::ColorRed);
			ey += SmallPitch;
		}
	}
	return ey;
}

// Bloc OUI / NON (membre) ou LANCER / ANNULER (chef) sous le cadre du groupe.
int DrawExpeditionPrompt(const Surface &out, int top)
{
	if (!U.party.present || U.expedition.state != "proposed") return top;
	const int x = 6, y = top + 4, w = 176, h = 40;
	Frame(out, Rectangle { { x, y }, { w, h } }, Focused(Section::Exped));
	const bool leader = U.party.youLeader;
	Line(out, leader ? Tf("ready", U.expedition.answered, U.expedition.of) : T("go_in"), { x, y + 4 }, w, UiFlags::ColorGold | UiFlags::AlignCenter);
	const bool f = Focused(Section::Exped);
	Button(out, Rectangle { { x + 6, y + 19 }, { 78, 16 } }, leader ? T("launch") : T("yes"), f && U.row == 0, !leader || U.expedition.canConfirm);
	Button(out, Rectangle { { x + 92, y + 19 }, { 78, 16 } }, leader ? T("cancel") : T("no"), f && U.row == 1, true);
	return y + h;
}

// PROCHES · n en haut a droite (cible 204) : une case encadree par proche (portrait, nom, classe abregee et niveau),
// le menu du proche a cote, a droite ; RIEN quand personne n'est proche (retour du user, capture 203 : plus de
// « PROCHES - 0 / PERSONNE ICI »).
constexpr int NearWidth = 94;
constexpr int MenuWidth = 124;
constexpr int NearPitch = 28;

int NearX(const Surface &out)
{
	return out.w() - 6 - MenuWidth - NearWidth + 8;
}

int DrawNear(const Surface &out, const std::vector<RetroHavenGhostView> &nearby)
{
	const int count = static_cast<int>(nearby.size());
	if (count == 0) return 0;
	const int w = NearWidth, x = NearX(out), y = 6;
	const bool expanded = Focused(Section::Near);
	const int rows = expanded ? count : std::min(count, MaxNear);
	SmallLine(out, Tf("nearby_dot", count), { x, y }, w + 40, expanded ? UiFlags::ColorWhite : UiFlags::ColorGold);
	for (int i = 0; i < rows; i++) {
		const RetroHavenGhostView &ghost = nearby[i];
		const int ry = y + 13 + i * NearPitch;
		const bool focus = Focused(Section::Near) && U.row == i;
		Frame(out, Rectangle { { x, ry }, { w, NearPitch - 2 } }, focus);
		Portrait(out, { x + 1, ry + 1 }, ghost.heroClass, ghost.gfx);
		UiFlags color = focus ? UiFlags::ColorWhite : ghost.inGroup ? UiFlags::ColorBlue : UiFlags::ColorWhitegold;
		if (U.muted.count(ghost.id) != 0) color = UiFlags::ColorBlack;
		SmallLine(out, ghost.name, { x + 28, ry + 3 }, w - 30, color);
		std::string sub = T("cls" + std::to_string(std::clamp(ghost.heroClass, 0, 5)));
		if (ghost.level > 0) sub += " " + Tf("lvl_short", ghost.level);
		SmallLine(out, sub, { x + 28, ry + 14 }, w - 30, ghost.invitesYou ? UiFlags::ColorRed : UiFlags::ColorGold);
	}
	int bottom = y + 13 + rows * NearPitch;
	if (!expanded && count > MaxNear) {
		SmallLine(out, Tf("more", count - MaxNear), { x, bottom }, w, UiFlags::ColorWhitegold | UiFlags::AlignRight);
		bottom += SmallPitch;
	}
	return bottom;
}

void DrawMenu(const Surface &out, int anchorY)
{
	if (!U.menu) return;
	const std::vector<MenuItem> items = MenuItems();
	const int w = MenuWidth;
	const int x = U.section == Section::Group ? 8 + 30 + 110 : NearX(out) + NearWidth - 6;
	const int extra = U.targetGone ? SmallPitch : 0;
	const int h = 6 + static_cast<int>(items.size()) * 12 + extra + 2;
	const int y = std::clamp(anchorY, 6, std::max(6, GetMainPanel().position.y - h - 6));
	Frame(out, Rectangle { { x, y }, { w, h } }, true);
	int ry = y + 4;
	if (U.targetGone) {
		SmallLine(out, T("moved_away"), { x + 4, ry }, w - 8, UiFlags::ColorRed);
		ry += SmallPitch;
	}
	for (size_t i = 0; i < items.size(); i++) {
		const bool focus = static_cast<int>(i) == U.menuRow;
		const bool enabled = MenuEnabled(items[i]);
		if (focus) CrossCursor(out, { x + 4, ry + 3 });
		SmallLine(out, MenuLabel(items[i]), { x + 12, ry }, w - 14, !enabled ? UiFlags::ColorRed : focus ? UiFlags::ColorWhite : UiFlags::ColorWhitegold);
		ry += 12;
	}
}

int DrawInvite(const Surface &out, int top)
{
	if (U.invites.empty()) return top;
	const Invite &invite = U.invites.front();
	const int w = 236, x = out.w() - 6 - w, y = top + 4, h = 72;
	Frame(out, Rectangle { { x, y }, { w, h } }, Focused(Section::Invite));
	Portrait(out, { x + 6, y + 6 }, invite.fromClass, -1);
	Line(out, Tf("invites_you", invite.fromName), { x + 34, y + 6 }, w - 38, UiFlags::ColorGold);
	std::string where = Tf("invite_party", invite.partySize, invite.max);
	if (!invite.labelArg.empty()) where += " - " + DoorName(invite.labelArg, {});
	Line(out, where, { x + 34, y + 18 }, w - 38, UiFlags::ColorGold);
	const bool f = Focused(Section::Invite);
	Button(out, Rectangle { { x + 30, y + 34 }, { 96, 16 } }, T("accept"), f && U.row == 0, true);
	Button(out, Rectangle { { x + 132, y + 34 }, { 96, 16 } }, T("decline"), f && U.row == 1, true);
	const int64_t left = std::max<int64_t>(0, (invite.expiresMs - EpochMs() + 999) / 1000);
	Line(out, Tf("expires", left), { x, y + 55 }, w, UiFlags::ColorGold | UiFlags::AlignCenter);
	if (!U.social) Line(out, T("hint_answer"), { x, y + h + 2 }, w, UiFlags::ColorWhitegold | UiFlags::AlignRight | UiFlags::Outlined);
	return y + h + (U.social ? 0 : 14);
}

void DrawInspect(const Surface &out, int top)
{
	if (U.inspect.heroId.empty() || SDL_GetTicks() - U.inspect.at > 10000) return;
	const int w = 160, x = out.w() - 6 - w, y = top + 4, h = 52;
	Frame(out, Rectangle { { x, y }, { w, h } }, false);
	Portrait(out, { x + 6, y + 6 }, U.inspect.heroClass, -1);
	Line(out, U.inspect.name, { x + 34, y + 6 }, w - 38, UiFlags::ColorGold);
	Line(out, Tf("level_class", U.inspect.level, T("class" + std::to_string(std::clamp(U.inspect.heroClass, 0, 5)))), { x + 34, y + 18 }, w - 38, UiFlags::ColorWhitegold);
	if (!U.inspect.pseudo.empty()) Line(out, Tf("account", U.inspect.pseudo), { x + 6, y + 34 }, w - 12, UiFlags::ColorWhitegold);
	else if (U.inspect.inParty) Line(out, T("in_party"), { x + 6, y + 34 }, w - 12, UiFlags::ColorBlue);
}

bool TabShows(Tab tab, const ChatLine &line)
{
	if (line.ch == "system") return true;
	switch (tab) {
	case Tab::All: return true;
	case Tab::Zone: return line.ch == "zone";
	case Tab::Party: return line.ch == "party";
	case Tab::Private: return line.ch == "private";
	case Tab::Table: return line.ch == "table";
	}
	return true;
}

// Le bouton « Niveau superieur » du jeu (DrawLevelUpIcon : texte a 62 pixels au-dessus du panneau, a gauche) : meme
// test que IsLevelUpButtonVisible de control.cpp (interne a ce fichier).
bool LevelUpShown()
{
	if (MyPlayer == nullptr || MyPlayer->_pStatPts == 0 || spselflag || chrflag) return false;
	if (ControlMode == ControlTypes::VirtualGamepad) return false;
	return stextflag == TalkID::None && !IsStashOpen;
}

// Cadre de la discussion (maquette du user, ecran 01, 11/12) : fond sombre a demi transparent (la scene se devine
// derriere), bord fin dore.
void ChatFrame(const Surface &out, Rectangle rect, bool focused)
{
	if (rect.position.x < 0 || rect.position.y < 0 || rect.position.x + rect.size.width > out.w() || rect.position.y + rect.size.height > out.h()) return;
	HavenVeil(out, rect.position.x, rect.position.y, rect.size.width, rect.size.height, 0);
	const uint8_t color = focused ? GoldLight : GoldDark;
	const int x = rect.position.x, y = rect.position.y, w = rect.size.width, h = rect.size.height;
	DrawHorizontalLine(out, { x + 1, y }, w - 2, color);
	DrawHorizontalLine(out, { x + 1, y + h - 1 }, w - 2, color);
	DrawVerticalLine(out, { x, y + 1 }, h - 2, color);
	DrawVerticalLine(out, { x + w - 1, y + 1 }, h - 2, color);
}

// La ligne de l'evenement du village (12/12, user sur le 1249f : « l'interface du clocher avec le timer et les objectifs
// etait beaucoup trop grosse, cela masquait tout le haut de l'ecran ; en bas, au-dessus de l'interface, sur une seule
// ligne ») : les parties de RetroEventsBanner (titre a la couleur de son genre, vaches, temps, presence) separees par
// « · », en petite police avec contour noir comme les messages, sur un leger voile, centree juste au-dessus du panneau
// (au-dessus de la liste des messages rapides quand elle est ouverte), titre raccourci avec « .. » si la ligne ne tient
// pas. Les messages de la discussion et la ligne du vote montent au-dessus d'elle : aucun chevauchement (les listes de
// la saisie se deroulent dans le panneau depuis le 1249g).
std::vector<RetroEventBannerPart> Banner; // parties de l'image en cours (vide : pas d'evenement)
int BannerTop = 0;                        // haut du texte de la ligne dans la vue

void LayEventBanner()
{
	Banner = RetroEventsBanner();
	// Au-dessus du haut des orbes (13 px au-dessus du panneau, DrawFlaskUpper de control.cpp) : au 1er essai la ligne
	// etait dessous et l'orbe bleue cachait les chiffres de la presence (banc 1249g).
	BannerTop = GetMainPanel().position.y - 13 - 3 - 12;
}

void DrawEventBanner(const Surface &out, bool leftBusy, bool rightBusy)
{
	if (Banner.empty()) return;
	// Un panneau natif ouvert d'un cote (personnage, quetes / inventaire, sorts) : la ligne se centre sur l'autre moitie.
	const int half = out.w() / 2;
	const int regionX = leftBusy && !rightBusy ? half : 0;
	const int regionW = leftBusy != rightBusy ? out.w() - half : out.w();
	const std::string sep = Small(" \xC2\xB7 ");
	const int sepW = GetLineWidth(sep, GameFont12, 1);
	std::vector<std::string> texts;
	std::vector<int> widths;
	int total = 0;
	for (const RetroEventBannerPart &part : Banner) {
		texts.push_back(Small(part.text));
		widths.push_back(GetLineWidth(texts.back(), GameFont12, 1));
		total += widths.back();
	}
	total += sepW * static_cast<int>(texts.size() - 1);
	const int avail = regionW - 24;
	if (total > avail) { // le titre d'abord, puis chaque partie a la place qui reste
		const int others = total - widths[0];
		texts[0] = Fit(texts[0], std::max(24, avail - others));
		total -= widths[0];
		widths[0] = GetLineWidth(texts[0], GameFont12, 1);
		total += widths[0];
	}
	const int y = BannerTop;
	if (y < 0 || y + 13 > out.h()) return;
	int cx = regionX + std::max(0, (regionW - std::min(total, avail)) / 2);
	const int veilX = std::max(0, cx - 6), veilW = std::min(out.w() - veilX, std::min(total, avail) + 12);
	HavenVeil(out, veilX, y, veilW, 13, 0);
	const int right = regionX + regionW - 12;
	for (size_t i = 0; i < texts.size() && cx < right; i++) {
		if (i > 0) {
			DrawString(out, sep, Rectangle { { cx, y }, Size { sepW + 2, 12 } }, { .flags = UiFlags::ColorGold | UiFlags::Outlined, .spacing = 1 });
			cx += sepW;
		}
		const std::string text = cx + widths[i] > right ? Fit(texts[i], right - cx) : texts[i];
		DrawString(out, text, Rectangle { { cx, y }, Size { right - cx + 2, 12 } }, { .flags = Banner[i].color | UiFlags::Outlined, .spacing = 1 });
		cx += GetLineWidth(text, GameFont12, 1);
	}
}

// Messages en bas a gauche (cible 204 du user, 11/12) : AUCUN cadre ni fond, le texte pose sur le jeu avec un contour
// noir, petite police, un message par ligne quand il tient (sinon la suite a la ligne, sous le texte) ; l'etiquette du
// canal en couleur ([ZONE] doree, [GROUPE] orangee, [PRIVE] bleue, [TABLE] et [BAR] jaunes), puis « NOM : texte » en clair.
constexpr int ChatLines = 6;
constexpr int ChatWidth = 400;

UiFlags LabelColor(const std::string &ch)
{
	if (ch == "party") return UiFlags::ColorOrange;
	if (ch == "private") return UiFlags::ColorBlue;
	if (ch == "table" || ch == "bar") return UiFlags::ColorYellow;
	return UiFlags::ColorGold;
}

void DrawChat(const Surface &out)
{
	const bool typing = talkflag;
	if (!U.chatShown && !typing && !Focused(Section::Chat)) return;
	const int x = 8;
	// Messages rapides du mode social (START + Y) : leur propre cadre au-dessus des messages.
	const bool quick = Focused(Section::Chat) && !typing;
	U.quickRects.clear();
	struct Row {
		std::string label, body;
		UiFlags labelColor, bodyColor;
		int indent;
	};
	std::vector<Row> rows; // de la plus recente (en bas) a la plus ancienne
	for (auto it = U.chat.rbegin(); it != U.chat.rend() && rows.size() < static_cast<size_t>(ChatLines); ++it) {
		const ChatLine &line = *it;
		if (!TabShows(U.tab, line) || U.muted.count(line.fromId) != 0) continue;
		std::string label = line.ch == "system" ? std::string() : ChannelPrefix(line);
		if (line.ch == "table") label = "[" + T("tab_table") + "] ";
		if (line.ch == "bar") label = "[" + T("tab_bar") + "] ";
		const std::string body = line.ch == "system" ? line.text : Upper(line.fromName.empty() ? NameOf(line.fromId) : line.fromName) + " : " + line.text;
		const int labelW = label.empty() ? 0 : SmallWidth(label);
		const std::string wrap = WordWrapString(Small(body), ChatWidth - labelW, GameFont12, 1);
		std::vector<std::string> parts;
		size_t start = 0;
		while (start <= wrap.size()) {
			size_t end = wrap.find('\n', start);
			if (end == std::string::npos) end = wrap.size();
			parts.push_back(wrap.substr(start, end - start));
			start = end + 1;
		}
		// Un message entier ou rien (sauf le plus recent, coupe par le haut s'il est plus long que la place).
		if (!rows.empty() && rows.size() + parts.size() > static_cast<size_t>(ChatLines)) break;
		const UiFlags bodyColor = line.ch == "system" ? UiFlags::ColorWhitegold : UiFlags::ColorWhite;
		for (size_t k = parts.size(); k-- > 0 && rows.size() < static_cast<size_t>(ChatLines);)
			rows.push_back({ k == 0 ? label : std::string(), parts[k], LabelColor(line.ch), bodyColor, labelW });
	}
	// Au-dessus du panneau ; au-dessus du bouton « Niveau superieur » du jeu tant qu'il est la (capture 187 du user).
	int bottom = GetMainPanel().position.y - (LevelUpShown() ? 64 : 8);
	if (!Banner.empty()) bottom = std::min(bottom, BannerTop - 3); // au-dessus de la ligne de l'evenement (12/12)
	int ly = bottom - static_cast<int>(rows.size()) * SmallPitch;
	const int messagesTop = ly;
	for (auto it = rows.rbegin(); it != rows.rend(); ++it) {
		if (!it->label.empty())
			DrawString(out, Small(it->label), Rectangle { { x, ly }, Size { it->indent + 4, 12 } }, { .flags = it->labelColor | UiFlags::Outlined, .spacing = 1 });
		DrawString(out, it->body, Rectangle { { x + it->indent, ly }, Size { ChatWidth - it->indent + 4, 12 } }, { .flags = it->bodyColor | UiFlags::Outlined, .spacing = 1 });
		ly += SmallPitch;
	}
	if (quick) {
		const int w = 300, h = 4 + 14 + QuickVisible * 12 + 6;
		const int y = std::max(4, messagesTop - 6 - h);
		Frame(out, Rectangle { { x - 2, y }, { w, h } }, true);
		SmallLine(out, T("quick"), { x + 4, y + 4 }, w - 12, UiFlags::ColorGold);
		const int quickAt = U.row;
		// 12 messages, 6 visibles : la liste defile avec la ligne choisie.
		const int first = std::clamp(quickAt - (QuickVisible - 1), 0, QuickCount - QuickVisible);
		if (first > 0) Line(out, "^", { x + w - 16, y + 4 }, 10, UiFlags::ColorGold);
		int qy = y + 18;
		for (int i = first; i < first + QuickVisible; i++) {
			const bool focus = quickAt == i;
			if (focus) CrossCursor(out, { x + 2, qy + 3 });
			SmallLine(out, T("q" + std::to_string(i)), { x + 12, qy }, w - 20, focus ? UiFlags::ColorWhite : UiFlags::ColorWhitegold);
			U.quickRects.emplace_back(Rectangle { { x, qy }, Size { w - 4, 12 } }, i);
			qy += 12;
		}
		if (first + QuickVisible < QuickCount) Line(out, "v", { x + w - 16, qy - 12 }, 10, UiFlags::ColorGold);
	}
}

Rectangle QuickSelectorRect();

// Bouton bulle de la discussion (maquette « discussion integree » du user, 10/12) : DANS le panneau natif, en bas a
// droite de la zone de description, juste a gauche de l'orbe bleue ; toujours visible au havre (repliee ou depliee,
// seul ou non), cliquable a la souris, compteur des messages non lus ; START tenu + B reste le raccourci manette.
// 1112e : un peu plus grande (32 x 24, cadre dore double comme les boutons du panneau), au coin bas droit de la zone.
Rectangle ChatBubbleRect()
{
	const Point panel = GetMainPanel().position;
	return Rectangle { panel + Displacement { 425, 98 }, Size { 38, 20 } }; // loge et plaque du bouton INV, 11/12
}

std::string CurrentChannel();

// Destinataire du canal PRIVE : le dernier joueur qui t'a chuchote, ou celui choisi par CHUCHOTER dans le menu des
// proches, le plus recent des deux (U.privateTo suit l'un et l'autre) ; vide s'il n'y en a pas.
const std::string &PrivateTarget()
{
	return U.privateTo.empty() ? U.lastWhisperFrom : U.privateTo;
}

std::string PrivateTargetName()
{
	const std::string &name = U.privateTo.empty() ? U.lastWhisperName : U.privateName;
	return name.empty() ? NameOf(PrivateTarget()) : name;
}

// Libelle du selecteur : le canal ; en prive, le destinataire (« A ELORA »), seul endroit ou il se lit en saisie.
std::string SelectorLabel()
{
	// 11/12 (decision du user) : quatre valeurs, TOUS, ZONE, GROUPE, PRIVE ; c'est aussi le filtre du cadre des messages.
	// TOUS affiche tout et envoie dans la zone (comme WoW) ; en prive, le destinataire (« A ELORA ») s'il est connu.
	static constexpr const char *Keys[] = { "tab_all", "tab_zone", "tab_party", "tab_private" };
	if (U.tab == Tab::Private && !PrivateTarget().empty()) return Upper(Tf("talk_to", PrivateTargetName()));
	if (U.tab == Tab::Table) return TableTabLabel();
	return T(Keys[static_cast<int>(U.tab)]);
}

// Saisie (12/12, user sur le 1249f, capture 213 : « l'interface de message rapide [doit etre] integree dans l'interface
// du bas ; on voit l'ancienne interface derriere ») : elle occupe EXACTEMENT la zone centrale du panneau natif entre les
// orbes, comme la saisie du multijoueur de Diablo : les selecteurs dans la loge de la ceinture (interieur 205-436 x 5-33,
// mesure au banc), le champ, les listes et l'aide dans la boite d'info (interieur 170-475 x 40-109, coins hauts
// arrondis : 191 a 457 en haut, toute la largeur des 68).
constexpr int BeltX = 205, BeltY = 5, BeltW = 232, BeltH = 29;

Rectangle ChannelSelectorRect()
{
	const Point panel = GetMainPanel().position;
	const int quickWidth = GetLineWidth(T("quick_selector"), GameFont12, 1) + 28;
	const int room = BeltW - 10 - 8 - quickWidth;
	const int width = std::clamp(GetLineWidth(SelectorLabel(), GameFont12, 1) + 28, std::min(84, room), std::max(84, room));
	return Rectangle { panel + Displacement { BeltX + 5, BeltY + 5 }, Size { width, 18 } };
}

// Selecteur MESSAGES a droite du canal (10/12, retour du user : les messages rapides ne se voyaient pas) : il deroule la
// liste des 12 messages DANS le panneau, a la place du champ (12/12).
Rectangle QuickSelectorRect()
{
	const Rectangle channel = ChannelSelectorRect();
	const int width = GetLineWidth(T("quick_selector"), GameFont12, 1) + 28;
	return Rectangle { channel.position + Displacement { channel.size.width + 8, 0 }, Size { width, 18 } };
}

void DrawSelector(const Surface &out, Rectangle rect, const std::string &label, bool on)
{
	Frame(out, rect, true);
	Line(out, label, rect.position + Displacement { 6, 3 }, rect.size.width - 22, on ? UiFlags::ColorWhite : UiFlags::ColorWhitegold);
	// Fleche vers le bas (la police de Diablo n'a pas de triangle).
	for (int r = 0; r < 4; r++)
		DrawHorizontalLine(out, rect.position + Displacement { rect.size.width - 15 + r, 7 + r }, 7 - 2 * r, GoldLight);
}

Rectangle TalkFieldRect()
{
	const Point panel = GetMainPanel().position;
	return Rectangle { panel + Displacement { 189, 48 }, Size { 270, 44 } };
}

// Pierre des boutons du panneau (PERSO, QUETES...) en plus petit (10/12, retour du user : « vraiment comme les autres
// boutons ») : le bouton vierge de DevilutionX (data\panel8buc.clx, 63 x 19, et enfonce data\panel8bucp.clx), ses
// 17 colonnes de gauche puis ses 17 de droite, biseau dore compris ; lus des donnees du jeu, aucun pixel livre.
std::optional<OwnedSurface> BubbleStone[2];
bool BubbleStoneTried = false;

void LoadBubbleStone()
{
	if (BubbleStoneTried) return;
	BubbleStoneTried = true;
	const char *const files[2] = { "data\\panel8buc.clx", "data\\panel8bucp.clx" };
	for (int k = 0; k < 2; k++) {
		OptionalOwnedClxSpriteList sprites = LoadOptionalClx(files[k]);
		if (!sprites) continue;
		// la pierre du bouton INV : image 1 de panel8buc (texture des boutons impairs), image 4 de panel8bucp (une par
		// bouton, INV est le 5e : PanBtnPos[4], LoadMainPanel)
		const uint32_t frame = std::min<uint32_t>(k == 0 ? 1 : 4, ClxSpriteList(*sprites).numSprites() - 1);
		const ClxSprite sprite = (*sprites)[frame];
		BubbleStone[k].emplace(sprite.width(), sprite.height());
		RenderClxSprite(*BubbleStone[k], sprite, { 0, 0 });
	}
}

// Etat du micro (capture 193 du user, 11/12) : la BOUCHE du bouton de discussion du panneau multijoueur de Diablo
// (ctrlpan\p8but2, image 0, 33 x 32 ; les levres et leur fond clair seulement, 22 x 16 a partir de 5, 10), lue des
// donnees du jeu. Bouche seule = micro ouvert ; croix rouge = micro coupe ou vocal arrete. Simple indicateur : le
// micro se bascule par HOTKEY + Y (l'API, 1.9.225), le coeur n'a pas de commande pour lui. Survolee, elle ne dit rien
// (12/12, user sur le 1249f : « Vocal : Ze... » etait coupe, « ne mets rien »).
std::optional<OwnedSurface> MouthStone;
bool MouthStoneTried = false;
constexpr SDL_Rect MouthCrop { 5, 10, 22, 16 };

// 11/12 (agent maitre) : la bouche prend la place du bouton de discussion natif du multijoueur (PanBtnPos[6] =
// { 87, 91, 33, 32 }, ClxDraw en (87, 122) comme DrawCtrlBtns), image entiere 0 de ctrlpan\p8but2.
Rectangle VoiceMouthRect()
{
	const Point panel = GetMainPanel().position;
	return Rectangle { panel + Displacement { 87, 90 }, Size { 33, 32 } };
}

void DrawVoiceMouth(const Surface &out)
{
	const Rectangle rect = VoiceMouthRect();
	if (rect.position.x < 3 || rect.position.y < 3 || rect.position.y + rect.size.height + 3 > out.h()) return;
	if (!MouthStoneTried) {
		MouthStoneTried = true;
		try {
			const OwnedClxSpriteList sprites = LoadCel("ctrlpan\\p8but2", 33);
			const ClxSprite sprite = sprites[0];
			MouthStone.emplace(sprite.width(), sprite.height());
			RenderClxSprite(*MouthStone, sprite, { 0, 0 });
		} catch (const std::exception &e) {
			RetroCoreLogInfo(std::string("Haven UI: no mouth button: ") + e.what());
		}
	}
	const int x = rect.position.x, y = rect.position.y;
	if (MouthStone)
		out.BlitFrom(*MouthStone, SDL_Rect { 0, 0, std::min(MouthStone->w(), rect.size.width), std::min(MouthStone->h(), rect.size.height) }, { x, y });
	else
		FillRect(out, x, y, rect.size.width, rect.size.height, 0);
	// 12/12 (user sur le 1249f : « la bouche a un contour de trop ») : l'image 0 de p8but2 porte deja l'entourage des
	// boutons du panneau (biseau dore, filet sombre, loge ; mesure au banc : memes couleurs que le cadre d'INV), aucun
	// liseré ajoute autour.
	const bool open = U.voiceChannel != "off" && !U.voiceChannel.empty() && U.voiceMic == "on";
	if (!open) {
		// Croix rouge de 2 pixels, ombre noire d'un pixel (comme le texte des boutons).
		const int x0 = x + MouthCrop.x + 3, y0 = y + MouthCrop.y + 1, n = MouthCrop.h - 3;
		for (int pass = 0; pass < 2; pass++) {
			const uint8_t color = pass == 0 ? 0 : PAL16_RED + 2;
			const int d = pass == 0 ? 1 : 0;
			for (int i = 0; i < n; i++) {
				const int dx = i * (MouthCrop.w - 8) / (n - 1);
				FillRect(out, x0 + dx + d, y0 + i + d, 2, 1, color);
				FillRect(out, x0 + (MouthCrop.w - 8) - dx + d, y0 + i + d, 2, 1, color);
			}
		}
	}
}

// La teinte gravee des lettres des boutons du panneau, rangee par rangee (11/12, capture 197 du user : la bulle doit etre
// gravee comme INV et SORTS) : la colonne la plus pleine d'un « I » dessine en ColorButtonface (ou ColorButtonpushed)
// donne la couleur de chaque rangee, du haut au bas de la lettre ; lue une fois par etat.
struct EngraveRamp {
	std::vector<uint8_t> rows;
	bool tried = false;
};
EngraveRamp Engrave[2];

const std::vector<uint8_t> &EngraveColors(bool pushed)
{
	EngraveRamp &ramp = Engrave[pushed ? 1 : 0];
	if (ramp.tried) return ramp.rows;
	ramp.tried = true;
	OwnedSurface glyph(24, 24);
	FillRect(glyph, 0, 0, 24, 24, 0);
	DrawString(glyph, "I", Rectangle { { 2, 2 }, Size { 20, 20 } }, { .flags = pushed ? UiFlags::ColorButtonpushed : UiFlags::ColorButtonface });
	int best = -1, bestCount = 0;
	for (int cx = 0; cx < 24; cx++) {
		int count = 0;
		for (int cy = 0; cy < 24; cy++) count += glyph[{ cx, cy }] != 0 ? 1 : 0;
		if (count > bestCount) bestCount = count, best = cx;
	}
	if (best >= 0)
		for (int cy = 0; cy < 24; cy++)
			if (glyph[{ best, cy }] != 0) ramp.rows.push_back(glyph[{ best, cy }]);
	return ramp.rows;
}

// Teinte unique de la gravure (12/12) : la couleur la plus frequente de la rampe du « I » (le corps de la lettre, pas son
// contour), la plus claire a egalite ; sans rampe, un gris (or si la discussion est ouverte).
uint8_t EngraveTint(bool pushed, bool open)
{
	const std::vector<uint8_t> &ramp = EngraveColors(pushed);
	if (ramp.empty()) return open ? PAL16_YELLOW + 1 : PAL16_GRAY + 3;
	std::array<int, 256> count {};
	for (uint8_t c : ramp) count[c]++;
	uint8_t best = ramp[ramp.size() / 2];
	for (int c = 0; c < 256; c++) {
		if (count[c] < count[best]) continue;
		if (count[c] > count[best]) { best = static_cast<uint8_t>(c); continue; }
		const SDL_Color &a = logical_palette[c], &b = logical_palette[best];
		if (a.r + a.g + a.b > b.r + b.g + b.b) best = static_cast<uint8_t>(c);
	}
	static bool logged[2] = {};
	if (!logged[pushed ? 1 : 0]) {
		logged[pushed ? 1 : 0] = true;
		std::string list;
		for (uint8_t c : ramp) list += std::to_string(c) + " ";
		RetroCoreLogInfo("Haven UI: bubble engraving " + std::string(pushed ? "pushed" : "face") + " ramp " + list + "-> " + std::to_string(best) + ".");
	}
	return best;
}

// Le bouton de discussion comme les boutons du panneau (11/12, capture 197 : « encore trop different ») : la loge et la
// plaque de pierre du bouton INV telles que le panneau les a dessinees (pBtmBuff, 71 x 20, ses 19 colonnes de gauche
// puis ses 19 de droite : les lettres sont au milieu), la crasse sous l'icone (data\dirtybuc.clx, comme sous les
// lettres), la bulle gravee aux couleurs des lettres avec leur ombre noire ; enfoncee, la plaque enfoncee du jeu
// (data\panel8bucp.clx) et les couleurs enfoncees, l'icone descend de 2 pixels comme le texte.
OptionalOwnedClxSpriteList ButtonGrime[2];
bool ButtonGrimeTried = false;

void DrawChatBubble(const Surface &out)
{
	DrawVoiceMouth(out);
	const Rectangle rect = ChatBubbleRect();
	if (rect.position.x < 0 || rect.position.y < 0 || rect.position.y + rect.size.height > out.h()) return;
	const int x = rect.position.x, y = rect.position.y, w = rect.size.width, h = rect.size.height;
	const bool open = U.chatShown || talkflag;
	const bool down = SDL_GetTicks() < U.bubbleDownUntil;
	// 12/12 (user sur le 1249f : « le contour ne correspond pas aux contours des autres boutons ») : le bouton INV est copie
	// AVEC son entourage tel que le panneau l'a dessine (3 pixels autour : biseau dore clair en haut et a gauche, sombre en
	// bas et a droite, ombre dessous), au lieu d'un liseré uniforme aux couleurs du seul bord gauche.
	constexpr int InvX = 560, InvY = 9 + 16, BoxW = 71, Ring = 3; // le bouton INV dans pBtmBuff (PanBtnPos[4], DrawCtrlBtns)
	const int half = w / 2;
	if (pBtmBuff && InvY >= Ring && pBtmBuff->w() >= InvX + BoxW + Ring && pBtmBuff->h() >= InvY + h + Ring && x >= Ring && y >= Ring
	    && x + w + Ring <= out.w() && y + h + Ring <= out.h()) {
		out.BlitFrom(*pBtmBuff, SDL_Rect { InvX - Ring, InvY - Ring, half + Ring, h + 2 * Ring }, { x - Ring, y - Ring });
		out.BlitFrom(*pBtmBuff, SDL_Rect { InvX + BoxW - (w - half), InvY - Ring, w - half + Ring, h + 2 * Ring }, { x + half, y - Ring });
	} else {
		FillRect(out, x, y, w, h, 0);
	}
	LoadBubbleStone();
	const int plateW = w - 8, plateH = h - 1; // la plaque dans la loge : 4 pixels de loge de chaque cote, 1 en haut
	if (down && BubbleStone[1] && BubbleStone[1]->w() >= plateW && BubbleStone[1]->h() >= plateH) {
		const OwnedSurface &stone = *BubbleStone[1];
		out.BlitFrom(stone, SDL_Rect { 0, 0, plateW / 2, plateH }, { x + 4, y + 1 });
		out.BlitFrom(stone, SDL_Rect { stone.w() - (plateW - plateW / 2), 0, plateW - plateW / 2, plateH }, { x + 4 + plateW / 2, y + 1 });
	}
	const int bw = 16, bh = 12, bx = x + (w - bw) / 2, by = y + 4 + (down ? 2 : 0);
	if (!ButtonGrimeTried) {
		ButtonGrimeTried = true;
		ButtonGrime[0] = LoadOptionalClx("data\\dirtybuc.clx");
		ButtonGrime[1] = LoadOptionalClx("data\\dirtybucp.clx");
	}
	const OptionalOwnedClxSpriteList &grime = ButtonGrime[down ? 1 : 0];
	if (grime && ClxSpriteList(*grime).numSprites() > 0) // la crasse sous les lettres, coupee a la largeur de l'icone (DrawButtonOnPanel : plaque + 7, enfoncee + 9)
		RenderClxSprite(out.subregion(bx, y + 1 + (down ? 9 : 7), bw, h - 1 - (down ? 9 : 7)), (*grime)[std::min<uint32_t>(1, ClxSpriteList(*grime).numSprites() - 1)], { 0, 0 });
	// La bulle : rangee par rangee (r = 0 a 11), ses points creuses ; ombre noire 1 pixel plus bas, puis la gravure D'UNE
	// SEULE teinte (12/12, user sur le 1249f : « le haut de l'icone a l'air d'une autre couleur » : les premieres rangees de
	// la rampe du « I » sont son contour brun) : la couleur la plus frequente de la rampe, le corps des lettres.
	auto inside = [&](int c, int r) {
		if (r == 0 || r == 8) return c >= 1 && c < bw - 1;
		if (r >= 1 && r <= 7) return !(r >= 3 && r <= 4 && c >= 3 && c < 15 && (c - 3) % 4 < 2);
		if (r == 9) return c >= 3 && c < 6;
		if (r == 10) return c >= 3 && c < 5;
		if (r == 11) return c == 3;
		return false;
	};
	const uint8_t tint = EngraveTint(down, open);
	for (int pass = 0; pass < 2; pass++)
		for (int r = 0; r < bh; r++)
			for (int c = 0; c < bw; c++) {
				if (!inside(c, r)) continue;
				const int px = bx + c, py = by + r + (pass == 0 ? 1 : 0);
				if (px < 0 || py < 0 || px >= out.w() || py >= out.h()) continue;
				out[{ px, py }] = pass == 1 ? tint : 0;
			}
	// Non lus (discussion repliee) : un petit compteur rouge sur l'angle haut gauche du bouton.
	if (!open && U.unread > 0) {
		const std::string count = std::to_string(std::min(U.unread, 99));
		const int cw = count.size() > 1 ? 15 : 10;
		FillRect(out, x - cw + 4, y - 4, cw, 11, 0);
		DrawString(out, count, Rectangle { { x - cw + 4, y - 4 }, Size { cw, 11 } }, { .flags = UiFlags::ColorRed | UiFlags::AlignCenter | UiFlags::FontSize12 });
	}
}

// ---------------------------------------------------------------- dialogue a choix
bool PartyVote()
{
	return U.party.present && U.party.size >= 2;
}

std::vector<const ChoiceOption *> DialogRows(const ChoiceDef &def)
{
	std::vector<const ChoiceOption *> rows;
	for (const ChoiceOption &option : def.options) rows.push_back(&option);
	return rows;
}

bool CanConfirm()
{
	if (!PartyVote()) return !U.soloPick.empty();
	if (!U.vote.present || U.vote.id != U.dialogId || U.vote.state != "open" || !U.vote.youLeader) return false;
	if (U.vote.answered * 2 < U.vote.of) return false;
	for (const VoteOption &option : U.vote.options)
		if (option.mine || option.key == U.vote.leading) return true;
	return false;
}

void DrawDialog(const Surface &out)
{
	if (!U.dialog) return;
	const ChoiceDef *def = FindChoice(U.dialogId);
	if (def == nullptr) return;
	const int x = 30, y = 20, w = 580;
	const bool group = PartyVote();
	const auto rows = DialogRows(*def);
	U.dialogRects.clear();
	const std::string quote = std::string("\xC2\xAB ") + (U.reply != nullptr ? U.reply->Get() : def->line.Get()) + " \xC2\xBB";
	const std::string wrap = WordWrapString(quote, w - 60, GameFont12, 1);
	const int quoteLines = static_cast<int>(std::count(wrap.begin(), wrap.end(), '\n')) + 1;
	const int h = 14 + 14 + quoteLines * 13 + 10 + 14 + static_cast<int>(rows.size()) * 16 + 12 + 24;
	Frame(out, Rectangle { { x, y }, { w, h } }, true);
	int cy = y + 6;
	// Nom du personnage entre deux filets.
	const int nameWidth = GetLineWidth(def->speaker, GameFont12, 2) + 20;
	DrawHorizontalLine(out, { x + w / 2 - nameWidth / 2 - 70, cy + 6 }, 66, GoldDark);
	DrawHorizontalLine(out, { x + w / 2 + nameWidth / 2 + 4, cy + 6 }, 66, GoldDark);
	DrawString(out, def->speaker, Rectangle { { x, cy }, { w, 12 } }, { .flags = UiFlags::ColorGold | UiFlags::AlignCenter, .spacing = 2 });
	cy += 16;
	DrawString(out, wrap, Rectangle { { x + 30, cy }, { w - 60, quoteLines * 13 } }, { .flags = UiFlags::ColorWhite | UiFlags::AlignCenter, .spacing = 1, .lineHeight = 13 });
	cy += quoteLines * 13 + 6;
	DrawHorizontalLine(out, { x + 20, cy }, w - 40, GoldDark);
	cy += 4;
	Line(out, T(group ? "group_choice" : "own_choice"), { x, cy }, w, UiFlags::ColorGold | UiFlags::AlignCenter);
	cy += 16;
	for (size_t i = 0; i < rows.size(); i++) {
		const ChoiceOption &option = *rows[i];
		const bool focus = static_cast<int>(i) == U.dialogRow;
		bool chosen = false;
		int votes = -1;
		if (group && U.vote.present && U.vote.id == U.dialogId) {
			for (const VoteOption &v : U.vote.options)
				if (v.key == option.key) {
					votes = v.votes;
					chosen = v.mine;
				}
		} else if (!group) {
			chosen = U.soloPick == option.key;
		}
		if (focus) Spinner(out, { x + 26, cy - 1 });
		U.dialogRects.emplace_back(Rectangle { { x + 20, cy - 2 }, { w - 40, 16 } }, static_cast<int>(i));
		Line(out, option.text.Get(), { x + 44, cy }, w - 160, focus || chosen ? UiFlags::ColorWhite : UiFlags::ColorGold);
		if (chosen) // l'option retenue reste soulignee quand le curseur passe sur CONFIRMER
			DrawHorizontalLine(out, { x + 44, cy + 12 }, std::min(GetLineWidth(option.text.Get(), GameFont12, 1), w - 160), GoldLight);
		if (option.branch && votes > 0)
			Line(out, votes == 1 ? T("vote1") : Tf("votes", votes), { x + w - 130, cy }, 100, UiFlags::ColorWhitegold | UiFlags::AlignRight);
		cy += 16;
	}
	cy += 4;
	DrawHorizontalLine(out, { x + 20, cy }, w - 40, GoldDark);
	cy += 5;
	if (group && U.vote.present) Line(out, Tf("answered", U.vote.answered, U.vote.of), { x + 20, cy + 3 }, 160, UiFlags::ColorGold);
	const bool leader = !group || (U.vote.present ? U.vote.youLeader : U.party.youLeader);
	const bool confirmFocus = U.dialogRow == static_cast<int>(rows.size());
	if (leader) {
		U.dialogRects.emplace_back(Rectangle { { x + w / 2 - 95, cy }, { 190, 17 } }, static_cast<int>(rows.size()));
		Button(out, Rectangle { { x + w / 2 - 95, cy }, { 190, 17 } }, T("confirm"), confirmFocus, CanConfirm());
	} else {
		Line(out, T("leader_confirms"), { x + w / 2 - 120, cy + 3 }, 240, UiFlags::ColorWhitegold | UiFlags::AlignCenter);
	}
}

// Compteurs discrets pendant un dialogue (CDC 7.1 : les panneaux sociaux se replient).
void DrawCounters(const Surface &out)
{
	std::string text;
	if (U.party.present) text += Tf("party", U.party.size, U.party.max);
	if (!U.invites.empty()) text += (text.empty() ? "" : "   ") + Tf("invites_you", U.invites.front().fromName);
	if (U.unread > 0) text += (text.empty() ? "" : "   ") + std::string("... ") + std::to_string(U.unread);
	if (!text.empty()) Line(out, text, { 6, 4 }, out.w() - 12, UiFlags::ColorGold | UiFlags::Outlined);
}

// ---------------------------------------------------------------- actions
void OpenMenu(const std::string &heroId, const std::string &name, int heroClass, int level, bool member)
{
	U.menu = true;
	U.menuTarget = heroId;
	U.menuName = name;
	U.menuClass = heroClass;
	U.menuLevel = level;
	U.menuIsMember = member;
	U.menuRow = 0;
	U.targetGone = false;
}

void StartWhisper(const std::string &heroId, const std::string &name)
{
	U.privateTo = heroId;
	U.privateName = name;
	U.tab = Tab::Private;
	U.chatShown = true;
	U.chatUserSet = true;
	U.social = false;
	U.menu = false;
	if (!talkflag) control_type_message();
}

void RunMenuItem(MenuItem item)
{
	if (!MenuEnabled(item)) return;
	switch (item) {
	case MenuItem::Invite:
		PartyCommand("invite", Field("hero_id", U.menuTarget));
		InitDiabloMsg(Tf("invite_sent", U.menuName));
		U.menu = false;
		break;
	case MenuItem::Whisper:
		StartWhisper(U.menuTarget, U.menuName);
		break;
	case MenuItem::Inspect:
		PartyCommand("inspect", Field("hero_id", U.menuTarget));
		U.inspect = {};
		U.inspect.heroId = U.menuTarget;
		U.inspect.name = U.menuName;
		U.inspect.heroClass = U.menuClass;
		U.inspect.level = U.menuLevel;
		U.inspect.inParty = U.menuIsMember;
		U.inspect.at = SDL_GetTicks();
		U.menu = false;
		break;
	case MenuItem::Kick:
		PartyCommand("kick", Field("hero_id", U.menuTarget));
		U.menu = false;
		break;
	case MenuItem::Promote:
		PartyCommand("promote", Field("hero_id", U.menuTarget));
		U.menu = false;
		break;
	case MenuItem::Leave:
		PartyCommand("leave");
		U.menu = false;
		break;
	case MenuItem::Mute:
		if (U.muted.count(U.menuTarget) != 0) {
			U.muted.erase(U.menuTarget);
			ChatCommand("unmute", Field("hero_id", U.menuTarget));
		} else {
			U.muted.insert(U.menuTarget);
			ChatCommand("mute", Field("hero_id", U.menuTarget));
		}
		U.menu = false;
		break;
	case MenuItem::Report:
		for (auto it = U.chat.rbegin(); it != U.chat.rend(); ++it)
			if (it->fromId == U.menuTarget && !it->local) {
				ChatCommand("report", Field("id", it->id) + "," + Field("reason", "other"));
				break;
			}
		U.menu = false;
		break;
	case MenuItem::Close:
		U.menu = false;
		break;
	}
}

void AnswerInvite(bool accept)
{
	if (U.invites.empty()) return;
	const Invite invite = U.invites.front();
	PartyCommand(accept ? "accept" : "decline", Field("id", invite.id));
	U.declined.insert(invite.id);
	U.invites.erase(U.invites.begin());
	U.row = 0;
}

void SendSay(const std::string &ch, const std::string &text, const std::string &to)
{
	if (text.empty()) return;
	std::string extra = Field("ch", ch) + "," + Field("text", text);
	if (ch == "private") extra += "," + Field("to", to);
	ChatCommand("say", extra);
	ChatLine echo;
	echo.id = "echo_" + std::to_string(U.chatCmds.seq);
	echo.ch = ch;
	echo.fromName = MyPlayer != nullptr ? party::SanitizeName(MyPlayer->_pName) : std::string();
	echo.toId = to;
	if (!to.empty()) NameOf(to); // retenu tant que le heros est encore la
	echo.text = text;
	echo.ts = EpochMs();
	echo.mine = true;
	echo.local = true;
	echo.shownAt = SDL_GetTicks();
	U.chat.push_back(std::move(echo));
	if (U.chat.size() > MaxChat) U.chat.erase(U.chat.begin());
}

std::string CurrentChannel()
{
	switch (U.tab) {
	case Tab::Party: return "party";
	case Tab::Private: return "private";
	case Tab::Table: return "table";
	default: return "zone";
	}
}

void SendToCurrent(const std::string &text)
{
	const std::string ch = CurrentChannel();
	if (ch == "private" && PrivateTarget().empty()) {
		AddSystemLine(T("private_noone"));
		return;
	}
	if (ch == "party" && !U.party.present) {
		AddSystemLine(T("not_in_party"));
		return;
	}
	if (ch == "table" && RetroTaverneHeroChannelKind().empty()) {
		AddSystemLine(T("not_at_table"));
		return;
	}
	SendSay(ch, text, ch == "private" ? PrivateTarget() : std::string());
}

void CycleTab(int step)
{
	// Taverne v2 : un cinquieme canal, celui de la table, tant que le heros y est assis (ou la rejoint en virtuel).
	const int count = RetroTaverneHeroChannelKind().empty() ? 4 : 5;
	const int current = std::min(static_cast<int>(U.tab), count - 1);
	U.tab = static_cast<Tab>((current + step + count) % count);
}

int ChannelCount()
{
	return RetroTaverneHeroChannelKind().empty() ? 4 : 5; // comme CycleTab
}

std::string ChannelLabel(int i)
{
	static constexpr const char *Keys[] = { "tab_all", "tab_zone", "tab_party", "tab_private" };
	if (i == static_cast<int>(Tab::Private) && !PrivateTarget().empty()) return Upper(Tf("talk_to", PrivateTargetName()));
	if (i == static_cast<int>(Tab::Table)) return TableTabLabel();
	return T(Keys[std::clamp(i, 0, 3)]);
}

// Liste deroulee DANS la boite d'info, a la place du champ (12/12) : 4 lignes visibles qui defilent, la ligne choisie
// encadree d'or avec le pentacle ; ^ et v quand il y a plus haut ou plus bas.
constexpr int TalkListRows = 4;

void DrawTalkList(const Surface &out, int count, int selected, const std::function<std::string(int)> &label,
    std::vector<std::pair<Rectangle, int>> &rects)
{
	const Point panel = GetMainPanel().position;
	FillRect(out, panel.x + 189, panel.y + 47, 270, 49, 0); // le champ et le texte tape, caches
	rects.clear();
	const int first = std::clamp(selected - (TalkListRows - 1), 0, std::max(0, count - TalkListRows));
	int y = panel.y + 48;
	for (int i = first; i < std::min(count, first + TalkListRows); i++) {
		const bool focus = i == selected;
		const Rectangle row { { panel.x + 191, y - 1 }, Size { 266, 12 } };
		if (focus) {
			DrawHorizontalLine(out, row.position, row.size.width, GoldDark);
			DrawHorizontalLine(out, row.position + Displacement { 0, row.size.height - 1 }, row.size.width, GoldDark);
			DrawVerticalLine(out, row.position, row.size.height, GoldDark);
			DrawVerticalLine(out, row.position + Displacement { row.size.width - 1, 0 }, row.size.height, GoldDark);
			Spinner(out, { panel.x + 194, y - 1 });
		}
		Line(out, label(i), { panel.x + 212, y }, 232, focus ? UiFlags::ColorWhite : UiFlags::ColorWhitegold);
		rects.emplace_back(row, i);
		y += 12;
	}
	if (first > 0) Line(out, "^", { panel.x + 447, panel.y + 48 }, 10, UiFlags::ColorGold);
	if (first + TalkListRows < count) Line(out, "v", { panel.x + 447, y - 12 }, 10, UiFlags::ColorGold);
}

// Le joueur revient (B, Echap, « Je reviens ») : au menu d'ou le dialogue s'est ouvert, s'il y en a un.
void CloseDialog()
{
	if (U.dialog && PartyVote() && U.vote.present && U.vote.id == U.dialogId && U.vote.state == "open") U.laterVote = U.dialogId;
	U.dialog = false;
	U.reply = nullptr;
	U.soloPick.clear();
	std::function<void()> back = std::move(U.dialogBack);
	U.dialogBack = nullptr;
	if (back) {
		RetroCoreLogInfo("Haven UI: choice " + U.dialogId + " left, back to the menu.");
		back();
	}
}

void DialogSelect()
{
	const ChoiceDef *def = FindChoice(U.dialogId);
	if (def == nullptr) {
		U.dialog = false;
		return;
	}
	const auto rows = DialogRows(*def);
	if (U.dialogRow == static_cast<int>(rows.size())) {
		// CONFIRMER LE CHOIX.
		if (!CanConfirm()) return;
		if (!PartyVote()) {
			const std::string option = U.soloPick;
			U.dialog = false;
			U.dialogBack = nullptr;
			U.soloPick.clear();
			InitDiabloMsg(T("choice_done"));
			RetroCoreLogInfo("Haven UI: choice " + U.dialogId + " = " + option + " (solo).");
			if (U.onChoice) U.onChoice(U.dialogId, option);
			return;
		}
		std::string option;
		for (const VoteOption &v : U.vote.options)
			if (v.mine) option = v.key;
		if (!U.vote.leading.empty()) option = U.vote.leading;
		for (const VoteOption &v : U.vote.options)
			if (U.vote.leading.empty() && v.mine) option = v.key;
		if (option.empty()) return;
		VoteCommand("confirm", Field("id", U.dialogId) + "," + Field("option", option));
		return;
	}
	const ChoiceOption &option = *rows[U.dialogRow];
	if (!option.branch) {
		if (option.reply != nullptr) {
			U.reply = option.reply;
			return;
		}
		CloseDialog(); // « Je reviens » : ni refus, ni abstention.
		return;
	}
	U.reply = nullptr;
	if (!PartyVote()) {
		U.soloPick = option.key;
		U.dialogRow = static_cast<int>(rows.size()); // la confirmation est une action separee
		return;
	}
	VoteCommand("answer", Field("id", U.dialogId) + "," + Field("option", option.key));
}

void SocialEnter()
{
	switch (U.section) {
	case Section::Invite: AnswerInvite(U.row == 0); break;
	case Section::Exped:
		if (U.party.youLeader) {
			if (U.row == 0) {
				if (U.expedition.canConfirm) PartyCommand("launch");
				else AddSystemLine(T("not_ready"));
			} else {
				PartyCommand("unchoose");
			}
		} else {
			PartyCommand("answer", Field("answer", U.row == 0 ? "yes" : "no"));
		}
		break;
	case Section::Group: {
		if (U.row < 0 || U.row >= static_cast<int>(U.party.members.size())) break;
		const Member &member = U.party.members[U.row];
		OpenMenu(member.heroId, member.name, member.heroClass, member.level, true);
		break;
	}
	case Section::Near: {
		const auto nearby = NearList();
		if (U.row < 0 || U.row >= static_cast<int>(nearby.size())) break;
		const RetroHavenGhostView &ghost = nearby[U.row];
		OpenMenu(ghost.id, ghost.name, ghost.heroClass, ghost.level, IsMember(ghost.id) || ghost.inGroup);
		break;
	}
	case Section::Chat:
		if (U.row >= 0 && U.row < QuickCount) {
			SendToCurrent(T("q" + std::to_string(U.row)));
			QuickGesture(U.row);
		}
		break;
	}
}

int SectionRows(Section section)
{
	switch (section) {
	case Section::Invite: return 2;
	case Section::Exped: return 2;
	case Section::Group: return static_cast<int>(U.party.members.size());
	case Section::Near: return static_cast<int>(NearList().size());
	case Section::Chat: return QuickCount;
	}
	return 0;
}

void MoveSection(int step)
{
	const std::vector<Section> sections = Sections();
	auto it = std::find(sections.begin(), sections.end(), U.section);
	int index = it == sections.end() ? 0 : static_cast<int>(it - sections.begin());
	index = (index + step + static_cast<int>(sections.size())) % static_cast<int>(sections.size());
	U.section = sections[index];
	U.row = 0;
	U.menu = false;
}

void OpenSocial()
{
	U.social = true;
	U.menu = false;
	U.row = 0;
	const std::vector<Section> sections = Sections();
	U.section = sections.front(); // l'invitation recue d'abord, sinon l'expedition, le groupe, les proches, la discussion
}

void ToggleSocial()
{
	// Un vote du groupe referme par « Je reviens » se rouvre d'abord.
	if (!U.social && U.vote.present && U.vote.state == "open" && FindChoice(U.vote.id) != nullptr && !U.dialog) {
		U.laterVote.clear();
		U.dialog = true;
		U.dialogBack = nullptr;
		U.dialogId = U.vote.id;
		U.dialogRow = 0;
		return;
	}
	if (U.social) {
		U.social = false;
		U.menu = false;
	} else {
		OpenSocial();
	}
}

// Une direction ou une validation dans le mode social, le dialogue ou le menu.
enum class Nav { Up, Down, Left, Right, Ok, Back, PrevTab, NextTab };

bool Navigate(Nav nav)
{
	if (U.dialog) {
		const ChoiceDef *def = FindChoice(U.dialogId);
		// La ligne CONFIRMER n'existe que pour celui qui confirme (le chef, ou le joueur seul).
		const bool confirms = !PartyVote() || (U.vote.present ? U.vote.youLeader : U.party.youLeader);
		const int rows = def != nullptr ? static_cast<int>(def->options.size()) + (confirms ? 1 : 0) : 1;
		switch (nav) {
		case Nav::Up: U.dialogRow = (U.dialogRow + rows - 1) % rows; break;
		case Nav::Down: U.dialogRow = (U.dialogRow + 1) % rows; break;
		case Nav::Ok: DialogSelect(); break;
		case Nav::Back:
			if (U.reply != nullptr) U.reply = nullptr;
			else CloseDialog();
			break;
		default: break;
		}
		return true;
	}
	if (!U.social) return false;
	if (U.menu) {
		const auto items = MenuItems();
		const int rows = static_cast<int>(items.size());
		switch (nav) {
		case Nav::Up: U.menuRow = (U.menuRow + rows - 1) % rows; break;
		case Nav::Down: U.menuRow = (U.menuRow + 1) % rows; break;
		case Nav::Ok: RunMenuItem(items[U.menuRow]); break;
		case Nav::Back:
		case Nav::Left: U.menu = false; break;
		default: break;
		}
		return true;
	}
	const int rows = std::max(1, SectionRows(U.section));
	const bool across = U.section == Section::Invite || U.section == Section::Exped;
	switch (nav) {
	case Nav::Up:
		if (across) MoveSection(-1);
		else if (U.row == 0) MoveSection(-1);
		else U.row--;
		break;
	case Nav::Down:
		if (across) MoveSection(1);
		else if (U.row >= rows - 1) MoveSection(1);
		else U.row++;
		break;
	case Nav::Left:
		if (across) U.row = 0;
		else MoveSection(-1);
		break;
	case Nav::Right:
		if (across) U.row = 1;
		else MoveSection(1);
		break;
	case Nav::Ok: SocialEnter(); break;
	case Nav::Back:
		U.social = false;
		break;
	case Nav::PrevTab: CycleTab(-1); break;
	case Nav::NextTab: CycleTab(1); break;
	}
	U.row = std::clamp(U.row, 0, std::max(0, SectionRows(U.section) - 1));
	return true;
}

// ---------------------------------------------------------------- journal et marqueurs
// Etat du heros lu dans player.ini (pose par l'API a l'entree) et dans les cles
// posees pendant la session (RetroHavenSetState) : relu une fois par seconde.
struct HeroFacts {
	uint32_t readAt = 0;
	bool ok = false;
	bool tremainDead = false, lazarusDead = false, fleshdoomDead = false, shadowfang = false, lightforge = false;
	std::string said;
	int depth = 0;
	bool Said(char k) const { return said.find(k) != std::string::npos; }
};
HeroFacts Facts;

void ReadFacts()
{
	const uint32_t now = SDL_GetTicks();
	if (Facts.ok && now - Facts.readAt < 1000) return;
	Facts.readAt = now;
	Facts.ok = true;
	Facts.tremainDead = RetroHavenStateValue("tremain") == "mort";
	Facts.lazarusDead = RetroHavenStateValue("lazarus") == "tue";
	Facts.fleshdoomDead = RetroHavenStateValue("fleshdoom") == "tue";
	Facts.shadowfang = RetroHavenStateValue("shadowfang") == "porte" || RetroHavenCarriesShadowfang();
	Facts.lightforge = RetroHavenStateValue("lightforge") == "donnee";
	Facts.said = RetroHavenStateValue("tremain.dites");
	Facts.depth = std::atoi(RetroHavenStateValue("profondeur").c_str());
}

// (11/12, journal facon WoW) Categories de la liste, dans cet ordre ; les quetes terminees a la fin.
enum JournalCategory { CatStory, CatQuests, CatClass, CatDaily, CatEvents, CatDone };

struct JournalEntry {
	std::string title;
	std::string objective;
	bool done = false;
	int native = -1; // quete du jeu (indice de Quests)
	bool haven = false;    // quete du havre : pentacles de son genre (chaines d'histoire : or)
	bool toReturn = false; // a rendre : pleine clarte
	HavenQuestKind kind = HavenQuestKind::Story; // couleur des pentacles (quetes simples du lot L1 : bleu)
	// Fiche (presentation seulement : les memes etats que les sujets « Parler a X » et que l'objectif ci-dessus).
	std::string id;       // cle du suivi (« ogd02 », « gil01 », « tre_laz », « n3 »)
	int category = CatQuests;
	std::string giverName, place, story, after, progress, rewardItem;
	int gold = 0, xp = 0;
	std::vector<RetroQuetesObjective> objectives;
};

int CategoryOf(HavenQuestKind kind, bool daily)
{
	if (daily) return CatDaily;
	switch (kind) {
	case HavenQuestKind::Story: return CatStory;
	case HavenQuestKind::Class: return CatClass;
	case HavenQuestKind::Daily: return CatDaily;
	case HavenQuestKind::Event: return CatEvents;
	default: return CatQuests;
	}
}

// Le lieu ou se tient le donneur (noms des interieurs deja traduits par le jeu).
std::string GiverPlace(const std::string &giver)
{
	if (giver == "ogden" || giver == "garda") return std::string(_("Rising Sun Tavern"));
	if (giver == "pepin") return std::string(_("Pepin's house"));
	if (giver == "griswold") return std::string(_("Griswold's forge"));
	if (giver == "adria") return std::string(_("Adria's shack"));
	if (giver == "gillian") return std::string(_("Gillian's house"));
	if (giver == "tremain") return std::string(_("Tristram Cathedral"));
	return T("place_town");
}

RetroQuetesObjective Objective(const std::string &text, int have, int need, bool done)
{
	RetroQuetesObjective o;
	o.text = text;
	o.have = have;
	o.need = need;
	o.done = done;
	return o;
}

std::vector<JournalEntry> JournalEntries()
{
	ReadFacts();
	std::vector<JournalEntry> entries;
	// Tremain (lot 10) : memes conditions que RetroFolkQuestLines / RetroFolkQuest (retro_village.cpp).
	if (Facts.Said('1')) {
		JournalEntry e { T("q_lazarus"), T("q_lazarus_go"), false };
		if (Facts.lazarusDead) e.objective = T("q_lazarus_back");
		if (Facts.lightforge || (Facts.lazarusDead && Facts.tremainDead)) {
			e.objective = T("q_lazarus_done");
			e.done = true;
		}
		e.haven = true;
		e.toReturn = Facts.lazarusDead && !e.done;
		e.id = "tre_laz";
		e.giverName = "Tremain";
		e.place = GiverPlace("tremain");
		e.story = T("q_lazarus_go");
		e.rewardItem = T("jl_lightforge");
		e.objectives.push_back(Objective(T("jl_kill_lazarus"), Facts.lazarusDead ? 1 : 0, 1, Facts.lazarusDead || e.done));
		e.progress = Facts.lazarusDead ? std::string() : "0/1";
		entries.push_back(e);
	}
	if (Facts.Said('5')) {
		JournalEntry e { T("q_fleshdoom"), T("q_fleshdoom_go"), false };
		if (Facts.fleshdoomDead || Facts.shadowfang) e.objective = T("q_fleshdoom_back");
		if (Facts.tremainDead) {
			e.objective = T("q_fleshdoom_done");
			e.done = true;
		}
		e.haven = true;
		e.toReturn = Facts.shadowfang && !e.done;
		e.id = "tre_fle";
		e.giverName = "Tremain";
		e.place = GiverPlace("tremain");
		e.story = T("q_fleshdoom_go");
		e.objectives.push_back(Objective(T("jl_kill_fleshdoom"), Facts.fleshdoomDead ? 1 : 0, 1, Facts.fleshdoomDead || e.done));
		e.objectives.push_back(Objective(T("jl_take_shadowfang"), Facts.shadowfang ? 1 : 0, 1, Facts.shadowfang || e.done));
		entries.push_back(e);
	}
	// Gillian (HAV-GIL-01), des que son expedition est acceptee : meme etat que son sujet (retro_haven.cpp).
	for (const RetroFolkQuestLine &topic : RetroHavenTopicsOf("gillian")) {
		if (topic.state == HavenQuestState::ToTake || topic.action >= RetroQuetesActionBase) continue; // L1 : plus bas
		const int captains = std::clamp(std::atoi(RetroHavenStateValue("gillian.capitaines").c_str()), 0, 10);
		JournalEntry e { topic.title, Tf("q_gillian_go", captains), false };
		e.haven = true;
		e.kind = topic.kind;
		if (topic.state == HavenQuestState::ToReturn) {
			e.objective = T("q_gillian_back");
			e.toReturn = true;
		} else if (topic.state == HavenQuestState::Done) {
			e.objective = T("q_gillian_done");
			e.done = true;
		}
		e.id = topic.quest.empty() ? "gil01" : topic.quest;
		e.giverName = "Gillian";
		e.place = GiverPlace("gillian");
		e.story = Tf("q_gillian_go", captains);
		e.objectives.push_back(Objective(T("jl_captains"), captains, 10, captains >= 10 || e.done));
		e.progress = std::to_string(captains) + "/10";
		entries.push_back(e);
	}
	// Quetes simples du havre (lots L1, L2, journalieres ; retro_quetes.cpp) : prises, a rendre, rendues.
	for (const RetroQuetesJournalLine &line : RetroQuetesJournal()) {
		JournalEntry e { line.title, line.objective, line.done };
		e.haven = true;
		e.toReturn = line.toReturn;
		e.kind = line.kind;
		e.id = line.id;
		e.category = CategoryOf(line.kind, line.daily);
		e.giverName = line.giverName;
		e.place = GiverPlace(line.giver);
		e.story = line.story;
		e.after = line.after;
		e.progress = line.progress;
		e.gold = line.gold;
		e.xp = line.xp;
		e.rewardItem = line.rewardItem;
		e.objectives = line.objectives;
		entries.push_back(e);
	}
	for (JournalEntry &e : entries)
		if (e.haven && e.id.rfind("tre_", 0) == 0) e.category = CatStory;
		else if (e.haven && e.id == "gil01") e.category = CategoryOf(e.kind, false);
	// Les quetes du jeu restent dans le journal, comme sans le havre (categorie Quetes).
	for (int i = 0; i < MAXQUESTS; i++) {
		const Quest &quest = Quests[i];
		const bool active = quest._qactive == QUEST_ACTIVE && quest._qlog;
		const bool done = quest._qactive == QUEST_DONE || quest._qactive == QUEST_HIVE_DONE;
		if (!active && !done) continue;
		JournalEntry e { std::string(_(QuestsData[quest._qidx]._qlstr)), {}, done, i };
		e.id = "n" + std::to_string(i);
		e.kind = HavenQuestKind::Simple;
		e.category = CatQuests;
		e.story = T("jl_native");
		entries.push_back(e);
	}
	for (JournalEntry &e : entries)
		if (e.done) e.category = CatDone;
	std::stable_sort(entries.begin(), entries.end(), [](const JournalEntry &a, const JournalEntry &b) { return a.category < b.category; });
	return entries;
}

int JournalSelected = 0;

// ---------------------------------------------------------------- signaux des quetes (10/12)
// Decision du user : plus AUCUN marqueur flottant (« trop WoW »). Couleurs des objets de Diablo : histoire or, simple
// bleu, classe violet, journaliere vert, evenement orange feu (Potins restent rouges). Indices de la palette existante
// seulement : les rampes fixes du jeu (or, bleu, orange, gris : 16 nuances, +0 la plus claire) ; violet et vert, que
// ces rampes n'ont pas, pris dans la palette du lieu (la couleur la plus proche de la nuance voulue).
uint8_t NearestOf(int r, int g, int b)
{
	int best = 1;
	int bestDistance = INT_MAX;
	for (int i = 1; i < 256; i++) {
		const SDL_Color &c = orig_palette[i];
		const int distance = (c.r - r) * (c.r - r) + (c.g - g) * (c.g - g) + (c.b - b) * (c.b - b);
		if (distance < bestDistance) {
			bestDistance = distance;
			best = i;
		}
	}
	return static_cast<uint8_t>(best);
}

uint8_t QuestShade(HavenQuestKind kind, int shade)
{
	shade = std::clamp(shade, 0, 15);
	switch (kind) {
	case HavenQuestKind::Story: return static_cast<uint8_t>(PAL16_YELLOW + shade);
	case HavenQuestKind::Simple: return static_cast<uint8_t>(PAL16_BLUE + shade);
	case HavenQuestKind::Event: return static_cast<uint8_t>(PAL16_ORANGE + shade);
	case HavenQuestKind::Class: {
		const int v = 255 - shade * 13;
		return NearestOf(v * 3 / 4, v * 2 / 5, v);
	}
	case HavenQuestKind::Daily: {
		const int v = 255 - shade * 13;
		return NearestOf(v / 4, v, v / 4);
	}
	}
	return static_cast<uint8_t>(PAL16_YELLOW + shade);
}

// Le sujet qui signale un habitant : a rendre d'abord, puis a prendre (une quete prise ne signale rien : son rappel
// parle). Relu toutes les 500 ms au plus (l'etat vient de player.ini, relu sur le disque).
struct Signal {
	uint32_t at = 0;
	bool any = false;
	HavenQuestKind kind = HavenQuestKind::Story;
	HavenQuestState state = HavenQuestState::ToTake;
};
std::map<std::string, Signal> Signals;

const Signal &SignalOf(const std::string &npc)
{
	Signal &signal = Signals[npc];
	const uint32_t now = SDL_GetTicks();
	if (signal.at != 0 && now - signal.at < 500) return signal;
	signal = Signal {};
	signal.at = now == 0 ? 1 : now;
	for (const RetroFolkQuestLine &topic : RetroHavenTopicsOf(npc)) {
		if (topic.state == HavenQuestState::ToReturn || (topic.state == HavenQuestState::ToTake && !signal.any)) {
			signal.any = true;
			signal.kind = topic.kind;
			signal.state = topic.state;
		}
		if (topic.state == HavenQuestState::ToReturn) break;
	}
	return signal;
}

// Les saluts a l'approche (havre_saluts.tsv : cle, pnj, genre, voix_en, fr, en, es) : a = quelque chose pour toi
// (quete a rendre), b = besoin d'aide (a prendre), c = rappel d'une quete prise. Une voix par replique, SANS sous-titre
// (user, 10/12) : nelfeplay\voices\salut_<cle>_<langue>.wav (fr, en, es) si elle existe, sinon salut_<cle>.wav ; WAV
// mono 16 bits 22050 Hz comme les autres voix du havre. Sans voix, le salut se tait et ne compte pas (il viendra quand
// la voix sera livree). Les colonnes de texte restent la source des voix a generer.
struct HailLine {
	std::string key;
	std::string npc;
	char kind = '?';
};
std::vector<HailLine> HailLines;
bool HailsRead = false;
constexpr const char *HailAsset = "nelfeplay\\havre_saluts.tsv";
constexpr int HailReach = 4; // cases autour de l'habitant

void ReadHails()
{
	if (HailsRead) return;
	HailsRead = true;
	try {
		if (!FindAsset(HailAsset).ok()) {
			RetroCoreLogInfo("Haven UI: no havre_saluts.tsv, no hail.");
			return;
		}
		size_t size = 0;
		auto data = LoadFileInMem<char>(HailAsset, &size);
		const std::string all(data.get(), size);
		size_t start = 0;
		while (start < all.size()) {
			size_t end = all.find('\n', start);
			if (end == std::string::npos) end = all.size();
			std::string line = all.substr(start, end - start);
			start = end + 1;
			if (!line.empty() && line.back() == '\r') line.pop_back();
			if (line.empty() || line[0] == '#') continue;
			std::vector<std::string> fields;
			size_t from = 0;
			while (true) {
				const size_t tab = line.find('\t', from);
				fields.push_back(line.substr(from, tab == std::string::npos ? std::string::npos : tab - from));
				if (tab == std::string::npos) break;
				from = tab + 1;
			}
			if (fields.size() < 7 || fields[0] == "cle" || fields[2].size() != 1) continue;
			HailLines.push_back({ fields[0], fields[1], fields[2][0] });
		}
	} catch (const std::exception &e) {
		RetroCoreLogInfo(std::string("Haven UI: havre_saluts.tsv unreadable: ") + e.what());
	}
	RetroCoreLogInfo("Haven UI: " + std::to_string(HailLines.size()) + " hail lines.");
}

uint32_t HailPick(uint32_t count)
{
	static uint32_t state = SDL_GetTicks() | 1U;
	state ^= state << 13;
	state ^= state >> 17;
	state ^= state << 5;
	return count == 0 ? 0 : state % count;
}

// La voix d'une replique : d'abord celle de la langue du jeu, puis celle sans langue ; None si aucune (resultat garde :
// une voix absente n'est pas recherchee a chaque image).
SfxID HailVoice(const std::string &key)
{
	static std::map<std::string, SfxID> known;
	if (const auto it = known.find(key); it != known.end()) return it->second;
	static constexpr std::array<const char *, 3> Codes { "en", "fr", "es" };
	SfxID sfx = RetroStreamSfx("nelfeplay\\voices\\salut_" + key + "_" + Codes[LanguageIndex()] + ".wav");
	if (sfx == SfxID::None) sfx = RetroStreamSfx("nelfeplay\\voices\\salut_" + key + ".wav");
	known[key] = sfx;
	return sfx;
}

// Une replique au hasard de cet habitant et de ce genre, parmi celles qui ont une voix ; None sinon.
SfxID HailFor(const std::string &npc, char kind, std::string *key)
{
	ReadHails();
	std::vector<std::pair<const HailLine *, SfxID>> voiced;
	for (const HailLine &line : HailLines)
		if (line.npc == npc && line.kind == kind)
			if (const SfxID sfx = HailVoice(line.key); sfx != SfxID::None) voiced.emplace_back(&line, sfx);
	if (voiced.empty()) return SfxID::None;
	const auto &[line, sfx] = voiced[HailPick(static_cast<uint32_t>(voiced.size()))];
	*key = line->key;
	return sfx;
}

bool ListHas(const std::string &list, const std::string &item)
{
	size_t start = 0;
	while (start <= list.size()) {
		size_t end = list.find(',', start);
		if (end == std::string::npos) end = list.size();
		if (list.compare(start, end - start, item) == 0) return true;
		start = end + 1;
	}
	return false;
}

struct HailShow {
	uint32_t last = 0;
	std::string place;
	uint32_t placeSince = 0;
	std::set<std::string> silentLogged; // un salut muet n'est journalise qu'une fois
	// 12/12 (user sur le 1249f : « Wirt m'a interpelle deux fois avec deux voix differentes ») : UNE interpellation par
	// habitant et par approche (il ne reparle qu'apres que le heros s'est eloigne a plus de HailReach + 2 cases), et la
	// voix du salut en cours, coupee si le dialogue de l'habitant s'ouvre.
	std::set<std::string> hailedNear;
	SfxID voice = SfxID::None;
	std::string voiceNpc;
};
HailShow Hail;

// A l'approche (4 cases) d'un habitant qui a une quete pour CE heros : il interpelle, une fois par quete et par heros
// (state.salut.<pnj> : « gil01b,tre02a »), le rappel d'une quete prise au plus une fois par jour de jeu
// (state.rappel.<pnj> : le jour de l'horloge commune ; le jour ou la quete est prise ne compte pas).
void UpdateHails(uint32_t now)
{
	// Le dialogue (boutique, texte de quete, choix du havre) s'ouvre pendant un salut : le salut s'arrete.
	if (Hail.voice != SfxID::None) {
		if (!effect_is_playing(Hail.voice)) {
			Hail.voice = SfxID::None;
		} else if (stextflag != TalkID::None || qtextflag || U.dialog) {
			stream_stop();
			RetroCoreLogInfo("Haven UI: hail of " + Hail.voiceNpc + " cut, a dialogue opened.");
			Hail.voice = SfxID::None;
		}
	}
	const std::string place = RetroHavenPlaceId();
	if (place != Hail.place) {
		Hail.place = place;
		Hail.placeSince = now;
		Hail.hailedNear.clear();
	}
	// Un habitant deja interpelle reparle seulement apres que le heros s'est eloigne (ou qu'il n'est plus la).
	if (MyPlayer != nullptr && !Hail.hailedNear.empty()) {
		const Point at = MyPlayer->position.tile;
		std::set<std::string> still;
		for (const HavenFolkAt &folk : RetroHavenFolkAround())
			if (Hail.hailedNear.count(folk.id) != 0 && std::max(std::abs(folk.tile.x - at.x), std::abs(folk.tile.y - at.y)) <= HailReach + 2) still.insert(folk.id);
		Hail.hailedNear = std::move(still);
	}
	if (now - Hail.placeSince < 2500 || (Hail.last != 0 && now - Hail.last < 12000)) return;
	if (MyPlayer == nullptr || stextflag != TalkID::None || qtextflag || U.dialog || RetroStreamPlaying()) return;
	const Point hero = MyPlayer->position.tile;
	for (const HavenFolkAt &folk : RetroHavenFolkAround()) {
		if (std::max(std::abs(folk.tile.x - hero.x), std::abs(folk.tile.y - hero.y)) > HailReach) continue;
		if (Hail.hailedNear.count(folk.id) != 0) continue; // une fois par approche
		const std::vector<RetroFolkQuestLine> topics = RetroHavenTopicsOf(folk.id);
		const RetroFolkQuestLine *chosen = nullptr;
		char kind = 0;
		for (const auto &[state, k] : { std::pair { HavenQuestState::ToReturn, 'a' }, std::pair { HavenQuestState::ToTake, 'b' }, std::pair { HavenQuestState::Taken, 'c' } }) {
			for (const RetroFolkQuestLine &topic : topics)
				if (topic.state == state) {
					chosen = &topic;
					kind = k;
					break;
				}
			if (chosen != nullptr) break;
		}
		if (chosen == nullptr) continue;
		std::string memoryKey;
		std::string memory;
		if (kind == 'c') {
			memoryKey = "state.rappel." + folk.id;
			memory = VillageGameDay();
			const std::string before = RetroHavenStateValue(memoryKey);
			if (memory.empty() || before == memory) continue;
			if (before.empty()) { // la quete vient d'etre prise : premier rappel au jour de jeu suivant
				RetroHavenSetState(memoryKey, memory);
				continue;
			}
		} else {
			memoryKey = "state.salut." + folk.id;
			memory = RetroHavenStateValue(memoryKey);
			// L2 : une journaliere salue a nouveau chaque jour de jeu (la marque porte le jour).
			const std::string mark = chosen->quest + kind + (chosen->kind == HavenQuestKind::Daily ? VillageGameDay() : std::string());
			if (ListHas(memory, mark)) continue;
			memory = memory.empty() ? mark : memory + "," + mark;
			if (memory.size() > 64) memory = mark;
		}
		std::string lineKey;
		const SfxID voice = HailFor(folk.id, kind, &lineKey);
		if (voice == SfxID::None) { // muet tant que la voix n'est pas livree : rien ne compte
			if (Hail.silentLogged.insert(folk.id + kind + chosen->quest).second)
				RetroCoreLogInfo("Haven UI: hail " + folk.id + " " + std::string(1, kind) + " " + chosen->quest + " silent (no voice).");
			continue;
		}
		RetroHavenSetState(memoryKey, memory);
		PlaySfxLoc(voice, folk.tile, false);
		Hail.last = now;
		Hail.hailedNear.insert(folk.id);
		Hail.voice = voice;
		Hail.voiceNpc = folk.id;
		RetroCoreLogInfo("Haven UI: hail " + folk.id + " " + std::string(1, kind) + " " + chosen->quest + " (" + lineKey + ", voice).");
		return;
	}
}

void Start()
{
	U = UiState {};
	U.started = true;
	U.root = RetroHavenFolder();
	// Le compteur des commandes repart de 1 : les anciennes ne doivent pas etre relues.
	for (const char *stale : { "party_cmd.json", "vote_cmd.json", "chat_out.json" }) {
		std::error_code error;
		std::filesystem::remove(U.root / stale, error);
	}
	if (const char *test = std::getenv("NELFEPLAY_HAVRE_UI_ESSAI"); test != nullptr && FindChoice(test) != nullptr) {
		U.dialog = true;
		U.dialogId = test;
	}
	RetroCoreLogInfo("Haven UI: ready.");
}

// Une boutique, un texte de quete ou le menu du jeu sont ouverts : le havre ne prend pas la main.
bool NativeScreenOpen()
{
	return stextflag != TalkID::None || qtextflag || gmenu_is_active();
}

// Discussion OUVERTE = saisie ouverte (10/12, retour du user, maquette ecran 01) : la bulle, ENTREE ou START + B ouvrent
// directement le champ dans la zone de description (la ceinture s'efface) et le cadre des onglets ; un second geste
// replie tout. A la manette (pas de clavier), la liste des messages rapides s'ouvre d'office.
void OpenTyping(bool pad)
{
	if (!talkflag) control_type_message();
	U.chatShown = true;
	U.chatUserSet = true;
	U.quickOpen = pad;
	U.quickRow = 0;
	U.channelOpen = false;
	RetroCoreLogInfo(std::string("Haven UI: chat open for typing") + (pad ? " (pad, quick messages)." : "."));
}

void FoldChat()
{
	if (talkflag) control_reset_talk();
	U.chatShown = false;
	U.chatUserSet = true;
	U.quickOpen = false;
	U.channelOpen = false;
	RetroCoreLogInfo("Haven UI: chat folded.");
}

void ToggleTyping(bool pad)
{
	if (talkflag || U.chatShown) FoldChat();
	else OpenTyping(pad);
}

// Un message rapide de la liste part dans le canal choisi ; la saisie reste ouverte.
void SendQuick(int row)
{
	if (row < 0 || row >= QuickCount) return;
	SendToCurrent(T("q" + std::to_string(row)));
	QuickGesture(row);
	RetroCoreLogInfo("Haven UI: quick message " + std::to_string(row) + " sent.");
}

// Canal choisi dans la liste du selecteur (12/12) : le meme effet que L/R jusqu'a lui.
void ChooseChannel(int row)
{
	U.tab = static_cast<Tab>(std::clamp(row, 0, ChannelCount() - 1));
	U.channelOpen = false;
	RetroCoreLogInfo("Haven UI: channel " + std::to_string(row) + " chosen.");
}

void MoveChannel(int step)
{
	U.channelRow = std::clamp(U.channelRow + step, 0, ChannelCount() - 1);
}

void MoveQuick(int step)
{
	if (!U.quickOpen) {
		U.quickOpen = true;
		return;
	}
	U.quickRow = std::clamp(U.quickRow + step, 0, QuickCount - 1);
}

// ---------------------------------------------------------------- suivi des quetes a l'ecran (11/12)
// Garde PAR HEROS dans la cle d'etat `state.suivi` (une cle `state.*` : l'API la garde au « dernier ecrit » et la rend
// dans player.ini, sans changement de l'API ni du site) : les ids suivis separes par des virgules, « 0 » = aucun.
// Absente (jamais choisie) : les trois premieres quetes en cours sont suivies d'office, comme WoW.
constexpr int TrackMax = 3;
constexpr const char *TrackKey = "state.suivi";

// 12/12 (user, « si je trouve un ingredient, la quete remonte ? » : comme WoW) : l'ORDRE de la cle est celui de l'ecran,
// la plus recente en tete ; une quete entree d'elle-meme parce qu'elle a avance est notee « ~id » (non epinglee), une
// quete choisie par Y (et toutes celles des valeurs d'avant le 1249g) est epinglee : « id ».
struct TrackItem {
	std::string id;
	bool pinned;
};

std::vector<TrackItem> TrackedItems(const std::vector<JournalEntry> &entries)
{
	std::vector<TrackItem> items;
	const std::string value = RetroHavenStateValue(TrackKey);
	if (value.empty()) {
		for (const JournalEntry &e : entries)
			if (!e.done && items.size() < static_cast<size_t>(TrackMax)) items.push_back({ e.id, false });
		return items;
	}
	size_t start = 0;
	while (start < value.size()) {
		size_t end = value.find(',', start);
		if (end == std::string::npos) end = value.size();
		std::string id = value.substr(start, end - start);
		const bool pinned = id.empty() || id[0] != '~';
		if (!pinned) id.erase(0, 1);
		if (!id.empty() && id != "0" && items.size() < static_cast<size_t>(TrackMax)) items.push_back({ id, pinned });
		start = end + 1;
	}
	return items;
}

std::vector<std::string> TrackedIds(const std::vector<JournalEntry> &entries)
{
	std::vector<std::string> ids;
	for (const TrackItem &item : TrackedItems(entries)) ids.push_back(item.id);
	return ids;
}

std::string SaveTracked(const std::vector<TrackItem> &items)
{
	std::string value;
	for (const TrackItem &item : items) value += (value.empty() ? "" : ",") + std::string(item.pinned ? "" : "~") + item.id;
	if (value.empty()) value = "0";
	RetroHavenSetState(TrackKey, value);
	return value;
}

// Les quetes suivies terminees depuis liberent leur place.
void DropFinished(std::vector<TrackItem> &items, const std::vector<JournalEntry> &entries)
{
	items.erase(std::remove_if(items.begin(), items.end(), [&](const TrackItem &item) {
		return std::none_of(entries.begin(), entries.end(), [&](const JournalEntry &e) { return e.id == item.id && !e.done; });
	}), items.end());
}

bool IsTracked(const std::vector<std::string> &ids, const std::string &id)
{
	return std::find(ids.begin(), ids.end(), id) != ids.end();
}

std::string JournalNote;
uint32_t JournalNoteUntil = 0;

void ToggleTrack(const std::vector<JournalEntry> &entries, const JournalEntry &entry)
{
	if (entry.done || entry.id.empty()) return;
	std::vector<TrackItem> items = TrackedItems(entries);
	DropFinished(items, entries);
	auto it = std::find_if(items.begin(), items.end(), [&](const TrackItem &item) { return item.id == entry.id; });
	bool tracked = false;
	if (it != items.end() && it->pinned) {
		items.erase(it); // Y sur une quete epinglee : elle sort du suivi
	} else if (it != items.end()) {
		it->pinned = true; // entree d'elle-meme : Y l'epingle
		tracked = true;
	} else {
		if (items.size() >= static_cast<size_t>(TrackMax)) {
			// Plein : la plus ancienne non epinglee (en bas) cede sa place ; trois epinglees : refus.
			auto loose = std::find_if(items.rbegin(), items.rend(), [](const TrackItem &item) { return !item.pinned; });
			if (loose == items.rend()) {
				JournalNote = T("jl_track_full");
				JournalNoteUntil = SDL_GetTicks() + 2500;
				PlaySFX(SfxID::MenuMove);
				return;
			}
			items.erase(std::next(loose).base());
		}
		items.push_back({ entry.id, true });
		tracked = true;
	}
	const std::string value = SaveTracked(items);
	PlaySFX(SfxID::MenuSelect);
	RetroCoreLogInfo("Haven UI: quest " + entry.id + (tracked ? " tracked" : " untracked") + " (" + value + ").");
}

// Icone du genre de la quete (couleurs deja decidees : or histoire, bleu quetes, violet classe, vert journaliere, orange
// evenement) : un losange de 7 x 7, plein quand la quete est a rendre, creux sinon ; gris une fois terminee.
void KindIcon(const Surface &out, Point at, const JournalEntry &e)
{
	const uint8_t color = e.done ? static_cast<uint8_t>(PAL16_GRAY + 6) : e.native >= 0 ? static_cast<uint8_t>(PAL16_GRAY + 2) : QuestShade(e.kind, e.toReturn ? 0 : 2);
	for (int r = 0; r < 7; r++) {
		const int half = r <= 3 ? r : 6 - r;
		const int y = at.y + r;
		if (y < 0 || y >= out.h()) continue;
		for (int c = 3 - half; c <= 3 + half; c++) {
			const int x = at.x + c;
			if (x < 0 || x >= out.w()) continue;
			const bool edge = c == 3 - half || c == 3 + half || r == 0 || r == 6;
			if (e.toReturn || edge) out[{ x, y }] = color;
			else out[{ x, y }] = 0;
		}
	}
}

// L'etape en cours d'une quete (12/12, revue du maitre) : UN texte et UN compte. Livraison (plusieurs destinataires d'un
// objet chacun) : le premier destinataire restant et « servis/total » ; sinon le premier objectif non fait et son compte ;
// a rendre : « Retourner voir X ».
struct Step {
	std::string text, count;
};

Step CurrentStep(const JournalEntry &e)
{
	if (e.done) return { T("jl_done"), {} };
	if (e.toReturn) return { e.giverName.empty() ? T("jl_return") : Tf("jl_back_to", e.giverName), {} };
	const std::vector<RetroQuetesObjective> &ob = e.objectives;
	const bool delivery = ob.size() > 1 && std::all_of(ob.begin(), ob.end(), [](const RetroQuetesObjective &o) { return o.need == 1; });
	if (delivery) {
		const int served = static_cast<int>(std::count_if(ob.begin(), ob.end(), [](const RetroQuetesObjective &o) { return o.done; }));
		auto next = std::find_if(ob.begin(), ob.end(), [](const RetroQuetesObjective &o) { return !o.done; });
		return { next != ob.end() ? next->text : e.objective, std::to_string(served) + "/" + std::to_string(ob.size()) };
	}
	for (const RetroQuetesObjective &o : ob)
		if (!o.done && o.need > 0) return { o.text, std::to_string(std::min(o.have, o.need)) + "/" + std::to_string(o.need) };
	for (const RetroQuetesObjective &o : ob)
		if (!o.done) return { o.text, {} };
	return { e.objective, {} };
}

// La valeur de la colonne d'avancement de la liste : « à rendre », « terminée », ou le compte de l'etape en cours.
std::string ShortProgress(const JournalEntry &e)
{
	if (e.done) return {}; // (12/12) terminee : rien dans la colonne, la quete est deja sous TERMINEES
	if (e.toReturn) return T("jl_return");
	return CurrentStep(e).count;
}

// Couleur du titre selon le genre (or histoire, bleu quetes, orange evenement ; la police n'a ni violet ni vert : classe
// en blanc, journaliere en jaune, l'icone garde la vraie couleur du genre).
UiFlags KindColor(const JournalEntry &e)
{
	if (e.native >= 0) return UiFlags::ColorWhitegold;
	switch (e.kind) {
	case HavenQuestKind::Story: return UiFlags::ColorGold;
	case HavenQuestKind::Class: return UiFlags::ColorWhite;
	case HavenQuestKind::Daily: return UiFlags::ColorYellow;
	case HavenQuestKind::Event: return UiFlags::ColorOrange;
	default: return UiFlags::ColorBlue;
	}
}

// Texte de petite police raccourci avec « .. » pour tenir dans width.
std::string SmallFit(const std::string &text, int width)
{
	return Fit(Small(text), width);
}

// Suivi en haut a droite (sous PROCHES s'il y a du monde, sinon a sa place) : petite police, sans cadre, aligne a
// gauche, trois quetes au plus, DEUX lignes par quete comme WoW (12/12, revue du maitre) : le titre (couleur du genre),
// puis en retrait l'etape en cours et son compte (« Déchus tués 3/8 ») ; le compte n'est jamais coupe.
constexpr int TrackWidth = 200;

// Une quete active avance (objet ramasse, monstre tue, etape franchie ; 12/12, comme WoW) : elle passe EN TETE du suivi ;
// hors suivi, elle y entre et la plus ancienne NON epinglee sort (trois epinglees : elle n'entre pas, rien ne sort) ; sa
// ligne d'etape s'eclaire 2 s. L'avancement se lit dans l'etape en cours (texte, compte, a rendre), relu 4 fois par
// seconde : une quete qui vient d'etre prise n'avance pas encore.
std::map<std::string, std::string> StepSeen;
bool StepSeenPrimed = false;
std::string FlashId;
uint32_t FlashUntil = 0;

void PromoteTracked(const std::vector<JournalEntry> &entries, const std::string &id)
{
	std::vector<TrackItem> items = TrackedItems(entries);
	DropFinished(items, entries);
	auto it = std::find_if(items.begin(), items.end(), [&](const TrackItem &item) { return item.id == id; });
	TrackItem item { id, false };
	if (it != items.end()) {
		item = *it;
		items.erase(it);
	} else if (items.size() >= static_cast<size_t>(TrackMax)) {
		auto loose = std::find_if(items.rbegin(), items.rend(), [](const TrackItem &i) { return !i.pinned; });
		if (loose == items.rend()) {
			RetroCoreLogInfo("Haven UI: quest " + id + " advanced, three pinned quests: not tracked.");
			return;
		}
		RetroCoreLogInfo("Haven UI: quest " + loose->id + " leaves the tracker.");
		items.erase(std::next(loose).base());
	}
	items.insert(items.begin(), item);
	const std::string value = SaveTracked(items);
	RetroCoreLogInfo("Haven UI: quest " + id + " advanced, first in the tracker (" + value + ").");
}

void UpdateTrackProgress(uint32_t now)
{
	const std::vector<JournalEntry> entries = JournalEntries();
	std::map<std::string, std::string> seen;
	for (const JournalEntry &e : entries) {
		if (e.done || e.id.empty()) continue;
		const Step step = CurrentStep(e);
		seen[e.id] = step.text + "|" + step.count + (e.toReturn ? "|R" : "");
	}
	if (StepSeenPrimed) {
		for (const auto &[id, sig] : seen) {
			const auto before = StepSeen.find(id);
			if (before == StepSeen.end() || before->second == sig) continue;
			PromoteTracked(entries, id);
			FlashId = id;
			FlashUntil = now + 2000;
		}
	}
	StepSeen = std::move(seen);
	StepSeenPrimed = true;
}

void DrawTracker(const Surface &out, int top)
{
	const std::vector<JournalEntry> entries = JournalEntries();
	const std::vector<std::string> ids = TrackedIds(entries);
	const int x = std::min(NearX(out), out.w() - 6 - TrackWidth); // le bord gauche de PROCHES (cible 204)
	const int width = out.w() - 6 - x;
	int y = top;
	for (const std::string &id : ids) {
		auto it = std::find_if(entries.begin(), entries.end(), [&](const JournalEntry &e) { return e.id == id && !e.done; });
		if (it == entries.end()) continue;
		KindIcon(out, { x, y + 3 }, *it);
		SmallLine(out, it->title, { x + 11, y }, width - 11, KindColor(*it));
		y += SmallPitch;
		const Step step = CurrentStep(*it);
		const int countW = step.count.empty() ? 0 : SmallWidth(step.count) + 5;
		const std::string text = SmallFit(step.text, width - 19 - countW);
		// Etape qui vient d'avancer : en blanc, clignotante (4 fois par seconde) pendant 2 s.
		const uint32_t now = SDL_GetTicks();
		const bool flash = it->id == FlashId && now < FlashUntil && ((FlashUntil - now) / 250) % 2 == 0;
		const UiFlags stepColor = flash ? UiFlags::ColorWhite : it->toReturn ? UiFlags::ColorGold : UiFlags::ColorWhitegold;
		DrawString(out, text, Rectangle { { x + 19, y }, Size { width - 19, 12 } }, { .flags = stepColor | UiFlags::Outlined, .spacing = 1 });
		if (!step.count.empty())
			DrawString(out, Small(step.count), Rectangle { { x + 19 + GetLineWidth(text, GameFont12, 1) + 5, y }, Size { countW, 12 } },
			    { .flags = UiFlags::ColorWhite | UiFlags::Outlined, .spacing = 1 });
		y += SmallPitch + 3;
	}
}

// ---------------------------------------------------------------- journal facon WoW (11/12) : LISTE puis FICHE
// Dans le panneau natif des quetes (bouton QUETES, touche Q) : liste rangee par categorie, curseur, A ouvre la fiche,
// Y ajoute ou retire du suivi, B ferme (fiche : B revient a la liste) ; souris : un clic sur une ligne ouvre sa fiche,
// boutons SUIVRE et RETOUR dans la fiche.
std::string JournalSheet;                                   // id de la quete dont la fiche est ouverte, vide : la liste
std::vector<std::pair<Rectangle, int>> JournalRowRects;     // lignes visibles de la liste (clic)
Rectangle JournalTrackButton {}, JournalBackButton {};      // boutons de la fiche
int JournalScroll = 0;

// Vide le panneau (le cadre de pierre natif reste) : 257 de large a partir de x 32 du panneau, comme le journal natif.
// 12/12 (user sur le 1249f, captures 211 et 212 : « c'est colle en haut et en bas ») : l'interieur noir du cadre va de
// y 25 a 326 (mesure au banc) ; le titre commence a 28 (ses lettres a 30, 5 px d'air) et l'aide finit a 322 (ses
// lettres a 320, 6 px d'air), au lieu de 22 et 318 (lettres sur le filet dore).
constexpr int JX = 32, JTop = 28, JHeight = 294, JWidth = 257;
// Intertitre (OBJECTIFS, RECOMPENSE, categories de la liste ; 12/12, captures 211 et 212 : « les separateurs sont colles
// au texte », titres « tranches par le filet » et « plus petits que le reste ») : 3 px d'air, le titre a la taille du
// texte (police 12, pas la petite), le filet 3 px sous le bas des lettres, 4 px avant la ligne suivante.
constexpr int HeaderH = 22;

Point JP(int x, int y)
{
	return GetPanelPosition(UiPanels::Quest, { x, y });
}

void JournalHeader(const Surface &out, const std::string &text, int y)
{
	DrawString(out, Fit(text, JWidth - 4), Rectangle { JP(JX + 2, y + 3), Size { JWidth - 4, 12 } }, { .flags = UiFlags::ColorGold, .spacing = 1 });
	DrawHorizontalLine(out, JP(JX + 2, y + 3 + 14), JWidth - 6, GoldDark);
}

// Colonne d'avancement de la liste : assez large pour « 12/20 » et pour « a rendre » dans la langue du jeu (12/12).
int ProgressColumnWidth()
{
	return std::max(SmallWidth("00/00"), SmallWidth(T("jl_return"))) + 2;
}
int SheetScroll = 0;               // fiche : premiere ligne visible
int SheetLines = 0, SheetRoom = 0; // fiche : lignes du contenu, lignes visibles

void DrawJournalList(const Surface &out, const std::vector<JournalEntry> &entries)
{
	const int count = static_cast<int>(entries.size());
	const int active = static_cast<int>(std::count_if(entries.begin(), entries.end(), [](const JournalEntry &e) { return e.haven && !e.done; }));
	const int ProgressColumn = ProgressColumnWidth();
	DrawString(out, Tf("jl_title", active, RetroQuetesActivesMax()), Rectangle { JP(JX, JTop), Size { JWidth, 14 } }, { .flags = UiFlags::ColorGold | UiFlags::AlignCenter, .spacing = 1 });
	JournalRowRects.clear();
	if (count == 0) {
		DrawString(out, T("q_none"), Rectangle { JP(JX, JTop + JHeight / 2 - 6), Size { JWidth, 14 } }, { .flags = UiFlags::ColorWhitegold | UiFlags::AlignCenter });
		return;
	}
	JournalSelected = std::clamp(JournalSelected, 0, count - 1);
	// Lignes a dessiner : intertitre de categorie (15 px) puis les quetes (13 px).
	struct Visual {
		int entry; // -1 : intertitre
		int category;
		int y, h;
	};
	std::vector<Visual> visuals;
	int y = 0, category = -1;
	for (int i = 0; i < count; i++) {
		if (entries[i].category != category) {
			category = entries[i].category;
			visuals.push_back({ -1, category, y, HeaderH });
			y += HeaderH;
		}
		visuals.push_back({ i, category, y, 13 });
		y += 13;
	}
	const int listTop = JTop + 20, listHeight = JHeight - 20 - 16;
	int selectedY = 0;
	for (const Visual &v : visuals)
		if (v.entry == JournalSelected) selectedY = v.y;
	if (selectedY < JournalScroll) JournalScroll = std::max(0, selectedY - HeaderH);
	if (selectedY + 13 > JournalScroll + listHeight) JournalScroll = selectedY + 13 - listHeight;
	JournalScroll = std::clamp(JournalScroll, 0, std::max(0, y - listHeight));
	const std::vector<std::string> tracked = TrackedIds(entries);
	const Point mouse = MousePosition;
	for (const Visual &v : visuals) {
		const int vy = listTop + v.y - JournalScroll;
		if (vy < listTop || vy + v.h > listTop + listHeight + 1) continue;
		if (v.entry < 0) {
			JournalHeader(out, T("jl_cat" + std::to_string(v.category)), vy);
			continue;
		}
		const JournalEntry &e = entries[v.entry];
		const Rectangle row { JP(JX, vy), Size { JWidth, 13 } };
		JournalRowRects.emplace_back(row, v.entry);
		if (row.contains(mouse) && ControlMode == ControlTypes::KeyboardAndMouse) JournalSelected = v.entry;
		const bool marked = v.entry == JournalSelected;
		if (marked) {
			// Curseur ▶ (triangle dore de 4 x 7)
			const Point c = JP(JX + 2, vy + 2);
			for (int r = 0; r < 4; r++) DrawVerticalLine(out, c + Displacement { r, r }, 7 - 2 * r, GoldLight);
		}
		KindIcon(out, JP(JX + 10, vy + 2), e);
		// (12/12, revue du maitre) UNE valeur d'avancement, alignee a droite dans une colonne FIXE ; la coche du suivi juste
		// avant elle ; le titre coupe avec « .. » avant la coche, jamais dessous.
		const std::string progress = ShortProgress(e);
		const bool isTracked = !e.done && IsTracked(tracked, e.id);
		const UiFlags titleColor = e.done ? UiFlags::ColorWhitegold : marked ? UiFlags::ColorWhite : UiFlags::ColorWhitegold;
		SmallLine(out, e.title, JP(JX + 21, vy), JWidth - 21 - ProgressColumn - 12, titleColor);
		if (!progress.empty())
			DrawString(out, SmallFit(progress, ProgressColumn), Rectangle { JP(JX + JWidth - ProgressColumn - 2, vy), Size { ProgressColumn, 12 } },
			    { .flags = (e.toReturn ? UiFlags::ColorGold : UiFlags::ColorWhitegold) | UiFlags::AlignRight | UiFlags::Outlined, .spacing = 1 });
		if (isTracked) {
			// Suivie : une coche doree avant la colonne d'avancement.
			const Point k = JP(JX + JWidth - ProgressColumn - 11, vy + 4);
			for (int t = 0; t < 3; t++) out[k + Displacement { t, 2 + t }] = GoldLight;
			for (int t = 0; t < 5; t++) out[k + Displacement { 2 + t, 4 - t }] = GoldLight;
		}
	}
	if (JournalScroll > 0) Line(out, "^", JP(JX + JWidth - 10, listTop - 10), 10, UiFlags::ColorGold);
	if (JournalScroll + listHeight < y) Line(out, "v", JP(JX + JWidth - 10, listTop + listHeight - 4), 10, UiFlags::ColorGold);
	const bool note = SDL_GetTicks() < JournalNoteUntil;
	DrawString(out, Small(note ? JournalNote : T("jl_hint")), Rectangle { JP(JX, JTop + JHeight - 12), Size { JWidth, 12 } },
	    { .flags = (note ? UiFlags::ColorRed : UiFlags::ColorWhitegold) | UiFlags::AlignCenter | UiFlags::KerningFitSpacing, .spacing = 1 });
}

void CheckBox(const Surface &out, Point at, bool checked)
{
	DrawHorizontalLine(out, at, 7, GoldDark);
	DrawHorizontalLine(out, at + Displacement { 0, 6 }, 7, GoldDark);
	DrawVerticalLine(out, at, 7, GoldDark);
	DrawVerticalLine(out, at + Displacement { 6, 0 }, 7, GoldDark);
	if (!checked) return;
	for (int t = 0; t < 3; t++) out[at + Displacement { 1 + t, 3 + t }] = GoldLight;
	for (int t = 0; t < 5; t++) out[at + Displacement { 3 + t, 5 - t - 1 }] = GoldLight;
}

// Fiche (12/12, revue du maitre) : tout le texte se lit ; ce qui depasse defile (croix haut/bas, fleches ^ v).
struct SheetLine {
	int kind; // 0 intertitre, 1 objectif (case), 2 suite d'objectif, 3 texte
	std::string text, count;
	bool done = false;
	UiFlags color = UiFlags::ColorWhitegold;
};

void DrawJournalSheet(const Surface &out, const std::vector<JournalEntry> &entries, const JournalEntry &e)
{
	int y = JTop;
	const int x = JX + 4, w = JWidth - 8;
	DrawString(out, Fit(e.title, w), Rectangle { JP(x, y), Size { w, 14 } }, { .flags = UiFlags::ColorWhite, .spacing = 1 });
	y += 15;
	if (!e.giverName.empty()) {
		// Le lieu n'est jamais coupe (12/12, capture 211 : « Cabane d'Adr.. ») : trop long, il passe a la ligne.
		const std::string given = e.place.empty() ? Tf("jl_given_short", e.giverName) : Tf("jl_given", e.giverName, e.place);
		if (e.place.empty() || SmallWidth(given) <= w) {
			SmallLine(out, given, JP(x, y), w, UiFlags::ColorWhitegold);
			y += 13;
		} else {
			SmallLine(out, Tf("jl_given_short", e.giverName), JP(x, y), w, UiFlags::ColorWhitegold);
			SmallLine(out, e.place, JP(x, y + 11), w, UiFlags::ColorWhitegold);
			y += 24;
		}
	}
	const auto split = [](const std::string &wrap) {
		std::vector<std::string> parts;
		size_t start = 0;
		while (start <= wrap.size()) {
			size_t end = wrap.find('\n', start);
			if (end == std::string::npos) end = wrap.size();
			parts.push_back(wrap.substr(start, end - start));
			start = end + 1;
		}
		return parts;
	};
	std::vector<SheetLine> lines;
	lines.push_back({ 0, T("jl_objectives") });
	std::vector<RetroQuetesObjective> objectives = e.objectives;
	if (objectives.empty() && !e.objective.empty()) objectives.push_back(Objective(e.objective, 0, 0, e.done));
	if (!e.giverName.empty() && e.haven) objectives.push_back(Objective(Tf("jl_back_to", e.giverName), 0, 0, e.done));
	for (const RetroQuetesObjective &o : objectives) {
		const std::string count = o.need > 0 ? std::to_string(std::min(o.have, o.need)) + "/" + std::to_string(o.need) : std::string();
		const int countW = count.empty() ? 0 : SmallWidth(count) + 4;
		const std::vector<std::string> parts = split(WordWrapString(Small(o.text), w - 12 - countW, GameFont12, 1));
		for (size_t k = 0; k < parts.size(); k++)
			lines.push_back({ k == 0 ? 1 : 2, parts[k], k == 0 ? count : std::string(), o.done, o.done ? UiFlags::ColorWhitegold : UiFlags::ColorWhite });
	}
	if (!e.story.empty()) {
		lines.push_back({ 3, std::string() });
		for (const std::string &part : split(WordWrapString("\xC2\xAB " + e.story + " \xC2\xBB", w, GameFont12, 1)))
			lines.push_back({ 3, part, {}, false, UiFlags::ColorWhitegold });
	}
	std::string reward;
	if (e.gold > 0) reward += Tf("jl_gold", e.gold);
	if (e.xp > 0) reward += (reward.empty() ? "" : ", ") + Tf("jl_xp", e.xp);
	if (!e.rewardItem.empty()) reward += (reward.empty() ? "" : ", ") + e.rewardItem;
	if (!reward.empty() || !e.after.empty()) {
		lines.push_back({ 0, T("jl_reward") });
		if (!reward.empty())
			for (const std::string &part : split(WordWrapString(reward, w, GameFont12, 1))) lines.push_back({ 3, part, {}, false, UiFlags::ColorGold });
		if (!e.after.empty())
			for (const std::string &part : split(WordWrapString(e.after, w, GameFont12, 1))) lines.push_back({ 3, part, {}, false, UiFlags::ColorWhitegold });
	}
	// Zone qui defile : du haut du contenu aux boutons ; une ligne = 12 pixels (intertitre HeaderH).
	const int buttonsY = JTop + JHeight - 34;
	const int areaTop = y, areaBottom = buttonsY - 2;
	const auto heightOf = [](const SheetLine &l) { return l.kind == 0 ? HeaderH : l.kind == 3 && l.text.empty() ? 4 : 12; };
	SheetLines = static_cast<int>(lines.size());
	// Lignes visibles depuis SheetScroll ; le defilement s'arrete quand la derniere ligne est visible.
	int lastStart = SheetLines - 1;
	for (int used = 0; lastStart >= 0; lastStart--) {
		used += heightOf(lines[lastStart]);
		if (used > areaBottom - areaTop) {
			lastStart++;
			break;
		}
	}
	lastStart = std::max(lastStart, 0);
	SheetScroll = std::clamp(SheetScroll, 0, lastStart);
	SheetRoom = lastStart; // > 0 : il y a a defiler
	int ly = areaTop;
	int shown = SheetScroll;
	for (int i = SheetScroll; i < SheetLines; i++) {
		const SheetLine &l = lines[i];
		const int h = heightOf(l);
		if (ly + h > areaBottom) break;
		if (l.kind == 0) {
			JournalHeader(out, l.text, ly);
		} else if (l.kind == 1 || l.kind == 2) {
			if (l.kind == 1) CheckBox(out, JP(x, ly + 2), l.done);
			DrawString(out, l.text, Rectangle { JP(x + 11, ly), Size { w - 12, 12 } }, { .flags = l.color | UiFlags::Outlined, .spacing = 1 });
			if (!l.count.empty())
				DrawString(out, Small(l.count), Rectangle { JP(x + w - 40, ly), Size { 40, 12 } },
				    { .flags = (l.done ? UiFlags::ColorGold : UiFlags::ColorWhite) | UiFlags::AlignRight | UiFlags::Outlined, .spacing = 1 });
		} else if (!l.text.empty()) {
			DrawString(out, l.text, Rectangle { JP(x, ly), Size { w, 12 } }, { .flags = l.color, .spacing = 1 });
		}
		ly += h;
		shown = i + 1;
	}
	if (SheetScroll > 0) Line(out, "^", JP(JX + JWidth - 10, areaTop - 2), 10, UiFlags::ColorGold);
	if (shown < SheetLines) Line(out, "v", JP(JX + JWidth - 10, areaBottom - 10), 10, UiFlags::ColorGold);
	// Boutons a la largeur de leur texte (« NE PLUS SUIVRE », « DEJAR DE SEGUIR »...), jamais tronques.
	const bool tracked = IsTracked(TrackedIds(entries), e.id);
	const std::string trackText = T(tracked ? "jl_untrack" : "jl_track");
	const int trackW = std::max(GetLineWidth(T("jl_untrack"), GameFont12, 1), GetLineWidth(T("jl_track"), GameFont12, 1)) + 14;
	const int backW = GetLineWidth(T("jl_back"), GameFont12, 1) + 20;
	JournalTrackButton = Rectangle { JP(JX + 6, buttonsY + 4), Size { std::min(trackW, JWidth - backW - 18), 16 } };
	JournalBackButton = Rectangle { JP(JX + JWidth - 6 - backW, buttonsY + 4), Size { backW, 16 } };
	if (!e.done) Button(out, JournalTrackButton, trackText, false, true);
	Button(out, JournalBackButton, T("jl_back"), false, true);
	const bool note = SDL_GetTicks() < JournalNoteUntil;
	DrawString(out, Small(note ? JournalNote : T("jl_hint_sheet")), Rectangle { JP(JX, JTop + JHeight - 12), Size { JWidth, 12 } },
	    { .flags = (note ? UiFlags::ColorRed : UiFlags::ColorWhitegold) | UiFlags::AlignCenter, .spacing = 1 });
}

const JournalEntry *SheetEntry(const std::vector<JournalEntry> &entries)
{
	if (JournalSheet.empty()) return nullptr;
	for (const JournalEntry &e : entries)
		if (e.id == JournalSheet) return &e;
	return nullptr;
}

void JournalOpenSheet(const std::vector<JournalEntry> &entries)
{
	if (JournalSelected < 0 || JournalSelected >= static_cast<int>(entries.size())) return;
	JournalSheet = entries[JournalSelected].id;
	SheetScroll = 0;
	PlaySFX(SfxID::MenuSelect);
}

void JournalTrackCurrent()
{
	const std::vector<JournalEntry> entries = JournalEntries();
	if (const JournalEntry *e = SheetEntry(entries); e != nullptr) {
		ToggleTrack(entries, *e);
		return;
	}
	if (JournalSelected >= 0 && JournalSelected < static_cast<int>(entries.size())) ToggleTrack(entries, entries[JournalSelected]);
}

} // namespace

// ---------------------------------------------------------------- recapitulatif d'expedition (10/12)
// recap.json (API, expedition jouee ailleurs : groupe, relance) : montre une fois a l'arrivee au havre, puis renomme
// recap.seen.json. Le coeur montre le sien au retour d'une expedition sans relance (RetroHavenUiShowRecap).
void ReadRecapFile()
{
	if (U.recapOpen) return;
	JsonValue root;
	bool gone = false;
	if (!ReadIfChanged("recap.json", root, gone)) return;
	RetroRecap r;
	// Deux formes (ETUDE.md, contrat v1) : celle de l'API (before/after/gained/depth/items_new, champs inconnus = null) et
	// celle du coeur (hero.level_before..., items, deepest). Un champ absent ou null ne s'affiche pas.
	r.id = TextOr(root, "id");
	if (r.id.empty() && (root.Get("session") != nullptr || root.Get("t") != nullptr)) r.id = "api-" + TextOr(root, "session") + "-" + TextOr(root, "t");
	if (r.id.empty() || U.recapSeen.count(r.id) != 0) return;
	r.source = TextOr(root, "source");
	if (r.source.empty()) r.source = "api";
	r.end = TextOr(root, "end");
	if (r.end.empty()) r.end = "group_return";
	r.door = TextOr(root, "door");
	r.startLevel = NumberOr(root, "start_level", 0);
	r.deepest = NumberOr(root, "deepest", NumberOr(root, "depth", 0));
	r.durationS = NumberOr(root, "duration_s", -1);
	r.kills = NumberOr(root, "kills", -1);
	const Player *hero = MyPlayer;
	const int heroLevel = hero != nullptr ? hero->getCharacterLevel() : 0;
	const int64_t heroXp = hero != nullptr ? static_cast<int64_t>(hero->_pExperience) : 0;
	const int64_t heroGold = hero != nullptr ? static_cast<int64_t>(hero->_pGold) : 0;
	r.levelBefore = r.levelAfter = heroLevel;
	r.xpBefore = r.xpAfter = heroXp;
	r.goldBefore = r.goldAfter = heroGold;
	if (const JsonValue *before = root.Get("before"); before != nullptr && before->kind == JsonValue::Object) {
		// Forme de l'API : apres = `after`, sinon le heros charge (celui qui vient d'etre depose).
		const JsonValue *after = root.Get("after");
		const bool hasAfter = after != nullptr && after->kind == JsonValue::Object;
		r.levelAfter = hasAfter ? NumberOr(*after, "level", heroLevel) : heroLevel;
		r.xpAfter = hasAfter ? Int64Or(*after, "experience", heroXp) : heroXp;
		r.goldAfter = hasAfter ? Int64Or(*after, "gold", heroGold) : heroGold;
		r.levelBefore = NumberOr(*before, "level", r.levelAfter);
		r.xpBefore = Int64Or(*before, "experience", r.xpAfter);
		r.goldBefore = Int64Or(*before, "gold", r.goldAfter);
	} else if (const JsonValue *own = root.Get("hero"); own != nullptr && own->kind == JsonValue::Object && own->Get("level_before") != nullptr) {
		r.levelBefore = NumberOr(*own, "level_before", heroLevel);
		r.levelAfter = NumberOr(*own, "level_after", r.levelBefore);
		r.xpBefore = Int64Or(*own, "xp_before", heroXp);
		r.xpAfter = Int64Or(*own, "xp_after", r.xpBefore);
		r.goldBefore = Int64Or(*own, "gold_before", heroGold);
		r.goldAfter = Int64Or(*own, "gold_after", r.goldBefore);
	}
	const JsonValue *items = root.Get("items_new");
	if (items == nullptr || items->kind != JsonValue::Array) items = root.Get("items");
	if (items != nullptr && items->kind == JsonValue::Array) {
		for (const JsonValue &item : items->items) {
			if (r.items.size() >= 8) {
				r.itemsMore++;
				continue;
			}
			if (item.kind == JsonValue::String) {
				r.items.push_back({ item.text, 0 });
			} else if (item.kind == JsonValue::Object) {
				const std::string quality = TextOr(item, "quality");
				r.items.push_back({ TextOr(item, "name"), quality == "unique" ? 2 : quality == "magic" ? 1 : 0 });
			}
		}
	}
	r.itemsMore += NumberOr(root, "items_more", 0);
	auto addQuest = [&](const JsonValue &quest, const char *state) {
		if (r.quests.size() >= 6) return;
		if (quest.kind == JsonValue::String && !quest.text.empty())
			r.quests.push_back({ quest.text, {}, state });
		else if (quest.kind == JsonValue::Object) {
			const std::string own = TextOr(quest, "state");
			r.quests.push_back({ TextOr(quest, "label"), TextOr(quest, "label_key"), own.empty() ? state : own });
		}
	};
	if (const JsonValue *quests = root.Get("quests"); quests != nullptr) {
		if (quests->kind == JsonValue::Array) {
			for (const JsonValue &quest : quests->items) addQuest(quest, "done");
		} else if (quests->kind == JsonValue::Object) {
			if (const JsonValue *done = quests->Get("completed"); done != nullptr && done->kind == JsonValue::Array)
				for (const JsonValue &quest : done->items) addQuest(quest, "done");
			if (const JsonValue *started = quests->Get("started"); started != nullptr && started->kind == JsonValue::Array)
				for (const JsonValue &quest : started->items) addQuest(quest, "active");
		}
	}
	U.recap = r;
	U.recapOpen = true;
	U.recapFromFile = true;
	RetroCoreLogInfo("Haven UI: recap.json " + r.id + " shown.");
}

void CloseRecap()
{
	if (!U.recapOpen) return;
	U.recapOpen = false;
	U.recapSeen.insert(U.recap.id);
	if (U.recapFromFile && !U.root.empty()) {
		std::error_code error;
		const auto from = U.root / "recap.json", to = U.root / "recap.seen.json";
#ifdef _WIN32
		MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING);
#else
		std::filesystem::rename(from, to, error);
#endif
	}
	U.recapFromFile = false;
	RetroCoreLogInfo("Haven UI: recap " + U.recap.id + " closed.");
}

std::string Signed(int64_t value)
{
	return (value > 0 ? "+" : "") + FormatInteger(value);
}

void DrawRecap(const Surface &out)
{
	const RetroRecap &r = U.recap;
	DrawQTextBack(out);
	const Point ui = GetUIRectangle().position;
	const int x = ui.x + 40, w = 560;
	int y = ui.y + 36;
	DrawString(out, T("recap_title"), Rectangle { { x, y }, { w, 12 } }, { .flags = UiFlags::ColorGold | UiFlags::AlignCenter, .spacing = 2 });
	y += 18;
	std::string end;
	if (r.end == "death")
		end = Tf("recap_end_death", r.deepest > 0 ? r.deepest : r.startLevel);
	else if (r.end == "group_return" && RetroHavenUiPartySize() <= 1)
		end = T("recap_end_solo_return"); // le heros etait seul : « Vous etes de retour au havre. »
	else if (!r.end.empty())
		end = T("recap_end_" + r.end);
	if (end.rfind("recap_end_", 0) == 0) end.clear();
	if (!end.empty()) Line(out, end, { x, y }, w, UiFlags::ColorWhite | UiFlags::AlignCenter);
	y += 16;
	DrawHorizontalLine(out, { x + 20, y }, w - 40, GoldDark);
	y += 8;
	// Colonne de gauche : les chiffres ; colonne de droite : objets et quetes.
	const int lx = x + 10, lw = 270, vx = lx + 160, rx = x + 300, rw = 250;
	int ly = y;
	auto stat = [&](const std::string &label, const std::string &value, UiFlags color) {
		Line(out, label, { lx, ly }, 158, UiFlags::ColorGold);
		Line(out, value, { vx, ly }, lw - 160, color | UiFlags::AlignRight);
		ly += 16;
	};
	if (r.levelAfter > 0) {
		const std::string levels = r.levelAfter != r.levelBefore ? FormatInteger(r.levelBefore) + " > " + FormatInteger(r.levelAfter) : FormatInteger(r.levelAfter);
		stat(T("recap_level"), levels, r.levelAfter > r.levelBefore ? UiFlags::ColorWhitegold : UiFlags::ColorWhite);
	}
	stat(T("recap_xp"), Signed(r.xpAfter - r.xpBefore), UiFlags::ColorWhite);
	stat(T("recap_gold"), Signed(r.goldAfter - r.goldBefore), r.goldAfter < r.goldBefore ? UiFlags::ColorRed : UiFlags::ColorWhite);
	if (r.startLevel > 0) stat(T("recap_start"), Tf("recap_start_level", r.startLevel), UiFlags::ColorWhite);
	if (r.deepest > 0) stat(T("recap_depth"), FormatInteger(r.deepest), UiFlags::ColorWhite);
	if (r.kills >= 0) stat(T("recap_kills"), FormatInteger(r.kills), UiFlags::ColorWhite);
	if (r.durationS >= 0) {
		const int minutes = r.durationS / 60, seconds = r.durationS % 60;
		stat(T("recap_time"), minutes > 0 ? fmt::format("{} min {:02} s", minutes, seconds) : fmt::format("{} s", seconds), UiFlags::ColorWhite);
	}
	int ry = y;
	Line(out, T("recap_items"), { rx, ry }, rw, UiFlags::ColorGold);
	ry += 16;
	if (r.items.empty()) {
		Line(out, T("recap_no_items"), { rx + 8, ry }, rw - 8, UiFlags::ColorWhite);
		ry += 14;
	}
	for (const RetroRecapItem &item : r.items) {
		// Couleurs des objets de Diablo : blanc ordinaire, bleu magique, or unique.
		const UiFlags color = item.quality == 2 ? UiFlags::ColorWhitegold : item.quality == 1 ? UiFlags::ColorBlue : UiFlags::ColorWhite;
		Line(out, item.name, { rx + 8, ry }, rw - 8, color);
		ry += 14;
	}
	if (r.itemsMore > 0) {
		Line(out, Tf("recap_more_items", r.itemsMore), { rx + 8, ry }, rw - 8, UiFlags::ColorWhite);
		ry += 14;
	}
	if (!r.quests.empty()) {
		ry += 6;
		Line(out, T("recap_quests"), { rx, ry }, rw, UiFlags::ColorGold);
		ry += 16;
		for (const RetroRecapQuest &quest : r.quests) {
			const std::string label = !quest.label.empty() ? quest.label : KeyText(quest.labelKey);
			const std::string state = quest.state == "done" ? T("recap_quest_done") : quest.state == "active" ? T("recap_quest_active") : quest.state;
			Line(out, label + (state.empty() ? "" : " : " + state), { rx + 8, ry }, rw - 8, quest.state == "done" ? UiFlags::ColorWhitegold : UiFlags::ColorWhite);
			ry += 14;
		}
	}
	const int bottom = ui.y + 24 + 303 - 26;
	DrawHorizontalLine(out, { x + 20, bottom - 6 }, w - 40, GoldDark);
	Line(out, T("recap_close"), { x, bottom }, w, UiFlags::ColorGold | UiFlags::AlignCenter);
}

// ---------------------------------------------------------------- points d'appel
bool RetroHavenUiChatAvailable()
{
	return RetroHavenActive();
}

// Le panneau n'est recopie a l'ecran que quand le jeu le redessine (BlitScreen par morceaux) : un changement de la
// bouche (micro), du bouton (enfonce, ouvert) ou du compteur ne se voyait qu'a moitie (banc k13 du 11/12, croix a
// moitie effacee). L'etat change : tout est redessine a l'image suivante. 12/12 (revue v10 du maitre) : la demande se
// fait ICI, dans la boucle du jeu, avant DrawAndBlit ; faite pendant le dessin du panneau, elle etait effacee par le
// RedrawComplete() de la fin du meme DrawAndBlit, et la bouche restait barree tant que la saisie etait ouverte.
static void RedrawPanelWhenChanged()
{
	const bool mic = U.voiceChannel != "off" && !U.voiceChannel.empty() && U.voiceMic == "on";
	const int key = (mic ? 1 : 0) | (SDL_GetTicks() < U.bubbleDownUntil ? 2 : 0) | (U.chatShown || talkflag ? 4 : 0) | (std::min(U.unread, 99) << 3);
	static int lastKey = -1;
	if (key != lastKey) {
		lastKey = key;
		RedrawEverything();
	}
}

void RetroHavenUiUpdate()
{
	if (!RetroHavenActive() || MyPlayer == nullptr || RetroHavenPlaceId().empty()) return;
	if (!U.started) Start();
	RedrawPanelWhenChanged();
	const uint32_t now = SDL_GetTicks();
	if (now - U.lastPoll < PollMs) return;
	U.lastPoll = now;
	ReadParty();
	ReadVote();
	ReadChat();
	ReadInspect();
	ReadRecapFile();
	UpdateTrackProgress(now);
	// L'invitation expiree est declinee par la borne qui l'a recue (contrat 5.7).
	const int64_t epoch = EpochMs();
	for (auto it = U.invites.begin(); it != U.invites.end();) {
		if (it->expiresMs > 0 && epoch > it->expiresMs) {
			PartyCommand("decline", Field("id", it->id));
			U.declined.insert(it->id);
			it = U.invites.erase(it);
		} else {
			++it;
		}
	}
	if (U.section == Section::Invite && U.invites.empty() && U.social) U.section = U.party.present ? Section::Group : Section::Near;
	if (U.section == Section::Exped && U.expedition.state != "proposed" && U.social) U.section = U.party.present ? Section::Group : Section::Near;
	if (U.menu && !U.menuIsMember) {
		const auto here = RetroHavenGhostsHere();
		U.targetGone = std::none_of(here.begin(), here.end(), [](const RetroHavenGhostView &g) { return g.id == U.menuTarget; });
	}
	if (!U.chatUserSet) U.chatShown = U.chatByMessage || U.party.present || !NearList().empty();
	// Saisie ouverte par ENTREE (barre native) : la discussion est ouverte (un seul etat, 10/12).
	if (talkflag && !U.chatShown) {
		U.chatShown = true;
		U.chatUserSet = true;
	}
	if (U.chatShown || talkflag) U.unread = 0;
	UpdateHails(now);
	RedrawPanelWhenChanged(); // micro ou compteur lus a l'instant : redessin des cette image
}

void RetroHavenUiDraw(const Surface &out)
{
	if (!RetroHavenActive() || !U.started || MyPlayer == nullptr || RetroHavenPlaceId().empty()) return;
	const Surface view = out.subregionY(0, std::min(out.h(), GetMainPanel().position.y));
	if (U.recapOpen) {
		DrawRecap(out);
		return;
	}
	if (NativeScreenOpen() && !U.dialog) return;
	if (U.dialog) {
		DrawCounters(view);
		DrawDialog(view);
		return;
	}
	LayEventBanner();
	// Panneaux natifs a gauche (personnage, quetes) ou a droite (inventaire, sorts) : on s'efface de ce cote.
	const bool leftBusy = chrflag || QuestLogIsOpen || IsStashOpen;
	const bool rightBusy = invflag || sbookflag;
	if (!leftBusy) {
		// Cible 204 du user (11/12) : le lieu en haut a gauche, le groupe dessous, sans cadre.
		const int top = DrawPlaceName(view);
		const int bottom = DrawGroup(view, top);
		DrawExpeditionPrompt(view, bottom);
		if (U.menu && U.section == Section::Group) DrawMenu(view, GroupTop + 13 + std::max(0, U.row) * GroupPitch);
	}
	if (!rightBusy) {
		const auto nearby = NearList();
		int bottom = DrawNear(view, nearby);
		if (U.menu && U.section != Section::Group) DrawMenu(view, 6 + 13 + std::max(0, U.row) * NearPitch);
		bottom = DrawInvite(view, std::max(bottom, 2));
		DrawInspect(view, bottom);
		// Suivi des quetes : sous PROCHES (ou a sa place) ; masque pendant les menus, le mode social et la saisie.
		const bool busy = U.menu || U.social || talkflag || spselflag || gmenu_is_active() || !U.invites.empty();
		if (!busy) DrawTracker(view, bottom == 0 ? 6 : bottom + 6);
	}
	if (!leftBusy) {
		DrawChat(view);
		if (U.vote.present && U.vote.state == "open" && FindChoice(U.vote.id) != nullptr && !U.social)
			SmallLine(view, T("vote_running"), { 8, Banner.empty() ? view.h() - 14 : BannerTop - 14 }, 300, UiFlags::ColorGold);
	}
	DrawEventBanner(view, leftBusy, rightBusy);
}

// Apres le panneau natif (sinon il recouvre le bouton : la bulle du 1112c etait invisible).
void RetroHavenUiDrawPanel(const Surface &out)
{
	if (!RetroHavenActive() || !U.started || MyPlayer == nullptr || RetroHavenPlaceId().empty()) return;
	DrawChatBubble(out);
}

bool RetroHavenUiChatOpen()
{
	return RetroHavenActive() && U.started && (U.chatShown || talkflag);
}

bool RetroHavenUiPanelClick(Point mouse)
{
	if (!RetroHavenActive() || !U.started || RetroHavenPlaceId().empty()) return false;
	if (QuestLogIsOpen && GetLeftPanel().contains(mouse)) return RetroHavenUiQuestlogClick(mouse); // journal (11/12)
	if (U.dialog) {
		// Dialogue a choix : un clic sur une ligne la choisit (comme A) ; ailleurs, rien (ni fermeture, ni pas du heros).
		for (const auto &[rect, row] : U.dialogRects) {
			if (!rect.contains(mouse)) continue;
			U.dialogRow = row;
			Navigate(Nav::Ok);
			return true;
		}
		return true;
	}
	if (talkflag && ChannelSelectorRect().contains(mouse)) {
		// Le selecteur deroule TOUS, ZONE, GROUPE, PRIVE (et TABLE) dans le panneau (12/12) ; L/R les parcourent toujours.
		U.channelOpen = !U.channelOpen;
		U.channelRow = static_cast<int>(U.tab);
		U.quickOpen = false;
		return true;
	}
	if (talkflag && QuickSelectorRect().contains(mouse)) {
		U.quickOpen = !U.quickOpen;
		U.channelOpen = false;
		return true;
	}
	if (talkflag && U.channelOpen) {
		for (const auto &[rect, row] : U.channelRects) {
			if (!rect.contains(mouse)) continue;
			ChooseChannel(row);
			return true;
		}
		if (!ChatBubbleRect().contains(mouse)) {
			U.channelOpen = false;
			return true;
		}
	}
	if (talkflag && U.quickOpen) {
		for (const auto &[rect, row] : U.quickRects) {
			if (!rect.contains(mouse)) continue;
			U.quickRow = row;
			SendQuick(row);
			return true;
		}
		// Un clic hors de la liste la referme (le heros ne part pas vers le clic).
		if (!ChatBubbleRect().contains(mouse)) {
			U.quickOpen = false;
			return true;
		}
	}
	if (!ChatBubbleRect().contains(mouse)) return false;
	U.bubbleDownUntil = SDL_GetTicks() + 160;
	ToggleTyping(false);
	RetroCoreLogInfo(std::string("Haven UI: bubble clicked, chat ") + (talkflag ? "open." : "folded."));
	return true;
}

bool RetroHavenUiModal()
{
	return RetroHavenActive() && (U.social || U.dialog || U.recapOpen);
}

int RetroHavenUiPartySize()
{
	if (!RetroHavenActive() || !U.started || !U.party.present) return 0;
	return std::max(1, U.party.size);
}

void RetroHavenUiShowRecap(const RetroRecap &recap)
{
	if (!RetroHavenActive()) return;
	U.recap = recap;
	U.recapOpen = true;
	U.recapFromFile = false;
	// Les panneaux natifs se ferment : le recapitulatif est seul a l'ecran (comme un texte de quete).
	CloseInventory();
	CloseCharPanel();
	sbookflag = false;
	QuestLogIsOpen = false;
}

bool RetroHavenUiPadButton(ControllerButton button, bool up)
{
	if (!RetroHavenActive() || !U.started) return false;
	const int id = static_cast<int>(button);
	if (up) {
		if (U.heldButtons.erase(id) != 0) return true;
		return false;
	}
	const ControllerButton b = TranslateTo(GamepadType, button);
	auto consume = [&]() {
		U.heldButtons.insert(id);
		return true;
	};
	// Recapitulatif d'expedition : A (ou B) le ferme ; tout le reste est muet tant qu'il est ouvert.
	if (U.recapOpen) {
		if (b == ControllerButton_BUTTON_A || b == ControllerButton_BUTTON_B) CloseRecap();
		return consume();
	}
	if (NativeScreenOpen() && !U.dialog) return false;
	// Journal du havre ouvert (11/12) : Y ajoute ou retire du suivi ; B dans la fiche revient a la liste (A et la croix
	// restent au journal natif, qui appelle RetroHavenUiQuestlogEnter et RetroHavenUiQuestlogMove).
	if (QuestLogIsOpen && !PadMenuNavigatorActive) {
		if (b == ControllerButton_BUTTON_Y) {
			JournalTrackCurrent();
			return consume();
		}
		if (b == ControllerButton_BUTTON_B && RetroHavenUiQuestlogBack()) return consume();
		return false;
	}
	// START tenu (navigateur natif) : Y = mode social, B = discussion repliee ou depliee.
	if (PadMenuNavigatorActive) {
		if (b == ControllerButton_BUTTON_Y) {
			ToggleSocial();
			return consume();
		}
		if (b == ControllerButton_BUTTON_B) {
			ToggleTyping(true);
			return consume();
		}
		return false;
	}
	// Saisie ouverte : L / R changent de canal ; haut / bas parcourent les messages rapides, A envoie celui choisi
	// (liste fermee : le texte tape) ; B ferme la liste, puis replie tout.
	if (talkflag) {
		switch (b) {
		case ControllerButton_BUTTON_LEFTSHOULDER: CycleTab(-1); return consume();
		case ControllerButton_BUTTON_RIGHTSHOULDER: CycleTab(1); return consume();
		case ControllerButton_BUTTON_DPAD_UP: if (U.channelOpen) MoveChannel(-1); else MoveQuick(-1); return consume();
		case ControllerButton_BUTTON_DPAD_DOWN: if (U.channelOpen) MoveChannel(1); else MoveQuick(1); return consume();
		case ControllerButton_BUTTON_B:
			if (U.channelOpen) U.channelOpen = false;
			else if (U.quickOpen) U.quickOpen = false;
			else FoldChat();
			return consume();
		case ControllerButton_BUTTON_A:
			if (U.channelOpen) ChooseChannel(U.channelRow);
			else if (U.quickOpen) SendQuick(U.quickRow);
			else control_presskeys(SDLK_RETURN);
			return consume();
		default: return false;
		}
	}
	if (!U.social && !U.dialog) return false;
	if (b == ControllerButton_BUTTON_START || b == ControllerButton_BUTTON_BACK) return false; // navigateur natif (START + Y referme)
	if (U.dialog && b == ControllerButton_BUTTON_Y) {
		// Dialogue a choix (decision du 10/12, remplace la regle de l'action principale du paquet 1112c) : il s'ouvre
		// depuis « Parler a X », un menu natif ; il suit donc la regle des magasins de DevilutionX
		// (TranslateControllerButtonToGameMenuKey) : A ou Y choisit, B revient. Avant, le A qui ouvrait le sujet le
		// refermait au geste suivant.
		Navigate(Nav::Ok);
		return consume();
	}
	Nav nav;
	switch (b) {
	case ControllerButton_BUTTON_DPAD_UP: nav = Nav::Up; break;
	case ControllerButton_BUTTON_DPAD_DOWN: nav = Nav::Down; break;
	case ControllerButton_BUTTON_DPAD_LEFT: nav = Nav::Left; break;
	case ControllerButton_BUTTON_DPAD_RIGHT: nav = Nav::Right; break;
	case ControllerButton_BUTTON_A: nav = Nav::Ok; break;
	case ControllerButton_BUTTON_B: nav = Nav::Back; break;
	case ControllerButton_BUTTON_LEFTSHOULDER: nav = Nav::PrevTab; break;
	case ControllerButton_BUTTON_RIGHTSHOULDER: nav = Nav::NextTab; break;
	default: return consume(); // tout le reste est muet pendant le mode social
	}
	Navigate(nav);
	return consume();
}

bool RetroHavenUiPressKey(SDL_Keycode key)
{
	if (!RetroHavenActive() || !U.started) return false;
	if (U.recapOpen) {
		if (key == SDLK_RETURN || key == SDLK_KP_ENTER || key == SDLK_ESCAPE || key == SDLK_SPACE) CloseRecap();
		return true;
	}
	if (talkflag) {
		if (key == SDLK_TAB) {
			CycleTab(1);
			return true;
		}
		return false;
	}
	if (QuestLogIsOpen && !U.social && !U.dialog) {
		// Journal (11/12) : Y ou T suivre, Echap ou Retour arriere : de la fiche a la liste.
		if (key == SDLK_y || key == SDLK_t) {
			JournalTrackCurrent();
			return true;
		}
		if ((key == SDLK_ESCAPE || key == SDLK_BACKSPACE) && RetroHavenUiQuestlogBack()) return true;
	}
	if (!U.social && !U.dialog) {
		if (key == SDLK_o && !NativeScreenOpen()) {
			ToggleSocial();
			return true;
		}
		return false;
	}
	switch (key) {
	case SDLK_UP: Navigate(Nav::Up); return true;
	case SDLK_DOWN: Navigate(Nav::Down); return true;
	case SDLK_LEFT: Navigate(Nav::Left); return true;
	case SDLK_RIGHT: Navigate(Nav::Right); return true;
	case SDLK_RETURN:
	case SDLK_KP_ENTER: Navigate(Nav::Ok); return true;
	case SDLK_ESCAPE: Navigate(Nav::Back); return true;
	case SDLK_TAB: Navigate(Nav::NextTab); return true;
	case SDLK_o:
		if (!U.dialog) ToggleSocial();
		return true;
	default: return U.dialog; // le dialogue garde les touches
	}
}

std::string RetroHavenUiGillianLow(int requiredLevel)
{
	return Tf("gillian_low", requiredLevel);
}

int RetroHavenUiTalkKey(SDL_Keycode key, bool empty)
{
	if (!RetroHavenActive() || !U.started || !talkflag) return 0;
	switch (key) {
	case SDLK_ESCAPE:
		if (U.channelOpen) U.channelOpen = false;
		else if (U.quickOpen) U.quickOpen = false;
		else FoldChat();
		return 1;
	case SDLK_UP:
	case SDLK_DOWN:
		if (U.channelOpen) {
			MoveChannel(key == SDLK_UP ? -1 : 1);
			return 1;
		}
		// Fleche haut dans un champ vide : la liste des messages rapides ; liste ouverte : on la parcourt.
		if (!U.quickOpen && !empty) return 0; // l'historique natif des messages tapes
		MoveQuick(key == SDLK_UP ? -1 : 1);
		return 1;
	case SDLK_RETURN:
	case SDLK_KP_ENTER:
		if (U.channelOpen) {
			ChooseChannel(U.channelRow);
			return 1;
		}
		if (U.quickOpen && empty) {
			SendQuick(U.quickRow);
			return 1;
		}
		if (empty) {
			FoldChat();
			return 1;
		}
		return 2; // envoyer le texte tape, la saisie reste ouverte
	default: return 0;
	}
}

bool RetroHavenUiSendTyped(const char *typed)
{
	if (!RetroHavenActive()) return false;
	std::string text = typed != nullptr ? typed : "";
	if (text.empty()) return true;
	// Alias facon WoW : /z zone, /g ou /p groupe, /w Nom message, /r reponse.
	auto word = [&](size_t from) {
		const size_t end = text.find(' ', from);
		return end == std::string::npos ? text.substr(from) : text.substr(from, end - from);
	};
	if (text[0] == '/') {
		const std::string cmd = word(1);
		const size_t rest = std::min(text.size(), cmd.size() + 2);
		const std::string body = text.substr(rest);
		if (cmd == "z" || cmd == "zone" || cmd == "s") {
			SendSay("zone", body, {});
			return true;
		}
		if (cmd == "t" || cmd == "table" || cmd == "bar") {
			if (RetroTaverneHeroChannelKind().empty()) AddSystemLine(T("not_at_table"));
			else SendSay("table", body, {});
			return true;
		}
		if (cmd == "g" || cmd == "p" || cmd == "party" || cmd == "groupe") {
			if (!U.party.present) AddSystemLine(T("not_in_party"));
			else SendSay("party", body, {});
			return true;
		}
		if (cmd == "r") {
			if (U.lastWhisperFrom.empty()) AddSystemLine(T("talk_noone"));
			else SendSay("private", body, U.lastWhisperFrom);
			return true;
		}
		if (cmd == "w" || cmd == "whisper" || cmd == "chuchoter") {
			const std::string name = word(rest);
			const std::string message = rest + name.size() + 1 <= text.size() ? text.substr(std::min(text.size(), rest + name.size() + 1)) : std::string();
			std::string target;
			for (const RetroHavenGhostView &ghost : RetroHavenGhostsHere())
				if (Upper(ghost.name) == Upper(name)) target = ghost.id;
			for (const Member &member : U.party.members)
				if (Upper(member.name) == Upper(name)) target = member.heroId;
			if (target.empty()) {
				AddSystemLine(T("unknown_target"));
				return true;
			}
			U.privateTo = target;
			U.privateName = name;
			SendSay("private", message, target);
			return true;
		}
	}
	SendToCurrent(text);
	return true;
}

bool RetroHavenUiDrawTalk(const Surface &out, Point &text, int &textWidth, int &textHeight)
{
	if (!RetroHavenActive()) return false;
	const Point panel = GetMainPanel().position;
	// La zone centrale devient le poste de saisie (12/12, capture 213 du user). DrawTalkPan vient de poser le panneau de
	// saisie du multijoueur de Diablo (ctrlpan\talkpanl : grand cadre de texte, trois boutons VOICE et trois lignes des
	// joueurs, plus large que la boite d'info : 170 a 480) : c'est « l'ancienne interface » qui se voyait autour de
	// l'ancien fond noir (176-466 x 5-121) ; on remet le panneau ORDINAIRE de toute cette zone, puis on vide la loge de la
	// ceinture (les selecteurs) ; la boite d'info native, deja noire, recoit le champ et l'aide. Rien ne deborde.
	if (pBtmBuff && pBtmBuff->w() >= 481 && pBtmBuff->h() >= 16 + 4 + 116)
		out.BlitFrom(*pBtmBuff, SDL_Rect { 170, 16 + 4, 311, 116 }, panel + Displacement { 170, 4 });
	FillRect(out, panel.x + BeltX, panel.y + BeltY, BeltW, BeltH, 0);
	DrawSelector(out, ChannelSelectorRect(), SelectorLabel(), !U.channelOpen);
	DrawSelector(out, QuickSelectorRect(), T("quick_selector"), U.quickOpen);
	const Rectangle field = TalkFieldRect();
	if (!U.quickOpen && !U.channelOpen) Frame(out, field, true);
	// L'aide en entier (sans « .. ») : espacement serre plutot que coupe ; la bulle suit a droite.
	const char *hint = U.channelOpen ? "talk_hint_channel" : U.quickOpen ? "talk_hint_quick" : "talk_hint_panel";
	DrawString(out, T(hint), Rectangle { panel + Displacement { 189, 96 }, Size { 228, 12 } },
	    { .flags = UiFlags::ColorGold | UiFlags::KerningFitSpacing, .spacing = 0 });
	text = field.position + Displacement { 6, 4 };
	textWidth = field.size.width - 12;
	textHeight = field.size.height - 6;
	return true;
}

void RetroHavenUiDrawTalkOver(const Surface &out)
{
	if (!RetroHavenActive() || !talkflag) return;
	if (U.channelOpen) {
		DrawTalkList(out, ChannelCount(), std::clamp(U.channelRow, 0, ChannelCount() - 1), ChannelLabel, U.channelRects);
	} else if (U.quickOpen) {
		DrawTalkList(out, QuickCount, U.quickRow, [](int i) { return T("q" + std::to_string(i)); }, U.quickRects);
	}
}

bool RetroHavenUiPortal(int firstLevel)
{
	if (!RetroHavenActive() || !U.started || !U.party.present) return false;
	const int required = firstLevel <= 1 ? 1 : firstLevel <= 5 ? 8 : firstLevel <= 9 ? 13 : 17;
	return RetroHavenUiProposeDoor("portal_" + std::to_string(firstLevel <= 1 ? 1 : firstLevel), required);
}

std::string RetroHavenUiLevelNeeded(int requiredLevel)
{
	return Tf("level_needed", requiredLevel);
}

bool RetroHavenUiProposeDoor(const std::string &door, int requiredLevel)
{
	if (!RetroHavenActive() || !U.started || !U.party.present) return false;
	static uint32_t lastAt = 0;
	static std::string lastDoor;
	const uint32_t now = SDL_GetTicks();
	if (!U.party.youLeader) {
		if (now - lastAt > 2000) InitDiabloMsg(T("leader_door"));
		lastAt = now;
		return true;
	}
	if (lastDoor != door || now - lastAt > 2000) {
		if (U.expedition.state != "proposed" || U.expedition.door != door) {
			PartyCommand("choose", Field("door", door) + ",\"required_level\":" + std::to_string(requiredLevel));
			InitDiabloMsg(T("door_proposed"));
		}
	}
	lastDoor = door;
	lastAt = now;
	return true;
}

void RetroHavenUiOpenChoice(const std::string &id, std::function<void()> back)
{
	const ChoiceDef *def = FindChoice(id);
	if (!RetroHavenActive() || !U.started || def == nullptr) return;
	if (PartyVote()) {
		if (!U.party.youLeader) {
			if (U.vote.present && U.vote.id == id && U.vote.state == "open") {
				U.dialog = true;
				U.dialogBack = std::move(back);
				U.dialogId = id;
				U.dialogRow = 0;
				U.laterVote.clear();
			} else {
				InitDiabloMsg(T("leader_speaks"));
			}
			return;
		}
		if (!U.vote.present || U.vote.id != id || U.vote.state != "open") {
			std::string options = "\"options\":[";
			bool first = true;
			for (const ChoiceOption &option : def->options) {
				if (!option.branch) continue;
				if (!first) options += ',';
				options += party::JsonText(option.key);
				first = false;
			}
			options += "]";
			VoteCommand("open", Field("id", id) + "," + Field("quest", def->quest) + "," + options);
		}
	}
	U.dialog = true;
	U.dialogBack = std::move(back);
	U.dialogId = id;
	U.dialogRow = 0;
	U.reply = nullptr;
	U.soloPick.clear();
	U.laterVote.clear();
	U.social = false;
	U.menu = false;
}

void RetroHavenUiOnChoice(std::function<void(const std::string &id, const std::string &option)> callback)
{
	U.onChoice = std::move(callback);
}

// ---------------------------------------------------------------- signaux des quetes (10/12)
std::string RetroHavenUiText(std::string_view key)
{
	return T(key);
}

std::string RetroHavenUiGillianTaken(int captains)
{
	return Tf("gillian_taken", captains);
}

const uint8_t *RetroHavenUiPentTrn(HavenQuestKind kind, HavenQuestState state)
{
	// Les pentacles rouges du jeu (tout indice a dominante rouge) pris dans la rampe du genre, nuance pour nuance ;
	// a rendre : pleine clarte, a prendre ou prise : trois nuances plus sombres ; sujet epuise : gris.
	static std::array<std::array<uint8_t, 256>, 20> tables;
	std::array<uint8_t, 256> &trn = tables[static_cast<size_t>(kind) * 4 + static_cast<size_t>(state)];
	const int dim = state == HavenQuestState::ToReturn ? 0 : 3;
	for (int i = 0; i < 256; i++) {
		trn[i] = static_cast<uint8_t>(i);
		int shade = -1;
		if (i >= PAL16_RED && i < PAL16_RED + 16) shade = i - PAL16_RED;
		else if (i >= PAL8_RED && i < PAL8_RED + 8) shade = 2 * (i - PAL8_RED);
		else if (i > 0 && i < 128) {
			const SDL_Color &c = orig_palette[i];
			if (c.r > 40 && c.r * 2 > c.g * 3 && c.r * 2 > c.b * 3) shade = (255 - c.r) * 16 / 256;
		}
		if (shade < 0) continue;
		trn[i] = state == HavenQuestState::Done ? static_cast<uint8_t>(PAL16_GRAY + std::clamp(shade + 2, 0, 15)) : QuestShade(kind, shade + dim);
	}
	return trn.data();
}

uint8_t RetroHavenUiOutline(const std::string &npc, uint8_t native)
{
	if (!RetroHavenActive() || npc.empty()) return native;
	const Signal &signal = SignalOf(npc);
	if (!signal.any) return native;
	return QuestShade(signal.kind, signal.state == HavenQuestState::ToReturn ? 0 : 3);
}

std::string RetroHavenUiHoverQuest(const std::string &npc)
{
	if (!RetroHavenActive() || npc.empty()) return {};
	const Signal &signal = SignalOf(npc);
	if (!signal.any) return {};
	return T(signal.state == HavenQuestState::ToReturn ? "hover_waits" : "hover_needs");
}

std::vector<RetroHavenRune> RetroHavenUiRunes()
{
	std::vector<RetroHavenRune> runes;
	if (!RetroHavenActive()) return runes;
	for (const HavenFolkAt &folk : RetroHavenFolkAround()) {
		const Signal &signal = SignalOf(folk.id);
		if (signal.any) runes.push_back({ folk.tile, QuestShade(signal.kind, signal.state == HavenQuestState::ToReturn ? 0 : 4) });
	}
	return runes;
}

// ---------------------------------------------------------------- journal (bouton QUETES natif)

void RetroHavenUiQuestlogStart()
{
	JournalSelected = 0;
	JournalSheet.clear();
	JournalScroll = 0;
}

bool RetroHavenUiDrawQuestLog(const Surface &out)
{
	if (!RetroHavenActive()) return false;
	const std::vector<JournalEntry> entries = JournalEntries();
	if (const JournalEntry *e = SheetEntry(entries); e != nullptr) {
		JournalRowRects.clear();
		DrawJournalSheet(out, entries, *e);
		return true;
	}
	JournalSheet.clear();
	JournalTrackButton = JournalBackButton = Rectangle {};
	DrawJournalList(out, entries);
	return true;
}

bool RetroHavenUiQuestlogMove(int step)
{
	if (!RetroHavenActive()) return false;
	if (!JournalSheet.empty()) {
		// La fiche : la croix fait defiler le texte qui depasse (12/12).
		if (SheetRoom > 0) SheetScroll = std::clamp(SheetScroll + step, 0, SheetRoom);
		return true;
	}
	const int count = static_cast<int>(JournalEntries().size());
	if (count == 0) return true;
	JournalSelected = (std::max(JournalSelected, 0) + step + count) % count;
	PlaySFX(SfxID::MenuMove);
	return true;
}

bool RetroHavenUiQuestlogEnter()
{
	if (!RetroHavenActive()) return false;
	// A (ou Entree) : la fiche de la quete choisie ; dans la fiche, rien (B revient a la liste). Le journal reste ouvert.
	if (JournalSheet.empty()) JournalOpenSheet(JournalEntries());
	return true;
}

bool RetroHavenUiQuestlogBack()
{
	if (!RetroHavenActive() || !QuestLogIsOpen || JournalSheet.empty()) return false;
	JournalSheet.clear();
	PlaySFX(SfxID::MenuMove);
	return true;
}

bool RetroHavenUiQuestlogClick(Point mouse)
{
	if (!RetroHavenActive() || !QuestLogIsOpen) return false;
	if (!JournalSheet.empty()) {
		if (JournalTrackButton.contains(mouse)) JournalTrackCurrent();
		else if (JournalBackButton.contains(mouse)) RetroHavenUiQuestlogBack();
		return GetLeftPanel().contains(mouse);
	}
	for (const auto &[rect, entry] : JournalRowRects) {
		if (!rect.contains(mouse)) continue;
		JournalSelected = entry;
		JournalOpenSheet(JournalEntries());
		return true;
	}
	return GetLeftPanel().contains(mouse);
}

} // namespace devilution
