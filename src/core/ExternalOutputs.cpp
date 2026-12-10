// SPDX-License-Identifier: GPL-2.0-or-later
// DeckLink 출력의 영상 공급은 obs-studio/plugins/decklink-output-ui/decklink-ui-main.cpp
// (output_start / output_stop / decklink_ui_render / decklink_ui_tick)의 프로그램 출력 경로와 같다.
#include "core/ExternalOutputs.h"
#include "core/BusAudio.h"
#include "core/Input.h"
#include "core/NdiOutput.h"
#include "core/ObsCore.h"

#include <obs.hpp>
#include <media-io/video-frame.h>
#include <media-io/video-io.h>
#include <util/platform.h>

#include <array>
#include <cstring>
#include <mutex>

namespace goyo::core {

namespace {

constexpr const char *kDeckLinkOutputId = "decklink_output";
// decklink 플러그인 const.h 의 설정 키
constexpr const char *kDeviceHash = "device_hash";
constexpr const char *kDeviceName = "device_name";
constexpr const char *kModeId = "mode_id";
constexpr const char *kModeName = "mode_name";
constexpr const char *kKeyer = "keyer";

constexpr size_t kStageCount = 3; // decklink-ui-main.cpp STAGE_BUFFER_COUNT

const char *keyerText(int value)
{
	switch (value) {
	case 1:
		return "External Key";
	case 2:
		return "Internal Key";
	default:
		return "Off";
	}
}

// 내보낼 소스: 입력 하나, 클린(출력 채널 0 = 오버레이 없는 프로그램, D-118), 또는 없음(본 출력)
OBSSource sourceOf(const ExternalOutputs::From &from)
{
	if (from.onInput)
		return from.input ? OBSSource(from.input->source()) : OBSSource();
	if (from.clean) {
		OBSSourceAutoRelease program = obs_get_output_source(0);
		return OBSSource(program.Get());
	}
	return OBSSource();
}

// 본 출력 텍스처 대신 소스를 따로 그리는지
bool ownPicture(const ExternalOutputs::From &from)
{
	return from.onInput || from.clean;
}

} // namespace

// ---- DeckLink 출력 하나 (decklink-ui-main.cpp 의 decklink_ui_output 과 같은 구성) ----
struct ExternalOutputs::DeckLink {
	ExternalOutputs *owner = nullptr;
	int index = 0; // 0 = DeckLink 1, 1 = DeckLink 2
	OBSOutputAutoRelease output;
	OBSSignal sigStop;

	video_t *videoQueue = nullptr;
	gs_texrender_t *texrender = nullptr;
	gs_texrender_t *inputRender = nullptr; // 본 출력 대신 입력 하나를 내보낼 때 (texrender_premultiplied)
	std::mutex fromMutex;
	bool onInput = false; // fromMutex
	OBSSource source;     // fromMutex
	std::array<gs_stagesurf_t *, kStageCount> stages{};
	std::array<bool, kStageCount> written{};
	size_t stageIndex = 0;
	obs_video_info ovi = {};
	uint32_t width = 0, height = 0;
	bool running = false;

	~DeckLink() { stop(); }

	void setFrom(const From &from)
	{
		OBSSource next = sourceOf(from), old;
		std::lock_guard lock(fromMutex);
		old = source; // 잠금을 푼 뒤에 놓는다
		onInput = ownPicture(from);
		source = next;
	}

	bool start(obs_data_t *settings, std::string &error)
	{
		output = obs_output_create(kDeckLinkOutputId, index ? "goyo_decklink_output_2" : "goyo_decklink_output", settings, nullptr);
		if (!output) {
			error = "Unable to create the DeckLink output";
			return false;
		}
		// 장치 모드 크기는 플러그인이 정한다 (모드를 못 찾으면 nullptr)
		const video_scale_info *conversion = obs_output_get_video_conversion(output);
		if (!conversion) {
			error = "The selected DeckLink device or mode is not available";
			output = nullptr;
			return false;
		}
		width = conversion->width;
		height = conversion->height;

		sigStop.Connect(obs_output_get_signal_handler(output), "stop", &DeckLink::onStop, this);

		obs_add_tick_callback(&DeckLink::tick, this);
		obs_get_video_info(&ovi);

		obs_enter_graphics();
		texrender = gs_texrender_create(GS_BGRA, GS_ZS_NONE);
		inputRender = gs_texrender_create(GS_BGRA, GS_ZS_NONE);
		for (auto &s : stages)
			s = gs_stagesurface_create(width, height, GS_BGRA);
		obs_leave_graphics();
		written.fill(false);
		stageIndex = 0;

		video_output_info vi = {};
		vi.format = VIDEO_FORMAT_BGRA;
		vi.width = width;
		vi.height = height;
		vi.fps_den = ovi.fps_den;
		vi.fps_num = ovi.fps_num;
		vi.cache_size = 16;
		vi.colorspace = VIDEO_CS_DEFAULT;
		vi.range = VIDEO_RANGE_FULL;
		vi.name = index ? "goyo_decklink_output_2" : "goyo_decklink_output";
		video_output_open(&videoQueue, &vi);

		running = true;
		obs_add_main_rendered_callback(&DeckLink::render, this);

		obs_output_set_media(output, videoQueue, BusAudio::audio());
		if (!obs_output_start(output)) {
			const char *last = obs_output_get_last_error(output);
			error = last && *last ? last : "Unable to start the DeckLink output";
			stop();
			return false;
		}
		blog(LOG_INFO, "[external] DeckLink %d 출력 시작 %ux%u", index + 1, width, height);
		return true;
	}

