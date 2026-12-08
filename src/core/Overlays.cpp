// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/Overlays.h"

#include "core/Input.h"
#include "core/TitleDesign.h"

#include <util/platform.h>

#include <algorithm>
#include <string>

namespace goyo::core {

Overlays::Overlays(obs_scene_t *mixScene) : mixScene_(mixScene)
{
	for (int i = 0; i < kCount; ++i) {
		const std::string name = "goyo-overlay-" + std::to_string(i + 1);
		transitions_[i] = transitions::create(name.c_str());
		if (!transitions_[i])
			continue;
		if (!mixScene_) {
			obs_set_output_source(uint32_t(kFirstChannel + i), transitions_[i]);
			continue;
		}
		MixView &v = mixViews_[size_t(i)];
		v.view = picture::createView(name.c_str(), picture::ViewMode::Silent);
		picture::setViewTarget(v.view, transitions_[i]);
		v.item = obs_scene_add(mixScene_, v.view);
	}
}

Overlays::~Overlays()
{
	// 출력 채널에서 먼저 떼고 전환 참조를 해제한다 (transitions_ 소멸)
	for (int i = 0; i < kCount; ++i) {
		if (transitions_[i]) {
			if (mixScene_) {
				obs_sceneitem_remove(mixViews_[size_t(i)].item);
				picture::setViewTarget(mixViews_[size_t(i)].view, nullptr);
			} else {
				obs_set_output_source(uint32_t(kFirstChannel + i), nullptr);
			}
			obs_transition_clear(transitions_[i]);
		}
	}
}

obs_data_t *Overlays::Settings::save() const
{
	obs_data_t *d = obs_data_create();
	obs_data_set_bool(d, "pip", pip);
	obs_data_set_int(d, "effect", int(effect));
	obs_data_set_int(d, "effect_ms", effectMs);
	obs_data_set_int(d, "duration_ms", durationMs);
	obs_data_set_int(d, "alpha", alpha);
	place.save(d);
	obs_data_set_int(d, "border_colour", border.colour);
	obs_data_set_double(d, "border_thickness", border.thickness);
	obs_data_set_double(d, "border_radius", border.radius);
	return d;
}

Overlays::Settings Overlays::Settings::load(obs_data_t *d)
{
	Settings s;
	if (!d || !obs_data_has_user_value(d, "effect"))
		return s;
	s.pip = obs_data_get_bool(d, "pip");
	s.effect = transitions::fromInt(obs_data_get_int(d, "effect"));
	if (transitions::isStinger(s.effect))
		s.effect = TransitionEffect::Fade;
	s.effectMs = std::clamp(int(obs_data_get_int(d, "effect_ms")), 0, 60000);
	s.durationMs = std::max(0, int(obs_data_get_int(d, "duration_ms")));
	s.alpha = std::clamp(int(obs_data_get_int(d, "alpha")), 0, 255);
	s.place = Placement::load(d);
	s.border.colour = uint32_t(obs_data_get_int(d, "border_colour"));
	s.border.thickness = float(obs_data_get_double(d, "border_thickness"));
	s.border.radius = float(obs_data_get_double(d, "border_radius"));
	return s;
}

OBSSource Overlays::wrap(int channel, Input *input)
{
	const Settings &st = settings_[size_t(channel)];
	Wrapper &w = wrappers_[size_t(channel)];
	w = Wrapper();
	if (!st.pip && st.alpha >= 255)
		return input->source();
	OBSSceneAutoRelease scene = obs_scene_create_private("goyo-overlay-scene");
	OBSSourceAutoRelease view = picture::createView("goyo-overlay-view", picture::ViewMode::Source);
	if (!scene || !view || !picture::setViewTarget(view, input->source()))
		return input->source();
	w.scene = obs_scene_get_source(scene);
	w.view = view.Get();
	w.item = obs_scene_add(scene, view);
	OBSSourceAutoRelease look = picture::createLook();
	if (look)
		obs_source_filter_add(w.scene, look);
	w.look = look.Get();
	applyStyle(channel);
	return w.scene;
}

void Overlays::applyStyle(int channel)
{
	const Settings &st = settings_[size_t(channel)];
	Wrapper &w = wrappers_[size_t(channel)];
	if (!w.scene)
		return;
	const Placement place = st.pip ? st.place : Placement();
	picture::setViewStyle(w.view, place.crop, st.pip ? st.border : Border());
	place.apply(w.item, false);
	Look look;
	look.alpha = float(st.alpha);
	picture::setLook(w.look, look);
}

void Overlays::setSettings(int channel, const Settings &settings)
{
	Settings &cur = settings_[size_t(channel)];
	if (cur == settings)
		return;
	cur = settings;
	Input *in = inputs_[size_t(channel)];
	if (!in)
		return;
	// 떠 있는 오버레이에 바로 보이게
	const bool needed = cur.pip || cur.alpha < 255;
	if (needed && wrappers_[size_t(channel)].scene)
		applyStyle(channel);
	else if (needed || wrappers_[size_t(channel)].scene)
		obs_transition_set(transitions_[size_t(channel)], wrap(channel, in));
}

void Overlays::setDurationMs(int ms)
{
	for (Settings &s : settings_)
		s.effectMs = ms;
}

void Overlays::finishLeaving(int channel)
{
	Leaving &l = leaving_[size_t(channel)];
	if (!l.input)
		return;
	Input *in = std::exchange(l.input, nullptr);
	obs_transition_set(transitions_[size_t(channel)], nullptr);
	titles::play(in->content(), titles::Phase::Rest); // 다음에 볼 때 다시 보이게
}

bool Overlays::shownElsewhere(int channel, const Input *input) const
{
	for (int i = 0; i < kCount; ++i)
		if (i != channel && (inputs_[size_t(i)] == input))
			return true;
	// Mix에서는 자막의 움직임을 건드리지 않는다 (본 출력과 함께 쓰는 자막이 다시 움직이지 않게)
	return mixScene_ || (isOnOutput && isOnOutput(input));
}

void Overlays::tick()
{
	for (int i = 0; i < kCount; ++i)
		if (leaving_[size_t(i)].input && os_gettime_ns() >= leaving_[size_t(i)].untilNs)
			finishLeaving(i);
	for (int i = 0; i < kCount; ++i)
		if (inputs_[i] && settings_[size_t(i)].durationMs > 0 &&
		    os_gettime_ns() - startedNs_[size_t(i)] >= uint64_t(settings_[size_t(i)].durationMs) * 1000000)
			hide(i);
}

void Overlays::toggle(int channel, Input *input)
{
	if (channel < 0 || channel >= kCount)
		return;
	if (inputs_[channel] == input)
		hide(channel);
	else
		show(channel, input);
}

void Overlays::show(int channel, Input *input, bool animate)
{
	if (channel < 0 || channel >= kCount || !transitions_[channel] || !input)
		return;
	if (mixScene_ && picture::contains(input->source(), obs_scene_get_source(mixScene_)))
		return; // 자기 자신을 다시 그리게 된다
	obs_source_t *tr = transitions_[channel];
	const Settings &st = settings_[size_t(channel)];
	// 사라지던 자막이 남아 있으면 먼저 뗀다 (같은 자막이면 바로 다시 나타난다)
	if (leaving_[size_t(channel)].input)
		finishLeaving(channel);
	for (Leaving &l : leaving_)
		if (l.input == input)
			finishLeaving(int(&l - leaving_.data()));
	OBSSource target = wrap(channel, input);
	transitions::setEffect(tr, st.effect);
	// 나타나는 움직임이 있는 자막은 채널 효과 대신 그 움직임으로. 다른 입력과 바꿀 때는 둘 다
	const bool moving = !shownElsewhere(channel, input) && inputs_[channel] != input && titles::enter(input->content(), animate);
	if (animate && !(moving && !inputs_[channel]) && st.effect != TransitionEffect::Cut && st.effectMs > 0)
		obs_transition_start(tr, OBS_TRANSITION_MODE_AUTO, uint32_t(st.effectMs), target);
	else
		obs_transition_set(tr, target);
	inputs_[channel] = input;
	startedNs_[size_t(channel)] = os_gettime_ns();
	blog(LOG_INFO, "[overlay] %d번 ← '%s'", channel + 1, input->name().c_str());
	notify();
}

void Overlays::hide(int channel, bool animate)
{
	if (channel < 0 || channel >= kCount || !transitions_[channel])
		return;
	if (!animate)
		finishLeaving(channel);
	if (!inputs_[channel])
		return;
	obs_source_t *tr = transitions_[channel];
	Input *in = inputs_[channel];
	const Settings &st = settings_[size_t(channel)];
	const int outMs = animate && in->kind() == Input::Kind::Template && !shownElsewhere(channel, in)
				  ? titles::totalMs(in->content(), titles::Phase::Out)
				  : 0;
	transitions::setEffect(tr, st.effect);
	if (outMs > 0) {
		titles::play(in->content(), titles::Phase::Out);
		leaving_[size_t(channel)] = {in, os_gettime_ns() + uint64_t(outMs + 60) * 1000000};
	} else if (animate && st.effect != TransitionEffect::Cut && st.effectMs > 0)
		obs_transition_start(tr, OBS_TRANSITION_MODE_AUTO, uint32_t(st.effectMs), nullptr);
	else
		obs_transition_set(tr, nullptr);
	inputs_[channel] = nullptr;
	wrappers_[size_t(channel)] = Wrapper(); // 화면은 전환이 끝날 때까지 전환이 잡고 있다
	blog(LOG_INFO, "[overlay] %d번 내림", channel + 1);
	notify();
}

Input *Overlays::input(int channel) const
{
	return channel >= 0 && channel < kCount ? inputs_[channel] : nullptr;
}

int Overlays::channelOf(const Input *input) const
{
	for (int i = 0; i < kCount; ++i)
		if (input && inputs_[i] == input)
			return i;
	return -1;
}

void Overlays::forgetInput(Input *input)
{
	bool changed = false;
	for (int i = 0; i < kCount; ++i) {
		if (leaving_[size_t(i)].input == input)
			finishLeaving(i);
		if (inputs_[i] == input) {
			// 페이드 중이어도 즉시 떼야 한다 (곧 소스가 해제됨)
			obs_transition_set(transitions_[i], nullptr);
			wrappers_[size_t(i)] = Wrapper();
			inputs_[i] = nullptr;
			changed = true;
		}
	}
	if (changed)
		notify();
}

void Overlays::notify()
{
	if (onChanged)
		onChanged();
}

} // namespace goyo::core
