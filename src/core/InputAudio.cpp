// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/InputAudio.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace goyo::core::input_audio {

namespace {

constexpr const char *kPreId = "goyo_input_pre";
constexpr const char *kPostId = "goyo_input_post";

struct ChannelInfo {
	ChannelMode mode;
	const char *key;
};
constexpr ChannelInfo kChannels[] = {
	{ChannelMode::Stereo, "stereo"},
	{ChannelMode::MonoLeft, "mono_left"},
	{ChannelMode::MonoRight, "mono_right"},
	{ChannelMode::SeparateMono, "separate_mono"},
};

float peakOf(const float *s, uint32_t n, float gain = 1.0f)
{
	float p = 0.0f;
	for (uint32_t i = 0; i < n; ++i)
		p = std::max(p, std::fabs(s[i]));
	return p * gain;
}

void keepMax(std::atomic<float> &slot, float v)
{
	float cur = slot.load(std::memory_order_relaxed);
	while (v > cur && !slot.compare_exchange_weak(cur, v, std::memory_order_relaxed)) {
	}
}

void keepChannel(PreState *st, int c, float v)
{
	keepMax(st->channelPeak[0][c], v);
	keepMax(st->channelPeak[1][c], v);
}

void scale(float *s, uint32_t n, float g)
{
	if (g == 1.0f)
		return;
	for (uint32_t i = 0; i < n; ++i)
		s[i] *= g;
}

// ---- 앞 필터 (오디오 스레드). libobs 오디오는 float 평면: data[0] = L, data[1] = R ----
obs_audio_data *preAudio(void *data, obs_audio_data *audio)
{
	auto *st = static_cast<PreState *>(data);
	float *l = reinterpret_cast<float *>(audio->data[0]);
	float *r = reinterpret_cast<float *>(audio->data[1]);
	const uint32_t n = audio->frames;
	if (!l || n == 0)
		return audio;
	if (!r) { // 모노 출력 설정: 볼륨만
		keepMax(st->inPeak[0], peakOf(l, n));
		const float g = st->channelGain[0].load(std::memory_order_relaxed);
		scale(l, n, g);
		keepChannel(st, 0, peakOf(l, n));
		return audio;
	}
	keepMax(st->inPeak[0], peakOf(l, n));
	keepMax(st->inPeak[1], peakOf(r, n));

	const float gl = st->channelGain[0].load(std::memory_order_relaxed);
	const float gr = st->channelGain[1].load(std::memory_order_relaxed);
	switch (ChannelMode(st->channel.load(std::memory_order_relaxed))) {
	case ChannelMode::Stereo:
		// 채널 믹서: L·R 볼륨 따로
		scale(l, n, gl);
		scale(r, n, gr);
		keepChannel(st, 0, peakOf(l, n));
		keepChannel(st, 1, peakOf(r, n));
		break;
	case ChannelMode::MonoLeft:
		scale(l, n, gl);
		keepChannel(st, 0, peakOf(l, n));
		std::memcpy(r, l, n * sizeof(float));
		break;
	case ChannelMode::MonoRight:
		scale(r, n, gr);
		keepChannel(st, 1, peakOf(r, n));
		std::memcpy(l, r, n * sizeof(float));
		break;
	case ChannelMode::SeparateMono:
		// 두 마이크를 각자 볼륨으로 섞어 좌우 양쪽에서 들리게 (vMix: 양쪽 채널에서 함께 들림)
		keepChannel(st, 0, peakOf(l, n, gl));
		keepChannel(st, 1, peakOf(r, n, gr));
		for (uint32_t i = 0; i < n; ++i) {
			const float m = l[i] * gl + r[i] * gr;
			l[i] = m;
			r[i] = m;
		}
		break;
	}
	return audio;
}

// ---- 뒤 필터: 게인 → 자동 게인 → 처리 후 미터 ----
// 자동 게인: 소리 크기(RMS)를 따라가다가 목표 -20 dBFS에 맞춰 -12 ~ +24 dB 사이로 천천히 바꾼다.
// 아주 작은 소리(-55 dBFS 아래, 말 사이 쉼·잡음)에서는 더 올리지 않는다 (잡음을 키우지 않게).
constexpr float kAgcTarget = 0.1f;     // -20 dBFS (RMS)
constexpr float kAgcFloor = 0.00178f;  // -55 dBFS
constexpr float kAgcMin = 0.251f;      // -12 dB
constexpr float kAgcMax = 15.85f;      // +24 dB

obs_audio_data *postAudio(void *data, obs_audio_data *audio)
{
	auto *st = static_cast<PostState *>(data);
	const uint32_t n = audio->frames;
	float *ch[2] = {reinterpret_cast<float *>(audio->data[0]), reinterpret_cast<float *>(audio->data[1])};
	if (!ch[0] || n == 0)
		return audio;
	const int count = ch[1] ? 2 : 1;

	const float gain = st->gain.load(std::memory_order_relaxed);
	for (int c = 0; c < count; ++c)
		scale(ch[c], n, gain);

	if (st->autoGain.load(std::memory_order_relaxed)) {
		double sum = 0.0;
		for (int c = 0; c < count; ++c)
			for (uint32_t i = 0; i < n; ++i)
				sum += double(ch[c][i]) * ch[c][i];
		const float rms = float(std::sqrt(sum / double(n * count)));
		// 소리 크기 따라가기: 커질 때 빠르게, 작아질 때 천천히
		st->agcEnv += (rms - st->agcEnv) * (rms > st->agcEnv ? 0.4f : 0.05f);
		float want = st->agcGain;
		if (st->agcEnv > kAgcFloor)
			want = std::clamp(kAgcTarget / st->agcEnv, kAgcMin, kAgcMax);
		// 줄일 때 빠르게(약 0.1초), 키울 때 천천히(약 2초)
		const float from = st->agcGain;
		const float to = from + (want - from) * (want < from ? 0.25f : 0.01f);
		for (int c = 0; c < count; ++c)
			for (uint32_t i = 0; i < n; ++i)
				ch[c][i] *= from + (to - from) * float(i) / float(n);
		st->agcGain = to;
		st->agcDb.store(20.0f * std::log10(std::max(to, 1e-6f)), std::memory_order_relaxed);
	} else {
		st->agcGain = 1.0f;
		st->agcEnv = 0.0f;
		st->agcDb.store(0.0f, std::memory_order_relaxed);
	}

	for (int c = 0; c < count; ++c)
		keepMax(st->outPeak[c], peakOf(ch[c], n));
	if (count == 1)
		keepMax(st->outPeak[1], peakOf(ch[0], n));
	return audio;
}

template <typename State>
void registerFilter(const char *id, const char *name, obs_audio_data *(*fn)(void *, obs_audio_data *))
{
	obs_source_info info = {};
	info.id = id;
	info.type = OBS_SOURCE_TYPE_FILTER;
	info.output_flags = OBS_SOURCE_AUDIO;
	info.get_name = [](void *type_data) -> const char * { return static_cast<const char *>(type_data); };
	info.type_data = const_cast<char *>(name);
	info.create = [](obs_data_t *, obs_source_t *) -> void * { return new State(); };
	info.destroy = [](void *data) { delete static_cast<State *>(data); };
	info.filter_audio = fn;
	obs_register_source(&info);
}

void registerAll()
{
	static bool registered = false;
	if (registered)
		return;
	registered = true;
	registerFilter<PreState>(kPreId, "GOYO 입력 오디오 (앞)", preAudio);
	registerFilter<PostState>(kPostId, "GOYO 입력 오디오 (뒤)", postAudio);
}

} // namespace

const char *channelKey(ChannelMode mode)
{
	for (const ChannelInfo &i : kChannels)
		if (i.mode == mode)
			return i.key;
	return "stereo";
}

bool channelFromKey(const char *key, ChannelMode &mode)
{
	if (!key)
		return false;
	for (const ChannelInfo &i : kChannels)
		if (std::strcmp(i.key, key) == 0) {
			mode = i.mode;
			return true;
		}
	return false;
}

obs_source_t *createPre()
{
	registerAll();
	return obs_source_create_private(kPreId, "GOYO 입력 오디오 (앞)", nullptr);
}

obs_source_t *createPost()
{
	registerAll();
	return obs_source_create_private(kPostId, "GOYO 입력 오디오 (뒤)", nullptr);
}

PreState *preOf(obs_source_t *filter)
{
	return filter ? static_cast<PreState *>(obs_obj_get_data(filter)) : nullptr;
}

PostState *postOf(obs_source_t *filter)
{
	return filter ? static_cast<PostState *>(obs_obj_get_data(filter)) : nullptr;
}

float takePeak(std::atomic<float> &slot)
{
	return slot.exchange(0.0f, std::memory_order_relaxed);
}

} // namespace goyo::core::input_audio
