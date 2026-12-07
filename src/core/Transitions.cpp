// SPDX-License-Identifier: GPL-2.0-or-later
// 전환 소스의 뼈대는 OBS의 plugins/obs-transitions/transition-fade.c와 같다 (소리는 서로 섞으며 바꿈)
#include "core/Transitions.h"

#include <graphics/vec4.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>

namespace goyo::core::transitions {

namespace {

constexpr const char *kId = "goyo_transition";

constexpr const char *kLabels[] = {
	"Cut", "Fade", "Merge", "Wipe", "Zoom", "Slide", "Fly", "CrossZoom", "FlyRotate", "Cube", "CubeZoom",
	"VerticalWipe", "VerticalSlide", "WipeReverse", "SlideReverse", "VerticalWipeReverse", "VerticalSlideReverse",
	"BarnDoor", "RollerDoor", "AlphaFade", "Stinger 1", "Stinger 2", "Stinger 3", "Stinger 4", "Stinger 5",
	"Stinger 6", "Stinger 7", "Stinger 8"};

// a = 지금 화면, b = 새 화면. 빈 화면은 투명 (has_a · has_b = 0)
const char *kShader = R"(
uniform float4x4 ViewProj;
uniform texture2d tex_a;
uniform texture2d tex_b;
uniform float has_a;
uniform float has_b;
uniform float t;
uniform float aspect;
uniform float flip;
uniform float opacity;
uniform float4 crop;
uniform float2 box;
uniform float4 border_colour;
uniform float border;
uniform float radius;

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

float inside(float2 p)
{
	return step(0.0, p.x) * step(p.x, 1.0) * step(0.0, p.y) * step(p.y, 1.0);
}
float4 pick_a(float2 p)
{
	return tex_a.Sample(def_sampler, p) * inside(p) * has_a;
}
float4 pick_b(float2 p)
{
	return tex_b.Sample(def_sampler, p) * inside(p) * has_b;
}
float4 over(float4 top, float4 bottom)
{
	return top + bottom * (1.0 - top.a);
}
float3 to_srgb(float3 c)
{
	c = max(c, float3(0.0, 0.0, 0.0));
	float3 hi = 1.055 * pow(max(c, float3(0.0031308, 0.0031308, 0.0031308)), float3(0.4166667, 0.4166667, 0.4166667)) - 0.055;
	return lerp(c * 12.92, hi, step(float3(0.0031308, 0.0031308, 0.0031308), c));
}
float3 to_linear(float3 c)
{
	c = max(c, float3(0.0, 0.0, 0.0));
	float3 hi = pow((c + 0.055) / 1.055, float3(2.4, 2.4, 2.4));
	return lerp(c / 12.92, hi, step(float3(0.04045, 0.04045, 0.04045), c));
}
float4 mix_gamma(float4 a, float4 b, float k)
{
	return float4(to_linear(lerp(to_srgb(a.rgb), to_srgb(b.rgb), k)), lerp(a.a, b.a, k));
}

float4 PSFade(VertInOut v) : TARGET
{
	float4 a = pick_a(v.uv);
	float4 b = pick_b(v.uv);
	if (has_a < 0.5)
		return b * t;
	return mix_gamma(a, b, t);
}
float4 PSAlphaFade(VertInOut v) : TARGET
{
	return lerp(pick_a(v.uv), pick_b(v.uv), t);
}
float axis(float2 uv, float vertical)
{
	float p = lerp(uv.x, uv.y, vertical);
	return lerp(p, 1.0 - p, flip);
}
float4 PSWipe(VertInOut v) : TARGET
{
	float k = step(axis(v.uv, 0.0), t);
	return lerp(pick_a(v.uv), pick_b(v.uv), k);
}
float4 PSWipeV(VertInOut v) : TARGET
{
	float k = step(axis(v.uv, 1.0), t);
	return lerp(pick_a(v.uv), pick_b(v.uv), k);
}
float4 PSSlide(VertInOut v) : TARGET
{
	float d = lerp(1.0, -1.0, flip);
	return over(pick_b(v.uv - float2(d * (1.0 - t), 0.0)), pick_a(v.uv + float2(d * t, 0.0)));
}
float4 PSSlideV(VertInOut v) : TARGET
{
	float d = lerp(1.0, -1.0, flip);
	return over(pick_b(v.uv - float2(0.0, d * (1.0 - t))), pick_a(v.uv + float2(0.0, d * t)));
}
float4 PSZoom(VertInOut v) : TARGET
{
	return over(pick_b((v.uv - 0.5) / max(t, 0.001) + 0.5), pick_a(v.uv));
}
float4 PSCrossZoom(VertInOut v) : TARGET
{
	float4 a = pick_a((v.uv - 0.5) / (1.0 + t * 2.0) + 0.5);
	float4 b = pick_b((v.uv - 0.5) / (3.0 - t * 2.0) + 0.5);
	return lerp(a, b, t);
}
float4 PSFly(VertInOut v) : TARGET
{
	float k = t;
	float2 centre = lerp(float2(1.2, -0.2), float2(0.5, 0.5), k);
	float2 p = (v.uv - centre) / max(k, 0.001) + 0.5;
	return over(pick_b(p), pick_a(v.uv));
}
float4 PSFlyRotate(VertInOut v) : TARGET
{
	float k = t;
	float r = (1.0 - k) * 6.2831853;
	float2 p = (v.uv - 0.5) * float2(aspect, 1.0) / max(k, 0.001);
	p = float2(p.x * cos(r) - p.y * sin(r), p.x * sin(r) + p.y * cos(r)) / float2(aspect, 1.0) + 0.5;
	return over(pick_b(p), pick_a(v.uv));
}
float3 face(float2 q, float phi)
{
	float d = 3.0;
	float den = q.x * sin(phi) - (d - 1.0) * cos(phi);
	float k = (1.0 - d * cos(phi)) / min(den, -0.0001);
	float3 p = float3(q.x * k, q.y * k, (d - 1.0) * k - d);
	float2 uv = float2(p.x * cos(phi) + p.z * sin(phi), p.y) * 0.5 + 0.5;
	return float3(uv, step(den, -0.0001) * step(0.0, k));
}
float4 cube(float2 uv, float zoom)
{
	float2 q = (uv * 2.0 - 1.0) * zoom;
	float angle = t * 1.5707963;
	float3 fa = face(q, -angle);
	float3 fb = face(q, 1.5707963 - angle);
	float4 a = pick_a(fa.xy) * fa.z * step(t, 0.9999);
	float4 b = pick_b(fb.xy) * fb.z * step(0.0001, t);
	a.rgb *= 1.0 - t * 0.6;
	b.rgb *= 0.4 + t * 0.6;
	return over(b, a);
}
float4 PSCube(VertInOut v) : TARGET
{
	return cube(v.uv, 1.0);
}
float4 PSCubeZoom(VertInOut v) : TARGET
{
	return cube(v.uv, 1.0 + 0.8 * sin(t * 3.1415927));
}
float4 PSBarnDoor(VertInOut v) : TARGET
{
	float side = lerp(1.0, -1.0, step(0.5, v.uv.x));
	float2 p = v.uv + float2(side * t * 0.5, 0.0);
	float own = lerp(step(p.x, 0.5), step(0.5, p.x), step(0.5, v.uv.x));
	return over(pick_a(p) * own, pick_b(v.uv));
}
float4 PSRollerDoor(VertInOut v) : TARGET
{
	return over(pick_a(v.uv + float2(0.0, t)), pick_b(v.uv));
}
float4 PSElement(VertInOut v) : TARGET
{
	float2 p = (v.uv - 0.5) * box;
	float2 q = abs(p) - box * 0.5 + float2(radius, radius);
	float d = length(max(q, float2(0.0, 0.0))) + min(max(q.x, q.y), 0.0) - radius;
	float4 c = tex_a.Sample(def_sampler, crop.xy + v.uv * (crop.zw - crop.xy));
	float edge = saturate(d + border + 0.5) * step(0.5, border);
	float shape = lerp(1.0, saturate(0.5 - d), step(0.01, radius + border));
	return lerp(c, border_colour, edge) * shape * opacity;
}

technique Fade { pass { vertex_shader = VSDefault(vert_in); pixel_shader = PSFade(v); } }
technique AlphaFade { pass { vertex_shader = VSDefault(vert_in); pixel_shader = PSAlphaFade(v); } }
technique Wipe { pass { vertex_shader = VSDefault(vert_in); pixel_shader = PSWipe(v); } }
technique WipeV { pass { vertex_shader = VSDefault(vert_in); pixel_shader = PSWipeV(v); } }
technique Slide { pass { vertex_shader = VSDefault(vert_in); pixel_shader = PSSlide(v); } }
technique SlideV { pass { vertex_shader = VSDefault(vert_in); pixel_shader = PSSlideV(v); } }
technique Zoom { pass { vertex_shader = VSDefault(vert_in); pixel_shader = PSZoom(v); } }
technique CrossZoom { pass { vertex_shader = VSDefault(vert_in); pixel_shader = PSCrossZoom(v); } }
technique Fly { pass { vertex_shader = VSDefault(vert_in); pixel_shader = PSFly(v); } }
technique FlyRotate { pass { vertex_shader = VSDefault(vert_in); pixel_shader = PSFlyRotate(v); } }
technique Cube { pass { vertex_shader = VSDefault(vert_in); pixel_shader = PSCube(v); } }
technique CubeZoom { pass { vertex_shader = VSDefault(vert_in); pixel_shader = PSCubeZoom(v); } }
technique BarnDoor { pass { vertex_shader = VSDefault(vert_in); pixel_shader = PSBarnDoor(v); } }
technique RollerDoor { pass { vertex_shader = VSDefault(vert_in); pixel_shader = PSRollerDoor(v); } }
technique Element { pass { vertex_shader = VSDefault(vert_in); pixel_shader = PSElement(v); } }
)";

struct Technique {
	const char *name;
	bool flip;
};

Technique techniqueOf(TransitionEffect e)
{
	using T = TransitionEffect;
	switch (e) {
	case T::Wipe: return {"Wipe", false};
	case T::WipeReverse: return {"Wipe", true};
	case T::VerticalWipe: return {"WipeV", false};
	case T::VerticalWipeReverse: return {"WipeV", true};
	case T::Slide: return {"Slide", false};
	case T::SlideReverse: return {"Slide", true};
	case T::VerticalSlide: return {"SlideV", false};
	case T::VerticalSlideReverse: return {"SlideV", true};
	case T::Zoom: return {"Zoom", false};
	case T::CrossZoom: return {"CrossZoom", false};
	case T::Fly: return {"Fly", false};
	case T::FlyRotate: return {"FlyRotate", false};
	case T::Cube: return {"Cube", false};
	case T::CubeZoom: return {"CubeZoom", false};
	case T::BarnDoor: return {"BarnDoor", false};
	case T::AlphaFade: return {"AlphaFade", false};
	case T::RollerDoor: return {"RollerDoor", false};
	default: return {"Fade", false};
	}
}

struct Transition {
	obs_source_t *self = nullptr;
	gs_effect_t *shader = nullptr;
	std::mutex mutex;
	TransitionEffect effect = TransitionEffect::Fade; // mutex
	std::vector<MergeElement> merge;                  // mutex
	gs_texture_t *blank = nullptr;
	gs_texrender_t *element = nullptr;

