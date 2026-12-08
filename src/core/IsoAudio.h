// SPDX-License-Identifier: GPL-2.0-or-later
// 입력 하나의 소리만 내는 오디오 출력 (vMix MultiCorder "Audio: Input", D-080).
// libobs 트랙은 6개뿐이라 입력마다 트랙을 줄 수 없다. 그래서 입력의 소리를 오디오 콜백으로 받아 쌓아 두고,
// 우리 오디오 출력(audio_output_open)을 하나 열어 프로그램 소리와 같은 시각의 블록으로 내보낸다.
// 페이더·음소거·AFV와 상관없이 입력의 소리가 들어간다 (오디오 설정의 EQ 등은 적용된 뒤). 소리가 없는 동안은 무음.
#pragma once

#include <obs.hpp>

#include <deque>
#include <mutex>
#include <vector>

namespace goyo::core {

class IsoAudio {
public:
	// content: 소리를 내는 소스. nullptr이면 무음
	explicit IsoAudio(obs_source_t *content);
	~IsoAudio();
	IsoAudio(const IsoAudio &) = delete;
	IsoAudio &operator=(const IsoAudio &) = delete;

	audio_t *audio() const { return out_; } // 열지 못했으면 nullptr

private:
	static void captured(void *param, obs_source_t *source, const struct audio_data *data, bool muted);
	static void clock(void *param, size_t mix, struct audio_data *data);
	static bool deliver(void *param, uint64_t start, uint64_t end, uint64_t *timestamp, uint32_t active,
			    struct audio_output_data *mixes);
	uint64_t duration(size_t frames) const { return uint64_t(frames) * 1000000000ULL / rate_; }
	void dropFront(size_t frames);

	OBSSource content_;
	audio_t *out_ = nullptr;
	audio_t *clockFrom_ = nullptr;
	uint32_t rate_ = 48000;
	size_t channels_ = 2;

	std::mutex mutex_; // 아래 모두
	std::vector<std::deque<float>> samples_;
	uint64_t start_ = 0;   // samples_ 첫 샘플의 시각
	uint64_t next_ = 0;    // 다음에 올 소리의 시각 (입력이 준 시각 기준)
	int64_t adjust_ = 0;   // 입력의 시각 → 컴퓨터 시각
	std::deque<uint64_t> times_; // 내보낼 블록의 시각
};

} // namespace goyo::core
