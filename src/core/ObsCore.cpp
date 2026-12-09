// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/ObsCore.h"
#include "core/FastHevc.h"

#include "core/Logging.h"
#include "core/NdiInput.h"
#include "core/NdiOutput.h"
#include "core/SlideshowSource.h"
#include "core/SyncTestSource.h"
#include "core/TitleTemplate.h"

#include <atomic>
#include <cstdio>
#include <QCoreApplication>
#include <QDir>
#include <QSettings>
#include <obs.h>
#include <util/base.h>
#include <util/bmem.h>
#include <util/platform.h>

#include <cstdarg>
#include <cstdio>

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
	"obs-x264",          "rtmp-services",   "text-freetype2",  "decklink", // DeckLink: 드라이버가 없으면 스스로 로드 안 됨
	// Windows용 (해당 플랫폼에서만 빌드됨)
	"win-capture",       "win-dshow",       "win-wasapi",      "obs-nvenc",            "obs-qsv11",
	"obs-text",
	"obs-browser", // 웹 브라우저 입력 (CEF, D-050)
};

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
		return "Graphics module not found";
	case OBS_VIDEO_NOT_SUPPORTED:
		return "These settings are not supported by this graphics device";
	case OBS_VIDEO_INVALID_PARAM:
		return "Invalid video settings";
	case OBS_VIDEO_CURRENTLY_ACTIVE:
		return "Video cannot be changed while an output is active";
	default:
		return "Unable to initialise video";
	}
}

std::atomic<bool> g_interlaced{false}; // libobs에는 없는 값

int resetVideo(const VideoSettings &video)
{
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
	const int result = obs_reset_video(&ovi);
	if (result == OBS_VIDEO_SUCCESS)
		g_interlaced = video.interlaced && video.canInterlace();
	return result;
}

} // namespace

VideoSettings VideoSettings::load()
{
	VideoSettings v;
	const QSettings s;
	const uint32_t w = s.value(QStringLiteral("display/width"), v.baseWidth).toUInt();
	const uint32_t h = s.value(QStringLiteral("display/height"), v.baseHeight).toUInt();
	const uint32_t num = s.value(QStringLiteral("display/fpsNum"), v.fpsNum).toUInt();
	const uint32_t den = s.value(QStringLiteral("display/fpsDen"), v.fpsDen).toUInt();
	// 잘못된 값이면 기본값으로 켠다 (설정 때문에 앱이 안 켜지면 고칠 수도 없다)
	if (w >= 320 && h >= 240 && w <= 4096 && h <= 4096 && w % 2 == 0 && h % 2 == 0) {
		v.baseWidth = v.outputWidth = w;
		v.baseHeight = v.outputHeight = h;
	}
	if (num > 0 && den > 0 && num / den >= 10 && num / den <= 60) {
		v.fpsNum = num;
		v.fpsDen = den;
	}
	v.interlaced = s.value(QStringLiteral("display/interlaced"), false).toBool() && v.canInterlace();
	return v;
}

void VideoSettings::save() const
{
	QSettings s;
	s.setValue(QStringLiteral("display/width"), baseWidth);
	s.setValue(QStringLiteral("display/height"), baseHeight);
	s.setValue(QStringLiteral("display/fpsNum"), fpsNum);
	s.setValue(QStringLiteral("display/fpsDen"), fpsDen);
	s.setValue(QStringLiteral("display/interlaced"), interlaced);
}

bool VideoSettings::canInterlace() const
{
	return baseWidth == 1920 && baseHeight == 1080 && fpsDen && double(fpsNum) / fpsDen > 49.0;
}

std::string VideoSettings::label() const
{
	const double fps = fpsDen ? double(fpsNum) / fpsDen : 0.0;
	char text[32];
	std::snprintf(text, sizeof(text), fps == double(int(fps)) ? "%u%c%.0f" : "%u%c%.2f", outputHeight, interlaced ? 'i' : 'p', fps);
	return text;
}

VideoSettings VideoSettings::current()
{
	VideoSettings v;
	obs_video_info ovi = {};
	if (obs_get_video_info(&ovi))
		v = {ovi.base_width, ovi.base_height, ovi.output_width, ovi.output_height, ovi.fps_num, ovi.fps_den, g_interlaced};
	return v;
}

