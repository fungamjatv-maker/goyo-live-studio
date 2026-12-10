// SPDX-License-Identifier: GPL-2.0-or-later
// obs_display 하나를 감싼 실시간 모니터 (PREVIEW / PROGRAM 화면).
// UI는 네이티브 창 핸들(macOS: NSView*, Windows: HWND)만 넘기고 libobs는 직접 다루지 않는다.
#pragma once

#include "core/Picture.h"

#include <obs.hpp>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <optional>

namespace goyo::core {

class Input;
class MultiView;

class VideoMonitor {
public:
	enum class Mode {
		Source,        // 지정한 입력 하나를 그린다 (PREVIEW)
		ProgramOutput, // 출력 채널(프로그램 최종 화면)을 그린다 (PROGRAM)
		Multi          // MultiView를 그린다 (D-079)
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
	// tile: 타일에 보이는 화면 (Mix 입력은 프리뷰와 출력을 나란히, D-083)
	void setInput(Input *input, bool tile = false);
	// Multi 모드: create() 전에 정하고, destroy()할 때까지 살아 있어야 한다
	void setMultiView(MultiView *view) { multi_ = view; }
	void setSafeAreasVisible(bool visible) { safeAreas_ = visible; }
	// Source 모드: 입력이 아닌 소스를 그린다 (세로 화면, D-113)
	void setSource(obs_source_t *source);
	// 그릴 화면 크기 (0 = 메인 캔버스 크기). 세로 화면 = 1080x1920
	void setCanvasSize(uint32_t cx, uint32_t cy)
	{
		canvasCX_ = cx;
		canvasCY_ = cy;
	}
	// 쇼츠 앱 화면이 가리는 곳 (오른쪽 단추 · 아래 제목 · 위 상태 줄) 표시. 송출에는 나가지 않는다
	void setShortsGuides(bool on) { shortsGuides_ = on; }
	bool safeAreasVisible() const { return safeAreas_; }
	// 화면 안의 픽셀 위치(px,py; 화면 크기 cx×cy)를 캔버스 좌표로 바꾼다.
	// 그림이 그려진 영역 밖이면 false (웹 브라우저 입력 조작용, D-051)
	static bool mapToCanvas(double px, double py, uint32_t cx, uint32_t cy, double &x, double &y);
	// 입력 설정 창: 고른 레이어의 테두리 (nullptr = 없음)와 보기 배율 (1 = 화면 전체, 작으면 화면 밖도 보임)
	void setOutline(const Placement *place);
	void setViewZoom(float zoom) { viewZoom_ = zoom; }
	// mapToCanvas와 같지만 보기 배율을 따르고, 화면 밖이어도 좌표를 준다 (돌려주는 값 = 화면 안인지)
	bool toCanvas(double px, double py, uint32_t cx, uint32_t cy, double &x, double &y) const;

private:
	static void draw(void *param, uint32_t cx, uint32_t cy);
	void drawSafeAreas(float baseCX, float baseCY);
	void drawShortsGuides(float baseCX, float baseCY);
	void drawOutline(const Placement &p, float baseCX, float baseCY, float zoom);

	Mode mode_;
	obs_display_t *display_ = nullptr;
	std::atomic<MultiView *> multi_{nullptr};

	std::mutex sourceMutex_; // 렌더 스레드와 메인 스레드가 함께 접근
	OBSSource source_;
	std::atomic<bool> safeAreas_{false};
	std::atomic<float> viewZoom_{1.0f};
	std::atomic<uint32_t> canvasCX_{0}, canvasCY_{0};
	std::atomic<bool> shortsGuides_{false};
	std::optional<Placement> outline_; // sourceMutex_
};

} // namespace goyo::core
