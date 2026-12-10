// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/Input.h"

#include "core/BrowserPlayer.h"
#include "core/ChatOverlay.h"
#include "core/Devices.h"
#include "core/InputAudio.h"
#include "core/LiveInput.h"
#include "core/NdiInput.h"
#include "core/Overlays.h"
#include "core/Slides.h"
#include "core/SlideshowSource.h"
#include "core/Switcher.h"
#include "core/SyncTestSource.h"
#include "core/TitleTemplate.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace goyo::core {

namespace {

struct KindInfo {
	Input::Kind kind;
	const char *key;
	const char *sourceId;
};

// SRT 수신은 ffmpeg_source의 네트워크 입력(listener 모드)으로 받는다
constexpr KindInfo kKinds[] = {
#ifdef _WIN32
	// Windows: win-dshow 카메라, win-capture 디스플레이 캡처 (창 캡처는 Input::create에서 고른다)
	{Input::Kind::Camera, "camera", "dshow_input"},
	{Input::Kind::Screen, "screen", "monitor_capture"},
#else
	{Input::Kind::Camera, "camera", "macos-avcapture"},
	{Input::Kind::Screen, "screen", "screen_capture"},
#endif
	{Input::Kind::Media, "media", "ffmpeg_source"},
	{Input::Kind::Image, "image", "image_source"},
	{Input::Kind::Title, "title", "text_ft2_source_v2"},
	{Input::Kind::Srt, "srt", "ffmpeg_source"},
	{Input::Kind::Color, "color", "color_source_v3"},
#ifdef _WIN32
	{Input::Kind::Audio, "audio", "wasapi_input_capture"},
#else
	{Input::Kind::Audio, "audio", "coreaudio_input_capture"},
#endif
	{Input::Kind::SyncTest, "sync", kSyncTestSourceId},
	{Input::Kind::Template, "template", titles::kSourceId},
	// 웹페이지 (obs-browser 플러그인의 CEF, D-050)
	{Input::Kind::Browser, "browser", "browser_source"},
	// 슬라이드: 우리 소스 (D-061)
	{Input::Kind::PowerPoint, "powerpoint", slideshow::kSourceId},
	{Input::Kind::Photos, "photos", slideshow::kSourceId},
	{Input::Kind::Virtual, "virtual", picture::kViewId},
	{Input::Kind::List, "list", "ffmpeg_source"},
	{Input::Kind::Mix, "mix", picture::kViewId},
	{Input::Kind::Ndi, "ndi", ndi::kInputId},
};

const KindInfo &infoOf(Input::Kind kind)
{
	for (const KindInfo &info : kKinds)
		if (info.kind == kind)
			return info;
	return kKinds[0];
}

void canvasSize(uint32_t &cx, uint32_t &cy)
{
	obs_video_info ovi = {};
	if (obs_get_video_info(&ovi)) {
		cx = ovi.base_width;
		cy = ovi.base_height;
	} else {
		cx = 1920;
		cy = 1080;
	}
}

#ifdef _WIN32
// 우리 카메라 설정(macOS와 같은 값)을 win-dshow 설정으로 옮긴다.
// "supported_format"은 Devices_win.cpp가 만든 "1920x1080|<형식 번호>", "frame_rate"는 분수
void windowsCamera(obs_data_t *engine, obs_data_t *user)
{
	if (const char *device = obs_data_get_string(user, "device"); *device)
		obs_data_set_string(engine, "video_device_id", device);
	obs_data_set_bool(engine, "deactivate_when_not_showing", false);
	const std::string key = obs_data_get_string(user, "supported_format");
	const size_t bar = key.find('|');
	media_frames_per_second fps = {};
	if (!obs_data_get_bool(user, "use_preset") && bar != std::string::npos) {
		obs_data_set_int(engine, "res_type", 1); // 사용자 지정
		obs_data_set_string(engine, "resolution", key.substr(0, bar).c_str());
		obs_data_set_int(engine, "video_format", std::atoll(key.c_str() + bar + 1));
		const bool rate = obs_data_get_frames_per_second(user, "frame_rate", &fps, nullptr) && fps.numerator > 0;
		obs_data_set_int(engine, "frame_interval",
				 rate ? std::llround(10000000.0 * fps.denominator / fps.numerator) : -1); // -1: 방송 화면에 맞춤
	} else {
		obs_data_set_int(engine, "res_type", 0); // 장치가 권하는 형식
	}
	// 소리: Built in Audio면 장치의 소리를 플러그인이 직접 낸다. 아니면 끈다 (다른 오디오 장치는 Input::applyCamera가 따로 연다)
	const bool builtIn = std::strcmp(obs_data_get_string(user, Input::kCameraAudio), "builtin") == 0;
	obs_data_set_bool(engine, "use_custom_audio_device", !builtIn);
	if (!builtIn)
		obs_data_set_string(engine, "audio_device_id", "");
}

// 화면 캡처: "type" 0 디스플레이(monitor_capture), 1 창(window_capture). 마우스 커서 설정 이름이 소스마다 다르다
void windowsScreen(obs_data_t *engine, obs_data_t *user)
{
	const bool cursor = obs_data_get_bool(user, "show_cursor");
	if (obs_data_get_int(user, "type") == 1) {
		obs_data_set_bool(engine, "cursor", cursor);
	} else {
		obs_data_set_string(engine, "monitor_id", obs_data_get_string(user, "display_uuid"));
		obs_data_set_bool(engine, "capture_cursor", cursor);
	}
}
#endif

} // namespace

const char *Input::sourceIdFor(Kind kind)
{
	return infoOf(kind).sourceId;
}

const char *Input::kindKey(Kind kind)
{
	return infoOf(kind).key;
}

bool Input::kindFromKey(const char *key, Kind &kind)
{
	if (!key)
		return false;
	for (const KindInfo &info : kKinds) {
		if (std::strcmp(info.key, key) == 0) {
			kind = info.kind;
			return true;
		}
	}
	return false;
}

namespace {
constexpr const char *kColorTagKeys[Input::kBuiltInTags] = {"", "red", "green", "orange", "purple", "aqua", "blue"};
}

std::string Input::colorTagKey(ColorTag tag)
{
	const int i = int(tag);
	if (i < 0 || i >= kColorTagCount)
		return {};
	return i < kBuiltInTags ? kColorTagKeys[i] : "custom" + std::to_string(i - kBuiltInTags + 1);
}

Input::ColorTag Input::colorTagFromKey(const char *key)
{
	if (key)
		for (int i = 1; i < kColorTagCount; ++i)
			if (colorTagKey(ColorTag(i)) == key)
				return ColorTag(i);
	return ColorTag::None;
}

