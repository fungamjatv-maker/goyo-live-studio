// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/AudioMeter.h"
#include "core/Input.h"

#include <algorithm>

namespace goyo::core {

namespace {

void storeMax(std::atomic<float> &slot, float value)
{
	float current = slot.load(std::memory_order_relaxed);
	while (value > current && !slot.compare_exchange_weak(current, value, std::memory_order_relaxed)) {
	}
}

} // namespace

AudioMeter::AudioMeter()
{
	volmeter_ = obs_volmeter_create(OBS_FADER_LOG);
	obs_volmeter_add_callback(volmeter_, &AudioMeter::updated, this);
}

AudioMeter::~AudioMeter()
{
	obs_volmeter_remove_callback(volmeter_, &AudioMeter::updated, this);
	obs_volmeter_destroy(volmeter_);
}

void AudioMeter::attach(Input *input)
{
	if (input && input->content())
		obs_volmeter_attach_source(volmeter_, input->content());
	else
		obs_volmeter_detach_source(volmeter_);
	left_ = kSilenceDb;
	right_ = kSilenceDb;
}

void AudioMeter::takePeaks(float &leftDb, float &rightDb)
{
	leftDb = left_.exchange(kSilenceDb, std::memory_order_relaxed);
	rightDb = right_.exchange(kSilenceDb, std::memory_order_relaxed);
}

void AudioMeter::updated(void *param, const float[MAX_AUDIO_CHANNELS], const float peak[MAX_AUDIO_CHANNELS],
			 const float[MAX_AUDIO_CHANNELS])
{
	// 오디오 스레드: 원자 변수에만 기록
	auto *self = static_cast<AudioMeter *>(param);
	const int channels = obs_volmeter_get_nr_channels(self->volmeter_);
	const float l = peak[0];
	const float r = channels > 1 ? peak[1] : peak[0];
	storeMax(self->left_, std::max(l, kSilenceDb));
	storeMax(self->right_, std::max(r, kSilenceDb));
}

} // namespace goyo::core
