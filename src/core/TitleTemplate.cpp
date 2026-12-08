// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/TitleTemplate.h"

#include "core/TitleDesign.h"

#include <obs.hpp>
#include <graphics/vec4.h>

#include <map>
#include <memory>
#include <mutex>

namespace goyo::core::titles {

namespace {

// ---- 색 (0xAABBGGRR) ----
constexpr uint32_t kPurple = 0xFFF53D6D;    // design.png 강조 보라 #6D3DF5
constexpr uint32_t kWhiteBar = 0xFFF8F4F4;  // #F4F4F8
constexpr uint32_t kDarkText = 0xFF1C1515;  // #15151C
constexpr uint32_t kDarkBar = 0xF5241C1B;   // #1B1C24, 96% (libobs는 선형 공간에서 섞으므로 90%면 배경이 많이 비침)
constexpr uint32_t kWhite = 0xFFFFFFFF;
constexpr uint32_t kSubGray = 0xFFD4C8C8;   // #C8C8D4

#if defined(_WIN32)
constexpr const char *kFontFace = "Malgun Gothic";
#else
constexpr const char *kFontFace = "Apple SD Gothic Neo";
#endif

// ---- 템플릿 구성 요소 (1920x1080 기준 좌표) ----
enum class Role { Accent, Bar, AccentText, BarText, Fixed };
enum class Align { Left, Center, Right };

struct Element {
	bool text = false;
	float x = 0, y = 0, w = 0, h = 0;
	float skew = 0; // 도형: 윗변을 오른쪽으로 민 거리 (평행사변형)
	Role role = Role::Accent;
	uint32_t fixedColor = 0;
	std::string field; // 글자: 필드 키
	int fontSize = 32;
	bool bold = true;
	Align align = Align::Left;
};

Element box(float x, float y, float w, float h, Role role, float skew = 0, uint32_t fixed = 0)
{
	Element e;
	e.x = x, e.y = y, e.w = w, e.h = h, e.skew = skew, e.role = role, e.fixedColor = fixed;
	return e;
}

Element text(float x, float y, float w, float h, const char *field, int size, Role role, bool bold = true,
	     Align align = Align::Left, uint32_t fixed = 0)
{
	Element e;
	e.text = true;
	e.x = x, e.y = y, e.w = w, e.h = h, e.field = field, e.fontSize = size, e.role = role, e.bold = bold,
	e.align = align, e.fixedColor = fixed;
	return e;
}

struct TemplateDef {
	TemplateInfo info;
	std::vector<Element> elements; // 그리는 순서 (앞 = 아래)
};

const std::vector<TemplateDef> &defs()
{
	static const std::vector<TemplateDef> list = [] {
		std::vector<TemplateDef> v;
		// 1) design.png "07 자막 · 로고"의 로워서드: 기울어진 보라 태그 + 흰 띠 + 오른쪽 사선 3줄
		v.push_back({{"lower_third",
			      "Lower Third (Tag + Headline)",
			      "Show name tag and a one line headline",
			      {{"tag", "Tag", "GOYO LIVE TALK"}, {"title", "Headline", "Live from the venue"}},
			      {kPurple, kWhiteBar, kWhite, kDarkText}},
			     {box(150, 812, 330, 54, Role::Accent, 16), text(178, 812, 286, 54, "tag", 30, Role::AccentText),
			      box(120, 866, 780, 86, Role::Bar, 22), text(162, 866, 700, 86, "title", 46, Role::BarText),
			      box(906, 866, 18, 86, Role::Accent, 22), box(934, 866, 18, 86, Role::Accent, 22),
			      box(962, 866, 18, 86, Role::Accent, 22)}});
		// 2) 이름·직함: 어두운 띠 + 왼쪽 강조 줄
		v.push_back({{"name_caption",
			      "Name and Description",
			      "Two lines: name and description",
			      {{"name", "Name", "Firstname Lastname"}, {"role", "Description", "Description"}},
			      {kPurple, kDarkBar, kWhite, kWhite}},
			     {box(120, 838, 12, 124, Role::Accent), box(132, 838, 660, 124, Role::Bar),
			      text(166, 846, 600, 66, "name", 50, Role::BarText),
			      text(166, 910, 600, 44, "role", 30, Role::Fixed, false, Align::Left, kSubGray)}});
		// 3) 하단 공지 띠: 화면 아래 전체 폭
		v.push_back({{"ticker",
			      "Bottom Banner",
			      "Full width label and message at the bottom",
			      {{"label", "Label", "NOTICE"}, {"text", "Message", "Enter your message here"}},
			      {kPurple, kDarkBar, kWhite, kWhite}},
			     {box(0, 990, 1920, 60, Role::Bar), box(0, 990, 230, 60, Role::Accent),
			      text(0, 990, 230, 60, "label", 32, Role::AccentText, true, Align::Center),
			      text(262, 990, 1620, 60, "text", 32, Role::BarText, false)}});
		// 4) 스코어: 왼쪽 위
		v.push_back({{"score",
			      "ScoreBoard",
			      "Two teams with scores and game information",
			      {{"team_a", "Team A", "HOME"},
			       {"score_a", "Score A", "0"},
			       {"team_b", "Team B", "AWAY"},
			       {"score_b", "Score B", "0"},
			       {"info", "Information", "1Q 10:00"}},
			      {kPurple, kDarkBar, kWhite, kWhite}},
			     {box(60, 50, 600, 64, Role::Bar), text(80, 50, 190, 64, "team_a", 32, Role::BarText),
			      box(280, 50, 72, 64, Role::Accent),
			      text(280, 50, 72, 64, "score_a", 38, Role::AccentText, true, Align::Center),
			      box(368, 50, 72, 64, Role::Accent),
			      text(368, 50, 72, 64, "score_b", 38, Role::AccentText, true, Align::Center),
			      text(450, 50, 190, 64, "team_b", 32, Role::BarText, true, Align::Right),
			      box(60, 114, 600, 40, Role::Bar, 0),
			      text(60, 114, 600, 40, "info", 24, Role::Fixed, false, Align::Center, kSubGray)}});
		// 5) 모서리 문구: 오른쪽 위 기울어진 태그
		v.push_back({{"corner_tag",
			      "Corner Bug",
			      "Small tag in the top right corner (LIVE etc.)",
			      {{"text", "Text", "LIVE"}},
			      {kPurple, kDarkBar, kWhite, kWhite}},
			     {box(1620, 50, 240, 56, Role::Accent, 14),
			      text(1630, 50, 220, 56, "text", 30, Role::AccentText, true, Align::Center)}});
		return v;
	}();
	return list;
}

const TemplateDef *findDef(const std::string &id)
{
	for (const TemplateDef &d : defs())
		if (d.info.id == id)
			return &d;
	return nullptr;
}

uint32_t colorFor(const Element &e, obs_data_t *settings)
{
	switch (e.role) {
	case Role::Accent:
		return uint32_t(obs_data_get_int(settings, "accent"));
	case Role::Bar:
		return uint32_t(obs_data_get_int(settings, "bar"));
	case Role::AccentText:
		return uint32_t(obs_data_get_int(settings, "accent_text"));
	case Role::BarText:
		return uint32_t(obs_data_get_int(settings, "bar_text"));
	case Role::Fixed:
		break;
	}
	return e.fixedColor;
}

// ---- 도형 소스 goyo_shape: 단색 사각형/평행사변형 (color_source_v3와 같은 sRGB 처리) ----
struct Shape {
	uint32_t width = 0, height = 0;
	float skew = 0;
	vec4 color{}, colorSrgb{};
};

void shapeUpdate(void *data, obs_data_t *settings)
{
	auto *s = static_cast<Shape *>(data);
	s->width = uint32_t(obs_data_get_int(settings, "width"));
	s->height = uint32_t(obs_data_get_int(settings, "height"));
	s->skew = float(obs_data_get_double(settings, "skew"));
	const uint32_t color = uint32_t(obs_data_get_int(settings, "color"));
	vec4_from_rgba(&s->color, color);
	vec4_from_rgba_srgb(&s->colorSrgb, color);
}

void shapeRender(void *data, gs_effect_t *)
{
	auto *s = static_cast<Shape *>(data);
	if (!s->width || !s->height)
		return;
	const bool linear = gs_get_linear_srgb() || s->color.w < 1.0f; // 반투명은 선형 경로로 섞는다
	const bool previous = gs_framebuffer_srgb_enabled();
	gs_enable_framebuffer_srgb(linear);

	gs_effect_t *solid = obs_get_base_effect(OBS_EFFECT_SOLID);
	gs_effect_set_vec4(gs_effect_get_param_by_name(solid, "color"), linear ? &s->colorSrgb : &s->color);
	const float w = float(s->width), h = float(s->height), k = s->skew;
	while (gs_effect_loop(solid, "Solid")) {
		// 평행사변형 = 삼각형 2개 (k = 0이면 사각형)
		gs_render_start(true);
		gs_vertex2f(k, 0);
		gs_vertex2f(w, 0);
		gs_vertex2f(0, h);
		gs_vertex2f(w, 0);
		gs_vertex2f(w - k, h);
		gs_vertex2f(0, h);
		gs_render_stop(GS_TRIS);
	}
	gs_enable_framebuffer_srgb(previous);
}

// ---- 템플릿 소스 goyo_title_template ----
struct Title {
	obs_source_t *self = nullptr;
	std::mutex mutex; // 장면 포인터: 렌더 스레드(그리기·열거)와 메인 스레드(update)가 함께 씀
	OBSScene scene;
	std::string templateId;
	uint32_t width = 1920, height = 1080;
	// 바꿀 수 있는 하위 소스 (템플릿이 같을 때 제자리 갱신용)
	std::vector<std::pair<const Element *, OBSSource>> parts;
	// 직접 만든 디자인 (D-075). 처음 쓸 때 만든다. custom이면 이 그림을 그리고, 첫 그림이 될 때까지는 앞의 장면을 그린다
	std::unique_ptr<DesignLayer> layer;
	bool custom = false;
	// 움직임 (D-077): 메인 스레드가 정하고 렌더 스레드가 시간을 잰다
	WholeMotion whole;
	Motion in, out;
	QRectF box;
	int outTotalMs = 0;
	Phase phase = Phase::Rest;
	bool started = false; // phase가 바뀐 뒤 첫 화면이 지났는지
	uint64_t phaseNs = 0, tickerNs = 0, nowNs = 0;
	Playback playback() const
	{
		const auto ms = [this](uint64_t from) { return nowNs > from ? double(nowNs - from) / 1e6 : 0.0; };
		return {phase, started ? ms(phaseNs) : 0.0, started || phase == Phase::Out ? ms(tickerNs) : 0.0};
	}
};

obs_data_t *textSettings(const Element &e, obs_data_t *settings, float scale)
{
	obs_data_t *s = obs_data_create();
	OBSDataAutoRelease font = obs_data_create();
	obs_data_set_string(font, "face", kFontFace);
	obs_data_set_string(font, "style", e.bold ? "Bold" : "Regular");
	obs_data_set_int(font, "size", int(float(e.fontSize) * scale + 0.5f));
	obs_data_set_int(font, "flags", e.bold ? OBS_FONT_BOLD : 0);
	obs_data_set_obj(s, "font", font);
	obs_data_set_string(s, "text", fieldText(settings, e.field).c_str());
	const uint32_t color = colorFor(e, settings);
	obs_data_set_int(s, "color1", color);
	obs_data_set_int(s, "color2", color);
	obs_data_set_bool(s, "outline", false);
	obs_data_set_bool(s, "drop_shadow", false);
	return s;
}

obs_data_t *shapeSettings(const Element &e, obs_data_t *settings, float scale)
{
	obs_data_t *s = obs_data_create();
	obs_data_set_int(s, "width", int(e.w * scale + 0.5f));
	obs_data_set_int(s, "height", int(e.h * scale + 0.5f));
	obs_data_set_double(s, "skew", double(e.skew * scale));
	obs_data_set_int(s, "color", colorFor(e, settings));
	return s;
}

void canvas(uint32_t &cx, uint32_t &cy)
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

// 메인 스레드: 템플릿 장면을 새로 만든다
void rebuild(Title *t, obs_data_t *settings, const TemplateDef &def)
{
	uint32_t cx, cy;
	canvas(cx, cy);
	const float scale = float(cx) / 1920.0f;
	const float scaleY = float(cy) / 1080.0f;

	OBSSceneAutoRelease scene = obs_scene_create_private("goyo_title_scene");
	std::vector<std::pair<const Element *, OBSSource>> parts;
	for (const Element &e : def.elements) {
		OBSDataAutoRelease s = e.text ? textSettings(e, settings, scale) : shapeSettings(e, settings, scale);
		OBSSourceAutoRelease src = obs_source_create_private(e.text ? "text_ft2_source_v2" : kShapeId,
								     e.text ? "title_text" : "title_shape", s);
		if (!src)
			continue;
		obs_sceneitem_t *item = obs_scene_add(scene, src);
		vec2 pos;
		vec2_set(&pos, e.x * scale, e.y * scaleY);
		obs_sceneitem_set_alignment(item, OBS_ALIGN_LEFT | OBS_ALIGN_TOP);
		obs_sceneitem_set_pos(item, &pos);
		if (e.text) {
			// 상자 안에 넣기: 길면 줄이고(MAX_ONLY), 짧으면 정렬대로 놓는다 (세로는 가운데)
			obs_sceneitem_set_bounds_type(item, OBS_BOUNDS_MAX_ONLY);
			obs_sceneitem_set_bounds_alignment(item, e.align == Align::Center  ? OBS_ALIGN_CENTER
								: e.align == Align::Right ? OBS_ALIGN_RIGHT
											  : OBS_ALIGN_LEFT);
			vec2 bounds;
			vec2_set(&bounds, e.w * scale, e.h * scaleY);
			obs_sceneitem_set_bounds(item, &bounds);
		}
		parts.emplace_back(&e, OBSSource(src.Get()));
	}

	OBSScene old;
	{
		std::lock_guard lock(t->mutex);
		old = t->scene;
		t->scene = scene.Get();
		t->templateId = def.info.id;
		t->width = cx;
		t->height = cy;
		t->parts = std::move(parts);
	}
	// 화면에 나와 있으면 새 장면도 활성/표시 상태로 (OBS 전환 소스와 같은 방식)
	obs_source_add_active_child(t->self, obs_scene_get_source(scene));
	if (old)
		obs_source_remove_active_child(t->self, obs_scene_get_source(old));
}

void titleUpdate(void *data, obs_data_t *settings)
{
	auto *t = static_cast<Title *>(data);
	{
		const Design d = designOf(settings);
		std::lock_guard lock(t->mutex);
		t->in = d.in;
		t->out = d.out;
		t->box = boundsOf(d);
		t->outTotalMs = d.totalMs(Phase::Out);
	}
	if (isCustom(settings)) {
		uint32_t w, h;
		canvas(w, h);
		std::lock_guard lock(t->mutex);
		const bool first = !t->layer && !t->scene; // 입력을 만드는 중 (렌더 스레드가 아님)
		if (!t->layer)
			t->layer = std::make_unique<DesignLayer>();
		t->layer->set(designOf(settings), QSize(int(w), int(h)), first);
		t->custom = true;
		t->width = w;
		t->height = h;
		return;
	}
	{
		std::lock_guard lock(t->mutex);
		t->custom = false;
	}
	std::string id = obs_data_get_string(settings, "template");
	const TemplateDef *def = findDef(id);
	if (!def)
		def = &defs().front();
	uint32_t cx, cy;
	canvas(cx, cy);
	bool same;
	{
		std::lock_guard lock(t->mutex);
		same = t->scene && t->templateId == def->info.id && t->width == cx && t->height == cy;
	}
	if (!same) {
		rebuild(t, settings, *def);
		return;
	}
	// 같은 템플릿: 글자·색만 제자리에서 고친다 (글꼴을 다시 읽지 않도록 바뀐 것만)
	const float scale = float(cx) / 1920.0f;
	std::vector<std::pair<const Element *, OBSSource>> parts;
	{
		std::lock_guard lock(t->mutex);
		parts = t->parts;
	}
	for (auto &[e, src] : parts) {
		OBSDataAutoRelease want = e->text ? textSettings(*e, settings, scale) : shapeSettings(*e, settings, scale);
		OBSDataAutoRelease have = obs_source_get_settings(src);
		const bool changed = e->text ? (std::string(obs_data_get_string(have, "text")) !=
							obs_data_get_string(want, "text") ||
						obs_data_get_int(have, "color1") != obs_data_get_int(want, "color1"))
					     : obs_data_get_int(have, "color") != obs_data_get_int(want, "color");
		if (changed)
			obs_source_update(src, want);
	}
}

void *titleCreate(obs_data_t *settings, obs_source_t *source)
{
	auto *t = new Title;
	t->self = source;
	t->tickerNs = t->nowNs = obs_get_video_frame_time();
	proc_handler_add(obs_source_get_proc_handler(source), "void goyo_title_play(int phase)",
			 [](void *data, calldata_t *cd) {
				 auto *t = static_cast<Title *>(data);
				 std::lock_guard lock(t->mutex);
				 t->phase = Phase(calldata_int(cd, "phase"));
				 t->started = false;
			 },
			 t);
	titleUpdate(t, settings);
	return t;
}

void titleDestroy(void *data)
{
	auto *t = static_cast<Title *>(data);
	{
		std::lock_guard lock(t->mutex);
		t->parts.clear();
		t->scene = nullptr;
	}
	delete t;
}

void titleRender(void *data, gs_effect_t *)
{
	auto *t = static_cast<Title *>(data);
	{
		std::lock_guard lock(t->mutex);
		const Playback pb = t->playback();
		if (pb.phase == Phase::Out && pb.ms >= t->outTotalMs)
			return; // 다 나갔다. 다시 올리거나(In) 내린 뒤(Rest)에 보인다
		const auto content = [&] {
			if (t->custom && t->layer && t->layer->draw(pb))
				return;
			if (t->scene)
				obs_source_video_render(obs_scene_get_source(t->scene));
		};
		t->whole.draw(t->in, t->out, pb, t->box, QSize(int(t->width), int(t->height)), content);
	}
}

void titleTick(void *data, float)
{
	auto *t = static_cast<Title *>(data);
	std::lock_guard lock(t->mutex);
	t->nowNs = obs_get_video_frame_time();
	if (!t->started) {
		t->started = true;
		t->phaseNs = t->nowNs;
		if (t->phase != Phase::Out)
			t->tickerNs = t->nowNs; // 올릴 때마다 처음부터 흐른다
	}
}

void titleEnum(void *data, obs_source_enum_proc_t cb, void *param)
{
	auto *t = static_cast<Title *>(data);
	OBSScene scene;
	{
		std::lock_guard lock(t->mutex);
		scene = t->scene;
	}
	if (scene)
		cb(t->self, obs_scene_get_source(scene), param);
}

uint32_t titleWidth(void *data)
{
	return static_cast<Title *>(data)->width;
}

uint32_t titleHeight(void *data)
{
	return static_cast<Title *>(data)->height;
}

} // namespace

Design designOf(obs_data_t *settings)
{
	Design d;
	if (isCustom(settings)) {
		if (!fromJson(obs_data_get_string(settings, "design"), d))
			d = plainText({});
		d.in = motionOf(settings, Phase::In); // 자막 편집 창에서 바꾼 값
		d.out = motionOf(settings, Phase::Out);
		for (Object &o : d.objects)
			if (o.type == Object::Type::Text && obs_data_has_user_value(settings, ("f_" + o.key).c_str()))
				o.text = fieldText(settings, o.key);
		return d;
	}
	const TemplateDef *def = findDef(obs_data_get_string(settings, "template"));
	if (!def)
		def = &defs().front();
	d.name = def->info.name;
	d.in = motionOf(settings, Phase::In);
	d.out = motionOf(settings, Phase::Out);
	int boxes = 0;
	for (const Element &e : def->elements) {
		Object o;
		o.x = e.x, o.y = e.y, o.w = e.w, o.h = e.h;
		o.color = colorFor(e, settings);
		if (e.text) {
			o.key = e.field; // 같은 글자 칸 이름을 쓰면 디자인을 바꿔도 글자가 남는다
			o.name = e.field;
			for (const Field &f : def->info.fields)
				if (f.key == e.field)
					o.name = f.label;
			o.text = fieldText(settings, e.field);
			o.size = e.fontSize;
			o.bold = e.bold;
			o.align = e.align == Align::Center ? Object::Align::Center : e.align == Align::Right ? Object::Align::Right : Object::Align::Left;
		} else {
			o.type = Object::Type::Box;
			o.key = d.newKey();
			o.name = "Rectangle " + std::to_string(++boxes);
			o.slant = int(e.skew);
		}
		d.objects.push_back(std::move(o));
	}
	return d;
}

const std::vector<TemplateInfo> &templates()
{
	static const std::vector<TemplateInfo> list = [] {
		std::vector<TemplateInfo> v;
		for (const TemplateDef &d : defs())
			v.push_back(d.info);
		return v;
	}();
	return list;
}

const TemplateInfo *find(const std::string &id)
{
	for (const TemplateInfo &t : templates())
		if (t.id == id)
			return &t;
	return nullptr;
}

obs_data_t *defaultSettings(const std::string &id)
{
	const TemplateInfo *info = find(id);
	if (!info)
		info = &templates().front();
	obs_data_t *s = obs_data_create();
	obs_data_set_string(s, "template", info->id.c_str());
	for (const Field &f : info->fields)
		setFieldText(s, f.key, f.defaultText);
	obs_data_set_int(s, "accent", info->colors.accent);
	obs_data_set_int(s, "bar", info->colors.bar);
	obs_data_set_int(s, "accent_text", info->colors.accentText);
	obs_data_set_int(s, "bar_text", info->colors.barText);
	setMotion(s, Phase::In, {});
	setMotion(s, Phase::Out, {});
	return s;
}

std::string fieldText(obs_data_t *settings, const std::string &key)
{
	return obs_data_get_string(settings, ("f_" + key).c_str());
}

void setFieldText(obs_data_t *settings, const std::string &key, const std::string &text)
{
	obs_data_set_string(settings, ("f_" + key).c_str(), text.c_str());
}

void registerSources()
{
	static bool registered = false;
	if (registered)
		return;
	registered = true;

	obs_source_info shape = {};
	shape.id = kShapeId;
	shape.type = OBS_SOURCE_TYPE_INPUT;
	shape.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_SRGB | OBS_SOURCE_CAP_DISABLED;
	shape.get_name = [](void *) -> const char * { return "GOYO 도형"; };
	shape.create = [](obs_data_t *settings, obs_source_t *) -> void * {
		auto *s = new Shape;
		shapeUpdate(s, settings);
		return s;
	};
	shape.destroy = [](void *data) { delete static_cast<Shape *>(data); };
	shape.update = shapeUpdate;
	shape.video_render = shapeRender;
	shape.get_width = [](void *data) { return static_cast<Shape *>(data)->width; };
	shape.get_height = [](void *data) { return static_cast<Shape *>(data)->height; };
	obs_register_source(&shape);

	obs_source_info title = {};
	title.id = kSourceId;
	title.type = OBS_SOURCE_TYPE_INPUT;
	title.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_SRGB;
	title.get_name = [](void *) -> const char * { return "GOYO 자막 템플릿"; };
	title.create = titleCreate;
	title.destroy = titleDestroy;
	title.update = titleUpdate;
	title.video_render = titleRender;
	title.video_tick = titleTick;
	title.enum_active_sources = titleEnum;
	title.enum_all_sources = titleEnum;
	title.get_width = titleWidth;
	title.get_height = titleHeight;
	obs_register_source(&title);
}

} // namespace goyo::core::titles
