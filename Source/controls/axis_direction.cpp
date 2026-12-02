#include "axis_direction.h"

#include <SDL.h>

namespace devilution {

#ifdef DEVILUTIONX_LIBRETRO
uint32_t AxisDirectionRepeater::snapshotGeneration_ = 0;

void AxisDirectionRepeater::ResetSnapshotRepeaters()
{
	++snapshotGeneration_;
}
#endif

AxisDirection AxisDirectionRepeater::Get(AxisDirection axisDirection)
{
#ifdef DEVILUTIONX_LIBRETRO
	if (lastSnapshotGeneration_ != snapshotGeneration_) {
		last_left_ = last_right_ = last_up_ = last_down_ = 0;
		lastSnapshotGeneration_ = snapshotGeneration_;
	}
#endif
	const int now = SDL_GetTicks();
	switch (axisDirection.x) {
	case AxisDirectionX_LEFT:
		last_right_ = 0;
		if (now - last_left_ < min_interval_ms_) {
			axisDirection.x = AxisDirectionX_NONE;
		} else {
			last_left_ = now;
		}
		break;
	case AxisDirectionX_RIGHT:
		last_left_ = 0;
		if (now - last_right_ < min_interval_ms_) {
			axisDirection.x = AxisDirectionX_NONE;
		} else {
			last_right_ = now;
		}
		break;
	case AxisDirectionX_NONE:
		last_left_ = last_right_ = 0;
		break;
	}
	switch (axisDirection.y) {
	case AxisDirectionY_UP:
		last_down_ = 0;
		if (now - last_up_ < min_interval_ms_) {
			axisDirection.y = AxisDirectionY_NONE;
		} else {
			last_up_ = now;
		}
		break;
	case AxisDirectionY_DOWN:
		last_up_ = 0;
		if (now - last_down_ < min_interval_ms_) {
			axisDirection.y = AxisDirectionY_NONE;
		} else {
			last_down_ = now;
		}
		break;
	case AxisDirectionY_NONE:
		last_up_ = last_down_ = 0;
		break;
	}
	return axisDirection;
}

} // namespace devilution
