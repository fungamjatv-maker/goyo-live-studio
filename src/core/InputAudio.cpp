// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/InputAudio.h"

#include <util/platform.h>
#include <algorithm>
#include <type_traits>
#include <cmath>
#include <cstring>
#include <string>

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

void keepChannel(PreState *st, int c, float v)
{
	keepPeak(st->channelPeak[0][c], v);
	keepPeak(st->channelPeak[1][c], v);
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
	if (audio->data[0] && audio->frames)
		processPre(static_cast<PreState *>(data), reinterpret_cast<float *>(audio->data[0]),
			   reinterpret_cast<float *>(audio->data[1]), audio->frames);
	return audio;
}

// ---- 노이즈 게이트 → 10밴드 EQ → 컴프레서 (D-071) ----
// 조금씩 따라가는 값의 계수: 이 시간(초)이면 차이의 63 %를 따라간다
float follow(float seconds, float rate)
{
	return 1.0f - std::exp(-1.0f / (seconds * rate));
}

// 문턱보다 작아지면 0.1초 기다렸다가 0.1초 정도에 걸쳐 줄이고, 커지면 바로 연다 (좌우 함께)
void gate(PostState *st, float **ch, int count, uint32_t n, float rate)
{
	const float threshold = std::pow(10.0f, st->gateThreshold.load(std::memory_order_relaxed) / 20.0f);
	const float fall = follow(0.01f, rate), open = follow(0.001f, rate), close = follow(0.05f, rate);
	const int hold = int(0.1f * rate);
	for (uint32_t i = 0; i < n; ++i) {
		float v = std::fabs(ch[0][i]);
		if (count == 2)
			v = std::max(v, std::fabs(ch[1][i]));
		st->gateEnv = v > st->gateEnv ? v : st->gateEnv + (v - st->gateEnv) * fall;
		if (st->gateEnv >= threshold)
			st->gateHold = hold;
		else if (st->gateHold > 0)
			--st->gateHold;
		const bool on = st->gateHold > 0;
		st->gateGain += ((on ? 1.0f : 0.0f) - st->gateGain) * (on ? open : close);
		for (int c = 0; c < count; ++c)
			ch[c][i] *= st->gateGain;
	}
	st->gateOpen.store(st->gateHold > 0, std::memory_order_relaxed);
}

// 피킹 필터 (RBJ Audio EQ Cookbook), 한 옥타브 폭
void equalize(PostState *st, float **ch, int count, uint32_t n, float rate)
{
	constexpr float kQ = 1.414f, kPi = 3.14159265f;
	for (size_t b = 0; b < st->eq.size(); ++b) {
		PostState::Biquad &q = st->eq[b];
		const float db = st->eqDb[b].load(std::memory_order_relaxed);
		if (db != q.db) {
			q.db = db;
			const float w = 2.0f * kPi * std::min(float(AudioOptions::kEqHz[b]), rate * 0.45f) / rate;
			const float a = std::pow(10.0f, db / 40.0f), alpha = std::sin(w) / (2.0f * kQ), c = std::cos(w);
			const float a0 = 1.0f + alpha / a;
			q.b0 = (1.0f + alpha * a) / a0;
			q.b1 = -2.0f * c / a0;
			q.b2 = (1.0f - alpha * a) / a0;
			q.a1 = q.b1;
			q.a2 = (1.0f - alpha / a) / a0;
		}
		if (db == 0.0f) {
			q.z1[0] = q.z1[1] = q.z2[0] = q.z2[1] = 0.0f;
			continue;
		}
		for (int c = 0; c < count; ++c) {
			float z1 = q.z1[c], z2 = q.z2[c];
			for (uint32_t i = 0; i < n; ++i) {
				const float x = ch[c][i], y = q.b0 * x + z1;
				z1 = q.b1 * x - q.a1 * y + z2;
				z2 = q.b2 * x - q.a2 * y;
				ch[c][i] = y;
			}
			q.z1[c] = std::fabs(z1) < 1e-20f ? 0.0f : z1; // 아주 작은 수가 남아 느려지지 않게
			q.z2[c] = std::fabs(z2) < 1e-20f ? 0.0f : z2;
		}
	}
}

