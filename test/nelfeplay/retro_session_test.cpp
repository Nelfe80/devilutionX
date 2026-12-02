#include "dvlnet/retro_netpacket.h"
#include "dvlnet/retro_session.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <random>
#include <stdexcept>

using namespace devilution::net;

namespace {
int Checks;
void Check(bool ok, const char *why)
{
	++Checks;
	if (!ok)
		throw std::runtime_error(why);
}
template <typename F>
void Rejected(F fn)
{
	bool failed = false;
	try {
		fn();
	} catch (const std::exception &) {
		failed = true;
	}
	Check(failed, "invalid input was accepted");
}
WorldBytes State(std::size_t size)
{
	WorldBytes bytes(size);
	std::mt19937 random(17);
	for (auto &byte : bytes)
		byte = std::byte(random() & 255);
	return bytes;
}

void CodecTest()
{
	WorldReplayMetadata metadata;
	metadata.viewSlot = 3;
	metadata.playerMask = 15;
	metadata.build[7] = 9;
	metadata.content[9] = 7;
	const auto encodedMetadata = EncodeWorldMetadata(metadata);
	const auto decodedMetadata = DecodeWorldMetadata(encodedMetadata);
	Check(decodedMetadata.viewSlot == 3 && decodedMetadata.content == metadata.content && decodedMetadata.build == metadata.build, "metadata round trip");
	for (std::size_t i = 0; i < encodedMetadata.size(); ++i) {
		auto corrupt = encodedMetadata;
		corrupt[i] ^= 128;
		Rejected([&] { DecodeWorldMetadata(corrupt); });
	}
	metadata.playerMask = 1;
	Rejected([&] { EncodeWorldMetadata(metadata); });
	WorldFrameEncoder encoder;
	WorldFrameDecoder decoder;
	auto snapshot = State(1024 * 1024);
	const auto first = encoder.Encode(snapshot, 17, 100);
	Check(decoder.Decode(first).snapshot == snapshot, "initial snapshot round trip");
	std::vector<unsigned char> delta;
	for (unsigned frame = 2; frame <= 105; ++frame) {
		snapshot[frame * 311] ^= std::byte(frame);
		delta = encoder.Encode(snapshot, frame + 16, frame * 100);
		const auto decoded = decoder.Decode(delta);
		Check(decoded.snapshot == snapshot && decoded.sequence == frame && decoded.tick == frame + 16, "delta state round trip");
		if (frame == 101)
			Check(decoded.keyframe, "periodic keyframe absent");
		else
			Check(delta.size() < snapshot.size() / 100, "sparse XOR did not compress efficiently");
	}
	WorldFrameDecoder noBase;
	Rejected([&] { noBase.Decode(delta); });
	Rejected([&] { decoder.Decode(delta); });
	Rejected([&] { encoder.Encode(snapshot, 1, 0); });
	for (std::size_t i = 0; i < 44; ++i) {
		auto corrupt = first;
		corrupt[i] ^= 1;
		WorldFrameDecoder clean;
		Rejected([&] { clean.Decode(corrupt); });
	}
	auto corrupt = first;
	corrupt.back() ^= 1;
	Rejected([&] { noBase.Decode(corrupt); });
	auto truncated = first;
	truncated.pop_back();
	Rejected([&] { noBase.Decode(truncated); });
	const auto before = encoder.Encode(snapshot, 200, 20000, true);
	Check(noBase.Decode(before).snapshot == snapshot, "standalone forced keyframe failed");
	snapshot.resize(511);
	const auto resized = encoder.Encode(snapshot, 201, 20100);
	Check(noBase.Decode(resized).snapshot == snapshot, "resized keyframe failed");
}

void FileTest(const std::filesystem::path &directory)
{
	std::filesystem::create_directories(directory);
	const auto path = directory / "replay.ndxr";
	std::filesystem::remove(path);
	WorldReplayMetadata metadata;
	WorldReplayWriter writer;
	writer.Start(path, metadata);
	Check(writer.Active(), "recording not active");
	auto snapshot = State(8192);
	const auto first = snapshot;
	writer.Append(snapshot, 99, 0);
	snapshot[44] ^= std::byte(55);
	writer.Append(snapshot, 100, 50);
	writer.Stop();
	Check(!writer.Active(), "recording still active");
	Rejected([&] { writer.Start(path, metadata); });
	WorldReplayReader reader;
	reader.Open(path);
	WorldReplayFrame frame;
	Check(reader.Next(frame) && frame.snapshot == first && frame.tick == 99, "first file frame");
	Check(reader.Next(frame) && frame.snapshot == snapshot && frame.tick == 100, "second file frame");
	Check(!reader.Next(frame), "file EOF");
	reader.Close();
	std::filesystem::resize_file(path, std::filesystem::file_size(path) - 1);
	reader.Open(path);
	Check(reader.Next(frame), "intact first frame of interrupted recording");
	Rejected([&] { reader.Next(frame); });
	reader.Close();
	std::filesystem::remove_all(directory);
}

struct Node {
	RetroNetTransport transport;
	WorldSession session { transport };
};

struct Relay {
	Node host;
	std::map<std::uint16_t, std::unique_ptr<Node>> clients;
	std::size_t packets = 0;
	Relay()
	{
		host.transport.Start(0);
		host.transport.MarkPlayer(0, 0);
		const auto generation = host.transport.State().generation;
		host.transport.PublishCheckpointState(generation, 1, 0, 15, true, 0);
		host.session.Configure({}, false);
	}
	Node &Add(std::uint16_t endpoint, std::optional<std::uint8_t> player, std::uint8_t view = 0, WorldReplayMetadata metadata = {})
	{
		Check(host.transport.Connected(endpoint), "physical peer refused");
		auto node = std::make_unique<Node>();
		node->transport.Start(endpoint);
		if (player) {
			Check(host.transport.MarkPlayer(*player, endpoint), "native role refused");
			node->transport.PublishCheckpointState(node->transport.State().generation, 1, *player, 15, true, 0);
		}
		node->session.Configure(metadata, !player, view);
		auto &result = *node;
		clients.emplace(endpoint, std::move(node));
		return result;
	}
	void Pump(unsigned rounds = 6)
	{
		for (unsigned i = 0; i < rounds; ++i) {
			host.session.Poll();
			for (auto &[endpoint, node] : clients) {
				node->session.Poll();
				for (const auto &packet : node->transport.TakeOutgoing(node->transport.State().generation)) {
					Check(packet.destination == 0, "client bypassed host");
					Check(host.transport.Receive(packet.wire.data(), packet.wire.size(), endpoint), "host receive failed");
					++packets;
				}
			}
			for (const auto &packet : host.transport.TakeOutgoing(host.transport.State().generation)) {
				const auto found = clients.find(packet.destination);
				if (found != clients.end()) {
					Check(found->second->transport.Receive(packet.wire.data(), packet.wire.size(), 0), "guest receive failed");
					++packets;
				}
			}
		}
	}
};

void ObserverTest()
{
	Relay relay;
	auto &one = relay.Add(7, 1);
	relay.Add(222, 2);
	relay.Add(50000, 3);
	auto &viewer = relay.Add(65534, {}, 1);
	auto &hostViewer = relay.Add(900, {}, 0);
	relay.Pump();
	Check(relay.host.transport.IsObserver(65534), "observer role missing");
	Check(!relay.host.transport.MarkPlayer(1, 65534), "observer acquired player slot");
	Check(relay.host.transport.CheckpointState().playerMask == 15, "observer changed native quorum");
	Check(viewer.session.Status().metadata.has_value(), "metadata absent before first frame");
	Check(one.session.Requested(), "selected remote player not subscribed");
	Check(relay.host.session.Requested(), "host view not subscribed");
	Check(!relay.clients.at(222)->session.Requested(), "unselected player subscribed");
	auto snapshot = State(4 * 1024 * 1024 + 17); // exceeds transport queue: must use backpressure
	Check(one.session.Publish(snapshot, 123, 0), "remote publish failed");
	Check(!one.session.Publish(snapshot, 124, 50), "unacknowledged frame replaced");
	Check(one.session.Subscribed() && !one.session.Requested(), "flow control lost stable audio subscription state");
	one.session.Poll();
	const auto held = one.transport.TakeOutgoing(one.transport.State().generation);
	std::size_t flightBytes = 0;
	for (const auto &packet : held)
		flightBytes += packet.wire.size();
	Check(!held.empty() && flightBytes < 17 * 1024, "snapshot exceeded its bounded in-flight window");
	one.session.Poll();
	Check(one.transport.TakeOutgoing(one.transport.State().generation).empty(), "snapshot continued queuing without receiver acknowledgements");
	for (const auto &packet : held) {
		Check(relay.host.transport.Receive(packet.wire.data(), packet.wire.size(), 7), "held source fragment delivery failed");
		++relay.packets;
	}
	relay.Pump(1200);
	auto frame = viewer.session.Take();
	Check(frame && frame->snapshot == snapshot && frame->tick == 123, "remote view relay mismatch");
	Check(!hostViewer.session.Take(), "view leaked to another observer");
	relay.Pump();
	Check(one.session.Requested(), "producer did not receive acknowledgement");
	snapshot[44] ^= std::byte(9);
	Check(one.session.Publish(snapshot, 124, 50), "delta publish failed");
	relay.Pump(12);
	frame = viewer.session.Take();
	Check(frame && frame->snapshot == snapshot && !frame->keyframe, "observed XOR delta mismatch");
	Check(relay.host.session.Publish(snapshot, 500, 70), "host snapshot publish failed");
	relay.Pump(700);
	frame = hostViewer.session.Take();
	Check(frame && frame->snapshot == snapshot && frame->tick == 500, "host observed state mismatch");
	WorldReplayMetadata mismatch;
	mismatch.content[0] = 1;
	auto &wrong = relay.Add(901, {}, 0, mismatch);
	relay.Pump();
	Check(wrong.session.Status().state == WorldObserverStatus::State::Ended, "different content observer accepted");
	Check(!relay.host.transport.IsObserver(901), "invalid observer assigned a role");
	Check(relay.host.transport.State().healthy, "observer error killed gameplay transport");
	// An accepted observer cannot inject a native player message.
	std::vector<unsigned char> command { 1, 0, 1, 9 };
	Check(viewer.transport.Queue(viewer.transport.State().generation, 0, 1, command), "test packet queue");
	const auto output = viewer.transport.TakeOutgoing(viewer.transport.State().generation);
	Check(!relay.host.transport.Receive(output.front().wire.data(), output.front().wire.size(), 65534), "observer native injection accepted");
	relay.host.transport.SetCheckpointRosterLocked(true);
	auto &late = relay.Add(902, {}, 1);
	relay.Pump();
	Check(one.session.Requested(), "late observer did not request keyframe");
	Check(one.session.Publish(snapshot, 125, 100), "late initial state publish failed");
	relay.Pump(1200);
	frame = late.session.Take();
	Check(frame && frame->keyframe && frame->snapshot == snapshot, "late observer could not initialize");
	frame = viewer.session.Take();
	Check(frame && frame->snapshot == snapshot, "existing observer broke on new keyframe");
	Check(relay.host.transport.CheckpointState().playerMask == 15, "late observer altered player roster");
	relay.Pump(); // final fragment ACKs are released only after both views are consumed
	WorldReplayMetadata updated;
	updated.viewSlot = 1;
	updated.playerMask = 15;
	updated.ticksPerSecond = 25;
	one.session.UpdateMetadata(updated);
	Check(one.session.Requested(), "metadata update lost observer subscriptions");
	updated.content[7] = 9;
	Rejected([&] { one.session.UpdateMetadata(updated); });
	// An observed native player departure ends its views, never the party.
	relay.host.transport.Disconnected(7);
	relay.clients.erase(7);
	relay.Pump();
	Check(late.session.Status().state == WorldObserverStatus::State::Ended, "departed source left an indefinitely frozen observer");
	Check(viewer.session.Status().state == WorldObserverStatus::State::Ended, "source departure did not reach all its observers");
	Check(relay.host.transport.State().healthy && relay.clients.at(222)->transport.State().healthy, "observed source departure killed remaining party");
	viewer.transport.Stop();
	viewer.session.Poll();
	Check(viewer.session.Status().state == WorldObserverStatus::State::Ended, "observer session end absent");
	std::cout << "relay packets=" << relay.packets << '\n';
}

void SoloObserverTest()
{
	Relay relay;
	relay.host.transport.RemovePlayer(0);
	relay.host.transport.PublishCheckpointState(relay.host.transport.State().generation, 0, CheckpointBroadcast, 0, false, 0);
	auto &viewer = relay.Add(700, {}, 0);
	relay.Pump();
	Check(relay.host.session.Requested(), "single-player Adventure host cannot publish without native provider");
	const auto snapshot = State(10000);
	Check(relay.host.session.Publish(snapshot, 77, 100), "single-player observer state refused");
	relay.Pump();
	const auto frame = viewer.session.Take();
	Check(frame && frame->snapshot == snapshot, "single-player observer mismatch");
	Check(viewer.session.Status().metadata->playerMask == 1, "single-player observer invented multiplayer seats");
	auto &unjoined = relay.Add(701, 1);
	unjoined.transport.PublishCheckpointState(unjoined.transport.State().generation, 1, 1, 3, false, 0);
	relay.Add(702, {}, 1);
	relay.Pump();
	Check(!unjoined.session.Requested() && !unjoined.session.Publish(snapshot, 77, 100), "unjoined guest used host-only single-player fallback");
	relay.host.transport.Disconnected(700);
	Check(relay.host.transport.CheckpointQueues().pendingLifecycle == 0, "observer disconnect contaminated native checkpoint barrier");
}
} // namespace

int main(int argc, char **argv)
{
	try {
		CodecTest();
		FileTest(argc > 1 ? argv[1] : "/tmp/nelfeplay-world-replay-test");
		ObserverTest();
		SoloObserverTest();
		std::cout << "world replay/observer checks=" << Checks << '\n';
		return 0;
	} catch (const std::exception &error) {
		std::cerr << "FAIL after " << Checks << " checks: " << error.what() << '\n';
		return 1;
	}
}
