// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/Triggers.h"

#include "core/Input.h"
#include "core/Studio.h"

#include <algorithm>

namespace goyo::core {

namespace {
constexpr const char *kLabels[Triggers::kEventCount] = {"OnTransitionIn", "OnTransitionOut", "OnOverlayIn",
							"OnOverlayOut",	  "OnCompletion",    "OnPlaybackTime",
							"OnPlaybackRemaining", "OnCountdownCompleted"};

// 자동 재생 · 일시정지 대상: 영상 · 오디오 파일 (스트림과 슬라이드는 아님)
bool isFile(const Input *in)
{
	return in->isList() || (in->kind() == Input::Kind::Media && in->canLoop());
}
} // namespace

const char *Triggers::eventLabel(Event e)
{
	return kLabels[int(e)];
}

bool Triggers::eventFromLabel(const std::string &label, Event &e)
{
	for (int i = 0; i < kEventCount; ++i)
		if (label == kLabels[i]) {
			e = Event(i);
			return true;
		}
	return false;
}

const std::vector<Triggers::Trigger> &Triggers::of(const Input *input) const
{
	static const std::vector<Trigger> none;
	auto it = triggers_.find(input);
	return it == triggers_.end() ? none : it->second;
}

void Triggers::set(const Input *input, std::vector<Trigger> triggers)
{
	if (triggers.empty())
		triggers_.erase(input);
	else
		triggers_[input] = std::move(triggers);
}

void Triggers::forgetInput(const Input *input)
{
	triggers_.erase(input);
	states_.erase(input);
	for (auto &[in, list] : triggers_)
		for (Trigger &t : list)
			t.step.forget(input);
	if (active_ == input)
		active_ = nullptr;
	if (started_ == input)
		started_ = nullptr;
	std::erase(overlays_, input);
	std::erase(layers_, input);
}

void Triggers::clear()
{
	triggers_.clear();
	states_.clear();
	active_ = started_ = nullptr;
	overlays_.clear();
	layers_.clear();
}

void Triggers::fire(Input *input, Event event)
{
	auto it = triggers_.find(input);
	if (it == triggers_.end())
		return;
	for (const Trigger &t : std::vector<Trigger>(it->second)) {
		if (t.event != event)
			continue;
		std::vector<Macros::Step> steps;
		if (t.delayMs > 0)
			steps.push_back({Macros::Action::Wait, nullptr, t.delayMs});
		steps.push_back(t.step);
		studio_.macros().runSteps(std::to_string(input->number()) + " " + eventLabel(event), std::move(steps));
	}
}

void Triggers::activated(Input *in)
{
	if (!isFile(in))
		return;
	State &s = states_[in];
	// 플레이리스트가 올린 항목은 플레이리스트가 정한 위치에서 이미 재생을 시작했다
	const Playlist &list = studio_.playlist();
	if (list.isRunning() && list.entries()[size_t(list.currentIndex())].input == in) {
		s.primed = s.ended = false;
		return;
	}
	const InputOptions &o = in->options();
	if (o.autoRestart || (o.autoPlay && (s.primed || in->isMediaEnded()))) {
		in->setPaused(false);
		in->restart();
		if (!o.autoPlay)
			in->setPaused(true);
	} else if (o.autoPlay && in->isPaused()) {
		in->setPaused(false);
	}
	s.primed = false;
	s.ended = false;
}

void Triggers::deactivated(Input *in)
{
	if (isFile(in) && in->options().autoPause && !in->isMediaEnded())
		in->setPaused(true);
}

void Triggers::tick()
{
	Switcher &sw = studio_.switcher();
	// 전환이 시작되면 바로 새 입력이 올라간 것으로 본다. 내려가는 것은 전환이 끝난 뒤
	Input *now = sw.incoming() ? sw.incoming() : sw.program();
	std::vector<Input *> overlays;
	for (int i = 0; i < Overlays::kCount; ++i)
		if (Input *in = studio_.overlays().input(i))
			if (std::find(overlays.begin(), overlays.end(), in) == overlays.end())
				overlays.push_back(in);
	// 출력·오버레이에 올라간 입력의 레이어(켜진 것, 레이어의 레이어까지)도 함께 나간다 (vMix Layers)
	std::vector<Input *> layers;
	{
		std::vector<Input *> todo = overlays;
		if (now)
			todo.push_back(now);
		if (sw.program())
			todo.push_back(sw.program());
		for (size_t i = 0; i < todo.size(); ++i)
			for (int l = 0; l < picture::kLayerCount; ++l) {
				const Layer &layer = todo[i]->layer(l);
				Input *in = layer.input;
				if (!in || !layer.on || std::find(todo.begin(), todo.end(), in) != todo.end())
					continue;
				todo.push_back(in);
				layers.push_back(in);
			}
	}
	const auto onAir = [&](Input *in) {
		return in == now || in == sw.program() || std::find(overlays.begin(), overlays.end(), in) != overlays.end() ||
		       std::find(layers.begin(), layers.end(), in) != layers.end();
	};

	// 처음 추가한 영상은 첫 화면에서 멈춰 기다린다 (vMix)
	for (const auto &p : studio_.inputs()) {
		Input *in = p.get();
		if (!isFile(in))
			continue;
		const bool fresh = !states_.count(in);
		State &s = states_[in];
		if (fresh)
			s.time = -1;
		if (s.time == -1 && !s.primed) {
			if (onAir(in) || !in->options().autoPlay) {
				s.time = 0;
			} else if (in->mediaTimeMs() > 0 && !in->isPaused() &&
				   (obs_source_get_width(in->content()) > 0 || in->mediaTimeMs() > 500)) {
				// 첫 화면이 그려진 뒤에 멈춘다 (소리만 있는 파일은 크기가 없다)
				in->setPaused(true);
				s.primed = true;
				s.time = 0;
			}
			continue;
		}
		const int64_t time = in->mediaTimeMs(), duration = in->mediaDurationMs();
		// 목록: 파일 하나가 끝나면 다음 파일. 마지막 파일까지 끝나면(반복 꺼짐) 입력이 끝난 것
		if (in->isList() && in->isMediaEnded() && !s.ended && in->stepItem(1)) {
			s.time = 0;
			continue;
		}
		const bool ended = in->isMediaEnded();
		if (!triggers_.empty()) {
			for (const Trigger &t : std::vector<Trigger>(of(in))) {
				const int64_t at = t.event == Event::PlaybackTime ? t.timeMs : duration - t.timeMs;
				if (!needsTime(t.event) || duration <= 0 || !(s.time < at && time >= at) || in->isPaused())
					continue;
				std::vector<Macros::Step> steps;
				if (t.delayMs > 0)
					steps.push_back({Macros::Action::Wait, nullptr, t.delayMs});
				steps.push_back(t.step);
				studio_.macros().runSteps(std::to_string(in->number()) + " " + eventLabel(t.event), std::move(steps));
			}
		}
		if (ended && !s.ended)
			fire(in, Event::Completion);
		s.ended = ended;
		s.time = time;
	}

	const auto wasOn = [&](Input *in) {
		return in == active_ || std::find(overlays_.begin(), overlays_.end(), in) != overlays_.end();
	};
	if (now != active_) {
		Input *old = active_;
		// 내려가는 입력은 전환이 끝날 때까지 기다린다
		if (!old || !sw.isTransitioning() || sw.program() != old) {
			active_ = now;
			if (now) {
				if (started_ != now) {
					activated(now);
					fire(now, Event::TransitionIn);
				}
			}
			started_ = nullptr;
			if (old) {
				if (!onAir(old))
					deactivated(old);
				fire(old, Event::TransitionOut);
			}
		} else if (now && started_ != now) {
			started_ = now;
			activated(now);
			fire(now, Event::TransitionIn);
		}
	}
	if (overlays != overlays_) {
		const std::vector<Input *> before = overlays_;
		for (Input *in : overlays)
			if (std::find(before.begin(), before.end(), in) == before.end()) {
				if (!wasOn(in))
					activated(in);
				fire(in, Event::OverlayIn);
			}
		overlays_ = overlays;
		for (Input *in : before)
			if (std::find(overlays.begin(), overlays.end(), in) == overlays.end()) {
				if (!onAir(in))
					deactivated(in);
				fire(in, Event::OverlayOut);
			}
	}
	// 레이어로 함께 나가는 영상도 출력에 올라가면 자동 재생, 내려가면 자동 일시정지
	if (layers != layers_) {
		const std::vector<Input *> before = layers_;
		layers_ = layers;
		for (Input *in : layers)
			if (std::find(before.begin(), before.end(), in) == before.end() && in != active_ &&
			    std::find(overlays_.begin(), overlays_.end(), in) == overlays_.end())
				activated(in);
		for (Input *in : before)
			if (std::find(layers.begin(), layers.end(), in) == layers.end() && !onAir(in))
				deactivated(in);
	}
}

} // namespace goyo::core
