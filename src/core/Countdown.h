// SPDX-License-Identifier: GPL-2.0-or-later
// 자막의 카운트다운 (vMix Title Editor > Countdown, D-077)
// 자막 입력마다 하나. 시간은 자막의 글자 하나("f_<key>")에 써 넣는다.
// 설정은 자막 입력 설정에 함께 저장하고(cd_...), 진행 상태는 저장하지 않는다.
// 모든 공개 함수는 메인 스레드에서 호출한다. tick()은 50 ms 타이머
#pragma once

#include <obs.h>

#include <cstdint>
#include <functional>
#include <map>
#include <string>

namespace goyo::core {

class Input;

class Countdown {
public:
	enum class Format { HMS, MS, M, S }; // MS · M · S는 위 단위를 더해서 보여 준다 (2시간 30초 = 120:30)
	static constexpr int kFormatCount = 4;
	static const char *formatLabel(Format f);

	struct Settings {
		std::string key; // 시간을 쓸 글자
		int durationMs = 5 * 60 * 1000;
		int stopMs = 0; // 끝나는 시각 (reverse면 시작하는 시각)
		Format format = Format::MS;
		bool reverse = false; // 거꾸로 = 올려 세기
		bool zeroWhenStopped = false;
		static Settings load(obs_data_t *title); // 정한 글자가 없으면 시간처럼 생긴 글자, 그것도 없으면 첫 글자
		void save(obs_data_t *title) const;
		std::string text(int64_t elapsedMs) const;
		std::string stoppedText() const;
	};

	static bool supports(const Input *input); // 글자가 있는 자막인지

	void start(Input *input);  // 멈춰 둔 것은 이어서, 아니면 처음부터
	void pause(Input *input);  // 일시정지 · 다시 시작. 끝났거나 시작 전이면 처음부터
	void stop(Input *input);   // 멈추고 처음 시간으로
	bool isRunning(const Input *input) const;
	// 시작했거나 멈춰 둔 카운트다운의 지금 시간 (보이는 값). 없으면 -1
	int64_t currentMs(const Input *input) const;
	void setCurrentMs(Input *input, int64_t ms);
	// 설정을 바꾼 뒤: 진행 중이 아니면 처음 시간을 보여 준다
	void settingsChanged(Input *input);
	void forgetInput(const Input *input);
	void clear() { states_.clear(); }
	void tick();

	std::function<void(Input *)> onCompleted;

private:
	struct State {
		int64_t elapsedMs = 0; // 마지막으로 시작하기 전까지
		uint64_t startedNs = 0;
		bool running = false;
		bool completed = false;
	};
	static int64_t elapsed(const State &s);
	static void write(Input *input, const std::string &key, const std::string &text);
	std::map<const Input *, State> states_;
};

} // namespace goyo::core