obs_data_t *Input::defaultSettings(Kind kind)
{
	obs_data_t *s = obs_data_create();
	switch (kind) {
	case Kind::List:
		obs_data_set_bool(s, "is_local_file", true);
		obs_data_set_bool(s, "looping", false); // 파일 하나가 끝나면 다음으로
		obs_data_set_bool(s, "goyo_loop", true);
		obs_data_set_bool(s, "restart_on_activate", false);
		obs_data_set_bool(s, "close_when_inactive", false);
		obs_data_set_bool(s, "clear_on_media_end", false);
		break;
	case Kind::Media:
		obs_data_set_bool(s, "is_local_file", true);
		obs_data_set_bool(s, "looping", true);
		// vMix처럼 프로그램에 올라갈 때 처음부터 다시 재생하지 않고, 화면에 없어도 계속 연다
		obs_data_set_bool(s, "restart_on_activate", false);
		obs_data_set_bool(s, "close_when_inactive", false);
		break;
	case Kind::Srt:
		obs_data_set_bool(s, "is_local_file", false);
		obs_data_set_string(s, "input", "srt://0.0.0.0:9000?mode=listener");
		obs_data_set_string(s, "input_format", "mpegts");
		obs_data_set_int(s, "reconnect_delay_sec", 2);
		obs_data_set_bool(s, "restart_on_activate", false);
		obs_data_set_bool(s, "close_when_inactive", false);
		break;
	case Kind::Title: {
		OBSDataAutoRelease font = obs_data_create();
		obs_data_set_string(font, "face", "Apple SD Gothic Neo");
		obs_data_set_string(font, "style", "Bold");
		obs_data_set_int(font, "size", 96);
		obs_data_set_int(font, "flags", 1); // OBS_FONT_BOLD
		obs_data_set_obj(s, "font", font);
		obs_data_set_string(s, "text", "Title");
		obs_data_set_int(s, "color1", 0xFFFFFFFF);
		obs_data_set_int(s, "color2", 0xFFFFFFFF);
		obs_data_set_bool(s, "outline", true);
		obs_data_set_bool(s, "drop_shadow", true);
		break;
	}
	case Kind::Color: {
		uint32_t cx, cy;
		canvasSize(cx, cy);
		obs_data_set_int(s, "color", 0xFF3A2A1E); // 0xAABBGGRR
		obs_data_set_int(s, "width", cx);
		obs_data_set_int(s, "height", cy);
		break;
	}
	case Kind::Browser: {
		// vMix 웹 브라우저 입력처럼: 화면 크기, 소리는 믹서로, 화면에 없어도 계속 실행 (다시 올릴 때 처음부터 로딩하지 않게)
		uint32_t cx, cy;
		canvasSize(cx, cy);
		obs_data_set_string(s, "url", "");
		obs_data_set_int(s, "width", cx);
		obs_data_set_int(s, "height", cy);
		obs_data_set_bool(s, "reroute_audio", true);
		obs_data_set_bool(s, "shutdown", false);
		obs_data_set_bool(s, "restart_when_active", false);
		break;
	}
	case Kind::PowerPoint:
	case Kind::Photos: {
		// vMix SlideShow 기본값: 손으로 넘김, 간격 2초, Fade 500밀리초, 검은 여백.
		// 반복은 사진만 켠다. 발표는 마지막 장에서 한 번 더 눌러도 첫 장으로 돌아가지 않게
		const bool ppt = kind == Kind::PowerPoint;
		obs_data_set_string(s, "folder", "");
		if (ppt)
			obs_data_set_string(s, "presentation", "");
		obs_data_set_bool(s, "auto", false);
		obs_data_set_int(s, "interval_ms", 2000);
		obs_data_set_string(s, "effect", "fade");
		obs_data_set_int(s, "effect_ms", 500);
		obs_data_set_string(s, "aspect", ""); // 발표는 가져올 때 파일의 비율로 정한다
		obs_data_set_bool(s, "black_borders", true);
		obs_data_set_bool(s, "loop", !ppt);
		break;
	}
	case Kind::Template:
		obs_data_release(s);
		return titles::defaultSettings(std::string());
	case Kind::Camera:
	case Kind::Screen:
	case Kind::Image:
	case Kind::Audio:
	case Kind::SyncTest:
	case Kind::Virtual:
	case Kind::Mix:
	case Kind::Ndi:
		break;
	}
	return s;
}

std::unique_ptr<Input> Input::create(int number, const std::string &name, Kind kind, obs_data_t *settings)
{
	OBSDataAutoRelease defaults;
	if (!settings) {
		defaults = defaultSettings(kind);
		settings = defaults;
	}
	OBSDataAutoRelease engine = toEngine(kind, settings);
	const bool deckLink = kind == Kind::Camera &&
			      std::strcmp(obs_data_get_string(settings, kCameraEngine), "decklink") == 0;
	obs_source_t *content;
	if (kind == Kind::Mix) {
		content = picture::createView(name.c_str(), picture::ViewMode::Silent);
	} else if (kind == Kind::Virtual) {
		const std::string mode = obs_data_get_string(settings, "mode");
		content = picture::createView(name.c_str(), mode == "output"    ? picture::ViewMode::Output
							    : mode == "preview" ? picture::ViewMode::Preview
										: picture::ViewMode::Source);
	} else {
		if (kind == Kind::Camera && !deckLink && *obs_data_get_string(engine, "device"))
			devices::requestAccess(devices::Capture::Video);
		else if (kind == Kind::Audio)
			devices::requestAccess(devices::Capture::Audio);
		const char *id = deckLink ? devices::kDeckLinkInputId : sourceIdFor(kind);
#ifdef _WIN32
		if (kind == Kind::Screen && obs_data_get_int(settings, "type") == 1)
			id = "window_capture";
#endif
		content = obs_source_create_private(id, name.c_str(), engine);
	}
	if (!content)
		return nullptr;
	return std::unique_ptr<Input>(new Input(number, name, kind, content));
}

namespace {

// 내용이 늘 화면 안에 그려지는 종류. 나머지(움직이는 자막 · 슬라이드 전환 · Mix 등)는 화면 밖으로 나간 부분을
// 잘라야 하므로 libobs가 하는 대로 화면 크기 텍스처를 거친다
bool staysInside(Input::Kind kind)
{
	using Kind = Input::Kind;
	switch (kind) {
	case Kind::Camera:
	case Kind::Screen:
	case Kind::Media:
	case Kind::Image:
	case Kind::Srt:
	case Kind::Ndi:
	case Kind::Color:
	case Kind::SyncTest:
	case Kind::Browser:
	case Kind::List:
		return true;
	default:
		return false;
	}
}

// 장면 in을 view를 거쳐 장면 to에 넣는다. view를 못 쓰면 바로 넣는다 (그림은 같고 느릴 뿐)
obs_sceneitem_t *addNested(obs_scene_t *to, obs_scene_t *in, OBSSourceAutoRelease &view, const std::string &name)
{
	obs_source_t *source = obs_scene_get_source(in);
	view = picture::createView(name.c_str(), picture::ViewMode::Nested);
	if (view && picture::setViewTarget(view, source))
		return obs_scene_add(to, view);
	view = nullptr;
	return obs_scene_add(to, source);
}

} // namespace

