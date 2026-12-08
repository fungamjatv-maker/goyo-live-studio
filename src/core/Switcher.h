// SPDX-License-Identifier: GPL-2.0-or-later
// 프리뷰/프로그램 스위처. vMix처럼 전환이 끝나면 프리뷰와 프로그램 입력을 서로 바꾼다.
// 프로그램 = libobs 출력 채널 0에 연결된 전환(transition) 소스.
// Mix 입력(D-083)도 이 스위처를 하나씩 쓴다. 이때는 채널 0 대신 Mix 입력의 화면(view)에 연결하고,
// vMix처럼 자막 움직임 시작 같은 자동 동작은 하지 않는다
// 모든 공개 함수는 UI(메인) 스레드에서 호출해야 한다.
#pragma once

#include "core/MainThread.h"
#include "core/Transitions.h"

#include <obs.hpp>

#include <array>
#include <functional>
#include <memory>
#include <string>

namespace goyo::core {

class Input;

class Switcher {
public:
	using Effect = TransitionEffect;
	// vMix 전환 단추 4개: 효과와 시간
	struct Slot {
		Effect effect = Effect::Fade;
		int ms = 500;
	};
	static constexpr int kSlotCount = 4;
	// vMix Stinger: 영상 파일과, 화면이 바뀌는 때 (밀리초)
	struct Stinger {
		std::string file;
		int cutPointMs = 0;
		bool operator==(const Stinger &) const = default;
	};

	explicit Switcher(MainThreadPoster post, obs_source_t *mixView = nullptr);
	~Switcher();

	Switcher(const Switcher &) = delete;
	Switcher &operator=(const Switcher &) = delete;

	// 효과 사용 가능 여부 (Stinger는 파일을 정해야 쓸 수 있다)
	bool isEffectAvailable(Effect effect) const;

	void setPreview(Input *input);
	Input *preview() const { return preview_; }
	Input *program() const { return program_; }
	// 입력이 삭제되기 전에 호출 (프리뷰/프로그램에서 제거)
	void forgetInput(Input *input);
	// 프로젝트 열기 등: 전환 없이 프로그램/프리뷰 상태를 바로 지정 (FTB·진행 중 전환 해제)
	void restore(Input *program, Input *preview);

	void cut();
	// ms: 전환 시간 (음수 = durationMs)
	void autoTransition(Effect effect, int ms = -1);
	// 전환 단추 1~4
	const Slot &slot(int i) const { return slots_[size_t(i)]; }
	void setSlot(int i, const Slot &slot);
	void runSlot(int i) { autoTransition(slot(i).effect, slot(i).ms); }
	const Stinger &stinger(int i) const { return stingers_[size_t(i)]; }
	void setStinger(int i, const Stinger &stinger);
	// vMix 입력 버튼의 Cut / Quick Play: 프리뷰를 거치지 않고 이 입력을 바로 프로그램으로 보낸다.
	// 프리뷰는 그대로 둔다 (이 입력이 프리뷰였다면 일반 전환과 같이 프리뷰·프로그램을 바꾼다)
	void sendToProgram(Input *input, Effect effect, int ms = -1);
	// Quick Play: 프리뷰(또는 이 입력)를 정해 둔 효과와 시간으로 보낸다 (vMix Options > QuickPlay Transition)
	void quickPlay(Input *input = nullptr);
	const Slot &quickSlot() const { return quick_; }
	void setQuickSlot(const Slot &slot) { quick_ = slot; }
	void setFadeToBlackMs(int ms) { ftbMs_ = ms; }
	int fadeToBlackMs() const { return ftbMs_; }
	// 마지막으로 쓴 자동 전환 효과 (QUICK PLAY·입력별 AUTO가 사용)
	Effect lastEffect() const { return lastEffect_; }
	// 전환이 끝나면 프로그램이 될 입력 (전환 중이 아니면 nullptr)
	Input *incoming() const { return isTransitioning() ? pending_ : nullptr; }
	bool isTransitioning() const { return transitioning_ || manualActive_; }

	// Mix: 이 입력을 보여 주면 자기 자신을 다시 그리게 되는지
	bool wouldLoop(const Input *input) const;
	// Mix: 화면에 그려지지 않아 끝나지 못한 전환을 끝낸다 (메인 스레드 타이머)
	void tick();

	void setDurationMs(int ms) { durationMs_ = ms; }
	int durationMs() const { return durationMs_; }

	// T-bar: 0.0(현재 프로그램) ~ 1.0(프리뷰로 전환 완료)
	void setManualPosition(float t);
	void releaseManual();
	bool isManualActive() const { return manualActive_; }

	// FTB: 검은 화면으로 페이드, 다시 누르면 원래 프로그램으로 페이드
	void toggleFadeToBlack();
	bool isBlack() const { return black_; }

	// 상태가 바뀌면 메인 스레드에서 호출된다
	std::function<void()> onChanged;
	std::function<bool(const Input *)> isOnOverlay; // Studio

private:
	// 효과에 맞게 준비한 전환 소스 (쓸 수 없으면 nullptr)
	obs_source_t *prepare(Effect effect, Input *to);
	bool activate(obs_source_t *transition);
	bool startTransition(obs_source_t *transition, obs_source_t *target, int ms);
	void setRoot(obs_source_t *transition);
	void listen(obs_source_t *transition, bool on);
	static void videoStopSignal(void *param, calldata_t *data);
	void onTransitionVideoStopped();
	void finishSwitch();
	void notify();
	void enter(Input *input, bool animate = true);

	MainThreadPoster post_;
	obs_source_t *view_ = nullptr; // Mix 입력의 화면 (빌린 포인터). nullptr = 본 출력
	uint64_t deadlineNs_ = 0;
	std::shared_ptr<int> alive_; // 비동기 콜백이 파괴된 Switcher를 건드리지 않게 하는 토큰

	OBSSourceAutoRelease main_; // goyo_transition: Stinger가 아닌 모든 효과
	std::array<OBSSourceAutoRelease, transitions::kStingerCount> stingerSources_;
	std::array<Stinger, transitions::kStingerCount> stingers_;
	obs_source_t *current_ = nullptr; // 출력 채널 0에 연결된 전환 (위의 것 중 하나, 빌린 포인터)
	std::array<Slot, kSlotCount> slots_ = {Slot{Effect::Fade, 500}, Slot{Effect::Merge, 1000}, Slot{Effect::Wipe, 1000},
					       Slot{Effect::CubeZoom, 1000}};
	Slot quick_;
	int ftbMs_ = 500;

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
	int durationMs_ = 500;
	Effect lastEffect_ = Effect::Fade;
};

} // namespace goyo::core