bool ObsCore::applyVideo(const VideoSettings &video, std::string &error)
{
	const VideoSettings before = VideoSettings::current();
	if (video == before)
		return true;
	// 녹화가 끝났다고 알린 뒤에도 libobs가 인코더를 놓을 때까지 걸린다 (4K에서 밀렸으면 몇 초)
	const uint64_t began = os_gettime_ns();
	while (obs_video_active() && os_gettime_ns() - began < 10000000000ULL)
		os_sleep_ms(20);
	if (const uint64_t ms = (os_gettime_ns() - began) / 1000000; ms > 100)
		blog(LOG_INFO, "[display] 인코더가 끝나기를 %llu ms 기다림", (unsigned long long)ms);
	const int result = resetVideo(video);
	if (result == OBS_VIDEO_SUCCESS)
		return true;
	error = videoErrorText(result);
	// 쓰는 중이라 거절된 것이 아니면 영상이 이미 멈췄으므로 원래대로 되돌린다
	if (result != OBS_VIDEO_CURRENTLY_ACTIVE && resetVideo(before) != OBS_VIDEO_SUCCESS)
		blog(LOG_ERROR, "영상 설정을 되돌리지 못했습니다");
	return false;
}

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

	logging::start(); // 로그 파일·크래시 처리기 (libobs 로그 처리기 포함)

#ifdef _WIN32
	// 윈도우의 libobs는 코어 모듈과 데이터를 작업 폴더 기준 ../../core, ../../data 에서 찾는다
	// (obs-core-modules-loader-win.c, obs-windows.c). OBS Studio처럼 실행 파일 폴더(bin/64bit)에서 시작한다
	QDir::setCurrent(QCoreApplication::applicationDirPath());
#endif
	const std::string pluginConfig = configPath("plugin_config");
	os_mkdirs(pluginConfig.c_str());

	if (!obs_startup("en-US", pluginConfig.c_str(), nullptr)) {
		result.error = "Unable to start libobs";
		logging::stop();
		return result;
	}
	running_ = true;

	blog(LOG_INFO, "GOYO LIVE STUDIO: libobs %s", obs_get_version_string());

	// obs-browser는 이 값을 모듈을 읽을 때 본다 (OBS Studio OBSApp::OBSInit과 같은 방식).
	// 꺼져 있으면 윈도우에서 GPU 합성을 끄고 그리므로 일부 그래픽 카드에서 화면이 검게 나온다
	{
		const bool hwAccel = browserHardwareAcceleration();
		obs_data_t *priv = obs_data_create();
		obs_data_set_bool(priv, "BrowserHWAccel", hwAccel);
		obs_apply_private_data(priv);
		obs_data_release(priv);
		blog(LOG_INFO, "Browser Hardware Acceleration: %s", hwAccel ? "true" : "false");
	}

	// 오디오 → 비디오 순서는 OBS Studio(OBSBasic::OBSInit)와 동일
	struct obs_audio_info2 ai = {};
	ai.samples_per_sec = audio.sampleRate;
	ai.speakers = audio.channels == 1 ? SPEAKERS_MONO : SPEAKERS_STEREO;
	if (!obs_reset_audio2(&ai)) {
		result.error = "Unable to initialise audio";
		shutdown();
		return result;
	}

	const int videoResult = resetVideo(video);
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
	registerSyncTestSource(); // 우리 코드의 소스 (6단계 싱크 테스트)
	slideshow::registerSource(); // PowerPoint·사진 슬라이드 (D-061)
	titles::registerSources(); // 자막 템플릿·도형 소스 (8단계)
	fasthevc::registerEncoder(); // 4K 50 ~ 60 녹화용 (D-092)
	ndi::registerInput();     // NDI 입력 (D-098)
	ndi::registerOutput();    // 우리 코드의 NDI 출력 (7단계, 런타임은 시작할 때 찾음)

	result.ok = true;
	return result;
}

void ObsCore::shutdown()
{
	if (!running_)
		return;

	obs_shutdown();
	ndi::closeFinder();
	ndi::unloadRuntime(); // 입력 · 출력이 모두 해제된 뒤
	running_ = false;
	blog(LOG_INFO, "libobs 종료, 남은 메모리 할당 수: %ld", bnum_allocs());
	logging::stop();
}

bool ObsCore::browserHardwareAcceleration()
{
	return QSettings().value(QStringLiteral("browser/hardwareAcceleration"), true).toBool();
}

void ObsCore::setBrowserHardwareAcceleration(bool on)
{
	QSettings().setValue(QStringLiteral("browser/hardwareAcceleration"), on);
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
