// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/SyncTestSource.h"

#include <obs-module.h>
#include <util/platform.h>
#include <util/threading.h>

#include <algorithm>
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
	uint32_t fpsNum = 0, fpsDen = 1; // 0 = 마스터 프레임 속도 (만들 때 정해진다)

	void run()
	{
		obs_video_info ovi = {};
		if (fpsNum && fpsDen)
			ovi.fps_num = fpsNum, ovi.fps_den = fpsDen;
		else if (!obs_get_video_info(&ovi) || !ovi.fps_num)
			ovi.fps_num = 30, ovi.fps_den = 1;
		// 프레임 번호로 시각을 구한다: 한 프레임 길이를 더해 가면 30 · 60에서 나머지가 쌓여 번쩍임이 한 프레임 늦는다 (D-093)
		const auto frameAt = [&ovi](uint64_t n) { return n * kSecond * ovi.fps_den / ovi.fps_num; };
		audio_t *audio = obs_get_audio();
		const uint32_t rate = audio ? audio_output_get_sample_rate(audio) : 48000;

		std::vector<uint8_t> pixels(size_t(kWidth) * kHeight * 4);
		std::vector<float> samples;
		uint64_t t0 = os_gettime_ns();
		uint64_t index = 0;
		uint64_t beepFrom = 0; // 이번 비프가 시작한 샘플
		uint64_t second = UINT64_MAX;
		uint64_t audioPos = 0; // 지금까지 낸 샘플 수 (t0 기준)

		while (!stop.load()) {
			const uint64_t ts = t0 + frameAt(index);
			os_sleepto_ns(ts);
			if (stop.load())
				break;
			const uint64_t phase = (ts - t0) % kSecond;
			const bool flash = phase < kFlashNs;
			// 번쩍임은 프레임에서만 시작할 수 있으므로 비프도 그 프레임의 시각에 시작한다
			// (29.97 · 59.94는 프레임이 정각에 오지 않는다)
			if (const uint64_t s = (ts - t0) / kSecond; s != second) {
				second = s;
				beepFrom = audioPos;
			}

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

			// ---- 소리: 이 프레임부터 다음 프레임까지의 샘플. 번쩍임과 같이 시작해 100 ms 동안 비프 ----
			const uint64_t target = frameAt(index + 1) * rate / kSecond;
			if (target > audioPos) {
				const uint32_t count = uint32_t(target - audioPos);
				samples.assign(count, 0.0f);
				const uint64_t beepSamples = uint64_t(rate) * kFlashNs / kSecond;
				for (uint32_t k = 0; k < count; ++k) {
					const uint64_t s = audioPos + k - beepFrom;
					if (s < beepSamples)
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
			++index;
			// 많이 밀렸으면(절전 등) 따라잡지 않고 지금부터 다시
			const uint64_t now = os_gettime_ns();
			if (now > t0 + frameAt(index) + kSecond) {
				t0 = now;
				index = audioPos = beepFrom = 0;
				second = UINT64_MAX;
			}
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
	info.create = [](obs_data_t *settings, obs_source_t *source) -> void * {
		auto *self = new SyncTest;
		self->fpsNum = uint32_t(std::max(0LL, obs_data_get_int(settings, "fps_num")));
		self->fpsDen = uint32_t(std::max(1LL, obs_data_get_int(settings, "fps_den")));
		self->source = source;
		obs_source_set_async_unbuffered(source, obs_data_get_bool(settings, "unbuffered"));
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
