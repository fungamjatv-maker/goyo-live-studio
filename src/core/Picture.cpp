// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/Picture.h"

#include "core/Slides.h"

#include <graphics/half.h>
#include <graphics/image-file.h>
#include <graphics/matrix4.h>
#include <graphics/vec4.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <fstream>
#include <mutex>
#include <sstream>

namespace goyo::core {

namespace {

void canvasSize(float &cx, float &cy)
{
	obs_video_info ovi = {};
	cx = 1920;
	cy = 1080;
	if (obs_get_video_info(&ovi)) {
		cx = float(ovi.base_width);
		cy = float(ovi.base_height);
	}
}

float num(obs_data_t *d, const char *key, float def)
{
	return obs_data_has_user_value(d, key) ? float(obs_data_get_double(d, key)) : def;
}

void saveArray(obs_data_t *d, const char *key, const float *v, int n)
{
	OBSDataArrayAutoRelease a = obs_data_array_create();
	for (int i = 0; i < n; ++i) {
		OBSDataAutoRelease item = obs_data_create();
		obs_data_set_double(item, "v", v[i]);
		obs_data_array_push_back(a, item);
	}
	obs_data_set_array(d, key, a);
}

void loadArray(obs_data_t *d, const char *key, float *v, int n)
{
	OBSDataArrayAutoRelease a = obs_data_get_array(d, key);
	if (!a || int(obs_data_array_count(a)) != n)
		return;
	for (int i = 0; i < n; ++i) {
		OBSDataAutoRelease item = obs_data_array_item(a, size_t(i));
		v[i] = float(obs_data_get_double(item, "v"));
	}
}

constexpr const char *kEffectKeys[] = {"blur", "lut", "mask"};

vec4 rgb(uint32_t c)
{
	vec4 v;
	vec4_set(&v, float(c >> 16 & 255) / 255.0f, float(c >> 8 & 255) / 255.0f, float(c & 255) / 255.0f, 1.0f);
	return v;
}

} // namespace

// ---------------------------------------------------------------- 값

bool Look::isNeutral() const
{
	Look a = *this;
	a.deinterlaceBlend = false;
	a.keyColour = Look().keyColour;
	if (!a.keyOn) {
		std::fill(std::begin(a.keyTolerance), std::end(a.keyTolerance), 0.0f);
		a.chroma = a.chromaFilter = 0;
		a.chromaFilterOn = false;
	}
	if (!a.keyOn && a.lumaKey <= 0)
		a.antiAliasing = 0;
	if (!a.correctionOn) {
		const Look d;
		std::copy(std::begin(d.lift), std::end(d.lift), a.lift);
		std::copy(std::begin(d.gamma), std::end(d.gamma), a.gamma);
		std::copy(std::begin(d.gain), std::end(d.gain), a.gain);
		a.hue = d.hue;
		a.ccSaturation = d.ccSaturation;
		a.correctionOn = true;
	}
	a.effects.erase(std::remove_if(a.effects.begin(), a.effects.end(),
				       [](const Effect &e) {
					       return !e.on || e.strength <= 0 || (e.type != Effect::Type::Blur && e.file.empty());
				       }),
			a.effects.end());
	return a == Look();
}

obs_data_t *Look::save() const
{
	obs_data_t *d = obs_data_create();
	obs_data_set_bool(d, "sharpen", sharpen);
	obs_data_set_bool(d, "mirror", mirror);
	obs_data_set_bool(d, "deinterlace_blend", deinterlaceBlend);
	obs_data_set_double(d, "red", red);
	obs_data_set_double(d, "green", green);
	obs_data_set_double(d, "blue", blue);
	obs_data_set_double(d, "saturation", saturation);
	obs_data_set_double(d, "black", blackStretch);
	obs_data_set_double(d, "white", whiteStretch);
	obs_data_set_double(d, "alpha", alpha);
	obs_data_set_bool(d, "premultiplied", premultiplied);
	obs_data_set_bool(d, "rec601", rec601);
	obs_data_set_bool(d, "key_on", keyOn);
	obs_data_set_int(d, "key_colour", keyColour);
	saveArray(d, "key_tolerance", keyTolerance, 3);
	obs_data_set_double(d, "chroma", chroma);
	obs_data_set_bool(d, "chroma_filter_on", chromaFilterOn);
	obs_data_set_double(d, "chroma_filter", chromaFilter);
	obs_data_set_int(d, "anti_aliasing", antiAliasing);
	obs_data_set_double(d, "luma_key", lumaKey);
	obs_data_set_bool(d, "cc_on", correctionOn);
	saveArray(d, "lift", lift, 4);
	saveArray(d, "gamma", gamma, 4);
	saveArray(d, "gain", gain, 4);
	obs_data_set_double(d, "hue", hue);
	obs_data_set_double(d, "cc_saturation", ccSaturation);
	OBSDataArrayAutoRelease list = obs_data_array_create();
	for (const Effect &e : effects) {
		OBSDataAutoRelease item = obs_data_create();
		obs_data_set_string(item, "type", kEffectKeys[int(e.type)]);
		obs_data_set_string(item, "name", e.name.c_str());
		obs_data_set_string(item, "file", e.file.c_str());
		obs_data_set_bool(item, "on", e.on);
		obs_data_set_double(item, "strength", e.strength);
		saveArray(item, "crop", e.crop, 4);
		obs_data_array_push_back(list, item);
	}
	obs_data_set_array(d, "effects", list);
	return d;
}

Look Look::load(obs_data_t *d)
{
	Look l;
	if (!d)
		return l;
	l.sharpen = obs_data_get_bool(d, "sharpen");
	l.mirror = obs_data_get_bool(d, "mirror");
	l.deinterlaceBlend = obs_data_get_bool(d, "deinterlace_blend");
	l.red = num(d, "red", l.red);
	l.green = num(d, "green", l.green);
	l.blue = num(d, "blue", l.blue);
	l.saturation = num(d, "saturation", l.saturation);
	l.blackStretch = num(d, "black", l.blackStretch);
	l.whiteStretch = num(d, "white", l.whiteStretch);
	l.alpha = num(d, "alpha", l.alpha);
	l.premultiplied = obs_data_get_bool(d, "premultiplied");
	l.rec601 = obs_data_get_bool(d, "rec601");
	l.keyOn = obs_data_get_bool(d, "key_on");
	if (obs_data_has_user_value(d, "key_colour"))
		l.keyColour = uint32_t(obs_data_get_int(d, "key_colour"));
	loadArray(d, "key_tolerance", l.keyTolerance, 3);
	l.chroma = num(d, "chroma", l.chroma);
	l.chromaFilterOn = obs_data_get_bool(d, "chroma_filter_on");
	l.chromaFilter = num(d, "chroma_filter", l.chromaFilter);
	l.antiAliasing = std::clamp(int(obs_data_get_int(d, "anti_aliasing")), 0, 3);
	l.lumaKey = num(d, "luma_key", l.lumaKey);
	obs_data_set_default_bool(d, "cc_on", true);
	l.correctionOn = obs_data_get_bool(d, "cc_on");
	loadArray(d, "lift", l.lift, 4);
	loadArray(d, "gamma", l.gamma, 4);
	loadArray(d, "gain", l.gain, 4);
	l.hue = num(d, "hue", l.hue);
	l.ccSaturation = num(d, "cc_saturation", l.ccSaturation);
	OBSDataArrayAutoRelease list = obs_data_get_array(d, "effects");
	for (size_t i = 0; list && i < obs_data_array_count(list); ++i) {
		OBSDataAutoRelease item = obs_data_array_item(list, i);
		Effect e;
		const std::string type = obs_data_get_string(item, "type");
		e.type = type == "lut" ? Effect::Type::Lut : type == "mask" ? Effect::Type::Mask : Effect::Type::Blur;
		e.name = obs_data_get_string(item, "name");
		e.file = obs_data_get_string(item, "file");
		obs_data_set_default_bool(item, "on", true);
		e.on = obs_data_get_bool(item, "on");
		e.strength = num(item, "strength", e.strength);
		loadArray(item, "crop", e.crop, 4);
		l.effects.push_back(e);
	}
	return l;
}

void Placement::save(obs_data_t *d) const
{
	obs_data_set_double(d, "zoom", zoom);
	obs_data_set_double(d, "zoom_x", zoomX);
	obs_data_set_double(d, "zoom_y", zoomY);
	obs_data_set_double(d, "pan_x", panX);
	obs_data_set_double(d, "pan_y", panY);
	obs_data_set_double(d, "rotate", rotate);
	saveArray(d, "crop", crop, 4);
}

Placement Placement::load(obs_data_t *d)
{
	Placement p;
	if (!d)
		return p;
	p.zoom = num(d, "zoom", 1);
	p.zoomX = num(d, "zoom_x", 1);
	p.zoomY = num(d, "zoom_y", 1);
	p.panX = num(d, "pan_x", 0);
	p.panY = num(d, "pan_y", 0);
	p.rotate = num(d, "rotate", 0);
	loadArray(d, "crop", p.crop, 4);
	return p;
}

void Placement::apply(obs_sceneitem_t *item, bool cropItem) const
{
	if (!item)
		return;
	float W, H;
	canvasSize(W, H);
	const float sx = zoom * zoomX, sy = zoom * zoomY;
	// 자른 뒤에도 남은 부분이 제자리에 있도록, 자른 그림의 가운데를 옮긴다
	const float dx = ((crop[0] + crop[2]) / 2.0f - 0.5f) * W * sx;
	const float dy = ((crop[1] + crop[3]) / 2.0f - 0.5f) * H * sy;
	const float a = rotate * float(M_PI) / 180.0f;
	vec2 pos, scale;
	vec2_set(&pos, W / 2.0f * (1.0f + panX) + dx * std::cos(a) - dy * std::sin(a),
		 H / 2.0f * (1.0f - panY) + dx * std::sin(a) + dy * std::cos(a));
	vec2_set(&scale, sx, sy);
	obs_sceneitem_defer_update_begin(item);
	obs_sceneitem_set_bounds_type(item, OBS_BOUNDS_NONE);
	obs_sceneitem_set_alignment(item, OBS_ALIGN_CENTER);
	obs_sceneitem_set_rot(item, rotate);
	obs_sceneitem_set_scale(item, &scale);
	obs_sceneitem_set_pos(item, &pos);
	obs_sceneitem_crop c = {};
	if (cropItem) {
		c.left = int(std::lround(crop[0] * W));
		c.top = int(std::lround(crop[1] * H));
		c.right = int(std::lround((1.0f - crop[2]) * W));
		c.bottom = int(std::lround((1.0f - crop[3]) * H));
	}
	obs_sceneitem_set_crop(item, &c);
	obs_sceneitem_defer_update_end(item);
}

void Placement::unmap(double &x, double &y) const
{
	float W, H;
	canvasSize(W, H);
	const double a = -double(rotate) * M_PI / 180.0;
	const double px = x - W / 2.0 * (1.0 + panX), py = y - H / 2.0 * (1.0 - panY);
	const double sx = std::max(0.001, double(zoom * zoomX)), sy = std::max(0.001, double(zoom * zoomY));
	x = (px * std::cos(a) - py * std::sin(a)) / sx + W / 2.0;
	y = (px * std::sin(a) + py * std::cos(a)) / sy + H / 2.0;
}

// ---------------------------------------------------------------- 셰이더

namespace {

const char *kShader = R"(
uniform float4x4 ViewProj;
uniform texture2d image;
uniform texture2d extra;
uniform texture3d lut;
uniform float2 texel;
uniform float4 area;
uniform float strength;
uniform float2 direction;
uniform float lut_size;
uniform float has_extra;

uniform float mirror;
uniform float sharpen;
uniform float4 offset;
uniform float2 stretch;
uniform float saturation;
uniform float alpha;
uniform float straight;
uniform float rec601;
uniform float key_on;
uniform float4 key_colour;
uniform float4 key_tolerance;
uniform float chroma;
uniform float chroma_filter;
uniform float aa;
uniform float luma_key;
uniform float4 lift;
uniform float4 gamma;
uniform float4 gain;
uniform float hue;
uniform float cc_saturation;
uniform float2 box;
uniform float4 border_colour;
uniform float border;
uniform float radius;

sampler_state def_sampler {
	Filter   = Linear;
	AddressU = Clamp;
	AddressV = Clamp;
};
sampler_state lut_sampler {
	Filter   = Linear;
	AddressU = Clamp;
	AddressV = Clamp;
	AddressW = Clamp;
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

float3 to_srgb(float3 c)
{
	c = max(c, float3(0.0, 0.0, 0.0));
	float3 lo = c * 12.92;
	float3 hi = 1.055 * pow(max(c, float3(0.0031308, 0.0031308, 0.0031308)), float3(0.4166667, 0.4166667, 0.4166667)) - 0.055;
	return lerp(lo, hi, step(float3(0.0031308, 0.0031308, 0.0031308), c));
}

float3 to_linear(float3 c)
{
	c = max(c, float3(0.0, 0.0, 0.0));
	float3 lo = c / 12.92;
	float3 hi = pow((c + 0.055) / 1.055, float3(2.4, 2.4, 2.4));
	return lerp(lo, hi, step(float3(0.04045, 0.04045, 0.04045), c));
}

float4 fetch(float2 uv)
{
	float4 c = image.Sample(def_sampler, uv);
	float a = max(c.a, 0.0001);
	return float4(to_srgb(c.rgb / lerp(1.0, a, step(0.0001, c.a))), c.a);
}

float luma(float3 c)
{
	return dot(c, float3(0.2126, 0.7152, 0.0722));
}

float key_alpha(float3 c)
{
	float result = 1.0;
	float3 d = abs(c - key_colour.rgb) - key_tolerance.rgb;
	float m = max(d.r, max(d.g, d.b));
	float cb1 = (c.b - luma(c)) * 0.5389;
	float cr1 = (c.r - luma(c)) * 0.6350;
	float cb2 = (key_colour.b - luma(key_colour.rgb)) * 0.5389;
	float cr2 = (key_colour.r - luma(key_colour.rgb)) * 0.6350;
	float dist = length(float2(cb1 - cb2, cr1 - cr2));
	float limit = chroma * 0.45;
	float a = min(smoothstep(0.004, 0.045, m), smoothstep(limit, limit + 0.06, dist + (1.0 - step(0.0001, chroma))));
	result = lerp(1.0, a, key_on);
	result *= lerp(1.0, smoothstep(luma_key - 0.02, luma_key + 0.02, luma(c)), step(0.0001, luma_key));
	return result;
}

float spill_of(float3 c)
{
	float g = max(0.0, c.g - max(c.r, c.b));
	float b = max(0.0, c.b - max(c.r, c.g));
	return lerp(b, g, step(key_colour.b, key_colour.g));
}

float4 PSColour(VertInOut vert_in) : TARGET
{
	float2 uv = float2(lerp(vert_in.uv.x, 1.0 - vert_in.uv.x, mirror), vert_in.uv.y);
	float4 src = fetch(uv);
	float3 c = src.rgb;
	float a = src.a;
	float k = key_alpha(c);
	if (aa > 0.5) {
		float r = aa * 0.75;
		k += key_alpha(fetch(uv + float2(texel.x, 0.0) * r).rgb);
		k += key_alpha(fetch(uv - float2(texel.x, 0.0) * r).rgb);
		k += key_alpha(fetch(uv + float2(0.0, texel.y) * r).rgb);
		k += key_alpha(fetch(uv - float2(0.0, texel.y) * r).rgb);
		k /= 5.0;
	}
	if (sharpen > 0.5) {
		float3 n = fetch(uv + float2(texel.x, 0.0)).rgb + fetch(uv - float2(texel.x, 0.0)).rgb
			 + fetch(uv + float2(0.0, texel.y)).rgb + fetch(uv - float2(0.0, texel.y)).rgb;
		c = saturate(c + (c * 4.0 - n) * 0.35);
	}
	float spill = spill_of(c) * key_on * step(0.0001, chroma_filter);
	k *= saturate(1.0 - spill * chroma_filter * 3.0);
	c -= key_colour.rgb * spill;
	a *= k;

	c = lerp(c, saturate(float3(dot(c, float3(1.0865, -0.0724, -0.0141)), dot(c, float3(0.0966, 0.8447, 0.0587)), dot(c, float3(-0.0141, -0.0276, 1.0417)))), rec601);
	c = saturate((c - stretch.x) / max(stretch.y - stretch.x, 0.004));
	c = saturate(c + offset.rgb);
	float y = luma(c);
	c = saturate(lerp(float3(y, y, y), c, saturation));

	float3 l = lift.rgb + lift.a;
	float3 g = gamma.rgb + gamma.a;
	float3 w = gain.rgb * gain.a;
	c = max(c * w + l * (1.0 - c), float3(0.0, 0.0, 0.0));
	c = saturate(pow(c, exp2(-g)));
	float ch = cos(hue);
	float sh = sin(hue);
	float3 axis = float3(0.57735, 0.57735, 0.57735);
	c = c * ch + cross(axis, c) * sh + axis * dot(axis, c) * (1.0 - ch);
	y = luma(c);
	c = saturate(lerp(float3(y, y, y), c, cc_saturation));

	a *= alpha;
	if (has_extra > 0.5)
		a *= luma(to_srgb(extra.Sample(def_sampler, vert_in.uv).rgb));
	float3 lin = to_linear(c);
	return float4(lin * lerp(a, alpha * k, straight), a);
}

float inside_area(float2 p)
{
	return step(area.x, p.x) * step(p.x, area.z) * step(area.y, p.y) * step(p.y, area.w);
}

float4 PSBlur(VertInOut vert_in) : TARGET
{
	float4 base = image.Sample(def_sampler, vert_in.uv);
	float4 sum = float4(0.0, 0.0, 0.0, 0.0);
	float total = 0.0;
	for (int i = -12; i <= 12; i++) {
		float x = float(i) / 12.0;
		float w = exp(-x * x * 3.0);
		sum += image.Sample(def_sampler, vert_in.uv + direction * x) * w;
		total += w;
	}
	return lerp(base, sum / total, inside_area(vert_in.uv));
}

float4 PSLut(VertInOut vert_in) : TARGET
{
	float4 base = image.Sample(def_sampler, vert_in.uv);
	float a = lerp(1.0, base.a, step(0.0001, base.a));
	float3 c = saturate(to_srgb(base.rgb / a));
	float3 g = lut.Sample(lut_sampler, c * ((lut_size - 1.0) / lut_size) + 0.5 / lut_size).rgb;
	c = lerp(c, g, strength);
	return lerp(base, float4(to_linear(c) * base.a, base.a), inside_area(vert_in.uv));
}

float4 PSMask(VertInOut vert_in) : TARGET
{
	float4 base = image.Sample(def_sampler, vert_in.uv);
	float k = extra.Sample(def_sampler, vert_in.uv).a;
	return base * lerp(1.0, lerp(1.0, k, strength), inside_area(vert_in.uv));
}

float4 PSBox(VertInOut vert_in) : TARGET
{
	float2 p = (vert_in.uv - float2(0.5, 0.5)) * box;
	float2 half_box = box * 0.5;
	float2 q = abs(p) - half_box + float2(radius, radius);
	float d = length(max(q, float2(0.0, 0.0))) + min(max(q.x, q.y), 0.0) - radius;
	float shape = saturate(0.5 - d);
	float2 inner = area.xy + vert_in.uv * (area.zw - area.xy);
	float4 c = image.Sample(def_sampler, inner);
	float edge = saturate(d + border + 0.5) * step(0.5, border);
	return lerp(c, border_colour, edge) * shape;
}

technique Colour { pass { vertex_shader = VSDefault(vert_in); pixel_shader = PSColour(vert_in); } }
technique Blur { pass { vertex_shader = VSDefault(vert_in); pixel_shader = PSBlur(vert_in); } }
technique Lut { pass { vertex_shader = VSDefault(vert_in); pixel_shader = PSLut(vert_in); } }
technique Mask { pass { vertex_shader = VSDefault(vert_in); pixel_shader = PSMask(vert_in); } }
technique Box { pass { vertex_shader = VSDefault(vert_in); pixel_shader = PSBox(vert_in); } }
)";

gs_effect_t *createShader()
{
	char *error = nullptr;
	gs_effect_t *e = gs_effect_create(kShader, "goyo_picture.effect", &error);
	if (!e)
		blog(LOG_ERROR, "[picture] 셰이더를 만들지 못함: %s", error ? error : "");
	bfree(error);
	return e;
}

void setF(gs_effect_t *e, const char *name, float v)
{
	gs_effect_set_float(gs_effect_get_param_by_name(e, name), v);
}
void setV2(gs_effect_t *e, const char *name, float x, float y)
{
	vec2 v;
	vec2_set(&v, x, y);
	gs_effect_set_vec2(gs_effect_get_param_by_name(e, name), &v);
}
void setV4(gs_effect_t *e, const char *name, float x, float y, float z, float w)
{
	vec4 v;
	vec4_set(&v, x, y, z, w);
	gs_effect_set_vec4(gs_effect_get_param_by_name(e, name), &v);
}

// 소스를 텍스처에 그린다 (sRGB로 저장, 알파 곱해짐)
bool renderTo(gs_texrender_t *tr, uint32_t w, uint32_t h, float srcW, float srcH, obs_source_t *source)
{
	gs_texrender_reset(tr);
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_ZERO);
	const bool ok = gs_texrender_begin_with_color_space(tr, w, h, GS_CS_SRGB);
	if (ok) {
		vec4 clear;
		vec4_zero(&clear);
		gs_clear(GS_CLEAR_COLOR, &clear, 0.0f, 0);
		gs_ortho(0.0f, srcW, 0.0f, srcH, -100.0f, 100.0f);
		obs_source_video_render(source);
		gs_texrender_end(tr);
	}
	gs_blend_state_pop();
	return ok;
}

// 텍스처를 셰이더로 다른 텍스처에 그린다
bool pass(gs_effect_t *effect, const char *tech, gs_texture_t *from, gs_texrender_t *to, uint32_t w, uint32_t h)
{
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

void drawFinal(gs_texture_t *tex, uint32_t w, uint32_t h, gs_effect_t *effect, const char *tech)
{
	const bool previous = gs_framebuffer_srgb_enabled();
	gs_enable_framebuffer_srgb(true);
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
	gs_effect_set_texture_srgb(gs_effect_get_param_by_name(effect, "image"), tex);
	if (gs_eparam_t *m = gs_effect_get_param_by_name(effect, "multiplier"))
		gs_effect_set_float(m, 1.0f);
	while (gs_effect_loop(effect, tech))
		gs_draw_sprite(tex, 0, w, h);
	gs_blend_state_pop();
	gs_enable_framebuffer_srgb(previous);
}

// ---------------------------------------------------------------- 필터 "goyo_look"

constexpr const char *kLookId = "goyo_look";

struct Cube {
	int size = 0;
	std::vector<uint16_t> data; // RGBA16F
};

// .cube 파일 (3D LUT). 실패하면 size = 0
// PNG LUT (512×512, 64×64 칸 64개. OBS와 같은 형식)
Cube readPngLut(const std::string &path)
{
	Cube cube;
	gs_color_format format = GS_UNKNOWN;
	uint32_t cx = 0, cy = 0;
	uint8_t *px = gs_create_texture_file_data(path.c_str(), &format, &cx, &cy);
	if (px && cx == 512 && cy == 512 && (format == GS_RGBA || format == GS_BGRA || format == GS_BGRX)) {
		cube.size = 64;
		cube.data.resize(64 * 64 * 64 * 4);
		for (size_t b = 0; b < 64; ++b)
			for (size_t g = 0; g < 64; ++g)
				for (size_t r = 0; r < 64; ++r) {
					const uint8_t *p = px + (((b / 8) * 64 + g) * 512 + (b % 8) * 64 + r) * 4;
					uint16_t *out = &cube.data[((b * 64 + g) * 64 + r) * 4];
					for (size_t c = 0; c < 3; ++c)
						out[c] = half_from_float(float(p[format == GS_RGBA ? c : 2 - c]) / 255.0f).u;
					out[3] = half_from_float(1.0f).u;
				}
	} else {
		blog(LOG_WARNING, "[picture] PNG LUT가 아님 (512x512가 필요): %s", path.c_str());
	}
	bfree(px);
	return cube;
}

Cube readCube(const std::string &path)
{
	if (path.size() > 4 && (path.ends_with(".png") || path.ends_with(".PNG")))
		return readPngLut(path);
	Cube cube;
	std::ifstream in(path);
	std::string line;
	std::vector<float> values;
	while (std::getline(in, line)) {
		if (line.empty() || line[0] == '#')
			continue;
		if (line.rfind("LUT_3D_SIZE", 0) == 0) {
			cube.size = std::atoi(line.c_str() + 11);
			continue;
		}
		float r, g, b;
		if (std::sscanf(line.c_str(), "%f %f %f", &r, &g, &b) == 3)
			values.insert(values.end(), {r, g, b});
	}
	const size_t n = size_t(cube.size) * size_t(cube.size) * size_t(cube.size);
	if (cube.size < 2 || cube.size > 128 || values.size() != n * 3) {
		blog(LOG_WARNING, "[picture] LUT 파일을 읽지 못함: %s", path.c_str());
		return {};
	}
	cube.data.resize(n * 4);
	for (size_t i = 0; i < n; ++i) {
		for (size_t c = 0; c < 3; ++c)
			cube.data[i * 4 + c] = half_from_float(values[i * 3 + c]).u;
		cube.data[i * 4 + 3] = half_from_float(1.0f).u;
	}
	return cube;
}

struct EffectTexture {
	std::string file;
	gs_texture_t *texture = nullptr; // 마스크 또는 LUT (3D)
	int size = 0;
};

struct LookFilter {
	obs_source_t *self = nullptr;
	std::mutex mutex;
	Look look;      // mutex
	OBSWeakSourceAutoRelease key; // mutex
	bool neutral = true; // mutex
	// 아래는 그래픽 스레드 (또는 obs_enter_graphics 안)
	gs_effect_t *shader = nullptr;
	gs_texrender_t *tr[2] = {};
	gs_texrender_t *keyTr = nullptr;
	std::vector<EffectTexture> textures;
	gs_texture_t *result = nullptr;
	bool fresh = false; // 이번 프레임에 이미 그렸는지
	uint32_t cx = 0, cy = 0;
	bool busy = false;

	~LookFilter()
	{
		obs_enter_graphics();
		for (auto *t : tr)
			gs_texrender_destroy(t);
		gs_texrender_destroy(keyTr);
		for (auto &t : textures)
			gs_texture_destroy(t.texture);
		gs_effect_destroy(shader);
		obs_leave_graphics();
	}

	// 그림·LUT 파일을 미리 읽는다 (UI 스레드)
	void prepare(const std::vector<Effect> &effects)
	{
		for (const Effect &e : effects) {
			if (e.type == Effect::Type::Blur || e.file.empty())
				continue;
			obs_enter_graphics();
			const bool have = std::any_of(textures.begin(), textures.end(),
						      [&](const EffectTexture &t) { return t.file == e.file; });
			obs_leave_graphics();
			if (have)
				continue;
			EffectTexture t;
			t.file = e.file;
			if (e.type == Effect::Type::Lut) {
				const Cube cube = readCube(e.file);
				obs_enter_graphics();
				if (cube.size) {
					const auto *data = reinterpret_cast<const uint8_t *>(cube.data.data());
					t.texture = gs_voltexture_create(uint32_t(cube.size), uint32_t(cube.size),
									 uint32_t(cube.size), GS_RGBA16F, 1, &data, 0);
					t.size = cube.size;
				}
			} else {
				obs_enter_graphics();
				t.texture = gs_texture_create_from_file(e.file.c_str());
				if (!t.texture)
					blog(LOG_WARNING, "[picture] 마스크 그림을 읽지 못함: %s", e.file.c_str());
			}
			textures.push_back(t);
			obs_leave_graphics();
		}
		// 더는 쓰지 않는 파일은 버린다
		obs_enter_graphics();
		std::erase_if(textures, [&](EffectTexture &t) {
			const bool used = std::any_of(effects.begin(), effects.end(), [&](const Effect &e) { return e.file == t.file; });
			if (!used)
				gs_texture_destroy(t.texture);
			return !used;
		});
		obs_leave_graphics();
	}

	const EffectTexture *find(const std::string &file) const
	{
		for (const auto &t : textures)
			if (t.file == file)
				return &t;
		return nullptr;
	}

	bool build(const Look &l, obs_source_t *keySource)
	{
		obs_source_t *target = obs_filter_get_target(self);
		cx = target ? obs_source_get_base_width(target) : 0;
		cy = target ? obs_source_get_base_height(target) : 0;
		if (!cx || !cy)
			return false;
		if (!shader)
			shader = createShader();
		if (!shader)
			return false;
		for (auto *&t : tr)
			if (!t)
				t = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
		if (!renderTo(tr[0], cx, cy, float(cx), float(cy), target))
			return false;
		bool haveKey = false;
		if (keySource) {
			if (!keyTr)
				keyTr = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
			haveKey = renderTo(keyTr, cx, cy, float(std::max(1u, obs_source_get_width(keySource))),
					   float(std::max(1u, obs_source_get_height(keySource))), keySource);
		}
		gs_effect_t *e = shader;
		setV2(e, "texel", 1.0f / float(cx), 1.0f / float(cy));
		setF(e, "mirror", l.mirror ? 1 : 0);
		setF(e, "sharpen", l.sharpen ? 1 : 0);
		setV4(e, "offset", l.red / 255, l.green / 255, l.blue / 255, 0);
		setV2(e, "stretch", l.blackStretch / 255, l.whiteStretch / 255);
		setF(e, "saturation", l.saturation);
		setF(e, "alpha", l.alpha / 255);
		setF(e, "straight", l.premultiplied ? 1 : 0);
		setF(e, "rec601", l.rec601 ? 1 : 0);
		setF(e, "key_on", l.keyOn ? 1 : 0);
		const vec4 k = rgb(l.keyColour);
		setV4(e, "key_colour", k.x, k.y, k.z, 1);
		setV4(e, "key_tolerance", l.keyTolerance[0] / 255, l.keyTolerance[1] / 255, l.keyTolerance[2] / 255, 0);
		setF(e, "chroma", l.chroma);
		setF(e, "chroma_filter", l.keyOn && l.chromaFilterOn ? std::max(0.001f, l.chromaFilter) : 0);
		setF(e, "aa", float(l.antiAliasing));
		setF(e, "luma_key", l.lumaKey / 255);
		const Look d;
		const Look &cc = l.correctionOn ? l : d;
		setV4(e, "lift", cc.lift[0], cc.lift[1], cc.lift[2], cc.lift[3]);
		setV4(e, "gamma", cc.gamma[0], cc.gamma[1], cc.gamma[2], cc.gamma[3]);
		setV4(e, "gain", cc.gain[0], cc.gain[1], cc.gain[2], cc.gain[3]);
		setF(e, "hue", cc.hue * float(M_PI) / 180.0f);
		setF(e, "cc_saturation", cc.ccSaturation);
		setF(e, "has_extra", haveKey ? 1 : 0);
		gs_effect_set_texture_srgb(gs_effect_get_param_by_name(e, "extra"),
					   haveKey ? gs_texrender_get_texture(keyTr) : gs_texrender_get_texture(tr[0]));
		int at = 0;
		auto run = [&](const char *tech) {
			if (pass(e, tech, gs_texrender_get_texture(tr[at]), tr[1 - at], cx, cy))
				at = 1 - at;
		};
		run("Colour");
		for (const Effect &fx : l.effects) {
			if (!fx.on || fx.strength <= 0)
				continue;
			setV4(e, "area", fx.crop[0], fx.crop[1], fx.crop[2], fx.crop[3]);
			setF(e, "strength", fx.strength);
			if (fx.type == Effect::Type::Blur) {
				const float px = fx.strength * fx.strength * 80.0f * float(cy) / 1080.0f + 1.0f;
				// 크게 흐릴 때 줄무늬가 생기지 않게 두 번
				for (float r : {px, px * 0.4f}) {
					setV2(e, "direction", r / float(cx), 0);
					run("Blur");
					setV2(e, "direction", 0, r / float(cy));
					run("Blur");
				}
				continue;
			}
			const EffectTexture *t = find(fx.file);
			if (!t || !t->texture)
				continue;
			if (fx.type == Effect::Type::Lut) {
				gs_effect_set_texture(gs_effect_get_param_by_name(e, "lut"), t->texture);
				setF(e, "lut_size", float(t->size));
				run("Lut");
			} else {
				gs_effect_set_texture(gs_effect_get_param_by_name(e, "extra"), t->texture);
				run("Mask");
			}
		}
		result = gs_texrender_get_texture(tr[at]);
		return result != nullptr;
	}

	void render()
	{
		Look l;
		OBSSourceAutoRelease keySource;
		bool skip;
		{
			std::lock_guard lock(mutex);
			skip = neutral && !key;
			if (!skip) {
				if (!fresh)
					l = look;
				keySource = obs_weak_source_get_source(key);
			}
		}
		if (skip || busy) { // busy: 키 입력이 자기 자신을 다시 그리는 경우
			obs_source_skip_video_filter(self);
			return;
		}
		if (!fresh) {
			busy = true;
			fresh = build(l, keySource);
			busy = false;
		}
		if (!fresh) {
			obs_source_skip_video_filter(self);
			return;
		}
		drawFinal(result, cx, cy, obs_get_base_effect(OBS_EFFECT_DEFAULT), "Draw");
	}
};

void registerLook()
{
	static bool registered = false;
	if (registered)
		return;
	registered = true;
	obs_source_info info = {};
	info.id = kLookId;
	info.type = OBS_SOURCE_TYPE_FILTER;
	info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_SRGB;
	info.get_name = [](void *) -> const char * { return "GOYO Picture"; };
	info.create = [](obs_data_t *, obs_source_t *self) -> void * {
		auto *f = new LookFilter();
		f->self = self;
		return f;
	};
	info.destroy = [](void *data) { delete static_cast<LookFilter *>(data); };
	info.video_tick = [](void *data, float) { static_cast<LookFilter *>(data)->fresh = false; };
	info.video_render = [](void *data, gs_effect_t *) { static_cast<LookFilter *>(data)->render(); };
	obs_register_source(&info);
}

// ---------------------------------------------------------------- 소스 "goyo_view"

std::mutex gPreviewMutex;
OBSWeakSourceAutoRelease gPreview;

struct View {
	obs_source_t *self = nullptr;
	picture::ViewMode mode = picture::ViewMode::Source;
	std::mutex mutex;
	OBSSource target; // mutex. obs_source_add_active_child 한 상태
	float crop[4] = {0, 0, 1, 1};
	Border border;
	// 그래픽 스레드
	gs_effect_t *shader = nullptr;
	gs_texrender_t *tr = nullptr;
	bool busy = false;
	std::atomic<bool> cached{false}; // Nested
	bool fresh = false;              // tr에 이번 프레임의 화면이 있다

	~View()
	{
		obs_enter_graphics();
		gs_texrender_destroy(tr);
		gs_effect_destroy(shader);
		obs_leave_graphics();
	}

	OBSSource current()
	{
		std::lock_guard lock(mutex);
		return target;
	}

	void size(uint32_t &w, uint32_t &h)
	{
		float W, H;
		canvasSize(W, H);
		std::lock_guard lock(mutex);
		w = uint32_t(std::max(1.0f, std::round((crop[2] - crop[0]) * W)));
		h = uint32_t(std::max(1.0f, std::round((crop[3] - crop[1]) * H)));
	}

	// 장면 안의 장면. 크기는 늘 화면 크기
	void renderNested()
	{
		const OBSSource source = current();
		if (!source)
			return;
		// busy: 키 입력이 자기 자신을 다시 그리는 경우 (화면 처리 필터가 멈춰 준다)
		if (!cached || busy) {
			obs_source_video_render(source);
			return;
		}
		float W, H;
		canvasSize(W, H);
		if (!fresh) {
			if (!tr)
				tr = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
			busy = true;
			fresh = renderTo(tr, uint32_t(W), uint32_t(H), W, H, source);
			busy = false;
		}
		if (fresh)
			drawFinal(gs_texrender_get_texture(tr), uint32_t(W), uint32_t(H), obs_get_base_effect(OBS_EFFECT_DEFAULT), "Draw");
	}

	void render()
	{
		if (mode == picture::ViewMode::Nested) {
			renderNested();
			return;
		}
		if (busy)
			return; // 프리뷰 입력이 프리뷰에 올라간 경우
		float W, H;
		canvasSize(W, H);
		OBSSource source;
		float c[4];
		Border b;
		{
			std::lock_guard lock(mutex);
			source = target;
			std::copy(std::begin(crop), std::end(crop), c);
			b = border;
		}
		if (mode == picture::ViewMode::Output) {
			obs_render_main_texture_src_color_only(); // 바로 앞 프레임의 출력
			return;
		}
		if (mode == picture::ViewMode::Preview) {
			std::lock_guard lock(gPreviewMutex);
			OBSSourceAutoRelease s = obs_weak_source_get_source(gPreview);
			source = s.Get();
		}
		if (!source)
			return;
		busy = true;
		const bool plain = c[0] <= 0 && c[1] <= 0 && c[2] >= 1 && c[3] >= 1 && b.thickness <= 0 && b.radius <= 0;
		if (plain) {
			obs_source_video_render(source);
		} else {
			if (!shader)
				shader = createShader();
			if (!tr)
				tr = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
			uint32_t w, h;
			size(w, h);
			if (shader && renderTo(tr, uint32_t(W), uint32_t(H), W, H, source)) {
				setV4(shader, "area", c[0], c[1], c[2], c[3]);
				setV2(shader, "box", float(w), float(h));
				setF(shader, "border", b.thickness);
				setF(shader, "radius", b.radius * float(std::min(w, h)) / 2.0f);
				vec4 col = rgb(b.colour), lin;
				vec4_from_rgba_srgb(&lin, 0xFF000000u | (b.colour >> 16 & 255) | (b.colour & 0xFF00) | (b.colour & 255) << 16);
				(void)col;
				setV4(shader, "border_colour", lin.x, lin.y, lin.z, 1);
				drawFinal(gs_texrender_get_texture(tr), w, h, shader, "Box");
			}
		}
		busy = false;
	}
};

void registerView()
{
	static bool registered = false;
	if (registered)
		return;
	registered = true;
	obs_source_info info = {};
	info.id = picture::kViewId;
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_COMPOSITE | OBS_SOURCE_SRGB;
	info.get_name = [](void *) -> const char * { return "GOYO View"; };
	info.create = [](obs_data_t *settings, obs_source_t *self) -> void * {
		auto *v = new View();
		v->self = self;
		const std::string mode = obs_data_get_string(settings, "mode");
		v->mode = mode == "output" ? picture::ViewMode::Output
			  : mode == "preview" ? picture::ViewMode::Preview
			  : mode == "silent"  ? picture::ViewMode::Silent
			  : mode == "nested"  ? picture::ViewMode::Nested
					      : picture::ViewMode::Source;
		return v;
	};
	info.destroy = [](void *data) { delete static_cast<View *>(data); };
	info.get_width = [](void *data) -> uint32_t {
		uint32_t w, h;
		static_cast<View *>(data)->size(w, h);
		return w;
	};
	info.get_height = [](void *data) -> uint32_t {
		uint32_t w, h;
		static_cast<View *>(data)->size(w, h);
		return h;
	};
	info.video_tick = [](void *data, float) { static_cast<View *>(data)->fresh = false; }; // 그리기와 같은 스레드
	info.video_render = [](void *data, gs_effect_t *) { static_cast<View *>(data)->render(); };
	info.enum_active_sources = [](void *data, obs_source_enum_proc_t cb, void *param) {
		auto *v = static_cast<View *>(data);
		if (OBSSource t = v->current())
			cb(v->self, t, param);
	};
	info.enum_all_sources = info.enum_active_sources;
	// 보여 주는 입력의 소리도 함께 (다른 곳에서도 나오는 소리는 libobs가 한 번만 섞는다)
	info.audio_render = [](void *data, uint64_t *ts, obs_source_audio_mix *out, uint32_t mixers, size_t channels,
			       size_t) -> bool {
		auto *v = static_cast<View *>(data);
		OBSSource t = v->mode == picture::ViewMode::Silent ? OBSSource() : v->current();
		if (!t || obs_source_audio_pending(t))
			return false;
		const uint64_t when = obs_source_get_audio_timestamp(t);
		if (!when)
			return false;
		obs_source_audio_mix child;
		obs_source_get_audio_mix(t, &child);
		for (size_t mix = 0; mix < MAX_AUDIO_MIXES; ++mix) {
			if (!(mixers & (1u << mix)))
				continue;
			for (size_t ch = 0; ch < channels; ++ch)
				std::memcpy(out->output[mix].data[ch], child.output[mix].data[ch], AUDIO_OUTPUT_FRAMES * sizeof(float));
		}
		*ts = when;
		return true;
	};
	obs_register_source(&info);
}

View *viewOf(obs_source_t *s)
{
	return s && std::strcmp(obs_source_get_id(s), picture::kViewId) == 0 ? static_cast<View *>(obs_obj_get_data(s)) : nullptr;
}

} // namespace

namespace picture {

obs_source_t *createLook()
{
	registerLook();
	return obs_source_create_private(kLookId, "GOYO Picture", nullptr);
}

void setLook(obs_source_t *filter, const Look &look)
{
	if (!filter)
		return;
	auto *f = static_cast<LookFilter *>(obs_obj_get_data(filter));
	f->prepare(look.effects);
	std::lock_guard lock(f->mutex);
	f->look = look;
	f->neutral = look.isNeutral();
}

void setKeySource(obs_source_t *filter, obs_source_t *key)
{
	if (!filter)
		return;
	auto *f = static_cast<LookFilter *>(obs_obj_get_data(filter));
	std::lock_guard lock(f->mutex);
	f->key = key ? obs_source_get_weak_source(key) : nullptr;
}

obs_source_t *createView(const char *name, ViewMode mode)
{
	registerView();
	OBSDataAutoRelease s = obs_data_create();
	obs_data_set_string(s, "mode", mode == ViewMode::Output ? "output" : mode == ViewMode::Preview ? "preview" : mode == ViewMode::Silent ? "silent" : mode == ViewMode::Nested ? "nested" : "");
	return obs_source_create_private(kViewId, name, s);
}

bool contains(obs_source_t *tree, obs_source_t *what)
{
	if (!tree || !what)
		return false;
	std::pair<obs_source_t *, bool> found{what, tree == what};
	obs_source_enum_full_tree(
		tree,
		[](obs_source_t *, obs_source_t *child, void *param) {
			auto *f = static_cast<std::pair<obs_source_t *, bool> *>(param);
			if (child == f->first)
				f->second = true;
		},
		&found);
	return found.second;
}

bool setViewTarget(obs_source_t *view, obs_source_t *target)
{
	View *v = viewOf(view);
	if (!v)
		return false;
	OBSSource old = v->current();
	if (old == target)
		return true;
	const bool ok = !target || obs_source_add_active_child(view, target);
	{
		std::lock_guard lock(v->mutex);
		v->target = ok ? target : nullptr;
	}
	if (old)
		obs_source_remove_active_child(view, old);
	return ok;
}

void setViewCached(obs_source_t *view, bool cached)
{
	if (View *v = viewOf(view))
		v->cached = cached;
}

void setViewStyle(obs_source_t *view, const float crop[4], const Border &border)
{
	View *v = viewOf(view);
	if (!v)
		return;
	std::lock_guard lock(v->mutex);
	std::copy(crop, crop + 4, v->crop);
	v->border = border;
}

void setPreviewSource(obs_source_t *source)
{
	std::lock_guard lock(gPreviewMutex);
	gPreview = source ? obs_source_get_weak_source(source) : nullptr;
}

std::vector<uint8_t> grab(obs_source_t *source, uint32_t cx, uint32_t cy)
{
	const uint32_t w = source ? obs_source_get_width(source) : 0, h = source ? obs_source_get_height(source) : 0;
	if (!w || !h)
		return {};
	std::vector<uint8_t> out;
	obs_enter_graphics();
	gs_texrender_t *tr = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	gs_stagesurf_t *stage = gs_stagesurface_create(cx, cy, GS_RGBA);
	if (renderTo(tr, cx, cy, float(w), float(h), source)) {
		gs_stage_texture(stage, gs_texrender_get_texture(tr));
		uint8_t *data = nullptr;
		uint32_t line = 0;
		if (gs_stagesurface_map(stage, &data, &line)) {
			out.resize(size_t(cx) * cy * 4);
			for (uint32_t y = 0; y < cy; ++y)
				std::memcpy(out.data() + size_t(y) * cx * 4, data + size_t(y) * line, size_t(cx) * 4);
			gs_stagesurface_unmap(stage);
		}
	}
	gs_stagesurface_destroy(stage);
	gs_texrender_destroy(tr);
	obs_leave_graphics();
	return out;
}

uint32_t pickColour(obs_source_t *source, double x, double y)
{
	constexpr int W = 960, H = 540;
	const auto px = grab(source, W, H);
	if (px.empty())
		return 0;
	const int cx = std::clamp(int(x * W), 1, W - 2), cy = std::clamp(int(y * H), 1, H - 2);
	int sum[3] = {};
	for (int dy = -1; dy <= 1; ++dy)
		for (int dx = -1; dx <= 1; ++dx)
			for (int c = 0; c < 3; ++c)
				sum[c] += px[size_t(((cy + dy) * W + cx + dx) * 4 + c)];
	return uint32_t(sum[0] / 9) << 16 | uint32_t(sum[1] / 9) << 8 | uint32_t(sum[2] / 9);
}

void autoStretch(obs_source_t *source, Look &look)
{
	const auto px = grab(source, 160, 90);
	if (px.empty())
		return;
	std::vector<int> y;
	for (size_t i = 0; i < px.size(); i += 4)
		if (px[i + 3] > 200)
			y.push_back(int(px[i] * 0.2126 + px[i + 1] * 0.7152 + px[i + 2] * 0.0722));
	if (y.size() < 100)
		return;
	std::sort(y.begin(), y.end());
	const int lo = y[y.size() / 100], hi = y[y.size() * 99 / 100];
	if (hi - lo < 16)
		return; // 거의 한 가지 색이면 늘리지 않는다
	look.blackStretch = float(lo);
	look.whiteStretch = float(hi);
}

void autoCorrect(obs_source_t *source, Look &look)
{
	const auto px = grab(source, 160, 90);
	float lift[3], gain[3];
	for (int c = 0; c < 3; ++c) {
		std::vector<uint8_t> v;
		for (size_t i = 0; i < px.size(); i += 4)
			if (px[i + 3] > 200)
				v.push_back(px[i + size_t(c)]);
		if (v.size() < 100)
			return;
		std::sort(v.begin(), v.end());
		const float lo = float(v[v.size() / 100]) / 255.0f, hi = float(v[v.size() * 99 / 100]) / 255.0f;
		if (hi - lo < 0.1f)
			return;
		// 셰이더: 나온 색 = c × gain + lift × (1 − c). lo → 0, hi → 1이 되게
		gain[c] = std::min(1.5f, (1.0f - lo) / (hi - lo));
		lift[c] = std::max(-0.25f, -lo / (hi - lo));
	}
	std::copy_n(lift, 3, look.lift);
	std::copy_n(gain, 3, look.gain);
	look.lift[3] = 0;
	look.gain[3] = 1;
	look.correctionOn = true;
}

void autoWhiteBalance(obs_source_t *source, Look &look)
{
	const auto px = grab(source, 160, 90);
	double sum[3] = {};
	size_t n = 0;
	for (size_t i = 0; i < px.size(); i += 4) {
		const int mx = std::max({px[i], px[i + 1], px[i + 2]}), mn = std::min({px[i], px[i + 1], px[i + 2]});
		// 너무 어둡거나 밝은 곳, 색이 진한 곳은 빼고 회색에 가까운 곳만 본다
		if (px[i + 3] < 200 || mx < 40 || mn > 250 || mx - mn > 90)
			continue;
		for (int c = 0; c < 3; ++c)
			sum[c] += px[i + size_t(c)];
		++n;
	}
	if (n < 50)
		return;
	const double mean = (sum[0] + sum[1] + sum[2]) / 3.0 / double(n);
	look.red = float(std::round(mean - sum[0] / double(n)));
	look.green = float(std::round(mean - sum[1] / double(n)));
	look.blue = float(std::round(mean - sum[2] / double(n)));
}

} // namespace picture
} // namespace goyo::core
