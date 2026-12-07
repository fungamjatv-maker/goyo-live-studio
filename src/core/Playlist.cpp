// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/Playlist.h"
#include "core/Input.h"
#include "core/Overlays.h"

#include <obs.h>
#include <util/platform.h>

#include <algorithm>

namespace goyo::core {

Playlist::Playlist(Switcher &switcher, Overlays &overlays) : switcher_(switcher), overlays_(overlays) {}

void Playlist::setLists(std::vector<List> lists, int active)
{
	stop();
	lists_ = std::move(lists);
	if (lists_.empty())
		lists_.emplace_back();
	active_ = std::clamp(active, 0, int(lists_.size()) - 1);
	selected_ = -1;
	notify();
}

void Playlist::selectList(int index)
{
	if (index < 0 || index >= int(lists_.size()) || index == active_)
		return;
	stop();
	active_ = index;
	selected_ = -1;
	notify();
}

void Playlist::addList(const std::string &name)
{
	stop();
	List l;
	l.name = name;
	lists_.push_back(std::move(l));
	active_ = int(lists_.size()) - 1;
	selected_ = -1;
	notify();
}

void Playlist::removeList()
{
	stop();
	lists_.erase(lists_.begin() + active_);
	if (lists_.empty())
		lists_.emplace_back();
	active_ = std::min(active_, int(lists_.size()) - 1);
	selected_ = -1;
	notify();
}

void Playlist::setOptions(bool loop, bool fromSelected, bool clearOverlays, bool manual)
{
	List &l = lists_[size_t(active_)];
	l.loop = loop;
	l.fromSelected = fromSelected;
	l.clearOverlays = clearOverlays;
	l.manual = manual;
	notify();
}

void Playlist::setEntries(std::vector<Entry> entries)
{
	stop();
	edit() = std::move(entries);
	notify();
}

void Playlist::add(Input *input)
{
	if (!input)
		return;
	Entry e;
	e.input = input;
	edit().push_back(e);
	notify();
}

void Playlist::remove(int index)
{
	if (index < 0 || index >= int(edit().size()))
		return;
	edit().erase(edit().begin() + index);
	if (running_) {
		if (edit().empty()) {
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
	const int n = int(edit().size());
	if (from < 0 || from >= n || to < 0 || to >= n || from == to)
		return;
	Entry e = edit()[size_t(from)];
	edit().erase(edit().begin() + from);
	edit().insert(edit().begin() + to, e);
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
	if (index < 0 || index >= int(edit().size()))
		return;
	edit()[size_t(index)] = entry;
	notify();
}

void Playlist::forgetInput(Input *input)
{
	for (int i = int(edit().size()) - 1; i >= 0; --i)
		if (edit()[size_t(i)].input == input)
			remove(i);
	for (List &l : lists_)
		std::erase_if(l.entries, [input](const Entry &e) { return e.input == input; });
}

void Playlist::setLoop(bool loop)
{
	lists_[size_t(active_)].loop = loop;
	notify();
}

bool Playlist::playsToEnd(const Entry &e)
{
	return e.input && e.untilEnd && e.input->isMedia();
}

int64_t Playlist::elapsedMs() const
{
	if (!running_ || current_ < 0 || current_ >= int(entries().size()))
		return 0;
	const Entry &e = entries()[size_t(current_)];
	if (playsToEnd(e) && sawStart_)
		return std::max<int64_t>(0, e.input->mediaTimeMs() - std::max(0, e.startMs));
	return int64_t((os_gettime_ns() - startedNs_) / 1000000);
}

int64_t Playlist::lengthMs(int index) const
{
	if (index < 0 || index >= int(entries().size()))
		return 0;
	const Entry &e = entries()[size_t(index)];
	if (playsToEnd(e))
		return std::max<int64_t>(0, e.input->mediaDurationMs() - std::max(0, e.startMs));
	return e.durationMs;
}

bool Playlist::start(int index)
{
	if (edit().empty())
		return false;
	if (index < 0)
		index = list().fromSelected ? std::max(0, selected_) : 0;
	if (running_)
		leave();
	if (list().clearOverlays)
		for (int i = 0; i < Overlays::kCount; ++i)
			if (overlays_.input(i))
				overlays_.hide(i);
	running_ = true;
	play(std::clamp(index, 0, int(edit().size()) - 1));
	blog(LOG_INFO, "[playlist] 시작 (%zu개 항목%s)", edit().size(), loop() ? ", 반복" : "");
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
	const int n = int(edit().size());
	leave();
	play(current_ > 0 ? current_ - 1 : (loop() ? n - 1 : 0));
}

void Playlist::leave()
{
	if (current_ < 0 || current_ >= int(edit().size()))
		return;
	const Entry &e = edit()[size_t(current_)];
	if (e.overlay >= 0 && overlays_.input(e.overlay) == e.input)
		overlays_.hide(e.overlay);
}

void Playlist::send(const Entry &e)
{
	if (e.overlay >= 0) {
		if (overlays_.input(e.overlay) != e.input)
			overlays_.show(e.overlay, e.input);
		return;
	}
	// 다른 전환이 진행 중이면 끝난 뒤에 (tick)
	sendLater_ = switcher_.isTransitioning() && switcher_.incoming() != e.input;
	if (!sendLater_ && switcher_.program() != e.input)
		switcher_.sendToProgram(e.input, e.effect, e.transitionMs);
}

void Playlist::play(int index)
{
	current_ = index;
	startedNs_ = os_gettime_ns();
	sawStart_ = false;
	sendLater_ = false;
	lastMediaMs_ = 0;
	const Entry e = edit()[size_t(index)]; // 복사: 아래 호출이 목록을 바꿀 수 있다
	if (!e.input)
		return;
	if (e.input->isMedia()) {
		e.input->setPaused(false);
		if (e.startMs == 0 || e.input->isMediaEnded())
			e.input->restart();
		if (e.startMs > 0)
			e.input->seekMs(e.startMs);
		soughtNs_ = startedNs_;
		sawStart_ = e.startMs < 0 && !e.input->isMediaEnded();
		lastMediaMs_ = sawStart_ ? e.input->mediaTimeMs() : 0;
	}
	blog(LOG_INFO, "[playlist] %d번째: 입력 %d '%s'%s", index + 1, e.input->number(), e.input->name().c_str(),
	     e.overlay >= 0 ? " (오버레이)" : "");
	send(e);
	notify();
}

void Playlist::advance()
{
	const int n = int(edit().size());
	if (n == 0) {
		stop();
		return;
	}
	leave();
	const int nextIndex = current_ + 1;
	if (nextIndex >= n && !loop()) {
		blog(LOG_INFO, "[playlist] 마지막 항목이 끝남");
		stop();
		return;
	}
	play(nextIndex >= n ? 0 : nextIndex);
}

void Playlist::tick()
{
	if (!running_ || current_ < 0 || current_ >= int(edit().size()))
		return;
	const Entry e = edit()[size_t(current_)];
	if (sendLater_ && !switcher_.isTransitioning())
		send(e);
	const bool manual = list().manual;
	const int64_t elapsed = int64_t((os_gettime_ns() - startedNs_) / 1000000);
	// 다음 항목의 전환이 지금 항목 끝에 맞춰 끝나도록 전환 시간만큼 먼저 넘긴다 (CUT은 0)
	const bool last = current_ + 1 >= int(edit().size()) && !loop();
	const Entry &next = edit()[size_t(current_ + 1) % edit().size()];
	const bool instant = last || next.overlay >= 0 || next.effect == Switcher::Effect::Cut || transitions::isStinger(next.effect);
	const int64_t lead = instant ? 0 : next.transitionMs;

	if (!playsToEnd(e)) {
		if (!manual && e.durationMs > 0 && elapsed >= std::max<int64_t>(500, int64_t(e.durationMs) - lead))
			advance();
		return;
	}

	// 끝까지 재생하는 미디어
	const int64_t t = e.input->mediaTimeMs();
	const int64_t d = e.input->mediaDurationMs();
	if (!sawStart_) {
		// 다시 재생 요청 직후에는 예전 위치가 보일 수 있다: 처음 부분이 보이면 시작한 것으로 본다
		// 시작 위치로 옮기기는 다시 재생과 겹치면 사라질 수 있어, 그 근처가 될 때까지 다시 요청한다
		const int64_t from = std::max(0, e.startMs);
		if ((t >= from - 1000 && t < from + 1500 && !e.input->isMediaEnded()) || elapsed > 3000) {
			sawStart_ = true;
		} else if (from > 0 && os_gettime_ns() - soughtNs_ > 250000000ULL) {
			e.input->seekMs(from);
			soughtNs_ = os_gettime_ns();
		}
		lastMediaMs_ = t;
		return;
	}
	const bool ended = e.input->isMediaEnded();
	// 반복 재생 중이면 끝에서 처음으로 돌아감 (중간에서 뒤로 간 것은 시작 위치로 옮긴 것)
	const bool looped = t + 500 < lastMediaMs_ && (d <= 0 || lastMediaMs_ > d - 1500);
	const bool nearEnd = d > 0 && t >= d - lead - 50;
	lastMediaMs_ = t;
	if (!manual && (ended || looped || nearEnd))
		advance();
}

void Playlist::notify()
{
	if (onChanged)
		onChanged();
}

} // namespace goyo::core
