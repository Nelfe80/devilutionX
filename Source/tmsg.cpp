/**
 * @file tmsg.cpp
 *
 * Implementation of functionality transmitting chat messages.
 */
#include <list>

#include <cstdint>

#include "diablo.h"
#include "tmsg.h"

namespace devilution {

namespace {

struct TMsg {
	uint32_t time;
	std::unique_ptr<std::byte[]> body;
	uint8_t len;

	TMsg(uint32_t time, const std::byte *data, uint8_t len)
	    : time(time)
	    , body(new std::byte[len])
	    , len(len)
	{
		memcpy(body.get(), data, len);
	}
};

std::list<TMsg> TimedMsgList;

} // namespace

uint8_t tmsg_get(std::unique_ptr<std::byte[]> *msg)
{
	if (TimedMsgList.empty())
		return 0;

	TMsg &head = TimedMsgList.front();
	if ((int)(head.time - SDL_GetTicks()) >= 0)
		return 0;

	uint8_t len = head.len;
	*msg = std::move(head.body);
	TimedMsgList.pop_front();
	return len;
}

void tmsg_add(const std::byte *msg, uint8_t len)
{
	uint32_t time = SDL_GetTicks() + gnTickDelay * 10;
	TimedMsgList.emplace_back(time, msg, len);
}

#ifdef DEVILUTIONX_LIBRETRO
std::vector<TimedMessageSnapshot> CaptureTimedMessages()
{
	std::vector<TimedMessageSnapshot> result;
	result.reserve(TimedMsgList.size());
	const uint32_t now = SDL_GetTicks();
	for (const auto &message : TimedMsgList)
		result.push_back({ static_cast<int32_t>(message.time - now), std::vector<std::byte>(message.body.get(), message.body.get() + message.len) });
	return result;
}
void RestoreTimedMessages(const std::vector<TimedMessageSnapshot> &messages)
{
	std::list<TMsg> replacement;
	const uint32_t now = SDL_GetTicks();
	for (const auto &message : messages)
		replacement.emplace_back(now + static_cast<uint32_t>(message.delay), message.data.data(), static_cast<uint8_t>(message.data.size()));
	TimedMsgList.swap(replacement);
}

bool tmsg_checkpoint_idle()
{
	return TimedMsgList.empty();
}
#endif

void tmsg_start()
{
	assert(TimedMsgList.empty());
}

void tmsg_cleanup()
{
	TimedMsgList.clear();
}

} // namespace devilution
