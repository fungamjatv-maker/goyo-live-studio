// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/Performance.h"

#include "core/Outputs.h"

#include <obs.h>
#include <util/platform.h>

namespace goyo::core {

Performance::Performance(Outputs &outputs) : outputs_(outputs)
{
	cpu_ = os_cpu_usage_info_start();
	gpu_ = createGpuUsage();
	reset();
}

Performance::~Performance()
{
	if (cpu_)
		os_cpu_usage_info_destroy(cpu_);
	destroyGpuUsage(gpu_);
}

void Performance::reset()
{
	video_t *video = obs_get_video();
	firstRendered_ = obs_get_total_frames();
	firstLagged_ = obs_get_lagged_frames();
	firstEncoded_ = video ? video_output_get_total_frames(video) : 0;
	firstSkipped_ = video ? video_output_get_skipped_frames(video) : 0;
}

PerfSample Performance::sample()
{
	PerfSample s;
	obs_video_info ovi = {};
	if (obs_get_video_info(&ovi) && ovi.fps_num) {
		s.targetFps = double(ovi.fps_num) / ovi.fps_den;
		s.frameMs = 1000.0 * ovi.fps_den / ovi.fps_num;
		s.outputWidth = ovi.output_width;
		s.outputHeight = ovi.output_height;
	}
	s.activeFps = obs_get_active_fps();
	s.renderMs = double(obs_get_average_frame_time_ns()) / 1000000.0;
	s.cpuPercent = cpu_ ? os_cpu_usage_info_query(cpu_) : 0.0;
	s.gpuPercent = queryGpu(gpu_);
	s.memoryBytes = os_get_proc_resident_size();

	// OBSBasicStats::Update와 같이, 카운터가 줄었으면(비디오 재설정) 기준을 다시 잡는다
	uint32_t rendered = obs_get_total_frames();
	uint32_t lagged = obs_get_lagged_frames();
	if (rendered < firstRendered_ || lagged < firstLagged_) {
		firstRendered_ = rendered;
		firstLagged_ = lagged;
	}
	s.renderedFrames = rendered - firstRendered_;
	s.laggedFrames = lagged - firstLagged_;

	if (video_t *video = obs_get_video()) {
		uint32_t encoded = video_output_get_total_frames(video);
		uint32_t skipped = video_output_get_skipped_frames(video);
		if (encoded < firstEncoded_ || skipped < firstSkipped_) {
			firstEncoded_ = encoded;
			firstSkipped_ = skipped;
		}
		s.encodedFrames = encoded - firstEncoded_;
		s.skippedFrames = skipped - firstSkipped_;
	}

	for (const Outputs::ChannelStats &c : outputs_.channelStats()) {
		s.networkFrames += c.totalFrames;
		s.networkDropped += c.droppedFrames;
	}

	const std::string folder = outputs_.recordFolder();
	os_mkdirs(folder.c_str());
	s.freeDiskBytes = int64_t(os_get_free_disk_space(folder.c_str()));
	return s;
}

} // namespace goyo::core
