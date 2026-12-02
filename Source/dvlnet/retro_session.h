#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace devilution::net {

// A recording of successive complete engine states from one player's view.
// This is neither a BSV input movie nor a deterministic network simulation.
inline constexpr std::size_t WorldSnapshotLimit = 32 * 1024 * 1024;
inline constexpr std::size_t WorldEncodedFrameLimit = WorldSnapshotLimit + 65536;
using WorldBytes = std::vector<std::byte>;

struct WorldReplayMetadata {
	std::uint8_t viewSlot = 0;
	std::uint8_t playerMask = 1;
	std::uint8_t mode = 0; // bit 0: shareware, bit 1: Hellfire
	std::uint32_t ticksPerSecond = 20;
	std::array<std::uint8_t, 32> build {};
	std::array<std::uint8_t, 32> content {};
};

struct WorldReplayFrame {
	WorldBytes snapshot;
	std::uint64_t sequence = 0;
	std::uint32_t tick = 0;
	std::uint32_t elapsedMs = 0;
	bool keyframe = false;
};

// Pure, bounded codecs. Invalid/corrupt/truncated input throws before any
// decoded state is returned. A delta requires its exact predecessor.
std::vector<unsigned char> EncodeWorldMetadata(const WorldReplayMetadata &metadata);
WorldReplayMetadata DecodeWorldMetadata(std::span<const unsigned char> bytes);

class WorldFrameEncoder {
public:
	std::vector<unsigned char> Encode(std::span<const std::byte> snapshot,
	    std::uint32_t tick, std::uint32_t elapsedMs, bool forceKeyframe = false);
	void Reset();

private:
	WorldBytes previous_;
	std::uint64_t sequence_ = 0;
	std::uint32_t elapsedMs_ = 0;
};

class WorldFrameDecoder {
public:
	WorldReplayFrame Decode(std::span<const unsigned char> encoded);
	void Reset();

private:
	WorldBytes previous_;
	std::uint64_t sequence_ = 0;
	std::uint32_t elapsedMs_ = 0;
};

class WorldReplayWriter {
public:
	void Start(const std::filesystem::path &path, const WorldReplayMetadata &metadata);
	void Append(std::span<const std::byte> snapshot, std::uint32_t tick, std::uint32_t elapsedMs);
	void Stop();
	bool Active() const { return file_.is_open(); }

private:
	std::ofstream file_;
	WorldFrameEncoder encoder_;
};

class WorldReplayReader {
public:
	void Open(const std::filesystem::path &path);
	const WorldReplayMetadata &Metadata() const { return metadata_; }
	// false only at a clean record boundary. A partial last record is an error.
	bool Next(WorldReplayFrame &frame);
	void Close();

private:
	std::ifstream file_;
	WorldReplayMetadata metadata_;
	WorldFrameDecoder decoder_;
	std::uint64_t expectedSequence_ = 1;
};

struct WorldObserverStatus {
	enum class State { Disabled,
		Waiting,
		Streaming,
		Ended,
		Failed };
	State state = State::Disabled;
	std::string message;
	std::optional<WorldReplayMetadata> metadata;
};

class RetroNetTransport;
// Injectable instance for deterministic relay/lifecycle tests. It has the
// same locking contract as the global convenience bridge below.
class WorldSession {
public:
	explicit WorldSession(RetroNetTransport &transport);
	~WorldSession();
	WorldSession(const WorldSession &) = delete;
	WorldSession &operator=(const WorldSession &) = delete;
	void Configure(const WorldReplayMetadata &metadata, bool observer, std::uint8_t targetSlot = 0);
	void UpdateMetadata(const WorldReplayMetadata &metadata);
	void Reset();
	void Poll();
	bool Subscribed();
	bool Requested();
	bool Publish(std::span<const std::byte> snapshot, std::uint32_t tick, std::uint32_t elapsedMs);
	std::optional<WorldReplayFrame> Take();
	WorldObserverStatus Status();

private:
	struct Impl;
	std::unique_ptr<Impl> impl_;
};

// Configure before starting the engine. All bridge calls are thread-safe;
// the engine snapshot itself must still be captured/restored by its owner.
// The frontend thread continues to call the normal RetroNetPump().
// An observer must never create/join a native Diablo provider or save heroes.
void ConfigureWorldSession(const WorldReplayMetadata &metadata, bool observer, std::uint8_t targetSlot = 0);
void UpdateWorldSessionMetadata(const WorldReplayMetadata &metadata);
void ResetWorldSession();
void PollWorldSession();
// Subscribed remains true while flow control temporarily prevents capture.
bool WorldStreamSubscribed();
bool WorldStreamRequested();
bool PublishWorldSnapshot(std::span<const std::byte> snapshot, std::uint32_t tick, std::uint32_t elapsedMs);
std::optional<WorldReplayFrame> TakeObservedWorldSnapshot();
WorldObserverStatus GetWorldObserverStatus();

} // namespace devilution::net
