// SPDX-License-Identifier: GPL-2.0-or-later
// 세로 화면 (D-113). 설명은 VerticalCanvas.h
#include "core/VerticalCanvas.h"

#include "core/Input.h"

#include <QUrl>
#include <QUrlQuery>

#include <graphics/graphics.h>
#include <graphics/matrix4.h>
#include <graphics/vec2.h>
#include <graphics/vec4.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>

namespace goyo::core {

namespace {

constexpr const char *kSourceId = "goyo_vertical";
constexpr float W = float(VerticalCanvas::kWidth);
constexpr float H = float(VerticalCanvas::kHeight);
constexpr float kChatMargin = 48.0f;

const char *kEffect = R"(
uniform float4x4 ViewProj;
uniform texture2d image;
uniform float2 texel;
uniform float4 area;
uniform float2 box;
uniform float radius;
uniform float border;
uniform float4 border_colour;
uniform float dim;
uniform float soft;

sampler_state def_sampler {
	Filter   = Linear;
	AddressU = Clamp;
	AddressV = Clamp;
};

struct VertInOut {
	float4 pos : POSITION;
	float2 uv  : TEXCOORD0;
};

VertInOut VSDefault(VertInOut vert_in)
{
	VertInOut vert_out;
	vert_out.pos = mul(float4(vert_in.pos.xyz, 1.0), ViewProj);
	vert_out.uv  = vert_in.uv;
	return vert_out;
}

float box_distance(float2 p, float2 half_box, float r)
{
	float2 q = abs(p) - half_box + float2(r, r);
	return length(max(q, float2(0.0, 0.0))) + min(max(q.x, q.y), 0.0) - r;
}

float4 PSCopy(VertInOut vert_in) : TARGET
{
	return image.Sample(def_sampler, vert_in.uv);
}

float4 PSBlur(VertInOut vert_in) : TARGET
{
	float4 sum = float4(0.0, 0.0, 0.0, 0.0);
	float total = 0.0;
	for (int i = -7; i <= 7; i++) {
		float x = float(i) / 7.0;
		float w = exp(-x * x * 2.5);
		sum += image.Sample(def_sampler, vert_in.uv + texel * float(i)) * w;
		total += w;
	}
	return sum / total;
}

float4 PSCard(VertInOut vert_in) : TARGET
{
	float2 p = (vert_in.uv - float2(0.5, 0.5)) * box;
	float d = box_distance(p, box * 0.5, radius);
	float shape = saturate(0.5 - d);
	float4 c = image.Sample(def_sampler, area.xy + vert_in.uv * (area.zw - area.xy));
	c = float4(c.rgb * dim, c.a);
	float edge = saturate(d + border + 0.5) * step(0.5, border);
	return lerp(c, border_colour, edge) * shape;
}

float4 PSShadow(VertInOut vert_in) : TARGET
{
	float2 p = (vert_in.uv - float2(0.5, 0.5)) * box;
	float d = box_distance(p, box * 0.5 - float2(soft, soft), radius);
	float a = (1.0 - smoothstep(-soft * 0.5, soft, d)) * dim;
	return float4(0.0, 0.0, 0.0, a);
}

float4 PSSolid(VertInOut vert_in) : TARGET
{
	return border_colour;
}

technique Copy   { pass { vertex_shader = VSDefault(vert_in); pixel_shader = PSCopy(vert_in); } }
technique Blur   { pass { vertex_shader = VSDefault(vert_in); pixel_shader = PSBlur(vert_in); } }
technique Card   { pass { vertex_shader = VSDefault(vert_in); pixel_shader = PSCard(vert_in); } }
technique Shadow { pass { vertex_shader = VSDefault(vert_in); pixel_shader = PSShadow(vert_in); } }
technique Solid  { pass { vertex_shader = VSDefault(vert_in); pixel_shader = PSSolid(vert_in); } }
)";

struct Rect {
	float x, y, w, h;
};
struct Area {
	float u0 = 0, v0 = 0, u1 = 1, v1 = 1;
};

// 그림(sw × sh)을 칸(dw × dh)에 꽉 채울 때 쓸 부분 (넘치는 쪽을 자른다). panX · panY: -1 ~ 1
Area coverArea(float sw, float sh, float dw, float dh, float panX = 0, float panY = 0, float zoom = 1)
{
	Area a;
	if (sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0)
		return a;
	float u = 1, v = 1;
	const float src = sw / sh, dst = dw / dh;
	if (dst < src)
		u = dst / src;
	else
		v = src / dst;
	zoom = std::max(zoom, 1.0f);
	u /= zoom;
	v /= zoom;
	const float cx = 0.5f + std::clamp(panX, -1.0f, 1.0f) * (1 - u) / 2;
	const float cy = 0.5f + std::clamp(panY, -1.0f, 1.0f) * (1 - v) / 2;
	a.u0 = cx - u / 2;
	a.u1 = cx + u / 2;
	a.v0 = cy - v / 2;
	a.v1 = cy + v / 2;
	return a;
}

vec4 linearColour(uint32_t rgb, float alpha = 1)
{
	vec4 c;
	vec4_from_rgba_srgb(&c, 0xFF000000u | (rgb >> 16 & 255) | (rgb & 0xFF00) | (rgb & 255) << 16);
	c.x *= alpha;
	c.y *= alpha;
	c.z *= alpha;
	c.w = alpha;
	return c;
}

struct Canvas {
	obs_source_t *self = nullptr;
	std::mutex mutex;
	VerticalLayout layout;
	OBSWeakSource split, chat;

