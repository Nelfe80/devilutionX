#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <vector>

namespace devilution::net {

// The engine protocol is intentionally distinct from the standalone TCP and
// ZeroTier protocols. All peers must load the same NelfePlay core build.
inline constexpr char RetroNetProtocolVersion[] = "nelfeplay-devilutionx-7";
inline constexpr std::size_t RetroNetMaxPlayers = 4;
inline constexpr std::size_t RetroNetMaxObservers = 4;
inline constexpr std::size_t RetroNetHeaderSize = 12;
inline constexpr std::size_t RetroNetMaxPayload = 65536 - RetroNetHeaderSize;

enum class RetroPacketKind : std::uint8_t { Data = 1,
	Reject = 2,
	Control = 3,
	World = 4,
	Party = 5 };

inline constexpr std::uint8_t CheckpointBroadcast = 0xFF;
inline constexpr std::size_t CheckpointControlMaxBytes = 4096;

struct CheckpointControl {
	enum class Kind { Message,
		PeerLeft,
		SessionEnded };
	Kind kind = Kind::Message;
	std::uint8_t senderSlot = CheckpointBroadcast;
	std::vector<unsigned char> bytes;
};

struct CheckpointPeerState {
	bool joined = false;
	std::uint8_t localSlot = CheckpointBroadcast;
	std::uint8_t playerMask = 0;
	std::uint64_t generation = 0;
	std::uint32_t epoch = 0;
};

struct CheckpointQueueState {
	std::size_t nativeMessages = 0;   // parsed messages waiting for game dispatch
	std::size_t inboundMessages = 0;  // wire PT_MESSAGE awaiting provider parsing
	std::size_t outboundMessages = 0; // wire PT_MESSAGE not yet handed to frontend
	std::size_t pendingLifecycle = 0; // join/connect/leave awaiting provider parsing
	std::size_t pendingControlRequests = 0;
};

struct CheckpointControlRequest {
	std::uint8_t destinationSlot = CheckpointBroadcast;
	std::vector<unsigned char> bytes;
};

struct RetroNetEvent {
	enum class Type { Packet,
		Disconnected };
	Type type = Type::Packet;
	std::uint16_t client = 0;
	std::uint32_t epoch = 0;
	RetroPacketKind kind = RetroPacketKind::Data;
	std::vector<unsigned char> data;
};

struct RetroNetOutbound {
	std::uint16_t destination;
	std::vector<unsigned char> wire;
};

struct RetroNetState {
	bool active = false;
	bool healthy = true;
	std::uint16_t client = 0;
	std::uint64_t generation = 0;
};

/**
 * Queue boundary between RetroArch's thread and the engine/network workers.
 * No method invokes a frontend callback. A failed/overflowed transport stays
 * failed until Start(), so lost reliable packets cannot silently desynchronize
 * a game. Client IDs are opaque 16-bit addresses, never Diablo player indices.
 */
class RetroNetTransport {
public:
	static constexpr std::size_t QueuePacketLimit = 1024;
	static constexpr std::size_t QueueByteLimit = 4 * 1024 * 1024;

