#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace devilution {

// Commands are posted on the frontend thread; all game and disk operations run
// on the engine thread at a shared game-tick barrier.
void RetroCheckpointConfigure(const std::string &savePath, const std::vector<std::string> &contentFiles);
void RetroCheckpointRequest(bool resume);
// Party automation: same protocol, brief notices and a shorter timeout.
void RetroCheckpointRequestAuto(bool resume);
bool RetroCheckpointIdle();
void RetroCheckpointUpdate();
void RetroCheckpointAfterGameTick();
bool RetroCheckpointInputBlocked();
bool RetroCheckpointFrozen();
bool RetroCheckpointApplying();
bool RetroCheckpointMayPersistCharacters();
uint32_t RetroCheckpointStatus();
uint32_t RetroCheckpointTick();
uint32_t RetroCheckpointGeneration();
std::string RetroCheckpointId();
std::array<uint8_t, 32> RetroCheckpointContentHash();

} // namespace devilution
