// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/SlideshowSource.h"

#include "core/Slides.h"

#include <util/platform.h>
#include <util/threading.h>

#include <QImage>

#include <algorithm>

namespace goyo::core::slideshow {

// 읽기 스레드가 image를 채우고, 그래픽 스레드가 texture로 올린다
struct Slide {
	int index = 0;
	uint64_t generation = 0;
	QImage image;
	gs_texture_t *texture = nullptr;
	uint32_t cx = 0, cy = 0;

	~Slide()
	{
		if (!texture)
			return;
		obs_enter_graphics();
		gs_texture_destroy(texture);
		obs_leave_graphics();
	}
};

namespace {

// 두 장(a = 이전, b = 지금)을 한 번에 그린다. rect = 화면 안의 그림 위치(0~1), shift = 장 전체를 옮긴 거리,
// wipe = b가 보이는 x 범위. 결과는 알파를 곱한 값
const char *kShader = R"(
uniform float4x4 ViewProj;
uniform texture2d image_a;
uniform texture2d image_b;
uniform float4 rect_a;
uniform float4 rect_b;
uniform float shift_a;
uniform float shift_b;
uniform float weight_a;
uniform float weight_b;
uniform float wipe_from;
uniform float wipe_to;
uniform float cover;
uniform float border;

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

float4 PSDraw(VertInOut vert_in) : TARGET
{
	float2 pa = float2(vert_in.uv.x - shift_a, vert_in.uv.y);
	float2 pb = float2(vert_in.uv.x - shift_b, vert_in.uv.y);
	float2 ua = (pa - rect_a.xy) / rect_a.zw;
	float2 ub = (pb - rect_b.xy) / rect_b.zw;
	float4 ca = image_a.Sample(def_sampler, ua);
	float4 cb = image_b.Sample(def_sampler, ub);
	ca = float4(ca.rgb * ca.a, ca.a) * inside(ua);
	cb = float4(cb.rgb * cb.a, cb.a) * inside(ub);
	float page_a = inside(pa);
	float page_b = inside(pb) * step(wipe_from, vert_in.uv.x) * step(vert_in.uv.x, wipe_to);
	ca = float4(ca.rgb, max(ca.a, border)) * page_a;
	cb = float4(cb.rgb, max(cb.a, border)) * page_b;
	return ca * weight_a * (1.0 - cover * page_b) + cb * weight_b;
}

technique Draw
{
	pass
	{
		vertex_shader = VSDefault(vert_in);
		pixel_shader  = PSDraw(vert_in);
	}
}
)";

void canvasSize(uint32_t &cx, uint32_t &cy)
{
	obs_video_info ovi = {};
	cx = 1920;
	cy = 1080;
	if (obs_get_video_info(&ovi)) {
		cx = ovi.base_width;
		cy = ovi.base_height;
	}
}

// 비율을 지키며 화면 가운데에 놓았을 때의 위치 (0~1)
vec4 fitRect(const Slide *s)
{
	vec4 r;
	vec4_set(&r, 0, 0, 1, 1);
	if (!s || !s->cx || !s->cy)
		return r;
	uint32_t cx, cy;
	canvasSize(cx, cy);
	const float scale = std::min(float(cx) / float(s->cx), float(cy) / float(s->cy));
	const float w = float(s->cx) * scale / float(cx), h = float(s->cy) * scale / float(cy);
	vec4_set(&r, (1.0f - w) / 2.0f, (1.0f - h) / 2.0f, w, h);
	return r;
}

// 가운데를 남기고 num:den 비율로 자른다
QImage cropTo(const QImage &image, int num, int den)
{
	const int w = std::min(image.width(), image.height() * num / den);
	const int h = std::min(image.height(), image.width() * den / num);
	return image.copy((image.width() - w) / 2, (image.height() - h) / 2, w, h);
}

} // namespace

Show::Show(obs_data_t *settings)
{
	update(settings);
	obs_enter_graphics();
	const uint8_t zero[4] = {0, 0, 0, 0};
	const uint8_t *data = zero;
	blank_ = gs_texture_create(1, 1, GS_RGBA, 1, &data, 0);
	char *error = nullptr;
	shader_ = gs_effect_create(kShader, "goyo_slideshow.effect", &error);
	obs_leave_graphics();
	if (!shader_)
		blog(LOG_ERROR, "[slides] 셰이더를 만들지 못함: %s", error ? error : "");
	bfree(error);
	loader_ = std::thread([this]() {
		os_set_thread_name("goyo-slideshow");
		loadLoop();
	});
}