// 문턱을 넘은 만큼을 비율로 줄인다. 크기는 최대값을 5 ms로 올리고 100 ms로 내린다 (좌우 함께)
void compress(PostState *st, float **ch, int count, uint32_t n, float rate)
{
	const float ratio = std::max(1.0f, st->compRatio.load(std::memory_order_relaxed));
	const float thresholdDb = st->compThreshold.load(std::memory_order_relaxed);
	const float threshold = std::pow(10.0f, thresholdDb / 20.0f), power = 1.0f / ratio - 1.0f;
	const float attack = follow(0.005f, rate), release = follow(0.1f, rate);
	float least = 1.0f;
	for (uint32_t i = 0; i < n; ++i) {
		float v = std::fabs(ch[0][i]);
		if (count == 2)
			v = std::max(v, std::fabs(ch[1][i]));
		st->compEnv += (v - st->compEnv) * (v > st->compEnv ? attack : release);
		if (st->compEnv <= threshold)
			continue;
		const float g = std::pow(st->compEnv / threshold, power);
		least = std::min(least, g);
		for (int c = 0; c < count; ++c)
			ch[c][i] *= g;
	}
	st->compDb.store(20.0f * std::log10(least), std::memory_order_relaxed);
}

// ---- 뒤 필터: 게이트 → EQ → 컴프레서 → 게인 → 자동 게인 → 처리 후 미터 ----
// 자동 게인: 소리 크기(RMS)를 따라가다가 목표 -20 dBFS에 맞춰 -12 ~ +24 dB 사이로 천천히 바꾼다.
// 아주 작은 소리(-55 dBFS 아래, 말 사이 쉼·잡음)에서는 더 올리지 않는다 (잡음을 키우지 않게).
constexpr float kAgcTarget = 0.1f;     // -20 dBFS (RMS)
constexpr float kAgcFloor = 0.00178f;  // -55 dBFS
constexpr float kAgcMin = 0.251f;      // -12 dB
constexpr float kAgcMax = 15.85f;      // +24 dB

// 자동 덕킹 (D-119): 목소리 입력이 마지막으로 말한 시각. 모든 입력이 함께 본다 (오디오 스레드)
std::atomic<uint64_t> g_lastVoiceNs{0};
constexpr uint64_t kDuckHoldNs = 400000000ULL; // 말이 끊겨도 0.4초는 그대로 (숨 쉬는 사이에 음악이 튀지 않게)

// 목소리 입력: 음소거 · 페이더 0이면 말해도 음악을 줄이지 않는다
void detectVoice(PostState *st, float **ch, int count, uint32_t n)
{
	bool live = true;
	if (obs_source_t *parent = st->context ? obs_filter_get_parent(st->context) : nullptr)
		live = !obs_source_muted(parent) && obs_source_get_volume(parent) > 0.001f;
	double sum = 0.0;
	for (int c = 0; c < count; ++c)
		for (uint32_t i = 0; i < n; ++i)
			sum += double(ch[c][i]) * ch[c][i];
	const float rms = float(std::sqrt(sum / double(std::max<uint32_t>(1, n) * uint32_t(count))));
	const bool on = live && rms > st->duckThreshold.load(std::memory_order_relaxed);
	st->speaking.store(on, std::memory_order_relaxed);
	if (on)
		g_lastVoiceNs.store(os_gettime_ns(), std::memory_order_relaxed);
}

// 음악 입력: 누가 말하면 부드럽게 줄이고(시정수 0.1초), 말이 끝나면 천천히 되돌린다(시정수 0.5초)
void duck(PostState *st, float **ch, int count, uint32_t n, float rate)
{
	const uint64_t last = g_lastVoiceNs.load(std::memory_order_relaxed);
	const bool voice = last && os_gettime_ns() - last < kDuckHoldNs;
	const float target = voice ? st->duckAmount.load(std::memory_order_relaxed) : 1.0f;
	const float down = 1.0f - std::exp(-1.0f / (0.1f * rate));
	const float up = 1.0f - std::exp(-1.0f / (0.5f * rate));
	float g = st->duckGain;
	for (uint32_t i = 0; i < n; ++i) {
		g += (target - g) * (target < g ? down : up);
		for (int c = 0; c < count; ++c)
			ch[c][i] *= g;
	}
	st->duckGain = g;
	st->duckDb.store(20.0f * std::log10(std::max(g, 1e-6f)), std::memory_order_relaxed);
}

