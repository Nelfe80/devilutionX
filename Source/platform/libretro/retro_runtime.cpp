// Native in-memory states and read-only state-journal playback for libretro.
// Rewind policy belongs to the frontend: NelfePlay disables it in its launcher.
#include "platform/libretro/retro_runtime.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>

#include <SDL.h>

#include "diablo.h"
#include "dvlnet/retro_netpacket.h"
#include "dvlnet/retro_session.h"
#include "engine_snapshot.h"
#include "nthread.h"
#include "platform/libretro/retro_checkpoint_store.h"
#include "platform/libretro/retro_frontend.h"
#include "player.h"

namespace devilution {
namespace {
using Bytes = std::vector<std::byte>;
constexpr size_t StateHeaderSize = 112;
constexpr size_t StateCapacity = checkpoint::MaxFileSize + StateHeaderSize;
constexpr size_t MediaAudioSamples = 735 * 2 * 12; // bounded 200 ms stereo block
constexpr size_t MediaHeaderSize = 32;
constexpr size_t VisualBytes = 640 * 480 * sizeof(uint32_t);
enum class Mode : uint32_t { Play,
	Replay,
	Observer };
enum class Request { None,
	Save,
	Load };
std::mutex Mutex;
std::condition_variable Condition;
Mode SessionMode = Mode::Play;
std::atomic<bool> Applying { false };
std::atomic<bool> Stopped { false };
std::atomic<bool> RecordWanted { false };
bool MenuLoadReady = false;
std::atomic<uint32_t> RecordStatus { 0 }, PlaybackStatus { 0 }, SnapshotCount { 0 }, SnapshotBytes { 0 }, StateGeneration { 0 };
Request PendingRequest = Request::None;
bool RequestRunning = false, RequestDone = false, RequestSuccess = false;
Bytes RequestData;
Bytes BootstrapSnapshot;
std::string RequestError;
checkpoint::Digest Content {};
uint8_t ContentMode = 0;
uint8_t View = 0;
std::filesystem::path ReplayPath;
net::WorldReplayMetadata Metadata;
net::WorldReplayWriter Recorder;
net::WorldReplayReader Reader;
std::optional<net::WorldReplayFrame> NextReplay;
struct CapturedFrame {
	Bytes data;
	uint32_t tick;
	bool visual;
};
std::optional<CapturedFrame> PendingCapture;
std::optional<net::WorldReplayFrame> PendingView;
std::deque<int16_t> RecordedAudio;
std::deque<int16_t> PlaybackAudio;
uint64_t FrontendFrames = 0;
uint32_t CaptureTick = UINT32_MAX;
bool WantWasEnabled = false;
bool CaptureVisual = false;
bool WorldSeen = false;
bool ViewIsVisual = false;
Bytes ViewVideo;
uint32_t RecordingOrigin = 0;
bool ReplayOpened = false;
std::atomic<bool> PassiveWorldReady { false };
bool PlaybackClockStarted = false;
uint32_t PlaybackOrigin = 0;

std::span<const uint8_t> U8(std::span<const std::byte> data)
{
	return { reinterpret_cast<const uint8_t *>(data.data()), data.size() };
}
std::span<const std::byte> ByteSpan(const checkpoint::Bytes &data)
{
	return { reinterpret_cast<const std::byte *>(data.data()), data.size() };
}
checkpoint::Digest Hash(std::span<const std::byte> bytes)
{
	return checkpoint::Hash(checkpoint::Bytes(reinterpret_cast<const uint8_t *>(bytes.data()), reinterpret_cast<const uint8_t *>(bytes.data()) + bytes.size()));
}

Bytes StateEnvelope(const Bytes &snapshot)
{
	if (snapshot.empty() || snapshot.size() > checkpoint::MaxFileSize)
		throw std::runtime_error("The engine snapshot exceeds the supported state size.");
	const auto info = InspectEngineSnapshot(snapshot);
	checkpoint::Writer out;
	out.Raw("NPS3", 4);
	out.U32(3);
	out.U32(static_cast<uint32_t>(snapshot.size()));
	out.U8(ContentMode);
	out.U8(info.player);
	out.U8(info.multiplayer ? 1 : 0);
	out.U8(0);
	out.Array(checkpoint::CurrentBuild());
	out.Array(Content);
	out.Array(Hash(snapshot));
	out.Raw(snapshot.data(), snapshot.size());
	const auto bytes = ByteSpan(out.data);
	return { bytes.begin(), bytes.end() };
}

Bytes ValidateState(std::span<const std::byte> bytes)
{
	if (bytes.size() < StateHeaderSize || bytes.size() > StateCapacity)
		throw std::runtime_error("Invalid NelfePlay state size.");
	checkpoint::Bytes raw(U8(bytes).begin(), U8(bytes).end());
	checkpoint::Reader in { raw };
	char magic[4];
	in.Raw(magic, 4);
	if (std::memcmp(magic, "NPS3", 4) != 0 || in.U32() != 3)
		throw std::runtime_error("This state is not from the compatible snapshot release.");
	const size_t length = in.U32();
	if (length == 0 || length > checkpoint::MaxFileSize || length > bytes.size() - StateHeaderSize)
		throw std::runtime_error("The state payload is truncated or oversized.");
	if (in.U8() != ContentMode) throw std::runtime_error("The state belongs to another game edition.");
	const auto player = in.U8();
	const auto multiplayer = in.U8();
	if (player > 3 || multiplayer > 1 || in.U8() != 0)
		throw std::runtime_error("Invalid state player header.");
	if (in.Array<32>() != checkpoint::CurrentBuild() || in.Array<32>() != Content)
		throw std::runtime_error("The state requires the same core build and game data.");
	const auto digest = in.Array<32>();
	const auto payload = bytes.subspan(StateHeaderSize, length);
	if (Hash(payload) != digest) throw std::runtime_error("State checksum verification failed.");
	// RetroArch pads fixed-size serialization buffers. Reject noncanonical tails.
	if (std::any_of(bytes.begin() + StateHeaderSize + length, bytes.end(), [](std::byte value) { return value != std::byte {}; }))
		throw std::runtime_error("Unexpected trailing state data.");
	const auto info = InspectEngineSnapshot(payload);
	if (info.player != player || info.multiplayer != (multiplayer != 0))
		throw std::runtime_error("State player identity differs from its payload.");
	ValidateEngineSnapshot(payload);
	return { payload.begin(), payload.end() };
}

bool HasNetworkParty()
{
	const auto peer = net::GetCheckpointPeerState();
	return peer.joined && (peer.playerMask & (peer.playerMask - 1U)) != 0;
}

Bytes MediaEnvelope(const Bytes &snapshot, std::deque<int16_t> &audio, bool visual)
{
	const size_t padded = visual ? 0 : (snapshot.size() + 4095) & ~size_t(4095);
	const size_t imageBytes = visual ? VisualBytes : 0;
	if (visual && snapshot.size() != VisualBytes) throw std::runtime_error("Invalid recorded video dimensions.");
	if (padded > net::WorldSnapshotLimit - MediaHeaderSize - MediaAudioSamples * sizeof(int16_t))
		throw std::runtime_error("The recording snapshot is too large.");
	const size_t samples = std::min(MediaAudioSamples, audio.size());
	checkpoint::Writer header;
	header.Raw("NPWF", 4);
	header.U32(2);
	header.U32(visual ? 0 : static_cast<uint32_t>(snapshot.size()));
	header.U32(static_cast<uint32_t>(padded));
	header.U32(static_cast<uint32_t>(samples));
	header.U32(44100);
	header.U32(visual ? 1 : 0);
	header.U32(static_cast<uint32_t>(imageBytes));
	Bytes result(MediaHeaderSize + padded + imageBytes + MediaAudioSamples * sizeof(int16_t));
	std::memcpy(result.data(), header.data.data(), header.data.size());
	std::memcpy(result.data() + MediaHeaderSize, snapshot.data(), snapshot.size());
	auto *pcm = reinterpret_cast<uint8_t *>(result.data() + MediaHeaderSize + padded + imageBytes);
	for (size_t i = 0; i < samples; ++i) {
		const uint16_t value = static_cast<uint16_t>(audio.front());
		audio.pop_front();
		pcm[2 * i] = static_cast<uint8_t>(value);
		pcm[2 * i + 1] = static_cast<uint8_t>(value >> 8);
	}
	return result;
}

Bytes DecodeMedia(const Bytes &bytes, std::vector<int16_t> &audio, bool &visual)
{
	if (bytes.size() < MediaHeaderSize) throw std::runtime_error("Truncated recording frame.");
	checkpoint::Bytes header(reinterpret_cast<const uint8_t *>(bytes.data()), reinterpret_cast<const uint8_t *>(bytes.data()) + MediaHeaderSize);
	checkpoint::Reader in { header };
	char magic[4];
	in.Raw(magic, 4);
	if (std::memcmp(magic, "NPWF", 4) != 0 || in.U32() != 2)
		throw std::runtime_error("Unsupported recording frame format.");
	const size_t size = in.U32(), padded = in.U32(), count = in.U32();
	const auto sampleRate = in.U32(), kind = in.U32(), imageBytes = in.U32();
	visual = kind == 1;
	if (sampleRate != 44100 || count > MediaAudioSamples || (count & 1U) != 0 || kind > 1 || size > padded
	    || padded > net::WorldSnapshotLimit - MediaHeaderSize - MediaAudioSamples * sizeof(int16_t)
	    || (visual ? size != 0 || padded != 0 || imageBytes != VisualBytes : size == 0 || imageBytes != 0)
	    || bytes.size() != MediaHeaderSize + padded + imageBytes + MediaAudioSamples * sizeof(int16_t))
		throw std::runtime_error("Invalid recording frame dimensions.");
	const auto payload = std::span<const std::byte>(bytes).subspan(MediaHeaderSize, visual ? imageBytes : size);
	if (!visual) ValidateEngineSnapshot(payload);
	const auto *pcm = reinterpret_cast<const uint8_t *>(bytes.data() + MediaHeaderSize + padded + imageBytes);
	audio.resize(count);
	for (size_t i = 0; i < count; ++i)
		audio[i] = static_cast<int16_t>(static_cast<uint16_t>(pcm[2 * i]) | static_cast<uint16_t>(pcm[2 * i + 1]) << 8);
	return { payload.begin(), payload.end() };
}

void CheckMetadata(const net::WorldReplayMetadata &metadata)
{
	if (metadata.mode != ContentMode || metadata.content != Content || metadata.build != checkpoint::CurrentBuild())
		throw std::runtime_error("The replay needs the same core release, game edition and game files.");
}

bool PerformRequest(Request operation, Bytes &data)
{
	{
		std::lock_guard lock(Mutex);
		if (PendingRequest != Request::None || RequestRunning || Stopped.load()) return false;
		PendingRequest = operation;
		RequestData = std::move(data);
		RequestDone = RequestSuccess = false;
		RequestError.clear();
	}
	RetroCoreWake();
	std::unique_lock lock(Mutex);
	const bool finished = Condition.wait_for(lock, std::chrono::seconds(30), [] { return RequestDone || Stopped.load(); });
	if (!finished && RequestRunning) {
		// Once the engine starts applying a state, the caller must observe its
		// actual completion. Returning false on a wall-clock timeout could let
		// an accepted restore mutate the game after retro_unserialize returned.
		Condition.wait(lock, [] { return RequestDone || Stopped.load(); });
	}
	if (!RequestDone) {
		if (!RequestRunning) PendingRequest = Request::None;
		return false;
	}
	data = std::move(RequestData);
	const bool ok = RequestSuccess;
	const auto error = RequestError;
	lock.unlock();
	if (!ok && !error.empty()) RetroCoreNotify(error);
	return ok;
}

void FinishRequest(bool success, std::string error, Bytes data = {})
{
	if (success) RetroCoreStateRestored();
	{
		std::lock_guard lock(Mutex);
		RequestRunning = false;
		RequestDone = true;
		RequestSuccess = success;
		RequestError = std::move(error);
		RequestData = std::move(data);
	}
	Condition.notify_all();
}
} // namespace

void RetroRuntimeConfigure(const std::string &savePath, const std::string &session,
    uint8_t view, bool record, const std::array<uint8_t, 32> &content, uint8_t mode)
{
	SessionMode = session == "observer" ? Mode::Observer : session == "replay" ? Mode::Replay
	                                                                           : Mode::Play;
	View = std::min<uint8_t>(view, 3);
	Content = content;
	ContentMode = mode;
	ReplayPath = std::filesystem::u8path(savePath) / "replays" / "latest.npr";
	RecordWanted = record && SessionMode == Mode::Play;
	Stopped = Applying = false;
	Metadata.mode = mode;
	Metadata.content = content;
	Metadata.build = checkpoint::CurrentBuild();
	Metadata.viewSlot = SessionMode == Mode::Observer ? View : 0;
	Metadata.playerMask = SessionMode == Mode::Observer ? static_cast<uint8_t>(1U << View) : 1;
	net::ConfigureWorldSession(Metadata, SessionMode == Mode::Observer, View);
}

void RetroRuntimeShutdown()
{
	Stopped = true;
	Condition.notify_all();
	try {
		Recorder.Stop();
	} catch (...) {
	}
	Reader.Close();
	net::ResetWorldSession();
}
void RetroRuntimeRecord(bool enabled) { RecordWanted = enabled && SessionMode == Mode::Play; }
bool RetroRuntimeApplying() { return Applying.load(); }
bool RetroRuntimeReadOnly() { return SessionMode != Mode::Play; }
bool RetroRuntimeHasRequest()
{
	std::lock_guard lock(Mutex);
	return PendingRequest != Request::None;
}

void RetroRuntimeService()
{
	Request operation;
	Bytes data;
	{
		std::lock_guard lock(Mutex);
		operation = PendingRequest;
		if (operation == Request::None) return;
		PendingRequest = Request::None;
		RequestRunning = true;
		data = std::move(RequestData);
	}
	bool success = false;
	std::string error;
	try {
		if (RetroRuntimeReadOnly() || HasNetworkParty() || (gbRunGame && gbIsMultiplayer))
			throw std::runtime_error("Use the host's coordinated group save/resume for a network party.");
		if (operation == Request::Save) {
			std::string reason;
			if (!EngineSnapshotReady(reason)) throw std::runtime_error(reason);
			data = StateEnvelope(CaptureEngineSnapshot());
		} else {
			if (!gbRunGame && !MenuLoadReady)
				throw std::runtime_error("Wait until the title menu has initialized before loading a state.");
			auto snapshot = ValidateState(data);
			if (InspectEngineSnapshot(snapshot).multiplayer)
				throw std::runtime_error("A multiplayer state needs the original party and coordinated resume.");
			if (!gbRunGame) {
				BootstrapSnapshot = std::move(snapshot);
				throw RetroCoreLoadState {};
			}
			Applying = true;
			RestoreEngineSnapshot(snapshot);
			Applying = false;
			++StateGeneration;
			CaptureTick = UINT32_MAX;
		}
		success = true;
	} catch (const std::exception &exception) {
		error = exception.what();
		if (Applying.load()) {
			// A failed apply cannot return to a mixed world and persist heroes.
			Stopped = true;
			RetroCoreNotify("State restore failed after application began; close this session.");
		}
	} catch (const RetroCoreLoadState &) {
		// The outer menu loop initializes game resources and finishes this RPC.
		throw;
	} catch (...) {
		FinishRequest(false, "The engine stopped while servicing a state request.");
		throw;
	}
	FinishRequest(success, error, std::move(data));
	if (Applying.load()) RetroCoreFatal(error);
}

void RetroRuntimeAllowMenuLoad() { MenuLoadReady = true; }

void RetroRuntimeLoadBootstrap()
{
	try {
		Applying = true;
		RestoreEngineSnapshot(BootstrapSnapshot);
		BootstrapSnapshot.clear();
		gbRunGame = true;
		Applying = false;
		++StateGeneration;
		CaptureTick = UINT32_MAX;
		FinishRequest(true, {});
	} catch (const std::exception &error) {
		Stopped = true;
		FinishRequest(false, error.what());
		RetroCoreFatal(error.what());
	} catch (...) {
		Stopped = true;
		FinishRequest(false, "The engine stopped while restoring the saved game.");
		throw;
	}
}

void RetroRuntimeEngineFrame()
{
	CaptureVisual = false;
	if (Applying.load()) return;
	RetroRuntimeService();
	if (SessionMode != Mode::Play || Stopped.load()) return;
	const bool wanted = RecordWanted.load() || net::WorldStreamRequested();
	if (!wanted) {
		WantWasEnabled = false;
		return;
	}
	if (!WantWasEnabled) CaptureTick = UINT32_MAX;
	WantWasEnabled = true;
	std::string reason;
	if (!EngineSnapshotReady(reason)) {
		// Modal transactions and resource-loading stacks are not resumable.
		// Preserve their displayed output for a continuous read-only movie.
		CaptureVisual = WorldSeen;
		CaptureTick = UINT32_MAX;
		return;
	}
	if (CaptureTick == sgdwGameLoops) return;
	try {
		auto snapshot = CaptureEngineSnapshot();
		CaptureTick = sgdwGameLoops;
		WorldSeen = true;
		SnapshotBytes = static_cast<uint32_t>(snapshot.size());
		++SnapshotCount;
		std::lock_guard lock(Mutex);
		PendingCapture = CapturedFrame { std::move(snapshot), sgdwGameLoops, false };
	} catch (const std::exception &error) {
		RecordWanted = false;
		RecordStatus = 3;
		RetroCoreNotify(std::string("Snapshot recording stopped: ") + error.what());
	}
}

void RetroRuntimeCapturePresentation(SDL_Surface *surface)
{
	if (!CaptureVisual) return;
	CaptureVisual = false;
	Bytes video(VisualBytes);
	if (SDL_ConvertPixels(640, 480, surface->format->format, surface->pixels,
	        surface->pitch, SDL_PIXELFORMAT_RGB888, video.data(), 640 * sizeof(uint32_t))
	    != 0)
		throw std::runtime_error(SDL_GetError());
	SnapshotBytes = static_cast<uint32_t>(video.size());
	++SnapshotCount;
	std::lock_guard lock(Mutex);
	PendingCapture = CapturedFrame { std::move(video), sgdwGameLoops, true };
}

void RetroRuntimeMainFrame(int16_t *audio, size_t frames)
{
	if (Stopped.load()) return;
	const uint32_t elapsed = static_cast<uint32_t>(FrontendFrames++ * 1000 / 60);
	try {
		net::PollWorldSession();
		if (SessionMode == Mode::Play) {
			const bool record = RecordWanted.load();
			const bool streaming = net::WorldStreamRequested();
			if (!record && Recorder.Active()) {
				Recorder.Stop();
				RecordStatus = 2;
			}
			if (record || net::WorldStreamSubscribed()) {
				for (size_t i = 0; i < frames * 2; ++i)
					RecordedAudio.push_back(audio[i]);
				while (RecordedAudio.size() > MediaAudioSamples)
					RecordedAudio.pop_front();
			} else
				RecordedAudio.clear();
			std::optional<CapturedFrame> snapshot;
			{
				std::lock_guard lock(Mutex);
				snapshot.swap(PendingCapture);
			}
			if (snapshot && (record || streaming)) {
				if (!snapshot->visual) Metadata.viewSlot = InspectEngineSnapshot(snapshot->data).player;
				Metadata.playerMask = 0;
				// The snapshot carries all replicas; a native player mask is read
				// from the provider, never inferred from frontend endpoint numbers.
				const auto peer = net::GetCheckpointPeerState();
				Metadata.playerMask = peer.joined ? peer.playerMask : static_cast<uint8_t>(1U << Metadata.viewSlot);
				net::UpdateWorldSessionMetadata(Metadata);
				auto media = MediaEnvelope(snapshot->data, RecordedAudio, snapshot->visual);
				if (record) {
					if (!Recorder.Active()) {
						std::filesystem::create_directories(ReplayPath.parent_path());
						if (std::filesystem::exists(ReplayPath)) {
							const auto history = ReplayPath.parent_path() / ("recording-" + checkpoint::Hex(checkpoint::NewId()) + ".npr");
							std::filesystem::rename(ReplayPath, history);
						}
						Recorder.Start(ReplayPath, Metadata);
						RecordingOrigin = elapsed;
						RecordStatus = 1;
						RetroCoreNotify("Recording this player's complete world view and audio to replays/latest.npr.");
					}
					Recorder.Append(media, snapshot->tick, elapsed - RecordingOrigin);
				}
				if (streaming) {
					net::PublishWorldSnapshot(media, snapshot->tick, elapsed);
				}
			}
			return;
		}
		if (SessionMode == Mode::Replay) {
			if (PassiveWorldReady.load() && !PlaybackClockStarted) {
				PlaybackClockStarted = true;
				PlaybackOrigin = elapsed;
			}
			const auto replayElapsed = PlaybackClockStarted ? elapsed - PlaybackOrigin : 0;
			if (!ReplayOpened) {
				Reader.Open(ReplayPath);
				CheckMetadata(Reader.Metadata());
				ReplayOpened = true;
				PlaybackStatus = 1;
			}
			if (!NextReplay && PlaybackStatus != 3) {
				net::WorldReplayFrame next;
				if (Reader.Next(next))
					NextReplay = std::move(next);
				else
					PlaybackStatus = 3;
			}
			if (NextReplay && NextReplay->elapsedMs <= replayElapsed) {
				std::lock_guard lock(Mutex);
				if (!PendingView) {
					PendingView = std::move(NextReplay);
					NextReplay.reset();
					PlaybackStatus = 2;
				}
			}
		} else {
			const auto status = net::GetWorldObserverStatus();
			PlaybackStatus = static_cast<uint32_t>(status.state);
			if (status.metadata) CheckMetadata(*status.metadata);
			bool canReceive;
			{
				std::lock_guard lock(Mutex);
				canReceive = !PendingView.has_value();
			}
			if (canReceive) {
				if (auto frame = net::TakeObservedWorldSnapshot()) {
					std::lock_guard lock(Mutex);
					PendingView = std::move(frame);
				}
			}
		}
		Condition.notify_all();
		std::fill_n(audio, frames * 2, 0);
		{
			std::lock_guard lock(Mutex);
			for (size_t i = 0; i < frames * 2 && !PlaybackAudio.empty(); ++i) {
				audio[i] = PlaybackAudio.front();
				PlaybackAudio.pop_front();
			}
		}
	} catch (const std::exception &error) {
		if (SessionMode == Mode::Play) {
			RecordWanted = false;
			RecordStatus = 3;
			try {
				Recorder.Stop();
			} catch (...) {
			}
		} else {
			PlaybackStatus = 4;
			Stopped = true;
			Condition.notify_all();
		}
		RetroCoreNotify(std::string("Session recording/view error: ") + error.what());
	}
}

bool RetroRuntimeApplyViewFrame()
{
	if (Stopped.load() && !RetroCoreIsUnloading())
		RetroCoreFatal("The replay or spectator stream stopped after an error.");
	std::optional<net::WorldReplayFrame> frame;
	{
		std::lock_guard lock(Mutex);
		frame.swap(PendingView);
	}
	if (!frame) return PassiveWorldReady.load() || ViewIsVisual;
	try {
		std::vector<int16_t> audio;
		bool visual;
		auto snapshot = DecodeMedia(frame->snapshot, audio, visual);
		if (visual) {
			ViewVideo = snapshot;
		} else {
			Applying = true;
			RestoreEngineSnapshot(snapshot);
			Applying = false;
			gbRunGame = true;
		}
		ViewIsVisual = visual;
		PassiveWorldReady = true;
		SnapshotBytes = static_cast<uint32_t>(snapshot.size());
		++SnapshotCount;
		std::lock_guard lock(Mutex);
		for (auto value : audio)
			PlaybackAudio.push_back(value);
		while (PlaybackAudio.size() > 44100 * 2)
			PlaybackAudio.pop_front();
		return true;
	} catch (const std::exception &error) {
		PlaybackStatus = 4;
		Stopped = true;
		RetroCoreFatal(std::string("Read-only world restoration failed: ") + error.what());
	}
}

bool RetroRuntimePresentView()
{
	if (!ViewIsVisual) return false;
	std::unique_ptr<SDL_Surface, decltype(&SDL_FreeSurface)> surface(
	    SDL_CreateRGBSurfaceWithFormatFrom(ViewVideo.data(), 640, 480, 32, 640 * sizeof(uint32_t), SDL_PIXELFORMAT_RGB888), SDL_FreeSurface);
	if (!surface) RetroCoreFatal(SDL_GetError());
	RetroCorePresent(surface.get());
	return true;
}

void RetroRuntimeWaitView()
{
	std::unique_lock lock(Mutex);
	Condition.wait_for(lock, std::chrono::milliseconds(25), [] { return PendingView.has_value() || Stopped.load(); });
	if (Stopped.load() && !RetroCoreIsUnloading()) {
		lock.unlock();
		RetroCoreFatal("The replay or spectator stream could not be opened.");
	}
}

size_t RetroRuntimeStateSize() { return StateCapacity; }
bool RetroRuntimeSerialize(void *data, size_t size)
{
	if (data == nullptr || size < StateCapacity || RetroRuntimeReadOnly() || HasNetworkParty()) return false;
	Bytes snapshot;
	if (!PerformRequest(Request::Save, snapshot) || snapshot.size() > size) return false;
	std::memset(data, 0, size);
	std::memcpy(data, snapshot.data(), snapshot.size());
	return true;
}
bool RetroRuntimeUnserialize(const void *data, size_t size)
{
	if (data == nullptr || size < StateHeaderSize || size > StateCapacity || RetroRuntimeReadOnly() || HasNetworkParty()) return false;
	Bytes snapshot(static_cast<const std::byte *>(data), static_cast<const std::byte *>(data) + size);
	return PerformRequest(Request::Load, snapshot);
}
uint32_t RetroRuntimeMode() { return static_cast<uint32_t>(SessionMode); }
uint32_t RetroRuntimeRecordingStatus() { return RecordStatus.load(); }
uint32_t RetroRuntimePlaybackStatus() { return PlaybackStatus.load(); }
uint32_t RetroRuntimeSnapshotCount() { return SnapshotCount.load(); }
uint32_t RetroRuntimeSnapshotBytes() { return SnapshotBytes.load(); }
uint32_t RetroRuntimeStateGeneration() { return StateGeneration.load(); }
} // namespace devilution
