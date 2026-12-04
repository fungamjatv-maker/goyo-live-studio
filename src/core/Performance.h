// SPDX-License-Identifier: GPL-2.0-or-later
// 상태바·장시간 테스트용 성능 수치 (6단계, D-026). OBS 프론트엔드 OBSBasicStats와 같은 libobs 값을 읽는다:
// - FPS: obs_get_active_fps, 렌더 시간: obs_get_average_frame_time_ns
// - 렌더 지연(놓친 프레임): obs_get_lagged_frames / obs_get_total_frames
// - 인코딩 건너뜀: video_output_get_skipped_frames / video_output_get_total_frames
// - 네트워크 드롭: 송출 출력마다 obs_output_get_frames_dropped / obs_output_get_total_frames
// - CPU: os_cpu_usage_info_query (이 프로세스, 전체 코어 기준 %), 메모리: os_get_proc_resident_size
// - 녹화 여유: os_get_free_disk_space(녹화 폴더)
// - GPU 사용률: libobs에 없음 → macOS IOKit(IOAccelerator "Device Utilization %"),
//   Windows PDH("\GPU Engine(*engtype_3D)\Utilization Percentage" 합). 못 읽으면 -1
// 메인 스레드에서 1초 정도 간격으로 sample()을 부른다.
#pragma once

#include <cstdint>
#include <memory>
#include <string>

struct os_cpu_usage_info; // libobs util/platform.h

namespace goyo::core {

class Outputs;

struct PerfSample {
	double activeFps = 0;
	double targetFps = 0;
	uint32_t outputWidth = 0, outputHeight = 0;
	double renderMs = 0; // 평균 렌더 시간
	double frameMs = 0;  // 프레임 하나의 시간 (1000 / fps)
	double cpuPercent = 0;
	double gpuPercent = -1; // 모름 = -1
	uint64_t memoryBytes = 0;
	// 측정 시작(Performance 생성 또는 reset) 뒤 누적
	uint32_t renderedFrames = 0, laggedFrames = 0;   // 렌더 지연
	uint32_t encodedFrames = 0, skippedFrames = 0;   // 인코딩 건너뜀
	int64_t networkFrames = 0, networkDropped = 0;   // 송출 중인 채널 합
	int64_t freeDiskBytes = -1;                      // 녹화 폴더 여유 공간
	// 드롭 합계 (상태바 "드롭")
	uint64_t totalDropped() const { return uint64_t(laggedFrames) + skippedFrames + uint64_t(networkDropped); }
};

class GpuUsage; // 플랫폼별 구현

class Performance {
public:
	explicit Performance(Outputs &outputs);
	~Performance();
	Performance(const Performance &) = delete;
	Performance &operator=(const Performance &) = delete;

	PerfSample sample();
	// 누적 카운터를 0부터 다시 센다
	void reset();

	// GPU 사용률 0~100, 못 읽으면 -1 (플랫폼 구현)
	static double queryGpu(GpuUsage *gpu);

private:
	Outputs &outputs_;
	::os_cpu_usage_info *cpu_ = nullptr;
	GpuUsage *gpu_ = nullptr;
	uint32_t firstRendered_ = 0, firstLagged_ = 0, firstEncoded_ = 0, firstSkipped_ = 0;
};

// 플랫폼별 (Performance_mac.cpp / Performance_win.cpp)
GpuUsage *createGpuUsage();
void destroyGpuUsage(GpuUsage *gpu);

} // namespace goyo::core
