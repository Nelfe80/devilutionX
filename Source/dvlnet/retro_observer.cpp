#include "dvlnet/retro_session.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <deque>
#include <map>
#include <mutex>
#include <stdexcept>
#include <utility>

#include "dvlnet/retro_netpacket.h"

namespace devilution::net {
namespace {

enum class Kind : unsigned char { Hello = 1,
	Welcome,
	End,
	Subscribe,
	Begin,
	Chunk,
	Ack,
	ChunkAck };
constexpr std::size_t ChunkBytes = 8192;
constexpr std::size_t ChunkWindow = 2 * ChunkBytes;
constexpr std::size_t MetadataBytes = 88;

std::vector<unsigned char> Packet(Kind kind)
{
	return { static_cast<unsigned char>(kind), 1 };
}
void Put32(std::vector<unsigned char> &out, std::uint32_t value)
{
	for (unsigned i = 0; i < 4; ++i)
		out.push_back(static_cast<unsigned char>(value >> (i * 8)));
}
void Put64(std::vector<unsigned char> &out, std::uint64_t value)
{
	Put32(out, static_cast<std::uint32_t>(value));
	Put32(out, static_cast<std::uint32_t>(value >> 32));
}
std::uint32_t Get32(const std::vector<unsigned char> &in, std::size_t at)
{
	if (at > in.size() || in.size() - at < 4)
		throw std::runtime_error("Truncated observer packet.");
	return std::uint32_t(in[at]) | (std::uint32_t(in[at + 1]) << 8)
	    | (std::uint32_t(in[at + 2]) << 16) | (std::uint32_t(in[at + 3]) << 24);
}
std::uint64_t Get64(const std::vector<unsigned char> &in, std::size_t at)
{
	return Get32(in, at) | (std::uint64_t(Get32(in, at + 4)) << 32);
}
bool SameContent(const WorldReplayMetadata &a, const WorldReplayMetadata &b)
{
	return a.build == b.build && a.content == b.content && a.mode == b.mode;
}

} // namespace

struct WorldSession::Impl {
	explicit Impl(RetroNetTransport &transport)
	    : transport(transport)
	{
	}
	struct Subscription {
		std::uint8_t slot;
		bool keyframeNeeded = true;
	};
	struct Assembly {
		std::uint16_t source = 0;
		std::uint64_t id = 0;
		std::size_t size = 0;
		WorldReplayMetadata metadata;
		std::vector<unsigned char> bytes;
	};
	struct Cursor {
		bool begun = false;
		std::size_t offset = 0;
		std::size_t acknowledged = 0;
	};
	struct Delivery {
		std::uint8_t slot = 0;
		std::uint64_t id = 0;
		std::optional<std::uint16_t> source;
		WorldReplayMetadata metadata;
		std::vector<unsigned char> bytes;
		std::map<std::uint16_t, Cursor> destinations;
	};
	struct Control {
		std::uint16_t destination;
		std::vector<unsigned char> bytes;
	};

	std::mutex mutex;
	RetroNetTransport &transport;
	WorldReplayMetadata configuredMetadata;
	bool configured = false;
	bool observer = false;
	std::uint8_t target = 0;
	std::uint64_t generation = 0;
	bool active = false;
	bool helloSent = false;
	std::chrono::steady_clock::time_point lastHello {};
	bool sourceRequested = false;
	bool keyframeNeeded = true;
	bool awaitingAck = false;
	std::uint64_t nextId = 0;
	std::uint64_t awaitingId = 0;
	std::map<std::uint16_t, Subscription> subscriptions;
	std::array<std::optional<std::uint16_t>, 4> subscribedEndpoints;
	std::map<std::uint8_t, Assembly> assemblies;
	std::map<std::uint8_t, Delivery> deliveries;
	std::deque<Control> controls;
	WorldFrameEncoder encoder;
	WorldFrameDecoder decoder;
	std::deque<WorldReplayFrame> pendingFrames;
	std::deque<Control> frameAcknowledgments;
	WorldObserverStatus status;

