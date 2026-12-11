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

} // namespace devilution
