#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

struct SDL_Surface;

namespace devilution {

// Unwinds a menu stack before installing a saved solo game. Never leaves the
// engine worker or crosses the libretro C ABI.
struct RetroCoreLoadState {
};

void RetroRuntimeConfigure(const std::string &savePath, const std::string &session,
    uint8_t view, bool record, const std::array<uint8_t, 32> &content, uint8_t mode);
void RetroRuntimeShutdown();
void RetroRuntimeRecord(bool enabled);
void RetroRuntimeMainFrame(int16_t *audio, size_t frames);
void RetroRuntimeEngineFrame();
void RetroRuntimeCapturePresentation(SDL_Surface *surface);
void RetroRuntimeService();
void RetroRuntimeAllowMenuLoad();
void RetroRuntimeLoadBootstrap();
bool RetroRuntimeHasRequest();
bool RetroRuntimeApplying();
bool RetroRuntimeReadOnly();
bool RetroRuntimeApplyViewFrame();
bool RetroRuntimePresentView();
void RetroRuntimeWaitView();
size_t RetroRuntimeStateSize();
bool RetroRuntimeSerialize(void *data, size_t size);
bool RetroRuntimeUnserialize(const void *data, size_t size);
uint32_t RetroRuntimeMode();
uint32_t RetroRuntimeRecordingStatus();
uint32_t RetroRuntimePlaybackStatus();
uint32_t RetroRuntimeSnapshotCount();
uint32_t RetroRuntimeSnapshotBytes();
uint32_t RetroRuntimeStateGeneration();
void RetroCoreWake();

} // namespace devilution
