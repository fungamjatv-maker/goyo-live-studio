// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/BusAudio.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#ifdef __APPLE__
#include <pthread/qos.h>
#endif

namespace goyo::core {

namespace {

std::atomic<audio_t *> current{nullptr};
constexpr size_t kMaxQueue = 47; // 약 1초. 우리 스레드가 이만큼 밀리면 오래된 것부터 버린다

// 소리를 섞는 스레드의 우선순위를 올린다 (D-082). Windows에서는 libobs가 "Audio"로 올리지만 macOS에서는 보통 우선순위라
// 다른 일이 많으면 50 ms 넘게 늦게 깨어나 장치로 듣는 소리가 끊겼다. 스레드 자신만 바꿀 수 있어 콜백에서 한 번 부른다
void raisePriority()
{
#ifdef __APPLE__
	thread_local bool done = false;
	if (done)
		return;
	done = true;
	if (pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0) != 0)
		blog(LOG_WARNING, "[bus-audio] 오디오 스레드 우선순위를 올리지 못함");
#endif
}

} // namespace

audio_t *BusAudio::audio()
{
	audio_t *a = current.load();
	return a ? a : obs_get_audio();
}

BusAudio::BusAudio()
{
	obs_audio_info oai = {};
	if (!obs_get_audio_info(&oai)) {
		blog(LOG_ERROR, "[bus-audio] 오디오가 준비되지 않음");
		return;
	}
	rate_ = oai.samples_per_sec;
	channels_ = int(get_audio_channels(oai.speakers));
	for (Mix &m : mixes_)
		for (auto &d : m.delay)
			d.assign(size_t(rate_) * AudioOptions::kMaxDelayMs / 1000 + 1, 0.0f);

	audio_output_info info = {};
	info.name = "GOYO buses";
	info.samples_per_sec = oai.samples_per_sec;
	info.format = AUDIO_FORMAT_FLOAT_PLANAR;
	info.speakers = oai.speakers;
	info.input_callback = &BusAudio::deliver;
	info.input_param = this;
	if (audio_output_open(&out_, &info) != AUDIO_OUTPUT_SUCCESS) {
		out_ = nullptr;
		blog(LOG_ERROR, "[bus-audio] 버스 처리용 오디오 출력을 열지 못함: 버스 설정과 페이더가 적용되지 않음");
		return;
	}
	current = out_;
	// 자르지 않은 소리로 받는다: 섞인 소리가 0 dB를 넘어도 컴프레서·페이더로 줄일 수 있게
	audio_convert_info conversion = {};
	conversion.allow_clipping = true;
	for (size_t i = 0; i < size_t(kMixes); ++i)
		audio_output_connect(obs_get_audio(), i, &conversion, &BusAudio::captured, this);
}

BusAudio::~BusAudio()
{
	if (!out_)
		return;
	for (size_t i = 0; i < size_t(kMixes); ++i)
		audio_output_disconnect(obs_get_audio(), i, &BusAudio::captured, this);
	current = nullptr;
	audio_output_close(out_);
}

void BusAudio::setOptions(int mix, const AudioOptions &o)
{
	Mix &m = mixes_[size_t(mix)];
	input_audio::configure(&m.pre, &m.post, o);
	m.delayFrames = size_t(std::clamp(o.delayMs, 0, AudioOptions::kMaxDelayMs)) * rate_ / 1000;
}

void BusAudio::setVolume(int mix, float mul)
{
	mixes_[size_t(mix)].volume = std::max(0.0f, mul);
}

void BusAudio::takePre(int mix, float &left, float &right)
{
	auto &p = mixes_[size_t(mix)].pre.inPeak;
	left = input_audio::takePeak(p[0]);
	right = input_audio::takePeak(p[1]);
}

void BusAudio::takeChannels(int mix, float &left, float &right)
{
	auto &p = mixes_[size_t(mix)].pre.channelPeak[1];
	left = input_audio::takePeak(p[0]);
	right = input_audio::takePeak(p[1]);
}

void BusAudio::takePost(int mix, int reader, float &left, float &right)
{
	auto &p = mixes_[size_t(mix)].outPeak[size_t(reader)];
	left = input_audio::takePeak(p[0]);
	right = input_audio::takePeak(p[1]);
}

void BusAudio::fadeTo(int mix, float level, int ms)
{
	Mix &m = mixes_[size_t(mix)];
	m.fadeStep = 1.0f / std::max(1.0f, float(ms) * float(rate_) / 1000.0f);
	m.fade = level;
}

float BusAudio::takeAlert()
{
	return input_audio::takePeak(alert_);
}

void BusAudio::add(int from, int to, float &now, float goal)
{
	if (now == 0.0f && goal == 0.0f)
		return;
	constexpr int n = AUDIO_OUTPUT_FRAMES;
	for (int c = 0; c < channels_; ++c) {
		const float *in = work_.samples[from][c];
		float *out = work_.samples[to][c];
		for (int i = 0; i < n; ++i)
			out[i] += in[i] * (now + (goal - now) * float(i + 1) / float(n));
	}
	now = goal;
}

