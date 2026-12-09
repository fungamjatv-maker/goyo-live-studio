// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/LiveInput.h"

#include "core/Devices.h"
#include "core/Input.h"

#include <graphics/vec4.h>

#include <atomic>

namespace goyo::core::live {

namespace {

constexpr const char *kFreezeId = "goyo_freeze";

struct Freeze {
	obs_source_t *self = nullptr;
	std::atomic<bool> frozen{false};
	// 아래는 그래픽 스레드 전용
	gs_texrender_t *held = nullptr;
	bool have = false;
	gs_color_space space = GS_CS_SRGB;
	uint32_t cx = 0, cy = 0;
};

// 지금 화면을 텍스처에 담는다 (OBS gpu-delay 필터와 같은 방식)
bool capture(Freeze *f)
{
	obs_source_t *target = obs_filter_get_target(f->self);
	f->cx = target ? obs_source_get_base_width(target) : 0;
	f->cy = target ? obs_source_get_base_height(target) : 0;
	if (!f->cx || !f->cy)
		return false;
	const gs_color_space wanted[] = {GS_CS_SRGB, GS_CS_SRGB_16F, GS_CS_709_EXTENDED};
	f->space = obs_source_get_color_space(target, 3, wanted);
	const gs_color_format format = gs_get_format_from_space(f->space);
	if (f->held && gs_texrender_get_format(f->held) != format) {
		gs_texrender_destroy(f->held);
		f->held = nullptr;
	}
	if (!f->held)
		f->held = gs_texrender_create(format, GS_ZS_NONE);
	gs_texrender_reset(f->held);
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_ZERO);
	const bool ok = gs_texrender_begin_with_color_space(f->held, f->cx, f->cy, f->space);
	if (ok) {
		vec4 clear;
		vec4_zero(&clear);
		gs_clear(GS_CLEAR_COLOR, &clear, 0.0f, 0);
		gs_ortho(0.0f, float(f->cx), 0.0f, float(f->cy), -100.0f, 100.0f);
		obs_source_video_render(target); // 장면은 직접 그리는 소스(CUSTOM_DRAW)
		gs_texrender_end(f->held);
	}
	gs_blend_state_pop();
	return ok;
}

// 어디에도 그려지지 않는 입력도 멈춘 순간의 화면이 남도록, 그리기가 아니라 프레임마다 도는 곳에서 담는다
void tick(void *data, float)
{
	auto *f = static_cast<Freeze *>(data);
	if (!f->frozen.load(std::memory_order_relaxed)) {
		f->have = false;
	} else if (!f->have) {
		obs_enter_graphics();
		f->have = capture(f);
		obs_leave_graphics();
	}
}

void render(void *data, gs_effect_t *)
{
	auto *f = static_cast<Freeze *>(data);
	gs_texture_t *tex = f->have ? gs_texrender_get_texture(f->held) : nullptr;
	if (!tex) {
		obs_source_skip_video_filter(f->self);
		return;
	}
	const char *tech = "Draw";
	const gs_color_space now = gs_get_color_space();
	float multiplier = 1.0f;
	if (f->space == GS_CS_709_EXTENDED && (now == GS_CS_SRGB || now == GS_CS_SRGB_16F))
		tech = "DrawTonemap";
	else if (now == GS_CS_709_SCRGB) {
		tech = "DrawMultiply";
		multiplier = obs_get_video_sdr_white_level() / 80.0f;
	}
	gs_effect_t *effect = obs_get_base_effect(OBS_EFFECT_DEFAULT);
	const bool previous = gs_framebuffer_srgb_enabled();
	gs_enable_framebuffer_srgb(true);
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA); // 담아 둔 화면은 알파가 이미 곱해져 있다
	gs_effect_set_texture_srgb(gs_effect_get_param_by_name(effect, "image"), tex);
	gs_effect_set_float(gs_effect_get_param_by_name(effect, "multiplier"), multiplier);
	while (gs_effect_loop(effect, tech))
		gs_draw_sprite(tex, 0, f->cx, f->cy);
	gs_blend_state_pop();
	gs_enable_framebuffer_srgb(previous);
}

