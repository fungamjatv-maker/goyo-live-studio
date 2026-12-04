// SPDX-License-Identifier: GPL-2.0-or-later
// 출력 장치 자체의 볼륨 (헤드폰 볼륨 다이얼, D-036).
// libobs 모니터링은 소스 볼륨만 쓰고 모니터링 전용 볼륨이 없어서, 헤드폰으로 고른 장치의 볼륨을 직접 바꾼다.
// id: libobs 모니터링 장치 id (macOS = CoreAudio 장치 UID, Windows = WASAPI 엔드포인트 id, "default" = 시스템 기본 출력)
#pragma once

#include <string>

namespace goyo::core {

// 장치 볼륨 0.0 ~ 1.0. 장치가 없거나 볼륨 조절을 지원하지 않으면 false
bool getDeviceVolume(const std::string &id, float &volume);
bool setDeviceVolume(const std::string &id, float volume);

} // namespace goyo::core