	void stop()
	{
		if (!output && !videoQueue)
			return;
		// decklink-ui-main.cpp output_stop() 과 같은 순서
		obs_remove_main_rendered_callback(&DeckLink::render, this);
		running = false;
		sigStop.Disconnect();
		if (output) {
			obs_output_stop(output);
			output = nullptr;
		}
		obs_enter_graphics();
		for (auto &s : stages) {
			gs_stagesurface_destroy(s);
			s = nullptr;
		}
		gs_texrender_destroy(texrender);
		texrender = nullptr;
		gs_texrender_destroy(inputRender);
		inputRender = nullptr;
		obs_leave_graphics();
		if (videoQueue) {
			video_output_close(videoQueue);
			videoQueue = nullptr;
		}
		obs_remove_tick_callback(&DeckLink::tick, this);
		blog(LOG_INFO, "[external] DeckLink %d 출력 멈춤", index + 1);
	}

	// 그래픽 스레드
	static void tick(void *p, float)
	{
		auto *self = static_cast<DeckLink *>(p);
		if (self->texrender)
			gs_texrender_reset(self->texrender);
		if (self->inputRender)
			gs_texrender_reset(self->inputRender);
	}

	// 입력 하나를 캔버스 크기로 (decklink-ui-main.cpp의 프리뷰 출력과 같다). 입력이 없으면 검은 화면
	gs_texture_t *drawInput(obs_source_t *input)
	{
		if (!gs_texrender_begin(inputRender, ovi.base_width, ovi.base_height))
			return nullptr;
		vec4 background;
		vec4_zero(&background);
		gs_clear(GS_CLEAR_COLOR, &background, 0.0f, 0);
		gs_ortho(0.0f, float(ovi.base_width), 0.0f, float(ovi.base_height), -100.0f, 100.0f);
		gs_blend_state_push();
		gs_blend_function(GS_BLEND_ONE, GS_BLEND_ZERO);
		if (input)
			obs_source_video_render(input);
		gs_blend_state_pop();
		gs_texrender_end(inputRender);
		return gs_texrender_get_texture(inputRender);
	}

