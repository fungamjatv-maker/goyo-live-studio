// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/SyncTestSource.h"

#include <obs-module.h>
#include <util/platform.h>
#include <util/threading.h>

#include <atomic>
#include <cmath>
#include <cstring>
#include <thread>
#include <vector>

namespace goyo::core {

namespace {

constexpr uint32_t kWidth = 640;
constexpr uint32_t kHeight = 360;
constexpr uint64_t kSecond = 1000000000ULL;
constexpr uint64_t kFlashNs = 100000000ULL; // 100 ms
constexpr double kBeepHz = 1000.0;
constexpr float kBeepLevel = 0.5f; // 약 -6 dBFS

struct SyncTest {
	obs_source_t *source = nullptr;
	std::thread thread;
	std::atomic<bool> stop{false};

	void run()
	{
		obs_video_info ovi = {};
		if (!obs_get_video_info(&ovi) || !ovi.fps_num)
			ovi.fps_num = 30, ovi.fps_den = 1;
		const uint64_t frameNs = kSecond * ovi.fps_den / ovi.fps_num;
		audio_t *audio = obs_get_audio();
		const uint32_t rate = audio ? audio_output_get_sample_rate(audio) : 48000;

		std::vector<uint8_t> pixels(size_t(kWidth) * kHeight * 4);
		std::vector<float> samples;
		const uint64_t t0 = os_gettime_ns();
		uint64_t next = t0;
		uint64_t audioPos = 0; // 지금까지 낸 샘플 수 (t0 기준)

		while (!stop.load()) {
			os_sleepto_ns(next);
			if (stop.load())
				break;
			const uint64_t ts = next;
			const uint64_t phase = (ts - t0) % kSecond;
			const bool flash = phase < kFlashNs;

			// ---- 영상: 번쩍일 때 흰색, 아니면 어두운 회색 + 아래 진행 막대 ----
			const uint8_t bg = flash ? 255 : 24;
			std::memset(pixels.data(), bg, pixels.size());
			const uint32_t barW = uint32_t(uint64_t(kWidth) * phase / kSecond);
			for (uint32_t y = kHeight - 24; y < kHeight - 8; ++y) {
				uint8_t *row = pixels.data() + size_t(y) * kWidth * 4;
				for (uint32_t x = 0; x < barW; ++x) {
					row[x * 4 + 0] = 246; // B
					row[x * 4 + 1] = 92;  // G
					row[x * 4 + 2] = 139; // R (보라)
					row[x * 4 + 3] = 255;
				}
			}
			for (size_t i = 3; i < pixels.size(); i += 4)
				pixels[i] = 255;

			obs_source_frame frame = {};
			frame.data[0] = pixels.data();
			frame.linesize[0] = kWidth * 4;
			frame.width = kWidth;
			frame.height = kHeight;
			frame.format = VIDEO_FORMAT_BGRA;
			frame.timestamp = ts;
			obs_source_output_video(source, &frame);

			// ---- 소리: 이 프레임 구간 [ts, ts+frameNs)의 샘플. 매초 처음 100 ms 동안 비프 ----
			const uint64_t target = (ts + frameNs - t0) * rate / kSecond;
			if (target > audioPos) {
				const uint32_t count = uint32_t(target - audioPos);
				samples.assign(count, 0.0f);
				const uint64_t beepSamples = uint64_t(rate) * kFlashNs / kSecond;
				for (uint32_t k = 0; k < count; ++k) {
					const uint64_t s = audioPos + k;
					if (s % rate < beepSamples)
						samples[k] = kBeepLevel * float(std::sin(2.0 * M_PI * kBeepHz * double(s) / rate));
				}
				obs_source_audio a = {};
				a.data[0] = reinterpret_cast<const uint8_t *>(samples.data());
				a.data[1] = reinterpret_cast<const uint8_t *>(samples.data());
				a.frames = count;
				a.speakers = SPEAKERS_STEREO;
				a.format = AUDIO_FORMAT_FLOAT_PLANAR;
				a.samples_per_sec = rate;
				a.timestamp = t0 + audioPos * kSecond / rate;
				obs_source_output_audio(source, &a);
				audioPos = target;
			}
			next += frameNs;
			// 많이 밀렸으면(절전 등) 따라잡지 않고 지금부터 다시
			const uint64_t now = os_gettime_ns();
			if (now > next + kSecond)
				next = now;
		}
	}
};

} // namespace

void registerSyncTestSource()
{
	static bool registered = false;
	if (registered)
		return;
	registered = true;

	obs_source_info info = {};
	info.id = kSyncTestSourceId;
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_ASYNC_VIDEO | OBS_SOURCE_AUDIO;
	info.get_name = [](void *) -> const char * { return "GOYO 싱크 테스트 (플래시·비프)"; };
	info.create = [](obs_data_t *, obs_source_t *source) -> void * {
		auto *self = new SyncTest;
		self->source = source;
		self->thread = std::thread([self]() {
			os_set_thread_name("goyo-sync-test");
			self->run();
		});
		return self;
	};
	info.destroy = [](void *data) {
		auto *self = static_cast<SyncTest *>(data);
		self->stop.store(true);
		if (self->thread.joinable())
			self->thread.join();
		delete self;
	};
	info.icon_type = OBS_ICON_TYPE_CUSTOM;
	obs_register_source(&info);
}

} // namespace goyo::core
