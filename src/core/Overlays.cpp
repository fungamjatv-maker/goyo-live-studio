// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/Overlays.h"

#include "core/Input.h"

#include <string>

namespace goyo::core {

Overlays::Overlays()
{
	for (int i = 0; i < kCount; ++i) {
		const std::string name = "goyo-overlay-" + std::to_string(i + 1);
		transitions_[i] = obs_source_create_private("fade_transition", name.c_str(), nullptr);
		if (transitions_[i])
			obs_set_output_source(uint32_t(kFirstChannel + i), transitions_[i]);
	}
}

Overlays::~Overlays()
{
	// 출력 채널에서 먼저 떼고 전환 참조를 해제한다 (transitions_ 소멸)
	for (int i = 0; i < kCount; ++i) {
		if (transitions_[i]) {
			obs_set_output_source(uint32_t(kFirstChannel + i), nullptr);
			obs_transition_clear(transitions_[i]);
		}
	}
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
	obs_source_t *tr = transitions_[channel];
	if (animate)
		obs_transition_start(tr, OBS_TRANSITION_MODE_AUTO, uint32_t(durationMs_), input->source());
	else
		obs_transition_set(tr, input->source());
	inputs_[channel] = input;
	blog(LOG_INFO, "[overlay] %d번 ← '%s'", channel + 1, input->name().c_str());
	notify();
}

void Overlays::hide(int channel, bool animate)
{
	if (channel < 0 || channel >= kCount || !transitions_[channel] || !inputs_[channel])
		return;
	obs_source_t *tr = transitions_[channel];
	if (animate)
		obs_transition_start(tr, OBS_TRANSITION_MODE_AUTO, uint32_t(durationMs_), nullptr);
	else
		obs_transition_set(tr, nullptr);
	inputs_[channel] = nullptr;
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
		if (inputs_[i] == input) {
			// 페이드 중이어도 즉시 떼야 한다 (곧 소스가 해제됨)
			obs_transition_set(transitions_[i], nullptr);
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
