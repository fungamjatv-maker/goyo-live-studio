// SPDX-License-Identifier: GPL-2.0-or-later
// obs_display 하나를 감싼 실시간 모니터 (PREVIEW / PROGRAM 화면).
// UI는 네이티브 창 핸들(macOS: NSView*, Windows: HWND)만 넘기고 libobs는 직접 다루지 않는다.
#pragma once

#include <obs.hpp>

#include <atomic>
#include <cstdint>
#include <mutex>

namespace goyo::core {

class Input;

class VideoMonitor {
public:
	enum class Mode {
		Source,       // 지정한 입력 하나를 그린다 (PREVIEW)
		ProgramOutput // 출력 채널(프로그램 최종 화면)을 그린다 (PROGRAM)
	};

	explicit VideoMonitor(Mode mode);
	~VideoMonitor();

	VideoMonitor(const VideoMonitor &) = delete;
	VideoMonitor &operator=(const VideoMonitor &) = delete;

	// 메인 스레드에서 호출. cx/cy는 실제 픽셀 크기
	bool create(void *nativeView, uint32_t cx, uint32_t cy);
	void destroy();
	bool isCreated() const { return display_ != nullptr; }
	void resize(uint32_t cx, uint32_t cy);
	void updateColorSpace();

	// Source 모드에서 그릴 입력 (nullptr이면 검은 화면)
	void setInput(Input *input);
	void setSafeAreasVisible(bool visible) { safeAreas_ = visible; }
	bool safeAreasVisible() const { return safeAreas_; }
	// 화면 안의 픽셀 위치(px,py; 화면 크기 cx×cy)를 캔버스 좌표로 바꾼다.
	// 그림이 그려진 영역 밖이면 false (웹 브라우저 입력 조작용, D-051)
	static bool mapToCanvas(double px, double py, uint32_t cx, uint32_t cy, double &x, double &y);

private:
	static void draw(void *param, uint32_t cx, uint32_t cy);
	void drawSafeAreas(float baseCX, float baseCY);

	Mode mode_;
	obs_display_t *display_ = nullptr;

	std::mutex sourceMutex_; // 렌더 스레드와 메인 스레드가 함께 접근
	OBSSource source_;
	std::atomic<bool> safeAreas_{false};
};

} // namespace goyo::core
