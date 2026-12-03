// SPDX-License-Identifier: GPL-2.0-or-later
// vMix식 오버레이 채널 1~4. 각 채널은 libobs 출력 채널 1~4에 연결된 페이드 전환이다.
// libobs는 출력 채널을 번호 순서로 겹쳐 그리므로 오버레이는 프로그램(채널 0) 위에 얹혀
// 프로그램 화면과 송출·녹화에 함께 나간다. 모든 공개 함수는 UI(메인) 스레드에서 호출해야 한다.
#pragma once

#include <obs.hpp>

#include <array>
#include <functional>

namespace goyo::core {

class Input;

class Overlays {
public:
	static constexpr int kCount = 8; // vMix 29와 같이 오버레이 8채널
	static constexpr int kFirstChannel = 1; // libobs 출력 채널 번호

	Overlays();
	~Overlays();

	Overlays(const Overlays &) = delete;
	Overlays &operator=(const Overlays &) = delete;

	// channel: 0 ~ kCount-1. 같은 입력이 이미 떠 있으면 내리고, 아니면 그 입력으로 바꿔 올린다
	void toggle(int channel, Input *input);
	void show(int channel, Input *input, bool animate = true);
	void hide(int channel, bool animate = true);
	Input *input(int channel) const;
	// 이 입력이 떠 있는 채널 번호, 없으면 -1
	int channelOf(const Input *input) const;
	// 입력이 삭제되기 전에 호출
	void forgetInput(Input *input);

	void setDurationMs(int ms) { durationMs_ = ms; }
	int durationMs() const { return durationMs_; }

	std::function<void()> onChanged;

private:
	void notify();

	std::array<OBSSourceAutoRelease, kCount> transitions_;
	std::array<Input *, kCount> inputs_{};
	int durationMs_ = 500;
};

} // namespace goyo::core
