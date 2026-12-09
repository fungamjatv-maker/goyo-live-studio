// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/NdiOutput.h"

#include <cstddef> // NDI 헤더가 NULL을 쓴다
#include <Processing.NDI.Lib.h>
#include <obs-module.h>
#include <obs.hpp>
#include <media-io/audio-io.h>
#include <media-io/video-io.h>
#include <util/platform.h>

#include <array>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

namespace goyo::core::ndi {

namespace {

std::mutex g_libMutex;
void *g_module = nullptr;
const NDIlib_v6 *g_lib = nullptr;
bool g_tried = false;
std::string g_error;

// NDI SDK 규칙대로 런타임 위치 후보
std::vector<std::string> runtimeCandidates()
{
	std::vector<std::string> list;
	if (const char *dir = std::getenv(NDILIB_REDIST_FOLDER); dir && *dir)
		list.push_back(std::string(dir) + "/" + NDILIB_LIBRARY_NAME);
#if defined(__APPLE__)
	list.push_back("/usr/local/lib/" NDILIB_LIBRARY_NAME); // NDI 런타임 설치 위치
	list.push_back("/Library/NDI SDK for Apple/lib/macOS/" NDILIB_LIBRARY_NAME);
#endif
#if !defined(__APPLE__)
	list.push_back(NDILIB_LIBRARY_NAME); // 시스템 검색 경로 (Windows PATH, Linux ld 경로)
#endif
	return list;
}

// ---- 출력 하나 ----
struct Sender {
	obs_output_t *output = nullptr;
	NDIlib_send_instance_t instance = nullptr;
	uint32_t width = 0, height = 0;
	uint32_t fpsNum = 30, fpsDen = 1;
	bool interlaced = false; // 두 장에서 한 줄씩 번갈아 한 프레임으로 (위 필드 먼저)
	bool second = false;     // 다음에 받을 것이 아래 필드
	// 비동기 전송은 다음 전송까지 버퍼가 살아 있어야 하므로 2개를 번갈아 쓴다
	std::array<std::vector<uint8_t>, 2> video;
	size_t videoIndex = 0;
	std::vector<float> audio;
	uint32_t sampleRate = 48000;
	size_t channels = 2;
};

const char *outputName(void *)
{
	return "GOYO NDI 출력";
}

void *outputCreate(obs_data_t *, obs_output_t *output)
{
	auto *s = new Sender;
	s->output = output;
	return s;
}

void outputDestroy(void *data)
{
	delete static_cast<Sender *>(data);
}

bool outputStart(void *data)
{
	auto *s = static_cast<Sender *>(data);
	std::string error;
	if (!loadRuntime(error)) {
		obs_output_set_last_error(s->output, error.c_str());
		return false;
	}
	OBSDataAutoRelease settings = obs_output_get_settings(s->output);
	const std::string name = obs_data_get_string(settings, "ndi_name");

	video_t *video = obs_output_video(s->output);
	audio_t *audio = obs_output_audio(s->output);
	if (!video || !audio)
		return false;
	const video_output_info *voi = video_output_get_info(video);
	s->width = voi->width;
	s->height = voi->height;
	s->fpsNum = voi->fps_num;
	s->fpsDen = voi->fps_den;
	s->interlaced = obs_data_get_bool(settings, "interlaced");
	s->second = false;
	if (s->interlaced) { // 한 프레임 = 필드 둘
		if (s->fpsNum % 2 == 0)
			s->fpsNum /= 2;
		else
			s->fpsDen *= 2;
	}
	s->sampleRate = audio_output_get_sample_rate(audio);
	s->channels = audio_output_get_channels(audio);

	// NDI가 받는 형식으로 libobs가 바꿔 준다 (HD = Rec.709, YUV는 제한 범위)
	video_scale_info vsi = {};
	vsi.format = VIDEO_FORMAT_NV12;
	vsi.width = s->width;
	vsi.height = s->height;
	vsi.colorspace = VIDEO_CS_709;
	vsi.range = VIDEO_RANGE_PARTIAL;
	obs_output_set_video_conversion(s->output, &vsi);
	audio_convert_info aci = {};
	aci.samples_per_sec = s->sampleRate;
	aci.format = AUDIO_FORMAT_FLOAT_PLANAR;
	aci.speakers = audio_output_get_info(audio)->speakers;
	obs_output_set_audio_conversion(s->output, &aci);

	if (!obs_output_can_begin_data_capture(s->output, 0))
		return false;

	NDIlib_send_create_t create;
	create.p_ndi_name = name.c_str();
	create.p_groups = nullptr;
	// libobs가 실시간 속도로 프레임을 주므로 NDI 쪽에서 다시 속도를 맞추지 않는다
	create.clock_video = false;
	create.clock_audio = false;
	s->instance = g_lib->send_create(&create);
	if (!s->instance) {
		obs_output_set_last_error(s->output, "Unable to create the NDI sender");
		return false;
	}
	const size_t frameBytes = size_t(s->width) * s->height * 3 / 2;
	for (auto &b : s->video)
		b.resize(frameBytes);
	blog(LOG_INFO, "[ndi] 출력 시작: '%s' %ux%u%s %u/%u fps", name.c_str(), s->width, s->height, s->interlaced ? "i" : "p", s->fpsNum, s->fpsDen);
	return obs_output_begin_data_capture(s->output, 0);
}

void outputStop(void *data, uint64_t)
{
	auto *s = static_cast<Sender *>(data);
	obs_output_end_data_capture(s->output);
	if (s->instance) {
		g_lib->send_send_video_async_v2(s->instance, nullptr); // 비동기 전송을 끝낸다 (SDK 문서: NULL로 동기화)
		g_lib->send_destroy(s->instance);
		s->instance = nullptr;
		blog(LOG_INFO, "[ndi] 출력 멈춤");
	}
}

// 영상 스레드: NV12 평면 두 개를 NDI가 원하는 연속 버퍼(Y 다음 바로 UV)로 복사
void outputRawVideo(void *data, video_data *frame)
{
	auto *s = static_cast<Sender *>(data);
	if (!s->instance)
		return;
	auto &buf = s->video[s->videoIndex];
	// 인터레이스: 첫 장에서 0, 2, 4…줄, 다음 장에서 1, 3, 5…줄을 같은 버퍼에 채우고 나서 보낸다
	const uint32_t first = s->interlaced && s->second ? 1 : 0, step = s->interlaced ? 2 : 1;
	const uint32_t stride = s->width;
	uint8_t *dst = buf.data();
	for (uint32_t y = first; y < s->height; y += step)
		std::memcpy(dst + size_t(y) * stride, frame->data[0] + size_t(y) * frame->linesize[0], stride);
	uint8_t *uv = dst + size_t(stride) * s->height;
	for (uint32_t y = first; y < s->height / 2; y += step)
		std::memcpy(uv + size_t(y) * stride, frame->data[1] + size_t(y) * frame->linesize[1], stride);
	if (s->interlaced) {
		s->second = !s->second;
		if (s->second)
			return;
	}
	s->videoIndex ^= 1;

	NDIlib_video_frame_v2_t v;
	v.xres = int(s->width);
	v.yres = int(s->height);
	v.FourCC = NDIlib_FourCC_video_type_NV12;
	v.frame_rate_N = int(s->fpsNum);
	v.frame_rate_D = int(s->fpsDen);
	v.picture_aspect_ratio = 0.0f; // 정사각 픽셀 (xres/yres)
	v.frame_format_type = s->interlaced ? NDIlib_frame_format_type_interleaved : NDIlib_frame_format_type_progressive;
	v.timecode = NDIlib_send_timecode_synthesize;
	v.p_data = dst;
	v.line_stride_in_bytes = int(stride);
	v.p_metadata = nullptr;
	g_lib->send_send_video_async_v2(s->instance, &v);
}

// 오디오 스레드: float 평면들을 채널별로 이어 붙인 버퍼로 복사
void outputRawAudio(void *data, audio_data *frames)
{
	auto *s = static_cast<Sender *>(data);
	if (!s->instance || frames->frames == 0)
		return;
	const size_t n = frames->frames;
	s->audio.resize(n * s->channels);
	for (size_t c = 0; c < s->channels; ++c) {
		if (frames->data[c])
			std::memcpy(s->audio.data() + c * n, frames->data[c], n * sizeof(float));
		else
			std::memset(s->audio.data() + c * n, 0, n * sizeof(float));
	}
	NDIlib_audio_frame_v3_t a;
	a.sample_rate = int(s->sampleRate);
	a.no_channels = int(s->channels);
	a.no_samples = int(n);
	a.timecode = NDIlib_send_timecode_synthesize;
	a.FourCC = NDIlib_FourCC_audio_type_FLTP;
	a.p_data = reinterpret_cast<uint8_t *>(s->audio.data());
	a.channel_stride_in_bytes = int(n * sizeof(float));
	a.p_metadata = nullptr;
	g_lib->send_send_audio_v3(s->instance, &a);
}

} // namespace

void registerOutput()
{
	static bool registered = false;
	if (registered)
		return;
	registered = true;
	obs_output_info info = {};
	info.id = kOutputId;
	info.flags = OBS_OUTPUT_AV;
	info.get_name = outputName;
	info.create = outputCreate;
	info.destroy = outputDestroy;
	info.start = outputStart;
	info.stop = outputStop;
	info.raw_video = outputRawVideo;
	info.raw_audio = outputRawAudio;
	obs_register_output(&info);
}

bool loadRuntime(std::string &error)
{
	std::lock_guard lock(g_libMutex);
	if (g_lib)
		return true;
	if (g_tried) {
		error = g_error;
		return false;
	}
	g_tried = true;
	for (const std::string &path : runtimeCandidates()) {
		// 없는 파일을 열면 libobs가 오류 로그를 남기므로 먼저 확인 (경로가 있는 후보만)
		if (path.find('/') != std::string::npos && !os_file_exists(path.c_str()))
			continue;
		void *module = os_dlopen(path.c_str());
		if (!module)
			continue;
		using LoadFn = const NDIlib_v6 *(*)(void);
		auto load = reinterpret_cast<LoadFn>(os_dlsym(module, "NDIlib_v6_load"));
		const NDIlib_v6 *lib = load ? load() : nullptr;
		if (!lib || !lib->initialize()) {
			// 런타임은 있으나 이 CPU를 지원하지 않거나 버전이 맞지 않음
			os_dlclose(module);
			g_error = "Unable to initialise the NDI runtime: " + path;
			continue;
		}
		g_module = module;
		g_lib = lib;
		blog(LOG_INFO, "[ndi] 런타임: %s (%s)", path.c_str(), lib->version());
		return true;
	}
	if (g_error.empty())
		g_error = std::string("The NDI runtime is not installed (") + NDILIB_REDIST_URL + ")";
	blog(LOG_INFO, "[ndi] %s", g_error.c_str());
	error = g_error;
	return false;
}

const void *runtime()
{
	std::lock_guard lock(g_libMutex);
	return g_lib;
}

std::string runtimeVersion()
{
	std::lock_guard lock(g_libMutex);
	return g_lib ? g_lib->version() : std::string();
}

void unloadRuntime()
{
	std::lock_guard lock(g_libMutex);
	if (g_lib) {
		g_lib->destroy();
		g_lib = nullptr;
	}
	if (g_module) {
		os_dlclose(g_module);
		g_module = nullptr;
	}
	g_tried = false;
	g_error.clear();
}

} // namespace goyo::core::ndi
