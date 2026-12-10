// NelfePlay: the character of a key, for the frontends that send none (RetroArch on Windows, 10/12).
//
// RetroArch on Windows sends retro_keyboard_event with the key code and character 0 (WM_KEYDOWN); its WM_CHAR events
// carry RETROK_UNKNOWN and are dropped before the core (input_keyboard_event: "if (code == RETROK_UNKNOWN) return;").
// The key codes follow the physical keys of a US keyboard (DirectInput scan codes), so the character is found again
// through the keyboard layout of the player (an AZERTY "A" arrives as RETROK_q): scan code, then ToUnicodeEx.

#include "platform/libretro/retro_keytext.h"

#include <array>
#include <utility>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "platform/libretro/libretro.h"

namespace devilution {
namespace {

// Keys that write a character, with their scan code (set 1, as DirectInput and RetroArch's rarch_key_map_dinput)
// and the character of a US keyboard (unshifted, shifted) when the layout cannot be asked.
struct TextKey {
	unsigned key;
	unsigned scan;
	char plain;
	char shifted;
};

constexpr std::array<TextKey, 48> TextKeys { {
	{ RETROK_1, 0x02, '1', '!' }, { RETROK_2, 0x03, '2', '@' }, { RETROK_3, 0x04, '3', '#' }, { RETROK_4, 0x05, '4', '$' },
	{ RETROK_5, 0x06, '5', '%' }, { RETROK_6, 0x07, '6', '^' }, { RETROK_7, 0x08, '7', '&' }, { RETROK_8, 0x09, '8', '*' },
	{ RETROK_9, 0x0A, '9', '(' }, { RETROK_0, 0x0B, '0', ')' }, { RETROK_MINUS, 0x0C, '-', '_' }, { RETROK_EQUALS, 0x0D, '=', '+' },
	{ RETROK_q, 0x10, 'q', 'Q' }, { RETROK_w, 0x11, 'w', 'W' }, { RETROK_e, 0x12, 'e', 'E' }, { RETROK_r, 0x13, 'r', 'R' },
	{ RETROK_t, 0x14, 't', 'T' }, { RETROK_y, 0x15, 'y', 'Y' }, { RETROK_u, 0x16, 'u', 'U' }, { RETROK_i, 0x17, 'i', 'I' },
	{ RETROK_o, 0x18, 'o', 'O' }, { RETROK_p, 0x19, 'p', 'P' }, { RETROK_LEFTBRACKET, 0x1A, '[', '{' }, { RETROK_RIGHTBRACKET, 0x1B, ']', '}' },
	{ RETROK_a, 0x1E, 'a', 'A' }, { RETROK_s, 0x1F, 's', 'S' }, { RETROK_d, 0x20, 'd', 'D' }, { RETROK_f, 0x21, 'f', 'F' },
	{ RETROK_g, 0x22, 'g', 'G' }, { RETROK_h, 0x23, 'h', 'H' }, { RETROK_j, 0x24, 'j', 'J' }, { RETROK_k, 0x25, 'k', 'K' },
	{ RETROK_l, 0x26, 'l', 'L' }, { RETROK_SEMICOLON, 0x27, ';', ':' }, { RETROK_QUOTE, 0x28, '\'', '"' }, { RETROK_BACKQUOTE, 0x29, '`', '~' },
	{ RETROK_BACKSLASH, 0x2B, '\\', '|' }, { RETROK_z, 0x2C, 'z', 'Z' }, { RETROK_x, 0x2D, 'x', 'X' }, { RETROK_c, 0x2E, 'c', 'C' },
	{ RETROK_v, 0x2F, 'v', 'V' }, { RETROK_b, 0x30, 'b', 'B' }, { RETROK_n, 0x31, 'n', 'N' }, { RETROK_m, 0x32, 'm', 'M' },
	{ RETROK_COMMA, 0x33, ',', '<' }, { RETROK_PERIOD, 0x34, '.', '>' }, { RETROK_SLASH, 0x35, '/', '?' }, { RETROK_OEM_102, 0x56, '<', '>' },
} };

#ifdef _WIN32
// The character of the key in the layout of the player, or 0 (dead key, nothing written).
uint32_t LayoutCharacter(unsigned scan, uint16_t modifiers)
{
	HKL layout = GetKeyboardLayout(0);
	const UINT vk = MapVirtualKeyExW(scan, MAPVK_VSC_TO_VK_EX, layout);
	if (vk == 0) return 0;
	BYTE state[256] = {};
	if ((modifiers & RETROKMOD_SHIFT) != 0) state[VK_SHIFT] = state[VK_LSHIFT] = 0x80;
	if ((modifiers & RETROKMOD_CAPSLOCK) != 0) state[VK_CAPITAL] = 0x01;
	// AltGr reaches RetroArch as Ctrl + Alt (GetKeyState): give both, as Windows does.
	if ((modifiers & (RETROKMOD_CTRL | RETROKMOD_ALT)) == (RETROKMOD_CTRL | RETROKMOD_ALT)) {
		state[VK_CONTROL] = state[VK_LCONTROL] = 0x80;
		state[VK_MENU] = state[VK_RMENU] = 0x80;
	}
	wchar_t text[4] = {};
	// Flag 4: the call leaves the dead key state of the system as it is (Windows 10 1607 and after).
	const int written = ToUnicodeEx(vk, scan, state, text, 4, 4, layout);
	if (written != 1) return 0;
	return static_cast<uint32_t>(text[0]);
}
#endif

} // namespace

uint32_t RetroKeyCharacter(unsigned key, uint16_t modifiers)
{
	// Ctrl or Alt alone: a shortcut, no character (Ctrl + Alt is AltGr).
	const uint16_t ctrlAlt = modifiers & (RETROKMOD_CTRL | RETROKMOD_ALT);
	if (ctrlAlt != 0 && ctrlAlt != (RETROKMOD_CTRL | RETROKMOD_ALT)) return 0;
	if (key == RETROK_SPACE) return ctrlAlt == 0 ? ' ' : 0;
	// The numeric keypad writes the same characters on every layout.
	if (key >= RETROK_KP0 && key <= RETROK_KP9) return (modifiers & RETROKMOD_NUMLOCK) != 0 ? '0' + (key - RETROK_KP0) : 0;
	switch (key) {
	case RETROK_KP_PERIOD: return (modifiers & RETROKMOD_NUMLOCK) != 0 ? '.' : 0;
	case RETROK_KP_DIVIDE: return '/';
	case RETROK_KP_MULTIPLY: return '*';
	case RETROK_KP_MINUS: return '-';
	case RETROK_KP_PLUS: return '+';
	default: break;
	}
	for (const TextKey &text : TextKeys) {
		if (text.key != key) continue;
#ifdef _WIN32
		return LayoutCharacter(text.scan, modifiers);
#else
		if (ctrlAlt != 0) return 0;
		bool upper = (modifiers & RETROKMOD_SHIFT) != 0;
		if ((modifiers & RETROKMOD_CAPSLOCK) != 0 && text.plain >= 'a' && text.plain <= 'z') upper = !upper;
		return static_cast<unsigned char>(upper ? text.shifted : text.plain);
#endif
	}
	return 0;
}

} // namespace devilution
