#pragma once
// NelfePlay (12/12, mesure des ralentissements du havre) : sonde du temps par image du moteur, INERTE sauf si la variable
// d'environnement NELFEPLAY_PERF=1 (ou =<n>, n >= 10 images par releve) est posee avant le chargement du coeur (bancs
// seulement). Toutes les 600 images du moteur (ou n),
// une ligne « Perf: » par poste au journal du coeur : moyenne, p95 et pire en millisecondes par image, et le nombre
// d'appels par image pour les compteurs. Aucun fichier ecrit, aucun cout sans la variable (un booleen lu une fois).

#include <cstdint>

namespace devilution {

enum RetroPerfSlot : int {
	PerfHavenUpdate,  // RetroHavenUpdate (quetes, musique, village, animations, evenements, fantomes)
	PerfUiUpdate,     // RetroHavenUiUpdate (fichiers du groupe, de la discussion)
	PerfLiveGroup,    // RetroLiveGroupUpdate
	PerfGameLoop,     // game_loop (pas du jeu, 20 par seconde)
	PerfDraw,         // DrawAndBlit (tout le dessin de l'image)
	PerfUiDraw,       // RetroHavenUiDraw (suivi, PROCHES, discussion, journal)
	PerfIni,          // lectures de haven\player.ini (temps, et nombre par image)
	PerfPresent,      // conversion de l'image pour le frontal
	PerfFloor,        // DrawFloor (sol de la vue)
	PerfTiles,        // DrawTileContent (murs, objets, habitants, heros, fantomes, recolte)
	PerfNames,        // RetroHavenDrawNames (noms au-dessus des tetes)
	PerfBlit,         // DrawMain (copie de l'image)
	PerfHvQuetes, PerfHvSiege, PerfHvMusique, PerfHvVillage, PerfHvAnims, PerfHvGalerie, PerfHvEvents, PerfHvFantomes, PerfHvHeros, // RetroHavenUpdate en detail
	PerfSlots
};

// Fil du frontal (retro_run) : attente de l'image du moteur, mixage du son (verrou du son compris), le reste.
enum RetroPerfMainSlot : int {
	PerfMainWait,    // attente de l'image du moteur (12 ms au plus)
	PerfMainMix,     // RetroCoreMixAudio : verrou du son, puis decodage et melange (SDL_audiolib)
	PerfMainRuntime, // RetroRuntimeMainFrame
	PerfMainNetwork, // PollNetwork
	PerfMainSlots
};

bool RetroPerfOn();
void RetroPerfAdd(RetroPerfSlot slot, uint64_t ns);
uint64_t RetroPerfNow();
// Fin du travail d'une image du moteur (entree de RetroCorePresent) et reprise apres l'attente du frontal.
void RetroPerfEngineFrameDone();
void RetroPerfEngineResumed();
void RetroPerfMainAdd(RetroPerfMainSlot slot, uint64_t ns);
// Debut et fin d'un retro_run (le temps entier du fil du frontal, sans les rappels du frontal qu'il appelle).
void RetroPerfMainBegin();
void RetroPerfMainEnd();

struct RetroPerfScope {
	RetroPerfSlot slot;
	uint64_t t0;
	explicit RetroPerfScope(RetroPerfSlot s)
	    : slot(s)
	    , t0(RetroPerfOn() ? RetroPerfNow() : 0)
	{
	}
	~RetroPerfScope()
	{
		if (t0 != 0) RetroPerfAdd(slot, RetroPerfNow() - t0);
	}
};

struct RetroPerfMainScope {
	RetroPerfMainSlot slot;
	uint64_t t0;
	explicit RetroPerfMainScope(RetroPerfMainSlot s)
	    : slot(s)
	    , t0(RetroPerfOn() ? RetroPerfNow() : 0)
	{
	}
	~RetroPerfMainScope()
	{
		if (t0 != 0) RetroPerfMainAdd(slot, RetroPerfNow() - t0);
	}
};

} // namespace devilution
