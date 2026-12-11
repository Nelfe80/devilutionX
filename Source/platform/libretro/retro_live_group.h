// NelfePlay (11/12) : groupe du havre parti en expedition SANS relancer RetroArch, par le netplay de RetroArch allume
// a chaud (module generique nelfeplay_netplay_live). Modified from upstream DevilutionX: see docs/NELFEPLAY.md.
#pragma once

#include <string>
#include <vector>

namespace devilution {

// Frontend thread, retro_load_game: the save path of the core, the content files (checkpoint) and the haven mode.
void RetroLiveGroupConfigure(const std::string &savePath, const std::vector<std::string> &contentFiles, bool haven);
// Engine thread, every iteration of the game loop (haven game and group game).
void RetroLiveGroupUpdate();
// Engine thread, every turn of the group lobby (retro_party.cpp WaitLoop): keeps live_status.json fresh; true when a
// "leave" order asks to give up the lobby.
bool RetroLiveGroupLobbyTick();
// Engine thread, mainmenu_loop after a haven game: plays the group game the haven was left for, then prepares the
// haven again. True: the haven must start again (solo, same process).
bool RetroLiveGroupRunPending();
// Engine thread: the archive the haven installs instead of hero.in (the hero coming back from the group), empty if none.
std::string RetroLiveGroupReturnHero();
// Engine thread, gamemenu_on in a multiplayer game: true when the menu of the group (Options, Return to Haven) was set.
// It replaces New Game, Restart In Town and Quit Game: a member (dead or alive) goes back to ITS haven with its gains,
// the leader's return ends the expedition for the whole party after a confirmation.
bool RetroLiveGroupMenu();
// Any thread of the engine: true in the group game of a live group. A fall there costs nothing, as in the haven (user,
// 10/12: "a fall costs nothing"): the fallen hero keeps gold and equipment while waiting for a Resurrection, and goes
// home with them if it returns instead. Every borne of the group runs the same rule (same core, same group).
bool RetroLiveGroupDeathKeepsAll();

} // namespace devilution
