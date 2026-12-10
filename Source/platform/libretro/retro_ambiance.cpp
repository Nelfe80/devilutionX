// NelfePlay haven: ambient sounds of the places. Modified from upstream
// DevilutionX: see docs/NELFEPLAY.md.
//
// User, 10/12: "I do not hear the music in the town nor the ambient sounds of
// the places". The music of Tristram plays in the town and in its rooms (the
// native track, LoadGameLevel); Diablo has no ambient sound of its own for a
// room, so a room with a fire (the flames of its view: hearths, forge, candles
// of the tavern) gets the crackle of the fire wall spell, looped and soft, as
// near as the hero is to the nearest flame. Only the player's MPQ is read: no
// sound file of ours. The tavern has no crowd in the MPQ: none is made up.
#include "platform/libretro/retro_ambiance.h"

#include <algorithm>
#include <cstdint>
#include <utility>
#include <string>

#include "diablo.h"
#include "engine/assets.hpp"
#include "engine/sound.h"
#include "engine/sound_defs.hpp"
#include "options.h"
#include "platform/libretro/retro_frontend.h"
#include "utils/soundsample.h"

namespace devilution {

namespace {

constexpr const char *FireSound = "sfx\\misc\\wallloop.wav";
// Loudness of the crackle by the flame, then lost per tile (hundredths of a decibel), silent beyond MaxDistance.
constexpr int FireBase = -1500, FirePerTile = -250, MaxDistance = 8;

struct {
	bool tried = false;
	bool ok = false;
	bool playing = false;
	int volume = 1;
	// Never destroyed: a stream of the audio library must not outlive it at the unloading of the core.
	SoundSample &sample = *new SoundSample();
} Fire;

// The whole file in memory (small), as LoadAudioFile does for a sound that is not streamed.
bool Load()
{
	AssetRef ref = FindAsset(FireSound);
	if (!ref.ok()) return false;
	const size_t size = ref.size();
	AssetHandle handle = OpenAsset(std::move(ref));
	if (!handle.ok()) return false;
	auto data = MakeArraySharedPtr<std::uint8_t>(size);
	if (!handle.read(data.get(), size)) return false;
	return Fire.sample.SetChunk(data, size, /*isMp3=*/false) == 0;
}

void Stop()
{
	if (Fire.playing && Fire.sample.IsLoaded()) Fire.sample.Stop();
	Fire.playing = false;
}

} // namespace

void RetroAmbianceFire(int distance)
{
	if (HeadlessMode || !gbSndInited || !gbSoundOn || distance < 0 || distance > MaxDistance) {
		Stop();
		return;
	}
	if (!Fire.tried) {
		Fire.tried = true;
		Fire.ok = Load();
		RetroCoreLogInfo(std::string("Haven: fire ambience ") + (Fire.ok ? "ready." : "missing (no sfx\\misc\\wallloop.wav)."));
	}
	if (!Fire.ok) return;
	const int volume = std::max(ATTENUATION_MIN,
	    FireBase + FirePerTile * distance + *sgOptions.Audio.soundVolume * (ATTENUATION_MIN / VOLUME_MIN));
	if (volume != Fire.volume) {
		Fire.volume = volume;
		Fire.sample.SetVolume(volume, ATTENUATION_MIN, 0);
	}
	if (!Fire.playing || !Fire.sample.IsPlaying()) {
		Fire.playing = Fire.sample.Play(/*numIterations=*/0);
	}
}

} // namespace devilution
