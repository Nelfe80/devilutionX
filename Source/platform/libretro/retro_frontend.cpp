// NelfePlay libretro adaptation. Modified from upstream DevilutionX.
// See docs/NELFEPLAY.md and LICENSE.md.
#include "platform/libretro/retro_frontend.h"
#include "platform/libretro/libretro.h"
#include "platform/libretro/retro_checkpoint.h"
#include "platform/libretro/retro_content.h"
#include "platform/libretro/retro_haven.h"
#include "platform/libretro/retro_keytext.h"
#include "platform/libretro/retro_party.h"
#include "platform/libretro/retro_perf.h"
#include "platform/libretro/retro_runtime.h"
#include "platform/libretro/nelfe_environment_bridge.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <SDL.h>

#include "controls/input.h"
#include "diablo.h"
#include "dvlnet/retro_netpacket.h"
#include "platform/libretro/nelfeplay_netplay_live.h"
#include "platform/libretro/retro_live_group.h"
#include "init.h"
#include "missiles.h"
#include "monster.h"
#include "options.h"
#include "player.h"
#include "qol/stash.h"
#include "quests.h"
#include "stores.h"
#include "utils/display.h"
#include "utils/paths.h"

namespace {
using namespace devilution;
constexpr unsigned Width = 640;
constexpr unsigned Height = 480;
constexpr size_t AudioFrames = 735;
constexpr size_t MemorySize = 512;
retro_environment_t Environment = nullptr;
retro_video_refresh_t Video = nullptr;
retro_audio_sample_t Audio = nullptr;
retro_audio_sample_batch_t AudioBatch = nullptr;
retro_input_poll_t InputPoll = nullptr;
retro_input_state_t InputState = nullptr;
retro_log_printf_t Logger = nullptr;
retro_netpacket_poll_receive_t NetworkReceivePoll = nullptr;
NelfeEnvironmentBridge EnvironmentProbe;

struct InputSnapshot {
	std::array<bool, 16> buttons {};
	std::array<int16_t, 4> axes {};
};

std::mutex StateMutex;
std::condition_variable FrameCondition;
std::thread EngineThread;
std::atomic<bool> Stopping { false };
std::atomic<int> ExitStatus { 0 };
std::atomic<bool> Unloading { false };
bool EngineDone = false;
bool Loaded = false;
bool EverStarted = false;
bool FrameRequested = false;
bool ShutdownReported = false;
bool NetplayEnabled = true;
bool Hellfire = false;
bool Haven = false;
bool Spawn = false;
uint64_t FrameSequence = 0;
uint64_t DeliveredSequence = 0;
InputSnapshot PendingInput;
std::deque<SDL_Event> KeyboardEvents;
std::deque<std::pair<retro_log_level, std::string>> Logs;
std::string FatalMessage;
std::string CheckpointOption = "none";
std::deque<std::string> Notifications;
std::vector<uint32_t> PendingVideo(Width *Height);
std::vector<uint32_t> OutputVideo(Width *Height);
std::array<uint8_t, MemorySize> PendingMemory {};
std::array<uint8_t, MemorySize> OutputMemory {};
std::string DataPath;
std::string SavePath;
std::string AssetPath;
SDL_Joystick *VirtualJoystick = nullptr;
bool QuitEventSent = false;

void QueueLog(retro_log_level level, std::string message)
{
	const std::lock_guard<std::mutex> lock(StateMutex);
	if (Logs.size() < 128)
		Logs.emplace_back(level, std::move(message));
}

void FlushLogs()
{
	std::deque<std::pair<retro_log_level, std::string>> messages;
	{
		const std::lock_guard<std::mutex> lock(StateMutex);
		messages.swap(Logs);
	}
	if (Logger != nullptr) {
		for (const auto &message : messages)
			Logger(message.first, "[DevilutionX NelfePlay] %s\n", message.second.c_str());
	}
}

void DisplayMessage(const char *text)
{
	if (Environment != nullptr) {
		retro_message message { text, 360 };
		Environment(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
	}
	if (Logger != nullptr)
		Logger(RETRO_LOG_WARN, "[DevilutionX NelfePlay] %s\n", text);
}

std::string Option(const char *key, const char *fallback)
{
	retro_variable variable { key, nullptr };
	if (Environment != nullptr && Environment(RETRO_ENVIRONMENT_GET_VARIABLE, &variable) && variable.value != nullptr)
		return variable.value;
	return fallback;
}

SDL_Keycode KeyToSdl(unsigned key)
{
	if (key < 127)
		return static_cast<SDL_Keycode>(key);
	switch (key) {
	case RETROK_UP: return SDLK_UP;
	case RETROK_DOWN: return SDLK_DOWN;
	case RETROK_LEFT: return SDLK_LEFT;
	case RETROK_RIGHT: return SDLK_RIGHT;
	case RETROK_HOME: return SDLK_HOME;
	case RETROK_END: return SDLK_END;
	case RETROK_PAGEUP: return SDLK_PAGEUP;
	case RETROK_PAGEDOWN: return SDLK_PAGEDOWN;
	case RETROK_LSHIFT: return SDLK_LSHIFT;
	case RETROK_RSHIFT: return SDLK_RSHIFT;
	case RETROK_LCTRL: return SDLK_LCTRL;
	case RETROK_RCTRL: return SDLK_RCTRL;
	case RETROK_LALT: return SDLK_LALT;
	case RETROK_RALT: return SDLK_RALT;
	default:
		if (key >= RETROK_F1 && key <= RETROK_F12)
			return SDLK_F1 + static_cast<int>(key - RETROK_F1);
		return SDLK_UNKNOWN;
	}
}

void RETRO_CALLCONV Keyboard(bool down, unsigned key, uint32_t character, uint16_t modifiers)
{
	SDL_Event event {};
	event.type = down ? SDL_KEYDOWN : SDL_KEYUP;
	event.key.state = down ? SDL_PRESSED : SDL_RELEASED;
	event.key.keysym.sym = KeyToSdl(key);
	event.key.keysym.mod = ((modifiers & RETROKMOD_SHIFT) ? KMOD_SHIFT : 0)
	    | ((modifiers & RETROKMOD_CTRL) ? KMOD_CTRL : 0)
	    | ((modifiers & RETROKMOD_ALT) ? KMOD_ALT : 0);
	const std::lock_guard<std::mutex> lock(StateMutex);
	if (KeyboardEvents.size() >= 64)
		return;
	KeyboardEvents.push_back(event);
	// RetroArch on Windows sends the key code without its character (its WM_CHAR never reaches the core): the
	// character is found again from the key and the layout of the player (NelfePlay, 10/12, chat of the haven).
	if (down && character == 0)
		character = RetroKeyCharacter(key, modifiers);
	// RetroArch supplies Unicode code points separately from physical keys.
	if (down && character >= 32 && character <= 0x10FFFF && !(character >= 0xD800 && character <= 0xDFFF)) {
		SDL_Event text {};
		text.type = SDL_TEXTINPUT;
		char *p = text.text.text;
		if (character < 0x80) {
			*p++ = static_cast<char>(character);
		} else if (character < 0x800) {
			*p++ = static_cast<char>(0xC0 | (character >> 6));
			*p++ = static_cast<char>(0x80 | (character & 0x3F));
		} else if (character < 0x10000) {
			*p++ = static_cast<char>(0xE0 | (character >> 12));
			*p++ = static_cast<char>(0x80 | ((character >> 6) & 0x3F));
			*p++ = static_cast<char>(0x80 | (character & 0x3F));
		} else {
			*p++ = static_cast<char>(0xF0 | (character >> 18));
			*p++ = static_cast<char>(0x80 | ((character >> 12) & 0x3F));
			*p++ = static_cast<char>(0x80 | ((character >> 6) & 0x3F));
			*p++ = static_cast<char>(0x80 | (character & 0x3F));
		}
		*p = '\0';
		KeyboardEvents.push_back(text);
	}
}

// The mouse of the player (NelfePlay, 10/12: the bubble of the haven chat and its lists are clicked; RetroArch gave the
// core no mouse at all). Absolute position from RETRO_DEVICE_POINTER (-0x7FFF..0x7FFF over the picture, -0x8000 off it),
// buttons from RETRO_DEVICE_MOUSE; an SDL event only when something changes, so a pad player is never disturbed.
void PushMouseEvent(SDL_Event event)
{
	const std::lock_guard<std::mutex> lock(StateMutex);
	if (KeyboardEvents.size() < 64) KeyboardEvents.push_back(event);
}

// NelfePlay (1249h, 12/12, capture 217 du user : une main grise par terre au pied de l'escalier) : le curseur du jeu ne
// se montre que si la souris a vraiment servi (un deplacement, un clic) depuis la derniere entree de la manette. Une
// touche du clavier (saisie du chat du havre, touche d'un panneau d'arcade) passe le jeu en mode clavier et souris, qui
// dessinait le curseur a la derniere position connue de la souris, immobile, comme un objet pose au sol.
std::atomic<uint64_t> InputUseCounter { 0 };
std::atomic<uint64_t> MouseUse { 0 };
std::atomic<uint64_t> PadUse { 0 };

void PollMouse()
{
	static int lastX = -1, lastY = -1;
	static bool lastLeft = false, lastRight = false;
	const int16_t px = InputState(0, RETRO_DEVICE_POINTER, 0, RETRO_DEVICE_ID_POINTER_X);
	const int16_t py = InputState(0, RETRO_DEVICE_POINTER, 0, RETRO_DEVICE_ID_POINTER_Y);
	const bool left = InputState(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_LEFT) != 0;
	const bool right = InputState(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_RIGHT) != 0;
	const bool inside = px != -0x8000 && py != -0x8000 && !(px == 0 && py == 0 && lastX < 0);
	if (inside) {
		const int x = std::clamp((static_cast<int>(px) + 0x7FFF) * static_cast<int>(Width) / 0xFFFE, 0, static_cast<int>(Width) - 1);
		const int y = std::clamp((static_cast<int>(py) + 0x7FFF) * static_cast<int>(Height) / 0xFFFE, 0, static_cast<int>(Height) - 1);
		if (x != lastX || y != lastY) {
			SDL_Event motion {};
			motion.type = SDL_MOUSEMOTION;
			motion.motion.x = x;
			motion.motion.y = y;
			motion.motion.xrel = lastX < 0 ? 0 : x - lastX;
			motion.motion.yrel = lastY < 0 ? 0 : y - lastY;
			if (lastX >= 0) MouseUse = ++InputUseCounter; // la premiere position lue n'est pas un deplacement
			PushMouseEvent(motion);
			lastX = x;
			lastY = y;
		}
	}
	if (lastX < 0) return; // no position yet: no click either
	const std::pair<bool, uint8_t> buttons[] = { { left, SDL_BUTTON_LEFT }, { right, SDL_BUTTON_RIGHT } };
	bool *const last[] = { &lastLeft, &lastRight };
	for (int i = 0; i < 2; i++) {
		if (buttons[i].first == *last[i]) continue;
		*last[i] = buttons[i].first;
		if (buttons[i].first) MouseUse = ++InputUseCounter;
		SDL_Event click {};
		click.type = buttons[i].first ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
		click.button.button = buttons[i].second;
		click.button.state = buttons[i].first ? SDL_PRESSED : SDL_RELEASED;
		click.button.clicks = 1;
		click.button.x = lastX;
		click.button.y = lastY;
		PushMouseEvent(click);
	}
}

void RETRO_CALLCONV NetStart(uint16_t client, retro_netpacket_send_t send, retro_netpacket_poll_receive_t receive)
{
	NetworkReceivePoll = receive;
	net::RetroNetStart(client, send);
}

void RETRO_CALLCONV NetStop()
{
	NetworkReceivePoll = nullptr;
	net::RetroNetStop();
}

void PollNetwork()
{
	net::RetroNetPump();
	// The receive callback may call NetStop and invalidate itself.
	const auto receive = NetworkReceivePoll;
	if (receive != nullptr)
		receive();
}

void Put16(std::array<uint8_t, MemorySize> &memory, size_t offset, uint16_t value)
{
	memory[offset] = static_cast<uint8_t>(value);
	memory[offset + 1] = static_cast<uint8_t>(value >> 8);
}
void Put32(std::array<uint8_t, MemorySize> &memory, size_t offset, uint32_t value)
{
	Put16(memory, offset, static_cast<uint16_t>(value));
	Put16(memory, offset + 2, static_cast<uint16_t>(value >> 16));
}

void FingerprintValue(uint32_t &hash, uint32_t value)
{
	for (unsigned i = 0; i < 4; ++i) {
		hash ^= static_cast<uint8_t>(value >> (8 * i));
		hash *= 16777619;
	}
}
void FingerprintItem(uint32_t &hash, const Item &item)
{
	FingerprintValue(hash, item.isEmpty() ? 0 : 1);
	if (item.isEmpty()) return;
	for (uint32_t value : { item._iSeed, uint32_t(item._iCreateInfo), uint32_t(item.IDidx), uint32_t(item._itype),
	         uint32_t(item._iCharges), uint32_t(item._iMaxCharges), uint32_t(item._iDurability), uint32_t(item._iMaxDur),
	         uint32_t(item._ivalue), uint32_t(item._iIdentified), uint32_t(item._iMagical) })
		FingerprintValue(hash, value);
}

void SnapshotCampaign(std::array<uint8_t, MemorySize> &result)
{
	if (!gbRunGame || MyPlayer == nullptr) return;
	uint32_t inventory = 2166136261U;
	for (const auto &item : MyPlayer->InvBody)
		FingerprintItem(inventory, item);
	for (int i = 0; i < MyPlayer->_pNumInv; ++i)
		FingerprintItem(inventory, MyPlayer->InvList[i]);
	for (const auto &item : MyPlayer->SpdList)
		FingerprintItem(inventory, item);
	FingerprintValue(inventory, MyPlayer->_pNumInv);
	for (int8_t cell : MyPlayer->InvGrid)
		FingerprintValue(inventory, static_cast<uint8_t>(cell));
	FingerprintItem(inventory, MyPlayer->HoldItem);
	Put32(result, 300, inventory);
	Put32(result, 304, ActiveItemCount);
	std::vector<std::array<uint32_t, 4>> ground;
	for (unsigned i = 0; i < ActiveItemCount; ++i) {
		const auto &item = Items[ActiveItems[i]];
		uint32_t itemHash = 2166136261U;
		FingerprintItem(itemHash, item);
		ground.push_back({ item._iSeed, uint32_t(item.position.x), uint32_t(item.position.y), itemHash });
	}
	std::sort(ground.begin(), ground.end());
	uint32_t groundHash = 2166136261U;
	for (const auto &item : ground)
		for (uint32_t value : item)
			FingerprintValue(groundHash, value);
	Put32(result, 308, groundHash);
	Put32(result, 312, MyPlayer->_pGold);
	Put32(result, 316, Stash.gold);
	Put32(result, 320, static_cast<uint32_t>(Stash.stashList.size()));
	uint32_t stash = 2166136261U;
	for (const auto &item : Stash.stashList)
		FingerprintItem(stash, item);
	for (const auto &page : Stash.stashGrids) {
		FingerprintValue(stash, page.first);
		for (const auto &row : page.second)
			for (uint16_t cell : row)
				FingerprintValue(stash, cell);
	}
	Put32(result, 324, stash);
	uint32_t vendors = 2166136261U;
	for (const auto &item : smithitem)
		FingerprintItem(vendors, item);
	for (const auto &item : healitem)
		FingerprintItem(vendors, item);
	for (const auto &item : witchitem)
		FingerprintItem(vendors, item);
	for (const auto &item : premiumitems)
		FingerprintItem(vendors, item);
	FingerprintItem(vendors, boyitem);
	FingerprintValue(vendors, numpremium);
	FingerprintValue(vendors, premiumlevel);
	FingerprintValue(vendors, boylevel);
	Put32(result, 328, vendors);
	Put32(result, 332, MyPlayer->_pExperience);
	uint32_t quests = 2166136261U;
	for (const auto &quest : Quests) {
		FingerprintValue(quests, quest._qactive);
		FingerprintValue(quests, quest._qvar1);
		FingerprintValue(quests, quest._qvar2);
		FingerprintValue(quests, quest._qlog);
		FingerprintValue(quests, quest._qmsg);
	}
	Put32(result, 336, quests);
}

std::array<uint8_t, MemorySize> SnapshotMemory()
{
	std::array<uint8_t, MemorySize> result {};
	std::memcpy(result.data(), "NPDX", 4);
	Put16(result, 4, 3);
	Put16(result, 6, MemorySize);
	Put32(result, 8, (gbRunGame ? 1U : 0U) | (gbIsMultiplayer ? 2U : 0U) | (net::RetroNetIsActive() ? 4U : 0U) | (gbIsHellfire ? 8U : 0U));
	Put32(result, 12, MyPlayerId);
	uint32_t active = 0;
	for (size_t i = 0; i < std::min<size_t>(4, Players.size()); ++i) {
		const auto &player = Players[i];
		const size_t offset = 32 + i * 56;
		std::memcpy(result.data() + offset, player._pName, std::min<size_t>(31, sizeof(player._pName)));
		result[offset + 32] = player.plractive;
		result[offset + 33] = player.getCharacterLevel();
		result[offset + 34] = player.plrlevel;
		result[offset + 35] = static_cast<uint8_t>(player._pClass);
		Put16(result, offset + 36, static_cast<uint16_t>(player.position.tile.x));
		Put16(result, offset + 38, static_cast<uint16_t>(player.position.tile.y));
		Put32(result, offset + 40, player._pHitPoints);
		Put32(result, offset + 44, player._pMaxHP);
		Put32(result, offset + 48, player._pMana);
		Put32(result, offset + 52, player._pMaxMana);
		if (player.plractive)
			active |= 1U << i;
	}
	Put32(result, 16, active);
	Put32(result, 24, RetroCheckpointStatus());
	Put32(result, 28, RetroCheckpointTick());
	const auto checkpointId = RetroCheckpointId();
	std::memcpy(result.data() + 256, checkpointId.data(), std::min<size_t>(32, checkpointId.size()));
	Put32(result, 292, RetroCheckpointGeneration());
	Put32(result, 296, sgdwGameLoops);
	SnapshotCampaign(result);
	Put32(result, 340, RetroRuntimeMode());
	Put32(result, 344, RetroRuntimeRecordingStatus());
	Put32(result, 348, RetroRuntimePlaybackStatus());
	Put32(result, 352, RetroRuntimeSnapshotCount());
	Put32(result, 356, RetroRuntimeSnapshotBytes());
	Put32(result, 360, RetroRuntimeStateGeneration());
	Put32(result, 388, RetroPartyPhase());
	Put32(result, 392, RetroPartyFlags());
	Put32(result, 396, RetroPartyBundleGeneration());
	Put32(result, 400, RetroPartyResumeKind());
	Put32(result, 404, RetroPartySaveCount());
	Put32(result, 408, RetroPartyLocalSeat());
	if (gbRunGame) {
		uint32_t living = 0, monsters = 2166136261U, missiles = 2166136261U;
		for (size_t i = 0; i < ActiveMonsterCount; ++i) {
			const auto &monster = Monsters[ActiveMonsters[i]];
			if (monster.hitPoints > 0) ++living;
			FingerprintValue(monsters, ActiveMonsters[i]);
			FingerprintValue(monsters, monster.position.tile.x);
			FingerprintValue(monsters, monster.position.tile.y);
			FingerprintValue(monsters, monster.hitPoints);
			FingerprintValue(monsters, static_cast<uint32_t>(monster.mode));
		}
		for (const auto &missile : Missiles) {
			FingerprintValue(missiles, static_cast<uint32_t>(missile._mitype));
			FingerprintValue(missiles, missile.position.tile.x);
			FingerprintValue(missiles, missile.position.tile.y);
			FingerprintValue(missiles, missile._midam);
			FingerprintValue(missiles, missile.lastCollisionTargetHash);
		}
		Put32(result, 364, ActiveMonsterCount);
		Put32(result, 368, living);
		Put32(result, 372, monsters);
		Put32(result, 376, Missiles.size());
		Put32(result, 380, missiles);
		Put32(result, 384, currlevel);
	}
	return result;
}

void RunEngine()
{
	try {
		// SDL is statically linked and hidden in this core. No environment variables
		// are changed, and RetroArch's SDL/window/audio state is never touched.
		SDL_SetHint(SDL_HINT_VIDEODRIVER, "dummy");
		SDL_SetHint(SDL_HINT_AUDIODRIVER, "dummy");
		SDL_SetHint(SDL_HINT_RENDER_DRIVER, "software");
		SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
		// RetroArch alone reads the borne's controllers. The private SDL only
		// sees the virtual RetroPad fed from retro_input_state.
		for (const char *hint : { "SDL_JOYSTICK_HIDAPI", "SDL_JOYSTICK_RAWINPUT", "SDL_XINPUT_ENABLED",
		         "SDL_JOYSTICK_WGI", "SDL_DIRECTINPUT_ENABLED", "SDL_JOYSTICK_MFI", "SDL_LINUX_JOYSTICK_CLASSIC" })
			SDL_SetHint(hint, "0");
		SDL_LogSetOutputFunction([](void *, int, SDL_LogPriority priority, const char *message) {
			QueueLog(priority >= SDL_LOG_PRIORITY_ERROR ? RETRO_LOG_ERROR : RETRO_LOG_INFO, message);
		},
		    nullptr);
		paths::SetBasePath(DataPath);
		// The haven keeps its native single player save apart (haven/native).
		paths::SetPrefPath(Haven ? RetroHavenNativePath() : SavePath);
		paths::SetConfigPath(SavePath);
		paths::SetAssetsPath(AssetPath);
		std::vector<std::string> arguments { "devilutionx-nelfeplay", "-n", Hellfire ? "--hellfire" : "--diablo" };
		if (Spawn)
			arguments.emplace_back("--spawn");
		std::vector<char *> argv;
		for (auto &arg : arguments)
			argv.push_back(arg.data());
		argv.push_back(nullptr);
		DiabloMain(static_cast<int>(arguments.size()), argv.data());
	} catch (const RetroCoreShutdown &exit) {
		if (exit.status != 0)
			QueueLog(RETRO_LOG_ERROR, "Engine stopped after a reported error.");
	} catch (const std::exception &error) {
		QueueLog(RETRO_LOG_ERROR, error.what());
	} catch (...) {
		QueueLog(RETRO_LOG_ERROR, "Unexpected engine exception.");
	}
	VirtualJoystick = nullptr; // private SDL was shut down by DiabloMain cleanup
	{
		const std::lock_guard<std::mutex> lock(StateMutex);
		EngineDone = true;
	}
	FrameCondition.notify_all();
}

void StopEngine()
{
	Unloading.store(true);
	Stopping.store(true);
	RetroRuntimeShutdown();
	NetStop();
	FrameCondition.notify_all();
	if (EngineThread.joinable())
		EngineThread.join();
	RetroHavenStopWriter(); // the haven's writer thread (me.json) ends before the DLL can be unloaded
	Loaded = false;
	FlushLogs();
}

// ---------------------------------------------------------------------------
// Lobby screens and banner (nelfeplay.7). RetroArch notifications are off in a
// NelfePlay launch (video_font_enable = false), so the core draws its own
// waiting texts into the image: a full lobby screen while nothing else is
// drawn, and a banner over any frame (the host's mirrored setup screen).
// Glyphs: 8x8 IBM VGA font (public domain), characters 0x20 to 0x5F, as found
// in SDL2's SDL_test_font.c; bit n of a row is column n.
// ---------------------------------------------------------------------------
constexpr uint8_t Glyphs[64][8] = {
		{ 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 }, // 0x20
		{ 0x18, 0x3c, 0x3c, 0x18, 0x18, 0x00, 0x18, 0x00 }, // 0x21
		{ 0x36, 0x36, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 }, // 0x22
		{ 0x36, 0x36, 0x7f, 0x36, 0x7f, 0x36, 0x36, 0x00 }, // 0x23
		{ 0x0c, 0x3e, 0x03, 0x1e, 0x30, 0x1f, 0x0c, 0x00 }, // 0x24
		{ 0x00, 0x63, 0x33, 0x18, 0x0c, 0x66, 0x63, 0x00 }, // 0x25
		{ 0x1c, 0x36, 0x1c, 0x6e, 0x3b, 0x33, 0x6e, 0x00 }, // 0x26
		{ 0x06, 0x06, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00 }, // 0x27
		{ 0x18, 0x0c, 0x06, 0x06, 0x06, 0x0c, 0x18, 0x00 }, // 0x28
		{ 0x06, 0x0c, 0x18, 0x18, 0x18, 0x0c, 0x06, 0x00 }, // 0x29
		{ 0x00, 0x66, 0x3c, 0xff, 0x3c, 0x66, 0x00, 0x00 }, // 0x2a
		{ 0x00, 0x0c, 0x0c, 0x3f, 0x0c, 0x0c, 0x00, 0x00 }, // 0x2b
		{ 0x00, 0x00, 0x00, 0x00, 0x00, 0x0c, 0x0c, 0x06 }, // 0x2c
		{ 0x00, 0x00, 0x00, 0x3f, 0x00, 0x00, 0x00, 0x00 }, // 0x2d
		{ 0x00, 0x00, 0x00, 0x00, 0x00, 0x0c, 0x0c, 0x00 }, // 0x2e
		{ 0x60, 0x30, 0x18, 0x0c, 0x06, 0x03, 0x01, 0x00 }, // 0x2f
		{ 0x3e, 0x63, 0x73, 0x7b, 0x6f, 0x67, 0x3e, 0x00 }, // 0x30
		{ 0x0c, 0x0e, 0x0c, 0x0c, 0x0c, 0x0c, 0x3f, 0x00 }, // 0x31
		{ 0x1e, 0x33, 0x30, 0x1c, 0x06, 0x33, 0x3f, 0x00 }, // 0x32
		{ 0x1e, 0x33, 0x30, 0x1c, 0x30, 0x33, 0x1e, 0x00 }, // 0x33
		{ 0x38, 0x3c, 0x36, 0x33, 0x7f, 0x30, 0x78, 0x00 }, // 0x34
		{ 0x3f, 0x03, 0x1f, 0x30, 0x30, 0x33, 0x1e, 0x00 }, // 0x35
		{ 0x1c, 0x06, 0x03, 0x1f, 0x33, 0x33, 0x1e, 0x00 }, // 0x36
		{ 0x3f, 0x33, 0x30, 0x18, 0x0c, 0x0c, 0x0c, 0x00 }, // 0x37
		{ 0x1e, 0x33, 0x33, 0x1e, 0x33, 0x33, 0x1e, 0x00 }, // 0x38
		{ 0x1e, 0x33, 0x33, 0x3e, 0x30, 0x18, 0x0e, 0x00 }, // 0x39
		{ 0x00, 0x0c, 0x0c, 0x00, 0x00, 0x0c, 0x0c, 0x00 }, // 0x3a
		{ 0x00, 0x0c, 0x0c, 0x00, 0x00, 0x0c, 0x0c, 0x06 }, // 0x3b
		{ 0x18, 0x0c, 0x06, 0x03, 0x06, 0x0c, 0x18, 0x00 }, // 0x3c
		{ 0x00, 0x00, 0x3f, 0x00, 0x00, 0x3f, 0x00, 0x00 }, // 0x3d
		{ 0x06, 0x0c, 0x18, 0x30, 0x18, 0x0c, 0x06, 0x00 }, // 0x3e
		{ 0x1e, 0x33, 0x30, 0x18, 0x0c, 0x00, 0x0c, 0x00 }, // 0x3f
		{ 0x3e, 0x63, 0x7b, 0x7b, 0x7b, 0x03, 0x1e, 0x00 }, // 0x40
		{ 0x0c, 0x1e, 0x33, 0x33, 0x3f, 0x33, 0x33, 0x00 }, // 0x41
		{ 0x3f, 0x66, 0x66, 0x3e, 0x66, 0x66, 0x3f, 0x00 }, // 0x42
		{ 0x3c, 0x66, 0x03, 0x03, 0x03, 0x66, 0x3c, 0x00 }, // 0x43
		{ 0x1f, 0x36, 0x66, 0x66, 0x66, 0x36, 0x1f, 0x00 }, // 0x44
		{ 0x7f, 0x46, 0x16, 0x1e, 0x16, 0x46, 0x7f, 0x00 }, // 0x45
		{ 0x7f, 0x46, 0x16, 0x1e, 0x16, 0x06, 0x0f, 0x00 }, // 0x46
		{ 0x3c, 0x66, 0x03, 0x03, 0x73, 0x66, 0x7c, 0x00 }, // 0x47
		{ 0x33, 0x33, 0x33, 0x3f, 0x33, 0x33, 0x33, 0x00 }, // 0x48
		{ 0x1e, 0x0c, 0x0c, 0x0c, 0x0c, 0x0c, 0x1e, 0x00 }, // 0x49
		{ 0x78, 0x30, 0x30, 0x30, 0x33, 0x33, 0x1e, 0x00 }, // 0x4a
		{ 0x67, 0x66, 0x36, 0x1e, 0x36, 0x66, 0x67, 0x00 }, // 0x4b
		{ 0x0f, 0x06, 0x06, 0x06, 0x46, 0x66, 0x7f, 0x00 }, // 0x4c
		{ 0x63, 0x77, 0x7f, 0x7f, 0x6b, 0x63, 0x63, 0x00 }, // 0x4d
		{ 0x63, 0x67, 0x6f, 0x7b, 0x73, 0x63, 0x63, 0x00 }, // 0x4e
		{ 0x1c, 0x36, 0x63, 0x63, 0x63, 0x36, 0x1c, 0x00 }, // 0x4f
		{ 0x3f, 0x66, 0x66, 0x3e, 0x06, 0x06, 0x0f, 0x00 }, // 0x50
		{ 0x1e, 0x33, 0x33, 0x33, 0x3b, 0x1e, 0x38, 0x00 }, // 0x51
		{ 0x3f, 0x66, 0x66, 0x3e, 0x36, 0x66, 0x67, 0x00 }, // 0x52
		{ 0x1e, 0x33, 0x07, 0x0e, 0x38, 0x33, 0x1e, 0x00 }, // 0x53
		{ 0x3f, 0x2d, 0x0c, 0x0c, 0x0c, 0x0c, 0x1e, 0x00 }, // 0x54
		{ 0x33, 0x33, 0x33, 0x33, 0x33, 0x33, 0x3f, 0x00 }, // 0x55
		{ 0x33, 0x33, 0x33, 0x33, 0x33, 0x1e, 0x0c, 0x00 }, // 0x56
		{ 0x63, 0x63, 0x63, 0x6b, 0x7f, 0x77, 0x63, 0x00 }, // 0x57
		{ 0x63, 0x63, 0x36, 0x1c, 0x1c, 0x36, 0x63, 0x00 }, // 0x58
		{ 0x33, 0x33, 0x33, 0x1e, 0x0c, 0x0c, 0x1e, 0x00 }, // 0x59
		{ 0x7f, 0x63, 0x31, 0x18, 0x4c, 0x66, 0x7f, 0x00 }, // 0x5a
		{ 0x1e, 0x06, 0x06, 0x06, 0x06, 0x06, 0x1e, 0x00 }, // 0x5b
		{ 0x03, 0x06, 0x0c, 0x18, 0x30, 0x60, 0x40, 0x00 }, // 0x5c
		{ 0x1e, 0x18, 0x18, 0x18, 0x18, 0x18, 0x1e, 0x00 }, // 0x5d
		{ 0x08, 0x1c, 0x36, 0x63, 0x00, 0x00, 0x00, 0x00 }, // 0x5e
		{ 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xff }, // 0x5f
};

std::string Banner;
SDL_Surface *LobbySurface = nullptr;
constexpr unsigned BannerHeight = 40;

void LobbyText(uint32_t *pixels, int pitch, int x, int y, std::string_view text, int scale, int advance, uint32_t color)
{
	for (const char c : text) {
		const auto code = static_cast<unsigned char>(std::toupper(static_cast<unsigned char>(c)));
		if (code >= 0x20 && code < 0x60) {
			const auto &glyph = Glyphs[code - 0x20];
			for (int row = 0; row < 8; ++row) {
				for (int column = 0; column < 8; ++column) {
					if ((glyph[row] & (1U << column)) == 0) continue;
					for (int dy = 0; dy < scale; ++dy) {
						for (int dx = 0; dx < scale; ++dx) {
							const int px = x + column * scale + dx;
							const int py = y + row * scale + dy;
							if (px >= 0 && px < static_cast<int>(Width) && py >= 0 && py < static_cast<int>(Height))
								pixels[py * pitch + px] = color;
						}
					}
				}
			}
		}
		x += advance;
	}
}

// One line, centred; long lines are packed tighter (the glyphs' last column is blank).
void LobbyCentered(uint32_t *pixels, int pitch, int y, std::string_view text, int scale, uint32_t color)
{
	if (text.empty()) return;
	int advance = 8 * scale;
	const int room = static_cast<int>(Width) - 16;
	if (static_cast<int>(text.size()) * advance > room)
		advance = std::max(6, room / static_cast<int>(text.size()));
	const int width = static_cast<int>(text.size()) * advance;
	LobbyText(pixels, pitch, (static_cast<int>(Width) - width) / 2, y, text, scale, advance, color);
}

void DrawBanner(uint32_t *pixels)
{
	for (unsigned y = 0; y < BannerHeight; ++y) {
		const uint32_t color = y >= BannerHeight - 2 ? 0x00A07830 : 0x00200808;
		std::fill_n(pixels + y * Width, Width, color);
	}
	LobbyCentered(pixels, static_cast<int>(Width), 12, Banner, 2, 0x00F0E0B0);
}
} // namespace

namespace devilution {
bool RetroCoreIsUnloading()
{
	return Unloading.load();
}
bool RetroCoreStateApplying() { return RetroRuntimeApplying(); }
bool RetroCoreReadOnly() { return RetroRuntimeReadOnly(); }
void RetroCoreStateRestored()
{
	auto memory = SnapshotMemory();
	std::lock_guard lock(StateMutex);
	Put32(memory, 20, static_cast<uint32_t>(FrameSequence));
	PendingMemory = OutputMemory = memory;
}

void RetroCoreResetInputAfterState()
{
	// Drop events belonging to the abandoned timeline. The next retro_run
	// supplies current frontend input and generates fresh virtual-pad events.
	{
		std::lock_guard lock(StateMutex);
		KeyboardEvents.clear();
		PendingInput = {};
	}
	if (VirtualJoystick != nullptr) {
		for (unsigned button = 0; button < SDL_CONTROLLER_BUTTON_MAX; ++button)
			SDL_JoystickSetVirtualButton(VirtualJoystick, button, 0);
		for (unsigned axis = 0; axis < SDL_CONTROLLER_AXIS_MAX; ++axis)
			SDL_JoystickSetVirtualAxis(VirtualJoystick, axis, axis >= SDL_CONTROLLER_AXIS_TRIGGERLEFT ? -32768 : 0);
		SDL_JoystickUpdate();
	}
	for (uint32_t type : { SDL_KEYDOWN, SDL_KEYUP, SDL_TEXTINPUT, SDL_TEXTEDITING,
	         SDL_MOUSEBUTTONDOWN, SDL_MOUSEBUTTONUP, SDL_MOUSEMOTION,
	         SDL_JOYAXISMOTION, SDL_JOYBALLMOTION, SDL_JOYHATMOTION, SDL_JOYBUTTONDOWN, SDL_JOYBUTTONUP,
	         SDL_CONTROLLERAXISMOTION, SDL_CONTROLLERBUTTONDOWN, SDL_CONTROLLERBUTTONUP })
		SDL_FlushEvent(type);
	SDL_SetModState(KMOD_NONE);
}
void RetroCoreWake() { FrameCondition.notify_all(); }

void RetroCoreLogInfo(const std::string &message) { QueueLog(RETRO_LOG_INFO, message); }

bool RetroCoreMouseInUse()
{
	const uint64_t mouse = MouseUse.load();
	return mouse != 0 && mouse > PadUse.load();
}

bool RetroCoreFrontendButton(unsigned id)
{
	const std::lock_guard<std::mutex> lock(StateMutex);
	return id < PendingInput.buttons.size() && PendingInput.buttons[id];
}

[[noreturn]] void RetroCoreExit(int status)
{
	if (status != 0)
		ExitStatus.store(status);
	Stopping.store(true);
	FrameCondition.notify_all();
	throw RetroCoreShutdown { ExitStatus.load() };
}

[[noreturn]] void RetroCoreFatal(std::string_view message)
{
	{
		const std::lock_guard<std::mutex> lock(StateMutex);
		FatalMessage = std::string(message);
	}
	QueueLog(RETRO_LOG_ERROR, std::string(message));
	RetroCoreExit(1);
}

void RetroCoreNotify(const std::string &message)
{
	const std::lock_guard<std::mutex> lock(StateMutex);
	if (Notifications.size() < 32)
		Notifications.push_back(message);
}

void RetroCoreApplyOptions()
{
	// Options are loaded before SDL/video initialization. Standalone callbacks
	// would immediately recreate a window/audio device when a value changes.
	for (auto *option : sgOptions.Graphics.GetEntries())
		option->SetValueChangedCallback({});
	sgOptions.Gameplay.grabInput.SetValueChangedCallback({});
	sgOptions.Audio.sampleRate.SetValueChangedCallback({});
	sgOptions.Audio.channels.SetValueChangedCallback({});
	sgOptions.Audio.bufferSize.SetValueChangedCallback({});
	sgOptions.Audio.device.SetValueChangedCallback({});
	forceResolution = { Width, Height };
	sgOptions.Graphics.fullscreen.SetValue(false);
	sgOptions.Graphics.upscale.SetValue(false);
	sgOptions.Graphics.fitToScreen.SetValue(false);
	sgOptions.Graphics.vSync.SetValue(false);
	sgOptions.Graphics.limitFPS.SetValue(false);
	sgOptions.Graphics.hardwareCursor.SetValue(false);
	sgOptions.Graphics.hardwareCursorForItems.SetValue(false);
	sgOptions.Gameplay.grabInput.SetValue(false);
	sgOptions.Audio.sampleRate.SetValue(44100);
	sgOptions.Audio.channels.SetValue(2);
	sgOptions.Audio.bufferSize.SetValue(1024);
	sgOptions.StartUp.splash.SetValue(StartUpSplash::None);
	sgOptions.StartUp.diabloIntro.SetValue(StartUpIntro::Off);
	sgOptions.StartUp.hellfireIntro.SetValue(StartUpIntro::Off);
	// The frontend owns display size and audio format. Changing these while
	// loaded would invalidate the libretro AV contract and the dummy driver.
	for (auto *option : sgOptions.Graphics.GetEntries())
		option->flags |= OptionEntryFlags::Invisible;
	sgOptions.Audio.sampleRate.flags |= OptionEntryFlags::Invisible;
	sgOptions.Audio.channels.flags |= OptionEntryFlags::Invisible;
	sgOptions.Audio.bufferSize.flags |= OptionEntryFlags::Invisible;
	sgOptions.Audio.device.flags |= OptionEntryFlags::Invisible;
}

void RetroCoreSdlReady()
{
	const int index = SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_GAMECONTROLLER,
	    SDL_CONTROLLER_AXIS_MAX, SDL_CONTROLLER_BUTTON_MAX, 0);
	if (index < 0)
		RetroCoreFatal(SDL_GetError());
	char guid[33];
	SDL_JoystickGetGUIDString(SDL_JoystickGetDeviceGUID(index), guid, sizeof(guid));
	const std::string mapping = std::string(guid) + ",NelfePlay RetroPad,a:b0,b:b1,x:b2,y:b3,back:b4,guide:b5,start:b6,leftstick:b7,rightstick:b8,leftshoulder:b9,rightshoulder:b10,dpup:b11,dpdown:b12,dpleft:b13,dpright:b14,leftx:a0,lefty:a1,rightx:a2,righty:a3,lefttrigger:a4,righttrigger:a5,";
	if (SDL_GameControllerAddMapping(mapping.c_str()) < 0)
		RetroCoreFatal(SDL_GetError());
	VirtualJoystick = SDL_JoystickOpen(index);
	if (VirtualJoystick == nullptr)
		RetroCoreFatal(SDL_GetError());
}

void RetroCorePollInput()
{
	if (Stopping.load()) {
		if (!QuitEventSent) {
			SDL_Event quit {};
			quit.type = SDL_QUIT;
			SDL_PushEvent(&quit);
			QuitEventSent = true;
		}
		return;
	}
	InputSnapshot input;
	std::deque<SDL_Event> events;
	{
		const std::lock_guard<std::mutex> lock(StateMutex);
		input = PendingInput;
		events.swap(KeyboardEvents);
	}
	if (RetroCheckpointInputBlocked() || RetroRuntimeReadOnly()) {
		input = {};
		events.erase(std::remove_if(events.begin(), events.end(), [](const SDL_Event &event) { return event.type != SDL_KEYUP; }), events.end());
	}
	if (VirtualJoystick != nullptr) {
		constexpr std::array<std::pair<unsigned, unsigned>, 14> buttons { {
			{ RETRO_DEVICE_ID_JOYPAD_B, SDL_CONTROLLER_BUTTON_A },
			{ RETRO_DEVICE_ID_JOYPAD_A, SDL_CONTROLLER_BUTTON_B },
			{ RETRO_DEVICE_ID_JOYPAD_Y, SDL_CONTROLLER_BUTTON_X },
			{ RETRO_DEVICE_ID_JOYPAD_X, SDL_CONTROLLER_BUTTON_Y },
			{ RETRO_DEVICE_ID_JOYPAD_SELECT, SDL_CONTROLLER_BUTTON_BACK },
			{ RETRO_DEVICE_ID_JOYPAD_START, SDL_CONTROLLER_BUTTON_START },
			{ RETRO_DEVICE_ID_JOYPAD_L, SDL_CONTROLLER_BUTTON_LEFTSHOULDER },
			{ RETRO_DEVICE_ID_JOYPAD_R, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER },
			{ RETRO_DEVICE_ID_JOYPAD_L3, SDL_CONTROLLER_BUTTON_LEFTSTICK },
			{ RETRO_DEVICE_ID_JOYPAD_R3, SDL_CONTROLLER_BUTTON_RIGHTSTICK },
			{ RETRO_DEVICE_ID_JOYPAD_UP, SDL_CONTROLLER_BUTTON_DPAD_UP },
			{ RETRO_DEVICE_ID_JOYPAD_DOWN, SDL_CONTROLLER_BUTTON_DPAD_DOWN },
			{ RETRO_DEVICE_ID_JOYPAD_LEFT, SDL_CONTROLLER_BUTTON_DPAD_LEFT },
			{ RETRO_DEVICE_ID_JOYPAD_RIGHT, SDL_CONTROLLER_BUTTON_DPAD_RIGHT },
		} };
		for (const auto &[retro, sdl] : buttons)
			SDL_JoystickSetVirtualButton(VirtualJoystick, sdl, input.buttons[retro]);
		for (unsigned axis = 0; axis < 4; ++axis)
			SDL_JoystickSetVirtualAxis(VirtualJoystick, axis, input.axes[axis]);
		SDL_JoystickSetVirtualAxis(VirtualJoystick, SDL_CONTROLLER_AXIS_TRIGGERLEFT,
		    input.buttons[RETRO_DEVICE_ID_JOYPAD_L2] ? 32767 : -32768);
		SDL_JoystickSetVirtualAxis(VirtualJoystick, SDL_CONTROLLER_AXIS_TRIGGERRIGHT,
		    input.buttons[RETRO_DEVICE_ID_JOYPAD_R2] ? 32767 : -32768);
		SDL_JoystickUpdate();
	}
	for (auto &event : events) {
		if (event.type == SDL_KEYDOWN || event.type == SDL_KEYUP) {
			event.key.keysym.scancode = SDL_GetScancodeFromKey(event.key.keysym.sym);
			SDL_SetModState(static_cast<SDL_Keymod>(event.key.keysym.mod));
		}
		SDL_PushEvent(&event);
	}
}

void RetroCorePresent(SDL_Surface *surface)
{
	if (Stopping.load())
		RetroCoreExit(0);
	if (surface == nullptr || surface->w != static_cast<int>(Width) || surface->h != static_cast<int>(Height))
		RetroCoreFatal("Unexpected video surface; the libretro core requires 640x480.");
	// Resource reconstruction can draw progress screens. The frontend is
	// synchronously waiting for restore, so these nested presents must not wait.
	if (RetroCheckpointApplying()) return;
	RetroPerfEngineFrameDone(); // sonde NELFEPLAY_PERF (12/12) : fin du travail de cette image du moteur
	// nelfeplay.7: the party keeps flowing while a DiabloUI dialog runs its own
	// loop (the host's setup is mirrored to the guests from here).
	RetroPartyPresentHook();
	RetroRuntimeEngineFrame();
	RetroRuntimeCapturePresentation(surface);
	auto memory = SnapshotMemory();
	std::unique_lock<std::mutex> lock(StateMutex);
	if (SDL_ConvertPixels(Width, Height, surface->format->format, surface->pixels,
	        surface->pitch, SDL_PIXELFORMAT_RGB888, PendingVideo.data(), Width * sizeof(uint32_t))
	    != 0) {
		lock.unlock();
		RetroCoreFatal(SDL_GetError());
	}
	if (!Banner.empty())
		DrawBanner(PendingVideo.data());
	Put32(memory, 20, static_cast<uint32_t>(++FrameSequence));
	PendingMemory = memory;
	FrameCondition.notify_all();
	while (!FrameRequested && !Stopping.load()) {
		if (RetroRuntimeHasRequest()) {
			lock.unlock();
			RetroRuntimeService();
			lock.lock();
			continue;
		}
		FrameCondition.wait(lock, [] { return FrameRequested || Stopping.load() || RetroRuntimeHasRequest(); });
	}
	FrameRequested = false;
	lock.unlock();
	RetroPerfEngineResumed();
	if (Stopping.load())
		RetroCoreExit(0);
	RetroCorePollInput();
}

void RetroCoreSetBanner(std::string text) { Banner = std::move(text); }

void RetroCoreLobbyFrame(std::string_view line, std::string_view hint)
{
	if (LobbySurface == nullptr) {
		LobbySurface = SDL_CreateRGBSurfaceWithFormat(0, Width, Height, 32, SDL_PIXELFORMAT_RGB888);
		if (LobbySurface == nullptr)
			RetroCoreFatal(SDL_GetError());
	}
	auto *pixels = static_cast<uint32_t *>(LobbySurface->pixels);
	const int pitch = LobbySurface->pitch / static_cast<int>(sizeof(uint32_t));
	for (unsigned y = 0; y < Height; ++y)
		std::fill_n(pixels + y * pitch, Width, 0x00000000);
	LobbyCentered(pixels, pitch, 224, line, 2, 0x00C8B482);
	LobbyCentered(pixels, pitch, 264, hint, 1, 0x00908070);
	RetroCorePresent(LobbySurface);
	// Inputs do nothing on a lobby screen; none is left over for the next dialog.
	// A controller that appears meanwhile is still opened (the next dialog needs it).
	SDL_Event event;
	while (PollEvent(&event) != 0)
		HandleControllerAddedOrRemovedEvent(event);
}
} // namespace devilution

