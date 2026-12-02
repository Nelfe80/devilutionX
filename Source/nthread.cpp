/**
 * @file nthread.cpp
 *
 * Implementation of functions for managing game ticks.
 */
#include "nthread.h"

#include <cstdint>
#include <mutex>
#ifdef DEVILUTIONX_LIBRETRO
#include "platform/libretro/retro_frontend.h"
#include <atomic>
#include <exception>
#include <stdexcept>
#endif

#include <fmt/core.h>

#include "diablo.h"
#include "engine/demomode.h"
#include "gmenu.h"
#include "storm/storm_net.hpp"
#include "utils/sdl_mutex.h"
#include "utils/sdl_thread.h"
#include "utils/str_cat.hpp"

namespace devilution {

uint8_t sgbNetUpdateRate;
size_t gdwMsgLenTbl[MAX_PLRS];
uint32_t gdwTurnsInTransit;
uintptr_t glpMsgTbl[MAX_PLRS];
uint32_t gdwLargestMsgSize;
uint32_t gdwNormalMsgSize;
int last_tick;
uint8_t ProgressToNextGameTick = 0;

namespace {

SdlMutex MemCrit;
#ifdef DEVILUTIONX_LIBRETRO
std::atomic<bool> nthread_should_run { false };
#else
bool nthread_should_run;
#endif
int8_t sgbSyncCountdown;
uint32_t turn_upper_bit;
bool sgbTicsOutOfSync;
int8_t sgbPacketCountdown;
bool sgbThreadIsRunning;
SdlThread Thread;

void NthreadHandlerImpl()
{
	if (!nthread_should_run)
		return;

	while (true) {
		// Unwind safely if a core shutdown interrupts a provider operation.
		std::unique_lock<SdlMutex> lock(MemCrit);
		if (!nthread_should_run)
			break;
#ifdef DEVILUTIONX_LIBRETRO
		if (RetroCoreIsUnloading())
			break;
#endif
		nthread_send_and_recv_turn(0, 0);
		int delta = gnTickDelay;
		if (nthread_recv_turns())
			delta = last_tick - SDL_GetTicks();
		lock.unlock();
		if (delta > 0)
			SDL_Delay(delta);
		if (!nthread_should_run)
			return;
	}
}

void NthreadHandler()
{
#ifdef DEVILUTIONX_LIBRETRO
	try {
		NthreadHandlerImpl();
	} catch (const RetroCoreShutdown &) {
		// RetroCoreExit/Fatal already signalled the engine worker. Do not let
		// a C++ exception cross SDL's thread entry point or clean up here.
		nthread_should_run = false;
	} catch (const std::exception &error) {
		nthread_should_run = false;
		try {
			RetroCoreFatal(error.what());
		} catch (const RetroCoreShutdown &) {
		}
	} catch (...) {
		nthread_should_run = false;
		try {
			RetroCoreFatal("The Diablo network worker stopped unexpectedly.");
		} catch (const RetroCoreShutdown &) {
		}
	}
#else
	NthreadHandlerImpl();
#endif
}

} // namespace

void nthread_terminate_game(const char *pszFcn)
{
#ifdef DEVILUTIONX_LIBRETRO
	// The frontend closes the transport to unblock joins during unload.
	// A failed turn operation in that window is expected, not a fatal error.
	if (RetroCoreIsUnloading()) {
		nthread_should_run = false;
		return;
	}
#endif
	app_fatal(pszFcn);
	gbGameDestroyed = true;
}

uint32_t nthread_send_and_recv_turn(uint32_t curTurn, int turnDelta)
{
#ifdef DEVILUTIONX_LIBRETRO
	if (RetroCoreIsUnloading())
		return curTurn;
#endif
	uint32_t curTurnsInTransit;
	if (!SNetGetTurnsInTransit(&curTurnsInTransit)) {
		nthread_terminate_game("SNetGetTurnsInTransit");
		return 0;
	}
	while (curTurnsInTransit++ < gdwTurnsInTransit) {
#ifdef DEVILUTIONX_LIBRETRO
		if (RetroCoreIsUnloading())
			return curTurn;
#endif
		uint32_t turnTmp = turn_upper_bit | (curTurn & 0x7FFFFFFF);
		turn_upper_bit = 0;
		uint32_t turn = turnTmp;

		if (!SNetSendTurn((char *)&turn, sizeof(turn))) {
			nthread_terminate_game("SNetSendTurn");
			return 0;
		}

		curTurn += turnDelta;
		if (curTurn >= 0x7FFFFFFF)
			curTurn &= 0xFFFF;
	}
	return curTurn;
}

bool nthread_recv_turns(bool *pfSendAsync)
{
	if (pfSendAsync != nullptr)
		*pfSendAsync = false;
#ifdef DEVILUTIONX_LIBRETRO
	if (RetroCoreIsUnloading())
		return false;
#endif
	sgbPacketCountdown--;
	if (sgbPacketCountdown > 0) {
		last_tick += gnTickDelay;
		return true;
	}
	sgbSyncCountdown--;
	sgbPacketCountdown = sgbNetUpdateRate;
	if (sgbSyncCountdown != 0) {
		if (pfSendAsync != nullptr)
			*pfSendAsync = true;
		last_tick += gnTickDelay;
		return true;
	}
	if (!SNetReceiveTurns(MAX_PLRS, (char **)glpMsgTbl, gdwMsgLenTbl, &player_state[0])) {
		sgbTicsOutOfSync = false;
		sgbSyncCountdown = 1;
		sgbPacketCountdown = 1;
		return false;
	}
	if (!sgbTicsOutOfSync) {
		sgbTicsOutOfSync = true;
		last_tick = SDL_GetTicks();
	}
	sgbSyncCountdown = 4;
	multi_msg_countdown();
	if (pfSendAsync != nullptr)
		*pfSendAsync = true;
	last_tick += gnTickDelay;
	return true;
}

void nthread_set_turn_upper_bit()
{
	turn_upper_bit = 0x80000000;
}

void nthread_start(bool setTurnUpperBit)
{
	last_tick = SDL_GetTicks();
	sgbPacketCountdown = 1;
	sgbSyncCountdown = 1;
	sgbTicsOutOfSync = true;
	if (setTurnUpperBit)
		nthread_set_turn_upper_bit();
	else
		turn_upper_bit = 0;
	_SNETCAPS caps;
	caps.size = 36;
	SNetGetProviderCaps(&caps);
	gdwTurnsInTransit = caps.defaultturnsintransit;
	if (gdwTurnsInTransit == 0)
		gdwTurnsInTransit = 1;
	if (caps.defaultturnssec <= 20 && caps.defaultturnssec != 0)
		sgbNetUpdateRate = 20 / caps.defaultturnssec;
	else
		sgbNetUpdateRate = 1;
	uint32_t largestMsgSize = 512;
	if (caps.maxmessagesize < 0x200)
		largestMsgSize = caps.maxmessagesize;
	gdwLargestMsgSize = largestMsgSize;
	gdwNormalMsgSize = caps.bytessec * sgbNetUpdateRate / 20;
	gdwNormalMsgSize *= 3;
	gdwNormalMsgSize >>= 2;
	if (caps.maxplayers > MAX_PLRS)
		caps.maxplayers = MAX_PLRS;
	gdwNormalMsgSize /= caps.maxplayers;
	while (gdwNormalMsgSize < 0x80) {
		gdwNormalMsgSize *= 2;
		sgbNetUpdateRate *= 2;
	}
	if (gdwNormalMsgSize > largestMsgSize)
		gdwNormalMsgSize = largestMsgSize;
	if (gbIsMultiplayer) {
		sgbThreadIsRunning = false;
		MemCrit.lock();
		nthread_should_run = true;
		Thread = SdlThread { NthreadHandler };
	}
}

void nthread_cleanup()
{
	nthread_should_run = false;
	if (Thread.joinable() && Thread.get_id() != this_sdl_thread::get_id()) {
		if (!sgbThreadIsRunning)
			MemCrit.unlock();
		Thread.join();
	}
	// The worker reads these fields while exchanging turns. Reset them only
	// after joining it, including an unload during a level transition.
	gdwTurnsInTransit = 0;
	gdwNormalMsgSize = 0;
	gdwLargestMsgSize = 0;
}

void nthread_ignore_mutex(bool bStart)
{
	if (!Thread.joinable())
		return;

	if (bStart)
		MemCrit.unlock();
	else
		MemCrit.lock();
	sgbThreadIsRunning = bStart;
}

bool nthread_has_500ms_passed(bool *drawGame /*= nullptr*/)
{
	int currentTickCount = SDL_GetTicks();
	int ticksElapsed = currentTickCount - last_tick;
	// Check if we missed multiple game ticks (> 10)
	if (ticksElapsed > gnTickDelay * 10) {
		bool resetLastTick = true;
		if (gbIsMultiplayer) {
			for (size_t i = 0; i < Players.size(); i++) {
				if ((player_state[i] & PS_CONNECTED) != 0 && i != MyPlayerId) {
					// Reset last tick is not allowed when other players are connected, cause the elapsed time is needed to sync the game ticks between the clients
					resetLastTick = false;
					break;
				}
			}
		}
		if (resetLastTick) {
			// Reset last tick to avoid catching up with all missed game ticks (game speed is dramatically increased for a short time)
			last_tick = currentTickCount;
			ticksElapsed = 0;
		}
	}
	if (drawGame != nullptr) {
		// Check if we missed a game tick.
		// This can happen when we run a low-end device that can't render fast enough (typically 20fps).
		// If this happens, try to speed-up the game by skipping the rendering.
		// This avoids desyncs and hourglasses when running multiplayer and slowdowns in singleplayer.
		*drawGame = ticksElapsed <= gnTickDelay;
	}
	return ticksElapsed >= 0;
}

void nthread_UpdateProgressToNextGameTick()
{
#ifdef DEVILUTIONX_LIBRETRO
	// Passive frames already carry the source's interpolation position. The
	// viewer's wall clock must not advance animation beyond that recorded frame.
	if (RetroCoreReadOnly()) return;
#endif
	if (!gbRunGame || PauseMode != 0 || (!gbIsMultiplayer && gmenu_is_active()) || !gbProcessPlayers || demo::IsRunning()) // if game is not running or paused there is no next gametick in the near future
		return;
	int currentTickCount = SDL_GetTicks();
	int ticksMissing = last_tick - currentTickCount;
	if (ticksMissing <= 0) {
		ProgressToNextGameTick = AnimationInfo::baseValueFraction; // game tick is due
		return;
	}
	int ticksAdvanced = gnTickDelay - ticksMissing;
	int32_t fraction = ticksAdvanced * AnimationInfo::baseValueFraction / gnTickDelay;
	fraction = std::clamp<int32_t>(fraction, 0, AnimationInfo::baseValueFraction);
	ProgressToNextGameTick = static_cast<uint8_t>(fraction);
}

#ifdef DEVILUTIONX_LIBRETRO
NthreadSnapshot CaptureNthreadSnapshot()
{
	NthreadSnapshot state {};
	state.updateRate = sgbNetUpdateRate;
	state.turnsInTransit = gdwTurnsInTransit;
	state.largestMessage = gdwLargestMsgSize;
	state.normalMessage = gdwNormalMsgSize;
	state.tickDelay = static_cast<int32_t>(static_cast<uint32_t>(last_tick) - SDL_GetTicks());
	state.syncCountdown = sgbSyncCountdown;
	state.packetCountdown = sgbPacketCountdown;
	state.upperTurn = turn_upper_bit;
	state.inSync = sgbTicsOutOfSync;
	for (unsigned slot = 0; slot < Players.size(); ++slot) {
		if (gdwMsgLenTbl[slot] == 0) continue;
		if (gdwMsgLenTbl[slot] > 65536 || glpMsgTbl[slot] == 0) throw std::runtime_error("Invalid turn message in snapshot.");
		const auto *bytes = reinterpret_cast<const std::byte *>(glpMsgTbl[slot]);
		state.messages[slot].assign(bytes, bytes + gdwMsgLenTbl[slot]);
	}
	return state;
}
void RestoreNthreadSnapshot(const NthreadSnapshot &state)
{
	// Thread handles/mutex ownership belong to the frontend barrier and are not
	// snapshot data. Only the single-player turn scheduler is restored here.
	assert(!gbIsMultiplayer);
	static std::array<std::vector<std::byte>, MAX_PLRS> messageStorage;
	messageStorage = state.messages;
	for (unsigned slot = 0; slot < MAX_PLRS; ++slot) {
		gdwMsgLenTbl[slot] = messageStorage[slot].size();
		glpMsgTbl[slot] = messageStorage[slot].empty() ? 0 : reinterpret_cast<uintptr_t>(messageStorage[slot].data());
	}
	sgbNetUpdateRate = state.updateRate;
	gdwTurnsInTransit = state.turnsInTransit;
	gdwLargestMsgSize = state.largestMessage;
	gdwNormalMsgSize = state.normalMessage;
	last_tick = static_cast<int>(SDL_GetTicks() + static_cast<uint32_t>(state.tickDelay));
	sgbSyncCountdown = state.syncCountdown;
	sgbPacketCountdown = state.packetCountdown;
	turn_upper_bit = state.upperTurn;
	sgbTicsOutOfSync = state.inSync;
}
#endif

} // namespace devilution