Input::Input(int number, std::string name, Kind kind, obs_source_t *content)
	: number_(number),
	  name_(std::move(name)),
	  kind_(kind),
	  iso_(defaultIso(kind)),
	  afv_(defaultAfv(kind)),
	  content_(content)
{
	// vMix처럼 새 입력은 MASTER 버스에만 보낸다 (libobs 기본값은 모든 트랙).
	// 내용 소스는 트랙 1(MASTER)에만 섞는다. BUS A·B는 AudioMixer의 보내기 소스가 맡는다 (D-037)
	obs_source_set_audio_mixers(content_, buses_ & BusMaster);
	// 오디오 설정 창의 처리 (D-055): 앞·뒤 필터. 나중에 붙는 필터(싱크 보정 등)는 그 뒤에 온다
	if (hasAudio()) {
		preFilter_ = input_audio::createPre();
		postFilter_ = input_audio::createPost();
		if (preFilter_ && postFilter_) {
			obs_source_filter_add(content_, preFilter_);
			obs_source_filter_add(content_, postFilter_);
		} else {
			blog(LOG_WARNING, "[audio] 입력 오디오 필터를 만들지 못함: %s", name_.c_str());
			preFilter_ = nullptr;
			postFilter_ = nullptr;
		}
	}
	scene_ = obs_scene_create_private(name_.c_str());
	if (hasVideo()) {
		rawScene_ = obs_scene_create_private((name_ + " (raw)").c_str());
		item_ = obs_scene_add(rawScene_, content_);
		placeContent();
		pictureScene_ = obs_scene_create_private((name_ + " (picture)").c_str());
		if (staysInside(kind_))
			addNested(pictureScene_, rawScene_, rawView_, name_ + " (raw view)");
		else
			obs_scene_add(pictureScene_, obs_scene_get_source(rawScene_));
		obs_source_t *pic = obs_scene_get_source(pictureScene_);
		// 나중에 붙인 필터가 바깥쪽: 멈춘 화면에도 색 조절이 걸린다
		if (isLive() && (freeze_ = live::createFreeze()))
			obs_source_filter_add(pic, freeze_);
		lookFilter_ = picture::createLook();
		if (lookFilter_)
			obs_source_filter_add(pic, lookFilter_);
		pictureItem_ = addNested(scene_, pictureScene_, pictureView_, name_ + " (picture view)");
		position_.apply(pictureItem_, true);
	} else {
		obs_scene_add(scene_, content_);
	}
	applyCamera();
	// vMix처럼 모든 입력은 항상 "보이는" 상태로 두어 프리뷰·썸네일에서 바로 재생되게 한다.
	// 장면에 올리면 하위 소스(내용)까지 함께 보이는 상태가 된다.
	obs_source_inc_showing(source());
}

Input::~Input()
{
	audioFeed_.reset(); // 내용 소스에 소리를 넣는 일을 먼저 멈춘다
	if (monitorScene_) {
		picture::setViewTarget(monitorPreview_, nullptr);
		picture::setViewTarget(monitorOutput_, nullptr);
		obs_source_dec_showing(obs_scene_get_source(monitorScene_));
		obs_scene_release(monitorScene_);
	}
	mixOverlays_.reset();
	mixer_.reset();
	if (PluginChain *p = plugins())
		p->clear(); // 필터는 libobs가 다른 스레드에서 지울 수 있으므로 플러그인은 여기서 닫는다
	if (pictureScene_)
		for (obs_source_t *f : {freeze_.Get(), lookFilter_.Get(), delayFilter_.Get()})
			if (f)
				obs_source_filter_remove(obs_scene_get_source(pictureScene_), f);
	for (LayerView &v : layerViews_)
		if (v.view)
			picture::setViewTarget(v.view, nullptr);
	for (obs_source_t *v : {pictureView_.Get(), rawView_.Get()})
		if (v)
			picture::setViewTarget(v, nullptr);
	if (kind_ == Kind::Virtual)
		picture::setViewTarget(content_, nullptr);
	for (obs_source_t *f : {preFilter_.Get(), noiseFilter_.Get(), postFilter_.Get()})
		if (f)
			obs_source_filter_remove(content_, f);
	obs_source_dec_showing(source());
	// 장면이 해제되면 장면 항목이 가진 내용 소스 참조도 해제된다. 내 참조는 content_가 해제
	obs_scene_release(scene_);
	if (pictureScene_)
		obs_scene_release(pictureScene_);
	if (rawScene_)
		obs_scene_release(rawScene_);
	pictureScene_ = rawScene_ = nullptr;
	pictureItem_ = nullptr;
	scene_ = nullptr;
	item_ = nullptr;
}

void Input::placeContent()
{
	obs_sceneitem_t *item = item_;
	if (!item)
		return;
	uint32_t cx, cy;
	canvasSize(cx, cy);

	if (kind_ == Kind::Title) {
		// 타이틀: 원래 크기 그대로, 화면 아래쪽 가운데 (로워서드 위치)
		obs_sceneitem_set_bounds_type(item, OBS_BOUNDS_NONE);
		obs_sceneitem_set_alignment(item, OBS_ALIGN_BOTTOM);
		vec2 pos, scale;
		const float s = float(std::min(cx, cy)) / 1080.0f; // 4K에서도 같은 비율로 보이게
		vec2_set(&scale, s, s);
		obs_sceneitem_set_scale(item, &scale);
		vec2_set(&pos, float(cx) * 0.5f, float(cy) * 0.9f);
		obs_sceneitem_set_pos(item, &pos);
		return;
	}

	// 나머지: OBS의 "화면에 맞춤"과 같이 비율 유지하며 캔버스 안에 가운데 정렬
	vec2 pos;
	vec2_set(&pos, 0.0f, 0.0f);
	obs_sceneitem_set_pos(item, &pos);
	obs_sceneitem_set_alignment(item, OBS_ALIGN_LEFT | OBS_ALIGN_TOP);
	obs_sceneitem_set_bounds_alignment(item, OBS_ALIGN_CENTER);
	vec2 bounds;
	vec2_set(&bounds, float(cx), float(cy));
	// vMix Aspect Ratio: 원본이 아니면 그림을 그 비율로 늘려 화면 안에 맞춘다
	const std::string &aspect = options_.aspect;
	const float ratio = aspect == "16:9" ? 16.0f / 9.0f : aspect == "4:3" ? 4.0f / 3.0f : aspect == "1:1" ? 1.0f : 0.0f;
	if (ratio > 0.0f) {
		const float w = std::min(float(cx), float(cy) * ratio);
		vec2_set(&bounds, w, w / ratio);
		vec2_set(&pos, (float(cx) - bounds.x) / 2.0f, (float(cy) - bounds.y) / 2.0f);
		obs_sceneitem_set_pos(item, &pos);
	}
	obs_sceneitem_set_bounds_type(item, aspect.empty() ? OBS_BOUNDS_SCALE_INNER : OBS_BOUNDS_STRETCH);
	obs_sceneitem_set_bounds(item, &bounds);
}

