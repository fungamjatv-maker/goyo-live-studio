// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/Input.h"

#include "core/BrowserPlayer.h"
#include "core/Devices.h"
#include "core/InputAudio.h"
#include "core/LiveInput.h"
#include "core/Slides.h"
#include "core/SlideshowSource.h"
#include "core/SyncTestSource.h"
#include "core/TitleTemplate.h"

#include <algorithm>
#include <cmath>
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
	{Input::Kind::Camera, "camera", "macos-avcapture"},
	{Input::Kind::Screen, "screen", "screen_capture"},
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
constexpr const char *kColorTagKeys[Input::kColorTagCount] = {"", "red", "green", "orange", "purple", "aqua", "blue"};
}

const char *Input::colorTagKey(ColorTag tag)
{
	const int i = int(tag);
	return i >= 0 && i < kColorTagCount ? kColorTagKeys[i] : "";
}

Input::ColorTag Input::colorTagFromKey(const char *key)
{
	if (key)
		for (int i = 1; i < kColorTagCount; ++i)
			if (std::strcmp(kColorTagKeys[i], key) == 0)
				return ColorTag(i);
	return ColorTag::None;
}

obs_data_t *Input::defaultSettings(Kind kind)
{
	obs_data_t *s = obs_data_create();
	switch (kind) {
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
	obs_source_t *content = obs_source_create_private(deckLink ? devices::kDeckLinkInputId : sourceIdFor(kind),
							  name.c_str(), engine);
	if (!content)
		return nullptr;
	return std::unique_ptr<Input>(new Input(number, name, kind, content));
}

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
	item_ = obs_scene_add(scene_, content_);
	placeContent(item_);
	if (isLive()) {
		liveScene_ = obs_scene_create_private((name_ + " (개별 녹화)").c_str());
		placeContent(obs_scene_add(liveScene_, content_));
		freeze_ = live::createFreeze();
		if (freeze_)
			obs_source_filter_add(source(), freeze_);
	}
	applyCamera();
	// vMix처럼 모든 입력은 항상 "보이는" 상태로 두어 프리뷰·썸네일에서 바로 재생되게 한다.
	// 장면에 올리면 하위 소스(내용)까지 함께 보이는 상태가 된다.
	obs_source_inc_showing(source());
}

Input::~Input()
{
	audioFeed_.reset(); // 내용 소스에 소리를 넣는 일을 먼저 멈춘다
	if (freeze_)
		obs_source_filter_remove(source(), freeze_);
	for (obs_source_t *f : {preFilter_.Get(), postFilter_.Get()})
		if (f)
			obs_source_filter_remove(content_, f);
	obs_source_dec_showing(source());
	// 장면이 해제되면 장면 항목이 가진 내용 소스 참조도 해제된다. 내 참조는 content_가 해제
	obs_scene_release(scene_);
	if (liveScene_)
		obs_scene_release(liveScene_);
	liveScene_ = nullptr;
	scene_ = nullptr;
	item_ = nullptr;
}

