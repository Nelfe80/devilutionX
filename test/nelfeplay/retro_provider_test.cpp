// Exercises the real native provider, base turn synchronizer and packet codec.
// Rendering/gameplay assets are not needed. See run_provider_test.py.
#include "dvlnet/retro_provider.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <thread>

#include "config.h"
#include "diablo.h"
#include "player.h"

namespace devilution {
// Only these engine globals are needed by the actual provider/base code. The
// vector has the same size as a four-player multiplayer engine session.
std::vector<Player> Players(MAX_PLRS);
bool gbGameDestroyed = false;
bool gbIsHellfire = false;
bool gbIsSpawn = false;
[[noreturn]] void app_fatal(std::string_view message)
{
	throw std::runtime_error(std::string(message));
}
} // namespace devilution

using namespace devilution;
using namespace devilution::net;

namespace {

unsigned Checks = 0;
unsigned CreateEvents[4] {};
unsigned LeaveEvents[4] {};
unsigned LastLeavingPlayer[4] {};
GameData ReceivedGameInfo[4] {};

template <unsigned Index>
void NativeEvent(_SNETEVENT *event)
{
	if (event->eventid == EVENT_TYPE_PLAYER_CREATE_GAME && event->databytes == sizeof(GameData)) {
		++CreateEvents[Index];
		std::memcpy(&ReceivedGameInfo[Index], event->data, sizeof(GameData));
	} else if (event->eventid == EVENT_TYPE_PLAYER_LEAVE_GAME) {
		++LeaveEvents[Index];
		LastLeavingPlayer[Index] = event->playerid;
	}
}

void Check(bool ok, const char *description)
{
	++Checks;
	if (!ok) {
		std::cerr << "FAIL: " << description << " (SDL: " << SDL_GetError() << ")\n";
		std::exit(1);
	}
}

buffer_t GameInfoData()
{
	GameData data {};
	data.size = sizeof(data);
	data.programid = GAME_ID;
	data.versionMajor = PROJECT_VERSION_MAJOR;
	data.versionMinor = PROJECT_VERSION_MINOR;
	data.versionPatch = PROJECT_VERSION_PATCH;
	data.nDifficulty = DIFF_NORMAL;
	data.nTickRate = 20;
	data.dwSeed = 123456;
	buffer_t result(sizeof(data));
	std::memcpy(result.data(), &data, sizeof(data));
	return result;
}

struct Session {
	RetroNetTransport transport[4];
	std::unique_ptr<retro_provider> provider[4];
	std::uint16_t ids[4] { 0, 7, 313, 65000 };
	bool joined[4] {};
	std::uint32_t epoch = 0;

	Session()
	{
		for (unsigned i = 0; i < 4; ++i) {
			transport[i].Start(ids[i]);
			ResetProvider(i);
			if (i != 0)
				Check(transport[0].Connected(ids[i]), "admit sparse frontend ID");
		}
		Create();
	}

	void ResetProvider(unsigned i)
	{
		provider[i] = std::make_unique<retro_provider>(transport[i]);
		provider[i]->clear_password();
		const SEVTHANDLER handlers[] { NativeEvent<0>, NativeEvent<1>, NativeEvent<2>, NativeEvent<3> };
		provider[i]->SNetRegisterEventHandler(EVENT_TYPE_PLAYER_CREATE_GAME, handlers[i]);
		provider[i]->SNetRegisterEventHandler(EVENT_TYPE_PLAYER_LEAVE_GAME, handlers[i]);
		joined[i] = false;
	}

	void Create()
	{
		provider[0]->setup_gameinfo(GameInfoData());
		Check(provider[0]->create("") == 0, "host creates native game");
		joined[0] = true;
	}