void Input::setName(const std::string &name)
{
	name_ = name;
	obs_source_set_name(content_, name.c_str());
	obs_source_set_name(source(), name.c_str());
}

// 엔진 설정에 따로 적어 두는 사용자 원래 주소 (유튜브 주소일 때만 값이 있음)
static constexpr const char *kUserUrlKey = "goyo_user_url";
static constexpr const char *kUserCssKey = "goyo_user_css"; // 채팅 오버레이: 템플릿을 붙이기 전 사용자 CSS

obs_data_t *Input::toEngine(Kind kind, obs_data_t *user)
{
	obs_data_t *engine = obs_data_create();
	obs_data_apply(engine, user);
	if (kind == Kind::PowerPoint || kind == Kind::Photos) {
		// 소스에는 이름 순으로 정리한 파일 목록을 넘긴다
		OBSDataArrayAutoRelease files = obs_data_array_create();
		for (const std::string &path : slides::imagesInFolder(obs_data_get_string(user, "folder"))) {
			OBSDataAutoRelease item = obs_data_create();
			obs_data_set_string(item, "value", path.c_str());
			obs_data_array_push_back(files, item);
		}
		obs_data_set_array(engine, "files", files);
		return engine;
	}
#ifdef _WIN32
	if (kind == Kind::Camera && std::strcmp(obs_data_get_string(user, kCameraEngine), "decklink") != 0)
		windowsCamera(engine, user);
	else if (kind == Kind::Screen)
		windowsScreen(engine, user);
#endif
	if (kind != Kind::Browser)
		return engine;
	const std::string url = obs_data_get_string(user, "url");
	std::string id;
	int start = 0;
	if (!obs_data_get_bool(user, "is_local_file") && chat_overlay::parse(url, id)) { // 채팅 오버레이 (D-106)
		obs_data_set_string(engine, kUserUrlKey, url.c_str());
		obs_data_set_string(engine, "url", chat_overlay::pageUrl(url).c_str());
		// 템플릿 CSS를 앞에, 사용자가 적은 CSS를 뒤에 (사용자 CSS는 따로 두었다가 fromEngine에서 돌려준다)
		const std::string userCss = obs_data_get_string(user, "css");
		obs_data_set_string(engine, kUserCssKey, userCss.c_str());
		obs_data_set_string(engine, "css", (chat_overlay::pageCss(url) + "\n" + userCss).c_str());
	} else if (!obs_data_get_bool(user, "is_local_file") && browser_player::parseYouTube(url, id, start)) {
		obs_data_set_string(engine, kUserUrlKey, url.c_str());
		obs_data_set_string(engine, "url", browser_player::playerUrl(id, start).c_str());
	} else {
		obs_data_set_string(engine, kUserUrlKey, "");
	}
	return engine;
}

obs_data_t *Input::fromEngine(obs_data_t *engine) const
{
	obs_data_t *user = obs_data_create();
	obs_data_apply(user, engine);
	if (isSlideshow()) {
		obs_data_erase(user, "files"); // "folder"에서 다시 만든다
		obs_data_set_bool(user, "auto", isSlideAuto()); // 마지막 장에서 저절로 멈췄을 수 있다
	}
	if (kind_ == Kind::Browser) {
		const char *original = obs_data_get_string(engine, kUserUrlKey);
		if (original && *original)
			obs_data_set_string(user, "url", original);
		obs_data_erase(user, kUserUrlKey);
		if (obs_data_has_user_value(engine, kUserCssKey)) // 채팅 오버레이: 템플릿을 뺀 사용자 CSS
			obs_data_set_string(user, "css", obs_data_get_string(engine, kUserCssKey));
		obs_data_erase(user, kUserCssKey);
	}
	return user;
}

obs_data_t *Input::settings() const
{
	OBSDataAutoRelease engine = obs_source_get_settings(content_);
	return fromEngine(engine);
}

void Input::updateSettings(obs_data_t *settings)
{
	OBSDataAutoRelease engine = toEngine(kind_, settings);
	obs_source_update(content_, engine);
	applyCamera();
}

void Input::resetSettings(obs_data_t *settings)
{
	OBSDataAutoRelease engine = toEngine(kind_, settings);
	obs_source_reset_settings(content_, engine);
	applyCamera();
}

void Input::applyDeinterlace()
{
	if (!(obs_source_get_output_flags(content_) & OBS_SOURCE_ASYNC))
		return;
	OBSDataAutoRelease s = obs_source_get_settings(content_);
	// vMix처럼 50 이상이면 필드 하나를 화면 한 장으로 (움직임이 부드럽다), 그보다 낮으면 한 장으로 합친다
	obs_video_info ovi = {};
	const bool twice = obs_get_video_info(&ovi) && ovi.fps_den && double(ovi.fps_num) / ovi.fps_den > 49.0;
	bool interlaced = obs_data_get_bool(s, kCameraInterlaced);
	obs_deinterlace_field_order order = OBS_DEINTERLACE_FIELD_ORDER_TOP;
	if (hasScan()) {
		detected_ = scan::start(obs_data_get_string(s, "local_file"));
		const scan::Type type = *detected_;
		scanPending_ = type == scan::Type::Pending;
		const std::string want = obs_data_get_string(s, kScan);
		interlaced = want.empty() ? interlaced || scan::isInterlaced(type) : want == "i";
		if (type == scan::Type::BottomFirst)
			order = OBS_DEINTERLACE_FIELD_ORDER_BOTTOM;
	}
	// libobs의 yadif 2x는 아래 필드 먼저일 때 차례가 뒤섞인다 (deinterlace_base.effect의 load_at). linear 2x는 맞다
	const obs_deinterlace_mode fields = order == OBS_DEINTERLACE_FIELD_ORDER_TOP ? OBS_DEINTERLACE_MODE_YADIF_2X : OBS_DEINTERLACE_MODE_LINEAR_2X;
	const obs_deinterlace_mode mode = look_.deinterlaceBlend ? OBS_DEINTERLACE_MODE_BLEND
					  : interlaced ? (twice ? fields : OBS_DEINTERLACE_MODE_YADIF)
						       : OBS_DEINTERLACE_MODE_DISABLE;
	if (obs_source_get_deinterlace_field_order(content_) != order)
		obs_source_set_deinterlace_field_order(content_, order);
	if (obs_source_get_deinterlace_mode(content_) != mode)
		obs_source_set_deinterlace_mode(content_, mode);
}