extern "C" {
RETRO_API void retro_set_environment(retro_environment_t cb)
{
	Environment = cb;
	static const retro_variable variables[] = {
		{ "devilutionx_nelfeplay_mode", "Game (restart required); diablo|hellfire|haven" },
		{ "devilutionx_nelfeplay_environment_probe", "NelfeEngine package probe (Haven only, restart required); off|on" },
		{ "devilutionx_nelfeplay_netplay", "RetroArch / NelfePlay networking (restart required); enabled|disabled" },
		{ "devilutionx_nelfeplay_checkpoint", "Coordinated group state (host); none|save|resume" },
		{ "devilutionx_nelfeplay_session", "Session (restart required); play|replay|observer" },
		{ "devilutionx_nelfeplay_view", "Spectator view (restart required); player1|player2|player3|player4" },
		{ "devilutionx_nelfeplay_recording", "Record this player's world view and audio; off|on" },
		{ "devilutionx_nelfeplay_party", "Party entry (restart required); manual|auto" },
		{ "devilutionx_nelfeplay_players", "Expected players for automatic entry (restart required); 2|3|4|1" },
		{ "devilutionx_nelfeplay_seat", "Party place of this machine (restart required); 1|2|3|4" },
		{ "devilutionx_nelfeplay_class", "Class of a new hero (restart required); ask|warrior|rogue|sorcerer|monk|bard|barbarian" },
		{ "devilutionx_nelfeplay_difficulty", "Difficulty of a new party (restart required); normal|nightmare|hell" },
		{ "devilutionx_nelfeplay_adventure", "Adventure group save in the save folder (restart required); off|on" },
		{ nullptr, nullptr }
	};
	cb(RETRO_ENVIRONMENT_SET_VARIABLES, const_cast<retro_variable *>(variables));
	bool supportNoGame = false;
	cb(RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME, &supportNoGame);
	retro_keyboard_callback keyboard { Keyboard };
	cb(RETRO_ENVIRONMENT_SET_KEYBOARD_CALLBACK, &keyboard);
}
RETRO_API void retro_set_video_refresh(retro_video_refresh_t cb) { Video = cb; }
RETRO_API void retro_set_audio_sample(retro_audio_sample_t cb) { Audio = cb; }
RETRO_API void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb) { AudioBatch = cb; }
RETRO_API void retro_set_input_poll(retro_input_poll_t cb) { InputPoll = cb; }
RETRO_API void retro_set_input_state(retro_input_state_t cb) { InputState = cb; }
RETRO_API unsigned retro_api_version() { return RETRO_API_VERSION; }

