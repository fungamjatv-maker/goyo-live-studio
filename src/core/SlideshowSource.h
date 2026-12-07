// SPDX-License-Identifier: GPL-2.0-or-later
// 슬라이드쇼 소스 "goyo_slideshow" (PowerPoint · Photos 입력, D-061).
// OBS image-source의 슬라이드쇼에는 원하는 장으로 바로 가는 기능이 없고, 설정을 바꾸면 첫 장으로 돌아가며,
// 전환 중에 누른 넘김이 무시되므로 vMix처럼 동작하는 소스를 따로 만든다.
// 설정: files [{value}], interval_ms, effect (cut·fade·slide·wipe), effect_ms,
// fit (inside = 비율 유지 · fill = 꽉 채우고 넘치면 자름 · stretch = 늘림), black_borders, loop, auto
#pragma once

#include <obs.hpp>

#include <atomic>
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace goyo::core::slideshow {

constexpr const char *kSourceId = "goyo_slideshow";

// libobs 시작 뒤 한 번 호출
void registerSource();

struct Slide; // 읽은 그림 한 장

class Show {
public:
	explicit Show(obs_data_t *settings);
	~Show();
	Show(const Show &) = delete;
	Show &operator=(const Show &) = delete;

	// ---- 어느 스레드에서나 ----
	// 한 장 앞·뒤로. 반복이 켜져 있으면 끝에서 처음으로 이어지고, 꺼져 있으면 끝에서 멈춘다
	void step(int delta);
	void goTo(int index);
	int index() const;
	int count() const;
	std::vector<std::string> files() const;
	bool isAuto() const;
	void setAuto(bool on);
	// 읽어 둔 그림을 버린다 (같은 이름의 파일이 바뀌었을 때)
	void invalidate();
	void update(obs_data_t *settings);

	// ---- 그래픽 스레드 (libobs가 부름) ----
	void tick(float seconds);
	void render();

private:
	enum class Effect { Cut, Fade, Slide, Wipe };
	enum class Fit { Inside, Fill, Stretch };
	using SlidePtr = std::shared_ptr<Slide>;
	// 비율에 맞춰 놓은 그림 위치 (화면을 0~1로)
	static vec4 fitRect(const Slide *s, Fit fit);

	void loadLoop();
	bool stepLocked(int delta);
	// 지금 필요한 장 번호 (먼저 읽을 순서). mutex_를 잡고 부른다
	std::vector<int> wantedLocked() const;
	void dropCacheLocked(std::vector<SlidePtr> &dropped);

	mutable std::mutex mutex_; // 이 잠금을 쥔 채 그래픽 컨텍스트에 들어가지 않는다 (그림 해제도 잠금 밖에서)
	std::condition_variable wake_;
	std::vector<std::string> files_;
	std::map<int, SlidePtr> cache_;
	uint64_t generation_ = 0; // 파일 목록이 바뀔 때마다 +1
	int target_ = 0;
	bool backward_ = false; // 이전 장으로 가는 중 (Slide·Wipe 방향)
	bool auto_ = false;
	bool autoSetting_ = false; // 설정에 마지막으로 적혀 있던 값
	bool loop_ = false;
	bool borders_ = true;
	Fit fit_ = Fit::Inside;
	bool resetTimer_ = false;
	Effect effect_ = Effect::Fade;
	float interval_ = 2.0f;
	float duration_ = 0.5f;
	bool quit_ = false;
	std::thread loader_;

	// 그래픽 스레드만 쓴다
	SlidePtr current_, previous_; // previous_가 있으면 전환 중
	float progress_ = 1.0f;       // 전환 진행 0~1
	float elapsed_ = 0.0f;        // 지금 장을 보여 준 시간 (초)
	Effect activeEffect_ = Effect::Cut;
	float activeDuration_ = 0.0f;
	bool activeBackward_ = false;
	bool drawBorders_ = true;
	Fit drawFit_ = Fit::Inside;
	gs_texture_t *blank_ = nullptr;
	gs_effect_t *shader_ = nullptr;
};

// 소스의 Show (소스가 살아 있는 동안 유효)
Show *showOf(obs_source_t *source);

} // namespace goyo::core::slideshow