std::string Input::scan() const
{
	OBSDataAutoRelease s = obs_source_get_settings(content_);
	return obs_data_get_string(s, kScan);
}

void Input::setScan(const std::string &value)
{
	if (!hasScan())
		return;
	OBSDataAutoRelease s = obs_source_get_settings(content_); // 소스가 가진 값 그대로 (update를 부르지 않는다)
	obs_data_set_string(s, kScan, value.c_str());
	obs_data_erase(s, kCameraInterlaced); // D-087의 값은 이것으로 바뀌었다
	applyDeinterlace();
}

void Input::tickScan()
{
	if (scanPending_ && *detected_ != scan::Type::Pending)
		applyDeinterlace();
}

// ---------------------------------------------------------------- 화면 처리 (D-064)

void Input::setLook(const Look &look)
{
	look_ = look;
	picture::setLook(lookFilter_, look_);
	updatePictureCache();
	applyDeinterlace();
}

void Input::setKeyInput(Input *input)
{
	keyInput_ = input == this ? nullptr : input;
	picture::setKeySource(lookFilter_, keyInput_ ? keyInput_->source() : nullptr);
	updatePictureCache();
}

// 화면 처리를 쓰면 타일 · 프리뷰 · 출력이 저마다 다시 계산하지 않게 프레임마다 한 번만 그려 나눠 쓴다
void Input::updatePictureCache()
{
	if (pictureView_)
		picture::setViewCached(pictureView_, keyInput_ || !look_.isNeutral());
}

void Input::setPosition(const Placement &p)
{
	position_ = p;
	position_.apply(pictureItem_, true);
}

void Input::setOptions(const InputOptions &options)
{
	const bool place = options.aspect != options_.aspect;
	options_ = options;
	if (place)
		placeContent();
	if (!pictureScene_)
		return;
	obs_source_t *pic = obs_scene_get_source(pictureScene_);
	if (options_.delayFrames <= 0) {
		if (delayFilter_)
			obs_source_filter_remove(pic, delayFilter_);
		delayFilter_ = nullptr;
		return;
	}
	obs_video_info ovi;
	const double fps = obs_get_video_info(&ovi) && ovi.fps_den ? double(ovi.fps_num) / ovi.fps_den : 60.0;
	OBSDataAutoRelease s = obs_data_create();
	obs_data_set_int(s, "delay_ms", std::min(500LL, std::llround(options_.delayFrames * 1000.0 / fps)));
	if (delayFilter_) {
		obs_source_update(delayFilter_, s);
	} else {
		delayFilter_ = obs_source_create_private("gpu_delay", "goyo-delay", s);
		if (delayFilter_)
			obs_source_filter_add(pic, delayFilter_);
	}
}

bool Input::setLayer(int i, const Layer &layer)
{
	if (i < 0 || i >= picture::kLayerCount || !hasVideo())
		return false;
	Layer &cur = layers_[size_t(i)];
	LayerView &v = layerViews_[size_t(i)];
	const bool sourceChanged = cur.input != layer.input;
	cur = layer;
	bool ok = layer.input != this && !(sourceChanged && layer.input && picture::contains(layer.input->source(), source()));
	if (!ok)
		cur.input = nullptr;
	if (!cur.input) {
		if (v.item)
			obs_sceneitem_remove(v.item);
		v.item = nullptr;
		if (v.view)
			picture::setViewTarget(v.view, nullptr);
		v.view = nullptr;
		return ok;
	}
	if (!v.view) {
		v.view = picture::createView((name_ + " layer " + std::to_string(i + 1)).c_str(), picture::ViewMode::Source);
		v.item = v.view ? obs_scene_add(scene_, v.view) : nullptr;
		// 번호가 큰 레이어가 위 (vMix와 같음). 소리 보내기 항목은 그림이 없어 순서와 상관없다
		for (int k = i + 1; v.item && k < picture::kLayerCount; ++k)
			if (layerViews_[size_t(k)].item)
				obs_sceneitem_set_order(layerViews_[size_t(k)].item, OBS_ORDER_MOVE_TOP);
	}
	if (sourceChanged && !picture::setViewTarget(v.view, cur.input->source())) {
		Layer none = cur;
		none.input = nullptr;
		setLayer(i, none);
		return false;
	}
	picture::setViewStyle(v.view, cur.place.crop, cur.border);
	cur.place.apply(v.item, false);
	obs_sceneitem_set_visible(v.item, cur.on);
	return true;
}

bool Input::setVirtualOf(Input *input)
{
	if (kind_ != Kind::Virtual || input == this)
		return false;
	virtualOf_ = input;
	if (picture::setViewTarget(content_, input ? input->rawSource() : nullptr))
		return true;
	virtualOf_ = nullptr;
	return false;
}

void Input::createMixer(const MainThreadPoster &post)
{
	if (kind_ != Kind::Mix || mixer_)
		return;
	mixer_ = std::make_unique<Switcher>(post, content_);
	monitorScene_ = obs_scene_create_private((name_ + " (monitor)").c_str());
	monitorPreview_ = picture::createView("goyo-mix-preview", picture::ViewMode::Silent);
	monitorOutput_ = picture::createView("goyo-mix-output", picture::ViewMode::Silent);
	uint32_t cx, cy;
	canvasSize(cx, cy);
	vec2 pos, scale;
	vec2_set(&scale, 0.5f, 0.5f);
	for (obs_source_t *view : {monitorPreview_.Get(), monitorOutput_.Get()}) {
		obs_sceneitem_t *item = obs_scene_add(monitorScene_, view);
		vec2_set(&pos, view == monitorPreview_ ? 0.0f : float(cx) / 2, float(cy) / 4);
		obs_sceneitem_set_pos(item, &pos);
		obs_sceneitem_set_scale(item, &scale);
	}
	picture::setViewTarget(monitorOutput_, source());
	obs_source_inc_showing(obs_scene_get_source(monitorScene_));
}

Overlays *Input::mixOverlays(bool create)
{
	if (!mixOverlays_ && create && mixer_)
		mixOverlays_ = std::make_unique<Overlays>(rawScene_);
	return mixOverlays_.get();
}

