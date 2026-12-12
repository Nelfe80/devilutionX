// NelfePlay haven: the music of the places. Modified from upstream DevilutionX:
// see docs/NELFEPLAY.md.
//
// User, 11/12 (table of the places): "Tristram by day, softer with the wind at
// night; the tavern's tune (Suno L03), softer and far upstairs, far by the
// kitchen; the dance tune (M10) at the feast; the cathedral very low in the
// cellar, the caves very low in Adria's shack, the cathedral in the nave, the
// catacombs in Gillian's gallery, the crypt of Hellfire (else the caves) in
// Fleshdoom's crypt; the caves (hell for a great one) during an event of the
// village; the introduction at Tremain's death or the end of a great story".
//
// The tracks of the game are read in the player's MPQ (never copied); the two
// tunes of the tavern are assets of the core (nelfeplay\music\l03.wav and
// m10.wav, PCM 22 050 Hz like the music of the MPQ, looped at the lab). Each
// track plays in a voice: an Aulib stream whose decoder (Voice::Decoder) wraps
// the WAV (or MP3) decoder of the game, loops it without a gap and shapes it
// sample by sample: fade of the voice (crossfade between two tracks), loudness
// and low-pass filter of the mood (softer, far), wind of the night. A change of
// track crossfades (FadeMs); a change of mood of the same track glides (no
// restart). The music volume of the game is the volume of the streams.
#include "platform/libretro/retro_musique.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iterator>
#include <fstream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <Aulib/Decoder.h>
#include <Aulib/DecoderDrmp3.h>
#include <Aulib/DecoderDrwav.h>
#include <Aulib/Stream.h>
#include <SDL.h>
#include <aulib.h>

#include "diablo.h"
#include "engine/assets.hpp"
#include "engine/sound.h"
#include "engine/sound_defs.hpp"
#include "init.h"
#include "levels/gendung.h"
#include "options.h"
#include "platform/libretro/retro_frontend.h"
#include "platform/libretro/retro_haven.h"
#include "platform/libretro/retro_village.h"
#include "utils/aulib.hpp"

