// SPDX-License-Identifier: GPL-2.0-or-later
// NDI 출력 확인 도구 (7단계, D-029). 같은 네트워크에서 이름에 <찾을 이름>이 들어간 NDI 소스를 받아
// 해상도·fps·소리 형식·받은 프레임 수를 보여 주고, 싱크 테스트(플래시·비프) 입력이 프로그램에 있으면
// 번쩍임과 비프의 보낸 시각 차이(소리 - 영상, ms)를 잰다.
// 빌드: clang++ -std=c++17 -O2 -I external/ndi/include scripts/ndi-check.cpp -o build/ndi-check
// 사용: build/ndi-check [찾을 이름=GOYO] [초=8]   (NDI 런타임 필요)
#include <cstddef> // NDI 헤더가 NULL을 쓴다
#include <Processing.NDI.Lib.h>

#include <dlfcn.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

int main(int argc, char **argv)
{
	const std::string want = argc > 1 ? argv[1] : "GOYO";
	const int seconds = argc > 2 ? std::atoi(argv[2]) : 8;

	void *module = dlopen("/usr/local/lib/" NDILIB_LIBRARY_NAME, RTLD_NOW);
	if (!module) {
		std::printf("NDI 런타임을 열 수 없습니다: %s\n", dlerror());
		return 2;
	}
	auto load = reinterpret_cast<const NDIlib_v6 *(*)(void)>(dlsym(module, "NDIlib_v6_load"));
	const NDIlib_v6 *ndi = load ? load() : nullptr;
	if (!ndi || !ndi->initialize()) {
		std::printf("NDI 런타임 초기화 실패\n");
		return 2;
	}
	std::printf("NDI %s\n", ndi->version());

	NDIlib_find_create_t findCreate;
	NDIlib_find_instance_t finder = ndi->find_create_v2(&findCreate);
	NDIlib_source_t source;
	bool found = false;
	for (int tries = 0; tries < 20 && !found; ++tries) {
		ndi->find_wait_for_sources(finder, 500);
		uint32_t count = 0;
		const NDIlib_source_t *sources = ndi->find_get_current_sources(finder, &count);
		for (uint32_t i = 0; i < count; ++i) {
			if (std::string(sources[i].p_ndi_name).find(want) != std::string::npos) {
				source = sources[i];
				std::printf("소스: %s\n", source.p_ndi_name);
				found = true;
				break;
			}
		}
	}
	if (!found) {
		std::printf("'%s'가 들어간 NDI 소스를 찾지 못했습니다\n", want.c_str());
		return 1;
	}

	NDIlib_recv_create_v3_t recvCreate;
	recvCreate.source_to_connect_to = source;
	recvCreate.color_format = NDIlib_recv_color_format_UYVY_BGRA;
	recvCreate.bandwidth = NDIlib_recv_bandwidth_highest;
	NDIlib_recv_instance_t recv = ndi->recv_create_v3(&recvCreate);
	ndi->find_destroy(finder);

	int videoFrames = 0, xres = 0, yres = 0, fpsN = 0, fpsD = 1;
	long long audioSamples = 0;
	int sampleRate = 0, channels = 0;
	std::vector<double> flashes, beeps; // 보낸 시각(초)
	bool bright = false;
	bool interlaced = false;
	double shift = 0; // 움직이는 막대: 홀수 줄에서의 자리 - 짝수 줄에서의 자리 (픽셀)
	int shifts = 0;
	int lastY = -99, lastU = -99, lastV = -99;
	const auto began = std::chrono::steady_clock::now();
	double quietSince = -1, lastAudioEnd = 0;

	const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
	while (std::chrono::steady_clock::now() < end) {
		NDIlib_video_frame_v2_t v;
		NDIlib_audio_frame_v3_t a;
		switch (ndi->recv_capture_v3(recv, &v, &a, nullptr, 500)) {
		case NDIlib_frame_type_video: {
			++videoFrames;
			xres = v.xres;
			yres = v.yres;
			fpsN = v.frame_rate_N;
			fpsD = v.frame_rate_D;
			// UYVY: 홀수 바이트가 밝기. 가운데 줄 몇 개만 표본으로
			double sum = 0;
			int n = 0;
			for (int y = v.yres / 4; y < v.yres * 3 / 4; y += 8) {
				const uint8_t *row = v.p_data + size_t(y) * v.line_stride_in_bytes;
				for (int x = 1; x < v.xres * 2; x += 16) {
					sum += row[x];
					++n;
				}
			}
			interlaced = v.frame_format_type == NDIlib_frame_format_type_interleaved;
			const auto bar = [&v](int y) { // 밝은 부분의 가운데 (없으면 -1)
				const uint8_t *row = v.p_data + size_t(y) * v.line_stride_in_bytes;
				double s = 0, w = 0;
				for (int x = 0; x < v.xres; ++x)
					if (row[x * 2 + 1] > 128)
						s += x, w += 1;
				return w > 0 ? s / w : -1.0;
			};
			if (const double a = bar(v.yres / 2 & ~1), b = bar((v.yres / 2 & ~1) + 1); a >= 0 && b >= 0 && std::fabs(b - a) < 100) {
				shift += b - a;
				++shifts;
			}
			// 가운데 점의 색이 크게 바뀔 때마다 알린다
			const uint8_t *mid = v.p_data + size_t(v.yres / 2) * v.line_stride_in_bytes + size_t(v.xres / 4) * 4;
			if (std::abs(mid[0] - lastU) + std::abs(mid[1] - lastY) + std::abs(mid[2] - lastV) > 30) {
				lastU = mid[0], lastY = mid[1], lastV = mid[2];
				const double l = 1.164 * (lastY - 16), u = lastU - 128, w = lastV - 128; // 709
				std::printf("%.1f초 색: %.0f,%.0f,%.0f\n",
					    std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count(), l + 1.793 * w,
					    l - 0.213 * u - 0.533 * w, l + 2.112 * u);
			}
			const bool now = n > 0 && sum / n > 128;
			if (now && !bright)
				flashes.push_back(double(v.timestamp) / 1e7);
			bright = now;
			ndi->recv_free_video_v2(recv, &v);
			break;
		}
		case NDIlib_frame_type_audio: {
			audioSamples += a.no_samples;
			sampleRate = a.sample_rate;
			channels = a.no_channels;
			const double t0 = double(a.timestamp) / 1e7;
			const auto *ch0 = reinterpret_cast<const float *>(a.p_data);
			for (int i = 0; i < a.no_samples; ++i) {
				const double t = t0 + double(i) / a.sample_rate;
				if (std::fabs(ch0[i]) > 0.1f) {
					if (quietSince >= 0 && t - quietSince > 0.2)
						beeps.push_back(t);
					quietSince = -1;
				} else if (quietSince < 0) {
					quietSince = t;
				}
			}
			lastAudioEnd = t0 + double(a.no_samples) / a.sample_rate;
			ndi->recv_free_audio_v3(recv, &a);
			break;
		}
		default:
			break;
		}
	}
	(void)lastAudioEnd;
	ndi->recv_destroy(recv);

	std::printf("방식: %s, 홀수 줄이 짝수 줄보다 %.1f픽셀 앞섬 (움직이는 세로 막대일 때)\n", interlaced ? "인터레이스" : "프로그레시브", shifts ? shift / shifts : 0.0);
	std::printf("영상: %dx%d, %.2f fps, 받은 프레임 %d개 (%d초)\n", xres, yres, fpsD ? double(fpsN) / fpsD : 0.0,
		    videoFrames, seconds);
	std::printf("소리: %d Hz, %d채널, 받은 샘플 %lld개 (%.2f초 분량)\n", sampleRate, channels, audioSamples,
		    sampleRate ? double(audioSamples) / sampleRate : 0.0);
	std::vector<double> diffs;
	for (double f : flashes) {
		double best = 1e9;
		for (double b : beeps)
			if (std::fabs(b - f) < std::fabs(best))
				best = b - f;
		if (std::fabs(best) < 0.5)
			diffs.push_back(best * 1000.0);
	}
	if (!diffs.empty()) {
		double mean = 0;
		std::printf("싱크(소리-영상, ms):");
		for (double d : diffs) {
			std::printf(" %+.0f", d);
			mean += d;
		}
		std::printf("\n평균 %+.1f ms\n", mean / diffs.size());
	} else {
		std::printf("싱크: 번쩍임·비프 짝 없음 (싱크 테스트 입력이 프로그램에 없으면 정상)\n");
	}
	ndi->destroy();
	return videoFrames > 0 ? 0 : 1;
}
