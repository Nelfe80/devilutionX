#pragma once

#include <array>
#include <map>
#include <string>

#include "dvlnet/base.h"
#include "dvlnet/retro_netpacket.h"

namespace devilution::net {

// Reuses DevilutionX's native four-player game/turn synchronization. This
// provider changes transport, not gameplay or local character persistence.
class retro_provider : public base {
public:
	explicit retro_provider(RetroNetTransport &transport = RetroNetBridge());
	int create(std::string address) override;
	int join(std::string address) override;
	tl::expected<void, PacketError> poll() override;
	tl::expected<void, PacketError> send(packet &pkt) override;
	void DisconnectNet(plr_t player) override;
	bool SNetLeaveGame(int type) override;
	bool SNetDropPlayer(int player, uint32_t flags) override;
	bool SNetSendMessage(uint8_t player, void *data, size_t size) override;
	bool SNetReceiveMessage(uint8_t *sender, void **data, size_t *size) override;
	bool SNetReceiveTurns(char **data, size_t *size, uint32_t *status) override;
	bool SNetSendTurn(char *data, size_t size) override;
	bool SNetGetOwnerTurnsWaiting(uint32_t *turns) override;
	bool SNetGetTurnsInTransit(uint32_t *turns) override;
	std::string make_default_gamename() override;
	void PumpCheckpointControl() override;

protected:
	bool IsGameHost() override;

private:
	tl::expected<void, PacketError> Fail(const char *message);
	tl::expected<void, PacketError> CheckTransport();
	tl::expected<void, PacketError> HandleHostPacket(const RetroNetEvent &event, packet &pkt);
	tl::expected<void, PacketError> HandleClientPacket(const RetroNetEvent &event, packet &pkt);
	tl::expected<void, PacketError> HandleJoin(std::uint16_t client, packet &pkt);
	tl::expected<void, PacketError> SendTo(std::uint16_t client, packet &pkt);
	tl::expected<void, PacketError> Route(packet &pkt, bool deliverLocally);
	tl::expected<void, PacketError> DropSlot(plr_t player, leaveinfo_t reason, bool notifyPlayer);
	bool ValidGamePacket(packet &pkt) const;
	void Reject(std::uint16_t client, cookie_t cookie, unsigned char reason);
	void PublishCheckpointState();
	tl::expected<void, PacketError> HandleControl(const RetroNetEvent &event);
	tl::expected<void, PacketError> RouteControl(std::uint8_t sender, std::uint8_t destination, const buffer_t &bytes);
	tl::expected<void, PacketError> PumpControlRequests();

	RetroNetTransport &transport_;
	std::uint64_t generation_ = 0;
	std::uint32_t epoch_ = 0;
	bool host_ = false;
	bool started_ = false;
	bool joined_ = false;
	std::string error_;
	std::map<std::uint16_t, plr_t> playerByClient_;
	std::array<std::uint16_t, MAX_PLRS> clientByPlayer_;
	std::array<cookie_t, MAX_PLRS> joinCookies_ {};
	std::uint8_t playerMask_ = 0;
};

// NelfePlay live group (11/12): why the last joined game of this borne was ended by the network layer, for the launcher
// (live_status.json "detail"). 0 none, 1 the host left the game, 2 the RetroArch session ended, 3 a connection timed out,
// 4 another failure. Reset when a game is joined.
int RetroNetLastEnd();

} // namespace devilution::net