namespace devilution {

namespace {

// ------------------------------------------------------------------ the table of the user (11/12)

enum class Track : uint8_t { Tristram, Tavern, Feast, Cathedral, Catacombs, Caves, Hell, Crypt, Intro, None };

struct TrackDef {
	const char *name;  // in the log
	const char *path;  // asset (an .mp3 of the same name is tried first, as music_start does)
	const char *spawn; // shareware MPQ, nullptr: same
	bool loop;
	int level; // hundredths of a decibel: the average loudness of the track brought to Tristram's (lab, 11/12)
};
constexpr TrackDef Tracks[] = {
	{ "tristram", "music\\dtowne.wav", "music\\stowne.wav", true, 0 },
	{ "tavern", "nelfeplay\\music\\l03.wav", nullptr, true, 0 }, // already at Tristram's loudness (EBU R128)
	{ "feast", "nelfeplay\\music\\m10.wav", nullptr, true, 0 },
	{ "cathedral", "music\\dlvla.wav", "music\\slvla.wav", true, -210 },
	{ "catacombs", "music\\dlvlb.wav", "music\\slvla.wav", true, -90 },
	{ "caves", "music\\dlvlc.wav", "music\\slvla.wav", true, -70 },
	{ "hell", "music\\dlvld.wav", "music\\slvla.wav", true, 260 },
	{ "crypt", "music\\dlvle.wav", nullptr, true, -470 }, // hfmusic.mpq of Hellfire
	{ "intro", "music\\dintro.wav", "music\\sintro.wav", false, -440 },
};
// No track of the haven is louder than Tristram at its loudest: a slow leveler holds the short-term loudness under
// Tristram's loudest six seconds (-18.6 dBFS), a peak limiter keeps the peaks under Tristram's own peak (0.599).
// Without them the nave (dlvla: -10.2 dBFS over its loudest six seconds, peaks 0.963) came out 5 dB over the town.
constexpr float LevelerCeiling = 0.1189F; // -18.5 dBFS (RMS of the mono mix)
constexpr float LevelerAttackS = 0.5F, LevelerReleaseS = 2.0F;
constexpr float PeakCeiling = 0.6F;
constexpr float PeakReleaseS = 0.25F;

// The mood of a track in a place: loudness (hundredths of a decibel), low-pass cut-off (Hz, 0: none), wind.
struct Mood {
	const char *name;
	int gain;
	int cutoff;
	bool wind;
};
constexpr Mood Normal { "normal", 0, 0, false };
constexpr Mood Soft { "soft", -500, 5000, false };
constexpr Mood NightWind { "soft+wind", -500, 4000, true };
constexpr Mood Far { "far", -500, 1100, false };
constexpr Mood SoftFar { "soft+far", -900, 1400, false };
constexpr Mood VeryLow { "very low", -1400, 3000, false };

struct Choice {
	Track track = Track::None;
	Mood mood = Normal;
};

struct PlaceDef {
	const char *place;
	Choice usual;
	Choice feast; // during the feast of the tavern (track None: as usual)
};
constexpr PlaceDef Places[] = {
	{ "tavern", { Track::Tavern, Normal }, { Track::Feast, Normal } },
	{ "upstairs", { Track::Tavern, SoftFar }, { Track::Feast, SoftFar } },
	{ "cellar", { Track::Cathedral, VeryLow }, {} },
	{ "gillian", { Track::Tristram, Soft }, {} },
	{ "healer", { Track::Tristram, Soft }, {} },
	{ "forge", { Track::Tristram, Soft }, {} },
	{ "witch", { Track::Caves, VeryLow }, {} },
	{ "adria_cellar", { Track::Caves, VeryLow }, {} },
	{ "cathedral", { Track::Cathedral, Normal }, {} },
	{ "galerie", { Track::Catacombs, Normal }, {} },
	{ "crypte", { Track::Crypt, Normal }, {} },
};
// By the kitchen of the tavern (the hero never enters it, a decor: the tiles in front of its opening, around B2 of the
// plan, x 20 to 22, y 20 to 22 of the tavern level): its tune, far.
constexpr int KitchenX0 = 20, KitchenY0 = 20, KitchenX1 = 22, KitchenY1 = 22;

constexpr uint32_t FadeMs = 2500;  // crossfade between two tracks
constexpr uint32_t GlideMs = 1500; // a mood changing on the same track
constexpr uint32_t FirstFadeMs = 1200;
// Night by the light of the village (0 night .. 64 day), with a margin: no back and forth at dusk.
constexpr int NightBelow = 24, DayAbove = 40;

// ------------------------------------------------------------------ a voice

struct Shape {
	std::atomic<float> fade { 0 };      // target of the voice's fade, 0..1
	std::atomic<float> fadeStep { 0 };  // change of the fade per sample frame
	std::atomic<float> gain { 1 };      // linear loudness of the mood
	std::atomic<float> cutoff { 0 };    // Hz, 0: none
	std::atomic<float> wind { 0 };      // 0..1
	std::atomic<float> glide { 0.0002F }; // smoothing coefficient of gain, cut-off and wind per sample frame
	std::atomic<bool> silent { false };   // the fade reached 0 (the voice may go)
	std::atomic<bool> ended { false };    // a voice played once reached its end
};

// The decoder of a voice: the game's decoder, looped without a gap, shaped (see Shape).
class VoiceDecoder final : public Aulib::Decoder {
public:
	VoiceDecoder(std::unique_ptr<Aulib::Decoder> inner, std::shared_ptr<Shape> shape, bool loop, int level)
	    : inner_(std::move(inner))
	    , shape_(std::move(shape))
	    , loop_(loop)
	    , trackGain_(std::pow(10.0F, static_cast<float>(level) / 2000.0F))
	{
	}

	auto open(SDL_RWops *rwops) -> bool override
	{
		if (isOpen()) return true;
		if (!inner_->open(rwops)) return false;
		rate_ = static_cast<float>(inner_->getRate());
		setIsOpen(true);
		return true;
	}
	auto getChannels() const -> int override { return Aulib::channelCount(); }
	auto getRate() const -> int override { return inner_->getRate(); }
	auto rewind() -> bool override { return inner_->rewind(); }
	auto duration() const -> std::chrono::microseconds override { return inner_->duration(); }
	auto seekToTime(std::chrono::microseconds pos) -> bool override { return inner_->seekToTime(pos); }

protected:
	auto doDecoding(float buf[], int len, bool &callAgain) -> int override
	{
		callAgain = false;
		int got = 0;
		int empty = 0;
		while (got < len) {
			bool again = false;
			const int n = inner_->decode(buf + got, len - got, again);
			got += n;
			if (n > 0 || again) {
				empty = 0;
				continue;
			}
			// End of the file: a looped voice starts again at once (no gap), a voice played once ends.
			if (!loop_ || ++empty > 1 || !inner_->rewind()) {
				if (!loop_) shape_->ended = true;
				break;
			}
		}
		Process(buf, got);
		return got;
	}

private:
	float Noise()
	{
		seed_ ^= seed_ << 13;
		seed_ ^= seed_ >> 17;
		seed_ ^= seed_ << 5;
		return static_cast<float>(static_cast<int32_t>(seed_)) * (1.0F / 2147483648.0F);
	}

