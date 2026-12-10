// SPDX-License-Identifier: GPL-2.0-or-later
// 렌더링 방식은 OBS Studio 프론트엔드의 RenderMain / RenderProgram 과 같다.
#include "core/VideoMonitor.h"
#include "core/Input.h"
#include "core/MultiView.h"

#include <graphics/vec4.h>

namespace goyo::core {

namespace {

// frontend/utility/display-helpers.hpp 의 GetScaleAndCenterPos 와 같은 계산
void scaleAndCenter(int baseCX, int baseCY, int windowCX, int windowCY, int &x, int &y, int &cx, int &cy)
{
	const double windowAspect = double(windowCX) / double(windowCY);
	const double baseAspect = double(baseCX) / double(baseCY);

	if (windowAspect > baseAspect) {
		cx = int(double(windowCY) * baseAspect);
		cy = windowCY;
	} else {
		cx = windowCX;
		cy = int(double(windowCX) / baseAspect);
	}
	x = windowCX / 2 - cx / 2;
	y = windowCY / 2 - cy / 2;
}

// EBU R 95 기준 세이프 영역
constexpr float kActionSafe = 0.035f;
constexpr float kGraphicsSafe = 0.05f;

} // namespace

VideoMonitor::VideoMonitor(Mode mode) : mode_(mode) {}

VideoMonitor::~VideoMonitor()
{
	destroy();
}

bool VideoMonitor::create(void *nativeView, uint32_t cx, uint32_t cy)
{
	if (display_)
		return true;
	if (!nativeView || cx == 0 || cy == 0)
		return false;

	gs_init_data info = {};
	info.cx = cx;
	info.cy = cy;
	info.format = GS_BGRA;
	info.zsformat = GS_ZS_NONE;
#if defined(_WIN32)
	info.window.hwnd = nativeView;
#elif defined(__APPLE__)
	info.window.view = (id)nativeView;
#endif

	// 배경은 완전한 검정. 다른 색은 맥의 OpenGL이 바로 다음 그리기에 따라 다르게 칠한다 (D-089)
	display_ = obs_display_create(&info, 0xFF000000);
	if (!display_)
		return false;
	obs_display_add_draw_callback(display_, &VideoMonitor::draw, this);
	return true;
}

void VideoMonitor::destroy()
{
	if (!display_)
		return;
	// 콜백을 먼저 떼어 렌더 스레드가 이 객체를 더 이상 쓰지 않게 한다
	obs_display_remove_draw_callback(display_, &VideoMonitor::draw, this);
	obs_display_destroy(display_);
	display_ = nullptr;
}

void VideoMonitor::resize(uint32_t cx, uint32_t cy)
{
	if (display_ && cx > 0 && cy > 0)
		obs_display_resize(display_, cx, cy);
}

void VideoMonitor::updateColorSpace()
{
	if (display_)
		obs_display_update_color_space(display_);
}

void VideoMonitor::setInput(Input *input, bool tile)
{
	OBSSource next = !input ? nullptr : tile ? input->monitorSource() : input->source();
	std::lock_guard lock(sourceMutex_);
	source_ = next;
}

void VideoMonitor::setSource(obs_source_t *source)
{
	OBSSource next = source;
	std::lock_guard lock(sourceMutex_);
	source_ = next;
}

bool VideoMonitor::mapToCanvas(double px, double py, uint32_t cx, uint32_t cy, double &x, double &y)
{
	obs_video_info ovi;
	if (!obs_get_video_info(&ovi) || cx == 0 || cy == 0)
		return false;
	// draw()와 같은 계산으로 그림 영역을 구한다
	int vx, vy, vcx, vcy;
	scaleAndCenter(int(ovi.base_width), int(ovi.base_height), int(cx), int(cy), vx, vy, vcx, vcy);
	if (vcx <= 0 || vcy <= 0)
		return false;
	x = (px - vx) * double(ovi.base_width) / double(vcx);
	y = (py - vy) * double(ovi.base_height) / double(vcy);
	return x >= 0 && y >= 0 && x <= ovi.base_width && y <= ovi.base_height;
}

void VideoMonitor::draw(void *param, uint32_t cx, uint32_t cy)
{
	auto *self = static_cast<VideoMonitor *>(param);

	obs_video_info ovi;
	if (!obs_get_video_info(&ovi))
		return;
	if (self->canvasCX_ > 0 && self->canvasCY_ > 0) {
		ovi.base_width = self->canvasCX_;
		ovi.base_height = self->canvasCY_;
	}

	int x, y, vcx, vcy;
	scaleAndCenter(int(ovi.base_width), int(ovi.base_height), int(cx), int(cy), x, y, vcx, vcy);
	if (self->mode_ == Mode::Multi) {
		if (MultiView *view = self->multi_)
			view->draw(x, y, vcx, vcy);
		return;
	}

	gs_viewport_push();
	gs_projection_push();

	const float zoom = self->viewZoom_;
	const float W = float(ovi.base_width), H = float(ovi.base_height);
	const float mx = (W / zoom - W) / 2.0f, my = (H / zoom - H) / 2.0f;
	gs_ortho(-mx, W + mx, -my, H + my, -100.0f, 100.0f);
	gs_set_viewport(x, y, vcx, vcy);

	if (self->mode_ == Mode::ProgramOutput) {
		obs_render_main_texture_src_color_only();
	} else {
		OBSSource source;
		{
			std::lock_guard lock(self->sourceMutex_);
			source = self->source_;
		}
		if (source)
			obs_source_video_render(source);
	}
	gs_load_vertexbuffer(nullptr);

	if (self->safeAreas_)
		self->drawSafeAreas(W, H);
	if (self->shortsGuides_)
		self->drawShortsGuides(W, H);
	std::optional<Placement> outline;
	{
		std::lock_guard lock(self->sourceMutex_);
		outline = self->outline_;
	}
	if (outline)
		self->drawOutline(*outline, W, H, zoom);
	if (zoom < 1.0f)
		self->drawOutline(Placement(), W, H, zoom); // 화면 경계

	gs_projection_pop();
	gs_viewport_pop();
}

void VideoMonitor::drawShortsGuides(float W, float H)
{
	// YouTube 쇼츠 앱이 영상 위에 그리는 곳 (대략): 위 상태 줄, 오른쪽 단추 줄, 아래 채널 · 제목 · 채팅 입력
	gs_effect_t *solid = obs_get_base_effect(OBS_EFFECT_SOLID);
	gs_eparam_t *colorParam = gs_effect_get_param_by_name(solid, "color");
	auto fill = [&](float l, float t, float r, float b) {
		gs_render_start(true);
		gs_vertex2f(l * W, t * H);
		gs_vertex2f(r * W, t * H);
		gs_vertex2f(l * W, b * H);
		gs_vertex2f(r * W, b * H);
		gs_render_stop(GS_TRISTRIP);
	};
	auto line = [&](float l, float t, float r, float b) {
		gs_render_start(true);
		gs_vertex2f(l * W, t * H);
		gs_vertex2f(r * W, t * H);
		gs_vertex2f(r * W, b * H);
		gs_vertex2f(l * W, b * H);
		gs_vertex2f(l * W, t * H);
		gs_render_stop(GS_LINESTRIP);
	};
	struct vec4 color;
	vec4_set(&color, 1.0f, 0.2f, 0.35f, 0.16f);
	gs_effect_set_vec4(colorParam, &color);
	while (gs_effect_loop(solid, "Solid")) {
		fill(0.0f, 0.0f, 1.0f, 0.075f);
		fill(0.0f, 0.80f, 1.0f, 1.0f);
		fill(0.855f, 0.42f, 1.0f, 0.80f);
	}
	vec4_set(&color, 1.0f, 0.3f, 0.45f, 0.75f);
	gs_effect_set_vec4(colorParam, &color);
	while (gs_effect_loop(solid, "Solid")) {
		line(0.0f, 0.0f, 1.0f, 0.075f);
		line(0.0f, 0.80f, 1.0f, 1.0f);
		line(0.855f, 0.42f, 1.0f, 0.80f);
	}
}

void VideoMonitor::drawSafeAreas(float baseCX, float baseCY)
{
	gs_effect_t *solid = obs_get_base_effect(OBS_EFFECT_SOLID);
	gs_eparam_t *colorParam = gs_effect_get_param_by_name(solid, "color");

	auto rect = [&](float inset) {
		const float l = baseCX * inset, t = baseCY * inset;
		const float r = baseCX - l, b = baseCY - t;
		gs_render_start(true);
		gs_vertex2f(l, t);
		gs_vertex2f(r, t);
		gs_vertex2f(r, b);
		gs_vertex2f(l, b);
		gs_vertex2f(l, t);
		gs_render_stop(GS_LINESTRIP);
	};

	struct vec4 color;
	vec4_set(&color, 0.85f, 0.85f, 0.85f, 0.8f);
	gs_effect_set_vec4(colorParam, &color);
	while (gs_effect_loop(solid, "Solid")) {
		rect(kActionSafe);
		rect(kGraphicsSafe);
	}
}

void VideoMonitor::setOutline(const Placement *place)
{
	std::lock_guard lock(sourceMutex_);
	outline_ = place ? std::optional<Placement>(*place) : std::nullopt;
}

bool VideoMonitor::toCanvas(double px, double py, uint32_t cx, uint32_t cy, double &x, double &y) const
{
	obs_video_info ovi;
	mapToCanvas(px, py, cx, cy, x, y);
	if (!obs_get_video_info(&ovi))
		return false;
	const double w = ovi.base_width, h = ovi.base_height, zoom = viewZoom_;
	x = (x - w / 2) / zoom + w / 2;
	y = (y - h / 2) / zoom + h / 2;
	return x >= 0 && y >= 0 && x <= w && y <= h;
}

void VideoMonitor::drawOutline(const Placement &p, float W, float H, float zoom)
{
	gs_effect_t *solid = obs_get_base_effect(OBS_EFFECT_SOLID);
	struct vec4 color;
	vec4_set(&color, 0.1f, 1.0f, 0.2f, 1.0f);
	gs_effect_set_vec4(gs_effect_get_param_by_name(solid, "color"), &color);
	const float zx = p.zoom * p.zoomX, zy = p.zoom * p.zoomY;
	const float l = (p.crop[0] - 0.5f) * W * zx, t = (p.crop[1] - 0.5f) * H * zy;
	const float r = (p.crop[2] - 0.5f) * W * zx, b = (p.crop[3] - 0.5f) * H * zy;
	const float th = 5.0f / zoom;
	gs_matrix_push();
	gs_matrix_translate3f(W / 2 * (1 + p.panX), H / 2 * (1 - p.panY), 0);
	gs_matrix_rotaa4f(0, 0, 1, p.rotate * 3.14159265f / 180.0f);
	while (gs_effect_loop(solid, "Solid")) {
		const float boxes[4][4] = {{l, t, r - l, th}, {l, b - th, r - l, th}, {l, t, th, b - t}, {r - th, t, th, b - t}};
		for (const auto &q : boxes) {
			if (q[2] < 1 || q[3] < 1)
				continue;
			gs_matrix_push();
			gs_matrix_translate3f(q[0], q[1], 0);
			gs_draw_sprite(nullptr, 0, uint32_t(q[2]), uint32_t(q[3]));
			gs_matrix_pop();
		}
	}
	gs_matrix_pop();
}

} // namespace goyo::core
