// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/BusOutput.h"

#include "core/BusAudio.h"

#include <obs.h>

#include <QAudioDevice>
#include <QAudioFormat>
#include <QAudioSink>
#include <QMediaDevices>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <vector>

namespace goyo::core {

namespace {

constexpr int kChannels = 2;          // 장치로는 스테레오로 보낸다 (libobs 출력이 모노면 두 채널에 같게)
constexpr int kTargetMs = 40;         // 장치 쪽이 꺼내기 시작하기 전 쌓아 둘 양
constexpr int kMaxMs = 200;           // 이보다 많이 쌓이면 오래된 것부터 버린다 (지연이 계속 늘지 않게)

// 단순 링 버퍼 (인터리브 float). 오디오 스레드(libobs) 쓰기 ↔ 장치 스레드(Qt) 읽기, 잠금으로 보호
class Ring {
public:
	void reset(size_t capacity)
	{
		std::lock_guard lock(mutex_);
		buf_.assign(capacity, 0.0f);
		read_ = write_ = size_ = 0;
		primed_ = false;
	}
	void push(const float *data, size_t count, size_t target)
	{
		std::lock_guard lock(mutex_);
		const size_t cap = buf_.size();
		if (cap == 0)
			return;
		for (size_t i = 0; i < count; ++i) {
			buf_[write_] = data[i];
			write_ = (write_ + 1) % cap;
			if (size_ == cap)
				read_ = (read_ + 1) % cap; // 가득 차면 가장 오래된 샘플을 버린다
			else
				++size_;
		}
		if (size_ >= target)
			primed_ = true;
	}
	// 내보내다 모자라면 나머지를 0으로 채우고 false
	bool pop(float *out, size_t count)
	{
		std::lock_guard lock(mutex_);
		if (!primed_) {
			std::fill(out, out + count, 0.0f);
			return true; // 쌓는 중 (시작할 때, 끊긴 뒤): 끊김으로 세지 않는다
		}
		const size_t cap = buf_.size();
		const size_t n = std::min(count, size_);
		for (size_t i = 0; i < n; ++i) {
			out[i] = buf_[read_];
			read_ = (read_ + 1) % cap;
		}
		size_ -= n;
		if (n < count) {
			std::fill(out + n, out + count, 0.0f);
			primed_ = false; // 다시 조금 쌓일 때까지 무음 (끊김이 잦게 반복되지 않게)
			return false;
		}
		return true;
	}

private:
	std::mutex mutex_;
	std::vector<float> buf_;
	size_t read_ = 0, write_ = 0, size_ = 0;
	bool primed_ = false;
};

QAudioDevice findDevice(const std::string &id)
{
	if (id == "default")
		return QMediaDevices::defaultAudioOutput();
	const QByteArray want = QByteArray::fromStdString(id);
	for (const QAudioDevice &d : QMediaDevices::audioOutputs())
		if (d.id() == want)
			return d;
	return {};
}

} // namespace

struct BusOutput::Impl {
	size_t mix = 0;
	uint32_t rate = 48000;
	size_t obsChannels = 2;
	Ring ring;
	size_t target = 0;
	std::vector<float> scratch; // 오디오 스레드 전용
	std::atomic<size_t> underruns{0};
	std::atomic<float> outPeak{0.0f};
	std::atomic<float> gain{1.0f};
	std::atomic<long long> playedSamples{0}; // 장치가 가져간 샘플 수 (인터리브)
	std::unique_ptr<QAudioSink> sink;

	// libobs 오디오 스레드: 트랙 믹스(플래너 float) → 스테레오 인터리브로 링에
	static void rawAudio(void *param, size_t, struct audio_data *data)
	{
		auto *self = static_cast<Impl *>(param);
		if (!data || !data->data[0])
			return;
		const uint32_t frames = data->frames;
		self->scratch.resize(size_t(frames) * kChannels);
		const auto *l = reinterpret_cast<const float *>(data->data[0]);
		const auto *r = (self->obsChannels > 1 && data->data[1]) ? reinterpret_cast<const float *>(data->data[1]) : l;
		const float g = self->gain.load();
		for (uint32_t i = 0; i < frames; ++i) {
			self->scratch[i * 2] = l[i] * g;
			self->scratch[i * 2 + 1] = r[i] * g;
		}
		self->ring.push(self->scratch.data(), self->scratch.size(), self->target);
	}