RETRO_API void retro_init()
{
	retro_log_callback log {};
	if (Environment != nullptr && Environment(RETRO_ENVIRONMENT_GET_LOG_INTERFACE, &log))
		Logger = log.log;
}
RETRO_API void retro_deinit() { StopEngine(); EnvironmentProbe.close(); }
RETRO_API void retro_get_system_info(retro_system_info *info)
{
	*info = { "DevilutionX NelfePlay", "1.6.0-dev-nelfeplay.9", "mpq|MPQ|game", true, false };
}
RETRO_API void retro_get_system_av_info(retro_system_av_info *info)
{
	*info = { { Width, Height, Width, Height, 4.0F / 3.0F }, { 60.0, 44100.0 } };
}
RETRO_API void retro_set_controller_port_device(unsigned, unsigned) { }

RETRO_API bool retro_load_game(const retro_game_info *game)
{
	if (Loaded || EverStarted) {
		DisplayMessage("Restart RetroArch to load another DevilutionX session; in-process engine reload is not supported.");
		return false;
	}
	if (game == nullptr || game->path == nullptr || Environment == nullptr)
		return false;
	try {
		auto content = std::filesystem::u8path(game->path);
		std::error_code error;
		// A RetroBat game folder (for example diablo.game) holds the archives.
		if (std::filesystem::is_directory(content, error)) {
			std::filesystem::path found;
			for (const char *wanted : { "diabdat.mpq", "spawn.mpq" }) {
				for (const auto &entry : std::filesystem::directory_iterator(content, error)) {
					std::string name = entry.path().filename().string();
					std::transform(name.begin(), name.end(), name.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
					if (name == wanted && entry.is_regular_file(error)) {
						found = entry.path();
						break;
					}
				}
				if (!found.empty()) break;
			}
			if (found.empty()) {
				DisplayMessage("This game folder has no DIABDAT.MPQ.");
				return false;
			}
			content = found;
		}
		if (!std::filesystem::is_regular_file(content, error)) {
			DisplayMessage("Select your DIABDAT.MPQ (or the official spawn.mpq demo).");
			return false;
		}
		std::string filename = content.filename().string();
		std::transform(filename.begin(), filename.end(), filename.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
		if (filename != "diabdat.mpq" && filename != "spawn.mpq") {
			DisplayMessage("Load DIABDAT.MPQ for the full game, or spawn.mpq for shareware.");
			return false;
		}
		std::string contentError;
		if (!ValidateContentArchive(content, contentError)) {
			DisplayMessage(contentError.c_str());
			return false;
		}
		Spawn = filename == "spawn.mpq";
		const auto gameMode = Option("devilutionx_nelfeplay_mode", "diablo");
		Hellfire = gameMode == "hellfire";
		// NelfePlay haven: Diablo, one player in town, no core networking.
		Haven = gameMode == "haven";
		NetplayEnabled = !Haven && Option("devilutionx_nelfeplay_netplay", "enabled") != "disabled";
		if (Hellfire && Spawn) {
			DisplayMessage("Hellfire needs DIABDAT.MPQ and the four Hellfire archives.");
			return false;
		}
		DataPath = content.parent_path().string();
		const char *saveDirectory = nullptr;
		const char *systemDirectory = nullptr;
		Environment(RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY, &saveDirectory);
		Environment(RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY, &systemDirectory);
		auto saveRoot = saveDirectory != nullptr && *saveDirectory != '\0' ? std::filesystem::u8path(saveDirectory) : content.parent_path();
		// RetroArch redirects a netplay client's save folder to ".netplay".
		// Heroes and group saves must stay in the folder the launcher chose,
		// whether this machine hosts or joins.
		while (saveRoot.has_parent_path() && saveRoot.parent_path() != saveRoot && (saveRoot.filename() == ".netplay" || saveRoot.filename().empty()))
			saveRoot = saveRoot.parent_path();
		SavePath = (saveRoot / "devilutionx-nelfeplay" / (Hellfire ? "hellfire" : "diablo")).string();
		std::filesystem::create_directories(SavePath);
		RetroHavenConfigure(SavePath, Haven);
		auto assets = systemDirectory != nullptr ? std::filesystem::u8path(systemDirectory) / "devilutionx" / "assets" : content.parent_path() / "assets";
		if (!std::filesystem::is_directory(assets))
			assets = content.parent_path() / "assets";
		AssetPath = assets.string();
		if (!std::filesystem::is_regular_file(assets / "txtdata" / "Experience.tsv")) {
			DisplayMessage("Install the matching bundled assets into RetroArch/system/devilutionx/assets.");
			return false;
		}
		std::vector<std::string> checkpointContent { content.string() };
		if (Hellfire) {
			for (const char *name : { "hellfire.mpq", "hfmonk.mpq", "hfmusic.mpq", "hfvoice.mpq" }) {
				const auto archive = content.parent_path() / name;
				if (!ValidateContentArchive(archive, contentError)) {
					DisplayMessage(contentError.c_str());
					return false;
				}
				checkpointContent.push_back(archive.string());
			}
		}
		RetroCheckpointConfigure(SavePath, checkpointContent);
		const auto session = Haven ? std::string("play") : Option("devilutionx_nelfeplay_session", "play");
		const auto view = Option("devilutionx_nelfeplay_view", "player1");
		const uint8_t viewSlot = view.size() == 7 && view.back() >= '1' && view.back() <= '4' ? view.back() - '1' : 0;
		RetroRuntimeConfigure(SavePath, session, viewSlot, Option("devilutionx_nelfeplay_recording", "off") == "on",
		    RetroCheckpointContentHash(), (Spawn ? 1 : 0) | (Hellfire ? 2 : 0));
		if (session == "replay") NetplayEnabled = false;
		{
			RetroPartyConfig party;
			party.autoEntry = session == "play" && NetplayEnabled && Option("devilutionx_nelfeplay_party", "manual") == "auto";
			party.adventure = session == "play" && NetplayEnabled && Option("devilutionx_nelfeplay_adventure", "off") == "on";
			const auto players = Option("devilutionx_nelfeplay_players", "2");
			party.expectedPlayers = static_cast<uint8_t>(players.size() == 1 && players[0] >= '1' && players[0] <= '4' ? players[0] - '0' : 2);
			const auto seat = Option("devilutionx_nelfeplay_seat", "1");
			party.seat = static_cast<uint8_t>(seat.size() == 1 && seat[0] >= '1' && seat[0] <= '4' ? seat[0] - '0' : 1);
			const auto heroClass = Option("devilutionx_nelfeplay_class", "ask");
			static constexpr const char *Classes[] = { "warrior", "rogue", "sorcerer", "monk", "bard", "barbarian" };
			for (int i = 0; i < 6; ++i)
				if (heroClass == Classes[i] && (Hellfire || i < 3)) party.heroClass = i;
			const auto difficulty = Option("devilutionx_nelfeplay_difficulty", "normal");
			party.difficulty = static_cast<uint8_t>(difficulty == "hell" ? 2 : difficulty == "nightmare" ? 1 : 0);
			const char *username = nullptr;
			if (Environment(RETRO_ENVIRONMENT_GET_USERNAME, &username) && username != nullptr)
				party.heroName = username;
			RetroPartyConfigure(SavePath, party);
		}
		uint64_t quirks = RETRO_SERIALIZATION_QUIRK_MUST_INITIALIZE;
		Environment(RETRO_ENVIRONMENT_SET_SERIALIZATION_QUIRKS, &quirks);
		CheckpointOption = "none";
		retro_pixel_format format = RETRO_PIXEL_FORMAT_XRGB8888;
		if (!Environment(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &format))
			return false;
		// Netplay a chaud (11/12) : l'interface Netpacket passe par le module generique nelfeplay_netplay_live et
		// s'enregistre AUSSI au havre (RetroArch ne l'accepte qu'au chargement ; sans session elle ne change rien) :
		// le groupe du havre part ainsi sans relancer RetroArch (retro_live_group.cpp).
		RetroLiveGroupConfigure(SavePath, checkpointContent, Haven);
		if (NetplayEnabled || Haven) {
			static const npl_game_callbacks game { NetStart, net::RetroNetReceive, NetStop, net::RetroNetPump,
				net::RetroNetConnected, net::RetroNetDisconnected };
			if (!npl_register(Environment, net::RetroNetProtocolVersion, &game) && !Haven) {
				DisplayMessage("Networking requires RetroArch 1.17+ with the Netpacket interface. Disable the core networking option for solo play.");
				return false;
			}
		}
		static const retro_input_descriptor descriptors[] = {
			{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_B, "Confirm menu / speedbook / cancel" },
			{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_A, "Primary action / attack / talk" },
			{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_Y, "Spell" },
			{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_X, "Secondary action / pick up" },
			{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L, "Health potion" },
			{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R, "Mana potion" },
			{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L2, "Character" },
			{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R2, "Inventory" },
			{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L3, "Automap" },
			{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_START, "Radial navigator (with Select: game menu)" },
			{ 0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_SELECT, "Back / modifier (with Start: game menu)" },
			{ 0, 0, 0, 0, nullptr }
		};
		Environment(RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS, const_cast<retro_input_descriptor *>(descriptors));
		static const retro_memory_descriptor descriptor { RETRO_MEMDESC_CONST, OutputMemory.data(), 0, 0, 0, 0, MemorySize, "NelfePlay" };
		retro_memory_map map { &descriptor, 1 };
		Environment(RETRO_ENVIRONMENT_SET_MEMORY_MAPS, &map);
		Stopping.store(false);
		Unloading.store(false);
		ExitStatus.store(0);
		// Explicit laboratory opt-in only. Failure leaves classic presentation intact.
		if (Haven && session == "play" && systemDirectory != nullptr && *systemDirectory != '\0'
		    && Option("devilutionx_nelfeplay_environment_probe", "off") == "on") {
			try {
				const auto root = std::filesystem::u8path(systemDirectory) / "devilutionx" / "nelfeengine";
				if (EnvironmentProbe.open(root)) {
					QueueLog(RETRO_LOG_INFO, "NelfeEngine ABI 1: package verified (probe only)");
					if (EnvironmentProbe.worldActive())
						QueueLog(RETRO_LOG_INFO, "NelfeEngine world extension 1: configured (probe only)");
				} else {
					QueueLog(RETRO_LOG_WARN, "NelfeEngine probe unavailable; native presentation retained");
				}
			} catch (...) {
				EnvironmentProbe.close();
			}
		}
		Loaded = true;
		return true;
	} catch (const std::exception &error) {
		DisplayMessage(error.what());
		return false;
	}
}

RETRO_API void retro_run()
{
	try {
		if (!Loaded)
			return;
		RetroPerfMainBegin(); // sonde NELFEPLAY_PERF (12/12)
		RetroRuntimeRecord(Option("devilutionx_nelfeplay_recording", "off") == "on");
		const auto checkpointOption = Option("devilutionx_nelfeplay_checkpoint", "none");
		if (checkpointOption != CheckpointOption) {
			CheckpointOption = checkpointOption;
			if (checkpointOption == "save" || checkpointOption == "resume")
				RetroCheckpointRequest(checkpointOption == "resume");
		}
		std::deque<std::string> notices;
		{
			const std::lock_guard<std::mutex> lock(StateMutex);
			notices.swap(Notifications);
		}
		for (const auto &notice : notices)
			DisplayMessage(notice.c_str());
		if (InputPoll != nullptr)
			InputPoll();
		InputSnapshot input;
		if (InputState != nullptr) {
			for (unsigned button = 0; button < 16; ++button)
				input.buttons[button] = InputState(0, RETRO_DEVICE_JOYPAD, 0, button) != 0;
			for (unsigned stick = 0; stick < 2; ++stick) {
				for (unsigned axis = 0; axis < 2; ++axis)
					input.axes[stick * 2 + axis] = InputState(0, RETRO_DEVICE_ANALOG, stick, axis);
			}
		}
		if (InputState != nullptr) {
			bool pad = false;
			for (const bool button : input.buttons) pad = pad || button;
			for (const int16_t axis : input.axes) pad = pad || axis > 0x2000 || axis < -0x2000;
			if (pad) PadUse = ++InputUseCounter;
			PollMouse();
		}
		{
			const std::lock_guard<std::mutex> lock(StateMutex);
			PendingInput = input;
			FrameRequested = true;
		}
		if (!EverStarted) {
			EverStarted = true;
			EngineThread = std::thread(RunEngine);
		}
		FrameCondition.notify_all();
		{
			const RetroPerfMainScope perf(PerfMainNetwork);
			PollNetwork();
		}
		const uint64_t perfWait = RetroPerfOn() ? RetroPerfNow() : 0;
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(12);
		bool done = false;
		for (;;) {
			std::unique_lock<std::mutex> lock(StateMutex);
			if (FrameSequence > DeliveredSequence || EngineDone) {
				OutputVideo = PendingVideo;
				OutputMemory = PendingMemory;
				DeliveredSequence = FrameSequence;
				done = EngineDone;
				break;
			}
			if (std::chrono::steady_clock::now() >= deadline)
				break;
			FrameCondition.wait_for(lock, std::chrono::milliseconds(1));
			lock.unlock();
			PollNetwork();
		}
		if (perfWait != 0) RetroPerfMainAdd(PerfMainWait, RetroPerfNow() - perfWait);
		if (Video != nullptr)
			Video(OutputVideo.data(), Width, Height, Width * sizeof(uint32_t));
		std::array<int16_t, AudioFrames * 2> samples {};
		{
			const RetroPerfMainScope perf(PerfMainMix);
			RetroCoreMixAudio(samples.data(), AudioFrames);
		}
		{
			const RetroPerfMainScope perf(PerfMainRuntime);
			RetroRuntimeMainFrame(samples.data(), AudioFrames);
		}
		if (AudioBatch != nullptr)
			AudioBatch(samples.data(), AudioFrames);
		else if (Audio != nullptr) {
			for (size_t frame = 0; frame < AudioFrames; ++frame)
				Audio(samples[frame * 2], samples[frame * 2 + 1]);
		}
		FlushLogs();
		RetroPerfMainEnd();
		if (done && !ShutdownReported) {
			ShutdownReported = true;
			std::string message;
			{
				const std::lock_guard<std::mutex> lock(StateMutex);
				message = FatalMessage;
			}
			if (!message.empty())
				DisplayMessage(message.c_str());
			Environment(RETRO_ENVIRONMENT_SHUTDOWN, nullptr);
		}
	} catch (const std::exception &error) {
		ExitStatus.store(1);
		Stopping.store(true);
		FrameCondition.notify_all();
		DisplayMessage(error.what());
		if (Environment != nullptr)
			Environment(RETRO_ENVIRONMENT_SHUTDOWN, nullptr);
	} catch (...) {
		ExitStatus.store(1);
		Stopping.store(true);
		FrameCondition.notify_all();
		DisplayMessage("DevilutionX stopped after a frontend or audio error.");
		if (Environment != nullptr)
			Environment(RETRO_ENVIRONMENT_SHUTDOWN, nullptr);
	}
}

RETRO_API void retro_unload_game() { StopEngine(); EnvironmentProbe.close(); }
RETRO_API void retro_reset()
{
	DisplayMessage("Restart RetroArch to reset DevilutionX. Characters are saved by the game.");
	Environment(RETRO_ENVIRONMENT_SHUTDOWN, nullptr);
}
RETRO_API size_t retro_serialize_size() { return RetroRuntimeStateSize(); }
RETRO_API bool retro_serialize(void *data, size_t size)
{
	try {
		// The haven never rewinds: gold and items spent in town stay spent.
		return Loaded && EverStarted && !Haven && (OutputMemory[8] & 1U) != 0 && RetroRuntimeSerialize(data, size);
	} catch (const std::exception &error) {
		DisplayMessage(error.what());
		return false;
	}
}
RETRO_API bool retro_unserialize(const void *data, size_t size)
{
	try {
		return Loaded && EverStarted && !Haven && RetroRuntimeUnserialize(data, size);
	} catch (const std::exception &error) {
		DisplayMessage(error.what());
		return false;
	}
}
RETRO_API void retro_cheat_reset() { }
RETRO_API void retro_cheat_set(unsigned, bool, const char *) { }
RETRO_API bool retro_load_game_special(unsigned, const retro_game_info *, size_t) { return false; }
RETRO_API unsigned retro_get_region() { return RETRO_REGION_NTSC; }
RETRO_API void *retro_get_memory_data(unsigned id) { return id == RETRO_MEMORY_SYSTEM_RAM ? OutputMemory.data() : nullptr; }
RETRO_API size_t retro_get_memory_size(unsigned id) { return id == RETRO_MEMORY_SYSTEM_RAM ? MemorySize : 0; }
}