	~Transition()
	{
		obs_enter_graphics();
		gs_effect_destroy(shader);
		gs_texture_destroy(blank);
		gs_texrender_destroy(element);
		obs_leave_graphics();
	}

	void setF(const char *name, float v) { gs_effect_set_float(gs_effect_get_param_by_name(shader, name), v); }

	void draw(gs_texture_t *a, gs_texture_t *b, float t, uint32_t cx, uint32_t cy)
	{
		if (!shader || (!a && !b))
			return;
		TransitionEffect e;
		std::vector<MergeElement> elements;
		{
			std::lock_guard lock(mutex);
			e = effect;
			if (e == TransitionEffect::Merge)
				elements = merge;
		}
		if (e == TransitionEffect::Merge && !elements.empty()) {
			drawMerge(elements, t, cx, cy);
			return;
		}
		// 페이드 · 닦아내기는 일정한 속도, 움직이는 효과는 부드럽게 시작하고 끝난다
		// 사라질 때는 나타날 때의 반대로 (오버레이)
		if (!b) {
			std::swap(a, b);
			t = 1.0f - t;
		}
		const Technique tech = techniqueOf(e);
		const bool plain = std::strstr(tech.name, "Fade") || std::strncmp(tech.name, "Wipe", 4) == 0;
		const float k = plain ? t : t * t * (3.0f - 2.0f * t);
		const bool previous = gs_framebuffer_srgb_enabled();
		gs_enable_framebuffer_srgb(true);
		gs_effect_set_texture_srgb(gs_effect_get_param_by_name(shader, "tex_a"), a ? a : blank);
		gs_effect_set_texture_srgb(gs_effect_get_param_by_name(shader, "tex_b"), b ? b : blank);
		setF("has_a", a ? 1 : 0);
		setF("has_b", b ? 1 : 0);
		setF("t", k);
		setF("flip", tech.flip ? 1 : 0);
		setF("aspect", float(cx) / float(std::max(1u, cy)));
		gs_blend_state_push();
		gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
		while (gs_effect_loop(shader, tech.name))
			gs_draw_sprite(nullptr, 0, cx, cy);
		gs_blend_state_pop();
		gs_enable_framebuffer_srgb(previous);
	}

