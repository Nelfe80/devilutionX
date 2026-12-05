#pragma once

// NelfePlay haven mode (devilutionx_nelfeplay_mode = haven).
//
// One player, alone in Tristram, with the NelfePlay hero given by the
// launcher (haven/hero.in, a native multiplayer hero archive). The other
// heroes present in the haven are drawn as ghosts from haven/ghosts.json:
// sprite of their class, name above, no collision, no interaction. The core
// writes haven/me.json (position, about 4 times a second), haven/hero.out and
// haven/hero.json (the hero after every notable change and at exit), and
// haven/portal.json when the hero steps on a dungeon entrance, which stays
// closed. Contract: E:\claude_travail\temp\havre\CONTRAT.md (NelfePlay).

#include <cstdint>
#include <string>

#include "engine/point.hpp"

namespace devilution {

struct Surface;

// Frontend thread, from retro_load_game. savePath is the game save folder
// (devilutionx-nelfeplay/diablo); the exchange folder is savePath/haven.
void RetroHavenConfigure(const std::string &savePath, bool active);
bool RetroHavenActive();
// Native save folder of the haven session (savePath/haven/native).
std::string RetroHavenNativePath();

// Engine thread.
// Installs hero.in as the native single player hero of this session and
// returns its save number. Fatal (with a message) when hero.in is unusable.
uint32_t RetroHavenInstallHero();
void RetroHavenUpdate();     // every game loop iteration
void RetroHavenGameEnded();  // when the game loop ends (exports the hero)
void RetroHavenStopping();   // RetroArch is unloading the core (exports the hero)
// Adventure: after each group save, the local hero (native multiplayer archive)
// is also published as adventure/hero.out + hero.json, the haven format.
void RetroHavenPublishAdventureHero(const std::string &directory, const std::string &heroArchive);
// A town trigger under the standing hero. Returns true: the trigger is a
// closed portal, handled here (portal.json, message, step back).
bool RetroHavenPortal(int dungeonLevel, Point stepBack);
bool RetroHavenWarpOpen(int dungeonLevel);
// Gamepad action button in town: a ghost within 2 tiles (and not farther than
// the targeted town character) is invited, or its invitation accepted
// (interact.json). Returns true when the action was used on a ghost.
bool RetroHavenInteract(int townerDistance);
// Renderer: ghosts standing on this tile, then their names over the view.
void RetroHavenDrawGhosts(const Surface &out, Point tilePosition, Point targetBufferPosition);
void RetroHavenDrawNames(const Surface &out, bool zoomed);

} // namespace devilution