	void Pump(unsigned joining = 4)
	{
		for (unsigned pass = 0; pass < 8; ++pass) {
			for (unsigned i = 0; i < 4; ++i) {
				auto outbound = transport[i].TakeOutgoing(transport[i].State().generation);
				for (const auto &pkt : outbound) {
					if (i != 0) {
						Check(transport[0].Receive(pkt.wire.data(), pkt.wire.size(), ids[i]), "relay guest to host");
					} else {
						for (unsigned peer = 1; peer < 4; ++peer) {
							if (pkt.destination != ids[peer])
								continue;
							if (!transport[peer].State().active)
								continue;
							epoch = pkt.wire[8] | (std::uint32_t(pkt.wire[9]) << 8) | (std::uint32_t(pkt.wire[10]) << 16) | (std::uint32_t(pkt.wire[11]) << 24);
							Check(transport[peer].Receive(pkt.wire.data(), pkt.wire.size(), 0), "relay host to guest");
						}
					}
				}
			}
			for (unsigned i = 0; i < 4; ++i) {
				if (i != joining && joined[i] && transport[i].State().active)
					provider[i]->poll();
			}
		}
	}

	int Join(unsigned i)
	{
		std::atomic<int> result { -2 };
		std::thread worker([&] { result.store(provider[i]->join("")); });
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
		while (result.load() == -2 && std::chrono::steady_clock::now() < deadline) {
			Pump(i);
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		if (result.load() == -2)
			transport[i].Stop();
		worker.join();
		if (result >= 0)
			joined[i] = true;
		Pump();
		return result;
	}
};

void ExpectMessage(retro_provider &provider, int expectedSender, const buffer_t &expected)
{
	uint8_t sender = 255;
	void *data = nullptr;
	size_t size = 0;
	Check(provider.SNetReceiveMessage(&sender, &data, &size), "native message received");
	Check(sender == expectedSender && size == expected.size() && std::memcmp(data, expected.data(), size) == 0, "native message payload/source preserved");
}

void ExpectNoMessage(retro_provider &provider)
{
	uint8_t sender;
	void *data;
	size_t size;
	Check(!provider.SNetReceiveMessage(&sender, &data, &size), "no spurious native message");
}

void CheckpointFenceTest(Session &session)
{
	// Each sender stops producing gameplay after its FROZEN marker. Withhold
	// one complete reliable stream and all host relays to exercise the two
	// ordering boundaries independently; empty local outgoing queues alone
	// would not prove that the recipients have dispatched these messages.
	std::deque<RetroNetOutbound> guestStreams[4];
	for (unsigned sender = 0; sender < 4; ++sender) {
		buffer_t data { 0xC0, static_cast<unsigned char>(sender) };
		Check(session.provider[sender]->SNetSendMessage(SNPLAYER_OTHERS, data.data(), data.size()), "queue last native broadcast before freezing");
		if (sender != 0) {
			Check(session.transport[sender].QueueCheckpointControl(0, buffer_t { 'F' }), "queue frozen marker behind final gameplay data");
			session.provider[sender]->PumpCheckpointControl();
			guestStreams[sender] = session.transport[sender].TakeOutgoing(session.transport[sender].State().generation);
			Check(guestStreams[sender].size() == 2, "guest stream contains native broadcast followed by frozen marker");
		}
	}
	unsigned frozenMask = 1;
	for (unsigned sender : { 3U, 1U, 2U }) {
		if (sender == 2)
			Check(frozenMask == 11, "host cannot complete barrier while one reliable stream is withheld");
		for (const auto &packet : guestStreams[sender])
			Check(session.transport[0].Receive(packet.wire.data(), packet.wire.size(), session.ids[sender]), "release one guest reliable stream");
		session.provider[0]->PumpCheckpointControl();
		auto controls = session.transport[0].TakeCheckpointControls();
		Check(controls.size() == 1 && controls[0].senderSlot == sender && controls[0].bytes == buffer_t { 'F' }, "host receives frozen marker after that sender's native traffic");
		frozenMask |= 1U << sender;
	}
	Check(frozenMask == 15 && session.transport[0].CheckpointQueues().nativeMessages == 3, "all frozen does not hide undispatched host gameplay messages");
	Check(session.transport[0].QueueCheckpointControl(CheckpointBroadcast, buffer_t { 'D' }), "host queues drain fence after every frozen marker");
	session.provider[0]->PumpCheckpointControl();
	auto relays = session.transport[0].TakeOutgoing(session.transport[0].State().generation);
	unsigned drainMask = 1;
	for (const auto &packet : relays) {
		for (unsigned receiver = 1; receiver < 4; ++receiver) {
			if (packet.destination != session.ids[receiver])
				continue;
			Check(session.transport[receiver].Receive(packet.wire.data(), packet.wire.size(), 0), "release host relay in reliable per-peer order");
			session.provider[receiver]->PumpCheckpointControl();
			auto controls = session.transport[receiver].TakeCheckpointControls();
			if (controls.empty())
				continue;
			Check(controls.size() == 1 && controls[0].senderSlot == 0 && controls[0].bytes == buffer_t { 'D' }, "guest receives authenticated drain fence");
			Check(session.transport[receiver].CheckpointQueues().nativeMessages == 3, "drain fence follows every other sender's final native message");
			drainMask |= 1U << receiver;
		}
	}
	Check(drainMask == 15, "all peers observe drain fence only after relayed gameplay");
	for (unsigned receiver = 0; receiver < 4; ++receiver) {
		unsigned dispatchedMask = 1U << receiver;
		for (unsigned count = 0; count < 3; ++count) {
			uint8_t sender = 255;
			void *data = nullptr;
			size_t size = 0;
			Check(session.provider[receiver]->SNetReceiveMessage(&sender, &data, &size), "dispatch final gameplay message after drain fence");
			Check(sender < 4 && sender != receiver && (dispatchedMask & (1U << sender)) == 0 && size == 2 && static_cast<unsigned char *>(data)[0] == 0xC0 && static_cast<unsigned char *>(data)[1] == sender, "drain contains exactly one final broadcast from each other player");
			dispatchedMask |= 1U << sender;
		}
		ExpectNoMessage(*session.provider[receiver]);
		session.provider[receiver]->PumpCheckpointControl();
		const auto queues = session.transport[receiver].CheckpointQueues();
		Check(dispatchedMask == 15 && queues.nativeMessages == 0 && queues.inboundMessages == 0 && queues.outboundMessages == 0 && queues.pendingLifecycle == 0 && queues.pendingControlRequests == 0, "post-fence queue probe proves native gameplay fully dispatched");
		if (receiver != 0)
			Check(session.transport[receiver].QueueCheckpointControl(0, buffer_t { 'R' }), "queue drained acknowledgment only after world dispatch");
	}
	session.Pump();
	unsigned drainedMask = 1;
	for (const auto &control : session.transport[0].TakeCheckpointControls()) {
		Check(control.senderSlot > 0 && control.senderSlot < 4 && control.bytes == buffer_t { 'R' }, "host receives authenticated post-drain acknowledgment");
		drainedMask |= 1U << control.senderSlot;
	}
	Check(drainedMask == 15, "four-peer barrier completes after all ordered data is dispatched");
}

void RunSession()
{
	Session session;
	for (unsigned i = 1; i < 4; ++i) {
		Check(session.Join(i) == static_cast<int>(i), "guest joins assigned Diablo slot independently of frontend ID");
		Check(CreateEvents[i] == 1 && ReceivedGameInfo[i].dwSeed == 123456 && ReceivedGameInfo[i].nTickRate == 20, "native create event supplies host world/settings to guest");
	}
	Check(session.transport[0].Connected(1234), "fifth physical connection may negotiate observer role");
	{
		RetroNetTransport extra;
		extra.Start(1234);
		packet_factory factory;
		auto request = factory.make_packet<PT_JOIN_REQUEST>(PLR_BROADCAST, PLR_MASTER, cookie_t { 123 }, buffer_t {});
		Check(request.has_value() && extra.Queue(extra.State().generation, 0, 0, (*request)->Data()), "fifth native join queued");
		for (const auto &packet : extra.TakeOutgoing(extra.State().generation))
			Check(session.transport[0].Receive(packet.wire.data(), packet.wire.size(), 1234), "fifth join reaches role-aware provider");
		Check(session.provider[0]->poll().has_value(), "full game remains healthy");
		bool rejected = false;
		for (const auto &packet : session.transport[0].TakeOutgoing(session.transport[0].State().generation)) {
			if (packet.destination == 1234)
				rejected = packet.wire[4] == static_cast<unsigned char>(RetroPacketKind::Reject) && packet.wire.back() == 1;
		}
		Check(rejected && session.transport[0].CheckpointState().playerMask == 15, "fifth native hero refused without changing four-player quorum");
	}
	for (unsigned i = 0; i < 4; ++i) {
		const auto checkpoint = session.transport[i].CheckpointState();
		Check(checkpoint.joined && checkpoint.localSlot == i && checkpoint.playerMask == 15 && checkpoint.epoch == session.epoch, "checkpoint roster contains four authenticated native seats");
	}
	const buffer_t prepare { 'P', 'R', 'E', 'P', 1 };
	Check(session.transport[0].QueueCheckpointControl(CheckpointBroadcast, prepare), "host broadcasts checkpoint proposal");
	session.Pump();
	Check(session.transport[0].TakeCheckpointControls().empty(), "broadcast excludes local host");
	for (unsigned i = 1; i < 4; ++i) {
		auto controls = session.transport[i].TakeCheckpointControls();
		Check(controls.size() == 1 && controls[0].kind == CheckpointControl::Kind::Message && controls[0].senderSlot == 0 && controls[0].bytes == prepare, "guest receives authenticated host proposal");
		Check(session.transport[i].QueueCheckpointControl(0, buffer_t { 'A', 'C', 'K', static_cast<unsigned char>(i) }), "guest queues checkpoint acknowledgment");
	}
	session.Pump();
	auto acknowledgments = session.transport[0].TakeCheckpointControls();
	Check(acknowledgments.size() == 3, "host receives all three acknowledgments");
	unsigned acknowledgmentsMask = 0;
	for (const auto &control : acknowledgments) {
		Check(control.senderSlot > 0 && control.senderSlot < 4 && control.bytes.back() == control.senderSlot, "acknowledgment is bound to authenticated seat");
		acknowledgmentsMask |= 1U << control.senderSlot;
	}
	Check(acknowledgmentsMask == 14, "all guest checkpoint seats accounted for");
	const buffer_t forgedControl { 0, CheckpointBroadcast, 'P', 'R', 'E', 'P' };
	Check(session.transport[1].Queue(session.transport[1].State().generation, 0, session.epoch, forgedControl, RetroPacketKind::Control), "inject guest impersonating host control");
	session.Pump();
	for (unsigned i = 0; i < 4; ++i)
		Check(session.transport[i].TakeCheckpointControls().empty(), "host impersonation control discarded before relay");
	const buffer_t staleControl { 1, 0, 'A', 'C', 'K' };
	Check(session.transport[1].Queue(session.transport[1].State().generation, 0, session.epoch + 1, staleControl, RetroPacketKind::Control), "inject stale checkpoint epoch");
	session.Pump();
	Check(session.transport[0].TakeCheckpointControls().empty(), "stale checkpoint epoch discarded");
	Check(!session.transport[1].QueueCheckpointControl(4, prepare), "invalid control destination rejected");
	Check(!session.transport[1].QueueCheckpointControl(0, buffer_t(CheckpointControlMaxBytes + 1)), "oversized control body rejected");

	buffer_t payload { 10, 20, 30, 40, 50 };
	Check(session.provider[1]->SNetSendMessage(0, payload.data(), payload.size()), "gameplay packet before checkpoint fence");
	Check(session.transport[1].CheckpointQueues().outboundMessages == 1, "queue probe counts outstanding outgoing gameplay message");
	Check(session.transport[1].QueueCheckpointControl(0, buffer_t { 'F', 'E', 'N', 'C', 'E' }), "enqueue ordered fence after gameplay packet");
	session.Pump();
	auto fences = session.transport[0].TakeCheckpointControls();
	Check(fences.size() == 1 && fences[0].bytes.front() == 'F', "host receives ordered checkpoint fence");
	Check(session.transport[0].CheckpointQueues().nativeMessages == 1, "fence does not conceal parsed but unapplied gameplay messages");
	ExpectMessage(*session.provider[0], 1, payload);
	session.provider[0]->PumpCheckpointControl();
	Check(session.transport[0].CheckpointQueues().nativeMessages == 0 && session.transport[0].CheckpointQueues().inboundMessages == 0, "queue probe becomes clear after native game dispatch");
	CheckpointFenceTest(session);
	Check(session.provider[1]->SNetSendMessage(SNPLAYER_OTHERS, payload.data(), payload.size()), "broadcast accepted");
	session.Pump();
	for (unsigned i : { 0U, 2U, 3U })
		ExpectMessage(*session.provider[i], 1, payload);
	ExpectNoMessage(*session.provider[1]);
	Check(session.provider[2]->SNetSendMessage(3, payload.data(), payload.size()), "unicast accepted");
	session.Pump();
	ExpectMessage(*session.provider[3], 2, payload);
	for (unsigned i : { 0U, 1U, 2U })
		ExpectNoMessage(*session.provider[i]);
	Check(session.provider[3]->SNetSendMessage(3, payload.data(), payload.size()), "local self message accepted");
	ExpectMessage(*session.provider[3], 3, payload);
	Check(!session.provider[0]->SNetSendMessage(17, payload.data(), payload.size()), "invalid destination safely rejected before upstream abort");

	// Round trips across an 8-bit turn sequence wrap exercise the actual native
	// synchronization; four peers must agree on every per-player turn value.
	for (int tick = 0; tick < 260; ++tick) {
		for (int player = 0; player < 4; ++player) {
			int32_t value = tick * 10 + player;
			Check(session.provider[player]->SNetSendTurn(reinterpret_cast<char *>(&value), sizeof(value)), "queue native turn");
		}
		session.Pump();
		for (unsigned receiver = 0; receiver < 4; ++receiver) {
			char *data[4] {};
			size_t size[4] {};
			uint32_t status[4] {};
			Check(session.provider[receiver]->SNetReceiveTurns(data, size, status), "four-player native turn completes");
			for (int player = 0; player < 4; ++player) {
				int32_t value = -1;
				Check(size[player] == sizeof(value) && data[player] != nullptr, "native turn has expected size");
				std::memcpy(&value, data[player], sizeof(value));
				Check(value == tick * 10 + player && (status[player] & (PS_CONNECTED | PS_ACTIVE | PS_TURN_ARRIVED)) == (PS_CONNECTED | PS_ACTIVE | PS_TURN_ARRIVED), "all four native turn values synchronized");
			}
		}
	}

	packet_factory factory;
	auto spoofed = factory.make_packet<PT_MESSAGE>(plr_t { 2 }, plr_t { 0 }, payload);
	Check(spoofed.has_value(), "forge packet for validation test");
	Check(session.transport[1].Queue(session.transport[1].State().generation, 0, session.epoch, (*spoofed)->Data()), "inject claimed other-player source");
	session.Pump();
	ExpectNoMessage(*session.provider[0]);
	auto stale = factory.make_packet<PT_MESSAGE>(plr_t { 1 }, plr_t { 0 }, payload);
	Check(session.transport[1].Queue(session.transport[1].State().generation, 0, session.epoch + 1, (*stale)->Data()), "inject wrong game epoch");
	session.Pump();
	ExpectNoMessage(*session.provider[0]);
	auto badSlot = factory.make_packet<PT_CONNECT>(PLR_MASTER, PLR_BROADCAST, plr_t { 254 });
	Check(session.transport[0].Queue(session.transport[0].State().generation, session.ids[1], session.epoch, (*badSlot)->Data()), "inject invalid native player slot");
	session.Pump();
	Check(!gbGameDestroyed, "invalid/spoofed packets cannot corrupt or destroy session");

	// A physical disconnect is delivered to the native provider as a leave;
	// surviving participants can keep advancing without the missing player.
	session.transport[0].Disconnected(session.ids[2]);
	session.transport[2].Stop();
	session.joined[2] = false;
	session.Pump();
	for (unsigned i : { 0U, 1U, 3U }) {
		Check(LeaveEvents[i] == 1 && LastLeavingPlayer[i] == 2, "native leave event identifies disconnected player");
		auto controls = session.transport[i].TakeCheckpointControls();
		Check(controls.size() == 1 && controls[0].kind == CheckpointControl::Kind::PeerLeft && controls[0].senderSlot == 2, "checkpoint coordinator observes roster departure");
	}
	for (unsigned player : { 0U, 1U, 3U }) {
		int32_t value = 9000 + player;
		session.provider[player]->SNetSendTurn(reinterpret_cast<char *>(&value), sizeof(value));
	}
	session.Pump();
	for (unsigned receiver : { 0U, 1U, 3U }) {
		char *data[4] {};
		size_t size[4] {};
		uint32_t status[4] {};
		Check(session.provider[receiver]->SNetReceiveTurns(data, size, status), "remaining three players advance after peer disconnect");
		Check(status[2] == 0, "disconnected native slot removed");
	}

	session.transport[2].Start(session.ids[2]);
	Check(session.transport[0].Connected(session.ids[2]), "physical endpoint may reconnect");
	session.transport[0].SetCheckpointRosterLocked(true);
	Check(session.transport[0].Connected(40), "locked native roster still admits physical observer negotiation");
	session.ResetProvider(2);
	Check(session.Join(2) == -1, "checkpoint lock rejects native rejoin on existing room connection");
	session.transport[0].SetCheckpointRosterLocked(false);
	session.ResetProvider(2);
	Check(session.Join(2) == 2, "native slot reused safely on rejoin");
	Check(session.provider[2]->SNetSendMessage(SNPLAYER_OTHERS, payload.data(), payload.size()), "rejoined player can broadcast");
	session.Pump();
	for (unsigned i : { 0U, 1U, 3U })
		ExpectMessage(*session.provider[i], 2, payload);

	const auto previousEpoch = session.epoch;
	session.provider[0]->SNetLeaveGame(LEAVE_ENDING);
	session.Pump();
	Check(gbGameDestroyed, "host leave ends guests' game");
	gbGameDestroyed = false;
	for (unsigned i = 0; i < 4; ++i)
		session.ResetProvider(i);
	session.Create();
	for (unsigned i = 1; i < 4; ++i)
		Check(session.Join(i) == static_cast<int>(i), "new game can be created in existing room");
	Check(session.epoch != previousEpoch, "new game changes epoch");
	Check(session.transport[1].Queue(session.transport[1].State().generation, 0, previousEpoch, (*stale)->Data()), "inject old game packet after recreate");
	session.Pump();
	ExpectNoMessage(*session.provider[0]);
	Check(!gbGameDestroyed, "new game unaffected by old-game packets");

	session.transport[1].Stop();
	session.provider[1]->poll();
	Check(gbGameDestroyed, "frontend session stop exits native guest game");
	Check(session.provider[1]->SNetSendMessage(SNPLAYER_OTHERS, payload.data(), payload.size()), "intentional stop does not cause fatal send failure");
	int32_t finalTurn = 42;
	Check(session.provider[1]->SNetSendTurn(reinterpret_cast<char *>(&finalTurn), sizeof(finalTurn)), "intentional stop does not cause fatal turn failure");
	uint32_t turns = 0;
	Check(session.provider[1]->SNetGetTurnsInTransit(&turns) && turns >= 2, "intentional stop bounds upstream send loop");
	gbGameDestroyed = false;
}

} // namespace

int main()
{
	SDL_Init(SDL_INIT_TIMER);
	RunSession();
	SDL_Quit();
	std::cout << "PASS: " << Checks << " native provider checks (four-player handshake, messages, 260 synchronized turns, source/slot validation, disconnect, rejoin, recreate)\n";
}