obs_source_t *Input::monitorSource() const
{
	return monitorScene_ && !outputOnly_ ? obs_scene_get_source(monitorScene_) : source();
}

void Input::updateMonitor()
{
	if (monitorScene_)
		picture::setViewTarget(monitorPreview_, mixer_->preview() ? mixer_->preview()->source() : nullptr);
}

bool Input::forgetInput(const Input *other)
{
	bool changed = false;
	if (mixer_) {
		auto *in = const_cast<Input *>(other);
		changed = mixer_->preview() == in || mixer_->program() == in || mixer_->incoming() == in;
		if (changed)
			mixer_->forgetInput(in);
		if (mixOverlays_)
			mixOverlays_->forgetInput(in);
		updateMonitor();
	}
	for (int i = 0; i < picture::kLayerCount; ++i) {
		if (layers_[size_t(i)].input != other)
			continue;
		Layer l = layers_[size_t(i)];
		l.input = nullptr;
		setLayer(i, l);
		changed = true;
	}
	if (keyInput_ == other) {
		setKeyInput(nullptr);
		changed = true;
	}
	if (virtualOf_ == other) {
		setVirtualOf(nullptr);
		changed = true;
	}
	return changed;
}

void Input::applyCamera()
{
	applyDeinterlace();
	if (kind_ != Kind::Camera)
		return;
	OBSDataAutoRelease s = obs_source_get_settings(content_);
	std::string audio = obs_data_get_string(s, kCameraAudio);
	const bool deckLink = std::strcmp(obs_data_get_string(s, kCameraEngine), "decklink") == 0;
	if (audio == "none")
		audio.clear();
	else if (audio == "builtin") // DeckLink는 플러그인이 소리까지 함께 준다
		audio = deckLink ? std::string() : devices::builtInAudio(obs_data_get_string(s, "device"));
	if ((audioFeed_ ? audioFeed_->deviceId() : std::string()) == audio)
		return;
	audioFeed_.reset();
	if (!audio.empty())
		audioFeed_ = std::make_unique<live::AudioFeed>(content_, audio);
	blog(LOG_INFO, "[camera] '%s' 오디오 장치: %s", name_.c_str(), audio.empty() ? "(없음 또는 카메라가 직접)" : audio.c_str());
}

obs_properties_t *Input::properties() const
{
	return obs_source_properties(content_);
}

void Input::setAudioOptions(const AudioOptions &o)
{
	audio_ = input_audio::limited(o);
	input_audio::configure(input_audio::preOf(preFilter_), input_audio::postOf(postFilter_), audio_);
	applyNoise();
	applyVolume();
}

// 노이즈 제거 (D-119): OBS 공식 noise_suppress 필터(v2)를 앞 필터 바로 뒤에 둔다 (게이트 · 컴프레서보다 먼저)
void Input::applyNoise()
{
	if (!preFilter_ || !postFilter_)
		return;
	const int mode = audio_.denoise;
	if (mode == 0) {
		if (noiseFilter_) {
			obs_source_filter_remove(content_, noiseFilter_);
			noiseFilter_ = nullptr;
			blog(LOG_INFO, "[audio] %s: 노이즈 제거 끔", name_.c_str());
		}
		noiseMode_ = 0;
		return;
	}
	// 방식이 바뀌면 새로 만든다 (OBS 필터는 이미 만든 상태를 바꾸지 않는다)
	if (noiseFilter_ && mode != noiseMode_) {
		obs_source_filter_remove(content_, noiseFilter_);
		noiseFilter_ = nullptr;
	}
	OBSDataAutoRelease s = obs_data_create();
	obs_data_set_string(s, "method", mode == 1 ? "rnnoise" : "speex");
	obs_data_set_int(s, "suppress_level", audio_.denoiseLevel);
	if (!noiseFilter_) {
		noiseFilter_ = obs_source_create_private("noise_suppress_filter_v2", "GOYO 노이즈 제거", s);
		if (!noiseFilter_) {
			blog(LOG_WARNING, "[audio] %s: 노이즈 제거 필터를 만들지 못함", name_.c_str());
			return;
		}
		// libobs 필터 배열은 처리 순서의 거꾸로다 (새 필터는 0번, 오디오는 배열 끝부터 처리).
		// 앞 필터 바로 앞 칸에 두면 처리 순서로는 앞 필터 바로 다음, 뒤 필터보다 먼저
		obs_source_filter_add(content_, noiseFilter_);
		const int pre = obs_source_filter_get_index(content_, preFilter_);
		if (pre > 0)
			obs_source_filter_set_index(content_, noiseFilter_, size_t(pre - 1));
		blog(LOG_INFO, "[audio] %s: 노이즈 제거 %s", name_.c_str(), mode == 1 ? "AI (RNNoise)" : "Speex");
	} else if (audio_.denoiseLevel != noiseLevel_) {
		obs_source_update(noiseFilter_, s); // Speex 세기만
	}
	noiseLevel_ = audio_.denoiseLevel;
	noiseMode_ = mode;
}

namespace {
float toDb(float mul)
{
	return mul > 0.0f ? std::max(obs_mul_to_db(mul), Input::kSilenceDb) : Input::kSilenceDb;
}
} // namespace

void Input::takeInputPeaks(float &leftDb, float &rightDb)
{
	auto *pre = input_audio::preOf(preFilter_);
	leftDb = toDb(pre ? input_audio::takePeak(pre->inPeak[0]) : 0.0f);
	rightDb = toDb(pre ? input_audio::takePeak(pre->inPeak[1]) : 0.0f);
}

void Input::takeOutputPeaks(float &leftDb, float &rightDb)
{
	auto *post = input_audio::postOf(postFilter_);
	leftDb = toDb(post ? input_audio::takePeak(post->outPeak[0]) : 0.0f);
	rightDb = toDb(post ? input_audio::takePeak(post->outPeak[1]) : 0.0f);
}

void Input::takeChannelPeaks(int reader, float &leftDb, float &rightDb, bool withFader)
{
	auto *pre = input_audio::preOf(preFilter_);
	const float f = withFader ? (isMuted() ? 0.0f : fader_) : 1.0f;
	leftDb = toDb(pre ? input_audio::takePeak(pre->channelPeak[reader & 1][0]) * f : 0.0f);
	rightDb = toDb(pre ? input_audio::takePeak(pre->channelPeak[reader & 1][1]) * f : 0.0f);
}

PluginChain *Input::plugins() const
{
	auto *post = input_audio::postOf(postFilter_);
	return post ? &post->plugins : nullptr;
}

float Input::autoGainDb() const
{
	auto *post = input_audio::postOf(postFilter_);
	return post ? post->agcDb.load(std::memory_order_relaxed) : 0.0f;
}