void BusAudio::process(int mix)
{
	Mix &m = mixes_[size_t(mix)];
	constexpr uint32_t n = AUDIO_OUTPUT_FRAMES;
	const int count = std::min(channels_, 2);
	float *ch[2] = {work_.samples[mix][0], count == 2 ? work_.samples[mix][1] : nullptr};
	input_audio::processPre(&m.pre, ch[0], count == 2 ? ch[1] : nullptr, n);
	input_audio::processPost(&m.post, ch, count, n, float(rate_));

	// 지연: 늘 적어 두고 delay만큼 앞의 샘플을 읽는다
	const size_t size = m.delay[0].size(), delay = m.delayFrames.load(std::memory_order_relaxed);
	for (int c = 0; c < count; ++c) {
		size_t w = m.delayPos;
		for (uint32_t i = 0; i < n; ++i) {
			m.delay[c][w] = ch[c][i];
			ch[c][i] = m.delay[c][w >= delay ? w - delay : w + size - delay];
			w = w + 1 == size ? 0 : w + 1;
		}
	}
	m.delayPos = (m.delayPos + n) % size;

	const float from = m.volumeNow, to = m.volume.load(std::memory_order_relaxed);
	m.volumeNow = to;
	const float fadeTo = m.fade.load(std::memory_order_relaxed), fadeStep = m.fadeStep.load(std::memory_order_relaxed);
	const float fadeFrom = m.fadeNow;
	for (int c = 0; c < count; ++c) {
		float peak = 0.0f;
		m.fadeNow = fadeFrom;
		for (uint32_t i = 0; i < n; ++i) {
			if (m.fadeNow != fadeTo)
				m.fadeNow = m.fadeNow < fadeTo ? std::min(fadeTo, m.fadeNow + fadeStep) : std::max(fadeTo, m.fadeNow - fadeStep);
			ch[c][i] *= (from + (to - from) * float(i + 1) / float(n)) * m.fadeNow;
			peak = std::max(peak, std::fabs(ch[c][i]));
		}
		peak = std::min(peak, 1.0f); // 나갈 때 0 dBFS에서 잘린다
		for (auto &reader : m.outPeak) {
			input_audio::keepPeak(reader[c], peak);
			if (count == 1)
				input_audio::keepPeak(reader[1], peak);
		}
		if (&m == &mixes_[0])
			input_audio::keepPeak(alert_, peak);
	}
}

void BusAudio::captured(void *param, size_t mix, struct audio_data *data)
{
	raisePriority(); // libobs 오디오 스레드
	auto *self = static_cast<BusAudio *>(param);
	if (mix == 0) {
		self->filled_ = 0;
		self->work_.timestamp = data->timestamp;
	}
	// 붙이거나 떼는 중에는 트랙 일부만 올 수 있다: 트랙이 모두 모인 블록만 쓴다
	if (int(mix) != self->filled_ || data->timestamp != self->work_.timestamp || data->frames != AUDIO_OUTPUT_FRAMES)
		return;
	for (int c = 0; c < self->channels_; ++c)
		std::memcpy(self->work_.samples[mix][c], data->data[c], sizeof(float) * AUDIO_OUTPUT_FRAMES);
	if (++self->filled_ < kMixes)
		return;
	const bool solo = self->solo_.load(std::memory_order_relaxed);
	for (int bus = 1; bus < kHeadphones; ++bus) {
		self->process(bus);
		Mix &m = self->mixes_[size_t(bus)];
		const bool on = m.toMaster.load(std::memory_order_relaxed);
		self->add(bus, 0, m.toMasterNow, on ? 1.0f : 0.0f);
		self->add(bus, kHeadphones, m.toHeadphonesNow, on && !solo ? 1.0f : 0.0f);
	}
	self->process(0);
	if (self->followMaster_.load(std::memory_order_relaxed))
		std::memcpy(self->work_.samples[kHeadphones], self->work_.samples[0], sizeof(self->work_.samples[0]));
	else
		self->process(kHeadphones);
	std::lock_guard lock(self->mutex_);
	if (self->queue_.size() >= kMaxQueue) {
		self->queue_.pop_front();
		blog(LOG_WARNING, "[bus-audio] 소리를 제때 내보내지 못해 한 블록을 버림");
	}
	self->queue_.push_back(self->work_);
}

bool BusAudio::deliver(void *param, uint64_t, uint64_t, uint64_t *timestamp, uint32_t, struct audio_output_data *mixes)
{
	raisePriority(); // 우리 출력의 스레드
	auto *self = static_cast<BusAudio *>(param);
	std::lock_guard lock(self->mutex_);
	if (self->queue_.empty())
		return false; // 아직 새 소리가 없음: 이번 차례는 건너뛴다
	const Block &b = self->queue_.front();
	*timestamp = b.timestamp;
	for (int m = 0; m < kMixes; ++m)
		for (int c = 0; c < self->channels_; ++c)
			std::memcpy(mixes[m].data[c], b.samples[m][c], sizeof(b.samples[m][c]));
	self->queue_.pop_front();
	return true;
}

} // namespace goyo::core