Show::~Show()
{
	{
		std::lock_guard lock(mutex_);
		quit_ = true;
	}
	wake_.notify_all();
	if (loader_.joinable())
		loader_.join();
	obs_enter_graphics();
	gs_texture_destroy(blank_);
	gs_effect_destroy(shader_);
	obs_leave_graphics();
}

void Show::update(obs_data_t *settings)
{
	std::vector<std::string> files;
	OBSDataArrayAutoRelease array = obs_data_get_array(settings, "files");
	for (size_t i = 0, n = obs_data_array_count(array); i < n; ++i) {
		OBSDataAutoRelease item = obs_data_array_item(array, i);
		files.emplace_back(obs_data_get_string(item, "value"));
	}
	const std::string effect = obs_data_get_string(settings, "effect");
	const std::string aspectKey = obs_data_get_string(settings, "aspect");
	const Aspect aspect = aspectKey == "16:9" ? Aspect::Wide : aspectKey == "4:3" ? Aspect::Standard : Aspect::Original;
	std::vector<SlidePtr> dropped;
	{
		std::lock_guard lock(mutex_);
		if (aspect != aspect_) {
			aspect_ = aspect;
			dropCacheLocked(dropped); // 읽을 때 자른다
		}
		if (files != files_) {
			files_ = std::move(files);
			dropCacheLocked(dropped);
			target_ = std::clamp(target_, 0, std::max(0, int(files_.size()) - 1));
		}
		effect_ = effect == "cut" ? Effect::Cut
			  : effect == "slide" ? Effect::Slide
			  : effect == "wipe"  ? Effect::Wipe
					      : Effect::Fade;
		interval_ = float(std::max<long long>(100, obs_data_get_int(settings, "interval_ms"))) / 1000.0f;
		duration_ = float(std::max<long long>(0, obs_data_get_int(settings, "effect_ms"))) / 1000.0f;
		borders_ = obs_data_get_bool(settings, "black_borders");
		loop_ = obs_data_get_bool(settings, "loop");
		const bool on = obs_data_get_bool(settings, "auto");
		if (on != autoSetting_) {
			autoSetting_ = on;
			auto_ = on;
			resetTimer_ = true;
		}
	}
	wake_.notify_all();
}

void Show::dropCacheLocked(std::vector<SlidePtr> &dropped)
{
	++generation_;
	for (auto &[i, s] : cache_)
		dropped.push_back(std::move(s));
	cache_.clear();
}

void Show::invalidate()
{
	std::vector<SlidePtr> dropped;
	{
		std::lock_guard lock(mutex_);
		dropCacheLocked(dropped);
	}
	wake_.notify_all();
}

bool Show::stepLocked(int delta)
{
	const int n = int(files_.size());
	if (n < 1)
		return false;
	int next = target_ + delta;
	if (next < 0 || next >= n) {
		if (!loop_)
			return false;
		next = (next + n) % n;
	}
	backward_ = delta < 0;
	target_ = next;
	resetTimer_ = true;
	return true;
}

void Show::step(int delta)
{
	{
		std::lock_guard lock(mutex_);
		stepLocked(delta);
	}
	wake_.notify_all();
}

void Show::goTo(int index)
{
	{
		std::lock_guard lock(mutex_);
		if (index < 0 || index >= int(files_.size()) || index == target_)
			return;
		backward_ = index < target_;
		target_ = index;
		resetTimer_ = true;
	}
	wake_.notify_all();
}

int Show::index() const
{
	std::lock_guard lock(mutex_);
	return target_;
}

int Show::count() const
{
	std::lock_guard lock(mutex_);
	return int(files_.size());
}

std::vector<std::string> Show::files() const
{
	std::lock_guard lock(mutex_);
	return files_;
}

bool Show::isAuto() const
{
	std::lock_guard lock(mutex_);
	return auto_;
}

void Show::setAuto(bool on)
{
	{
		std::lock_guard lock(mutex_);
		// 마지막 장에서 멈춘 뒤 다시 켜면 첫 장부터
		if (on && !loop_ && !files_.empty() && target_ == int(files_.size()) - 1) {
			target_ = 0;
			backward_ = false;
		}
		auto_ = on;
		resetTimer_ = true;
	}
	wake_.notify_all();
}

