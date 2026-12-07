// SPDX-License-Identifier: GPL-2.0-or-later
// vMix 전환 효과 (D-065). 우리 전환 소스 "goyo_transition" 하나가 효과를 바꿔 가며 그린다.
// Stinger는 OBS의 obs_stinger_transition을 쓴다 (Switcher)
#pragma once

#include "core/Picture.h"

#include <obs.hpp>

#include <string>
#include <vector>

namespace goyo::core {

// 번호는 프로젝트 파일에 저장된다 (앞의 넷은 예전 파일과 같음). 새 효과는 뒤에 붙인다
enum class TransitionEffect {
	Cut, Fade, Merge, Wipe,
	Zoom, Slide, Fly, CrossZoom, FlyRotate, Cube, CubeZoom, VerticalWipe, VerticalSlide,
	WipeReverse, SlideReverse, VerticalWipeReverse, VerticalSlideReverse, BarnDoor, RollerDoor, AlphaFade,
	Stinger1, Stinger2, Stinger3, Stinger4, Stinger5, Stinger6, Stinger7, Stinger8,
};

namespace transitions {

constexpr int kStingerCount = 8;
const char *label(TransitionEffect e);
// 메뉴에 나오는 순서 (vMix와 같음). stingers: Stinger 1~8도, cut: 맨 끝에 Cut도
std::vector<TransitionEffect> menu(bool stingers, bool cut);
bool isStinger(TransitionEffect e);
int stingerIndex(TransitionEffect e); // 0 ~ 7
// 파일에서 읽은 번호. 모르는 값이면 Fade
TransitionEffect fromInt(long long value);

obs_source_t *create(const char *name); // 호출자가 소유
void setEffect(obs_source_t *transition, TransitionEffect effect);

// Merge: 앞뒤 화면에 함께 있는 입력은 제자리에서 새 자리로 움직이고, 나머지는 페이드
struct MergeElement {
	OBSSource source;   // 캔버스 크기로 그려지는 소스
	bool inA = false, inB = false;
	Placement a, b;
	Border borderA, borderB;
};
void setMerge(obs_source_t *transition, std::vector<MergeElement> elements);

} // namespace transitions
} // namespace goyo::core
