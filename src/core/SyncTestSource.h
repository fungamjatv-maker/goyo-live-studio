// SPDX-License-Identifier: GPL-2.0-or-later
// 오디오·비디오 싱크 테스트용 소스 "goyo_sync_test" (6단계, D-026).
// 매초 정각(시작 기준) 뒤 첫 프레임에서 화면 전체가 100 ms 동안 흰색으로 번쩍이고, 그 프레임과 같은 순간 1 kHz 비프가 100 ms 난다.
// 프레임 속도는 마스터와 같다. 설정 fps_num / fps_den을 주면 그 속도의 카메라처럼 낸다.
// unbuffered를 켜면 맥 카메라 플러그인처럼 프레임을 쌓지 않고 바로 보여 준다 (D-095)
// 영상·소리는 같은 시계(os_gettime_ns)의 같은 타임스탬프로 libobs에 넘기므로(비동기 소스),
// 녹화·송출 결과에서 번쩍임과 비프의 시차를 재면 그 경로의 싱크 오차가 된다.
// 화면 아래 막대는 1초 안의 위치(진행)를 보여준다.
#pragma once

namespace goyo::core {

constexpr const char *kSyncTestSourceId = "goyo_sync_test";

// libobs 시작 뒤 한 번 호출 (여러 번 불러도 안전)
void registerSyncTestSource();

} // namespace goyo::core