obs_audio_data *postAudio(void *data, obs_audio_data *audio)
{
	float *ch[2] = {reinterpret_cast<float *>(audio->data[0]), reinterpret_cast<float *>(audio->data[1])};
	if (ch[0] && audio->frames)
		processPost(static_cast<PostState *>(data), ch, ch[1] ? 2 : 1, audio->frames,
			    float(audio_output_get_sample_rate(obs_get_audio())));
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
	info.create = [](obs_data_t *, obs_source_t *context) -> void * {
		auto *s = new State();
		if constexpr (std::is_same_v<State, PostState>)
			s->context = context;
		return s;
	};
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

void keepPeak(std::atomic<float> &slot, float v)
{
	float cur = slot.load(std::memory_order_relaxed);
	while (v > cur && !slot.compare_exchange_weak(cur, v, std::memory_order_relaxed)) {
	}
}

void processPre(PreState *st, float *l, float *r, uint32_t n)
{
	if (!r) { // 모노 출력 설정: 볼륨만
		keepPeak(st->inPeak[0], peakOf(l, n));
		const float g = st->channelGain[0].load(std::memory_order_relaxed);
		scale(l, n, g);
		keepChannel(st, 0, peakOf(l, n));
		return;
	}
	keepPeak(st->inPeak[0], peakOf(l, n));
	keepPeak(st->inPeak[1], peakOf(r, n));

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
}

void processPost(PostState *st, float **ch, int count, uint32_t n, float rate)
{
	st->plugins.process(ch, count, n);
	if (st->gateOn.load(std::memory_order_relaxed)) {
		gate(st, ch, count, n, rate);
	} else {
		st->gateGain = 1.0f;
		st->gateOpen.store(true, std::memory_order_relaxed);
	}
	if (st->eqOn.load(std::memory_order_relaxed))
		equalize(st, ch, count, n, rate);
	if (st->compOn.load(std::memory_order_relaxed))
		compress(st, ch, count, n, rate);
	else
		st->compDb.store(0.0f, std::memory_order_relaxed);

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

	// 자동 덕킹 (D-119): 목소리는 처리 뒤 크기로 말하는지 보고, 음악은 줄인다 (둘 다인 입력은 자기를 줄이지 않는다)
	const bool voice = st->duckVoice.load(std::memory_order_relaxed);
	if (voice)
		detectVoice(st, ch, count, n);
	else
		st->speaking.store(false, std::memory_order_relaxed);
	if (st->duckMusic.load(std::memory_order_relaxed) && !voice) {
		duck(st, ch, count, n, rate);
	} else if (st->duckGain != 1.0f) {
		st->duckGain = 1.0f;
		st->duckDb.store(0.0f, std::memory_order_relaxed);
	}

	for (int c = 0; c < count; ++c)
		keepPeak(st->outPeak[c], peakOf(ch[c], n));
	if (count == 1)
		keepPeak(st->outPeak[1], peakOf(ch[0], n));
}

AudioOptions limited(AudioOptions o)
{
	o.gainDb = std::clamp(o.gainDb, 0.0f, AudioOptions::kMaxGainDb);
	o.delayMs = std::clamp(o.delayMs, 0, AudioOptions::kMaxDelayMs);
	for (float &g : o.channelGain)
		g = std::clamp(g, 0.0f, 1.0f);
	for (float &g : o.busGain)
		g = std::clamp(g, 0.0f, 1.0f);
	o.headphones = std::clamp(o.headphones, 0.0f, 1.0f);
	for (float &db : o.eqDb)
		db = std::clamp(db, -AudioOptions::kMaxEqDb, AudioOptions::kMaxEqDb);
	o.compRatio = std::clamp(o.compRatio, 1.0f, AudioOptions::kMaxRatio);
	o.compThreshold = std::clamp(o.compThreshold, -60.0f, 0.0f);
	o.gateThreshold = std::clamp(o.gateThreshold, -100.0f, 0.0f);
	o.denoise = std::clamp(o.denoise, 0, 2);
	o.denoiseLevel = std::clamp(o.denoiseLevel, -60, -5);
	o.duckThresholdDb = std::clamp(o.duckThresholdDb, -70.0f, -5.0f);
	o.duckAmountDb = std::clamp(o.duckAmountDb, -40.0f, -3.0f);
	return o;
}

void configure(PreState *pre, PostState *post, const AudioOptions &o)
{
	if (pre) {
		pre->channelGain[0].store(o.channelGain[0]);
		pre->channelGain[1].store(o.channelGain[1]);
		pre->channel.store(int(o.channel));
	}
	if (post) {
		post->gain.store(std::pow(10.0f, o.gainDb / 20.0f));
		post->autoGain.store(o.autoGain);
		for (size_t i = 0; i < o.eqDb.size(); ++i)
			post->eqDb[i].store(o.eqDb[i]);
		post->eqOn.store(o.eqOn);
		post->compRatio.store(o.compRatio);
		post->compThreshold.store(o.compThreshold);
		post->compOn.store(o.compOn);
		post->gateThreshold.store(o.gateThreshold);
		post->gateOn.store(o.gateOn);
		post->duckThreshold.store(std::pow(10.0f, o.duckThresholdDb / 20.0f));
		post->duckAmount.store(std::pow(10.0f, o.duckAmountDb / 20.0f));
		post->duckVoice.store(o.duckVoice);
		post->duckMusic.store(o.duckMusic);
	}
}

static constexpr const char *kBusGainKeys[AudioOptions::kBuses] = {"bus_m_gain", "bus_a_gain", "bus_b_gain", "bus_c_gain", "bus_d_gain"};

void save(obs_data_t *item, const AudioOptions &a)
{
	obs_data_set_string(item, "channel", channelKey(a.channel));
	obs_data_set_double(item, "gain_l", a.channelGain[0]);
	obs_data_set_double(item, "gain_r", a.channelGain[1]);
	obs_data_set_double(item, "gain_db", a.gainDb);
	obs_data_set_bool(item, "auto_gain", a.autoGain);
	obs_data_set_int(item, "delay_ms", a.delayMs);
	for (int b = 0; b < AudioOptions::kBuses; ++b)
		obs_data_set_double(item, kBusGainKeys[b], a.busGain[size_t(b)]);
	obs_data_set_double(item, "headphones", a.headphones);
	obs_data_set_bool(item, "mixer_visible", a.visibleInMixer);
	obs_data_set_bool(item, "solo_pfl", a.soloPfl);
	obs_data_set_bool(item, "eq", a.eqOn);
	for (size_t b = 0; b < a.eqDb.size(); ++b)
		obs_data_set_double(item, ("eq_" + std::to_string(AudioOptions::kEqHz[b])).c_str(), a.eqDb[b]);
	obs_data_set_bool(item, "comp", a.compOn);
	obs_data_set_double(item, "comp_ratio", a.compRatio);
	obs_data_set_double(item, "comp_threshold", a.compThreshold);
	obs_data_set_bool(item, "gate", a.gateOn);
	obs_data_set_double(item, "gate_threshold", a.gateThreshold);
	obs_data_set_int(item, "denoise", a.denoise);
	obs_data_set_int(item, "denoise_level", a.denoiseLevel);
	obs_data_set_bool(item, "duck_voice", a.duckVoice);
	obs_data_set_double(item, "duck_threshold", a.duckThresholdDb);
	obs_data_set_bool(item, "duck_music", a.duckMusic);
	obs_data_set_double(item, "duck_amount", a.duckAmountDb);
}

AudioOptions load(obs_data_t *item)
{
	AudioOptions a;
	channelFromKey(obs_data_get_string(item, "channel"), a.channel);
	auto dbl = [item](const char *key, double def) {
		obs_data_set_default_double(item, key, def);
		return float(obs_data_get_double(item, key));
	};
	a.channelGain[0] = dbl("gain_l", 1.0);
	a.channelGain[1] = dbl("gain_r", 1.0);
	a.gainDb = dbl("gain_db", 0.0);
	a.autoGain = obs_data_get_bool(item, "auto_gain");
	a.delayMs = int(obs_data_get_int(item, "delay_ms"));
	for (int b = 0; b < AudioOptions::kBuses; ++b)
		a.busGain[size_t(b)] = dbl(kBusGainKeys[b], 1.0);
	a.headphones = dbl("headphones", 1.0);
	obs_data_set_default_bool(item, "mixer_visible", true);
	a.visibleInMixer = obs_data_get_bool(item, "mixer_visible");
	a.soloPfl = obs_data_get_bool(item, "solo_pfl");
	a.eqOn = obs_data_get_bool(item, "eq");
	for (size_t b = 0; b < a.eqDb.size(); ++b)
		a.eqDb[b] = dbl(("eq_" + std::to_string(AudioOptions::kEqHz[b])).c_str(), 0.0);
	a.compOn = obs_data_get_bool(item, "comp");
	a.compRatio = dbl("comp_ratio", 1.0);
	a.compThreshold = dbl("comp_threshold", -18.0);
	a.gateOn = obs_data_get_bool(item, "gate");
	a.gateThreshold = dbl("gate_threshold", -100.0);
	a.denoise = int(obs_data_get_int(item, "denoise"));
	obs_data_set_default_int(item, "denoise_level", -30);
	a.denoiseLevel = int(obs_data_get_int(item, "denoise_level"));
	a.duckVoice = obs_data_get_bool(item, "duck_voice");
	a.duckThresholdDb = dbl("duck_threshold", -40.0);
	a.duckMusic = obs_data_get_bool(item, "duck_music");
	a.duckAmountDb = dbl("duck_amount", -15.0);
	return limited(a);
}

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
