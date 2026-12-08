// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/IsoAudio.h"

#include "core/BusAudio.h"

#include <util/platform.h>

#include <algorithm>
#include <cmath>

namespace goyo::core {

namespace {
// obs-source.c와 같은 값: 이 안의 차이는 이어지는 소리로 보고, 이보다 먼 시각은 입력만의 시계로 본다
constexpr int64_t kSmooth = 70000000;
constexpr int64_t kFar = 2000000000;
// 늦게 오는 소리(네트워크·영상 파일)를 기다리는 시간. 시각은 그대로라 싱크는 바뀌지 않는다
constexpr uint64_t kHold = 300000000;
constexpr size_t kMaxSeconds = 5;
} // namespace

IsoAudio::IsoAudio(obs_source_t *content) : content_(content)
{
	obs_audio_info oai = {};
	if (!obs_get_audio_info(&oai))
		return;
	rate_ = oai.samples_per_sec;
	channels_ = get_audio_channels(oai.speakers);
	samples_.resize(channels_);
	audio_output_info info = {};
	info.name = "GOYO input recording";
	info.samples_per_sec = oai.samples_per_sec;
	info.format = AUDIO_FORMAT_FLOAT_PLANAR;
	info.speakers = oai.speakers;
	info.input_callback = &IsoAudio::deliver;
	info.input_param = this;
	if (audio_output_open(&out_, &info) != AUDIO_OUTPUT_SUCCESS) {
		out_ = nullptr;
		blog(LOG_ERROR, "[iso] 입력 소리 출력을 열지 못함");
		return;
	}
	if (content_)
		obs_source_add_audio_capture_callback(content_, &IsoAudio::captured, this);
	clockFrom_ = BusAudio::audio();
	audio_output_connect(clockFrom_, 0, nullptr, &IsoAudio::clock, this);
}

IsoAudio::~IsoAudio()
{
	if (clockFrom_)
		audio_output_disconnect(clockFrom_, 0, &IsoAudio::clock, this);
	if (out_ && content_)
		obs_source_remove_audio_capture_callback(content_, &IsoAudio::captured, this);
	if (out_)
		audio_output_close(out_);
}

void IsoAudio::dropFront(size_t frames)
{
	for (auto &q : samples_)
		q.erase(q.begin(), q.begin() + std::ptrdiff_t(std::min(frames, q.size())));
	start_ += duration(frames);
}

// 입력의 오디오 스레드
void IsoAudio::captured(void *param, obs_source_t *, const struct audio_data *data, bool)
{
	auto *self = static_cast<IsoAudio *>(param);
	if (!data || !data->frames)
		return;
	const int64_t now = int64_t(os_gettime_ns());
	std::lock_guard lock(self->mutex_);
	int64_t ts = int64_t(data->timestamp) + self->adjust_;
	if (std::llabs(ts - now) > kFar) {
		self->adjust_ = now - int64_t(data->timestamp);
		ts = now;
	}
	auto &q = self->samples_;
	if (q[0].empty()) {
		self->start_ = self->next_ = uint64_t(ts);
	} else if (const int64_t gap = ts - int64_t(self->next_); gap > kSmooth && gap < kFar) {
		// 소리가 잠시 끊겼다가 다시 옴: 그만큼 무음
		const size_t frames = size_t(gap * int64_t(self->rate_) / 1000000000);
		for (auto &c : q)
			c.insert(c.end(), frames, 0.0f);
		self->next_ = uint64_t(ts);
	} else if (std::llabs(gap) > kSmooth) {
		// 뒤로 가거나(되감기) 멀리 뜀: 새로 시작
		for (auto &c : q)
			c.clear();
		self->start_ = self->next_ = uint64_t(ts);
	}
	for (size_t c = 0; c < self->channels_; ++c) {
		const auto *from = reinterpret_cast<const float *>(data->data[c] ? data->data[c] : data->data[0]);
		if (from)
			q[c].insert(q[c].end(), from, from + data->frames);
		else
			q[c].insert(q[c].end(), data->frames, 0.0f);
	}
	self->next_ += self->duration(data->frames);
	if (q[0].size() > self->rate_ * kMaxSeconds)
		self->dropFront(q[0].size() - self->rate_ * kMaxSeconds);
}

// 프로그램 소리 블록의 시각을 그대로 쓴다 (영상과 같은 시계)
void IsoAudio::clock(void *param, size_t, struct audio_data *data)
{
	auto *self = static_cast<IsoAudio *>(param);
	std::lock_guard lock(self->mutex_);
	self->times_.push_back(data->timestamp);
	if (self->times_.size() > 200)
		self->times_.pop_front();
}

bool IsoAudio::deliver(void *param, uint64_t, uint64_t, uint64_t *timestamp, uint32_t, struct audio_output_data *mixes)
{
	auto *self = static_cast<IsoAudio *>(param);
	std::lock_guard lock(self->mutex_);
	if (self->times_.empty() || self->times_.front() + kHold > os_gettime_ns())
		return false;
	const uint64_t t = self->times_.front();
	self->times_.pop_front();
	*timestamp = t;
	auto &q = self->samples_;
	size_t skip = 0; // 이 블록의 앞쪽 무음
	if (!q[0].empty()) {
		const int64_t frames = std::llround(double(int64_t(t) - int64_t(self->start_)) * self->rate_ / 1e9);
		if (frames > 0)
			self->dropFront(size_t(frames));
		else
			skip = size_t(std::min<int64_t>(-frames, AUDIO_OUTPUT_FRAMES));
	}
	const size_t n = std::min<size_t>(AUDIO_OUTPUT_FRAMES - skip, q[0].size());
	for (size_t c = 0; c < self->channels_; ++c) // 버퍼는 0으로 채워져 온다
		std::copy_n(q[c].begin(), n, mixes[0].data[c] + skip);
	if (n > 0) {
		for (auto &c : q)
			c.erase(c.begin(), c.begin() + std::ptrdiff_t(n));
		// 반올림이 쌓여 한 샘플씩 어긋나지 않게 블록 시각에 맞춘다
		self->start_ = t + self->duration(skip + n);
	}
	return true;
}

} // namespace goyo::core
