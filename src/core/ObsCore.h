// SPDX-License-Identifier: GPL-2.0-or-later
// libobs 초기화·종료를 담당하는 엔진 진입점.
// UI(Qt)에 의존하지 않으며, ui 계층은 이 공개 인터페이스만 사용한다.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace goyo::core {

struct VideoSettings {
	uint32_t baseWidth = 1920;
	uint32_t baseHeight = 1080;
	uint32_t outputWidth = 1920;
	uint32_t outputHeight = 1080;
	uint32_t fpsNum = 30;
	uint32_t fpsDen = 1;
	// vMix의 50i · 59.94i · 60i (D-087). fps는 1초의 필드 수이고 화면은 그 속도로 그린다. NDI가 두 장을 한 프레임으로 엮어 보낸다
	bool interlaced = false;
	bool operator==(const VideoSettings &) const = default;
	// 앱 설정에 저장 (Settings > Display, D-068). 다음에 켤 때 쓴다
	static VideoSettings load();
	void save() const;
	bool canInterlace() const; // 1920x1080, 50 이상
	std::string label() const; // "1080p30", "1080i59.94"
	static VideoSettings current(); // 지금 libobs가 쓰는 값
};

struct AudioSettings {
	uint32_t sampleRate = 48000;
	uint32_t channels = 2; // 현재는 스테레오만 사용
};

struct StartupResult {
	bool ok = false;
	std::string error; // 실패 시 사용자에게 보여줄 메시지
};

class ObsCore {
public:
	ObsCore() = default;
	~ObsCore();

	ObsCore(const ObsCore &) = delete;
	ObsCore &operator=(const ObsCore &) = delete;

	// libobs 시작 → 오디오/비디오 초기화 → 코어 모듈 로드.
	// 반드시 UI 스레드(메인 스레드)에서 호출한다.
	StartupResult startup(const VideoSettings &video, const AudioSettings &audio);

	// 켜 둔 채 출력 크기 · 프레임 속도를 바꾼다 (D-086). 녹화 · 송출 · NDI 중이면 실패하고 그대로 둔다.
	// 크기가 바뀌면 입력의 배치는 부른 쪽이 다시 만든다 (프로젝트 다시 열기)
	static bool applyVideo(const VideoSettings &video, std::string &error);

	// 모든 libobs 객체가 해제된 뒤 호출해야 한다. 여러 번 호출해도 안전.
	void shutdown();

	bool isRunning() const { return running_; }

	static std::string libobsVersion();
	// 웹 브라우저 입력의 하드웨어 가속 (OBS Studio의 BrowserHWAccel과 같음, 기본 켬). 다음 시작부터 적용
	static bool browserHardwareAcceleration();
	static void setBrowserHardwareAcceleration(bool on);
	// 로드된 모듈 이름 목록 (예: "obs-ffmpeg")
	static std::vector<std::string> loadedModules();

private:
	bool running_ = false;
};

} // namespace goyo::core
