/**
 * @file loadsave.h
 *
 * Interface of save game functionality.
 */
#pragma once

#include <cstdint>

#include "pfile.h"
#include "player.h"
#include "utils/attributes.h"
#ifdef DEVILUTIONX_LIBRETRO
#include "engine_snapshot.h"
#endif

namespace devilution {

extern DVL_API_FOR_TEST bool gbIsHellfireSaveGame;
extern DVL_API_FOR_TEST uint8_t giNumberOfLevels;

void RemoveInvalidItem(Item &pItem);
_item_indexes RemapItemIdxFromDiablo(_item_indexes i);
_item_indexes RemapItemIdxToDiablo(_item_indexes i);
_item_indexes RemapItemIdxFromSpawn(_item_indexes i);
_item_indexes RemapItemIdxToSpawn(_item_indexes i);
bool IsHeaderValid(uint32_t magicNumber);
void LoadHotkeys();
void LoadHeroItems(Player &player);
/**
 * @brief Remove invalid inventory items from the inventory grid
 * @param player The player to remove invalid items from
 */
void RemoveEmptyInventory(Player &player);

/**
 * @brief Load game state
 * @param firstflag Can be set to false if we are simply reloading the current game
 */
void LoadGame(bool firstflag);
void SaveHotkeys(SaveWriter &saveWriter, const Player &player);
void SaveHeroItems(SaveWriter &saveWriter, Player &player);
void SaveGameData(SaveWriter &saveWriter);
#ifdef DEVILUTIONX_LIBRETRO
/** Native player records plus all hotkeys and stable slots for town checkpoints. */
void SaveCheckpointPlayers(SaveWriter &saveWriter);
/** Requires the checkpoint archive route, loaded town and identical player IDs.
 * Validates all records before installing them and rebuilding player graphics. */
void LoadCheckpointPlayers();
/** All town vendor stock and vendor levels, with the store UI closed. */
void SaveCheckpointStores(SaveWriter &saveWriter);
void LoadCheckpointStores();
#endif
void SaveGame();
void SaveLevel(SaveWriter &saveWriter);
void LoadLevel();
void ConvertLevels(SaveWriter &saveWriter);
void LoadStash();
void SaveStash(SaveWriter &stashWriter);

} // namespace devilution
