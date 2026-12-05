#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

struct SDL_Surface;

namespace devilution {

// Caught at the engine worker boundary, never propagated through the libretro C ABI.
struct RetroCoreShutdown {
	int status;
};

[[noreturn]] void RetroCoreExit(int status);
[[noreturn]] void RetroCoreFatal(std::string_view message);
void RetroCoreNotify(const std::string &message);
void RetroCoreApplyOptions();
void RetroCoreSdlReady();
void RetroCorePollInput();
void RetroCorePresent(SDL_Surface *surface);
void RetroCoreStateRestored();
void RetroCoreResetInputAfterState();
void RetroCoreMixAudio(int16_t *samples, size_t frames);
bool RetroCoreIsUnloading();
bool RetroCoreStateApplying();
bool RetroCoreReadOnly();
bool RetroCoreRunPassiveView();
// Current frontend state of a RetroPad button on port 1 (RETRO_DEVICE_ID_JOYPAD_*).
bool RetroCoreFrontendButton(unsigned id);
// Frontend log line (INFO), from any thread.
void RetroCoreLogInfo(const std::string &message);
// Engine thread (nelfeplay.7). A banner drawn over the top of every presented
// frame; empty removes it.
void RetroCoreSetBanner(std::string text);
// Engine thread: presents one plain lobby screen (two centred lines, the banner
// on top) and drops the inputs read meanwhile. Paced by retro_run.
void RetroCoreLobbyFrame(std::string_view line, std::string_view hint = {});

} // namespace devilution
