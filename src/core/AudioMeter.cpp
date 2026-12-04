// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/AudioMeter.h"
#include "core/Input.h"

#include <algorithm>
#include <cmath>

namespace goyo::core {

namespace {

void storeMax(std::atomic<float> &slot, float value)
{
	float current = slot.load(std::memory_order_relaxed);
	while (value > current && !slot.compare_exchange_weak(current, value, std::memory_order_relaxed)) {
	}
}

} // namespace

AudioMeter::~AudioMeter()
{
	attach(nullptr);
}

void AudioMeter::attach(Input *input)
{
	// 콜백을 먼저 뗀다 (libobs가 콜백 목록 잠금을 잡으므로, 돌아오면 더는 불리지 않음)
	if (source_)
		obs_source_remove_audio_capture_callback(source_, &AudioMeter::captured, this);
	source_ = nullptr;
	input_ = input;
	left_ = 0.0f;
	right_ = 0.0f;
	audio_t *audio = obs_get_audio();
	channels_ = audio ? int(audio_output_get_channels(audio)) : 2;
	if (input && input->content()) {
		source_ = input->content();
		obs_source_add_audio_capture_callback(source_, &AudioMeter::captured, this);
	}
}

void AudioMeter::takePeaks(float &leftDb, float &rightDb)
{
	const float l = left_.exchange(0.0f, std::memory_order_relaxed);
	const float r = right_.exchange(0.0f, std::memory_order_relaxed);
	// 페이더 뒤 레벨 (vMix 입력 미터와 같음). 음소거면 무음
	const float fader = input_ && !input_->isMuted() ? input_->volume() : 0.0f;
	auto toDb = [fader](float peak) {
		const float v = peak * fader;
		return v > 0.0f ? std::max(obs_mul_to_db(v), kSilenceDb) : kSilenceDb;
	};
	leftDb = toDb(l);
	rightDb = toDb(r);
}

void AudioMeter::captured(void *param, obs_source_t *, const struct audio_data *data, bool)
{
	// 오디오 스레드: 원자 변수에만 기록. 데이터는 libobs 출력 형식(float 평면)
	auto *self = static_cast<AudioMeter *>(param);
	float peak[2] = {0.0f, 0.0f};
	const int channels = std::min(self->channels_, 2);
	for (int c = 0; c < channels; ++c) {
		const auto *samples = reinterpret_cast<const float *>(data->data[c]);
		if (!samples)
			continue;
		float m = 0.0f;
		for (uint32_t i = 0; i < data->frames; ++i)
			m = std::max(m, std::fabs(samples[i]));
		peak[c] = m;
	}
	if (channels < 2)
		peak[1] = peak[0];
	storeMax(self->left_, peak[0]);
	storeMax(self->right_, peak[1]);
}

} // namespace goyo::core