	void Process(float buf[], int len)
	{
		const int channels = std::max(1, Aulib::channelCount());
		const float fadeTarget = shape_->fade;
		const float fadeStep = std::max(1e-7F, static_cast<float>(shape_->fadeStep));
		const float gainTarget = shape_->gain;
		const float cutoff = shape_->cutoff;
		const float windTarget = shape_->wind;
		const float k = shape_->glide;
		// One-pole low-pass, twice: coefficient of the cut-off (1: no filter).
		const float coefTarget = cutoff <= 0 || cutoff >= rate_ * 0.45F ? 1.0F : 1.0F - std::exp(-2.0F * 3.14159265F * cutoff / rate_);
		if (first_) {
			// A voice starts with its mood already set: only its fade moves.
			gain_ = gainTarget, coef_ = coefTarget, wind_ = windTarget;
			levelerPower_ = LevelerCeiling * LevelerCeiling;
			levelerAttack_ = 1.0F - std::exp(-1.0F / (LevelerAttackS * rate_));
			levelerRelease_ = 1.0F - std::exp(-1.0F / (LevelerReleaseS * rate_));
			peakRelease_ = 1.0F - std::exp(-1.0F / (PeakReleaseS * rate_));
			first_ = false;
		}
		for (int i = 0; i + channels <= len; i += channels) {
			// The loudness of the track: its level, the leveler, the peak limiter (see LevelerCeiling).
			float mono = 0;
			for (int c = 0; c < channels; ++c) mono += buf[i + c];
			mono *= trackGain_ / static_cast<float>(channels);
			const float power = mono * mono;
			levelerPower_ += (power - levelerPower_) * (power > levelerPower_ ? levelerAttack_ : levelerRelease_);
			const float rms = std::sqrt(levelerPower_);
			float tame = trackGain_ * (rms > LevelerCeiling ? LevelerCeiling / rms : 1.0F);
			float peak = 0;
			for (int c = 0; c < channels; ++c) peak = std::max(peak, std::abs(buf[i + c] * tame));
			peakEnv_ = peak > peakEnv_ ? peak : peakEnv_ + (peak - peakEnv_) * peakRelease_; // instant attack: no overshoot
			if (peakEnv_ > PeakCeiling) tame *= PeakCeiling / peakEnv_;
			for (int c = 0; c < channels; ++c) buf[i + c] *= tame;
			if (fadePos_ < fadeTarget) fadePos_ = std::min(fadeTarget, fadePos_ + fadeStep);
			else if (fadePos_ > fadeTarget) fadePos_ = std::max(fadeTarget, fadePos_ - fadeStep);
			gain_ += (gainTarget - gain_) * k;
			coef_ += (coefTarget - coef_) * k;
			wind_ += (windTarget - wind_) * k;
			const float fade = std::sin(fadePos_ * 1.5707963F); // equal power: two crossing voices keep the loudness
			const float level = fade * gain_;
			// Wind of the night: noise through a low-pass that moves with slow gusts, a little wider in stereo.
			float gust = 0;
			if (wind_ > 0.001F) {
				t_ += 1.0F / rate_;
				const float g = 0.5F + 0.3F * std::sin(t_ * 0.44F) + 0.2F * std::sin(t_ * 0.71F + 1.3F);
				gustLp_ += (g - gustLp_) * 0.0005F;
				const float windCoef = 2.0F * 3.14159265F * (250.0F + 550.0F * gustLp_) / rate_;
				gust = gustLp_ * wind_;
				for (int c = 0; c < channels && c < 2; ++c) {
					windLp_[c] += (Noise() - windLp_[c]) * windCoef;
					windLp2_[c] += (windLp_[c] - windLp2_[c]) * windCoef;
				}
			}
			for (int c = 0; c < channels; ++c) {
				float &s = buf[i + c];
				lp1_[c & 1] += (s - lp1_[c & 1]) * coef_;
				lp2_[c & 1] += (lp1_[c & 1] - lp2_[c & 1]) * coef_;
				float out = lp2_[c & 1] * level;
				if (gust > 0) {
					const float w = 0.75F * windLp2_[c & 1] + 0.25F * windLp2_[(c + 1) & 1];
					out += w * gust * WindLevel * fade;
				}
				s = out;
			}
		}
		if (fadePos_ <= 0 && fadeTarget <= 0) shape_->silent = true;
	}