	// 그래픽 스레드: 메인 텍스처(프로그램 화면)를 모드 크기로 그려 스테이지 표면으로 읽는다
	static void render(void *p)
	{
		auto *self = static_cast<DeckLink *>(p);
		if (!self->running)
			return;
		OBSSource input;
		bool fromInput;
		{
			std::lock_guard lock(self->fromMutex);
			input = self->source;
			fromInput = self->onInput;
		}
		gs_texture_t *tex = fromInput ? self->drawInput(input) : obs_get_main_texture();
		if (!tex)
			return;

		const video_scale_info *conversion = obs_output_get_video_conversion(self->output);
		if (!conversion)
			return;
		const uint32_t cx = conversion->width;
		const uint32_t cy = conversion->height;
		if (!gs_texrender_begin(self->texrender, cx, cy))
			return;

		const bool previous = gs_framebuffer_srgb_enabled();
		const bool sourceHdr = self->ovi.colorspace == VIDEO_CS_2100_PQ || self->ovi.colorspace == VIDEO_CS_2100_HLG;
		const bool targetHdr = sourceHdr && conversion->colorspace == VIDEO_CS_2100_PQ;
		gs_enable_framebuffer_srgb(!targetHdr);
		gs_enable_blending(false);

		gs_effect_t *effect = obs_get_base_effect(OBS_EFFECT_DEFAULT);
		gs_effect_set_texture_srgb(gs_effect_get_param_by_name(effect, "image"), tex);
		const char *tech = targetHdr ? "DrawAlphaDivideR10L" : (sourceHdr ? "DrawAlphaDivideTonemap" : "DrawAlphaDivide");
		while (gs_effect_loop(effect, tech)) {
			gs_effect_set_float(gs_effect_get_param_by_name(effect, "multiplier"),
					    obs_get_video_sdr_white_level() / 10000.f);
			gs_draw_sprite(tex, 0, 0, 0);
		}

		gs_enable_blending(true);
		gs_enable_framebuffer_srgb(previous);
		gs_texrender_end(self->texrender);

		const size_t writeIndex = self->stageIndex;
		gs_stage_texture(self->stages[writeIndex], gs_texrender_get_texture(self->texrender));
		self->written[writeIndex] = true;

		// 2프레임 전에 읽기 요청한 표면을 꺼낸다 (GPU 대기 없이)
		const size_t readIndex = (writeIndex + 1) % kStageCount;
		if (self->written[readIndex]) {
			video_frame frame;
			if (video_output_lock_frame(self->videoQueue, &frame, 1, os_gettime_ns())) {
				uint8_t *data = nullptr;
				uint32_t linesize = 0;
				if (gs_stagesurface_map(self->stages[readIndex], &data, &linesize)) {
					const uint32_t dstLine = frame.linesize[0];
					for (uint32_t y = 0; y < cy; ++y)
						std::memcpy(frame.data[0] + size_t(dstLine) * y, data + size_t(linesize) * y, dstLine);
					gs_stagesurface_unmap(self->stages[readIndex]);
				}
				video_output_unlock_frame(self->videoQueue);
			}
		}
		self->stageIndex = readIndex;
	}

	// 시그널 스레드: 장치가 빠지는 등으로 출력이 멈춤
	static void onStop(void *p, calldata_t *cd)
	{
		auto *self = static_cast<DeckLink *>(p);
		ExternalOutputs *o = self->owner;
		const long long code = calldata_int(cd, "code");
		const int index = self->index;
		std::weak_ptr<bool> alive = o->alive_;
		o->post_([o, alive, code, index]() {
			if (alive.expired() || !o->deckLinkActive_)
				return;
			blog(LOG_WARNING, "[external] DeckLink %d 출력이 멈춤 (code %lld)", index + 1, code);
			(index ? o->deckLink2_ : o->deckLink_).reset();
			o->deckLinkActive_ = o->deckLink_ || o->deckLink2_;
			o->deckLinkError_ = code == OBS_OUTPUT_SUCCESS ? "" : "The DeckLink output stopped";
			o->notify();
		});
	}
};

// ---- NDI 출력 (core/NdiOutput 의 goyo_ndi_output) ----
struct ExternalOutputs::Ndi {
	ExternalOutputs *owner = nullptr;
	OBSOutputAutoRelease output;
	OBSSignal sigStop;
	obs_view_t *view = nullptr; // 본 출력 대신 입력 하나를 내보낼 때

	~Ndi()
	{
		sigStop.Disconnect();
		if (output)
			obs_output_stop(output);
		// 개별 녹화와 같은 순서: 출력을 놓은 뒤 뷰를 뺀다 (영상 믹스는 그래픽 스레드가 나중에 해제)
		output = nullptr;
		if (view) {
			obs_view_remove(view);
			obs_view_set_source(view, 0, nullptr);
			obs_view_destroy(view);
		}
	}

	bool onInput() const { return view != nullptr; }
	void setSource(obs_source_t *source)
	{
		if (view)
			obs_view_set_source(view, 0, source);
	}

	bool start(const std::string &name, const From &from, std::string &error)
	{
		video_t *video = obs_get_video();
		if (ownPicture(from)) {
			obs_video_info ovi;
			view = obs_view_create();
			setSource(sourceOf(from));
			video = obs_get_video_info(&ovi) ? obs_view_add2(view, &ovi) : nullptr;
			if (!video) {
				error = "Unable to create the NDI picture";
				return false;
			}
		}
		OBSDataAutoRelease settings = obs_data_create();
		obs_data_set_string(settings, "ndi_name", name.c_str());
		obs_data_set_bool(settings, "interlaced", VideoSettings::current().interlaced);
		output = obs_output_create(ndi::kOutputId, "goyo_ndi", settings, nullptr);
		if (!output) {
			error = "Unable to create the NDI output";
			return false;
		}
		obs_output_set_media(output, video, BusAudio::audio());
		sigStop.Connect(obs_output_get_signal_handler(output), "stop", &Ndi::onStop, this);
		if (!obs_output_start(output)) {
			const char *last = obs_output_get_last_error(output);
			error = last && *last ? last : "Unable to start the NDI output";
			sigStop.Disconnect();
			output = nullptr;
			return false;
		}
		return true;
	}

