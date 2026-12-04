// SPDX-License-Identifier: GPL-2.0-or-later
// 입력 하나의 L/R 피크 레벨 측정.
// vMix처럼 입력 미터는 "입력 페이더 뒤" 레벨이다 (마스터 볼륨·마스터 음소거와 상관없음, D-044).
// 그래서 obs_volmeter(소스 볼륨 = 페이더 × 마스터 기준) 대신 입력 소스의 오디오 콜백에서 원래 피크를 재고,
// 읽을 때 페이더 배율을 곱한다. 입력이 음소거면 무음으로 보인다.
// 오디오 스레드는 원자 변수에만 쓰고, UI는 타이머로 takePeaks()를 읽는다 (UI 직접 접근 없음).
#pragma once

#include <obs.h>

#include <atomic>

namespace goyo::core {

class Input;

class AudioMeter {
public:
	static constexpr float kSilenceDb = -100.0f;

	AudioMeter() = default;
	~AudioMeter();

	AudioMeter(const AudioMeter &) = delete;
	AudioMeter &operator=(const AudioMeter &) = delete;

	// 메인 스레드에서 호출. nullptr이면 분리
	void attach(Input *input);

	// 마지막 읽은 뒤의 최대 피크(dBFS, 페이더 뒤)를 돌려주고 초기화한다
	void takePeaks(float &leftDb, float &rightDb);

private:
	static void captured(void *param, obs_source_t *source, const struct audio_data *data, bool muted);

	obs_source_t *source_ = nullptr; // 콜백을 붙인 소스 (참조는 Input이 가짐)
	Input *input_ = nullptr;         // 메인 스레드에서만 사용
	std::atomic<float> left_{0.0f};  // 원래 피크 (배율, 0~)
	std::atomic<float> right_{0.0f};
	int channels_ = 2;
};

} // namespace goyo::core
