#include "dvlnet/retro_netpacket.h"

#include <algorithm>
#include <cstring>
#include <utility>

namespace devilution::net {
namespace {

constexpr unsigned char Magic[] { 'N', 'D', 'X', '1' };
constexpr std::uint16_t Broadcast = 0xFFFF;
RetroNetTransport Bridge;
RetroNetSend FrontendSend = nullptr; // accessed only on the frontend thread

} // namespace

void RetroNetTransport::ClearQueues()
{
	incoming_.clear();
	outgoing_.clear();
	incomingBytes_ = outgoingBytes_ = 0;
	checkpointRequests_.clear();
	checkpointEvents_.clear();
	checkpointState_ = {};
	checkpointNativeMessages_ = 0;
	checkpointRosterLocked_ = false;
	worldIncoming_.clear();
	worldOutgoing_.clear();
	worldIncomingBytes_ = worldOutgoingBytes_ = 0;
	observers_.clear();
	worldFailed_.clear();
	playerEndpoints_.clear();
	partyIncoming_.clear();
	partyOutgoing_.clear();
	partyIncomingBytes_ = partyOutgoingBytes_ = 0;
	reservedSlots_.clear();
}

void RetroNetTransport::Fail()
{
	state_.healthy = false;
	ClearQueues();
}

void RetroNetTransport::Start(std::uint16_t client)
{
	std::lock_guard<std::mutex> lock(mutex_);
	++state_.generation;
	state_.active = client != Broadcast;
	state_.healthy = true;
	state_.client = client;
	hostSlot_ = 0;
	peers_.clear();
	ClearQueues();
}

void RetroNetTransport::Stop()
{
	std::lock_guard<std::mutex> lock(mutex_);
	const bool wasJoined = checkpointState_.joined;
	++state_.generation;
	state_.active = false;
	peers_.clear();
	ClearQueues();
	if (wasJoined)
		checkpointEvents_.push_back({ CheckpointControl::Kind::SessionEnded, CheckpointBroadcast, {} });
}

bool RetroNetTransport::Connected(std::uint16_t client)
{
	std::lock_guard<std::mutex> lock(mutex_);
	if (!state_.active || !state_.healthy || state_.client != 0 || client == 0 || client == Broadcast)
		return false;
	if (peers_.count(client) != 0)
		return true;
	// Role negotiation happens inside the core. Even a locked native roster
	// may admit a passive observer; HandleJoin still rejects new players.
	if (peers_.size() >= RetroNetMaxPlayers + RetroNetMaxObservers - 1)
		return false;
	peers_.insert(client);
	return true;
}

void RetroNetTransport::Disconnected(std::uint16_t client)
{
	std::lock_guard<std::mutex> lock(mutex_);
	if (!state_.active || state_.client != 0 || peers_.erase(client) == 0)
		return;
	const bool wasObserver = observers_.erase(client) != 0;
	worldFailed_.erase(client);
	reservedSlots_.erase(client);
	for (auto it = partyIncoming_.begin(); it != partyIncoming_.end();) {
		if (it->client == client) {
			partyIncomingBytes_ -= it->data.size();
			it = partyIncoming_.erase(it);
		} else {
			++it;
		}
	}
	for (auto it = partyOutgoing_.begin(); it != partyOutgoing_.end();) {
		if (it->destination == client) {
			partyOutgoingBytes_ -= it->wire.size();
			it = partyOutgoing_.erase(it);
		} else {
			++it;
		}
	}
	for (auto it = playerEndpoints_.begin(); it != playerEndpoints_.end();) {
		if (it->second == client)
			it = playerEndpoints_.erase(it);
		else
			++it;
	}
	for (auto it = worldIncoming_.begin(); it != worldIncoming_.end();) {
		if (it->client == client) {
			worldIncomingBytes_ -= it->data.size();
			it = worldIncoming_.erase(it);
		} else {
			++it;
		}
	}
	for (auto it = worldOutgoing_.begin(); it != worldOutgoing_.end();) {
		if (it->destination == client) {
			worldOutgoingBytes_ -= it->wire.size();
			it = worldOutgoing_.erase(it);
		} else {
			++it;
		}
	}
	// An address can be reused by the frontend. Never deliver queued traffic
	// belonging to its former connection to a later occupant of that address.
	for (auto it = incoming_.begin(); it != incoming_.end();) {
		if (it->client == client) {
			incomingBytes_ -= it->data.size();
			it = incoming_.erase(it);
		} else {
			++it;
		}
	}
	for (auto it = outgoing_.begin(); it != outgoing_.end();) {
		if (it->destination == client) {
			outgoingBytes_ -= it->wire.size();
			it = outgoing_.erase(it);
		} else {
			++it;
		}
	}
	if (wasObserver)
		return; // passive viewers are never part of native lifecycle barriers
	if (incoming_.size() >= QueuePacketLimit) {
		Fail();
		return;
	}
	RetroNetEvent event;
	event.type = RetroNetEvent::Type::Disconnected;
	event.client = client;
	incoming_.push_back(std::move(event));
}

bool RetroNetTransport::Receive(const void *data, std::size_t size, std::uint16_t client)
{
	std::lock_guard<std::mutex> lock(mutex_);
	if (!state_.active || !state_.healthy || data == nullptr || size < RetroNetHeaderSize || size > 65536)
		return false;
	// Guests send only to the host; all guest-to-guest data is validated and
	// relayed by that host. A guest therefore accepts no direct peer packets.
	if (state_.client == 0 ? peers_.count(client) == 0 : client != 0)
		return false;
	const auto *bytes = static_cast<const unsigned char *>(data);
	if (std::memcmp(bytes, Magic, sizeof(Magic)) != 0 || bytes[5] != 0 || bytes[6] != 0 || bytes[7] != 0)
		return false;
	const auto kind = static_cast<RetroPacketKind>(bytes[4]);
	const std::size_t payloadSize = size - RetroNetHeaderSize;
	if (kind == RetroPacketKind::World) {
		if (payloadSize == 0 || worldFailed_.count(client) != 0)
			return false;
		if (worldIncoming_.size() >= QueuePacketLimit || payloadSize > QueueByteLimit - worldIncomingBytes_) {
			worldFailed_.insert(client);
			return false;
		}
		RetroNetEvent event;
		event.client = client;
		event.kind = kind;
		event.data.assign(bytes + RetroNetHeaderSize, bytes + size);
		worldIncomingBytes_ += payloadSize;
		worldIncoming_.push_back(std::move(event));
		return true;
	}
	if (observers_.count(client) != 0)
		return false; // observers can never inject turns, commands or checkpoint controls
	if (kind == RetroPacketKind::Party) {
		if (payloadSize == 0 || partyIncoming_.size() >= QueuePacketLimit || payloadSize > QueueByteLimit - partyIncomingBytes_)
			return false; // the party protocol retransmits; gameplay stays healthy
		RetroNetEvent event;
		event.client = client;
		event.kind = kind;
		event.data.assign(bytes + RetroNetHeaderSize, bytes + size);
		partyIncomingBytes_ += payloadSize;
		partyIncoming_.push_back(std::move(event));
		return true;
	}
	if ((kind != RetroPacketKind::Data && kind != RetroPacketKind::Reject && kind != RetroPacketKind::Control)
	    || (kind == RetroPacketKind::Data && payloadSize < 3)
	    || (kind == RetroPacketKind::Reject && payloadSize != 5)
	    || (kind == RetroPacketKind::Control && (payloadSize < 2 || payloadSize > CheckpointControlMaxBytes + 2)))
		return false;
	if (incoming_.size() >= QueuePacketLimit || payloadSize > QueueByteLimit - incomingBytes_) {
		Fail();
		return false;
	}
	RetroNetEvent event;
	event.client = client;
	event.kind = kind;
	event.epoch = static_cast<std::uint32_t>(bytes[8])
	    | (static_cast<std::uint32_t>(bytes[9]) << 8)
	    | (static_cast<std::uint32_t>(bytes[10]) << 16)
	    | (static_cast<std::uint32_t>(bytes[11]) << 24);
	event.data.assign(bytes + RetroNetHeaderSize, bytes + size);
	incomingBytes_ += payloadSize;
	incoming_.push_back(std::move(event));
	return true;
}

bool RetroNetTransport::Queue(std::uint64_t generation, std::uint16_t destination,
    std::uint32_t epoch, const std::vector<unsigned char> &data, RetroPacketKind kind)
{
	std::lock_guard<std::mutex> lock(mutex_);
	if (!state_.active || !state_.healthy || state_.generation != generation || data.size() > RetroNetMaxPayload
	    || (kind == RetroPacketKind::Data && data.size() < 3)
	    || (kind == RetroPacketKind::Reject && data.size() != 5)
	    || (kind == RetroPacketKind::Control && (data.size() < 2 || data.size() > CheckpointControlMaxBytes + 2))
	    || (kind != RetroPacketKind::Data && kind != RetroPacketKind::Reject && kind != RetroPacketKind::Control))
		return false;
	if (state_.client == 0 ? peers_.count(destination) == 0 : destination != 0)
		return false;
	const std::size_t bytes = data.size() + RetroNetHeaderSize;
	if (outgoing_.size() >= QueuePacketLimit || bytes > QueueByteLimit - outgoingBytes_) {
		Fail();
		return false;
	}
	RetroNetOutbound outgoing { destination, std::vector<unsigned char>(RetroNetHeaderSize, 0) };
	std::copy(std::begin(Magic), std::end(Magic), outgoing.wire.begin());
	outgoing.wire[4] = static_cast<unsigned char>(kind);
	for (unsigned i = 0; i < 4; ++i)
		outgoing.wire[8 + i] = static_cast<unsigned char>(epoch >> (8 * i));
	outgoing.wire.insert(outgoing.wire.end(), data.begin(), data.end());
	outgoingBytes_ += bytes;
	outgoing_.push_back(std::move(outgoing));
	return true;
}

bool RetroNetTransport::TakeIncoming(std::uint64_t generation, RetroNetEvent &event)
{
	std::lock_guard<std::mutex> lock(mutex_);
	if (state_.generation != generation || !state_.active || !state_.healthy || incoming_.empty())
		return false;
	event = std::move(incoming_.front());
	incoming_.pop_front();
	incomingBytes_ -= event.data.size();
	return true;
}

std::deque<RetroNetOutbound> RetroNetTransport::TakeOutgoing(std::uint64_t generation)
{
	std::lock_guard<std::mutex> lock(mutex_);
	std::deque<RetroNetOutbound> result;
	if (state_.generation != generation || !state_.active || !state_.healthy)
		return result;
	result.swap(outgoing_);
	outgoingBytes_ = 0;
	while (!worldOutgoing_.empty()) {
		result.push_back(std::move(worldOutgoing_.front()));
		worldOutgoing_.pop_front();
	}
	worldOutgoingBytes_ = 0;
	while (!partyOutgoing_.empty()) {
		result.push_back(std::move(partyOutgoing_.front()));
		partyOutgoing_.pop_front();
	}
	partyOutgoingBytes_ = 0;
	return result;
}

bool RetroNetTransport::QueueParty(std::uint64_t generation, std::uint16_t destination, const std::vector<unsigned char> &data)
{
	std::lock_guard<std::mutex> lock(mutex_);
	if (!state_.active || !state_.healthy || state_.generation != generation || data.empty()
	    || data.size() > RetroNetMaxPayload || observers_.count(destination) != 0
	    || (state_.client == 0 ? peers_.count(destination) == 0 : destination != 0))
		return false;
	const auto bytes = data.size() + RetroNetHeaderSize;
	if (partyOutgoing_.size() >= QueuePacketLimit || bytes > QueueByteLimit - partyOutgoingBytes_)
		return false;
	RetroNetOutbound output { destination, std::vector<unsigned char>(RetroNetHeaderSize, 0) };
	std::copy(std::begin(Magic), std::end(Magic), output.wire.begin());
	output.wire[4] = static_cast<unsigned char>(RetroPacketKind::Party);
	output.wire.insert(output.wire.end(), data.begin(), data.end());
	partyOutgoingBytes_ += bytes;
	partyOutgoing_.push_back(std::move(output));
	return true;
}

bool RetroNetTransport::TakeParty(std::uint64_t generation, RetroNetEvent &event)
{
	std::lock_guard<std::mutex> lock(mutex_);
	if (state_.generation != generation || !state_.active || !state_.healthy || partyIncoming_.empty())
		return false;
	event = std::move(partyIncoming_.front());
	partyIncoming_.pop_front();
	partyIncomingBytes_ -= event.data.size();
	return true;
}

std::size_t RetroNetTransport::PartyOutgoingBytes() const
{
	std::lock_guard<std::mutex> lock(mutex_);
	return partyOutgoingBytes_;
}

std::vector<std::uint16_t> RetroNetTransport::Peers() const
{
	std::lock_guard<std::mutex> lock(mutex_);
	std::vector<std::uint16_t> result;
	for (const auto client : peers_)
		if (observers_.count(client) == 0)
			result.push_back(client);
	return result;
}

void RetroNetTransport::ReserveSlot(std::uint16_t client, std::uint8_t slot)
{
	std::lock_guard<std::mutex> lock(mutex_);
	if (slot > 0 && slot < RetroNetMaxPlayers)
		reservedSlots_[client] = slot;
}

std::optional<std::uint8_t> RetroNetTransport::ReservedSlot(std::uint16_t client) const
{
	std::lock_guard<std::mutex> lock(mutex_);
	const auto found = reservedSlots_.find(client);
	if (found == reservedSlots_.end())
		return std::nullopt;
	return found->second;
}

void RetroNetTransport::SetHostSlot(std::uint8_t slot)
{
	std::lock_guard<std::mutex> lock(mutex_);
	if (slot < RetroNetMaxPlayers)
		hostSlot_ = slot;
}

std::uint8_t RetroNetTransport::HostSlot() const
{
	std::lock_guard<std::mutex> lock(mutex_);
	return hostSlot_;
}

void RetroNetTransport::ClearReservations()
{
	std::lock_guard<std::mutex> lock(mutex_);
	reservedSlots_.clear();
}

bool RetroNetTransport::QueueWorld(std::uint64_t generation, std::uint16_t destination, const std::vector<unsigned char> &data)
{
	std::lock_guard<std::mutex> lock(mutex_);
	if (!state_.active || !state_.healthy || state_.generation != generation || data.empty()
	    || data.size() > RetroNetMaxPayload || worldFailed_.count(destination) != 0
	    || (state_.client == 0 ? peers_.count(destination) == 0 : destination != 0))
		return false;
	const auto bytes = data.size() + RetroNetHeaderSize;
	if (worldOutgoing_.size() >= QueuePacketLimit || bytes > QueueByteLimit - worldOutgoingBytes_)
		return false; // backpressure is recoverable, unlike lost gameplay packets
	RetroNetOutbound output { destination, std::vector<unsigned char>(RetroNetHeaderSize, 0) };
	std::copy(std::begin(Magic), std::end(Magic), output.wire.begin());
	output.wire[4] = static_cast<unsigned char>(RetroPacketKind::World);
	output.wire.insert(output.wire.end(), data.begin(), data.end());
	worldOutgoingBytes_ += bytes;
	worldOutgoing_.push_back(std::move(output));
	return true;
}

bool RetroNetTransport::TakeWorldIncoming(std::uint64_t generation, RetroNetEvent &event)
{
	std::lock_guard<std::mutex> lock(mutex_);
	if (state_.generation != generation || !state_.active || !state_.healthy || worldIncoming_.empty())
		return false;
	event = std::move(worldIncoming_.front());
	worldIncoming_.pop_front();
	worldIncomingBytes_ -= event.data.size();
	return true;
}

bool RetroNetTransport::WorldPeerHealthy(std::uint16_t client) const
{
	std::lock_guard<std::mutex> lock(mutex_);
	return state_.active && state_.healthy && worldFailed_.count(client) == 0
	    && (state_.client == 0 ? peers_.count(client) != 0 : client == 0);
}

bool RetroNetTransport::MarkObserver(std::uint16_t client)
{
	std::lock_guard<std::mutex> lock(mutex_);
	if (!state_.active || state_.client != 0 || peers_.count(client) == 0)
		return false;
	for (const auto &[slot, endpoint] : playerEndpoints_) {
		(void)slot;
		if (endpoint == client)
			return false;
	}
	if (observers_.count(client) == 0 && observers_.size() >= RetroNetMaxObservers)
		return false;
	observers_.insert(client);
	return true;
}

bool RetroNetTransport::IsObserver(std::uint16_t client) const
{
	std::lock_guard<std::mutex> lock(mutex_);
	return observers_.count(client) != 0;
}

bool RetroNetTransport::MarkPlayer(std::uint8_t slot, std::uint16_t client)
{
	std::lock_guard<std::mutex> lock(mutex_);
	if (!state_.active || state_.client != 0 || slot >= RetroNetMaxPlayers || observers_.count(client) != 0
	    || (slot == hostSlot_ ? client != 0 : (client == 0 || peers_.count(client) == 0)))
		return false;
	playerEndpoints_[slot] = client;
	return true;
}

void RetroNetTransport::RemovePlayer(std::uint8_t slot)
{
	std::lock_guard<std::mutex> lock(mutex_);
	playerEndpoints_.erase(slot);
}

std::optional<std::uint16_t> RetroNetTransport::PlayerEndpoint(std::uint8_t slot) const
{
	std::lock_guard<std::mutex> lock(mutex_);
	const auto found = playerEndpoints_.find(slot);
	if (found == playerEndpoints_.end())
		return std::nullopt;
	return found->second;
}

RetroNetState RetroNetTransport::State() const
{
	std::lock_guard<std::mutex> lock(mutex_);
	return state_;
}

bool RetroNetTransport::HasPeer(std::uint16_t client) const
{
	std::lock_guard<std::mutex> lock(mutex_);
	return state_.active && peers_.count(client) != 0;
}

std::uint32_t RetroNetTransport::NewGameEpoch()
{
	std::lock_guard<std::mutex> lock(mutex_);
	if (++nextEpoch_ == 0)
		++nextEpoch_;
	return nextEpoch_;
}

void RetroNetTransport::PublishCheckpointState(std::uint64_t generation, std::uint32_t epoch,
    std::uint8_t localSlot, std::uint8_t playerMask, bool joined, std::size_t nativeMessages)
{
	std::lock_guard<std::mutex> lock(mutex_);
	if (state_.generation != generation || !state_.active)
		return;
	if (checkpointState_.epoch != epoch) {
		checkpointRequests_.clear();
		checkpointEvents_.clear();
	}
	checkpointState_ = { joined, localSlot, playerMask, generation, epoch };
	checkpointNativeMessages_ = nativeMessages;
	if (!joined)
		checkpointRequests_.clear();
}

CheckpointPeerState RetroNetTransport::CheckpointState() const
{
	std::lock_guard<std::mutex> lock(mutex_);
	auto result = checkpointState_;
	if (!state_.active || !state_.healthy)
		result.joined = false;
	return result;
}

CheckpointQueueState RetroNetTransport::CheckpointQueues() const
{
	std::lock_guard<std::mutex> lock(mutex_);
	CheckpointQueueState result;
	result.nativeMessages = checkpointNativeMessages_;
	result.pendingControlRequests = checkpointRequests_.size();
	for (const auto &event : incoming_) {
		if (event.type == RetroNetEvent::Type::Disconnected) {
			++result.pendingLifecycle;
			continue;
		}
		if (event.kind != RetroPacketKind::Data || event.data.empty())
			continue;
		if (event.data[0] == 0x01 /* PT_MESSAGE */)
			++result.inboundMessages;
		if (event.data[0] >= 0x11 && event.data[0] <= 0x14)
			++result.pendingLifecycle;
	}
	for (const auto &packet : outgoing_) {
		if (packet.wire.size() > RetroNetHeaderSize && packet.wire[4] == static_cast<unsigned char>(RetroPacketKind::Data)
		    && packet.wire[RetroNetHeaderSize] == 0x01)
			++result.outboundMessages;
	}
	return result;
}

bool RetroNetTransport::QueueCheckpointControl(std::uint8_t destination, const std::vector<unsigned char> &bytes)
{
	std::lock_guard<std::mutex> lock(mutex_);
	if (!state_.active || !state_.healthy || !checkpointState_.joined || bytes.size() > CheckpointControlMaxBytes
	    || (destination != CheckpointBroadcast && (destination >= RetroNetMaxPlayers || (checkpointState_.playerMask & (1U << destination)) == 0)))
		return false;
	if (checkpointRequests_.size() >= 128) {
		Fail();
		return false;
	}
	checkpointRequests_.push_back({ destination, bytes });
	return true;
}

bool RetroNetTransport::TakeCheckpointControlRequest(std::uint64_t generation, std::uint32_t epoch, CheckpointControlRequest &request)
{
	std::lock_guard<std::mutex> lock(mutex_);
	if (!state_.active || !state_.healthy || state_.generation != generation || checkpointState_.epoch != epoch || checkpointRequests_.empty())
		return false;
	request = std::move(checkpointRequests_.front());
	checkpointRequests_.pop_front();
	return true;
}

bool RetroNetTransport::PushCheckpointControl(std::uint64_t generation, std::uint32_t epoch, CheckpointControl control)
{
	std::lock_guard<std::mutex> lock(mutex_);
	if (!state_.active || !state_.healthy || state_.generation != generation || checkpointState_.epoch != epoch || control.bytes.size() > CheckpointControlMaxBytes)
		return false;
	if (checkpointEvents_.size() >= 128) {
		Fail();
		return false;
	}
	checkpointEvents_.push_back(std::move(control));
	return true;
}

std::vector<CheckpointControl> RetroNetTransport::TakeCheckpointControls()
{
	std::lock_guard<std::mutex> lock(mutex_);
	std::vector<CheckpointControl> result;
	result.swap(checkpointEvents_);
	return result;
}

void RetroNetTransport::SetCheckpointRosterLocked(bool locked)
{
	std::lock_guard<std::mutex> lock(mutex_);
	checkpointRosterLocked_ = locked;
}

bool RetroNetTransport::CheckpointRosterLocked() const
{
	std::lock_guard<std::mutex> lock(mutex_);
	return checkpointRosterLocked_;
}

RetroNetTransport &RetroNetBridge()
{
	return Bridge;
}

void RetroNetStart(std::uint16_t client, RetroNetSend send)
{
	FrontendSend = send;
	Bridge.Start(client);
	if (send == nullptr)
		Bridge.Stop();
}

void RetroNetStop()
{
	FrontendSend = nullptr;
	Bridge.Stop();
}

bool RetroNetConnected(std::uint16_t client)
{
	return Bridge.Connected(client);
}

void RetroNetDisconnected(std::uint16_t client)
{
	Bridge.Disconnected(client);
}

void RetroNetReceive(const void *data, std::size_t size, std::uint16_t client)
{
	Bridge.Receive(data, size, client);
}

void RetroNetPump()
{
	const auto state = Bridge.State();
	if (FrontendSend == nullptr || !state.active || !state.healthy)
		return;
	auto outgoing = Bridge.TakeOutgoing(state.generation);
	for (const auto &packet : outgoing) {
		// A frontend is allowed to stop the session inside a callback.
		if (FrontendSend == nullptr || Bridge.State().generation != state.generation)
			break;
		FrontendSend(1 /* RETRO_NETPACKET_RELIABLE */, packet.wire.data(), packet.wire.size(), packet.destination);
	}
}

bool RetroNetIsActive()
{
	const auto state = Bridge.State();
	return state.active && state.healthy;
}

bool RetroNetIsHost()
{
	const auto state = Bridge.State();
	return state.active && state.healthy && state.client == 0;
}

bool SendCheckpointControl(std::uint8_t destinationSlot, const std::vector<unsigned char> &bytes)
{
	return Bridge.QueueCheckpointControl(destinationSlot, bytes);
}

std::vector<CheckpointControl> PollCheckpointControls()
{
	return Bridge.TakeCheckpointControls();
}

CheckpointPeerState GetCheckpointPeerState()
{
	return Bridge.CheckpointState();
}

CheckpointQueueState GetCheckpointQueueState()
{
	return Bridge.CheckpointQueues();
}

void SetCheckpointRosterLocked(bool locked)
{
	Bridge.SetCheckpointRosterLocked(locked);
}

std::uint8_t GetCheckpointHostSlot()
{
	return Bridge.HostSlot();
}

} // namespace devilution::net