	static void onStop(void *p, calldata_t *cd)
	{
		auto *self = static_cast<Ndi *>(p);
		ExternalOutputs *o = self->owner;
		const long long code = calldata_int(cd, "code");
		std::weak_ptr<bool> alive = o->alive_;
		o->post_([o, alive, code]() {
			if (alive.expired() || !o->ndiActive_)
				return;
			blog(LOG_WARNING, "[external] NDI 출력이 멈춤 (code %lld)", code);
			o->ndi_.reset();
			o->ndiActive_ = false;
			o->ndiError_ = code == OBS_OUTPUT_SUCCESS ? "" : "The NDI output stopped";
			o->notify();
		});
	}
};

bool ExternalOutputs::ndiAvailable(std::string *error)
{
	std::string e;
	const bool ok = ndi::loadRuntime(e);
	if (error)
		*error = e;
	return ok;
}

bool ExternalOutputs::startNdi(std::string &error)
{
	if (ndiActive_)
		return true;
	if (!ndi::loadRuntime(error)) {
		ndiError_ = error;
		notify();
		return false;
	}
	const std::string name = settings_.ndiName.empty() ? std::string("GOYO LIVE STUDIO") : settings_.ndiName;
	auto n = std::make_unique<Ndi>();
	n->owner = this;
	if (!n->start(name, settings_.ndiFrom, error)) {
		ndiError_ = error;
		blog(LOG_WARNING, "[external] NDI 시작 실패: %s", error.c_str());
		notify();
		return false;
	}
	ndi_ = std::move(n);
	ndiActive_ = true;
	ndiError_.clear();
	notify();
	return true;
}

void ExternalOutputs::stopNdi()
{
	if (!ndi_)
		return;
	ndi_.reset();
	ndiActive_ = false;
	notify();
}

ExternalOutputs::ExternalOutputs(MainThreadPoster post) : post_(std::move(post)), alive_(std::make_shared<bool>(true)) {}

ExternalOutputs::~ExternalOutputs()
{
	alive_.reset();
	deckLink_.reset();
	deckLink2_.reset();
	ndi_.reset();
}

void ExternalOutputs::setSettings(const Settings &settings)
{
	settings_ = settings;
	if (deckLink_)
		deckLink_->setFrom(settings_.deckLinkFrom);
	if (deckLink2_)
		deckLink2_->setFrom(settings_.deckLink2.from);
	if (ndi_ && ndi_->onInput() == ownPicture(settings_.ndiFrom)) {
		ndi_->setSource(sourceOf(settings_.ndiFrom));
	} else if (ndi_) {
		// 본 출력 ↔ 입력은 영상 줄기가 달라 다시 연결한다 (다른 프로젝트를 열 때)
		std::string error;
		stopNdi();
		startNdi(error);
	}
	notify();
}

void ExternalOutputs::forgetInput(const core::Input *input)
{
	Settings s = settings_;
	for (core::Input **p : {&s.fullscreenInput, &s.deckLinkFrom.input, &s.deckLink2.from.input, &s.ndiFrom.input})
		if (!input || *p == input)
			*p = nullptr;
	if (s.fullscreenInput != settings_.fullscreenInput || !(s.deckLinkFrom == settings_.deckLinkFrom) ||
	    !(s.deckLink2 == settings_.deckLink2) || !(s.ndiFrom == settings_.ndiFrom))
		setSettings(s);
}

bool ExternalOutputs::deckLinkAvailable()
{
	const char *id = nullptr;
	for (size_t i = 0; obs_enum_output_types(i, &id); ++i)
		if (std::strcmp(id, kDeckLinkOutputId) == 0)
			return true;
	return false;
}

std::vector<ExternalOutputs::DeckLinkDevice> ExternalOutputs::deckLinkDevices()
{
	std::vector<DeckLinkDevice> result;
	if (!deckLinkAvailable())
		return result;
	obs_properties_t *props = obs_get_output_properties(kDeckLinkOutputId);
	if (!props)
		return result;
	obs_property_t *deviceList = obs_properties_get(props, kDeviceHash);
	const size_t count = deviceList ? obs_property_list_item_count(deviceList) : 0;
	for (size_t i = 0; i < count; ++i) {
		DeckLinkDevice device;
		device.hash = obs_property_list_item_string(deviceList, i);
		device.name = obs_property_list_item_name(deviceList, i);
		result.push_back(device);
	}
	// 장치마다 모드·키어 목록: 플러그인의 장치 변경 콜백이 채운다
	for (DeckLinkDevice &device : result) {
		OBSDataAutoRelease settings = obs_data_create();
		obs_data_set_string(settings, kDeviceHash, device.hash.c_str());
		obs_data_set_string(settings, kDeviceName, device.name.c_str());
		obs_property_modified(deviceList, settings);
		obs_property_t *modes = obs_properties_get(props, kModeId);
		for (size_t m = 0; modes && m < obs_property_list_item_count(modes); ++m)
			device.modes.push_back({obs_property_list_item_int(modes, m), obs_property_list_item_name(modes, m)});
		obs_property_t *keyers = obs_properties_get(props, kKeyer);
		for (size_t k = 0; keyers && k < obs_property_list_item_count(keyers); ++k) {
			const int value = int(obs_property_list_item_int(keyers, k));
			device.keyers.emplace_back(value, keyerText(value));
		}
	}
	obs_properties_destroy(props);
	return result;
}

ExternalOutputs::DeckLinkSlot ExternalOutputs::slot(int index) const
{
	if (index == 1)
		return settings_.deckLink2;
	DeckLinkSlot s;
	s.enabled = settings_.deckLinkEnabled;
	s.from = settings_.deckLinkFrom;
	s.deviceHash = settings_.deviceHash;
	s.deviceName = settings_.deviceName;
	s.modeId = settings_.modeId;
	s.modeName = settings_.modeName;
	s.keyer = settings_.keyer;
	return s;
}

bool ExternalOutputs::startDeckLinkSlot(int index, std::string &error)
{
	std::unique_ptr<DeckLink> &target = index ? deckLink2_ : deckLink_;
	if (target)
		return true;
	const DeckLinkSlot s = slot(index);
	if (s.deviceHash.empty() || s.modeId < 0) {
		error = index ? "Select a device and mode for DeckLink 2 in Settings - External Output"
			      : "Select a DeckLink device and mode in Settings - External Output";
		return false;
	}
	// 같은 장치를 두 출력이 함께 쓸 수 없다
	const DeckLinkSlot other = slot(1 - index);
	if ((index ? deckLink_ : deckLink2_) && other.deviceHash == s.deviceHash) {
		error = "DeckLink 1 and DeckLink 2 must use different devices (connectors)";
		return false;
	}
	OBSDataAutoRelease settings = obs_data_create();
	obs_data_set_string(settings, kDeviceHash, s.deviceHash.c_str());
	obs_data_set_string(settings, kDeviceName, s.deviceName.c_str());
	obs_data_set_int(settings, kModeId, s.modeId);
	obs_data_set_string(settings, kModeName, s.modeName.c_str());
	obs_data_set_int(settings, kKeyer, s.keyer);

	auto dl = std::make_unique<DeckLink>();
	dl->owner = this;
	dl->index = index;
	dl->setFrom(s.from);
	if (!dl->start(settings, error)) {
		blog(LOG_WARNING, "[external] DeckLink %d 시작 실패: %s", index + 1, error.c_str());
		return false;
	}
	target = std::move(dl);
	return true;
}

bool ExternalOutputs::startDeckLink(std::string &error)
{
	if (!deckLinkAvailable()) {
		error = "The DeckLink driver (Blackmagic Desktop Video) is not installed";
		return false;
	}
	// 1은 켜 두었거나 2를 안 쓸 때 (예전처럼 메뉴에서 직접 켤 수 있게), 2는 켜 두었을 때만
	std::string e1, e2;
	const bool want1 = settings_.deckLinkEnabled || !settings_.deckLink2.enabled;
	const bool ok1 = want1 && startDeckLinkSlot(0, e1);
	const bool ok2 = settings_.deckLink2.enabled ? startDeckLinkSlot(1, e2) : false;
	error.clear();
	if (!e1.empty())
		error = settings_.deckLink2.enabled ? "DeckLink 1: " + e1 : e1;
	if (!e2.empty())
		error += (error.empty() ? "" : "\n") + std::string("DeckLink 2: ") + e2;
	deckLinkActive_ = deckLink_ || deckLink2_;
	deckLinkError_ = error;
	notify();
	return ok1 || ok2;
}

void ExternalOutputs::stopDeckLink()
{
	if (!deckLink_ && !deckLink2_)
		return;
	deckLink_.reset();
	deckLink2_.reset();
	deckLinkActive_ = false;
	notify();
}

void ExternalOutputs::notify()
{
	if (onStateChanged)
		onStateChanged();
}

} // namespace goyo::core