std::vector<int> Show::wantedLocked() const
{
	std::vector<int> wanted;
	const int n = int(files_.size());
	if (n < 1)
		return wanted;
	for (int i : {target_, (target_ + 1) % n, (target_ + n - 1) % n})
		if (std::find(wanted.begin(), wanted.end(), i) == wanted.end())
			wanted.push_back(i);
	return wanted;
}

void Show::loadLoop()
{
	std::unique_lock lock(mutex_);
	while (!quit_) {
		const std::vector<int> wanted = wantedLocked();
		// 앞뒤 한 장씩만 남기고 버린다
		std::vector<SlidePtr> dropped;
		for (auto it = cache_.begin(); it != cache_.end();) {
			if (std::find(wanted.begin(), wanted.end(), it->first) == wanted.end()) {
				dropped.push_back(std::move(it->second));
				it = cache_.erase(it);
			} else {
				++it;
			}
		}
		if (!dropped.empty()) {
			lock.unlock();
			dropped.clear(); // 그래픽 컨텍스트에 들어가므로 잠금 밖에서
			lock.lock();
			continue;
		}
		const auto it = std::find_if(wanted.begin(), wanted.end(), [this](int i) { return !cache_.count(i); });
		if (it == wanted.end()) {
			wake_.wait(lock);
			continue;
		}
		auto slide = std::make_shared<Slide>();
		slide->index = *it;
		slide->generation = generation_;
		const std::string path = files_[size_t(*it)];
		const Aspect aspect = aspect_;
		lock.unlock();
		uint32_t cx, cy;
		canvasSize(cx, cy);
		// 자를 때는 잘려 나갈 위아래까지 읽어야 또렷하다 (4:3이면 1920×1440)
		QImage image = slides::loadImage(path, int(cx), int(aspect == Aspect::Original ? cy : cx));
		if (aspect == Aspect::Wide && !image.isNull())
			image = cropTo(image, 16, 9);
		// 4:3에 가까운 것(A4 등)은 4:3에서 자르지 않고 다 보여 준다
		else if (aspect == Aspect::Standard && !image.isNull() && !slides::isNear43(image.width(), image.height()))
			image = cropTo(image, 4, 3);
		if (!image.isNull() && (image.width() > int(cx) || image.height() > int(cy)))
			image = image.scaled(int(cx), int(cy), Qt::KeepAspectRatio, Qt::SmoothTransformation);
		slide->image = image.convertToFormat(QImage::Format_RGBA8888);
		if (slide->image.isNull())
			blog(LOG_WARNING, "[slides] 그림을 읽지 못함: %s", path.c_str());
		lock.lock();
		if (slide->generation == generation_)
			cache_[slide->index] = std::move(slide);
	}
}

void Show::tick(float seconds)
{
	SlidePtr next;
	bool wakeLoader = false;
	bool empty = false;
	Effect effect;
	float duration;
	bool backward;
	{
		std::lock_guard lock(mutex_);
		if (resetTimer_) {
			resetTimer_ = false;
			elapsed_ = 0.0f;
		}
		empty = files_.empty();
		const bool arrived = current_ && current_->index == target_ && current_->generation == generation_;
		if (arrived) {
			// 간격은 장이 나타나기 시작한 때부터 잰다 (효과 시간 포함)
			elapsed_ += seconds;
			if (auto_ && !previous_ && elapsed_ >= interval_) {
				if (stepLocked(1))
					wakeLoader = true;
				else
					auto_ = false; // 마지막 장
			}
		}
		if (!current_ || current_->index != target_ || current_->generation != generation_)
			if (const auto it = cache_.find(target_); it != cache_.end())
				next = it->second;
		effect = effect_;
		duration = duration_;
		backward = backward_;
		drawBorders_ = borders_;
	}
	if (wakeLoader)
		wake_.notify_all();

	if (previous_) {
		progress_ += seconds / activeDuration_;
		if (progress_ >= 1.0f)
			previous_.reset();
	}
	if (empty && current_) {
		previous_.reset();
		current_.reset();
	}
	if (next) {
		if (!next->texture && !next->image.isNull()) {
			const uint8_t *data = next->image.constBits();
			next->cx = uint32_t(next->image.width());
			next->cy = uint32_t(next->image.height());
			obs_enter_graphics();
			next->texture = gs_texture_create(next->cx, next->cy, GS_RGBA, 1, &data, 0);
			obs_leave_graphics();
			next->image = QImage();
		}
		// 전환 중에 또 넘기면 하던 전환은 끝난 것으로 하고 새로 시작한다
		previous_ = effect != Effect::Cut && duration > 0.0f ? current_ : nullptr;
		current_ = next;
		activeEffect_ = effect;
		activeDuration_ = duration;
		activeBackward_ = backward;
		progress_ = 0.0f;
		elapsed_ = 0.0f;
	}
}

