// SPDX-License-Identifier: GPL-2.0-or-later
// 매크로 (10단계, D-032). vMix Shortcuts/Script처럼 지금 있는 동작 여러 개를 순서대로 한 번에 실행한다.
// - 매크로 = 이름 + 단축키(문자열, UI가 해석) + 단계 목록
// - 단계 = 동작 + 입력 + 값 (효과·오버레이 채널·시간·볼륨). "기다리기" 단계로 시간 간격을 둔다
// - 실행은 메인 스레드: run()이 바로 첫 단계부터 실행하고, 기다리기가 있으면 tick()(메인 스레드 타이머)이 이어서 실행
// - 같은 매크로는 실행 중이면 다시 시작하지 않는다 (다른 매크로는 동시에 실행 가능)
// 모든 공개 함수는 메인 스레드에서 호출한다.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace goyo::core {

class Input;
class Studio;

class Macros {
public:
	enum class Action {
		Preview,       // 입력을 프리뷰로
		Program,       // 입력을 프로그램으로 (효과)
		Cut,           // 프리뷰 → 프로그램 CUT
		Auto,          // 프리뷰 → 프로그램 자동 전환 (효과)
		FadeToBlack,   // FTB 켜기/끄기
		OverlayIn,     // 오버레이 채널에 입력 올리기
		OverlayOut,    // 오버레이 채널 내리기
		OverlayToggle, // 오버레이 채널에 입력 켜기/끄기
		RecordStart,
		RecordStop,
		IsoStart, // 개별 녹화 시작 (고른 입력 모두, D-049)
		IsoStop,  // 개별 녹화 정지
		StreamStart,
		StreamStop,
		PlaylistStart,
		PlaylistStop,
		PlaylistNext,
		MediaPlay,
		MediaPause,
		MediaRestart,
		SlideNext,     // PowerPoint · 사진 입력: 다음 장 (D-061)
		SlidePrevious, // 이전 장
		Mute,
		Unmute,
		Volume, // 입력 볼륨 % (0~100)
		Wait,   // ms
		TitleIn, // 자막의 나타나는 · 사라지는 움직임 (D-077)
		TitleOut,
		CountdownStart,
		CountdownPause,
		CountdownStop,
		PresetSelect, // 자막 글자 묶음 (번호는 1부터, D-078)
		PresetNext,
		PresetPrevious,
	};
	enum class Value { None, Effect, Channel, Ms, Percent, Number };

	struct ActionInfo {
		Action action;
		const char *id;    // 저장용
		const char *label; // 화면용
		bool needsInput;
		Value value;
		int defaultValue;
		bool mix = false; // 본 출력 대신 Mix 입력을 고를 수 있음 (D-083)
	};
	static const std::vector<ActionInfo> &actions();
	static const ActionInfo &info(Action action);
	static const ActionInfo *find(const std::string &id);

	struct Step {
		Action action = Action::Cut;
		Input *input = nullptr;
		int value = 0; // Effect: Switcher::Effect, Channel: 0~7, Ms, Percent, Number: 1부터
		// vMix의 Mix 값. onMix가 꺼져 있으면 본 출력. 켜졌는데 mix가 없으면 지워진 Mix (본 출력을 건드리지 않고 실패)
		bool onMix = false;
		Input *mix = nullptr;
		void forget(const Input *gone)
		{
			if (input == gone)
				input = nullptr;
			if (mix == gone)
				mix = nullptr;
		}
	};
	struct Macro {
		int id = 0; // 실행 상태·단축키 연결용 (저장하지 않음, 불러올 때 새로 매김)
		std::string name;
		std::string shortcut; // QKeySequence::PortableText (예: "Ctrl+1"), 없으면 ""
		std::vector<Step> steps;
	};

	explicit Macros(Studio &studio);

	const std::vector<Macro> &macros() const { return macros_; }
	const Macro *macro(int id) const;
	// 새 매크로 (id 반환)
	int add(const std::string &name);
	void update(const Macro &macro); // id가 같은 매크로를 바꿈
	void remove(int id);
	void move(int from, int to);
	void setMacros(std::vector<Macro> macros); // 프로젝트 열기 (모두 멈춤, id 새로 매김)
	// 입력이 지워질 때 (Studio): 그 입력을 가리키는 단계는 입력 없음으로
	void forgetInput(Input *input);

	// 실행. 이미 실행 중이면 false
	bool run(int id);
	// 매크로 없이 단계만 실행 (트리거). 기다리기가 있으면 이어서 실행한다
	void runSteps(const std::string &name, std::vector<Step> steps);
	void stop(int id);
	void stopAll();
	bool isRunning(int id) const;
	bool anyRunning() const { return !runs_.empty(); }

	// 메인 스레드 타이머 (100 ms 정도): 기다리기가 끝난 매크로를 이어서 실행
	void tick();

	// 목록·실행 상태가 바뀐 뒤
	std::function<void()> onChanged;
	// 실행 중 실패 (녹화 시작 실패 등). 매크로는 다음 단계로 계속한다
	std::function<void(const std::string &macroName, const std::string &error)> onError;

private:
	struct Run {
		int id = 0;
		std::string name;
		std::vector<Step> steps; // 시작할 때 복사 (실행 중 편집해도 안전)
		size_t next = 0;
		uint64_t waitUntilNs = 0;
	};
	// 기다리기를 만나거나 끝날 때까지 실행. 끝났으면 true
	bool advance(Run &run);
	void execute(const Run &run, const Step &step);
	void notify();

	Studio &studio_;
	std::vector<Macro> macros_;
	std::vector<Run> runs_;
	int nextId_ = 1;
};

} // namespace goyo::core
