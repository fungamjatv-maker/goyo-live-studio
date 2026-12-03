// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/ObsCore.h"

#include <obs.h>
#include <util/base.h>
#include <util/bmem.h>
#include <util/platform.h>

#include <cstdarg>
#include <cstdio>
#include <mutex>

namespace goyo::core {

namespace {

// 앱 설정 폴더 이름 (macOS: ~/Library/Application Support/<이름>)
constexpr const char *kAppConfigDir = "GOYO Live Studio";

// 그래픽 모듈 파일 이름. OBS 프론트엔드도 실제 파일 이름(DL_OPENGL 등)을 넘긴다
// (frontend/CMakeLists.txt: TARGET_SONAME_FILE_NAME / Windows는 TARGET_FILE_NAME).
#if defined(__APPLE__)
constexpr const char *kGraphicsModule = "libobs-opengl.dylib"; // OBS Studio 기본값과 동일 (Metal은 OBS에서도 실험 기능)
#elif defined(_WIN32)
constexpr const char *kGraphicsModule = "libobs-d3d11.dll";
#else
constexpr const char *kGraphicsModule = "libobs-opengl.so";
#endif

// 이 앱에서 로드할 OBS 코어 모듈.
// libobs는 빌드 시 켜진 모든 코어 모듈 목록을 갖고 있는데, 그중 frontend-tools는
// OBS Studio UI 전용(자동 장면 전환기, 출력 타이머 창)이라 safe 목록에서 빼서 로드하지 않는다.
constexpr const char *kCoreModules[] = {
	"coreaudio-encoder", "image-source",    "mac-avcapture",   "mac-avcapture-legacy", "mac-capture",
	"mac-videotoolbox",  "obs-ffmpeg",      "obs-filters",     "obs-outputs",          "obs-transitions",
	"obs-x264",          "rtmp-services",   "text-freetype2",
	// Windows용 (해당 플랫폼에서만 빌드됨)
	"win-capture",       "win-dshow",       "win-wasapi",      "obs-nvenc",            "obs-qsv11",
	"obs-text",
};

std::mutex g_logMutex;

// libobs 로그 처리기. 어떤 스레드에서든 호출되므로 UI를 건드리지 않고 stderr로만 쓴다.
// (파일 로그는 6단계에서 추가)
void logHandler(int level, const char *format, va_list args, void *)
{
	char message[8192];
	vsnprintf(message, sizeof(message), format, args);

	const char *tag = "info";
	switch (level) {
	case LOG_ERROR:
		tag = "error";
		break;
	case LOG_WARNING:
		tag = "warning";
		break;
	case LOG_DEBUG:
#ifdef NDEBUG
		return;
#else
		tag = "debug";
		break;
#endif
	default:
		break;
	}

	std::lock_guard lock(g_logMutex);
	std::fprintf(stderr, "[libobs %s] %s\n", tag, message);
	std::fflush(stderr);
}

std::string configPath(const char *sub)
{
	std::string name = std::string(kAppConfigDir) + "/" + sub;
	char *path = os_get_config_path_ptr(name.c_str());
	std::string result = path ? path : "";
	bfree(path);
	return result;
}

const char *videoErrorText(int code)
{
	switch (code) {
	case OBS_VIDEO_MODULE_NOT_FOUND:
		return "그래픽 모듈을 찾을 수 없습니다";
	case OBS_VIDEO_NOT_SUPPORTED:
		return "이 그래픽 장치에서 지원하지 않는 설정입니다";
	case OBS_VIDEO_INVALID_PARAM:
		return "비디오 설정 값이 올바르지 않습니다";
	case OBS_VIDEO_CURRENTLY_ACTIVE:
		return "출력이 진행 중이라 비디오를 다시 설정할 수 없습니다";
	default:
		return "비디오 초기화에 실패했습니다";
	}
}

} // namespace

ObsCore::~ObsCore()
{
	shutdown();
}

StartupResult ObsCore::startup(const VideoSettings &video, const AudioSettings &audio)
{
	StartupResult result;
	if (running_) {
		result.ok = true;
		return result;
	}

	base_set_log_handler(logHandler, nullptr);

	const std::string pluginConfig = configPath("plugin_config");
	os_mkdirs(pluginConfig.c_str());

	if (!obs_startup("ko-KR", pluginConfig.c_str(), nullptr)) {
		result.error = "libobs 시작에 실패했습니다";
		base_set_log_handler(nullptr, nullptr);
		return result;
	}
	running_ = true;

	blog(LOG_INFO, "GOYO LIVE STUDIO: libobs %s", obs_get_version_string());

	// 오디오 → 비디오 순서는 OBS Studio(OBSBasic::OBSInit)와 동일
	struct obs_audio_info2 ai = {};
	ai.samples_per_sec = audio.sampleRate;
	ai.speakers = audio.channels == 1 ? SPEAKERS_MONO : SPEAKERS_STEREO;
	if (!obs_reset_audio2(&ai)) {
		result.error = "오디오 초기화에 실패했습니다";
		shutdown();
		return result;
	}

	struct obs_video_info ovi = {};
	ovi.graphics_module = kGraphicsModule;
	ovi.fps_num = video.fpsNum;
	ovi.fps_den = video.fpsDen;
	ovi.base_width = video.baseWidth;
	ovi.base_height = video.baseHeight;
	ovi.output_width = video.outputWidth;
	ovi.output_height = video.outputHeight;
	ovi.output_format = VIDEO_FORMAT_NV12;
	ovi.colorspace = VIDEO_CS_709;
	ovi.range = VIDEO_RANGE_PARTIAL;
	ovi.adapter = 0;
	ovi.gpu_conversion = true;
	ovi.scale_type = OBS_SCALE_BICUBIC;

	const int videoResult = obs_reset_video(&ovi);
	if (videoResult != OBS_VIDEO_SUCCESS) {
		result.error = videoErrorText(videoResult);
		shutdown();
		return result;
	}

	for (const char *name : kCoreModules)
		obs_add_safe_module(name);

	if (!obs_load_core_modules())
		blog(LOG_WARNING, "일부 코어 모듈 로드에 실패했습니다");

	blog(LOG_INFO, "---------------------------------");
	obs_log_loaded_modules();
	blog(LOG_INFO, "---------------------------------");
	obs_post_load_modules();

	result.ok = true;
	return result;
}

void ObsCore::shutdown()
{
	if (!running_)
		return;

	obs_shutdown();
	running_ = false;
	blog(LOG_INFO, "libobs 종료, 남은 메모리 할당 수: %ld", bnum_allocs());
	base_set_log_handler(nullptr, nullptr);
}

std::string ObsCore::libobsVersion()
{
	return obs_get_version_string();
}

std::vector<std::string> ObsCore::loadedModules()
{
	std::vector<std::string> names;
	obs_enum_modules(
		[](void *param, obs_module_t *module) {
			auto *list = static_cast<std::vector<std::string> *>(param);
			const char *file = obs_get_module_file_name(module);
			list->emplace_back(file ? file : "?");
		},
		&names);
	return names;
}

} // namespace goyo::core