	// 렌더 스레드만
	gs_effect_t *effect = nullptr;
	gs_texrender_t *small1 = nullptr, *small2 = nullptr, *small3 = nullptr, *inputTex = nullptr;

	~Canvas()
	{
		obs_enter_graphics();
		gs_effect_destroy(effect);
		for (gs_texrender_t *t : {small1, small2, small3, inputTex})
			gs_texrender_destroy(t);
		obs_leave_graphics();
	}

	void param(const char *name, float v) { gs_effect_set_float(gs_effect_get_param_by_name(effect, name), v); }
	void param(const char *name, float x, float y)
	{
		vec2 v;
		vec2_set(&v, x, y);
		gs_effect_set_vec2(gs_effect_get_param_by_name(effect, name), &v);
	}
	void param(const char *name, const vec4 &v) { gs_effect_set_vec4(gs_effect_get_param_by_name(effect, name), &v); }

	// 텍스처를 다른 텍스처(w × h)에 그린다 (sRGB)
	bool pass(const char *tech, gs_texture_t *from, gs_texrender_t *&to, uint32_t w, uint32_t h)
	{
		if (!to)
			to = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
		gs_texrender_reset(to);
		const bool previous = gs_framebuffer_srgb_enabled();
		gs_enable_framebuffer_srgb(true);
		gs_blend_state_push();
		gs_blend_function(GS_BLEND_ONE, GS_BLEND_ZERO);
		const bool ok = gs_texrender_begin_with_color_space(to, w, h, GS_CS_SRGB);
		if (ok) {
			gs_ortho(0.0f, float(w), 0.0f, float(h), -100.0f, 100.0f);
			gs_effect_set_texture_srgb(gs_effect_get_param_by_name(effect, "image"), from);
			while (gs_effect_loop(effect, tech))
				gs_draw_sprite(from, 0, w, h);
			gs_texrender_end(to);
		}
		gs_blend_state_pop();
		gs_enable_framebuffer_srgb(previous);
		return ok;
	}

	// 지금 그리는 곳(1080x1920)의 r 자리에 그린다
	void draw(const char *tech, gs_texture_t *tex, const Rect &r)
	{
		if (r.w < 1 || r.h < 1)
			return;
		gs_effect_set_texture_srgb(gs_effect_get_param_by_name(effect, "image"), tex);
		gs_matrix_push();
		gs_matrix_translate3f(r.x, r.y, 0.0f);
		while (gs_effect_loop(effect, tech))
			gs_draw_quadf(tex, 0, r.w, r.h);
		gs_matrix_pop();
	}

	void card(gs_texture_t *tex, const Rect &r, const Area &a, float rad, float bord, uint32_t colour, float dimming = 1)
	{
		param("area", vec4{{{a.u0, a.v0, a.u1, a.v1}}});
		param("box", r.w, r.h);
		param("radius", std::min(rad, std::min(r.w, r.h) / 2));
		param("border", bord);
		param("border_colour", linearColour(colour));
		param("dim", dimming);
		draw("Card", tex, r);
	}

