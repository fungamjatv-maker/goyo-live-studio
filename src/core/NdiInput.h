// SPDX-License-Identifier: GPL-2.0-or-later
// NDI 입력 (vMix NDI / Desktop Capture의 Network, D-098): 네트워크의 NDI 화면과 소리를 받는 소스 "goyo_ndi_input".
// - 런타임은 NDI 출력과 같은 것을 쓴다 (core/NdiOutput). 없으면 검은 화면이고, 앱은 그대로 동작한다
// - 보내는 쪽 시계가 우리와 조금씩 달라도 오래 맞도록, 보낸 시각을 우리 시계로 옮겨 화면과 소리에 똑같이 쓴다.
//   NDI의 FrameSync는 화면과 소리를 따로 맞춰 어긋남이 -32 ~ +49 ms로 오락가락해 쓰지 않는다 (잰 값 D-098)
// - 보내는 쪽이 꺼지면 마지막 화면이 남고, 같은 이름으로 다시 나타나면 저절로 이어진다
#pragma once

#include <obs.hpp>

#include <atomic>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace goyo::core::ndi {

constexpr const char *kInputId = "goyo_ndi_input";
// 소스 설정
constexpr const char *kSourceName = "ndi_name";          // "컴퓨터 이름 (화면 이름)"
constexpr const char *kLowBandwidth = "low_bandwidth";   // 작은 화면으로 받기
constexpr const char *kAudioOnly = "audio_only";

// obs_startup 뒤 한 번 (ObsCore)
void registerInput();
// NDI 런타임을 내리기 전에 (ObsCore): 네트워크 찾기를 끝낸다
void closeFinder();

// 지금 네트워크에 보이는 이름 (이 컴퓨터 포함). 처음 부르면 찾기를 시작하므로 조금 뒤에 다시 부른다
std::vector<std::string> sourceNames();

// 보내는 쪽에 방송 중 · 준비 중을 알린다 (카메라의 빨간 불). 바뀔 때만 보낸다
void setTally(obs_source_t *source, bool program, bool preview);

// 입력 선택 창: 보이는 이름과 작은 그림. 그림은 뒤에서 하나씩 받아 온다
class Browser {
public:
	struct Picture {
		int width = 0, height = 0;
		std::vector<uint8_t> bgrx; // 줄 간격 = width * 4
		uint64_t takenNs = 0;      // 0 = 아직 못 받음
	};
	Browser();
	~Browser();
	Browser(const Browser &) = delete;
	Browser &operator=(const Browser &) = delete;

	// 이름 순서. 바뀐 것이 없으면 false
	bool take(std::map<std::string, Picture> &out, uint64_t &version) const;

private:
	void run();
	bool grab(const std::string &name, Picture &picture) const;

	mutable std::mutex mutex_;
	std::map<std::string, Picture> sources_;
	uint64_t version_ = 1;
	std::atomic<bool> stop_{false};
	std::thread thread_;
};

} // namespace goyo::core::ndi
