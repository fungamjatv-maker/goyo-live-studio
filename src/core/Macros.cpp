// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/Macros.h"
#include "core/Input.h"
#include "core/Studio.h"
#include "core/TitleDesign.h"

#include <obs.h>
#include <util/platform.h>

#include <algorithm>

namespace goyo::core {

namespace {

using V = Macros::Value;
using A = Macros::Action;

const std::vector<Macros::ActionInfo> kActions = {
	{A::Preview, "preview", "Preview Input", true, V::None, 0, true},
	{A::Program, "program", "Active Input", true, V::Effect, int(Switcher::Effect::Fade), true},
	{A::Cut, "cut", "Cut", false, V::None, 0, true},
	{A::Auto, "auto", "Transition (last effect)", false, V::Effect, int(Switcher::Effect::Fade), true},
	{A::FadeToBlack, "ftb", "Fade To Black", false, V::None, 0},
	{A::OverlayIn, "overlay_in", "Overlay Input In", true, V::Channel, 0, true},
	{A::OverlayOut, "overlay_out", "Overlay Input Out", false, V::Channel, 0, true},
	{A::OverlayToggle, "overlay_toggle", "Overlay Input", true, V::Channel, 0, true},
	{A::RecordStart, "record_start", "Start Recording", false, V::None, 0},
	{A::RecordStop, "record_stop", "Stop Recording", false, V::None, 0},
	{A::IsoStart, "iso_start", "Start MultiCorder", false, V::None, 0},
	{A::IsoStop, "iso_stop", "Stop MultiCorder", false, V::None, 0},
	{A::StreamStart, "stream_start", "Start Streaming", false, V::None, 0},
	{A::StreamStop, "stream_stop", "Stop Streaming", false, V::None, 0},
	{A::PlaylistStart, "playlist_start", "Start PlayList", false, V::None, 0},
	{A::PlaylistStop, "playlist_stop", "Stop PlayList", false, V::None, 0},
	{A::PlaylistNext, "playlist_next", "Next PlayList Entry", false, V::None, 0},
	{A::MediaPlay, "media_play", "Play", true, V::None, 0},
	{A::MediaPause, "media_pause", "Pause", true, V::None, 0},
	{A::MediaRestart, "media_restart", "Restart", true, V::None, 0},
	{A::SlideNext, "slide_next", "Next Picture", true, V::None, 0},
	{A::SlidePrevious, "slide_previous", "Previous Picture", true, V::None, 0},
	{A::Mute, "mute", "Audio Off", true, V::None, 0},
	{A::Unmute, "unmute", "Audio On", true, V::None, 0},
	{A::Volume, "volume", "Set Volume", true, V::Percent, 100},
	{A::TitleIn, "title_in", "Title TransitionIn", true, V::None, 0},
	{A::TitleOut, "title_out", "Title TransitionOut", true, V::None, 0},
	{A::CountdownStart, "countdown_start", "Start Countdown", true, V::None, 0},
	{A::CountdownPause, "countdown_pause", "Pause Countdown", true, V::None, 0},
	{A::CountdownStop, "countdown_stop", "Stop Countdown", true, V::None, 0},
	{A::PresetSelect, "preset_select", "Select Title Preset", true, V::Number, 1},
	{A::PresetNext, "preset_next", "Next Title Preset", true, V::None, 0},
	{A::PresetPrevious, "preset_previous", "Previous Title Preset", true, V::None, 0},
	{A::Wait, "wait", "Wait", false, V::Ms, 1000},
};

} // namespace

const std::vector<Macros::ActionInfo> &Macros::actions()
{
	return kActions;
}

const Macros::ActionInfo &Macros::info(Action action)
{
	for (const ActionInfo &i : kActions)
		if (i.action == action)
			return i;
	return kActions.front();
}

const Macros::ActionInfo *Macros::find(const std::string &id)
{
	for (const ActionInfo &i : kActions)
		if (id == i.id)
			return &i;
	return nullptr;
}

Macros::Macros(Studio &studio) : studio_(studio) {}

const Macros::Macro *Macros::macro(int id) const
{
	for (const Macro &m : macros_)
		if (m.id == id)
			return &m;
	return nullptr;
}

int Macros::add(const std::string &name)
{
	Macro m;
	m.id = nextId_++;
	m.name = name;
	macros_.push_back(m);
	notify();
	return m.id;
}

void Macros::update(const Macro &macro)
{
	for (Macro &m : macros_) {
		if (m.id == macro.id) {
			m = macro;
			notify();
			return;
		}
	}
}

void Macros::remove(int id)
{
	stop(id);
	macros_.erase(std::remove_if(macros_.begin(), macros_.end(), [id](const Macro &m) { return m.id == id; }),
		      macros_.end());
	notify();
}

void Macros::move(int from, int to)
{
	const int n = int(macros_.size());
	if (from < 0 || from >= n || to < 0 || to >= n || from == to)
		return;
	Macro m = macros_[size_t(from)];
	macros_.erase(macros_.begin() + from);
	macros_.insert(macros_.begin() + to, m);
	notify();
}

void Macros::setMacros(std::vector<Macro> macros)
{
	runs_.clear();
	macros_ = std::move(macros);
	for (Macro &m : macros_)
		m.id = nextId_++;
	notify();
}

void Macros::forgetInput(Input *input)
{
	for (Macro &m : macros_)
		for (Step &s : m.steps)
			s.forget(input);
	for (Run &r : runs_)
		for (Step &s : r.steps)
			s.forget(input);
}

bool Macros::isRunning(int id) const
{
	return std::any_of(runs_.begin(), runs_.end(), [id](const Run &r) { return r.id == id; });
}

bool Macros::run(int id)
{
	const Macro *m = macro(id);
	if (!m || isRunning(id))
		return false;
	Run r;
	r.id = id;
	r.name = m->name;
	r.steps = m->steps;
	blog(LOG_INFO, "[macro] '%s' 실행 (%zu단계)", r.name.c_str(), r.steps.size());
	// 기다리기가 없으면 여기서 다 끝난다 (단축키 반응이 타이머를 기다리지 않게)
	if (advance(r)) {
		blog(LOG_INFO, "[macro] '%s' 끝", r.name.c_str());
		notify();
		return true;
	}
	runs_.push_back(std::move(r));
	notify();
	return true;
}

void Macros::runSteps(const std::string &name, std::vector<Step> steps)
{
	Run r;
	r.id = -(nextId_++); // 매크로 번호와 겹치지 않게
	r.name = name;
	r.steps = std::move(steps);
	if (!advance(r))
		runs_.push_back(std::move(r));
}

void Macros::stop(int id)
{
	const size_t before = runs_.size();
	runs_.erase(std::remove_if(runs_.begin(), runs_.end(), [id](const Run &r) { return r.id == id; }), runs_.end());
	if (runs_.size() != before) {
		blog(LOG_INFO, "[macro] 매크로 %d 멈춤", id);
		notify();
	}
}

void Macros::stopAll()
{
	if (runs_.empty())
		return;
	runs_.clear();
	notify();
}

void Macros::tick()
{
	if (runs_.empty())
		return;
	const uint64_t now = os_gettime_ns();
	bool changed = false;
	// 실행 중에 다른 매크로를 부르는 동작은 없으므로 runs_는 이 반복 중에 바뀌지 않는다
	for (auto it = runs_.begin(); it != runs_.end();) {
		if (it->waitUntilNs > now) {
			++it;
			continue;
		}
		it->waitUntilNs = 0;
		if (advance(*it)) {
			blog(LOG_INFO, "[macro] '%s' 끝", it->name.c_str());
			it = runs_.erase(it);
			changed = true;
		} else {
			++it;
		}
	}
	if (changed)
		notify();
}

bool Macros::advance(Run &run)
{
	while (run.next < run.steps.size()) {
		const Step &s = run.steps[run.next++];
		if (s.action == Action::Wait) {
			run.waitUntilNs = os_gettime_ns() + uint64_t(std::max(0, s.value)) * 1000000ULL;
			return false;
		}
		execute(run, s);
	}
	return true;
}

void Macros::execute(const Run &run, const Step &step)
{
	const ActionInfo &ai = info(step.action);
	auto fail = [&](const std::string &error) {
		blog(LOG_WARNING, "[macro] '%s' %s: %s", run.name.c_str(), ai.label, error.c_str());
		if (onError)
			onError(run.name, std::string(ai.label) + ": " + error);
	};
	Input *in = step.input;
	if (ai.needsInput && !in) {
		fail("Input not found");
		return;
	}
	const bool onMix = ai.mix && step.onMix;
	if (onMix && !(step.mix && step.mix->mixer())) {
		fail("Mix input not found");
		return;
	}
	Switcher &sw = onMix ? *step.mix->mixer() : studio_.switcher();
	const auto overlays = [&]() -> Overlays & { return onMix ? *studio_.mixOverlays(step.mix) : studio_.overlays(); };
	const auto effect = [&]() {
		const auto e = transitions::fromInt(step.value);
		return sw.isEffectAvailable(e) ? e : Switcher::Effect::Fade;
	};
	const int channel = std::clamp(step.value, 0, Overlays::kCount - 1);
	std::string error;
	switch (step.action) {
	case Action::Preview:
		sw.setPreview(in);
		break;
	case Action::Program:
		if (sw.program() != in)
			sw.sendToProgram(in, effect());
		break;
	case Action::Cut:
		sw.cut();
		break;
	case Action::Auto:
		sw.autoTransition(effect());
		break;
	case Action::FadeToBlack:
		sw.toggleFadeToBlack();
		break;
	case Action::OverlayIn:
		if (overlays().input(channel) != in)
			overlays().show(channel, in);
		break;
	case Action::OverlayOut:
		overlays().hide(channel);
		break;
	case Action::OverlayToggle:
		overlays().toggle(channel, in);
		break;
	case Action::RecordStart:
		if (!studio_.outputs().isRecording() && !studio_.outputs().startRecording(error))
			fail(error);
		break;
	case Action::RecordStop:
		studio_.outputs().stopRecording();
		break;
	case Action::IsoStart:
		// 이미 개별 녹화 중이면 그대로 둔다. 일부 입력만 실패해도 알림 (녹화는 계속)
		if (!studio_.outputs().isIsoRecording()) {
			if (!studio_.startIsoRecording(error) || !error.empty())
				fail(error);
		}
		break;
	case Action::IsoStop:
		studio_.outputs().stopIso();
		break;
	case Action::StreamStart:
		if (studio_.outputs().channels().empty())
			fail("Streaming destination not found");
		else if (!studio_.outputs().isStreaming() && !studio_.outputs().startStreaming(error))
			fail(error);
		else if (!error.empty())
			fail(error); // 일부 채널만 실패
		break;
	case Action::StreamStop:
		studio_.outputs().stopStreaming();
		break;
	case Action::PlaylistStart:
		if (!studio_.playlist().isRunning() && !studio_.playlist().start())
			fail("The PlayList is empty");
		break;
	case Action::PlaylistStop:
		studio_.playlist().stop();
		break;
	case Action::PlaylistNext:
		studio_.playlist().next();
		break;
	case Action::MediaPlay:
	case Action::MediaPause:
	case Action::MediaRestart:
		// 일시정지·재생은 실시간 입력에도 쓴다 (vMix Live Pause, D-062)
		if (!(step.action == Action::MediaRestart ? in->isMedia() : in->canPause())) {
			fail("Not a media input");
			break;
		}
		if (step.action == Action::MediaRestart) {
			in->setPaused(false);
			in->restart();
		} else {
			in->setPaused(step.action == Action::MediaPause);
		}
		break;
	case Action::SlideNext:
	case Action::SlidePrevious:
		if (!in->hasItems()) {
			fail("Not a PowerPoint, Photos or List input");
			break;
		}
		in->stepItem(step.action == Action::SlideNext ? 1 : -1);
		break;
	case Action::Mute:
	case Action::Unmute:
		studio_.setInputMuted(in, step.action == Action::Mute);
		break;
	case Action::Volume:
	{
		// 모니터 패널 볼륨 슬라이더와 같은 곡선 (vMix처럼 x³: 100% = 0 dB, 50% ≈ -18 dB)
		const float x = float(std::clamp(step.value, 0, 100)) / 100.0f;
		studio_.setInputVolume(in, x * x * x);
	}
		break;
	case Action::TitleIn:
	case Action::TitleOut:
		if (in->kind() != Input::Kind::Template)
			fail("Not a title input");
		else
			titles::play(in->content(), step.action == Action::TitleIn ? titles::Phase::In : titles::Phase::Out);
		break;
	case Action::CountdownStart:
	case Action::CountdownPause:
	case Action::CountdownStop:
		if (!Countdown::supports(in))
			fail("Not a title input");
		else if (step.action == Action::CountdownStart)
			studio_.countdown().start(in);
		else if (step.action == Action::CountdownPause)
			studio_.countdown().pause(in);
		else
			studio_.countdown().stop(in);
		break;
	case Action::PresetSelect:
		if (!studio_.selectTitlePreset(in, step.value - 1))
			fail("Title preset not found");
		break;
	case Action::PresetNext:
	case Action::PresetPrevious:
		if (!studio_.stepTitlePreset(in, step.action == Action::PresetNext ? 1 : -1))
			fail("Title preset not found");
		break;
	case Action::Wait:
		break;
	}
	blog(LOG_INFO, "[macro] '%s' · %s%s", run.name.c_str(), ai.label,
	     in ? (" · 입력 " + std::to_string(in->number())).c_str() : "");
}

void Macros::notify()
{
	if (onChanged)
		onChanged();
}

} // namespace goyo::core
