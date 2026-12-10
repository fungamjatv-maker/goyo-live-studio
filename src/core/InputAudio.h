// SPDX-License-Identifier: GPL-2.0-or-later
// 입력 하나의 오디오 처리 (vMix 입력 "오디오 설정" 창, D-054·D-055).
// 우리 코드로 만든 libobs 오디오 필터 두 개를 입력 내용 소스 맨 앞과 맨 뒤에 붙인다:
//   앞(goyo_input_pre) : 처리 전 미터 → 채널(스테레오/왼쪽만/오른쪽만/좌우 따로) + 채널 믹서(L·R 볼륨) → 채널별 미터
//   뒤(goyo_input_post): 플러그인 (D-073) → 노이즈 게이트 → EQ → 컴프레서 (D-071) → 게인(dB) → 자동 게인 → 처리 후 미터
// 그 뒤 libobs 소스 볼륨(입력 페이더 × 버스 M)과 싱크 보정 지연이 이어진다.
// 필터는 오디오 스레드에서 돌고, 설정과 미터는 원자 변수로만 주고받는다 (잠금 없음).
#pragma once

#include "core/AudioPlugins.h"

#include <obs.h>

#include <array>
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
	static constexpr int kBuses = 5;     // MASTER, BUS A ~ D
	std::array<float, kBuses> busGain = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f}; // 버스 믹서: 버스마다 보내는 양 (배율 0~1)
	float headphones = 1.0f;             // 이 입력의 헤드폰 볼륨 (배율 0~1)
	bool visibleInMixer = true;          // 믹서에 보이기
	bool soloPfl = false;                // 솔로를 페이더 앞(PFL)으로 듣기 (끄면 AFL)

	// EQ 10밴드 (가운데 주파수는 kEqHz, ±12 dB), 컴프레서, 노이즈 게이트 (D-071)
	bool eqOn = false;
	std::array<float, 10> eqDb{};
	bool compOn = false;
	float compRatio = 1.0f;      // n:1
	float compThreshold = -18.0f; // dB
	bool gateOn = false;
	float gateThreshold = -100.0f; // dB

	// 노이즈 제거 (D-119): OBS 공식 noise_suppress 필터. 0 끔, 1 AI(RNNoise), 2 가벼움(Speex)
	int denoise = 0;
	int denoiseLevel = -30; // Speex 줄이는 정도 (dB, -60 ~ -5)
	// 자동 덕킹 (D-119): duckVoice 입력이 말하면 duckMusic 입력이 duckAmountDb만큼 작아진다
	bool duckVoice = false;
	float duckThresholdDb = -40.0f; // 이 크기를 넘으면 말하는 중 (dBFS)
	bool duckMusic = false;
	float duckAmountDb = -15.0f;    // 얼마나 줄일지 (dB)

	static constexpr std::array<int, 10> kEqHz = {31, 62, 125, 250, 500, 1000, 2000, 4000, 8000, 16000};
	static constexpr float kMaxEqDb = 12.0f;
	static constexpr float kMaxRatio = 20.0f;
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
	PluginChain plugins; // 목록은 메인 스레드에서 바꾸고, 필터를 떼기 전에 메인 스레드에서 비운다
	std::atomic<bool> eqOn{false}, compOn{false}, gateOn{false};
	std::array<std::atomic<float>, 10> eqDb{};
	std::atomic<float> compRatio{1.0f}, compThreshold{-18.0f}, gateThreshold{-100.0f};
	std::atomic<float> compDb{0.0f};     // 컴프레서가 지금 줄이는 dB (표시용)
	std::atomic<bool> gateOpen{true};    // (표시용)
	// 아래는 오디오 스레드 전용
	struct Biquad {
		float db = 0.0f; // 계수를 만든 값
		float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
		float z1[2] = {}, z2[2] = {};
	};
	std::array<Biquad, 10> eq;
	float compEnv = 0.0f;
	float gateEnv = 0.0f, gateGain = 1.0f;
	int gateHold = 0;

	// 자동 덕킹 (D-119)
	obs_source_t *context = nullptr; // 이 필터 (부모 입력의 음소거 · 페이더를 본다)
	std::atomic<bool> duckVoice{false}, duckMusic{false};
	std::atomic<float> duckThreshold{0.01f}; // 배율 (RMS)
	std::atomic<float> duckAmount{0.178f};   // 배율
	std::atomic<float> duckDb{0.0f};         // 지금 줄이는 dB (표시용)
	std::atomic<bool> speaking{false};       // 이 목소리 입력이 지금 말하는 중 (표시용)
	float duckGain = 1.0f;                   // 오디오 스레드 전용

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

// 소리 처리 (오디오 스레드). 입력 필터와 버스(BusAudio)가 함께 쓴다. r은 없을 수 있다 (모노)
void processPre(PreState *st, float *l, float *r, uint32_t n);
void processPost(PostState *st, float **ch, int count, uint32_t n, float rate);
// 설정을 처리 상태에 넣기 (둘 다 없을 수 있다)
void configure(PreState *pre, PostState *post, const AudioOptions &options);
// 범위를 벗어난 값을 맞춘다
AudioOptions limited(AudioOptions options);
// 프로젝트 파일
void save(obs_data_t *item, const AudioOptions &options);
AudioOptions load(obs_data_t *item);

// 최대값 남기기
void keepPeak(std::atomic<float> &slot, float value);
// 원자 피크를 꺼내며 0으로 (배율)
float takePeak(std::atomic<float> &slot);

} // namespace input_audio
} // namespace goyo::core