	void solid(const Rect &r, uint32_t colour, float alpha = 1)
	{
		param("border_colour", linearColour(colour, alpha));
		gs_matrix_push();
		gs_matrix_translate3f(r.x, r.y, 0.0f);
		while (gs_effect_loop(effect, "Solid"))
			gs_draw_quadf(nullptr, 0, r.w, r.h);
		gs_matrix_pop();
	}

	void shadow(const Rect &card, float rad, float softness, float strength)
	{
		const Rect r{card.x - softness, card.y - softness + softness * 0.35f, card.w + softness * 2, card.h + softness * 2};
		param("box", r.w, r.h);
		param("radius", std::min(rad, std::min(card.w, card.h) / 2));
		param("soft", softness);
		param("dim", strength);
		gs_matrix_push();
		gs_matrix_translate3f(r.x, r.y, 0.0f);
		while (gs_effect_loop(effect, "Shadow"))
			gs_draw_quadf(nullptr, 0, r.w, r.h);
		gs_matrix_pop();
	}

	// 소스를 제 크기 텍스처에 그린다
	gs_texture_t *renderSource(obs_source_t *src, uint32_t &w, uint32_t &h)
	{
		w = obs_source_get_width(src);
		h = obs_source_get_height(src);
		if (!w || !h)
			return nullptr;
		if (!inputTex)
			inputTex = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
		gs_texrender_reset(inputTex);
		gs_blend_state_push();
		gs_blend_function(GS_BLEND_ONE, GS_BLEND_ZERO);
		gs_texture_t *out = nullptr;
		if (gs_texrender_begin_with_color_space(inputTex, w, h, GS_CS_SRGB)) {
			vec4 clear;
			vec4_zero(&clear);
			gs_clear(GS_CLEAR_COLOR, &clear, 0.0f, 0);
			gs_ortho(0.0f, float(w), 0.0f, float(h), -100.0f, 100.0f);
			obs_source_video_render(src);
			gs_texrender_end(inputTex);
			out = gs_texrender_get_texture(inputTex);
		}
		gs_blend_state_pop();
		return out;
	}

	// 흐린 배경용 작은 그림 (메인 화면을 두 번 줄인 뒤 가로 · 세로로 두 번씩 흐림)
	gs_texture_t *blurred(gs_texture_t *main)
	{
		if (!pass("Copy", main, small1, 480, 270))
			return nullptr;
		if (!pass("Copy", gs_texrender_get_texture(small1), small2, 160, 90))
			return nullptr;
		for (int i = 0; i < 2; ++i) {
			param("texel", 1.4f / 160.0f, 0.0f);
			if (!pass("Blur", gs_texrender_get_texture(small2), small3, 160, 90))
				return nullptr;
			param("texel", 0.0f, 1.4f / 90.0f);
			if (!pass("Blur", gs_texrender_get_texture(small3), small2, 160, 90))
				return nullptr;
		}
		return gs_texrender_get_texture(small2);
	}

	void render()
	{
		gs_texture_t *main = obs_get_main_texture();
		obs_video_info ovi;
		if (!main || !obs_get_video_info(&ovi))
			return;
		if (!effect) {
			char *error = nullptr;
			effect = gs_effect_create(kEffect, "goyo_vertical.effect", &error);
			if (!effect) {
				blog(LOG_ERROR, "[vertical] 셰이더를 만들지 못함: %s", error ? error : "");
				bfree(error);
				return;
			}
		}
		VerticalLayout l;
		OBSSourceAutoRelease split, chat;
		{
			std::lock_guard lock(mutex);
			l = layout;
			split = obs_weak_source_get_source(this->split);
			chat = obs_weak_source_get_source(this->chat);
		}
		const float bw = float(ovi.base_width), bh = float(ovi.base_height);
		const bool previous = gs_framebuffer_srgb_enabled();
		gs_enable_framebuffer_srgb(true);
		gs_blend_state_push();
		gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);

		auto background = [&](const Rect &r) {
			if (gs_texture_t *b = blurred(main))
				card(b, r, coverArea(160, 90, r.w, r.h), 0, 0, 0, 1.0f - std::clamp(l.bgDim, 0.0f, 0.9f));
		};

