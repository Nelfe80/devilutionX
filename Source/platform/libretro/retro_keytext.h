#pragma once

#include <cstdint>

namespace devilution {

// The character a key writes for the player (his keyboard layout on Windows, a US keyboard elsewhere), or 0: for
// the frontends that send key codes without characters (RetroArch on Windows).
uint32_t RetroKeyCharacter(unsigned key, uint16_t modifiers);

} // namespace devilution
