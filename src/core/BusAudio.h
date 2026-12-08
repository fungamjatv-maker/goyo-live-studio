// SPDX-License-Identifier: GPL-2.0-or-later
// 버스(MASTER · BUS A ~ D · 헤드폰) 소리 처리 (vMix 버스 "Audio Settings", D-072).
// libobs에는 다 섞인 트랙을 고치는 자리가 없다. 그래서 libobs 공개 API(audio_output_open)로 우리 오디오 출력을 하나 열고,
// libobs 트랙 1~6을 받아 처리한 뒤 이 출력으로 내보낸다. 녹화·송출·NDI·DeckLink·장치 출력·미터는 모두 obs_get_audio() 대신 audio()를 쓴다.
//   채널 믹서 → 플러그인 → 노이즈 게이트 → EQ → 컴프레서 → 게인 → 자동 게인 → 지연 → 버스 페이더
// A ~ D를 먼저 처리하고, Master로 보내기(M)를 켠 버스를 MASTER와 헤드폰에 더한 뒤 그 둘을 처리한다 (D-081).
// 블록의 시각(timestamp)은 libobs가 준 그대로 넘기므로 영상과의 싱크는 바뀌지 않는다.
// 공개 함수는 메인 스레드에서 부른다. 설정·미터는 원자 변수, 두 오디오 스레드 사이의 블록 줄만 잠금으로 보호한다.
#pragma once

#include "core/InputAudio.h"

#include <obs.h>

#include <array>
#include <atomic>
#include <deque>
#include <mutex>
#include <vector>

namespace goyo::core {

class BusAudio {
public:
	static constexpr int kMixes = AudioOptions::kBuses + 1; // MASTER, BUS A ~ D, 헤드폰 (= libobs 트랙 1~6)
	static constexpr int kHeadphones = kMixes - 1;
	static_assert(kMixes <= MAX_AUDIO_MIXES);

	BusAudio();
	~BusAudio();
	BusAudio(const BusAudio &) = delete;
	BusAudio &operator=(const BusAudio &) = delete;

	// 처리가 끝난 소리. 우리 출력이 없으면 obs_get_audio()
	static audio_t *audio();

	void setOptions(int mix, const AudioOptions &options);
	// 페이더 (배율). 갑자기 끊기지 않게 한 블록(약 21 ms)에 걸쳐 바뀐다
	void setVolume(int mix, float mul);
	// Fade To Black의 소리: 페이더와 따로 ms에 걸쳐 0 또는 1로 (MASTER · 헤드폰)
	void fadeTo(int mix, float level, int ms);
	// 헤드폰을 따로 처리하지 않고 MASTER 결과를 그대로 낸다
	void setHeadphonesFollowMaster(bool on) { followMaster_ = on; }
	// 이 버스의 결과(페이더 뒤)를 MASTER와 헤드폰에도 더한다
	void setToMaster(int mix, bool on) { mixes_[size_t(mix)].toMaster = on; }
	// 솔로 중에는 헤드폰에 버스를 더하지 않는다
	void setHeadphonesSolo(bool on) { solo_ = on; }
	PluginChain &plugins(int mix) { return mixes_[size_t(mix)].post.plugins; }

	// 마지막으로 읽은 뒤의 최대값 (배율). reader: 0 = 믹서 스트립, 1 = 설정 창, 2 = MultiView
	void takePre(int mix, float &left, float &right);
	void takeChannels(int mix, float &left, float &right);
	void takePost(int mix, int reader, float &left, float &right);
	float takeAlert(); // MASTER, 소리 경고용
	const input_audio::PostState &state(int mix) const { return mixes_[size_t(mix)].post; }

private:
	struct Mix {
		input_audio::PreState pre;
		input_audio::PostState post;
		std::atomic<float> volume{1.0f};
		std::atomic<float> fade{1.0f}, fadeStep{1.0f}; // 목표, 샘플마다 바뀌는 양
		std::atomic<size_t> delayFrames{0};
		std::atomic<bool> toMaster{false};
		std::atomic<float> outPeak[3][2] = {{0.0f, 0.0f}, {0.0f, 0.0f}, {0.0f, 0.0f}};
		// 아래는 libobs 오디오 스레드 전용
		float volumeNow = 1.0f, fadeNow = 1.0f;
		float toMasterNow = 0.0f, toHeadphonesNow = 0.0f;
		std::vector<float> delay[2];
		size_t delayPos = 0;
	};
	struct Block {
		uint64_t timestamp = 0;
		float samples[kMixes][MAX_AUDIO_CHANNELS][AUDIO_OUTPUT_FRAMES];
	};

	// libobs 오디오 스레드: 트랙 하나가 한 블록 섞일 때마다 (트랙 순서대로)
	static void captured(void *param, size_t mix, struct audio_data *data);
	void process(int mix);
	// from의 소리를 to에 더한다. 한 블록에 걸쳐 now → goal로 바뀐다
	void add(int from, int to, float &now, float goal);
	// 우리 출력의 스레드: 블록 하나를 꺼내 준다
	static bool deliver(void *param, uint64_t start, uint64_t end, uint64_t *timestamp, uint32_t active,
			    struct audio_output_data *mixes);

	audio_t *out_ = nullptr; // 소유
	uint32_t rate_ = 48000;
	int channels_ = 2;
	std::array<Mix, kMixes> mixes_;
	std::atomic<float> alert_{0.0f};
	std::atomic<bool> followMaster_{false}, solo_{false};

	Block work_; // libobs 오디오 스레드 전용
	int filled_ = 0;
	std::mutex mutex_;
	std::deque<Block> queue_;
};

} // namespace goyo::core