void Input::placeContent(obs_sceneitem_t *item)
{
	if (!item)
		return;
	uint32_t cx, cy;
	canvasSize(cx, cy);

	if (kind_ == Kind::Title) {
		// 타이틀: 원래 크기 그대로, 화면 아래쪽 가운데 (로워서드 위치)
		obs_sceneitem_set_bounds_type(item, OBS_BOUNDS_NONE);
		obs_sceneitem_set_alignment(item, OBS_ALIGN_BOTTOM);
		vec2 pos;
		vec2_set(&pos, float(cx) * 0.5f, float(cy) * 0.9f);
		obs_sceneitem_set_pos(item, &pos);
		return;
	}

	// 나머지: OBS의 "화면에 맞춤"과 같이 비율 유지하며 캔버스 안에 가운데 정렬
	vec2 pos;
	vec2_set(&pos, 0.0f, 0.0f);
	obs_sceneitem_set_pos(item, &pos);
	obs_sceneitem_set_alignment(item, OBS_ALIGN_LEFT | OBS_ALIGN_TOP);
	obs_sceneitem_set_bounds_type(item, OBS_BOUNDS_SCALE_INNER);
	obs_sceneitem_set_bounds_alignment(item, OBS_ALIGN_CENTER);
	vec2 bounds;
	vec2_set(&bounds, float(cx), float(cy));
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
	if (kind != Kind::Browser)
		return engine;
	const std::string url = obs_data_get_string(user, "url");
	std::string id;
	int start = 0;
	if (!obs_data_get_bool(user, "is_local_file") && browser_player::parseYouTube(url, id, start)) {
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

void Input::applyCamera()
{
	if (kind_ != Kind::Camera)
		return;
	OBSDataAutoRelease s = obs_source_get_settings(content_);
	const obs_deinterlace_mode mode = obs_data_get_bool(s, kCameraInterlaced) ? OBS_DEINTERLACE_MODE_YADIF
										  : OBS_DEINTERLACE_MODE_DISABLE;
	if (obs_source_get_deinterlace_mode(content_) != mode) {
		obs_source_set_deinterlace_field_order(content_, OBS_DEINTERLACE_FIELD_ORDER_TOP);
		obs_source_set_deinterlace_mode(content_, mode);
	}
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
	audio_ = o;
	audio_.gainDb = std::clamp(o.gainDb, 0.0f, AudioOptions::kMaxGainDb);
	audio_.delayMs = std::clamp(o.delayMs, 0, AudioOptions::kMaxDelayMs);
	for (int c = 0; c < 2; ++c)
		audio_.channelGain[c] = std::clamp(o.channelGain[c], 0.0f, 1.0f);
	for (float &g : audio_.busGain)
		g = std::clamp(g, 0.0f, 1.0f);
	audio_.headphones = std::clamp(o.headphones, 0.0f, 1.0f);
	if (auto *pre = input_audio::preOf(preFilter_)) {
		pre->channelGain[0].store(audio_.channelGain[0]);
		pre->channelGain[1].store(audio_.channelGain[1]);
		pre->channel.store(int(audio_.channel));
	}
	if (auto *post = input_audio::postOf(postFilter_)) {
		post->gain.store(std::pow(10.0f, audio_.gainDb / 20.0f));
		post->autoGain.store(audio_.autoGain);
	}
	applyVolume();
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

float Input::autoGainDb() const
{
	auto *post = input_audio::postOf(postFilter_);
	return post ? post->agcDb.load(std::memory_order_relaxed) : 0.0f;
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
	if (isSlideshow())
		return true;
	if (kind_ != Kind::Media)
		return false;
	OBSDataAutoRelease s = obs_source_get_settings(content_);
	return obs_data_get_bool(s, "is_local_file");
}

bool Input::isLooping() const
{
	OBSDataAutoRelease s = obs_source_get_settings(content_);
	return canLoop() && obs_data_get_bool(s, isSlideshow() ? "loop" : "looping");
}

void Input::setLooping(bool loop)
{
	if (!canLoop())
		return;
	OBSDataAutoRelease s = obs_data_create();
	obs_data_set_bool(s, isSlideshow() ? "loop" : "looping", loop);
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
	// MASTER로 가는 소리 = 입력 페이더 × 버스 믹서 M × 마스터 (BUS A·B·헤드폰은 AudioMixer 보내기가 따로)
	obs_source_set_volume(content_, fader_ * audio_.busGain[0] * outputGain_);
}

float Input::balance() const
{
	return obs_source_get_balance_value(content_);
}

void Input::setBalance(float balance)
{
	obs_source_set_balance_value(content_, std::clamp(balance, 0.0f, 1.0f));
}

void Input::setOutputGain(float mul)
{
	outputGain_ = mul < 0.0f ? 0.0f : mul;
	applyVolume();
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
