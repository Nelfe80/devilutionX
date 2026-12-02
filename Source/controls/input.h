#pragma once

#include <SDL.h>
#ifdef DEVILUTIONX_LIBRETRO
#include "platform/libretro/retro_frontend.h"
#endif

#include "controls/controller.h"
#include "controls/controller_motion.h"

namespace devilution {

inline int PollEvent(SDL_Event *event)
{

#ifdef DEVILUTIONX_LIBRETRO
	RetroCorePollInput();
#endif
	int result = SDL_PollEvent(event);
	if (result != 0) {
		UnlockControllerState(*event);
		ProcessControllerMotion(*event);
	}

	return result;
}

} // namespace devilution