float Input::compressorDb() const
{
	auto *post = input_audio::postOf(postFilter_);
	return post ? post->compDb.load(std::memory_order_relaxed) : 0.0f;
}

float Input::duckingDb() const
{
	auto *post = input_audio::postOf(postFilter_);
	return post ? post->duckDb.load(std::memory_order_relaxed) : 0.0f;
}

bool Input::isSpeaking() const
{
	auto *post = input_audio::postOf(postFilter_);
	return post && post->speaking.load(std::memory_order_relaxed);
}

bool Input::isGateOpen() const
{
	auto *post = input_audio::postOf(postFilter_);
	return !post || post->gateOpen.load(std::memory_order_relaxed);
}

bool Input::isMedia() const
{
	return (obs_source_get_output_flags(content_) & OBS_SOURCE_CONTROLLABLE_MEDIA) != 0;
}

void Input::setPaused(bool paused)
{
	if (isLive())
		live::setFrozen(freeze_, paused);
	else if (isMedia())
		obs_source_media_play_pause(content_, paused);
}

bool Input::isPaused() const
{
	if (isLive())
		return live::isFrozen(freeze_);
	return isMedia() && obs_source_media_get_state(content_) == OBS_MEDIA_STATE_PAUSED;
}

void Input::restart()
{
	if (isMedia())
		obs_source_media_restart(content_);
}

bool Input::canLoop() const
{
	if (hasItems())
		return true;
	if (kind_ != Kind::Media)
		return false;
	OBSDataAutoRelease s = obs_source_get_settings(content_);
	return obs_data_get_bool(s, "is_local_file");
}

bool Input::isLooping() const
{
	OBSDataAutoRelease s = obs_source_get_settings(content_);
	return canLoop() && obs_data_get_bool(s, isSlideshow() ? "loop" : isList() ? "goyo_loop" : "looping");
}

void Input::setLooping(bool loop)
{
	if (!canLoop())
		return;
	OBSDataAutoRelease s = obs_data_create();
	obs_data_set_bool(s, isSlideshow() ? "loop" : isList() ? "goyo_loop" : "looping", loop);
	obs_source_update(content_, s);
}

void Input::seekMs(int64_t ms)
{
	if (isMedia())
		obs_source_media_set_time(content_, ms);
}

int64_t Input::mediaTimeMs() const
{
	return isMedia() ? obs_source_media_get_time(content_) : 0;
}

bool Input::isMediaEnded() const
{
	return isMedia() && obs_source_media_get_state(content_) == OBS_MEDIA_STATE_ENDED;
}

int64_t Input::mediaDurationMs() const
{
	return isMedia() ? obs_source_media_get_duration(content_) : 0;
}

void Input::setVolume(float mul)
{
	fader_ = mul < 0.0f ? 0.0f : mul;
	applyVolume();
}

void Input::applyVolume()
{
	// MASTER로 가는 소리 = 입력 페이더 × 버스 믹서 M (마스터 페이더는 BusAudio, BUS A·B·헤드폰은 AudioMixer 보내기가 따로)
	obs_source_set_volume(content_, fader_ * audio_.busGain[0]);
}

float Input::balance() const
{
	return obs_source_get_balance_value(content_);
}

void Input::setBalance(float balance)
{
	obs_source_set_balance_value(content_, std::clamp(balance, 0.0f, 1.0f));
}

void Input::setBuses(uint32_t buses)
{
	buses_ = buses & kAllBuses;
	obs_source_set_audio_mixers(content_, buses_ & BusMaster);
}

bool Input::isMuted() const
{
	return obs_source_muted(content_);
}

void Input::setMuted(bool muted)
{
	obs_source_set_muted(content_, muted);
}

slideshow::Show *Input::show() const
{
	return isSlideshow() ? slideshow::showOf(content_) : nullptr;
}

std::vector<std::string> Input::listFiles() const
{
	std::vector<std::string> out;
	OBSDataAutoRelease s = obs_source_get_settings(content_);
	OBSDataArrayAutoRelease list = obs_data_get_array(s, "goyo_list");
	for (size_t i = 0; list && i < obs_data_array_count(list); ++i) {
		OBSDataAutoRelease d = obs_data_array_item(list, i);
		out.push_back(obs_data_get_string(d, "file"));
	}
	return out;
}

int Input::listIndex() const
{
	OBSDataAutoRelease s = obs_source_get_settings(content_);
	return int(obs_data_get_int(s, "goyo_index"));
}

void Input::setListFiles(const std::vector<std::string> &files)
{
	if (!isList())
		return;
	OBSDataAutoRelease s = obs_data_create();
	OBSDataArrayAutoRelease list = obs_data_array_create();
	for (const std::string &f : files) {
		OBSDataAutoRelease d = obs_data_create();
		obs_data_set_string(d, "file", f.c_str());
		obs_data_array_push_back(list, d);
	}
	obs_data_set_array(s, "goyo_list", list);
	OBSDataAutoRelease now = obs_source_get_settings(content_);
	const std::string playing = obs_data_get_string(now, "local_file");
	const auto it = std::find(files.begin(), files.end(), playing);
	const bool keep = !playing.empty() && it != files.end();
	obs_data_set_int(s, "goyo_index", keep ? it - files.begin() : 0);
	if (!keep)
		obs_data_set_string(s, "local_file", files.empty() ? "" : files.front().c_str());
	obs_source_update(content_, s);
	applyDeinterlace();
}

void Input::playListItem(int index)
{
	const auto files = listFiles();
	if (!isList() || index < 0 || size_t(index) >= files.size())
		return;
	OBSDataAutoRelease now = obs_source_get_settings(content_);
	const bool same = files[size_t(index)] == obs_data_get_string(now, "local_file");
	OBSDataAutoRelease s = obs_data_create();
	obs_data_set_int(s, "goyo_index", index);
	obs_data_set_string(s, "local_file", files[size_t(index)].c_str());
	obs_source_update(content_, s);
	applyDeinterlace();
	if (same)
		restart();
}

bool Input::stepItem(int delta)
{
	if (isSlideshow()) {
		delta > 0 ? nextSlide() : previousSlide();
		return true;
	}
	const int n = int(listFiles().size());
	int i = listIndex() + delta;
	if (n == 0 || (!isLooping() && (i < 0 || i >= n)))
		return false;
	playListItem((i + n) % n);
	return true;
}

void Input::nextSlide()
{
	if (auto *s = show())
		s->step(1);
}

void Input::previousSlide()
{
	if (auto *s = show())
		s->step(-1);
}

void Input::goToSlide(int index)
{
	if (auto *s = show())
		s->goTo(index);
}

int Input::slideIndex() const
{
	auto *s = show();
	return s ? s->index() : 0;
}