	void stop()
	{
		audio_output_disconnect(BusAudio::audio(), mix, &Impl::rawAudio, this);
		if (sink) {
			sink->stop();
			sink.reset();
		}
	}
};

BusOutput::BusOutput(size_t mix) : mix_(mix) {}

BusOutput::~BusOutput()
{
	if (impl_)
		impl_->stop();
}

std::vector<BusOutput::Device> BusOutput::devices()
{
	std::vector<Device> list;
	const QAudioDevice def = QMediaDevices::defaultAudioOutput();
	list.push_back({"System Default Output" + (def.isNull() ? std::string() : " (" + def.description().toStdString() + ")"),
			"default"});
	for (const QAudioDevice &d : QMediaDevices::audioOutputs())
		list.push_back({d.description().toStdString(), d.id().toStdString()});
	return list;
}

void BusOutput::setGain(float gain)
{
	gain_ = std::max(0.0f, gain);
	if (impl_)
		impl_->gain = gain_;
}

size_t BusOutput::underruns() const
{
	return impl_ ? impl_->underruns.load() : 0;
}

long long BusOutput::playedMs() const
{
	return impl_ ? impl_->playedSamples.load() / kChannels * 1000 / impl_->rate : 0;
}

float BusOutput::takeOutputPeak()
{
	return impl_ ? impl_->outPeak.exchange(0.0f) : 0.0f;
}

bool BusOutput::setDevice(const std::string &name, const std::string &id, std::string &error)
{
	if (impl_) {
		impl_->stop();
		impl_.reset();
	}
	id_.clear();
	name_.clear();
	if (id.empty()) {
		blog(LOG_INFO, "[bus-out] 트랙 %zu 장치 출력 끔", mix_ + 1);
		return true;
	}

	const QAudioDevice device = findDevice(id);
	if (device.isNull()) {
		error = "Audio device not found: " + name;
		return false;
	}
	obs_audio_info oai = {};
	if (!obs_get_audio_info(&oai)) {
		error = "Audio is not initialised";
		return false;
	}

	QAudioFormat format;
	format.setSampleRate(int(oai.samples_per_sec));
	format.setChannelCount(kChannels);
	format.setSampleFormat(QAudioFormat::Float);
	if (!device.isFormatSupported(format)) {
		error = "The device does not support " + std::to_string(oai.samples_per_sec) + " Hz stereo float: " + name;
		return false;
	}

	auto impl = std::make_unique<Impl>();
	impl->mix = mix_;
	impl->gain = gain_;
	impl->rate = oai.samples_per_sec;
	impl->obsChannels = get_audio_channels(oai.speakers);
	impl->target = size_t(oai.samples_per_sec) * kTargetMs / 1000 * kChannels;
	impl->ring.reset(size_t(oai.samples_per_sec) * kMaxMs / 1000 * kChannels);
	impl->sink = std::make_unique<QAudioSink>(device, format);
	impl->sink->setBufferFrameCount(qsizetype(oai.samples_per_sec) * 20 / 1000); // 장치 버퍼 약 20 ms
	Impl *raw = impl.get();
	// 장치 스레드 콜백: 링에서 꺼내 채운다
	impl->sink->start([raw](QSpan<float> out) {
		if (!raw->ring.pop(out.data(), size_t(out.size())))
			raw->underruns.fetch_add(1);
		raw->playedSamples.fetch_add((long long)out.size());
		float m = 0.0f;
		for (float v : out)
			m = std::max(m, std::fabs(v));
		float cur = raw->outPeak.load();
		while (m > cur && !raw->outPeak.compare_exchange_weak(cur, m)) {
		}
	});
	if (impl->sink->error() != QtAudio::NoError) {
		error = "Unable to open audio device: " + name;
		impl->sink.reset();
		return false;
	}
	audio_output_connect(BusAudio::audio(), mix_, nullptr, &Impl::rawAudio, raw);
	impl_ = std::move(impl);
	id_ = id;
	name_ = name;
	blog(LOG_INFO, "[bus-out] 트랙 %zu → '%s' (%u Hz)", mix_ + 1, name.c_str(), oai.samples_per_sec);
	return true;
}

} // namespace goyo::core