	// Wind at its strongest: about -30 dBFS against the -21 dBFS of the music of Tristram.
	static constexpr float WindLevel = 0.4F;

	std::unique_ptr<Aulib::Decoder> inner_;
	std::shared_ptr<Shape> shape_;
	bool loop_;
	float trackGain_ = 1;
	float levelerPower_ = 0, levelerAttack_ = 0, levelerRelease_ = 0;
	float peakEnv_ = 0, peakRelease_ = 0;
	float rate_ = 22050;
	bool first_ = true;
	float fadePos_ = 0;
	float gain_ = 1, coef_ = 1, wind_ = 0;
	float lp1_[2] {}, lp2_[2] {};
	float windLp_[2] {}, windLp2_[2] {};
	float t_ = 0, gustLp_ = 0.5F;
	uint32_t seed_ = 0x9E3779B9U;
};

struct Voice {
	Track track = Track::None;  // asked
	Track played = Track::None; // read (Hellfire's crypt missing: the caves)
	Mood mood = Normal;
	float rate = 22050;
	std::unique_ptr<std::byte[]> memory; // a file read whole (Hellfire's crypt): lives as long as the stream
	std::unique_ptr<Aulib::Stream> stream;
	std::shared_ptr<Shape> shape;
	uint32_t fadeStart = 0; // SDL ticks the fade out started at (0: not fading out)
	uint32_t fadeMs = 0;
};

// ------------------------------------------------------------------ state

struct State {
	bool engaged = false; // the haven plays its music (a haven place since the start of the game)
	std::string place;
	bool night = false;
	bool nightKnown = false;
	bool feast = false;
	int event = 0;
	bool moment = false;
	uint32_t momentStart = 0;
	uint32_t engagedAt = 0;
	std::unique_ptr<Voice> active;
	std::vector<std::unique_ptr<Voice>> leaving;
	float volume = -1; // linear music volume set on the streams
	bool missingSaid[std::size(Tracks)] {};
	// Bench only: with NELFEPLAY_MUSIQUE_ESSAI set (RetroArch never sets it), haven\musique_essai.txt is read twice a
	// second: "fete=0|1", "evt=0|1|2", "moment=<n>" (a new n: the moment).
	int bench = -1; // -1: not asked yet, 0: off, 1: on
	uint32_t benchLast = 0;
	int benchMoment = 0;
	Track failed = Track::None; // a track that could not be opened (nor replaced): not asked again until another one
};
// Never destroyed: an Aulib stream must not outlive the audio library at the unloading of the core.
State &Etat = *new State();

float VolumeToLinear(int volume)
{
	// SoundSample::SetVolume(volume, VOLUME_MIN, VOLUME_MAX): the music volume of the game as music_start sets it.
	const float millibel = (static_cast<float>(volume) - VOLUME_MIN) * 10000.F / (VOLUME_MAX - VOLUME_MIN) - 10000.F;
	return std::pow(10.F, millibel / 3321.9281F);
}

float FromHundredthsOfDecibel(int gain)
{
	return std::pow(10.F, static_cast<float>(gain) / 2000.F);
}

const TrackDef &Def(Track track)
{
	return Tracks[static_cast<size_t>(track)];
}

std::string Name(const Voice *voice)
{
	if (voice == nullptr) return "silence";
	std::string name = Def(voice->track).name;
	if (voice->played != voice->track) name += std::string("=") + Def(voice->played).name;
	return name;
}

void SetMood(Voice &voice, const Mood &mood)
{
	Shape &shape = *voice.shape;
	shape.gain = FromHundredthsOfDecibel(mood.gain);
	shape.cutoff = static_cast<float>(mood.cutoff);
	shape.wind = mood.wind ? 1.F : 0.F;
	voice.mood = mood;
}

// The fade of a voice towards target (0 or 1) in ms; the decoder steps it once per frame of the file.
void SetFade(Voice &voice, float target, uint32_t ms)
{
	voice.shape->fadeStep = 1.F / std::max(1.F, static_cast<float>(ms) * 0.001F * voice.rate);
	voice.shape->fade = target;
	voice.shape->silent = false;
}

// An asset of the core or a file of the player's MPQ (an .mp3 of the same name first, as music_start); Hellfire's crypt
// read in hfmusic.mpq even in a game of Diablo (FindAsset only looks there in Hellfire).
std::unique_ptr<Voice> OpenTrack(Track track)
{
	auto voice = std::make_unique<Voice>();
	voice->track = voice->played = track;
	voice->shape = std::make_shared<Shape>();
	const TrackDef &def = Def(track);
	const char *path = HaveSpawn() && def.spawn != nullptr ? def.spawn : def.path;
	std::string mp3 = path;
	mp3.replace(mp3.size() - 3, 3, "mp3");
	SDL_RWops *rw = nullptr;
	bool isMp3 = false;
	if (FindAsset(mp3).ok()) {
		rw = OpenAssetAsSdlRwOps(mp3, /*threadsafe=*/true);
		isMp3 = rw != nullptr;
	}
	if (rw == nullptr && FindAsset(path).ok()) rw = OpenAssetAsSdlRwOps(path, /*threadsafe=*/true);
#ifndef UNPACKED_MPQS
	if (rw == nullptr && track == Track::Crypt && hfmusic_mpq) {
		size_t size = 0;
		int32_t error = 0;
		voice->memory = hfmusic_mpq->ReadFile(path, size, error);
		if (voice->memory != nullptr && size > 0) rw = SDL_RWFromConstMem(voice->memory.get(), static_cast<int>(size));
	}
#endif
	if (rw == nullptr) return nullptr;
	std::unique_ptr<Aulib::Decoder> inner;
	if (isMp3) inner = std::make_unique<Aulib::DecoderDrmp3>();
	else inner = std::make_unique<Aulib::DecoderDrwav>();
	auto decoder = std::make_unique<VoiceDecoder>(std::move(inner), voice->shape, def.loop, def.level);
	if (!decoder->open(rw)) {
		SDL_RWclose(rw);
		return nullptr;
	}
	voice->rate = static_cast<float>(decoder->getRate());
	// Smoothing of the mood (gain, cut-off, wind): a time constant of a third of GlideMs.
	voice->shape->glide = 1.F - std::exp(-3.F / (GlideMs * 0.001F * voice->rate));
	auto resampler = CreateAulibResampler(decoder->getRate());
	voice->stream = std::make_unique<Aulib::Stream>(rw, std::move(decoder), std::move(resampler), /*closeRw=*/true);
	if (!voice->stream->open()) return nullptr;
	return voice;
}

// The track asked, or its replacement when a file is missing (said once in the log).
std::unique_ptr<Voice> Open(Track track)
{
	std::unique_ptr<Voice> voice = OpenTrack(track);
	if (voice != nullptr) return voice;
	const Track instead = track == Track::Crypt ? Track::Caves : track == Track::Tristram ? Track::None : Track::Tristram;
	if (!Etat.missingSaid[static_cast<size_t>(track)]) {
		Etat.missingSaid[static_cast<size_t>(track)] = true;
		RetroCoreLogInfo(std::string("Music: ") + Def(track).path + " missing, " + (instead == Track::None ? "silence." : std::string(Def(instead).name) + " instead."));
	}
	if (instead == Track::None) return nullptr;
	voice = OpenTrack(instead);
	if (voice != nullptr) voice->track = track;
	return voice;
}

void FadeOut(std::unique_ptr<Voice> voice, uint32_t now)
{
	if (voice == nullptr) return;
	voice->fadeStart = now;
	voice->fadeMs = FadeMs;
	SetFade(*voice, 0, FadeMs);
	Etat.leaving.push_back(std::move(voice));
}

// Voices faded out (or ended) are released here, on the game's thread (the stream locks the audio while it goes).
void ReleaseFaded(uint32_t now)
{
	for (auto it = Etat.leaving.begin(); it != Etat.leaving.end();) {
		Voice &voice = **it;
		if (voice.shape->silent || !voice.stream->isPlaying()) {
			RetroCoreLogInfo("Music: " + Name(&voice) + " faded out in " + std::to_string(now - voice.fadeStart) + " ms.");
			it = Etat.leaving.erase(it);
		} else {
			++it;
		}
	}
}

void ReleaseAll()
{
	Etat.active = nullptr;
	Etat.leaving.clear();
	Etat.volume = -1;
}

Choice Choose(const std::string &place, Point tile)
{
	if (Etat.moment) return { Track::Intro, Normal };
	if (place == "town") {
		if (Etat.event > 0) return { Etat.event >= 2 ? Track::Hell : Track::Caves, Normal };
		return { Track::Tristram, Etat.night ? NightWind : Normal };
	}
	for (const PlaceDef &def : Places) {
		if (place != def.place) continue;
		Choice choice = Etat.feast && def.feast.track != Track::None ? def.feast : def.usual;
		if (place == "tavern" && tile.x >= KitchenX0 && tile.x <= KitchenX1 && tile.y >= KitchenY0 && tile.y <= KitchenY1)
			choice.mood = Far;
		return choice;
	}
	return { Track::Tristram, Soft }; // an interior not in the table yet
}

void Apply(const Choice &want, const std::string &place, uint32_t now)
{
	if (want.track != Etat.failed) Etat.failed = Track::None;
	else if (Etat.active == nullptr) return;
	if (Etat.active != nullptr && Etat.active->track == want.track) {
		if (std::strcmp(Etat.active->mood.name, want.mood.name) != 0) {
			RetroCoreLogInfo("Music: " + place + ": " + Name(Etat.active.get()) + " " + Etat.active->mood.name + " -> " + want.mood.name
			    + " (glide " + std::to_string(GlideMs) + " ms).");
			SetMood(*Etat.active, want.mood);
		}
		return;
	}
	const std::string from = Name(Etat.active.get());
	const bool first = Etat.active == nullptr && Etat.leaving.empty();
	std::unique_ptr<Voice> next;
	for (auto it = Etat.leaving.begin(); it != Etat.leaving.end(); ++it) {
		if ((*it)->track == want.track) { // still fading out: it comes back from where it is
			next = std::move(*it);
			Etat.leaving.erase(it);
			break;
		}
	}
	if (next == nullptr) next = Open(want.track);
	FadeOut(std::move(Etat.active), now);
	if (next == nullptr) {
		Etat.failed = want.track;
		return;
	}
	SetMood(*next, want.mood);
	next->fadeStart = 0;
	if (Etat.volume >= 0) next->stream->setVolume(Etat.volume);
	if (!next->stream->isPlaying() && !next->stream->play(Def(next->played).loop ? 0 : 1)) {
		RetroCoreLogInfo(std::string("Music: ") + Def(next->played).path + " does not play.");
		return;
	}
	const uint32_t ms = first ? FirstFadeMs : FadeMs;
	SetFade(*next, 1, ms);
	RetroCoreLogInfo("Music: " + place + " -> " + Name(next.get()) + " [" + want.mood.name + "] (crossfade " + std::to_string(ms) + " ms from " + from + ").");
	Etat.active = std::move(next);
}

void Bench(uint32_t now)
{
	if (Etat.bench < 0) {
		const char *test = SDL_getenv("NELFEPLAY_MUSIQUE_ESSAI");
		Etat.bench = test != nullptr && *test != '\0' ? 1 : 0;
		if (Etat.bench == 1) RetroCoreLogInfo("Music: bench file musique_essai.txt read (NELFEPLAY_MUSIQUE_ESSAI).");
	}
	if (Etat.bench != 1 || now - Etat.benchLast < 500) return;
	Etat.benchLast = now;
	const std::filesystem::path folder = RetroHavenFolder();
	if (folder.empty()) return;
	std::ifstream in(folder / "musique_essai.txt");
	std::string line;
	while (std::getline(in, line)) {
		const size_t eq = line.find('=');
		if (eq == std::string::npos) continue;
		const std::string key = line.substr(0, eq);
		const int value = std::atoi(line.c_str() + eq + 1);
		if (key == "fete" && (value != 0) != Etat.feast) RetroMusiqueFete(value != 0);
		else if (key == "evt" && value != Etat.event) RetroMusiqueEvenement(value);
		else if (key == "moment" && value > Etat.benchMoment) {
			Etat.benchMoment = value;
			RetroMusiqueMoment();
		}
	}
}

} // namespace

void RetroMusiqueUpdate(const char *place, Point tile)
{
	if (HeadlessMode || !gbSndInited) return;
	const uint32_t now = SDL_GetTicks();
	const bool haven = place != nullptr && *place != '\0';
	if (haven && !Etat.engaged) {
		Etat.engaged = true;
		RetroCoreLogInfo("Music: the haven plays the music of its places.");
	}
	if (!Etat.engaged) return;
	Bench(now);
	ReleaseFaded(now);
	// The moment (Introduction) lasts as long as its track, two minutes at most.
	if (Etat.moment && ((Etat.active != nullptr && Etat.active->track == Track::Intro && (Etat.active->shape->ended || !Etat.active->stream->isPlaying()))
	                    || SDL_GetTicks() - Etat.momentStart > 120000)) { // fresh ticks: Bench may have just started it after `now`
		Etat.moment = false;
		RetroCoreLogInfo("Music: the moment is over.");
	}
	if (!haven) {
		// A dungeon of the haven: its native track plays (LoadGameLevel), ours fades out under it.
		if (Etat.active != nullptr) {
			RetroCoreLogInfo("Music: out of the haven's places, " + Name(Etat.active.get()) + " fades out.");
			FadeOut(std::move(Etat.active), now);
		}
		Etat.place.clear();
		return;
	}
	if (sgnMusicTrack != NUM_MUSIC) music_stop(); // a native track started before the haven's (first level, menu)
	const int light = VillageHourLevel();
	const bool night = !Etat.nightKnown ? light < (NightBelow + DayAbove) / 2 : Etat.night ? light <= DayAbove : light < NightBelow;
	if (!Etat.nightKnown || night != Etat.night) {
		Etat.night = night;
		Etat.nightKnown = true;
		RetroCoreLogInfo(std::string("Music: ") + (night ? "night" : "day") + " (light " + std::to_string(light) + "/64).");
	}
	if (!gbMusicOn) {
		if (Etat.active != nullptr || !Etat.leaving.empty()) RetroCoreLogInfo("Music: the music of the game is off.");
		ReleaseAll();
		Etat.place = place;
		return;
	}
	Apply(Choose(place, tile), place, now);
	const float volume = VolumeToLinear(*sgOptions.Audio.musicVolume);
	if (volume != Etat.volume) {
		Etat.volume = volume;
		if (Etat.active != nullptr) Etat.active->stream->setVolume(volume);
		for (const auto &voice : Etat.leaving) voice->stream->setVolume(volume);
	}
	Etat.place = place;
}

bool RetroMusiqueReplacesNative()
{
	if (!Etat.engaged || !RetroHavenActive()) return false;
	return setlevel ? IsNelfeInterior(setlvlnum) : leveltype == DTYPE_TOWN;
}

void RetroMusiqueFete(bool on)
{
	if (Etat.feast == on) return;
	Etat.feast = on;
	RetroCoreLogInfo(std::string("Music: the feast of the tavern ") + (on ? "starts." : "ends."));
}

void RetroMusiqueEvenement(int level)
{
	level = std::clamp(level, 0, 2);
	if (Etat.event == level) return;
	Etat.event = level;
	RetroCoreLogInfo(level == 0 ? std::string("Music: the event of the village ends.") : "Music: an event of the village" + std::string(level >= 2 ? " (great)." : "."));
}

void RetroMusiqueMoment()
{
	Etat.moment = true;
	Etat.momentStart = SDL_GetTicks();
	RetroCoreLogInfo("Music: a great moment (introduction).");
}

void RetroMusiqueGameEnded()
{
	if (!Etat.engaged) return;
	ReleaseAll();
	Etat.engaged = false;
	Etat.moment = false;
	Etat.feast = false;
	Etat.event = 0;
	Etat.nightKnown = false;
	Etat.place.clear();
	RetroCoreLogInfo("Music: the haven's game ends, its music stops.");
}

} // namespace devilution