	void Clear()
	{
		active = false;
		helloSent = false;
		lastHello = {};
		sourceRequested = false;
		keyframeNeeded = true;
		awaitingAck = false;
		nextId = awaitingId = 0;
		subscriptions.clear();
		subscribedEndpoints.fill(std::nullopt);
		assemblies.clear();
		deliveries.clear();
		controls.clear();
		encoder.Reset();
		decoder.Reset();
		pendingFrames.clear();
		frameAcknowledgments.clear();
	}
	void ControlTo(std::uint16_t destination, std::vector<unsigned char> bytes)
	{
		if (controls.size() >= 128)
			throw std::runtime_error("Observer control queue overflowed.");
		controls.push_back({ destination, std::move(bytes) });
	}
	void End(std::uint16_t destination, const std::string &message)
	{
		auto packet = Packet(Kind::End);
		packet.insert(packet.end(), message.begin(), message.begin() + std::min<std::size_t>(message.size(), 240));
		ControlTo(destination, std::move(packet));
	}
	bool HasSubscribers(std::uint8_t slot) const
	{
		for (const auto &[client, subscription] : subscriptions) {
			(void)client;
			if (subscription.slot == slot)
				return true;
		}
		return false;
	}
	void Subscribe(std::uint8_t slot, bool force)
	{
		if (slot == 0) {
			sourceRequested = HasSubscribers(0);
			keyframeNeeded |= force;
			return;
		}
		const auto endpoint = transport.PlayerEndpoint(slot);
		if (!endpoint)
			return;
		auto packet = Packet(Kind::Subscribe);
		packet.insert(packet.end(), { slot, static_cast<unsigned char>(HasSubscribers(slot) ? 1 : 0), static_cast<unsigned char>(force ? 1 : 0) });
		ControlTo(*endpoint, std::move(packet));
		subscribedEndpoints[slot] = endpoint;
	}
	void RemoveObserver(std::uint16_t client)
	{
		const auto found = subscriptions.find(client);
		if (found == subscriptions.end())
			return;
		const auto slot = found->second.slot;
		subscriptions.erase(found);
		for (auto &[view, delivery] : deliveries) {
			(void)view;
			delivery.destinations.erase(client);
		}
		Subscribe(slot, false);
	}
	void EndView(std::uint8_t slot, const std::string &message)
	{
		std::vector<std::uint16_t> clients;
		for (const auto &[client, subscription] : subscriptions) {
			if (subscription.slot == slot) {
				End(client, message);
				clients.push_back(client);
			}
		}
		for (const auto client : clients)
			RemoveObserver(client);
		assemblies.erase(slot);
		deliveries.erase(slot);
	}
	void CheckMetadata(const WorldReplayMetadata &metadata)
	{
		if (!SameContent(metadata, configuredMetadata))
			throw std::runtime_error("Observer and player must use the same core build and game content.");
	}
	void HandleHello(const RetroNetEvent &event)
	{
		if (event.data.size() != 3 + MetadataBytes || event.data[2] >= 4)
			return;
		const auto metadata = DecodeWorldMetadata(std::span(event.data).subspan(3));
		if (!SameContent(metadata, configuredMetadata)) {
			End(event.client, "Observer and player must use the same core build and game content.");
			return;
		}
		if (!transport.MarkObserver(event.client)) {
			End(event.client, "This connection is already a player, or all observer places are occupied.");
			return;
		}
		RemoveObserver(event.client);
		const auto slot = event.data[2];
		subscriptions.emplace(event.client, Subscription { slot, true });
		auto accepted = configuredMetadata;
		accepted.viewSlot = slot;
		accepted.playerMask = 1U << slot;
		auto welcome = Packet(Kind::Welcome);
		const auto bytes = EncodeWorldMetadata(accepted);
		welcome.insert(welcome.end(), bytes.begin(), bytes.end());
		ControlTo(event.client, std::move(welcome));
		Subscribe(slot, true);
	}
	void Ack(std::uint16_t destination, std::uint8_t slot, std::uint64_t id)
	{
		auto packet = Packet(Kind::Ack);
		packet.push_back(slot);
		Put64(packet, id);
		ControlTo(destination, std::move(packet));
	}
	void ChunkAck(std::uint16_t destination, std::uint8_t slot, std::uint64_t id, std::size_t offset, bool waitForConsumer)
	{
		auto packet = Packet(Kind::ChunkAck);
		packet.push_back(slot);
		Put64(packet, id);
		Put32(packet, static_cast<std::uint32_t>(offset));
		if (waitForConsumer)
			frameAcknowledgments.push_back({ destination, std::move(packet) });
		else
			ControlTo(destination, std::move(packet));
	}
	void Dispatch(std::uint8_t slot, Assembly assembly)
	{
		if (observer) {
			if (pendingFrames.size() >= 4)
				throw std::runtime_error("The observer cannot display states fast enough. Reconnect as an observer.");
			auto frame = decoder.Decode(assembly.bytes);
			pendingFrames.push_back(std::move(frame));
			status.state = WorldObserverStatus::State::Streaming;
			status.message.clear();
			status.metadata = assembly.metadata;
			return;
		}
		Delivery delivery;
		delivery.slot = slot;
		delivery.id = assembly.id;
		delivery.source = assembly.source;
		delivery.metadata = assembly.metadata;
		delivery.bytes = std::move(assembly.bytes);
		AddObservers(delivery);
		deliveries.emplace(slot, std::move(delivery));
	}
	void AddObservers(Delivery &delivery)
	{
		const bool keyframe = delivery.bytes.size() >= 40 && delivery.bytes[5] == 1;
		for (auto &[client, subscription] : subscriptions) {
			if (subscription.slot == delivery.slot && (!subscription.keyframeNeeded || keyframe)) {
				delivery.destinations.emplace(client, Cursor {});
				subscription.keyframeNeeded = false;
			}
		}
	}
	void HandleBegin(const RetroNetEvent &event, bool host)
	{
		if (event.data.size() != 3 + 8 + 4 + MetadataBytes)
			return;
		const auto slot = event.data[2];
		if (slot >= 4 || (observer ? slot != target : !host))
			return;
		if (host && transport.PlayerEndpoint(slot) != event.client)
			return; // a client can publish only its assigned view, never another seat
		if (observer && !status.metadata)
			return;
		if (assemblies.count(slot) != 0 || deliveries.count(slot) != 0)
			throw std::runtime_error("Overlapping observer snapshots.");
		const auto size = Get32(event.data, 11);
		if (size < 40 || size > WorldEncodedFrameLimit)
			throw std::runtime_error("Observer snapshot exceeds the size limit.");
		auto metadata = DecodeWorldMetadata(std::span(event.data).subspan(15));
		CheckMetadata(metadata);
		if (metadata.viewSlot != slot)
			throw std::runtime_error("Observer snapshot has the wrong player view.");
		Assembly assembly;
		assembly.source = event.client;
		assembly.id = Get64(event.data, 3);
		assembly.size = size;
		assembly.metadata = metadata;
		assembly.bytes.reserve(size);
		assemblies.emplace(slot, std::move(assembly));
	}
	void HandleChunk(const RetroNetEvent &event, bool host)
	{
		if (event.data.size() <= 15 || event.data.size() > 15 + ChunkBytes)
			return;
		const auto slot = event.data[2];
		if (slot >= 4 || (host && transport.PlayerEndpoint(slot) != event.client))
			return;
		const auto found = assemblies.find(slot);
		if (found == assemblies.end() || found->second.source != event.client || found->second.id != Get64(event.data, 3))
			return;
		auto &assembly = found->second;
		const auto offset = Get32(event.data, 11);
		const auto count = event.data.size() - 15;
		if (offset != assembly.bytes.size() || count > assembly.size - assembly.bytes.size())
			throw std::runtime_error("Observer snapshot chunks arrived out of order.");
		assembly.bytes.insert(assembly.bytes.end(), event.data.begin() + 15, event.data.end());
		const auto received = assembly.bytes.size();
		const auto id = assembly.id;
		const bool complete = assembly.bytes.size() == assembly.size;
		if (complete) {
			auto complete = std::move(assembly);
			assemblies.erase(found);
			Dispatch(slot, std::move(complete));
		}
		// Keep the final fragment unacknowledged until the frontend accepts
		// this frame. Level reconstruction may take longer than several game
		// ticks; it must apply backpressure instead of filling the view queue.
		ChunkAck(event.client, slot, id, received, observer && complete);
	}
	void Handle(const RetroNetEvent &event, bool host)
	{
		if (event.data.size() < 2 || event.data[1] != 1)
			return;
		const auto kind = static_cast<Kind>(event.data[0]);
		if (host && kind == Kind::Hello) {
			HandleHello(event);
			return;
		}
		if (!host && event.client != 0)
			return;
		if (kind == Kind::ChunkAck && event.data.size() == 15) {
			const auto delivery = deliveries.find(event.data[2]);
			if (delivery == deliveries.end() || delivery->second.id != Get64(event.data, 3))
				return;
			const auto destination = delivery->second.destinations.find(event.client);
			if (destination == delivery->second.destinations.end())
				return;
			const auto offset = Get32(event.data, 11);
			if (offset > destination->second.acknowledged && offset <= destination->second.offset)
				destination->second.acknowledged = offset;
			return;
		}
		if (observer && kind == Kind::Welcome) {
			auto metadata = DecodeWorldMetadata(std::span(event.data).subspan(2));
			CheckMetadata(metadata);
			if (metadata.viewSlot != target)
				throw std::runtime_error("The host accepted another observer view.");
			status.metadata = metadata;
			status.state = WorldObserverStatus::State::Waiting;
			status.message = "Waiting for a complete player state.";
			decoder.Reset();
			assemblies.clear();
			pendingFrames.clear();
			frameAcknowledgments.clear();
			return;
		}
		if (observer && (status.state == WorldObserverStatus::State::Ended || status.state == WorldObserverStatus::State::Failed))
			return;
		if (!host && kind == Kind::End) {
			if (observer) {
				status.state = WorldObserverStatus::State::Ended;
				status.message.assign(event.data.begin() + 2, event.data.end());
				assemblies.clear();
				pendingFrames.clear();
				frameAcknowledgments.clear();
			} else {
				sourceRequested = false;
				awaitingAck = false;
				keyframeNeeded = true;
				deliveries.clear();
			}
			return;
		}
		if (!host && !observer && kind == Kind::Subscribe && event.data.size() == 5 && event.data[2] < 4 && event.data[3] <= 1 && event.data[4] <= 1) {
			const auto native = transport.CheckpointState();
			if (native.joined && native.localSlot != event.data[2])
				return;
			sourceRequested = event.data[3] != 0;
			keyframeNeeded |= event.data[4] != 0;
			return;
		}
		if (!observer && !host && kind == Kind::Ack && event.data.size() == 11) {
			const auto native = transport.CheckpointState();
			if (event.data[2] == native.localSlot && Get64(event.data, 3) == awaitingId)
				awaitingAck = false;
			return;
		}
		if ((host || observer) && kind == Kind::Begin)
			HandleBegin(event, host);
		if ((host || observer) && kind == Kind::Chunk)
			HandleChunk(event, host);
	}
	void PumpControls()
	{
		while (!controls.empty()) {
			const auto &control = controls.front();
			if (!transport.WorldPeerHealthy(control.destination)) {
				controls.pop_front();
				continue;
			}
			if (!transport.QueueWorld(generation, control.destination, control.bytes))
				break;
			controls.pop_front();
		}
	}
	void PumpDeliveries(bool host)
	{
		unsigned budget = 32; // frontend gets control back even for a large state
		for (auto it = deliveries.begin(); it != deliveries.end();) {
			auto &delivery = it->second;
			for (auto destination = delivery.destinations.begin(); destination != delivery.destinations.end();) {
				const auto client = destination->first;
				auto &cursor = destination->second;
				if (!transport.WorldPeerHealthy(client)) {
					destination = delivery.destinations.erase(destination);
					continue;
				}
				if (!cursor.begun) {
					auto begin = Packet(Kind::Begin);
					begin.push_back(delivery.slot);
					Put64(begin, delivery.id);
					Put32(begin, static_cast<std::uint32_t>(delivery.bytes.size()));
					const auto metadata = EncodeWorldMetadata(delivery.metadata);
					begin.insert(begin.end(), metadata.begin(), metadata.end());
					if (!transport.QueueWorld(generation, client, begin))
						return;
					cursor.begun = true;
				}
				while (cursor.offset < delivery.bytes.size() && cursor.offset - cursor.acknowledged < ChunkWindow && budget != 0) {
					const auto count = std::min(ChunkBytes, delivery.bytes.size() - cursor.offset);
					auto chunk = Packet(Kind::Chunk);
					chunk.push_back(delivery.slot);
					Put64(chunk, delivery.id);
					Put32(chunk, static_cast<std::uint32_t>(cursor.offset));
					chunk.insert(chunk.end(), delivery.bytes.begin() + cursor.offset, delivery.bytes.begin() + cursor.offset + count);
					if (!transport.QueueWorld(generation, client, chunk))
						return;
					cursor.offset += count;
					--budget;
				}
				if (cursor.acknowledged == delivery.bytes.size())
					destination = delivery.destinations.erase(destination);
				else
					++destination;
			}
			if (delivery.destinations.empty()) {
				if (host && delivery.source)
					Ack(*delivery.source, delivery.slot, delivery.id);
				it = deliveries.erase(it);
			} else {
				++it;
			}
			if (budget == 0)
				break;
		}
	}
	void Refresh(bool host)
	{
		if (!host)
			return;
		std::vector<std::uint16_t> removed;
		for (const auto &[client, subscription] : subscriptions) {
			(void)subscription;
			if (!transport.WorldPeerHealthy(client))
				removed.push_back(client);
		}
		for (const auto client : removed)
			RemoveObserver(client);
		for (std::uint8_t slot = 1; slot < 4; ++slot) {
			const auto endpoint = transport.PlayerEndpoint(slot);
			if (subscribedEndpoints[slot] != endpoint) {
				if (subscribedEndpoints[slot])
					EndView(slot, "The observed player left the game. Connect again to choose a new view.");
				assemblies.erase(slot);
				deliveries.erase(slot);
				subscribedEndpoints[slot] = endpoint;
				for (auto &[client, subscription] : subscriptions) {
					(void)client;
					if (subscription.slot == slot)
						subscription.keyframeNeeded = true;
				}
				if (endpoint && HasSubscribers(slot))
					Subscribe(slot, true);
			}
		}
		if (sourceRequested && !LocalView())
			EndView(0, "The observed host left the game.");
		sourceRequested = HasSubscribers(0);
	}
	std::optional<std::pair<std::uint8_t, std::uint8_t>> LocalView()
	{
		const auto native = transport.CheckpointState();
		if (native.joined && native.localSlot < 4)
			return std::pair { native.localSlot, native.playerMask };
		// A single-player Adventure may host observers over RetroArch without
		// ever creating a native multiplayer provider. Only the host can use
		// this explicit one-player view; unjoined guests remain ineligible.
		if (!observer && transport.State().client == 0 && configuredMetadata.viewSlot == 0
		    && configuredMetadata.playerMask == 1)
			return std::pair<std::uint8_t, std::uint8_t> { 0, 1 };
		return std::nullopt;
	}
	bool Requested()
	{
		const auto view = LocalView();
		return configured && !observer && active && sourceRequested && view
		    && !awaitingAck && deliveries.count(view->first) == 0;
	}
	void Poll()
	{
		if (!configured)
			return;
		const auto state = transport.State();
		if (!state.active || !state.healthy) {
			if (active && observer) {
				status.state = WorldObserverStatus::State::Ended;
				status.message = "The RetroArch session ended.";
			}
			Clear();
			return;
		}
		if (!active || generation != state.generation) {
			Clear();
			active = true;
			generation = state.generation;
			if (observer) {
				status = {};
				status.state = WorldObserverStatus::State::Waiting;
				status.message = "Connecting as an observer.";
			}
		}
		const bool host = state.client == 0;
		if (observer && host) {
			status.state = WorldObserverStatus::State::Failed;
			status.message = "An observer must connect to a player host.";
			return;
		}
		if (observer && !transport.WorldPeerHealthy(0)) {
			status.state = WorldObserverStatus::State::Failed;
			status.message = "The observer stream exceeded its receive buffer. Reconnect as an observer.";
			assemblies.clear();
			pendingFrames.clear();
			frameAcknowledgments.clear();
			return;
		}
		if (observer && status.state == WorldObserverStatus::State::Failed)
			return;
		const auto now = std::chrono::steady_clock::now();
		if (observer && !status.metadata && (!helloSent || now - lastHello >= std::chrono::seconds(1))) {
			auto hello = Packet(Kind::Hello);
			hello.push_back(target);
			const auto metadata = EncodeWorldMetadata(configuredMetadata);
			hello.insert(hello.end(), metadata.begin(), metadata.end());
			ControlTo(0, std::move(hello));
			helloSent = true;
			lastHello = now;
		}
		Refresh(host);
		RetroNetEvent event;
		for (unsigned count = 0; count < 128 && transport.TakeWorldIncoming(generation, event); ++count) {
			try {
				Handle(event, host);
			} catch (const std::exception &error) {
				if (observer) {
					status.state = WorldObserverStatus::State::Failed;
					status.message = error.what();
					assemblies.clear();
					pendingFrames.clear();
					frameAcknowledgments.clear();
					break;
				}
				// Observer failure must never become gbGameDestroyed or a fatal
				// network error for the participating players.
				RemoveObserver(event.client);
				End(event.client, error.what());
				if (host) {
					for (std::uint8_t slot = 1; slot < 4; ++slot) {
						if (transport.PlayerEndpoint(slot) == event.client)
							EndView(slot, error.what());
					}
				}
				for (auto it = assemblies.begin(); it != assemblies.end();) {
					if (it->second.source == event.client)
						it = assemblies.erase(it);
					else
						++it;
				}
			}
		}
		PumpControls();
		PumpDeliveries(host);
		PumpControls();
	}
};

WorldSession::WorldSession(RetroNetTransport &transport)
    : impl_(std::make_unique<Impl>(transport))
{
}
WorldSession::~WorldSession() = default;

void WorldSession::Configure(const WorldReplayMetadata &metadata, bool observer, std::uint8_t targetSlot)
{
	EncodeWorldMetadata(metadata); // validate before replacing the current session
	if (targetSlot >= 4)
		throw std::runtime_error("Observer target must be a Diablo player seat.");
	std::lock_guard lock(impl_->mutex);
	impl_->Clear();
	impl_->configured = true;
	impl_->configuredMetadata = metadata;
	impl_->observer = observer;
	impl_->target = targetSlot;
	impl_->status = {};
	if (observer)
		impl_->status.state = WorldObserverStatus::State::Waiting;
}
void WorldSession::Reset()
{
	std::lock_guard lock(impl_->mutex);
	impl_->Clear();
	impl_->configured = false;
	impl_->status = {};
}
void WorldSession::UpdateMetadata(const WorldReplayMetadata &metadata)
{
	EncodeWorldMetadata(metadata);
	std::lock_guard lock(impl_->mutex);
	if (impl_->configured && !SameContent(metadata, impl_->configuredMetadata))
		throw std::runtime_error("Cannot change game content or build during an observer session.");
	impl_->configuredMetadata = metadata;
}
void WorldSession::Poll()
{
	std::lock_guard lock(impl_->mutex);
	try {
		impl_->Poll();
	} catch (const std::exception &error) {
		impl_->status.state = WorldObserverStatus::State::Failed;
		impl_->status.message = error.what();
		impl_->Clear();
	}
}
bool WorldSession::Requested()
{
	std::lock_guard lock(impl_->mutex);
	return impl_->Requested();
}
bool WorldSession::Subscribed()
{
	std::lock_guard lock(impl_->mutex);
	return impl_->configured && !impl_->observer && impl_->active && impl_->sourceRequested && impl_->LocalView().has_value();
}
bool WorldSession::Publish(std::span<const std::byte> snapshot, std::uint32_t tick, std::uint32_t elapsedMs)
{
	std::lock_guard lock(impl_->mutex);
	if (!impl_->Requested())
		return false;
	const auto view = impl_->LocalView();
	if (!view)
		return false;
	Impl::Delivery delivery;
	delivery.slot = view->first;
	delivery.id = ++impl_->nextId;
	delivery.metadata = impl_->configuredMetadata;
	delivery.metadata.viewSlot = view->first;
	delivery.metadata.playerMask = view->second;
	delivery.bytes = impl_->encoder.Encode(snapshot, tick, elapsedMs, impl_->keyframeNeeded);
	impl_->keyframeNeeded = false;
	const auto state = impl_->transport.State();
	if (state.client == 0) {
		impl_->AddObservers(delivery);
	} else {
		delivery.destinations.emplace(0, Impl::Cursor {});
		impl_->awaitingAck = true;
		impl_->awaitingId = delivery.id;
	}
	impl_->deliveries.emplace(delivery.slot, std::move(delivery));
	return true;
}
std::optional<WorldReplayFrame> WorldSession::Take()
{
	std::lock_guard lock(impl_->mutex);
	std::optional<WorldReplayFrame> result;
	if (!impl_->pendingFrames.empty()) {
		result = std::move(impl_->pendingFrames.front());
		impl_->pendingFrames.pop_front();
		if (!impl_->frameAcknowledgments.empty()) {
			auto acknowledgment = std::move(impl_->frameAcknowledgments.front());
			impl_->frameAcknowledgments.pop_front();
			impl_->ControlTo(acknowledgment.destination, std::move(acknowledgment.bytes));
		}
	}
	return result;
}
WorldObserverStatus WorldSession::Status()
{
	std::lock_guard lock(impl_->mutex);
	return impl_->status;
}

namespace {
WorldSession &Session()
{
	static WorldSession session(RetroNetBridge());
	return session;
}
} // namespace
void ConfigureWorldSession(const WorldReplayMetadata &metadata, bool observer, std::uint8_t targetSlot) { Session().Configure(metadata, observer, targetSlot); }
void UpdateWorldSessionMetadata(const WorldReplayMetadata &metadata) { Session().UpdateMetadata(metadata); }
void ResetWorldSession() { Session().Reset(); }
void PollWorldSession() { Session().Poll(); }
bool WorldStreamSubscribed() { return Session().Subscribed(); }
bool WorldStreamRequested() { return Session().Requested(); }
bool PublishWorldSnapshot(std::span<const std::byte> snapshot, std::uint32_t tick, std::uint32_t elapsedMs) { return Session().Publish(snapshot, tick, elapsedMs); }
std::optional<WorldReplayFrame> TakeObservedWorldSnapshot() { return Session().Take(); }
WorldObserverStatus GetWorldObserverStatus() { return Session().Status(); }

} // namespace devilution::net
