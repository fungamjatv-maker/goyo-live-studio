// SPDX-License-Identifier: GPL-2.0-or-later
// 입력 오디오 채널 처리 (vMix 입력 오디오 설정 "Channel", D-054).
// 우리 코드로 만든 libobs 오디오 필터(goyo_channel_filter)를 입력 내용 소스에 붙인다.
//  - 스테레오: 그대로 (필터를 붙이지 않음)
//  - 왼쪽만 / 오른쪽만: 한쪽 채널을 좌우 양쪽으로
//  - 좌우 따로 (vMix "Separate Mono"): 왼쪽·오른쪽에 꽂은 마이크 두 개를 각각 다른 볼륨으로 조정해 좌우 양쪽으로 섞는다
// 필터는 오디오 스레드에서 돌고, 볼륨은 원자 변수로 주고받는다 (잠금 없음).
#pragma once

#include <obs.h>

#include <atomic>

namespace goyo::core {

enum class ChannelMode { Stereo, MonoLeft, MonoRight, SeparateMono };

namespace channel_filter {

const char *modeKey(ChannelMode mode);           // 프로젝트 파일 문자열
bool modeFromKey(const char *key, ChannelMode &mode);

// 필터 상태 (필터 소스의 데이터). 메인 스레드가 쓰고 오디오 스레드가 읽는다
struct State {
	std::atomic<int> mode{int(ChannelMode::Stereo)};
	std::atomic<float> gain[2] = {1.0f, 1.0f}; // 좌우 따로일 때 채널별 볼륨 (배율)
	std::atomic<float> peak[2] = {0.0f, 0.0f}; // 채널별 볼륨을 곱한 원래 피크 (미터용, 읽으면 0으로)
};

// 필터 소스를 만든다 (호출자가 obs_source_release). 실패하면 nullptr
obs_source_t *create();
// 필터 소스의 상태 (빌린 포인터)
State *stateOf(obs_source_t *filter);

} // namespace channel_filter
} // namespace goyo::core
