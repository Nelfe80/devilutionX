// Standalone: c++ -std=c++17 -pthread -ISource Source/dvlnet/retro_netpacket.cpp
// test/nelfeplay/retro_netpacket_test.cpp -o retro_netpacket_test
#include "dvlnet/retro_netpacket.h"

#include <cstdlib>
#include <iostream>
#include <thread>
#include <vector>

using namespace devilution::net;

namespace {

unsigned Checks = 0;
void Check(bool ok, const char *description)
{
	++Checks;
	if (!ok) {
		std::cerr << "FAIL: " << description << '\n';
		std::exit(1);
	}
}

std::vector<unsigned char> Packet(unsigned char marker = 1)
{
	return { 1, 0, 0, marker };
}

void FourPlayersAndRouting()
{
	RetroNetTransport host;
	RetroNetTransport guests[3];
	const std::uint16_t ids[] { 7, 313, 65000 };
	host.Start(0);
	Check(!host.Connected(0), "host address cannot be a remote player");
	Check(!host.Connected(65535), "broadcast address cannot be a remote player");
	for (unsigned i = 0; i < 3; ++i) {
		guests[i].Start(ids[i]);
		Check(host.Connected(ids[i]), "three sparse IDs admitted");
	}
	Check(host.Connected(ids[0]), "duplicate connected callback is idempotent");
	for (std::uint16_t observer = 42; observer < 46; ++observer) {
		Check(host.Connected(observer), "additional physical observer connection admitted");
		Check(host.MarkObserver(observer), "observer role assigned separately from player seats");
		Check(!host.MarkPlayer(1, observer), "observer cannot become a native player");
	}
	Check(!host.Connected(46), "physical peer limit rejects ninth connection");
	const auto hostState = host.State();
	for (unsigned i = 0; i < 3; ++i) {
		const auto generation = guests[i].State().generation;
		Check(!guests[i].Queue(generation, ids[(i + 1) % 3], 12, Packet()), "guests cannot bypass host");
		Check(guests[i].Queue(generation, 0, 12, Packet(i)), "guest queues to host");
		auto outbound = guests[i].TakeOutgoing(generation);
		Check(outbound.size() == 1, "one outgoing packet");
		const auto &wire = outbound.front().wire;
		Check(!host.Receive(wire.data(), wire.size(), 999), "unknown sender rejected");
		Check(host.Receive(wire.data(), wire.size(), ids[i]), "known sender received");
	}
	for (unsigned i = 0; i < 3; ++i) {
		RetroNetEvent event;
		Check(host.TakeIncoming(hostState.generation, event), "host retrieves packet");
		Check(event.client == ids[i] && event.epoch == 12 && event.data == Packet(i), "sender, epoch and payload preserved");
		Check(host.Queue(hostState.generation, ids[i], 12, event.data), "host replies to opaque ID");
	}
	auto replies = host.TakeOutgoing(hostState.generation);
	for (unsigned i = 0; i < 3; ++i) {
		const auto &wire = replies[i].wire;
		Check(!guests[i].Receive(wire.data(), wire.size(), ids[(i + 1) % 3]), "guest rejects direct peer spoofing");
		Check(guests[i].Receive(wire.data(), wire.size(), 0), "guest accepts host");
	}
}

void MalformedAndBounds()
{
	RetroNetTransport host;
	RetroNetTransport guest;
	host.Start(0);
	host.Connected(1);
	guest.Start(1);
	const auto gen = guest.State().generation;
	Check(!guest.Queue(gen, 0, 0, {}), "empty packet rejected");
	Check(!host.Receive(nullptr, 12, 1), "null buffer rejected");
	std::vector<unsigned char> huge(65537);
	Check(!host.Receive(huge.data(), huge.size(), 1), "oversized incoming packet rejected");
	Check(!guest.Queue(gen, 0, 0, std::vector<unsigned char>(RetroNetMaxPayload + 1)), "oversized outgoing packet rejected");
	Check(guest.Queue(gen, 0, 123, Packet()), "valid packet queued");
	auto original = guest.TakeOutgoing(gen).front().wire;
	for (std::size_t n = 0; n < RetroNetHeaderSize + 3; ++n)
		Check(!host.Receive(original.data(), n, 1), "truncated header/body rejected");
	for (unsigned offset : { 0U, 4U, 5U, 6U, 7U }) {
		auto malformed = original;
		malformed[offset] = 77;
		Check(!host.Receive(malformed.data(), malformed.size(), 1), "bad magic/type/reserved fields rejected");
	}
	Check(host.Receive(original.data(), original.size(), 1), "valid traffic survives malformed packets");
	std::vector<unsigned char> maximum(RetroNetMaxPayload, 2);
	Check(guest.Queue(gen, 0, 456, maximum), "64 KiB wire packet accepted");
	const auto wire = guest.TakeOutgoing(gen).front().wire;
	Check(wire.size() == 65536 && host.Receive(wire.data(), wire.size(), 1), "maximum-size round trip");
}

void DisconnectAndSessionReset()
{
	RetroNetTransport host;
	RetroNetTransport guest;
	host.Start(0);
	host.Connected(400);
	guest.Start(400);
	const auto oldHost = host.State().generation;
	const auto oldGuest = guest.State().generation;
	const auto epoch = host.NewGameEpoch();
	Check(host.NewGameEpoch() != epoch, "new native game gets fresh epoch");
	guest.Queue(oldGuest, 0, epoch, Packet());
	const auto wire = guest.TakeOutgoing(oldGuest).front().wire;
	host.Receive(wire.data(), wire.size(), 400);
	host.Queue(oldHost, 400, epoch, Packet());
	host.Disconnected(400);
	Check(host.TakeOutgoing(oldHost).empty(), "disconnect purges unsent traffic to reused address");
	RetroNetEvent event;
	Check(host.TakeIncoming(oldHost, event) && event.type == RetroNetEvent::Type::Disconnected && event.client == 400, "disconnect purges old input and provides leave event");
	Check(!host.TakeIncoming(oldHost, event), "only one disconnect event remains");
	Check(host.Connected(400), "same frontend ID may reconnect");
	Check(host.Receive(wire.data(), wire.size(), 400), "reconnected address can send");
	host.Stop();
	Check(!host.Queue(oldHost, 400, epoch, Packet()), "stopped session refuses worker sends");
	Check(!host.TakeIncoming(oldHost, event), "stop discards old incoming packets");
	host.Start(0);
	host.Connected(400);
	Check(!host.Queue(oldHost, 400, epoch, Packet()), "old worker generation cannot send into fresh session");
	Check(host.Queue(host.State().generation, 400, host.NewGameEpoch(), Packet()), "fresh generation can send");
}

void QueueOverflow()
{
	RetroNetTransport host;
	RetroNetTransport guest;
	host.Start(0);
	host.Connected(1);
	guest.Start(1);
	const auto gen = guest.State().generation;
	for (std::size_t i = 0; i < RetroNetTransport::QueuePacketLimit; ++i)
		Check(guest.Queue(gen, 0, 1, Packet()), "bounded outgoing queue accepts capacity");
	Check(!guest.Queue(gen, 0, 1, Packet()), "outgoing packet count overflow fails");
	Check(!guest.State().healthy && guest.TakeOutgoing(gen).empty(), "overflow marks session failed and clears queue");
	guest.Start(1);
	const auto fresh = guest.State().generation;
	guest.Queue(fresh, 0, 1, Packet());
	auto wire = guest.TakeOutgoing(fresh).front().wire;
	for (std::size_t i = 0; i < RetroNetTransport::QueuePacketLimit; ++i)
		Check(host.Receive(wire.data(), wire.size(), 1), "bounded incoming queue accepts capacity");
	Check(!host.Receive(wire.data(), wire.size(), 1) && !host.State().healthy, "incoming overflow fails closed");
	guest.Start(1);
	const auto bigGen = guest.State().generation;
	const std::vector<unsigned char> large(RetroNetMaxPayload, 1);
	for (unsigned i = 0; i < RetroNetTransport::QueueByteLimit / 65536; ++i)
		Check(guest.Queue(bigGen, 0, 1, large), "outgoing byte budget accepts capacity");
	Check(!guest.Queue(bigGen, 0, 1, large) && !guest.State().healthy, "outgoing byte budget bounded independently of count");
}

std::thread::id MainThread;
unsigned CallbackCount;
void SendCallback(int flags, const void *data, std::size_t size, std::uint16_t destination)
{
	Check(std::this_thread::get_id() == MainThread, "frontend send callback runs only on main thread");
	Check(flags == 1 && data != nullptr && size >= RetroNetHeaderSize && destination == 0, "reliable callback contract");
	++CallbackCount;
}

void WorkerBoundary()
{
	MainThread = std::this_thread::get_id();
	RetroNetStart(65000, SendCallback);
	const auto state = RetroNetBridge().State();
	std::thread producer([&]() {
		for (unsigned i = 0; i < 500; ++i) {
			if (!RetroNetBridge().Queue(state.generation, 0, 9, Packet(i)))
				std::abort();
		}
	});
	producer.join();
	Check(CallbackCount == 0, "worker queueing never invokes frontend");
	RetroNetPump();
	Check(CallbackCount == 500, "main thread drains all worker packets");
	RetroNetStop();
	RetroNetPump();
	Check(CallbackCount == 500 && !RetroNetIsActive(), "no callbacks after stop");
	RetroNetStart(0, nullptr);
	Check(!RetroNetIsActive(), "missing send callback disables session");
}

} // namespace

int main()
{
	FourPlayersAndRouting();
	MalformedAndBounds();
	DisconnectAndSessionReset();
	QueueOverflow();
	WorkerBoundary();
	std::cout << "PASS: " << Checks << " checks (four players, routing, malformed packets, limits, lifecycle, worker boundary)\n";
}