		if (l.style == "crop") {
			card(main, {0, 0, W, H}, coverArea(bw, bh, W, H, l.panX, l.offsetY, l.zoom), 0, 0, 0);
		} else if (l.style == "split") {
			const float top = std::round(H * std::clamp(l.splitRatio, 0.2f, 0.8f));
			const Rect bottom{0, top, W, H - top};
			uint32_t iw = 0, ih = 0;
			gs_texture_t *in = split ? renderSource(split, iw, ih) : nullptr;
			if (in)
				card(in, bottom, coverArea(float(iw), float(ih), bottom.w, bottom.h), 0, 0, 0);
			else
				background(bottom);
			card(main, {0, 0, W, top}, coverArea(bw, bh, W, top, l.panX, 0, l.zoom), 0, 0, 0);
			solid({0, top - 4, W, 8}, l.accent);
		} else {
			// blur · card: 흐린 배경 위에 가로 화면 전체
			background({0, 0, W, H});
			const bool isCard = l.style == "card";
			const float margin = isCard ? 64.0f : 0.0f;
			const float pw = (W - margin * 2) * std::clamp(l.zoom, 0.3f, 3.0f);
			const float ph = pw * bh / bw;
			const float cy = H / 2 + std::clamp(l.offsetY, -1.0f, 1.0f) * (H / 2 - ph / 2);
			const Rect r{(W - pw) / 2, cy - ph / 2, pw, ph};
			const float rad = isCard ? std::clamp(l.radius, 0.0f, 0.5f) * pw : 0.0f;
			if (isCard)
				shadow(r, rad, 40.0f, 0.65f);
			card(main, r, Area(), rad, isCard && l.border ? 6.0f : 0.0f, l.accent);
		}

		gs_blend_state_pop();
		gs_enable_framebuffer_srgb(previous);

		// 채팅: 브라우저 소스를 제 크기로 (자기 색 공간 처리는 libobs가)
		if (chat && l.chatInput > 0) {
			gs_blend_state_push();
			gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
			gs_matrix_push();
			gs_matrix_translate3f(kChatMargin, std::round(std::clamp(l.chatY, 0.0f, 0.95f) * H), 0.0f);
			const float s = std::clamp(l.chatScale, 0.5f, 2.5f);
			gs_matrix_scale3f(s, s, 1.0f);
			obs_source_video_render(chat);
			gs_matrix_pop();
			gs_blend_state_pop();
		}
	}
};

void registerSource()
{
	static bool registered = false;
	if (registered)
		return;
	registered = true;
	obs_source_info info = {};
	info.id = kSourceId;
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_SRGB | OBS_SOURCE_CAP_DISABLED;
	info.get_name = [](void *) -> const char * { return "GOYO Vertical"; };
	info.create = [](obs_data_t *, obs_source_t *self) -> void * {
		auto *c = new Canvas();
		c->self = self;
		return c;
	};
	info.destroy = [](void *data) { delete static_cast<Canvas *>(data); };
	info.get_width = [](void *) -> uint32_t { return VerticalCanvas::kWidth; };
	info.get_height = [](void *) -> uint32_t { return VerticalCanvas::kHeight; };
	info.video_render = [](void *data, gs_effect_t *) { static_cast<Canvas *>(data)->render(); };
	info.enum_active_sources = [](void *data, obs_source_enum_proc_t cb, void *param) {
		auto *c = static_cast<Canvas *>(data);
		OBSSourceAutoRelease split, chat;
		{
			std::lock_guard lock(c->mutex);
			split = obs_weak_source_get_source(c->split);
			chat = obs_weak_source_get_source(c->chat);
		}
		if (split)
			cb(c->self, split, param);
		if (chat)
			cb(c->self, chat, param);
	};
	info.enum_all_sources = info.enum_active_sources;
	obs_register_source(&info);
}

Canvas *canvasOf(obs_source_t *s)
{
	return s ? static_cast<Canvas *>(obs_obj_get_data(s)) : nullptr;
}

// 렌더 스레드가 쓰는 자식을 바꾼다 (보이는 중이면 새 자식도 보이게)
void setChild(obs_source_t *parent, OBSWeakSource Canvas::*slot, obs_source_t *next)
{
	Canvas *c = canvasOf(parent);
	if (!c)
		return;
	OBSSourceAutoRelease old;
	{
		std::lock_guard lock(c->mutex);
		old = obs_weak_source_get_source(c->*slot);
		if (old.Get() == next)
			return;
		c->*slot = next ? OBSGetWeakRef(next) : OBSWeakSource();
	}
	if (old)
		obs_source_remove_active_child(parent, old);
	if (next)
		obs_source_add_active_child(parent, next);
}

} // namespace