	void drawMerge(const std::vector<MergeElement> &elements, float t, uint32_t cx, uint32_t cy)
	{
		const float s = t * t * (3.0f - 2.0f * t);
		const float W = float(cx), H = float(cy);
		if (!element)
			element = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
		const auto mix = [s](float a, float b) { return a + (b - a) * s; };
		for (const MergeElement &m : elements) {
			Placement p = m.inA ? m.a : m.b;
			Border bd = m.inA ? m.borderA : m.borderB;
			if (m.inA && m.inB) {
				p.zoom = 1;
				p.zoomX = mix(m.a.zoom * m.a.zoomX, m.b.zoom * m.b.zoomX);
				p.zoomY = mix(m.a.zoom * m.a.zoomY, m.b.zoom * m.b.zoomY);
				p.panX = mix(m.a.panX, m.b.panX);
				p.panY = mix(m.a.panY, m.b.panY);
				p.rotate = mix(m.a.rotate, m.b.rotate);
				for (int i = 0; i < 4; ++i)
					p.crop[i] = mix(m.a.crop[i], m.b.crop[i]);
				bd.thickness = mix(m.borderA.thickness, m.borderB.thickness);
				bd.radius = mix(m.borderA.radius, m.borderB.radius);
				if (m.borderB.thickness > 0)
					bd.colour = m.borderB.colour;
			}
			const float opacity = m.inA && m.inB ? 1.0f : m.inA ? 1.0f - s : s;
			const float w = std::max(1.0f, (p.crop[2] - p.crop[0]) * W), h = std::max(1.0f, (p.crop[3] - p.crop[1]) * H);
			gs_texrender_reset(element);
			gs_blend_state_push();
			gs_blend_function(GS_BLEND_ONE, GS_BLEND_ZERO);
			const bool ok = gs_texrender_begin_with_color_space(element, cx, cy, GS_CS_SRGB);
			if (ok) {
				vec4 clear;
				vec4_zero(&clear);
				gs_clear(GS_CLEAR_COLOR, &clear, 0.0f, 0);
				gs_ortho(0.0f, W, 0.0f, H, -100.0f, 100.0f);
				obs_source_video_render(m.source);
				gs_texrender_end(element);
			}
			gs_blend_state_pop();
			if (!ok)
				continue;
			const float sx = p.zoom * p.zoomX, sy = p.zoom * p.zoomY;
			const bool previous = gs_framebuffer_srgb_enabled();
			gs_enable_framebuffer_srgb(true);
			gs_blend_state_push();
			gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
			gs_matrix_push();
			gs_matrix_translate3f(W / 2 * (1 + p.panX), H / 2 * (1 - p.panY), 0);
			gs_matrix_rotaa4f(0, 0, 1, p.rotate * float(M_PI) / 180.0f);
			gs_matrix_scale3f(sx, sy, 1);
			gs_matrix_translate3f((p.crop[0] - 0.5f) * W, (p.crop[1] - 0.5f) * H, 0);
			gs_effect_set_texture_srgb(gs_effect_get_param_by_name(shader, "tex_a"), gs_texrender_get_texture(element));
			vec4 v;
			vec4_set(&v, p.crop[0], p.crop[1], p.crop[2], p.crop[3]);
			gs_effect_set_vec4(gs_effect_get_param_by_name(shader, "crop"), &v);
			vec2 b2;
			vec2_set(&b2, w, h);
			gs_effect_set_vec2(gs_effect_get_param_by_name(shader, "box"), &b2);
			vec4_from_rgba_srgb(&v, 0xFF000000u | (bd.colour >> 16 & 255) | (bd.colour & 0xFF00) | (bd.colour & 255) << 16);
			gs_effect_set_vec4(gs_effect_get_param_by_name(shader, "border_colour"), &v);
			setF("border", bd.thickness);
			setF("radius", bd.radius * std::min(w, h) / 2);
			setF("opacity", opacity);
			while (gs_effect_loop(shader, "Element"))
				gs_draw_sprite(nullptr, 0, uint32_t(w), uint32_t(h));
			gs_matrix_pop();
			gs_blend_state_pop();
			gs_enable_framebuffer_srgb(previous);
		}
	}
};

void registerTransition()
{
	static bool registered = false;
	if (registered)
		return;
	registered = true;
	obs_source_info info = {};
	info.id = kId;
	info.type = OBS_SOURCE_TYPE_TRANSITION;
	info.get_name = [](void *) -> const char * { return "GOYO Transition"; };
	info.create = [](obs_data_t *, obs_source_t *self) -> void * {
		auto *t = new Transition();
		t->self = self;
		obs_enter_graphics();
		char *error = nullptr;
		t->shader = gs_effect_create(kShader, "goyo_transition.effect", &error);
		const uint8_t zero[4] = {0, 0, 0, 0};
		const uint8_t *data = zero;
		t->blank = gs_texture_create(1, 1, GS_RGBA, 1, &data, 0);
		obs_leave_graphics();
		if (!t->shader)
			blog(LOG_ERROR, "[transition] 셰이더를 만들지 못함: %s", error ? error : "");
		bfree(error);
		return t;
	};
	info.destroy = [](void *data) { delete static_cast<Transition *>(data); };
	info.video_render = [](void *data, gs_effect_t *) {
		auto *t = static_cast<Transition *>(data);
		const bool previous = gs_set_linear_srgb(true);
		obs_transition_video_render2(
			t->self,
			[](void *d, gs_texture_t *a, gs_texture_t *b, float k, uint32_t cx, uint32_t cy) {
				static_cast<Transition *>(d)->draw(a, b, k, cx, cy);
			},
			nullptr);
		gs_set_linear_srgb(previous);
	};
	info.audio_render = [](void *data, uint64_t *ts, obs_source_audio_mix *audio, uint32_t mixers, size_t channels,
			       size_t rate) -> bool {
		return obs_transition_audio_render(
			static_cast<Transition *>(data)->self, ts, audio, mixers, channels, rate,
			[](void *, float t) { return 1.0f - t; }, [](void *, float t) { return t; });
	};
	info.video_get_color_space = [](void *, size_t, const gs_color_space *) { return GS_CS_SRGB; };
	obs_register_source(&info);
}

Transition *of(obs_source_t *s)
{
	return s && std::strcmp(obs_source_get_id(s), kId) == 0 ? static_cast<Transition *>(obs_obj_get_data(s)) : nullptr;
}

} // namespace

