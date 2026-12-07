// SPDX-License-Identifier: GPL-2.0-or-later
// 실시간 입력(카메라·화면 캡처)용 부품 (D-062)
// - FreezeFilter: vMix Live Pause. 켜는 순간의 화면을 붙잡아 보여 준다. 원래 신호와 소리는 계속 들어온다
// - AudioFeed: 카메라 소리를 다른 오디오 장치에서 받아 카메라 소스에 넣어 준다 (vMix Camera의 Audio Device)
#pragma once

#include <obs.hpp>

#include <cstdint>
#include <string>

namespace goyo::core::live {

// 장면 소스에 붙이는 필터 (호출자가 해제). 만든 뒤에는 멈추지 않은 상태
obs_source_t *createFreeze();
void setFrozen(obs_source_t *filter, bool frozen);
bool isFrozen(obs_source_t *filter);

// 시험용 장치 ID: 오디오 장치 대신 싱크 시험 신호의 소리를 쓴다 (--camera-test)
inline constexpr const char *kTestAudioId = "goyo-test-tone";

// 소스가 지금 그리는 화면의 지문 (시험용: 화면이 움직이는지 확인). 실패하면 0
uint64_t frameHash(obs_source_t *source);

class AudioFeed {
public:
	// target: 소리를 받을 소스. 이 개체가 사라질 때까지 살아 있어야 한다
	AudioFeed(obs_source_t *target, const std::string &deviceId);
	~AudioFeed();
	AudioFeed(const AudioFeed &) = delete;
	AudioFeed &operator=(const AudioFeed &) = delete;

	const std::string &deviceId() const { return deviceId_; }

private:
	static void onAudio(void *param, obs_source_t *source, const audio_data *data, bool muted);

	obs_source_t *target_; // 빌린 포인터
	std::string deviceId_;
	OBSSourceAutoRelease capture_; // 어느 장면에도 넣지 않으므로 직접 섞이지 않는다
};

} // namespace goyo::core::live
