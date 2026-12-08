// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/FastHevc.h"

namespace goyo::core::fasthevc {

bool needed(uint32_t width, uint32_t height, uint32_t fpsNum, uint32_t fpsDen)
{
	return fpsDen && double(width) * height * fpsNum / fpsDen >= 3840.0 * 2160.0 * 45.0;
}

#ifndef __APPLE__
void registerEncoder() {}
#endif

} // namespace goyo::core::fasthevc