const char *label(TransitionEffect e)
{
	return kLabels[int(e)];
}

std::vector<TransitionEffect> menu(bool stingers, bool cut)
{
	using T = TransitionEffect;
	std::vector<T> list = {T::Fade, T::Zoom, T::Wipe, T::Slide, T::Fly, T::CrossZoom, T::FlyRotate, T::Cube, T::CubeZoom,
			       T::VerticalWipe, T::VerticalSlide, T::Merge, T::WipeReverse, T::SlideReverse,
			       T::VerticalWipeReverse, T::VerticalSlideReverse, T::BarnDoor, T::RollerDoor, T::AlphaFade};
	if (stingers)
		for (int i = 0; i < kStingerCount; ++i)
			list.push_back(T(int(T::Stinger1) + i));
	if (cut)
		list.push_back(T::Cut);
	return list;
}

bool isStinger(TransitionEffect e)
{
	return e >= TransitionEffect::Stinger1 && e <= TransitionEffect::Stinger8;
}

int stingerIndex(TransitionEffect e)
{
	return int(e) - int(TransitionEffect::Stinger1);
}

TransitionEffect fromInt(long long value)
{
	return value >= 0 && value <= int(TransitionEffect::Stinger8) ? TransitionEffect(value) : TransitionEffect::Fade;
}

obs_source_t *create(const char *name)
{
	registerTransition();
	return obs_source_create_private(kId, name, nullptr);
}

void setEffect(obs_source_t *transition, TransitionEffect effect)
{
	if (Transition *t = of(transition)) {
		std::lock_guard lock(t->mutex);
		t->effect = effect;
		t->merge.clear();
	}
}

void setMerge(obs_source_t *transition, std::vector<MergeElement> elements)
{
	if (Transition *t = of(transition)) {
		std::lock_guard lock(t->mutex);
		t->effect = TransitionEffect::Merge;
		t->merge = std::move(elements);
	}
}

} // namespace goyo::core::transitions
