// SPDX-License-Identifier: GPL-2.0-or-later
// 플레이리스트 (9단계, D-031). vMix Playlist처럼 입력 여러 개를 순서대로 프로그램에 올린다.
// - 항목 = 입력 + 길이: 미디어는 "끝까지"(기본) 또는 정한 시간, 나머지(이미지·자막·카메라 등)는 정한 시간
// - 넘어갈 때 항목마다 정한 효과(CUT/FADE/WIPE)로 Switcher::sendToProgram (프리뷰는 건드리지 않음)
// - 미디어 항목은 시작할 때 처음부터 다시 재생, 끝나기 전 전환 시간만큼 미리 넘겨 영상이 끝나는 순간 전환이 끝나게 한다
// - 반복을 켜면 마지막 다음에 처음으로
// - 진행은 메인 스레드 타이머가 tick()을 불러 판단한다 (libobs 미디어 시그널 대신: 반복 재생 중인 미디어는 끝 시그널이 없음)
// 모든 공개 함수는 메인 스레드에서 호출한다.
#pragma once

#include "core/Switcher.h"

#include <cstdint>
#include <functional>
#include <vector>

namespace goyo::core {

class Input;

class Playlist {
public:
	struct Entry {
		Input *input = nullptr;
		bool untilEnd = true;    // 미디어: 끝까지 재생 (미디어가 아니면 무시)
		int durationMs = 10000; // 미디어가 아니거나 untilEnd가 아닐 때
		Switcher::Effect effect = Switcher::Effect::Fade;
	};

	explicit Playlist(Switcher &switcher);

	const std::vector<Entry> &entries() const { return entries_; }
	void setEntries(std::vector<Entry> entries);
	void add(Input *input);
	void remove(int index);
	void move(int from, int to);
	void update(int index, const Entry &entry);
	// 입력이 지워질 때 (Studio)
	void forgetInput(Input *input);

	bool loop() const { return loop_; }
	void setLoop(bool loop);

	bool isRunning() const { return running_; }
	int currentIndex() const { return running_ ? current_ : -1; }
	// 지금 항목을 시작한 뒤 지난 시간 / 지금 항목의 길이 (끝까지 재생하는 미디어는 영상 길이, 모르면 0)
	int64_t elapsedMs() const;
	int64_t lengthMs(int index) const;
	// 항목이 끝까지 재생하는 미디어인지
	static bool playsToEnd(const Entry &e);

	bool start(int index = 0);
	void stop();
	void next();
	void previous();

	// 메인 스레드 타이머 (100 ms 정도)
	void tick();

	// 항목·진행 상태가 바뀐 뒤
	std::function<void()> onChanged;

private:
	void play(int index);
	void advance();
	void notify();

	Switcher &switcher_;
	std::vector<Entry> entries_;
	bool loop_ = false;
	bool running_ = false;
	int current_ = -1;
	uint64_t startedNs_ = 0;
	// 미디어 끝 판단: 다시 재생이 실제로 처음부터 시작한 것을 본 뒤에만 끝을 본다
	bool sawStart_ = false;
	int64_t lastMediaMs_ = 0;
};

} // namespace goyo::core
