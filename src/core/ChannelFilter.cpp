// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/ChannelFilter.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace goyo::core::channel_filter {

namespace {

constexpr const char *kFilterId = "goyo_channel_filter";

struct Info {
	ChannelMode mode;
	const char *key;
};
constexpr Info kModes[] = {
	{ChannelMode::Stereo, "stereo"},
	{ChannelMode::MonoLeft, "mono_left"},
	{ChannelMode::MonoRight, "mono_right"},
	{ChannelMode::SeparateMono, "separate_mono"},
};

float peakOf(const float *s, uint32_t frames)
{
	float p = 0.0f;
	for (uint32_t i = 0; i < frames; ++i)
		p = std::max(p, std::fabs(s[i]));
	return p;
}

void keepMax(std::atomic<float> &slot, float v)
{
	float cur = slot.load(std::memory_order_relaxed);
	while (v > cur && !slot.compare_exchange_weak(cur, v, std::memory_order_relaxed)) {
	}
}

// 오디오 스레드. libobs 오디오는 float 평면 (data[0] = 왼쪽, data[1] = 오른쪽)
obs_audio_data *filterAudio(void *data, obs_audio_data *audio)
{
	auto *st = static_cast<State *>(data);
	float *l = reinterpret_cast<float *>(audio->data[0]);
	float *r = reinterpret_cast<float *>(audio->data[1]);
	if (!l || !r || audio->frames == 0)
		return audio; // 모노 출력 설정 등: 손대지 않음
	const uint32_t n = audio->frames;

	switch (ChannelMode(st->mode.load(std::memory_order_relaxed))) {
	case ChannelMode::MonoLeft:
		std::memcpy(r, l, n * sizeof(float));
		break;
	case ChannelMode::MonoRight:
		std::memcpy(l, r, n * sizeof(float));
		break;
	case ChannelMode::SeparateMono: {
		const float gl = st->gain[0].load(std::memory_order_relaxed);
		const float gr = st->gain[1].load(std::memory_order_relaxed);
		keepMax(st->peak[0], peakOf(l, n) * gl);
		keepMax(st->peak[1], peakOf(r, n) * gr);
		// 두 마이크를 각자 볼륨으로 섞어 좌우 양쪽에서 들리게 (vMix: 양쪽 채널에서 함께 들림)
		for (uint32_t i = 0; i < n; ++i) {
			const float m = l[i] * gl + r[i] * gr;
			l[i] = m;
			r[i] = m;
		}
		break;
	}
	case ChannelMode::Stereo:
		break;
	}
	return audio;
}

void registerFilter()
{
	static bool registered = false;
	if (registered)
		return;
	registered = true;
	obs_source_info info = {};
	info.id = kFilterId;
	info.type = OBS_SOURCE_TYPE_FILTER;
	info.output_flags = OBS_SOURCE_AUDIO;
	info.get_name = [](void *) -> const char * { return "GOYO 오디오 채널"; };
	info.create = [](obs_data_t *, obs_source_t *) -> void * { return new State(); };
	info.destroy = [](void *data) { delete static_cast<State *>(data); };
	info.filter_audio = filterAudio;
	obs_register_source(&info);
}

} // namespace

const char *modeKey(ChannelMode mode)
{
	for (const Info &i : kModes)
		if (i.mode == mode)
			return i.key;
	return "stereo";
}

bool modeFromKey(const char *key, ChannelMode &mode)
{
	if (!key)
		return false;
	for (const Info &i : kModes)
		if (std::strcmp(i.key, key) == 0) {
			mode = i.mode;
			return true;
		}
	return false;
}

obs_source_t *create()
{
	registerFilter();
	return obs_source_create_private(kFilterId, "GOYO 오디오 채널", nullptr);
}

State *stateOf(obs_source_t *filter)
{
	return filter ? static_cast<State *>(obs_obj_get_data(filter)) : nullptr;
}

} // namespace goyo::core::channel_filter
