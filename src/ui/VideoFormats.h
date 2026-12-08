// SPDX-License-Identifier: GPL-2.0-or-later
// 고를 수 있는 Output Size · Master Frame Rate (Settings > Display와 하단 상태바 메뉴가 함께 쓴다, D-086)
#pragma once

#include "core/ObsCore.h"

#include <QString>

#include <cstdint>
#include <utility>

namespace goyo::ui::formats {

struct Rate {
	const char *label;
	uint32_t num, den;
	bool interlaced = false;
};
inline constexpr Rate kRates[] = {{"23.98p", 24000, 1001}, {"24p", 24, 1},	     {"25p", 25, 1},
				  {"29.97p", 30000, 1001}, {"30p", 30, 1},	     {"50p", 50, 1},
				  {"59.94p", 60000, 1001}, {"60p", 60, 1},	     {"50i", 50, 1, true},
				  {"59.94i", 60000, 1001, true}, {"60i", 60, 1, true}};

inline constexpr std::pair<uint32_t, uint32_t> kSizes[] = {{1280, 720}, {1920, 1080}, {2560, 1440}, {3840, 2160},
							   {1080, 1920}, {1080, 1080}, {1024, 768}};

inline QString sizeText(uint32_t w, uint32_t h)
{
	const QString t = QStringLiteral("%1x%2").arg(w).arg(h);
	return w == 3840 && h == 2160 ? t + QStringLiteral(" (4K)") : t;
}

// 크기와 프레임 속도를 합친다. 쓸 수 없는 조합(1920x1080이 아닌 인터레이스)이면 false
inline bool make(uint32_t w, uint32_t h, const Rate &r, core::VideoSettings &v)
{
	v.baseWidth = v.outputWidth = w;
	v.baseHeight = v.outputHeight = h;
	v.fpsNum = r.num;
	v.fpsDen = r.den;
	v.interlaced = r.interlaced;
	return !r.interlaced || v.canInterlace();
}

} // namespace goyo::ui::formats