void registerFreeze()
{
	static bool registered = false;
	if (registered)
		return;
	registered = true;
	obs_source_info info = {};
	info.id = kFreezeId;
	info.type = OBS_SOURCE_TYPE_FILTER;
	info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_SRGB;
	info.get_name = [](void *) -> const char * { return "GOYO 화면 멈춤"; };
	info.create = [](obs_data_t *, obs_source_t *self) -> void * {
		auto *f = new Freeze();
		f->self = self;
		return f;
	};
	info.destroy = [](void *data) {
		auto *f = static_cast<Freeze *>(data);
		if (f->held) {
			obs_enter_graphics();
			gs_texrender_destroy(f->held);
			obs_leave_graphics();
		}
		delete f;
	};
	info.video_tick = tick;
	info.video_render = render;
	obs_register_source(&info);
}

} // namespace

obs_source_t *createFreeze()
{
	registerFreeze();
	return obs_source_create_private(kFreezeId, "GOYO 화면 멈춤", nullptr);
}

void setFrozen(obs_source_t *filter, bool frozen)
{
	if (filter)
		static_cast<Freeze *>(obs_obj_get_data(filter))->frozen.store(frozen);
}

bool isFrozen(obs_source_t *filter)
{
	return filter && static_cast<Freeze *>(obs_obj_get_data(filter))->frozen.load();
}

uint64_t frameHash(obs_source_t *source)
{
	constexpr uint32_t cx = 320, cy = 180;
	const uint32_t w = obs_source_get_width(source), h = obs_source_get_height(source);
	if (!w || !h)
		return 0;
	uint64_t hash = 0;
	obs_enter_graphics();
	gs_texrender_t *tr = gs_texrender_create(GS_BGRA, GS_ZS_NONE);
	gs_stagesurf_t *stage = gs_stagesurface_create(cx, cy, GS_BGRA);
	if (gs_texrender_begin(tr, cx, cy)) {
		vec4 clear;
		vec4_zero(&clear);
		gs_clear(GS_CLEAR_COLOR, &clear, 0.0f, 0);
		gs_ortho(0.0f, float(w), 0.0f, float(h), -100.0f, 100.0f);
		obs_source_video_render(source);
		gs_texrender_end(tr);
		gs_stage_texture(stage, gs_texrender_get_texture(tr));
		uint8_t *data = nullptr;
		uint32_t line = 0;
		if (gs_stagesurface_map(stage, &data, &line)) {
			hash = 1469598103934665603ull;
			for (uint32_t y = 0; y < cy; ++y)
				for (uint32_t x = 0; x < cx * 4; ++x)
					hash = (hash ^ data[y * line + x]) * 1099511628211ull;
			gs_stagesurface_unmap(stage);
		}
	}
	gs_stagesurface_destroy(stage);
	gs_texrender_destroy(tr);
	obs_leave_graphics();
	return hash;
}

AudioFeed::AudioFeed(obs_source_t *target, const std::string &deviceId) : target_(target), deviceId_(deviceId)
{
	const bool test = deviceId == kTestAudioId;
	if (!test)
		devices::requestAccess(devices::Capture::Audio);
	OBSDataAutoRelease s = obs_data_create();
	obs_data_set_string(s, "device_id", deviceId.c_str());
	capture_ = obs_source_create_private(
		Input::sourceIdFor(test ? Input::Kind::SyncTest : Input::Kind::Audio), "GOYO 카메라 오디오", s);
	if (!capture_) {
		blog(LOG_WARNING, "[camera] 오디오 장치를 열지 못함: %s", deviceId.c_str());
		return;
	}
	obs_source_add_audio_capture_callback(capture_, &AudioFeed::onAudio, this);
}

AudioFeed::~AudioFeed()
{
	if (capture_)
		obs_source_remove_audio_capture_callback(capture_, &AudioFeed::onAudio, this);
}

// 오디오 스레드. 받은 소리는 이미 엔진 형식(float 평면, 엔진 샘플 레이트)이다
void AudioFeed::onAudio(void *param, obs_source_t *, const audio_data *data, bool)
{
	auto *self = static_cast<AudioFeed *>(param);
	obs_audio_info oai = {};
	if (!data->frames || !obs_get_audio_info(&oai))
		return;
	// 맥 캡처 플러그인은 설정이 바뀔 때마다 "소리 없는 장치"로 되돌린다
	if (!obs_source_audio_active(self->target_))
		obs_source_set_audio_active(self->target_, true);
	obs_source_audio out = {};
	for (int i = 0; i < MAX_AV_PLANES; ++i)
		out.data[i] = data->data[i];
	out.frames = data->frames;
	out.speakers = oai.speakers;
	out.format = AUDIO_FORMAT_FLOAT_PLANAR;
	out.samples_per_sec = oai.samples_per_sec;
	out.timestamp = data->timestamp;
	obs_source_output_audio(self->target_, &out);
}

} // namespace goyo::core::live