	void Start(std::uint16_t client);
	void Stop();
	bool Connected(std::uint16_t client);
	void Disconnected(std::uint16_t client);
	bool Receive(const void *data, std::size_t size, std::uint16_t client);
	bool Queue(std::uint64_t generation, std::uint16_t destination,
	    std::uint32_t epoch, const std::vector<unsigned char> &data,
	    RetroPacketKind kind = RetroPacketKind::Data);
	bool TakeIncoming(std::uint64_t generation, RetroNetEvent &event);
	std::deque<RetroNetOutbound> TakeOutgoing(std::uint64_t generation);
	RetroNetState State() const;
	bool HasPeer(std::uint16_t client) const;
	std::uint32_t NewGameEpoch();
	void PublishCheckpointState(std::uint64_t generation, std::uint32_t epoch,
	    std::uint8_t localSlot, std::uint8_t playerMask, bool joined,
	    std::size_t nativeMessages);
	CheckpointPeerState CheckpointState() const;
	CheckpointQueueState CheckpointQueues() const;
	bool QueueCheckpointControl(std::uint8_t destination, const std::vector<unsigned char> &bytes);
	bool TakeCheckpointControlRequest(std::uint64_t generation, std::uint32_t epoch, CheckpointControlRequest &request);
	bool PushCheckpointControl(std::uint64_t generation, std::uint32_t epoch, CheckpointControl control);
	std::vector<CheckpointControl> TakeCheckpointControls();
	void SetCheckpointRosterLocked(bool locked);
	bool CheckpointRosterLocked() const;
	// Observer traffic has separate bounded queues. A stalled observer never
	// invalidates reliable gameplay packets or consumes a native player seat.
	bool QueueWorld(std::uint64_t generation, std::uint16_t destination, const std::vector<unsigned char> &data);
	bool TakeWorldIncoming(std::uint64_t generation, RetroNetEvent &event);
	bool WorldPeerHealthy(std::uint16_t client) const;
	bool MarkObserver(std::uint16_t client);
	bool IsObserver(std::uint16_t client) const;
	bool MarkPlayer(std::uint8_t slot, std::uint16_t client);
	void RemovePlayer(std::uint8_t slot);
	std::optional<std::uint16_t> PlayerEndpoint(std::uint8_t slot) const;
	// Party traffic (automatic entry and group-save transfers) exists before a
	// native Diablo join. It has its own bounded queues and recoverable
	// backpressure: a full party queue never invalidates gameplay packets.
	bool QueueParty(std::uint64_t generation, std::uint16_t destination, const std::vector<unsigned char> &data);
	bool TakeParty(std::uint64_t generation, RetroNetEvent &event);
	std::size_t PartyOutgoingBytes() const;
	std::vector<std::uint16_t> Peers() const;
	// The host may reserve a native slot for a connection before it joins.
	void ReserveSlot(std::uint16_t client, std::uint8_t slot);
	std::optional<std::uint8_t> ReservedSlot(std::uint16_t client) const;
	void ClearReservations();
	// Native seat of the RetroArch host (the relay). 0 unless an automatic
	// party restores a group whose host sat elsewhere; reset by Start().
	void SetHostSlot(std::uint8_t slot);
	std::uint8_t HostSlot() const;

private:
	void ClearQueues();
	void Fail();
	mutable std::mutex mutex_;
	RetroNetState state_;
	std::set<std::uint16_t> peers_;
	std::deque<RetroNetEvent> incoming_;
	std::deque<RetroNetOutbound> outgoing_;
	std::size_t incomingBytes_ = 0;
	std::size_t outgoingBytes_ = 0;
	std::uint32_t nextEpoch_ = 0;
	CheckpointPeerState checkpointState_;
	std::size_t checkpointNativeMessages_ = 0;
	std::deque<CheckpointControlRequest> checkpointRequests_;
	std::vector<CheckpointControl> checkpointEvents_;
	bool checkpointRosterLocked_ = false;
	std::deque<RetroNetEvent> worldIncoming_;
	std::deque<RetroNetOutbound> worldOutgoing_;
	std::size_t worldIncomingBytes_ = 0;
	std::size_t worldOutgoingBytes_ = 0;
	std::set<std::uint16_t> observers_;
	std::set<std::uint16_t> worldFailed_;
	std::map<std::uint8_t, std::uint16_t> playerEndpoints_;
	std::deque<RetroNetEvent> partyIncoming_;
	std::deque<RetroNetOutbound> partyOutgoing_;
	std::size_t partyIncomingBytes_ = 0;
	std::size_t partyOutgoingBytes_ = 0;
	std::map<std::uint16_t, std::uint8_t> reservedSlots_;
	std::uint8_t hostSlot_ = 0;
};

// These callbacks are called ONLY on the RetroArch thread. The engine can use
// RetroNetBridge(), RetroNetIsActive() and RetroNetIsHost() from its worker.
using RetroNetSend = void (*)(int, const void *, std::size_t, std::uint16_t);
void RetroNetStart(std::uint16_t client, RetroNetSend send);
void RetroNetStop();
bool RetroNetConnected(std::uint16_t client);
void RetroNetDisconnected(std::uint16_t client);
void RetroNetReceive(const void *data, std::size_t size, std::uint16_t client);
void RetroNetPump();
bool RetroNetIsActive();
bool RetroNetIsHost();
RetroNetTransport &RetroNetBridge();

// Game-worker API. Pump the native provider with
// DvlNet_PumpCheckpointControl() before polling/probing, including while game
// logic is paused at a checkpoint barrier. Broadcast excludes the sender.
bool SendCheckpointControl(std::uint8_t destinationSlot, const std::vector<unsigned char> &bytes);
std::vector<CheckpointControl> PollCheckpointControls();
CheckpointPeerState GetCheckpointPeerState();
CheckpointQueueState GetCheckpointQueueState();
void SetCheckpointRosterLocked(bool locked);
// Native seat that coordinates group checkpoints (the RetroArch host's seat).
std::uint8_t GetCheckpointHostSlot();

} // namespace devilution::net
