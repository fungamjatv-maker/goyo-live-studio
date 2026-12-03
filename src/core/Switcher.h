// SPDX-License-Identifier: GPL-2.0-or-later
// 프리뷰/프로그램 스위처. vMix처럼 전환이 끝나면 프리뷰와 프로그램 입력을 서로 바꾼다.
// 프로그램 = libobs 출력 채널 0에 연결된 전환(transition) 소스.
// 모든 공개 함수는 UI(메인) 스레드에서 호출해야 한다.
#pragma once

#include "core/MainThread.h"

#include <obs.hpp>

#include <functional>
#include <memory>

namespace goyo::core {

class Input;

class Switcher {
public:
	enum class Effect { Cut, Fade, Merge, Wipe };
	enum class FadeStyle { CrossFade, ThroughBlack };
	enum class WipeStyle { LeftToRight, TopToBottom, Diagonal, Iris };

	explicit Switcher(MainThreadPoster post);
	~Switcher();

	Switcher(const Switcher &) = delete;
	Switcher &operator=(const Switcher &) = delete;

	// 효과 사용 가능 여부 (MERGE는 아직 미구현)
	static bool isEffectAvailable(Effect effect) { return effect != Effect::Merge; }

	void setPreview(Input *input);
	Input *preview() const { return preview_; }
	Input *program() const { return program_; }
	// 입력이 삭제되기 전에 호출 (프리뷰/프로그램에서 제거)
	void forgetInput(Input *input);
	// 프로젝트 열기 등: 전환 없이 프로그램/프리뷰 상태를 바로 지정 (FTB·진행 중 전환 해제)
	void restore(Input *program, Input *preview);

	void cut();
	void autoTransition(Effect effect);
	// vMix 입력 버튼의 Cut / Quick Play: 프리뷰를 거치지 않고 이 입력을 바로 프로그램으로 보낸다.
	// 프리뷰는 그대로 둔다 (이 입력이 프리뷰였다면 일반 전환과 같이 프리뷰·프로그램을 바꾼다)
	void sendToProgram(Input *input, Effect effect);
	// 마지막으로 쓴 자동 전환 효과 (QUICK PLAY·입력별 AUTO가 사용)
	Effect lastEffect() const { return lastEffect_; }
	bool isTransitioning() const { return transitioning_ || manualActive_; }

	void setDurationMs(int ms) { durationMs_ = ms; }
	int durationMs() const { return durationMs_; }
	void setFadeStyle(FadeStyle style) { fadeStyle_ = style; }
	FadeStyle fadeStyle() const { return fadeStyle_; }
	void setWipeStyle(WipeStyle style);
	WipeStyle wipeStyle() const { return wipeStyle_; }

	// T-bar: 0.0(현재 프로그램) ~ 1.0(프리뷰로 전환 완료)
	void setManualPosition(float t);
	void releaseManual();
	bool isManualActive() const { return manualActive_; }

	// FTB: 검은 화면으로 페이드, 다시 누르면 원래 프로그램으로 페이드
	void toggleFadeToBlack();
	bool isBlack() const { return black_; }

	// 상태가 바뀌면 메인 스레드에서 호출된다
	std::function<void()> onChanged;

private:
	obs_source_t *transitionFor(Effect effect) const;
	bool activate(obs_source_t *transition);
	bool startTransition(obs_source_t *transition, obs_source_t *target);
	static void videoStopSignal(void *param, calldata_t *data);
	void onTransitionVideoStopped();
	void finishSwitch();
	void notify();

	MainThreadPoster post_;
	std::shared_ptr<int> alive_; // 비동기 콜백이 파괴된 Switcher를 건드리지 않게 하는 토큰

	OBSSourceAutoRelease cut_;
	OBSSourceAutoRelease fade_;
	OBSSourceAutoRelease fadeBlack_;
	OBSSourceAutoRelease wipe_;
	obs_source_t *current_ = nullptr; // 출력 채널 0에 연결된 전환 (위 넷 중 하나, 빌린 포인터)

	Input *preview_ = nullptr;
	Input *program_ = nullptr;
	Input *pending_ = nullptr; // 전환이 끝나면 프로그램이 될 입력
	Input *beforeBlack_ = nullptr;

	bool transitioning_ = false;
	bool manualActive_ = false;
	bool black_ = false;
	bool goingBlack_ = false;
	bool keepPreview_ = false; // sendToProgram: 전환이 끝나도 프리뷰를 바꾸지 않음
	float manualPos_ = 0.0f;
	int durationMs_ = 300;
	FadeStyle fadeStyle_ = FadeStyle::CrossFade;
	WipeStyle wipeStyle_ = WipeStyle::LeftToRight;
	Effect lastEffect_ = Effect::Fade;
};

} // namespace goyo::core
