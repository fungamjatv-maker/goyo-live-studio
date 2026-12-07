// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/Playlist.h"
#include "core/Input.h"

#include <obs.h>
#include <util/platform.h>

#include <algorithm>

namespace goyo::core {

Playlist::Playlist(Switcher &switcher) : switcher_(switcher) {}

void Playlist::setEntries(std::vector<Entry> entries)
{
	stop();
	entries_ = std::move(entries);
	notify();
}

void Playlist::add(Input *input)
{
	if (!input)
		return;
	Entry e;
	e.input = input;
	entries_.push_back(e);
	notify();
}

void Playlist::remove(int index)
{
	if (index < 0 || index >= int(entries_.size()))
		return;
	entries_.erase(entries_.begin() + index);
	if (running_) {
		if (entries_.empty()) {
			running_ = false;
			current_ = -1;
		} else if (index < current_) {
			--current_;
		} else if (index == current_) {
			// 지금 항목을 지움: 바로 다음 항목(같은 자리로 당겨짐)으로 넘어간다
			current_ = index - 1;
			advance();
			return;
		}
	}
	notify();
}

void Playlist::move(int from, int to)
{
	const int n = int(entries_.size());
	if (from < 0 || from >= n || to < 0 || to >= n || from == to)
		return;
	Entry e = entries_[size_t(from)];
	entries_.erase(entries_.begin() + from);
	entries_.insert(entries_.begin() + to, e);
	if (running_) {
		if (current_ == from)
			current_ = to;
		else if (from < current_ && to >= current_)
			--current_;
		else if (from > current_ && to <= current_)
			++current_;
	}
	notify();
}

void Playlist::update(int index, const Entry &entry)
{
	if (index < 0 || index >= int(entries_.size()))
		return;
	entries_[size_t(index)] = entry;
	notify();
}

void Playlist::forgetInput(Input *input)
{
	for (int i = int(entries_.size()) - 1; i >= 0; --i)
		if (entries_[size_t(i)].input == input)
			remove(i);
}

void Playlist::setLoop(bool loop)
{
	loop_ = loop;
	notify();
}

bool Playlist::playsToEnd(const Entry &e)
{
	return e.input && e.untilEnd && e.input->isMedia();
}

int64_t Playlist::elapsedMs() const
{
	if (!running_ || current_ < 0 || current_ >= int(entries_.size()))
		return 0;
	const Entry &e = entries_[size_t(current_)];
	if (playsToEnd(e) && sawStart_)
		return e.input->mediaTimeMs();
	return int64_t((os_gettime_ns() - startedNs_) / 1000000);
}

int64_t Playlist::lengthMs(int index) const
{
	if (index < 0 || index >= int(entries_.size()))
		return 0;
	const Entry &e = entries_[size_t(index)];
	if (playsToEnd(e))
		return std::max<int64_t>(0, e.input->mediaDurationMs());
	return e.durationMs;
}

bool Playlist::start(int index)
{
	if (entries_.empty())
		return false;
	running_ = true;
	play(std::clamp(index, 0, int(entries_.size()) - 1));
	blog(LOG_INFO, "[playlist] 시작 (%zu개 항목%s)", entries_.size(), loop_ ? ", 반복" : "");
	return true;
}

void Playlist::stop()
{
	if (!running_)
		return;
	running_ = false;
	current_ = -1;
	blog(LOG_INFO, "[playlist] 정지");
	notify();
}

void Playlist::next()
{
	if (running_)
		advance();
}

void Playlist::previous()
{
	if (!running_)
		return;
	const int n = int(entries_.size());
	play(current_ > 0 ? current_ - 1 : (loop_ ? n - 1 : 0));
}

void Playlist::play(int index)
{
	current_ = index;
	startedNs_ = os_gettime_ns();
	sawStart_ = false;
	lastMediaMs_ = 0;
	Entry &e = entries_[size_t(index)];
	if (e.input && e.input->isMedia()) {
		e.input->setPaused(false);
		e.input->restart(); // 항목은 처음부터 (vMix 플레이리스트와 같음)
	}
	if (e.input) {
		if (switcher_.program() == e.input)
			blog(LOG_INFO, "[playlist] %d번째: 입력 %d (이미 프로그램)", index + 1, e.input->number());
		else
			switcher_.sendToProgram(e.input, e.effect);
		blog(LOG_INFO, "[playlist] %d번째: 입력 %d '%s'", index + 1, e.input->number(), e.input->name().c_str());
	}
	notify();
}

void Playlist::advance()
{
	const int n = int(entries_.size());
	if (n == 0) {
		stop();
		return;
	}
	const int nextIndex = current_ + 1;
	if (nextIndex >= n) {
		if (!loop_) {
			blog(LOG_INFO, "[playlist] 마지막 항목이 끝남");
			stop();
			return;
		}
		play(0);
		return;
	}
	play(nextIndex);
}

void Playlist::tick()
{
	if (!running_ || current_ < 0 || current_ >= int(entries_.size()))
		return;
	const Entry &e = entries_[size_t(current_)];
	const int64_t elapsed = int64_t((os_gettime_ns() - startedNs_) / 1000000);
	// 다음 항목의 전환이 지금 항목 끝에 맞춰 끝나도록 전환 시간만큼 먼저 넘긴다 (CUT은 0)
	const size_t nextIdx = size_t(current_ + 1) % entries_.size();
	const int64_t lead = entries_[nextIdx].effect == Switcher::Effect::Cut || transitions::isStinger(entries_[nextIdx].effect) ? 0 : switcher_.durationMs();

	if (!playsToEnd(e)) {
		if (elapsed >= std::max<int64_t>(500, int64_t(e.durationMs) - lead))
			advance();
		return;
	}

	// 끝까지 재생하는 미디어
	const int64_t t = e.input->mediaTimeMs();
	const int64_t d = e.input->mediaDurationMs();
	if (!sawStart_) {
		// 다시 재생 요청 직후에는 예전 위치가 보일 수 있다: 처음 부분이 보이면 시작한 것으로 본다
		if ((t >= 0 && t < 1500) || elapsed > 3000)
			sawStart_ = true;
		lastMediaMs_ = t;
		return;
	}
	const bool ended = e.input->isMediaEnded();
	const bool looped = t + 500 < lastMediaMs_; // 반복 재생 중이면 끝에서 처음으로 돌아감
	const bool nearEnd = d > 0 && t >= d - lead - 50;
	lastMediaMs_ = t;
	if (ended || looped || nearEnd)
		advance();
}

void Playlist::notify()
{
	if (onChanged)
		onChanged();
}

} // namespace goyo::core
