// SPDX-License-Identifier: GPL-2.0-or-later
// 속도 우선 HEVC 인코더 (D-092, macOS). 4K 50 · 59.94 · 60 녹화에 쓴다.
// M1의 하드웨어 인코더는 OBS의 VideoToolbox 인코더 설정으로 4K를 1초에 H.264 56장 · HEVC 52장까지만 처리한다.
// 속도 우선(PrioritizeEncodingSpeedOverQuality)으로 열면 83장까지 된다.
#pragma once

#include <cstdint>

namespace goyo::core::fasthevc {

constexpr const char *kId = "goyo_hevc_fast";

// 인코더 종류를 등록한다 (obs 시작 뒤 한 번). 하드웨어가 없으면 등록하지 않는다
void registerEncoder();
// 이 크기 · 프레임 속도는 보통 인코더로 따라가지 못한다 (4K에서 1초 45장 이상)
bool needed(uint32_t width, uint32_t height, uint32_t fpsNum, uint32_t fpsDen);

} // namespace goyo::core::fasthevc
