/**
 * @file tmsg.h
 *
 * Interface of functionality transmitting chat messages.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#ifdef DEVILUTIONX_LIBRETRO
#include <vector>
#endif

namespace devilution {

uint8_t tmsg_get(std::unique_ptr<std::byte[]> *msg);
void tmsg_add(const std::byte *msg, uint8_t bLen);
void tmsg_start();
void tmsg_cleanup();
#ifdef DEVILUTIONX_LIBRETRO
bool tmsg_checkpoint_idle();
struct TimedMessageSnapshot {
	int32_t delay;
	std::vector<std::byte> data;
};
std::vector<TimedMessageSnapshot> CaptureTimedMessages();
void RestoreTimedMessages(const std::vector<TimedMessageSnapshot> &messages);
#endif

} // namespace devilution
