#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace devilution {

struct EngineSnapshotInfo {
	uint32_t version;
	uint32_t tick;
	uint8_t player;
	uint8_t players;
	uint8_t level;
	bool multiplayer;
	bool hellfire;
	bool spawn;
	bool setLevel;
};

// Engine thread only, at a completed tick with the frontend's transport/thread
// barrier held. None of these functions writes character/stash save files.
bool EngineSnapshotReady(std::string &reason);
std::vector<std::byte> CaptureEngineSnapshot();
EngineSnapshotInfo InspectEngineSnapshot(std::span<const std::byte> bytes);
void ValidateEngineSnapshot(std::span<const std::byte> bytes);
// Reuses graphics when level/resources match; rebuilds only on a level change.
// A passive reader may adopt the recorded local seat. Interactive callers must
// enforce roster/mode invariants in their coordinated session protocol.
void RestoreEngineSnapshot(std::span<const std::byte> bytes);

} // namespace devilution