void Show::render()
{
	if (!shader_ || !current_)
		return;
	uint32_t cx, cy;
	canvasSize(cx, cy);
	const float t = previous_ ? std::clamp(progress_, 0.0f, 1.0f) : 1.0f;
	float shiftA = 0, shiftB = 0, weightA = previous_ ? 1.0f : 0.0f, weightB = 1, wipeFrom = -1, wipeTo = 2, cover = 0;
	if (previous_) {
		switch (activeEffect_) {
		case Effect::Cut:
			break;
		case Effect::Fade:
			weightA = 1.0f - t;
			weightB = t;
			break;
		case Effect::Slide:
			shiftA = activeBackward_ ? t : -t;
			shiftB = activeBackward_ ? t - 1.0f : 1.0f - t;
			cover = 1;
			break;
		case Effect::Wipe:
			if (activeBackward_)
				wipeFrom = 1.0f - t;
			else
				wipeTo = t;
			cover = 1;
			break;
		}
	}
	const vec4 rectA = fitRect(previous_.get()), rectB = fitRect(current_.get());
	auto param = [this](const char *name) { return gs_effect_get_param_by_name(shader_, name); };

	const bool srgb = gs_framebuffer_srgb_enabled();
	gs_enable_framebuffer_srgb(true);
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
	gs_effect_set_texture_srgb(param("image_a"), previous_ && previous_->texture ? previous_->texture : blank_);
	gs_effect_set_texture_srgb(param("image_b"), current_->texture ? current_->texture : blank_);
	gs_effect_set_vec4(param("rect_a"), &rectA);
	gs_effect_set_vec4(param("rect_b"), &rectB);
	gs_effect_set_float(param("shift_a"), shiftA);
	gs_effect_set_float(param("shift_b"), shiftB);
	gs_effect_set_float(param("weight_a"), weightA);
	gs_effect_set_float(param("weight_b"), weightB);
	gs_effect_set_float(param("wipe_from"), wipeFrom);
	gs_effect_set_float(param("wipe_to"), wipeTo);
	gs_effect_set_float(param("cover"), cover);
	gs_effect_set_float(param("border"), drawBorders_ ? 1.0f : 0.0f);
	while (gs_effect_loop(shader_, "Draw"))
		gs_draw_sprite(nullptr, 0, cx, cy);
	gs_blend_state_pop();
	gs_enable_framebuffer_srgb(srgb);
}

Show *showOf(obs_source_t *source)
{
	return source ? static_cast<Show *>(obs_obj_get_data(source)) : nullptr;
}

void registerSource()
{
	static bool registered = false;
	if (registered)
		return;
	registered = true;

	obs_source_info info = {};
	info.id = kSourceId;
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_SRGB;
	info.get_name = [](void *) -> const char * { return "GOYO 슬라이드쇼"; };
	info.create = [](obs_data_t *settings, obs_source_t *) -> void * { return new Show(settings); };
	info.destroy = [](void *data) { delete static_cast<Show *>(data); };
	info.update = [](void *data, obs_data_t *settings) { static_cast<Show *>(data)->update(settings); };
	info.get_width = [](void *) -> uint32_t {
		uint32_t cx, cy;
		canvasSize(cx, cy);
		return cx;
	};
	info.get_height = [](void *) -> uint32_t {
		uint32_t cx, cy;
		canvasSize(cx, cy);
		return cy;
	};
	info.video_tick = [](void *data, float seconds) { static_cast<Show *>(data)->tick(seconds); };
	info.video_render = [](void *data, gs_effect_t *) { static_cast<Show *>(data)->render(); };
	info.icon_type = OBS_ICON_TYPE_SLIDESHOW;
	obs_register_source(&info);
}

} // namespace goyo::core::slideshow
