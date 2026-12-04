// SPDX-License-Identifier: GPL-2.0-or-later
// 입력 하나의 오디오 처리 (vMix 입력 "오디오 설정" 창, D-054·D-055).
// 우리 코드로 만든 libobs 오디오 필터 두 개를 입력 내용 소스 맨 앞과 맨 뒤에 붙인다:
//   앞(goyo_input_pre) : 처리 전 미터 → 채널(스테레오/왼쪽만/오른쪽만/좌우 따로) + 채널 믹서(L·R 볼륨) → 채널별 미터
//   (2차: 노이즈 게이트 → EQ → 컴프레서 가 이 사이에 들어온다)
//   뒤(goyo_input_post): 게인(dB) → 자동 게인 → 처리 후 미터
// 그 뒤 libobs 소스 볼륨(입력 페이더 × 버스 M × 마스터)과 싱크 보정 지연이 이어진다.
// 필터는 오디오 스레드에서 돌고, 설정과 미터는 원자 변수로만 주고받는다 (잠금 없음).
#pragma once

#include <obs.h>

#include <atomic>

namespace goyo::core {

enum class ChannelMode { Stereo, MonoLeft, MonoRight, SeparateMono };

// 입력 오디오 설정 (프로젝트에 저장)
struct AudioOptions {
	ChannelMode channel = ChannelMode::Stereo;
	float channelGain[2] = {1.0f, 1.0f}; // 채널 믹서 L·R 볼륨 (배율 0~1)
	float gainDb = 0.0f;                 // 게인 0 ~ +24 dB (소리 키우기)
	bool autoGain = false;               // 자동 게인
	int delayMs = 0;                     // 이 입력만 늦추기 0 ~ 1000 ms
	float busGain[3] = {1.0f, 1.0f, 1.0f}; // 버스 믹서: M·A·B로 보내는 양 (배율 0~1)
	float headphones = 1.0f;             // 이 입력의 헤드폰 볼륨 (배율 0~1)
	bool visibleInMixer = true;          // 믹서에 보이기
	bool soloPfl = false;                // 솔로를 페이더 앞(PFL)으로 듣기 (끄면 AFL)

	static constexpr float kMaxGainDb = 24.0f;
	static constexpr int kMaxDelayMs = 1000;
};

namespace input_audio {

const char *channelKey(ChannelMode mode); // 프로젝트 파일 문자열
bool channelFromKey(const char *key, ChannelMode &mode);

// 앞 필터 상태
struct PreState {
	std::atomic<int> channel{int(ChannelMode::Stereo)};
	std::atomic<float> channelGain[2] = {1.0f, 1.0f};
	std::atomic<float> inPeak[2] = {0.0f, 0.0f};      // 처리 전 (읽으면 0으로)
	// 채널 믹서 볼륨 뒤, 채널별 (섞기 전). 읽는 곳이 둘(믹서 스트립·오디오 설정 창)이라 따로 둔다
	std::atomic<float> channelPeak[2][2] = {{0.0f, 0.0f}, {0.0f, 0.0f}};
};

// 뒤 필터 상태
struct PostState {
	std::atomic<float> gain{1.0f};    // 게인 배율
	std::atomic<bool> autoGain{false};
	std::atomic<float> outPeak[2] = {0.0f, 0.0f}; // 처리 후 (페이더 전)
	std::atomic<float> agcDb{0.0f};               // 자동 게인이 지금 더하는 dB (표시용)
	float agcEnv = 0.0f;   // 오디오 스레드 전용
	float agcGain = 1.0f;  // 오디오 스레드 전용
};

obs_source_t *createPre();  // 호출자가 해제
obs_source_t *createPost(); // 호출자가 해제
PreState *preOf(obs_source_t *filter);
PostState *postOf(obs_source_t *filter);

// 원자 피크를 꺼내며 0으로 (배율)
float takePeak(std::atomic<float> &slot);

} // namespace input_audio
} // namespace goyo::core
