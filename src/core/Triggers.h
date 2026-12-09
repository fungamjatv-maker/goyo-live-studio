// SPDX-License-Identifier: GPL-2.0-or-later
// vMix Triggers: 입력에 일이 생기면 동작을 실행한다. 출력에 올라간 영상의 자동 재생 · 일시정지도 맡는다 (D-064)
// 메인 스레드 타이머(50 ms)가 tick()을 부른다
#pragma once

#include "core/Macros.h"

#include <map>
#include <set>
#include <vector>

namespace goyo::core {

class Triggers {
public:
	enum class Event {
		TransitionIn,  // 출력에 올라가기 시작할 때
		TransitionOut, // 출력에서 내려간 뒤
		OverlayIn,
		OverlayOut,
		Completion,        // 영상이 끝났을 때
		PlaybackTime,      // 재생 시간이 timeMs를 지날 때
		PlaybackRemaining, // 남은 시간이 timeMs보다 적어질 때
		CountdownCompleted, // 자막의 카운트다운이 끝났을 때
	};
	static constexpr int kEventCount = 8;
	static const char *eventLabel(Event e); // vMix 이름 (OnTransitionIn …). 저장에도 쓴다
	static bool eventFromLabel(const std::string &label, Event &e);
	static bool needsTime(Event e) { return e == Event::PlaybackTime || e == Event::PlaybackRemaining; }

	struct Trigger {
		Event event = Event::TransitionIn;
		int timeMs = 0; // 재생 시간 · 남은 시간
		Macros::Step step;
		int delayMs = 0; // 최대 30초
	};
	static constexpr int kMaxDelayMs = 30000;

	explicit Triggers(Studio &studio) : studio_(studio) {}

	const std::vector<Trigger> &of(const Input *input) const;
	void set(const Input *input, std::vector<Trigger> triggers);
	void forgetInput(const Input *input);
	void clear();
	void tick();
	void countdownCompleted(Input *input) { fire(input, Event::CountdownCompleted); }

private:
	struct State {
		bool primed = false; // 처음 한 번 멈춰 둠 (첫 화면만 보이게)
		bool ended = false;
		int64_t time = 0;
	};
	void fire(Input *input, Event event);
	void activated(Input *input);
	void deactivated(Input *input);

	Studio &studio_;
	std::map<const Input *, std::vector<Trigger>> triggers_;
	std::map<const Input *, State> states_;
	Input *active_ = nullptr;
	Input *started_ = nullptr; // 전환 중에 이미 올라감을 처리한 입력
	std::vector<Input *> overlays_;
	std::vector<Input *> layers_; // 출력·오버레이에 올라간 입력의 레이어로 함께 나가는 입력 (자동 재생 대상)
};

} // namespace goyo::core