VerticalLayout VerticalLayout::preset(const std::string &style)
{
	VerticalLayout l;
	l.style = style;
	if (style == "card") {
		l.offsetY = -0.55f;
		l.chatY = 0.50f;
		l.chatH = 0.34f;
	} else if (style == "blur") {
		l.offsetY = -0.25f;
		l.chatY = 0.60f;
		l.chatH = 0.28f;
	} else if (style == "crop") {
		l.chatY = 0.56f;
		l.chatH = 0.26f;
	} else if (style == "split") {
		l.chatY = 0.56f;
		l.chatH = 0.24f;
	}
	return l;
}

VerticalCanvas::VerticalCanvas(std::function<Input *(int)> inputByNumber) : inputByNumber_(std::move(inputByNumber))
{
	registerSource();
	source_ = obs_source_create_private(kSourceId, "goyo_vertical", nullptr);
	if (Canvas *c = canvasOf(source_)) {
		std::lock_guard lock(c->mutex);
		c->layout = layout_;
	}
}

VerticalCanvas::~VerticalCanvas()
{
	if (showing_ && source_)
		obs_source_dec_showing(source_);
	setChild(source_, &Canvas::split, nullptr);
	setChild(source_, &Canvas::chat, nullptr);
	chat_ = nullptr;
	source_ = nullptr;
}

void VerticalCanvas::setEnabled(bool on)
{
	enabled_ = on;
	// 켜 두면 늘 "보이는 중": 채팅 페이지 · 아래 입력이 미리보기에서도 움직인다
	if (on != showing_ && source_) {
		showing_ = on;
		if (on)
			obs_source_inc_showing(source_);
		else
			obs_source_dec_showing(source_);
	}
	refresh();
}

void VerticalCanvas::setLayout(const VerticalLayout &layout)
{
	layout_ = layout;
	if (Canvas *c = canvasOf(source_)) {
		std::lock_guard lock(c->mutex);
		c->layout = layout_;
	}
	refresh();
}

void VerticalCanvas::rebuildChat(Input *in)
{
	if (!in || !in->content() || in->kind() != Input::Kind::Browser) {
		if (chat_) {
			setChild(source_, &Canvas::chat, nullptr);
			chat_ = nullptr;
		}
		chatKey_.clear();
		chatUrl_.clear();
		return;
	}
	OBSDataAutoRelease from = obs_source_get_settings(in->content());
	// 페이지를 작게 그려 키운다 (글자 크기 배율)
	const float scale = std::clamp(layout_.chatScale, 0.5f, 2.5f);
	const int w = int(std::lround((W - kChatMargin * 2) / scale));
	const int h = std::max(80, int(std::lround(std::clamp(layout_.chatH, 0.05f, 0.9f) * H / scale)));
	const std::string key = std::string(obs_data_get_string(from, "url")) + "|" + obs_data_get_string(from, "css") + "|" +
				std::to_string(w) + "x" + std::to_string(h);
	if (chat_ && key == chatKey_)
		return;
	OBSDataAutoRelease s = obs_data_create();
	obs_data_apply(s, from);
	obs_data_set_int(s, "width", w);
	obs_data_set_int(s, "height", h);
	// 우리 채팅 페이지: 가로 화면에서 정한 자리(x · y · w · h) 대신 세로 채팅 칸 전체를 쓴다
	QUrl page(QString::fromUtf8(obs_data_get_string(from, "url")));
	if (page.host() == QLatin1String("absolute")) {
		QUrlQuery q(page.query());
		for (const char *k : {"x", "y", "w", "h"})
			q.removeAllQueryItems(QString::fromLatin1(k));
		q.addQueryItem(QStringLiteral("x"), QStringLiteral("0"));
		q.addQueryItem(QStringLiteral("y"), QStringLiteral("0"));
		q.addQueryItem(QStringLiteral("w"), QStringLiteral("100"));
		q.addQueryItem(QStringLiteral("h"), QStringLiteral("100"));
		page.setQuery(q);
		obs_data_set_string(s, "url", page.toString(QUrl::FullyEncoded).toUtf8().constData());
	}
	if (chat_ && std::string(obs_data_get_string(from, "url")) + "|" + obs_data_get_string(from, "css") ==
			     chatKey_.substr(0, chatKey_.rfind('|'))) {
		obs_source_update(chat_, s); // 크기만 바뀜
	} else {
		OBSSourceAutoRelease next = obs_source_create_private(obs_source_get_id(in->content()), "goyo_vertical_chat", s);
		setChild(source_, &Canvas::chat, next);
		chat_ = next.Get();
		blog(LOG_INFO, "[vertical] 세로 채팅 %dx%d: %s", w, h, obs_data_get_string(s, "url"));
	}
	chatKey_ = key;
	chatUrl_ = in->userUrl();
}

