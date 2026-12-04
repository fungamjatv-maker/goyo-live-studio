// SPDX-License-Identifier: GPL-2.0-or-later
// 입력 하나의 L/R 피크 레벨 측정 (obs_volmeter).
// 오디오 스레드는 원자 변수에만 쓰고, UI는 타이머로 takePeaks()를 읽는다 (UI 직접 접근 없음).
#pragma once

#include <obs.h>

#include <atomic>

namespace goyo::core {

class Input;

class AudioMeter {
public:
	static constexpr float kSilenceDb = -100.0f;

	AudioMeter();
	~AudioMeter();

	AudioMeter(const AudioMeter &) = delete;
	AudioMeter &operator=(const AudioMeter &) = delete;

	// 메인 스레드에서 호출. nullptr이면 분리
	void attach(Input *input);

	// 마지막 읽은 뒤의 최대 피크(dBFS)를 돌려주고 초기화한다
	void takePeaks(float &leftDb, float &rightDb);

private:
	static void updated(void *param, const float magnitude[MAX_AUDIO_CHANNELS], const float peak[MAX_AUDIO_CHANNELS],
			    const float inputPeak[MAX_AUDIO_CHANNELS]);

	obs_volmeter_t *volmeter_ = nullptr;
	Input *input_ = nullptr; // 메인 스레드에서만 사용
	std::atomic<float> left_{kSilenceDb};
	std::atomic<float> right_{kSilenceDb};
};

} // namespace goyo::core
