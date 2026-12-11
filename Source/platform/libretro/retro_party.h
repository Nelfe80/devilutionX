#pragma once

// NelfePlay automatic party entry and adventure group saves.
//
// "Party" traffic runs over the core's Netpacket transport before and after the
// native Diablo join. The host gathers every seat's part of a committed group
// checkpoint into one self-verifying file, so a single machine (the host) holds
// the complete campaign. On the next launch the host hands each seat its part
// back before the native join, then runs the ordinary coordinated resume.

#include <cstdint>
#include <filesystem>
#include <string>

namespace devilution {

struct GameData;

struct RetroPartyConfig {
	bool autoEntry = false;      // devilutionx_nelfeplay_party = auto
	bool adventure = false;      // devilutionx_nelfeplay_adventure = on
	uint8_t expectedPlayers = 2; // devilutionx_nelfeplay_players
	uint8_t seat = 1;            // devilutionx_nelfeplay_seat (gameroom place, 1-based)
	int heroClass = -1;          // devilutionx_nelfeplay_class, -1 = ask
	uint8_t difficulty = 0;      // devilutionx_nelfeplay_difficulty for new games
	std::string heroName;        // adventure/player.ini name=, else the frontend user name; sanitized
	std::string owner;           // adventure/player.ini id= (stable player identity), else the frontend user name
	bool seatFromLauncher = false; // adventure/player.ini seat= : the stable place in the adventure branch
	std::string takesOver;       // adventure/player.ini takes_over= : this player plays that absent player's hero
	std::string branch;          // adventure/player.ini branch= (32 hex)
	std::string parentBranch;    // adventure/player.ini parent_branch=
	// NelfePlay heroes (adventure only). adventure/player.ini hero_class= : the
	// class this player wants to play (its personal hero of that class must be
	// in adventure/heroes/<class>.in). start_level= : read on the host only, a
	// NEW game starts on that dungeon level (1, 5, 9, 13; town otherwise).
	int forcedClass = -1;
	uint8_t startLevel = 0;
};

// Frontend thread, from retro_load_game.
void RetroPartyConfigure(const std::string &savePath, const RetroPartyConfig &config);
// Pure helper (also used by tests): a valid native multiplayer hero name.
std::string RetroPartySanitizeName(const std::string &name);

// Engine thread.
bool RetroPartyAutoEntry();
// Netplay a chaud (11/12): back to the haven after a group game (no automatic entry, no tracking).
void RetroPartyDisable();
bool RetroPartyWaitForNetwork();
bool RetroPartyPrepare(GameData *gameData);
bool RetroPartyEnterGame(GameData *gameData, int *playerId);
bool RetroPartyHeroChosen();
void RetroPartyUpdate();
// nelfeplay.7, engine thread. Called before each presented frame: pumps the
// party during the lobby (DiabloUI dialogs included); never re-entrant.
void RetroPartyPresentHook();
// nelfeplay.7, engine thread: the class under the cursor of the class dialog
// (the host's setup is mirrored to the guests).
void RetroPartyDialogFocus(int heroClass);
void RetroPartyCheckpointReleased(bool resume, const std::string &checkpointId, uint8_t seat);
void RetroPartyStageExtras(const std::filesystem::path &staging);

// Telemetry (read from the engine thread while publishing a frame).
// Expedition SOLO relancee (aventure a un joueur, 10/12) : la sauvegarde de groupe exige deux joueurs ; le heros est donc
// publie (hero.out + hero.json du dossier d'aventure) au retour en ville (raison town, ou death apres une chute) et a la fin
// de la partie (quit). Sans effet hors aventure a un joueur.
void RetroPartySoloHeroExit();

uint32_t RetroPartyPhase();
uint32_t RetroPartyFlags();
uint32_t RetroPartyBundleGeneration();
uint32_t RetroPartyResumeKind();
uint32_t RetroPartySaveCount();
uint32_t RetroPartyLocalSeat();

} // namespace devilution
