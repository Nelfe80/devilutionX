#include "dvlnet/retro_provider.h"

#include <algorithm>
#include <atomic>
#include <cstring>

#include <SDL.h>

#include "config.h"
#include "diablo.h"

namespace devilution::net {
namespace {

constexpr std::uint16_t NoClient = 0xFFFF;
constexpr unsigned JoinTimeoutMs = 10000;

bool ValidGameInfo(const buffer_t &info)
{
	if (info.size() != sizeof(GameData))
		return false;
	GameData data;
	std::memcpy(&data, info.data(), sizeof(data));
	return data.size == sizeof(GameData)
	    && data.programid == GAME_ID
	    && data.versionMajor == PROJECT_VERSION_MAJOR
	    && data.versionMinor == PROJECT_VERSION_MINOR
	    && data.versionPatch == PROJECT_VERSION_PATCH
	    && data.nDifficulty <= DIFF_HELL
	    && data.nTickRate >= 1 && data.nTickRate <= 50;
}

} // namespace

retro_provider::retro_provider(RetroNetTransport &transport)
    : transport_(transport)
{
	clientByPlayer_.fill(NoClient);
}

namespace {
std::atomic<int> LastEnd { 0 };
} // namespace

int RetroNetLastEnd() { return LastEnd.load(); }

tl::expected<void, PacketError> retro_provider::Fail(const char *message)
{
	if (error_.empty() && joined_) {
		const std::string text = message;
		LastEnd.store(text == "The host left the game." ? 1
		        : text == "The RetroArch multiplayer session has ended." ? 2
		        : text.find("timed out") != std::string::npos ? 3
		                                                       : 4);
	}
	if (error_.empty()) {
		error_ = message;
		SDL_SetError("%s", message);
		LogError("NelfePlay: {}", message);
		if (joined_)
			transport_.PushCheckpointControl(generation_, epoch_, { CheckpointControl::Kind::SessionEnded, plr_self, {} });
	}
	if (joined_)
		gbGameDestroyed = true;
	PublishCheckpointState();
	return tl::make_unexpected(PacketError(error_));
}

tl::expected<void, PacketError> retro_provider::CheckTransport()
{
	if (!error_.empty())
		return tl::make_unexpected(PacketError(error_));
	const auto state = transport_.State();
	if (!state.active || state.generation != generation_)
		return Fail("The RetroArch multiplayer session has ended.");
	if (!state.healthy)
		return Fail("The multiplayer packet queue overflowed. Reconnect the RetroArch session.");
	return {};
}

int retro_provider::create(std::string /*address*/)
{
	const auto state = transport_.State();
	if (!state.active || !state.healthy || state.client != 0) {
		SDL_SetError("Start a RetroArch host session before creating a NelfePlay game.");
		return -1;
	}
	if (!ValidGameInfo(game_init_info)) {
		SDL_SetError("Invalid Diablo game settings.");
		return -1;
	}
	generation_ = state.generation;
	epoch_ = transport_.NewGameEpoch();
	host_ = true;
	started_ = joined_ = true;
	LastEnd.store(0);
	// The host is the relay; its native seat is usually 0, but an automatic
	// party may restore a group whose host sat elsewhere.
	plr_self = transport_.HostSlot();
	clientByPlayer_[plr_self] = 0;
	playerMask_ = static_cast<std::uint8_t>(1U << plr_self);
	transport_.MarkPlayer(plr_self, 0);
	PublishCheckpointState();
	if (!Connect(plr_self).has_value())
		return -1;
	return plr_self;
}

int retro_provider::join(std::string /*address*/)
{
	const auto state = transport_.State();
	if (!state.active || !state.healthy || state.client == 0) {
		SDL_SetError("Connect to a RetroArch host before choosing Join Host.");
		return -1;
	}
	generation_ = state.generation;
	host_ = false;
	started_ = true;
	cookie_self = packet_out::GenerateCookie();
	auto request = pktfty->make_packet<PT_JOIN_REQUEST>(PLR_BROADCAST, PLR_MASTER, cookie_self, buffer_t {});
	if (!request.has_value() || !transport_.Queue(generation_, 0, 0, (*request)->Data())) {
		SDL_SetError("Unable to send a request to the RetroArch host.");
		return -1;
	}
	// This runs on the engine worker. The frontend keeps pumping RetroArch's
	// queues while the native menu waits; never call a frontend callback here.
	const auto start = SDL_GetTicks();
	while (SDL_GetTicks() - start < JoinTimeoutMs) {
		if (!poll().has_value())
			return -1;
		if (joined_)
			return plr_self;
		SDL_Delay(10);
	}
	SDL_SetError("The host has not started a game. Ask the host to create one, then choose Join Host again.");
	return -1;
}

bool retro_provider::IsGameHost()
{
	return host_;
}

std::string retro_provider::make_default_gamename()
{
	return "NelfePlay";
}

tl::expected<void, PacketError> retro_provider::SendTo(std::uint16_t client, packet &pkt)
{
	if (transport_.Queue(generation_, client, epoch_, pkt.Data()))
		return {};
	// A physical disconnect can race a worker's send. Its queued disconnect
	// event will remove that player; it must not end the other players' game.
	if (host_ && !transport_.HasPeer(client))
		return {};
	return Fail("Unable to queue multiplayer data.");
}

tl::expected<void, PacketError> retro_provider::Route(packet &pkt, bool deliverLocally)
{
	const auto destination = pkt.Destination();
	if (destination != PLR_BROADCAST && destination >= MAX_PLRS)
		return {};
	for (plr_t player = 0; player < MAX_PLRS; ++player) {
		if (player == plr_self || player == pkt.Source() || clientByPlayer_[player] == NoClient)
			continue;
		if (destination != PLR_BROADCAST && destination != player)
			continue;
		if (auto result = SendTo(clientByPlayer_[player], pkt); !result.has_value())
			return result;
	}
	if (deliverLocally && pkt.Source() != plr_self && (destination == plr_self || destination == PLR_BROADCAST))
		return RecvLocal(pkt);
	return {};
}

tl::expected<void, PacketError> retro_provider::send(packet &pkt)
{
	if (auto result = CheckTransport(); !result.has_value())
		return result;
	if (host_)
		return Route(pkt, false);
	return SendTo(0, pkt);
}

void retro_provider::Reject(std::uint16_t client, cookie_t cookie, unsigned char reason)
{
	buffer_t data(5);
	for (unsigned i = 0; i < 4; ++i)
		data[i] = static_cast<unsigned char>(cookie >> (i * 8));
	data[4] = reason;
	transport_.Queue(generation_, client, epoch_, data, RetroPacketKind::Reject);
}

tl::expected<void, PacketError> retro_provider::HandleJoin(std::uint16_t client, packet &pkt)
{
	if (pkt.Source() != PLR_BROADCAST || pkt.Destination() != PLR_MASTER || !transport_.HasPeer(client) || transport_.IsObserver(client))
		return {};
	auto cookie = pkt.Cookie();
	auto info = pkt.Info();
	if (!cookie.has_value() || !info.has_value() || !(**info).empty())
		return {};
	if (transport_.CheckpointRosterLocked()) {
		Reject(client, *cookie, 2);
		return {};
	}

	plr_t slot = PLR_BROADCAST;
	const auto previous = playerByClient_.find(client);
	if (previous != playerByClient_.end()) {
		slot = previous->second;
		if (joinCookies_[slot] != *cookie) {
			if (auto result = DropSlot(slot, LEAVE_DROP, false); !result.has_value())
				return result;
			slot = PLR_BROADCAST;
		}
	}
	const bool newPlayer = slot == PLR_BROADCAST;
	if (newPlayer) {
		// Automatic party entry reserves each connection's native seat so a
		// resumed group keeps its places regardless of the arrival order.
		if (const auto reserved = transport_.ReservedSlot(client); reserved && *reserved < MAX_PLRS && *reserved != plr_self && clientByPlayer_[*reserved] == NoClient)
			slot = *reserved;
	}
	if (newPlayer && slot == PLR_BROADCAST) {
		for (plr_t i = 0; i < MAX_PLRS; ++i) {
			if (i != plr_self && clientByPlayer_[i] == NoClient) {
				slot = i;
				break;
			}
		}
	}
	if (slot == PLR_BROADCAST) {
		Reject(client, *cookie, 1);
		return {};
	}
	if (!transport_.MarkPlayer(slot, client))
		return {};
	playerByClient_[client] = slot;
	clientByPlayer_[slot] = client;
	joinCookies_[slot] = *cookie;
	playerMask_ |= 1U << slot;
	PublishCheckpointState();

	// Acceptance comes first. The client learns its slot and game epoch before
	// it receives any native turns, roster messages, or state transfers.
	auto accept = pktfty->make_packet<PT_JOIN_ACCEPT>(PLR_MASTER, PLR_BROADCAST, *cookie, slot, game_init_info);
	if (!accept.has_value())
		return tl::make_unexpected(accept.error());
	if (auto result = SendTo(client, **accept); !result.has_value())
		return result;
	for (plr_t player = 0; player < MAX_PLRS; ++player) {
		if (player == slot || clientByPlayer_[player] == NoClient)
			continue;
		auto connect = pktfty->make_packet<PT_CONNECT>(PLR_MASTER, PLR_BROADCAST, player);
		if (!connect.has_value())
			return tl::make_unexpected(connect.error());
		if (auto result = SendTo(client, **connect); !result.has_value())
			return result;
	}
	if (!newPlayer)
		return {};
	auto connect = pktfty->make_packet<PT_CONNECT>(PLR_MASTER, PLR_BROADCAST, slot);
	if (!connect.has_value())
		return tl::make_unexpected(connect.error());
	for (plr_t player = 0; player < MAX_PLRS; ++player) {
		if (player != slot && player != plr_self && clientByPlayer_[player] != NoClient) {
			if (auto result = SendTo(clientByPlayer_[player], **connect); !result.has_value())
				return result;
		}
	}
	return RecvLocal(**connect);
}

bool retro_provider::ValidGamePacket(packet &pkt) const
{
	if (pkt.Source() >= MAX_PLRS || (pkt.Destination() != PLR_BROADCAST && pkt.Destination() >= MAX_PLRS))
		return false;
	switch (pkt.Type()) {
	case PT_MESSAGE:
	case PT_TURN:
	case PT_ECHO_REQUEST:
	case PT_ECHO_REPLY:
		return true;
	default:
		return false;
	}
}

tl::expected<void, PacketError> retro_provider::HandleHostPacket(const RetroNetEvent &event, packet &pkt)
{
	if (event.epoch == 0 && pkt.Type() == PT_JOIN_REQUEST)
		return HandleJoin(event.client, pkt);
	if (event.epoch != epoch_)
		return {};
	const auto found = playerByClient_.find(event.client);
	if (found == playerByClient_.end() || pkt.Source() != found->second)
		return {}; // never trust a player slot claimed by a remote client
	if (pkt.Type() == PT_DISCONNECT) {
		auto leaving = pkt.NewPlayer();
		auto reason = pkt.LeaveInfo();
		if (!leaving.has_value() || !reason.has_value() || *leaving != found->second)
			return {};
		return DropSlot(found->second, *reason, false);
	}
	if (!ValidGamePacket(pkt))
		return {};
	return Route(pkt, true);
}

tl::expected<void, PacketError> retro_provider::HandleClientPacket(const RetroNetEvent &event, packet &pkt)
{
	if (pkt.Type() == PT_JOIN_ACCEPT) {
		if (joined_ || event.epoch == 0 || pkt.Source() != PLR_MASTER || pkt.Destination() != PLR_BROADCAST)
			return {};
		auto cookie = pkt.Cookie();
		auto player = pkt.NewPlayer();
		auto info = pkt.Info();
		if (!cookie.has_value() || *cookie != cookie_self || !player.has_value() || *player == transport_.HostSlot() || *player >= MAX_PLRS || !info.has_value())
			return {};
		if (!ValidGameInfo(**info))
			return Fail("The host uses a different Diablo version or game mode.");
		epoch_ = event.epoch;
		if (auto result = RecvLocal(pkt); !result.has_value())
			return result;
		joined_ = true;
		LastEnd.store(0);
		playerMask_ = 1U << plr_self;
		PublishCheckpointState();
		return {};
	}
	if (!joined_ || event.epoch != epoch_ || (pkt.Destination() != PLR_BROADCAST && pkt.Destination() != plr_self))
		return {};
	if (pkt.Type() == PT_CONNECT || pkt.Type() == PT_DISCONNECT) {
		if (pkt.Source() != PLR_MASTER)
			return {};
		auto player = pkt.NewPlayer();
		if (!player.has_value() || *player >= MAX_PLRS)
			return {};
		if (pkt.Type() == PT_DISCONNECT && (*player == transport_.HostSlot() || *player == plr_self))
			return Fail(*player == transport_.HostSlot() ? "The host left the game." : "You have been disconnected from this game.");
		if (pkt.Type() == PT_CONNECT) {
			playerMask_ |= 1U << *player;
		} else {
			playerMask_ &= ~(1U << *player);
			transport_.PushCheckpointControl(generation_, epoch_, { CheckpointControl::Kind::PeerLeft, *player, {} });
		}
		PublishCheckpointState();
		return RecvLocal(pkt);
	}
	if (!ValidGamePacket(pkt) || pkt.Source() == plr_self)
		return {};
	return RecvLocal(pkt);
}

tl::expected<void, PacketError> retro_provider::poll()
{
	if (!started_)
		return {};
	if (auto result = CheckTransport(); !result.has_value())
		return result;
	RetroNetEvent event;
	for (unsigned processed = 0; processed < RetroNetTransport::QueuePacketLimit && transport_.TakeIncoming(generation_, event); ++processed) {
		if (event.type == RetroNetEvent::Type::Disconnected) {
			const auto found = playerByClient_.find(event.client);
			if (host_ && found != playerByClient_.end()) {
				if (auto result = DropSlot(found->second, LEAVE_DROP, false); !result.has_value())
					return result;
			}
			continue;
		}
		if (event.kind == RetroPacketKind::Reject) {
			if (!host_ && !joined_ && event.data.size() == 5) {
				cookie_t cookie = 0;
				for (unsigned i = 0; i < 4; ++i)
					cookie |= static_cast<cookie_t>(event.data[i]) << (8 * i);
				if (cookie == cookie_self)
					return Fail(event.data[4] == 2 ? "Joining is disabled while the host saves or resumes a checkpoint." : "The host's game is full.");
			}
			continue;
		}
		if (event.kind == RetroPacketKind::Control) {
			if (auto result = HandleControl(event); !result.has_value())
				return result;
			continue;
		}
		auto pkt = pktfty->make_packet(event.data);
		if (!pkt.has_value())
			continue; // malformed packets never reach native player arrays
		auto result = host_ ? HandleHostPacket(event, **pkt) : HandleClientPacket(event, **pkt);
		if (!result.has_value())
			return result;
	}
	PublishCheckpointState();
	return PumpControlRequests();
}

void retro_provider::DisconnectNet(plr_t player)
{
	if (!host_ || player == plr_self || player >= MAX_PLRS)
		return;
	const auto client = clientByPlayer_[player];
	if (client != NoClient)
		playerByClient_.erase(client);
	clientByPlayer_[player] = NoClient;
	joinCookies_[player] = 0;
	playerMask_ &= ~(1U << player);
	transport_.RemovePlayer(player);
	PublishCheckpointState();
}

tl::expected<void, PacketError> retro_provider::DropSlot(plr_t player, leaveinfo_t reason, bool notifyPlayer)
{
	if (player == plr_self || player >= MAX_PLRS || clientByPlayer_[player] == NoClient)
		return {};
	LogError("NelfePlay: dropping native player {} (reason {}, notify {})", static_cast<int>(player), static_cast<int>(reason), notifyPlayer);
	auto disconnect = pktfty->make_packet<PT_DISCONNECT>(PLR_MASTER, PLR_BROADCAST, player, reason);
	if (!disconnect.has_value())
		return tl::make_unexpected(disconnect.error());
	if (notifyPlayer) {
		if (auto result = SendTo(clientByPlayer_[player], **disconnect); !result.has_value())
			return result;
	}
	DisconnectNet(player);
	transport_.PushCheckpointControl(generation_, epoch_, { CheckpointControl::Kind::PeerLeft, player, {} });
	return Route(**disconnect, true);
}

bool retro_provider::SNetLeaveGame(int type)
{
	if (!joined_)
		return true;
	auto disconnect = pktfty->make_packet<PT_DISCONNECT>(host_ ? PLR_MASTER : plr_self, PLR_BROADCAST, plr_self, type);
	if (disconnect.has_value())
		send(**disconnect);
	transport_.PushCheckpointControl(generation_, epoch_, { CheckpointControl::Kind::SessionEnded, plr_self, {} });
	joined_ = started_ = false;
	if (host_) {
		for (std::uint8_t slot = 0; slot < MAX_PLRS; ++slot)
			transport_.RemovePlayer(slot);
	}
	plr_self = PLR_BROADCAST;
	PublishCheckpointState();
	return true;
}

void retro_provider::PublishCheckpointState()
{
	transport_.PublishCheckpointState(generation_, epoch_, plr_self, playerMask_, joined_ && error_.empty(), message_queue.size());
}

void retro_provider::PumpCheckpointControl()
{
	poll();
}

tl::expected<void, PacketError> retro_provider::RouteControl(std::uint8_t sender, std::uint8_t destination, const buffer_t &bytes)
{
	if (bytes.size() > CheckpointControlMaxBytes)
		return Fail("Checkpoint control data exceeds its size limit.");
	buffer_t wire(bytes.size() + 2);
	wire[0] = sender;
	wire[1] = destination;
	std::copy(bytes.begin(), bytes.end(), wire.begin() + 2);
	for (plr_t player = 0; player < MAX_PLRS; ++player) {
		if (player == plr_self || player == sender || clientByPlayer_[player] == NoClient || (destination != CheckpointBroadcast && destination != player))
			continue;
		const auto client = clientByPlayer_[player];
		if (!transport_.Queue(generation_, client, epoch_, wire, RetroPacketKind::Control) && transport_.HasPeer(client))
			return Fail("Unable to queue checkpoint control data.");
	}
	if (destination == plr_self || (destination == CheckpointBroadcast && sender != plr_self)) {
		if (!transport_.PushCheckpointControl(generation_, epoch_, { CheckpointControl::Kind::Message, sender, bytes }))
			return Fail("The checkpoint control queue overflowed.");
	}
	return {};
}

tl::expected<void, PacketError> retro_provider::HandleControl(const RetroNetEvent &event)
{
	if (!joined_ || event.epoch != epoch_ || event.data.size() < 2)
		return {};
	const auto sender = event.data[0];
	const auto destination = event.data[1];
	if (sender >= MAX_PLRS || (playerMask_ & (1U << sender)) == 0
	    || (destination != CheckpointBroadcast && (destination >= MAX_PLRS || (playerMask_ & (1U << destination)) == 0)))
		return {};
	buffer_t bytes(event.data.begin() + 2, event.data.end());
	if (host_) {
		const auto found = playerByClient_.find(event.client);
		if (found == playerByClient_.end() || found->second != sender)
			return {}; // a guest cannot impersonate the host or another seat
		return RouteControl(sender, destination, bytes);
	}
	if (destination != CheckpointBroadcast && destination != plr_self)
		return {};
	if (sender == plr_self)
		return {};
	if (!transport_.PushCheckpointControl(generation_, epoch_, { CheckpointControl::Kind::Message, sender, std::move(bytes) }))
		return Fail("The checkpoint control queue overflowed.");
	return {};
}

tl::expected<void, PacketError> retro_provider::PumpControlRequests()
{
	if (!joined_)
		return {};
	CheckpointControlRequest request;
	while (transport_.TakeCheckpointControlRequest(generation_, epoch_, request)) {
		if (request.destinationSlot == plr_self) {
			if (!transport_.PushCheckpointControl(generation_, epoch_, { CheckpointControl::Kind::Message, plr_self, std::move(request.bytes) }))
				return Fail("The checkpoint control queue overflowed.");
		} else if (host_) {
			if (auto result = RouteControl(plr_self, request.destinationSlot, request.bytes); !result.has_value())
				return result;
		} else {
			buffer_t data { plr_self, request.destinationSlot };
			data.insert(data.end(), request.bytes.begin(), request.bytes.end());
			if (!transport_.Queue(generation_, 0, epoch_, data, RetroPacketKind::Control))
				return Fail("Unable to queue checkpoint control data.");
		}
	}
	return {};
}

bool retro_provider::SNetDropPlayer(int player, uint32_t flags)
{
	if (player < 0 || player >= MAX_PLRS)
		return false;
	if (!host_) {
		Fail("A player connection timed out. Rejoin the host's game.");
		return true;
	}
	return DropSlot(static_cast<plr_t>(player), static_cast<leaveinfo_t>(flags), true).has_value();
}

bool retro_provider::SNetReceiveMessage(uint8_t *sender, void **data, size_t *size)
{
	return joined_ && poll().has_value() && base::SNetReceiveMessage(sender, data, size);
}

bool retro_provider::SNetSendMessage(uint8_t player, void *data, size_t size)
{
	if ((player != SNPLAYER_OTHERS && player >= MAX_PLRS) || (data == nullptr && size != 0) || size > RetroNetMaxPayload - 3)
		return false;
	if (!joined_ || !CheckTransport().has_value() || size == 0)
		return true;
	const bool sent = base::SNetSendMessage(player, data, size);
	// Stop can race the check above. The provider has already flagged the
	// current game for a graceful exit; do not turn transport shutdown into
	// an upstream fatal error that would discard the local character save.
	return sent || !error_.empty();
}

bool retro_provider::SNetReceiveTurns(char **data, size_t *size, uint32_t *status)
{
	if (!joined_ || !poll().has_value()) {
		for (unsigned i = 0; i < MAX_PLRS; ++i)
			status[i] = 0;
		return false;
	}
	return base::SNetReceiveTurns(data, size, status);
}

bool retro_provider::SNetSendTurn(char *data, size_t size)
{
	// A network loss exits the current game through gbGameDestroyed. Returning
	// false here invokes the upstream fatal-error dialog in the network thread.
	if (!joined_ || !CheckTransport().has_value())
		return true;
	return base::SNetSendTurn(data, size);
}

bool retro_provider::SNetGetOwnerTurnsWaiting(uint32_t *turns)
{
	if (!joined_ || !poll().has_value()) {
		*turns = 0;
		return true;
	}
	return base::SNetGetOwnerTurnsWaiting(turns);
}

bool retro_provider::SNetGetTurnsInTransit(uint32_t *turns)
{
	if (!joined_ || !poll().has_value()) {
		*turns = 2;
		return true;
	}
	return base::SNetGetTurnsInTransit(turns);
}

} // namespace devilution::net
