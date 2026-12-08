// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/WavWriter.h"

#include <util/platform.h>
#include <util/threading.h>

#include <algorithm>
#include <chrono>
#include <cstring>

namespace goyo::core {

namespace {
constexpr uint32_t kChannels = 2;
constexpr uint32_t kFrameBytes = kChannels * 2;
constexpr uint64_t kMaxBytes = 4000000000ULL; // WAV 길이 칸은 32비트 (약 5시간 47분). 넘으면 새 파일
} // namespace

std::unique_ptr<WavWriter> WavWriter::start(audio_t *audio, size_t mix, const std::string &path, std::string &error)
{
	if (!audio) {
		error = "Audio is not available";
		return nullptr;
	}
	std::unique_ptr<WavWriter> w(new WavWriter);
	w->audio_ = audio;
	w->mix_ = mix;
	w->rate_ = audio_output_get_sample_rate(audio);
	if (!w->open(path)) {
		error = "Unable to write the file: " + path;
		return nullptr;
	}
	w->thread_ = std::thread([p = w.get()]() { p->run(); });
	audio_convert_info conversion = {};
	conversion.samples_per_sec = w->rate_;
	conversion.format = AUDIO_FORMAT_16BIT;
	conversion.speakers = SPEAKERS_STEREO;
	if (!audio_output_connect(audio, mix, &conversion, &WavWriter::captured, w.get())) {
		error = "Unable to read the audio";
		w->audio_ = nullptr;
		return nullptr;
	}
	blog(LOG_INFO, "[wav] 시작: %s", path.c_str());
	return w;
}

WavWriter::~WavWriter()
{
	if (audio_)
		audio_output_disconnect(audio_, mix_, &WavWriter::captured, this);
	if (thread_.joinable()) {
		{
			std::lock_guard lock(mutex_);
			stop_ = true;
		}
		wake_.notify_one();
		thread_.join();
	}
	close();
}

void WavWriter::split(const std::string &path)
{
	std::lock_guard lock(mutex_);
	if (!nextPath_.empty())
		return; // 앞의 나누기를 아직 처리하지 못함
	splitAt_ = pending_.size();
	nextPath_ = path;
}

void WavWriter::captured(void *param, size_t, struct audio_data *data)
{
	auto *self = static_cast<WavWriter *>(param);
	const auto *from = reinterpret_cast<const int16_t *>(data->data[0]);
	{
		std::lock_guard lock(self->mutex_);
		if (self->failed_ || self->pending_.size() > size_t(self->rate_) * kChannels * 60)
			return; // 디스크가 1분 넘게 멈춤
		self->pending_.insert(self->pending_.end(), from, from + size_t(data->frames) * kChannels);
	}
}

void WavWriter::run()
{
	os_set_thread_name("goyo wav");
	std::vector<int16_t> work;
	const auto write = [this](const int16_t *data, size_t count) {
		if (!file_ || count == 0)
			return;
		if (std::fwrite(data, 2, count, file_) != count) {
			blog(LOG_ERROR, "[wav] 쓰기 실패: %s", path_.c_str());
			failed_ = true;
			return;
		}
		bytes_ += uint64_t(count) * 2;
	};
	for (bool last = false; !last;) {
		std::string next;
		size_t at = 0;
		{
			std::unique_lock lock(mutex_);
			wake_.wait_for(lock, std::chrono::seconds(1), [this]() { return stop_; });
			last = stop_;
			work.swap(pending_);
			pending_.clear();
			next.swap(nextPath_);
			at = next.empty() ? work.size() : splitAt_;
		}
		if (failed_)
			continue;
		write(work.data(), at);
		if (next.empty() && bytes_ >= kMaxBytes) {
			const size_t dot = path_.rfind('.');
			std::string base = path_.substr(0, dot);
			if (part_ > 1)
				base.resize(base.rfind(" ("));
			const int part = part_ + 1;
			next = base + " (" + std::to_string(part) + ").wav";
			close();
			if (!open(next))
				failed_ = true;
			part_ = part;
			continue;
		}
		if (!next.empty()) {
			close();
			part_ = 1;
			if (!open(next)) {
				blog(LOG_ERROR, "[wav] 새 파일을 만들지 못함: %s", next.c_str());
				failed_ = true;
				continue;
			}
			write(work.data() + at, work.size() - at);
		}
		header();
	}
}

bool WavWriter::open(const std::string &path)
{
	file_ = os_fopen(path.c_str(), "wb");
	path_ = path;
	bytes_ = 0;
	if (!file_)
		return false;
	header();
	return true;
}

void WavWriter::header()
{
	if (!file_)
		return;
	uint8_t h[44];
	const auto put32 = [&h](size_t at, uint32_t v) {
		for (int i = 0; i < 4; ++i)
			h[at + size_t(i)] = uint8_t(v >> (8 * i));
	};
	const auto put16 = [&h](size_t at, uint16_t v) {
		h[at] = uint8_t(v);
		h[at + 1] = uint8_t(v >> 8);
	};
	std::memcpy(h, "RIFF", 4);
	put32(4, uint32_t(36 + bytes_));
	std::memcpy(h + 8, "WAVEfmt ", 8);
	put32(16, 16);
	put16(20, 1); // PCM
	put16(22, kChannels);
	put32(24, rate_);
	put32(28, rate_ * kFrameBytes);
	put16(32, kFrameBytes);
	put16(34, 16);
	std::memcpy(h + 36, "data", 4);
	put32(40, uint32_t(bytes_));
	std::rewind(file_);
	std::fwrite(h, 1, sizeof(h), file_);
	os_fseeki64(file_, 0, SEEK_END);
	std::fflush(file_);
}

void WavWriter::close()
{
	if (!file_)
		return;
	header();
	std::fclose(file_);
	file_ = nullptr;
}

} // namespace goyo::core
