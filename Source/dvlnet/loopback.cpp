#include "dvlnet/loopback.h"

#include <cstdint>
#ifdef DEVILUTIONX_LIBRETRO
#include <algorithm>
#include <cstring>
#include <stdexcept>
#endif

#include "multi.h"
#include "player.h"
#include "utils/language.h"
#include "utils/stubs.h"

namespace devilution::net {

int loopback::create(std::string /*addrstr*/)
{
	IsLoopback = true;
	return plr_single;
}

int loopback::join(std::string /*addrstr*/)
{
	ABORT();
}

bool loopback::SNetReceiveMessage(uint8_t *sender, void **data, size_t *size)
{
	if (message_queue.empty())
		return false;
	message_last = message_queue.front();
	message_queue.pop_front();
	*sender = plr_single;
	*size = message_last.size();
	*data = message_last.data();
	return true;
}

bool loopback::SNetSendMessage(uint8_t dest, void *data, size_t size)
{
	if (dest == plr_single) {
		auto *rawMessage = reinterpret_cast<unsigned char *>(data);
		buffer_t message(rawMessage, rawMessage + size);
		message_queue.push_back(std::move(message));
	}
	return true;
}

bool loopback::SNetReceiveTurns(char **data, size_t *size, uint32_t * /*status*/)
{
	for (size_t i = 0; i < Players.size(); ++i) {
		size[i] = 0;
		data[i] = nullptr;
	}
	return true;
}

bool loopback::SNetSendTurn(char * /*data*/, size_t /*size*/)
{
	return true;
}

void loopback::SNetGetProviderCaps(struct _SNETCAPS *caps)
{
	caps->size = 0;                  // engine writes only ?!?
	caps->flags = 0;                 // unused
	caps->maxmessagesize = 512;      // capped to 512; underflow if < 24
	caps->maxqueuesize = 0;          // unused
	caps->maxplayers = MAX_PLRS;     // capped to 4
	caps->bytessec = 1000000;        // ?
	caps->latencyms = 0;             // unused
	caps->defaultturnssec = 10;      // ?
	caps->defaultturnsintransit = 1; // maximum acceptable number
	                                 // of turns in queue?
}

bool loopback::SNetRegisterEventHandler(event_type /*evtype*/,
    SEVTHANDLER /*func*/)
{
	// not called in real singleplayer mode
	// not needed in pseudo multiplayer mode (?)
	return true;
}

bool loopback::SNetUnregisterEventHandler(event_type /*evtype*/)
{
	// not called in real singleplayer mode
	// not needed in pseudo multiplayer mode (?)
	return true;
}

bool loopback::SNetLeaveGame(int /*type*/)
{
	IsLoopback = false;
	return true;
}

bool loopback::SNetDropPlayer(int /*playerid*/, uint32_t /*flags*/)
{
	return true;
}

void loopback::setup_gameinfo(buffer_t info)
{
}

bool loopback::SNetGetOwnerTurnsWaiting(uint32_t *turns)
{
	*turns = 0;
	return true;
}

bool loopback::SNetGetTurnsInTransit(uint32_t *turns)
{
	*turns = 0;
	return true;
}

std::string loopback::make_default_gamename()
{
	return std::string(_("loopback"));
}

#ifdef DEVILUTIONX_LIBRETRO
namespace {
constexpr std::size_t LoopbackSnapshotLimit = 4 * 1024 * 1024;
constexpr std::size_t LoopbackMessageLimit = 65536;
constexpr std::size_t LoopbackQueueLimit = 4096;

std::uint32_t LoopbackChecksum(std::span<const std::byte> bytes)
{
	// The enclosing engine state also has a digest. This checksum catches
	// accidental corruption when testing or validating this section alone.
	std::uint32_t value = 2166136261U;
	for (const auto byte : bytes)
		value = (value ^ std::to_integer<std::uint8_t>(byte)) * 16777619U;
	return value;
}
void LoopbackPut32(std::vector<std::byte> &out, std::uint32_t value)
{
	for (unsigned i = 0; i < 4; ++i)
		out.push_back(std::byte(static_cast<std::uint8_t>(value >> (8 * i))));
}
void LoopbackPutMessage(std::vector<std::byte> &out, const buffer_t &message)
{
	if (message.size() > LoopbackMessageLimit || out.size() > LoopbackSnapshotLimit - 8 - message.size())
		throw std::runtime_error("The pending single-player command queue is too large to save.");
	LoopbackPut32(out, static_cast<std::uint32_t>(message.size()));
	for (const auto byte : message)
		out.push_back(std::byte(byte));
}
struct LoopbackState {
	std::uint8_t player;
	buffer_t last;
	std::deque<buffer_t> queue;
};
LoopbackState DecodeLoopback(std::span<const std::byte> bytes)
{
	if (bytes.size() < 24 || bytes.size() > LoopbackSnapshotLimit || std::memcmp(bytes.data(), "NDXLOOP1", 8) != 0
	    || bytes[8] != std::byte(1) || bytes[9] != std::byte(0) || bytes[10] != std::byte(0) || bytes[11] != std::byte(0))
		throw std::runtime_error("Invalid single-player command queue state.");
	std::size_t cursor = 12;
	const auto read32 = [&]() {
		if (cursor > bytes.size() || bytes.size() - cursor < 4)
			throw std::runtime_error("Truncated single-player command queue state.");
		std::uint32_t result = 0;
		for (unsigned i = 0; i < 4; ++i)
			result |= std::uint32_t(std::to_integer<std::uint8_t>(bytes[cursor++])) << (8 * i);
		return result;
	};
	const auto count = read32();
	if (count > LoopbackQueueLimit)
		throw std::runtime_error("Too many pending single-player commands in state.");
	const auto readMessage = [&]() {
		const auto size = read32();
		if (size > LoopbackMessageLimit || cursor > bytes.size() - 4 || size > bytes.size() - 4 - cursor)
			throw std::runtime_error("Invalid single-player command size in state.");
		buffer_t result(size);
		if (size != 0)
			std::memcpy(result.data(), bytes.data() + cursor, size);
		cursor += size;
		return result;
	};
	LoopbackState result;
	result.player = std::to_integer<std::uint8_t>(bytes[9]);
	result.last = readMessage();
	for (std::uint32_t i = 0; i < count; ++i)
		result.queue.push_back(readMessage());
	if (cursor != bytes.size() - 4)
		throw std::runtime_error("Trailing data in single-player command queue state.");
	if (read32() != LoopbackChecksum(bytes.first(bytes.size() - 4)))
		throw std::runtime_error("Single-player command queue checksum mismatch.");
	return result;
}
} // namespace

std::vector<std::byte> loopback::CaptureSnapshot() const
{
	if (message_queue.size() > LoopbackQueueLimit || plr_single != 0)
		throw std::runtime_error("Invalid single-player command queue.");
	std::vector<std::byte> bytes(12);
	std::memcpy(bytes.data(), "NDXLOOP1", 8);
	bytes[8] = std::byte(1);
	bytes[9] = std::byte(plr_single);
	LoopbackPut32(bytes, static_cast<std::uint32_t>(message_queue.size()));
	LoopbackPutMessage(bytes, message_last);
	for (const auto &message : message_queue)
		LoopbackPutMessage(bytes, message);
	LoopbackPut32(bytes, LoopbackChecksum(bytes));
	return bytes;
}

void loopback::ValidateSnapshot(std::span<const std::byte> bytes)
{
	DecodeLoopback(bytes);
}

void loopback::RestoreSnapshot(std::span<const std::byte> bytes)
{
	auto state = DecodeLoopback(bytes); // no mutation until every field validated
	message_queue = std::move(state.queue);
	message_last = std::move(state.last);
	plr_single = state.player;
	IsLoopback = true;
}
#endif

} // namespace devilution::net
