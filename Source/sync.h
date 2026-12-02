/**
 * @file sync.h
 *
 * Interface of functionality for syncing game state with other players.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#ifdef DEVILUTIONX_LIBRETRO
#include "monster.h"
#include <array>
#endif

namespace devilution {

size_t sync_all_monsters(std::byte *pbBuf, size_t dwMaxLen);
uint32_t OnSyncData(const TCmd *pCmd, const Player &player);
void sync_init();
#ifdef DEVILUTIONX_LIBRETRO
struct SnapshotSyncState {
	std::array<uint16_t, MaxMonsters> priority;
	std::array<uint16_t, MaxMonsters> lru;
	uint32_t monsters;
	int32_t item;
	int32_t inventory;
};
SnapshotSyncState CaptureSyncState();
void RestoreSyncState(const SnapshotSyncState &state);
#endif

} // namespace devilution