int Input::slideCount() const
{
	auto *s = show();
	return s ? s->count() : 0;
}

std::vector<std::string> Input::slideFiles() const
{
	auto *s = show();
	return s ? s->files() : std::vector<std::string>();
}

bool Input::isSlideAuto() const
{
	auto *s = show();
	return s && s->isAuto();
}

void Input::setSlideAuto(bool on)
{
	if (auto *s = show())
		s->setAuto(on);
}

void Input::refreshSlides()
{
	auto *s = show();
	if (!s)
		return;
	s->invalidate(); // 파일 이름이 같아도 그림을 다시 읽는다
	OBSDataAutoRelease user = settings();
	updateSettings(user);
}

bool Input::hasAudio() const
{
	return (obs_source_get_output_flags(content_) & OBS_SOURCE_AUDIO) != 0;
}

} // namespace goyo::core

// ---- 웹 브라우저 입력 조작 (D-051) ----
// 이벤트 변환은 OBS Studio의 frontend/dialogs/OBSBasicInteraction.cpp 와 같은 방식

namespace goyo::core {

namespace {

uint32_t interactFlags(const Input::InteractMods &m, bool keyEvent)
{
	uint32_t f = INTERACT_NONE;
	if (m.shift)
		f |= INTERACT_SHIFT_KEY;
	if (m.alt)
		f |= INTERACT_ALT_KEY;
	if (m.control)
		f |= INTERACT_CONTROL_KEY;
	if (m.command)
		f |= INTERACT_COMMAND_KEY;
	if (keyEvent && m.keypad)
		f |= INTERACT_IS_KEY_PAD;
	if (m.left)
		f |= INTERACT_MOUSE_LEFT;
	if (m.middle)
		f |= INTERACT_MOUSE_MIDDLE;
	if (m.right)
		f |= INTERACT_MOUSE_RIGHT;
	return f;
}

} // namespace

bool Input::canvasToPage(double x, double y, int &pageX, int &pageY) const
{
	const uint32_t w = obs_source_get_width(content_);
	const uint32_t h = obs_source_get_height(content_);
	if (!w || !h)
		return false;
	position_.unmap(x, y); // 위치 탭에서 옮긴 만큼 되돌린다
	uint32_t cx, cy;
	canvasSize(cx, cy);
	// placeContent()의 "비율 유지, 가운데" 배치를 거꾸로 계산
	const double scale = std::min(double(cx) / w, double(cy) / h);
	const double ox = (cx - w * scale) / 2.0;
	const double oy = (cy - h * scale) / 2.0;
	const double px = (x - ox) / scale;
	const double py = (y - oy) / scale;
	pageX = int(px);
	pageY = int(py);
	return px >= 0 && py >= 0 && px <= w && py <= h;
}

void Input::sendMouseClick(double x, double y, MouseButton button, bool up, int clicks, const InteractMods &mods)
{
	if (!isInteractive())
		return;
	obs_mouse_event e = {};
	e.modifiers = interactFlags(mods, false);
	const bool inside = canvasToPage(x, y, e.x, e.y);
	if (!up && !inside)
		return;
	const int32_t type = button == MouseButton::Left     ? MOUSE_LEFT
			     : button == MouseButton::Middle ? MOUSE_MIDDLE
							     : MOUSE_RIGHT;
	obs_source_send_mouse_click(content_, &e, type, up, uint32_t(std::max(clicks, 1)));
}

void Input::sendMouseMove(double x, double y, bool leave, const InteractMods &mods)
{
	if (!isInteractive())
		return;
	obs_mouse_event e = {};
	if (!leave) {
		e.modifiers = interactFlags(mods, false);
		leave = !canvasToPage(x, y, e.x, e.y);
	}
	obs_source_send_mouse_move(content_, &e, leave);
}

void Input::sendMouseWheel(double x, double y, int dx, int dy, const InteractMods &mods)
{
	if (!isInteractive())
		return;
	obs_mouse_event e = {};
	e.modifiers = interactFlags(mods, false);
	if (canvasToPage(x, y, e.x, e.y))
		obs_source_send_mouse_wheel(content_, &e, dx, dy);
}

void Input::sendFocus(bool focus)
{
	if (isInteractive())
		obs_source_send_focus(content_, focus);
}

void Input::sendKey(const std::string &text, bool up, const InteractMods &mods, uint32_t nativeModifiers,
		    uint32_t nativeScanCode, uint32_t nativeVirtualKey)
{
	if (!isInteractive())
		return;
	std::string buf = text; // obs_key_event.text 는 char* (libobs가 복사해 쓴다)
	obs_key_event e = {};
	e.modifiers = interactFlags(mods, true);
	e.text = buf.data();
	e.native_modifiers = nativeModifiers;
	e.native_scancode = nativeScanCode;
	e.native_vkey = nativeVirtualKey;
	obs_source_send_key_click(content_, &e, up);
}

std::string Input::userUrl() const
{
	if (kind_ != Kind::Browser)
		return {};
	OBSDataAutoRelease engine = obs_source_get_settings(content_);
	const char *original = obs_data_get_string(engine, kUserUrlKey);
	return original && *original ? original : obs_data_get_string(engine, "url");
}

void Input::sendPageEvent(const char *name, const std::string &json)
{
	if (kind_ != Kind::Browser)
		return;
	proc_handler_t *ph = obs_source_get_proc_handler(content_);
	if (!ph)
		return;
	calldata_t cd = {};
	calldata_set_string(&cd, "eventName", name);
	calldata_set_string(&cd, "jsonString", json.c_str());
	proc_handler_call(ph, "javascript_event", &cd);
	calldata_free(&cd);
}

void Input::syncPlayerActive()
{
	if (kind_ != Kind::Browser)
		return;
	OBSDataAutoRelease engine = obs_source_get_settings(content_);
	const char *original = obs_data_get_string(engine, kUserUrlKey);
	if (!original || !*original)
		return;
	proc_handler_t *ph = obs_source_get_proc_handler(content_);
	if (!ph)
		return;
	const std::string json = obs_source_active(content_) ? "{\"active\":true}" : "{\"active\":false}";
	calldata_t cd = {};
	calldata_set_string(&cd, "eventName", "goyoActive");
	calldata_set_string(&cd, "jsonString", json.c_str());
	proc_handler_call(ph, "javascript_event", &cd);
	calldata_free(&cd);
}

void Input::reloadPage()
{
	if (!isInteractive())
		return;
	obs_properties_t *props = obs_source_properties(content_);
	if (obs_property_t *p = obs_properties_get(props, "refreshnocache"))
		obs_property_button_clicked(p, content_);
	obs_properties_destroy(props);
}

} // namespace goyo::core