void VerticalCanvas::refresh()
{
	if (!source_)
		return;
	Input *split = layout_.style == "split" && layout_.splitInput > 0 && inputByNumber_ ? inputByNumber_(layout_.splitInput) : nullptr;
	obs_source_t *splitSrc = split && split->hasVideo() ? split->source() : nullptr;
	if (splitSrc != splitSrc_.Get()) {
		splitSrc_ = splitSrc;
		setChild(source_, &Canvas::split, splitSrc);
	}
	Input *chat = layout_.chatInput > 0 && inputByNumber_ ? inputByNumber_(layout_.chatInput) : nullptr;
	rebuildChat(chat);
}

obs_source_t *VerticalCanvas::chatSource(std::string &userUrl) const
{
	userUrl = chatUrl_;
	return layout_.chatInput > 0 ? chat_.Get() : nullptr;
}

void VerticalCanvas::save(obs_data_t *d) const
{
	const VerticalLayout &l = layout_;
	obs_data_set_bool(d, "enabled", enabled_);
	obs_data_set_string(d, "style", l.style.c_str());
	obs_data_set_double(d, "zoom", l.zoom);
	obs_data_set_double(d, "offset_y", l.offsetY);
	obs_data_set_double(d, "pan_x", l.panX);
	obs_data_set_int(d, "split_input", l.splitInput);
	obs_data_set_double(d, "split_ratio", l.splitRatio);
	obs_data_set_int(d, "chat_input", l.chatInput);
	obs_data_set_double(d, "chat_y", l.chatY);
	obs_data_set_double(d, "chat_h", l.chatH);
	obs_data_set_double(d, "chat_scale", l.chatScale);
	obs_data_set_double(d, "bg_dim", l.bgDim);
	obs_data_set_int(d, "accent", l.accent);
	obs_data_set_bool(d, "border", l.border);
	obs_data_set_double(d, "radius", l.radius);
}

void VerticalCanvas::load(obs_data_t *d)
{
	VerticalLayout l;
	if (d) {
		// 빠진 값은 그 꾸밈의 기본값으로
		obs_data_set_default_string(d, "style", l.style.c_str());
		l = VerticalLayout::preset(obs_data_get_string(d, "style"));
		obs_data_set_default_double(d, "zoom", l.zoom);
		obs_data_set_default_double(d, "offset_y", l.offsetY);
		obs_data_set_default_double(d, "split_ratio", l.splitRatio);
		obs_data_set_default_double(d, "chat_y", l.chatY);
		obs_data_set_default_double(d, "chat_h", l.chatH);
		obs_data_set_default_double(d, "chat_scale", l.chatScale);
		obs_data_set_default_double(d, "bg_dim", l.bgDim);
		obs_data_set_default_int(d, "accent", l.accent);
		obs_data_set_default_bool(d, "border", l.border);
		obs_data_set_default_double(d, "radius", l.radius);
		l.style = obs_data_get_string(d, "style");
		l.zoom = float(obs_data_get_double(d, "zoom"));
		l.offsetY = float(obs_data_get_double(d, "offset_y"));
		l.panX = float(obs_data_get_double(d, "pan_x"));
		l.splitInput = int(obs_data_get_int(d, "split_input"));
		l.splitRatio = float(obs_data_get_double(d, "split_ratio"));
		l.chatInput = int(obs_data_get_int(d, "chat_input"));
		l.chatY = float(obs_data_get_double(d, "chat_y"));
		l.chatH = float(obs_data_get_double(d, "chat_h"));
		l.chatScale = float(obs_data_get_double(d, "chat_scale"));
		l.bgDim = float(obs_data_get_double(d, "bg_dim"));
		l.accent = uint32_t(obs_data_get_int(d, "accent"));
		l.border = obs_data_get_bool(d, "border");
		l.radius = float(obs_data_get_double(d, "radius"));
	}
	setLayout(l);
	setEnabled(d && obs_data_get_bool(d, "enabled"));
}

} // namespace goyo::core
