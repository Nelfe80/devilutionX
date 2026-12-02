// NelfePlay libretro adaptation. See docs/NELFEPLAY.md and LICENSE.md.
#include "platform/libretro/retro_frontend.h"

#include <algorithm>
#include <mutex>

#include <SDL.h>

namespace {
std::recursive_mutex AudioMutex;
SDL_AudioSpec AudioSpec {};
bool AudioPaused = true;
constexpr SDL_AudioDeviceID CoreAudioDevice = 1;
} // namespace

// SDL_audiolib retains its original decoder/mixer. The core owns the output
// clock and invokes that mixer on the libretro thread, under the same lock used
// by Aulib's streams. GNU ld --wrap redirects only the device-facing API.
extern "C" {
SDL_AudioDeviceID __wrap_SDL_OpenAudioDevice(const char *, int capture,
    const SDL_AudioSpec *desired, SDL_AudioSpec *obtained, int)
{
	const std::lock_guard<std::recursive_mutex> lock(AudioMutex);
	if (capture || desired == nullptr || desired->callback == nullptr
	    || desired->freq != 44100 || desired->channels != 2 || desired->format != AUDIO_S16SYS) {
		SDL_SetError("NelfePlay audio requires 44100 Hz stereo S16 output");
		return 0;
	}
	AudioSpec = *desired;
	AudioSpec.silence = 0;
	AudioSpec.size = AudioSpec.samples * 2 * sizeof(int16_t);
	if (obtained != nullptr)
		*obtained = AudioSpec;
	AudioPaused = true;
	return CoreAudioDevice;
}

void __wrap_SDL_CloseAudioDevice(SDL_AudioDeviceID)
{
	const std::lock_guard<std::recursive_mutex> lock(AudioMutex);
	AudioPaused = true;
	AudioSpec = {};
}

void __wrap_SDL_PauseAudioDevice(SDL_AudioDeviceID, int paused)
{
	const std::lock_guard<std::recursive_mutex> lock(AudioMutex);
	AudioPaused = paused != 0;
}

void __wrap_SDL_LockAudioDevice(SDL_AudioDeviceID)
{
	AudioMutex.lock();
}

void __wrap_SDL_UnlockAudioDevice(SDL_AudioDeviceID)
{
	AudioMutex.unlock();
}
}

namespace devilution {
void RetroCoreMixAudio(int16_t *samples, size_t frames)
{
	const std::lock_guard<std::recursive_mutex> lock(AudioMutex);
	std::fill_n(samples, frames * 2, 0);
	if (!AudioPaused && AudioSpec.callback != nullptr)
		AudioSpec.callback(AudioSpec.userdata, reinterpret_cast<Uint8 *>(samples), static_cast<int>(frames * 2 * sizeof(int16_t)));
}
} // namespace devilution
