// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/MultiView.h"

#include "core/AudioMeter.h"
#include "core/Studio.h"

#include <graphics/vec4.h>

#include <QFont>
#include <QFontMetrics>
#include <QImage>
#include <QPainter>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace goyo::core {

namespace multiview {

namespace {
constexpr const char *kLayoutKeys[kLayoutCount] = {"8", "14", "2", "1", "legacy"};
}

Settings::Settings()
{
	for (int i = 0; i < kMaxSlots; ++i)
		places[size_t(i)].number = i + 1;
}

OBSDataAutoRelease Settings::save() const
{
	OBSDataAutoRelease d = obs_data_create();
	obs_data_set_string(d, "layout", kLayoutKeys[int(layout)]);
	obs_data_set_bool(d, "title_top", titleTop);
	obs_data_set_bool(d, "input_titles", inputTitles);
	obs_data_set_int(d, "meter_bus", meterBus);
	obs_data_set_int(d, "mix", mix);
	obs_data_set_bool(d, "inputs_only", inputsOnly);
	obs_data_set_bool(d, "click_select", clickSelect);
	OBSDataArrayAutoRelease list = obs_data_array_create();
	for (const Slot &s : places) {
		OBSDataAutoRelease o = obs_data_create();
		obs_data_set_string(o, "type", s.type.c_str());
		obs_data_set_int(o, "number", s.number);
		obs_data_array_push_back(list, o);
	}
	obs_data_set_array(d, "slots", list);
	return d;
}

Settings Settings::load(obs_data_t *d)
{
	Settings s;
	if (!d)
		return s;
	for (int i = 0; i < kLayoutCount; ++i)
		if (std::strcmp(obs_data_get_string(d, "layout"), kLayoutKeys[i]) == 0)
			s.layout = Layout(i);
	obs_data_set_default_bool(d, "title_top", true);
	s.titleTop = obs_data_get_bool(d, "title_top");
	s.inputTitles = obs_data_get_bool(d, "input_titles");
	s.meterBus = std::clamp(int(obs_data_get_int(d, "meter_bus")), 0, AudioMixer::kBusCount - 1);
	s.mix = std::clamp(int(obs_data_get_int(d, "mix")), 1, Input::kMaxMixes + 1);
	s.inputsOnly = obs_data_get_bool(d, "inputs_only");
	s.clickSelect = obs_data_get_bool(d, "click_select");
	OBSDataArrayAutoRelease list = obs_data_get_array(d, "slots");
	for (size_t i = 0; i < std::min(obs_data_array_count(list), size_t(kMaxSlots)); ++i) {
		OBSDataAutoRelease o = obs_data_array_item(list, i);
		Input::Kind kind;
		const char *type = obs_data_get_string(o, "type");
		s.places[i].type = Input::kindFromKey(type, kind) ? type : "";
		s.places[i].number = std::max(1, int(obs_data_get_int(o, "number")));
	}
	return s;
}

std::vector<Cell> cells(Layout layout, bool inputsOnly)
{
	std::vector<QRectF> r;
	const auto grid = [&](int columns, int rows, double top, double height) {
		for (int y = 0; y < rows; ++y)
			for (int x = 0; x < columns; ++x)
				r.emplace_back(double(x) / columns, top + height * y / rows, 1.0 / columns, height / rows);
	};
	switch (layout) {
	case Layout::Eight:
	case Layout::Legacy:
		grid(2, 1, 0, 0.5);
		grid(4, 2, 0.5, 0.5);
		break;
	case Layout::Sixteen:
		grid(4, 4, 0, 1);
		break;
	case Layout::Four:
		grid(2, 2, 0, 1);
		break;
	case Layout::Single:
		grid(1, 1, 0, 1);
		inputsOnly = true;
		break;
	}
	std::vector<Cell> out;
	for (size_t i = 0; i < r.size(); ++i) {
		Cell c;
		c.rect = r[i];
		if (!inputsOnly && i < 2)
			c.role = i == 0 ? Cell::Role::Preview : Cell::Role::Output;
		else
			c.slot = int(i) - (inputsOnly ? 0 : 2);
		out.push_back(c);
	}
	return out;
}

int slotCount(const Settings &s)
{
	int n = 0;
	for (const Cell &c : cells(s.layout, s.inputsOnly))
		n += c.role == Cell::Role::Slot;
	return n;
}

Input *inputFor(const Slot &slot, const std::vector<std::unique_ptr<Input>> &inputs)
{
	Input::Kind want;
	const bool byType = Input::kindFromKey(slot.type.c_str(), want);
	int n = 0;
	for (const auto &in : inputs) {
		// 예전 글자 입력(Title)과 자막 입력(Template)은 같은 "Title"
		const Input::Kind kind = in->kind() == Input::Kind::Template ? Input::Kind::Title : in->kind();
		if ((!byType || kind == want) && ++n == slot.number)
			return in.get();
	}
	return nullptr;
}

const std::vector<std::pair<const char *, const char *>> &slotTypes()
{
	using K = Input::Kind;
	static const std::vector<std::pair<const char *, const char *>> types = {
		{"", "Input"},
		{Input::kindKey(K::Camera), "Camera"},
		{Input::kindKey(K::Media), "Video"},
		{Input::kindKey(K::List), "List"},
		{Input::kindKey(K::Image), "Image"},
		{Input::kindKey(K::Photos), "Photos"},
		{Input::kindKey(K::PowerPoint), "PowerPoint"},
		{Input::kindKey(K::Title), "Title"},
		{Input::kindKey(K::Browser), "Browser"},
		{Input::kindKey(K::Screen), "Desktop Capture"},
		{Input::kindKey(K::Srt), "SRT"},
		{Input::kindKey(K::Color), "Colour"},
		{Input::kindKey(K::Audio), "Audio"},
		{Input::kindKey(K::Virtual), "Virtual"},
		{Input::kindKey(K::Mix), "Mix"},
	};
	return types;
}

} // namespace multiview

using multiview::Cell;
using multiview::Layout;

namespace {

constexpr uint32_t kTitleColour = 0x293038;
constexpr float kMinDb = -60.0f;

void solid(float x, float y, float w, float h, uint32_t rgb)
{
	if (w < 0.5f || h < 0.5f)
		return;
	gs_effect_t *e = obs_get_base_effect(OBS_EFFECT_SOLID);
	vec4 c;
	vec4_set(&c, float(rgb >> 16 & 255) / 255, float(rgb >> 8 & 255) / 255, float(rgb & 255) / 255, 1);
	gs_effect_set_vec4(gs_effect_get_param_by_name(e, "color"), &c);
	gs_matrix_push();
	gs_matrix_translate3f(x, y, 0);
	gs_matrix_scale3f(w, h, 1);
	while (gs_effect_loop(e, "Solid"))
		gs_draw_sprite(nullptr, 0, 1, 1);
	gs_matrix_pop();
}

// 믹서 미터와 같은 색 · 눈금 (-60~0 dB)
void meterBar(float x, float y, float w, float h, float db)
{
	solid(x, y, w, h, 0x050506);
	static constexpr struct {
		float from, to;
		uint32_t colour;
	} parts[] = {{kMinDb, -20, 0x3dd14a}, {-20, -12, 0xe6d22e}, {-12, -6, 0xf59e0b}, {-6, 0, 0xe53935}};
	for (const auto &p : parts) {
		const float top = std::min(db, p.to);
		if (top > p.from)
			solid(x, y + h * top / kMinDb, w, h * (p.from - top) / kMinDb, p.colour);
	}
}

// 화면 픽셀에 맞춘 칸
QRect pixels(const QRectF &r, int cx, int cy)
{
	const int l = int(std::lround(r.left() * cx)), t = int(std::lround(r.top() * cy));
	return QRect(l, t, int(std::lround(r.right() * cx)) - l, int(std::lround(r.bottom() * cy)) - t);
}

} // namespace

struct MultiView::Texture {
	gs_texture_t *texture = nullptr;
	explicit Texture(const QImage &image)
	{
		const uint8_t *data = image.constBits();
		obs_enter_graphics();
		texture = gs_texture_create(uint32_t(image.width()), uint32_t(image.height()), GS_RGBA, 1, &data, 0);
		obs_leave_graphics();
	}
	~Texture()
	{
		obs_enter_graphics();
		gs_texture_destroy(texture);
		obs_leave_graphics();
	}
};

MultiView::MultiView(Studio &studio, int index) : studio_(studio), index_(index) {}

MultiView::~MultiView() = default;

std::shared_ptr<MultiView::Texture> MultiView::titleFor(Title &t, const QString &text, uint32_t colour, int width, int height)
{
	if (t.texture && t.text == text && t.colour == colour && t.width == width && t.height == height)
		return t.texture;
	t.text = text;
	t.colour = colour;
	t.width = width;
	t.height = height;
	t.texture = nullptr;
	if (width < 4 || height < 4)
		return nullptr;
	QImage im(width, height, QImage::Format_RGBA8888);
	im.fill(QColor::fromRgb(colour));
	{
		QPainter p(&im);
		QFont f;
		f.setPixelSize(std::max(6, int(height * 0.62)));
		f.setBold(true);
		p.setFont(f);
		p.setPen(Qt::white);
		const QRect box = im.rect().adjusted(height / 3, 0, -height / 3, 0);
		p.drawText(box, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine,
			   QFontMetrics(f).elidedText(text, Qt::ElideRight, box.width()));
	}
	t.texture = std::make_shared<Texture>(im);
	return t.texture;
}

void MultiView::update(const Buses &buses, uint32_t previewColour, uint32_t outputColour)
{
	const multiview::Settings &s = studio_.multiView(index_);
	const std::vector<Cell> cells = multiview::cells(s.layout, s.inputsOnly);
	int width, height;
	{
		std::lock_guard lock(mutex_);
		width = width_;
		height = height_;
	}
	channels_.resize(cells.size());
	// 큰 칸과 작은 칸의 색은 고른 Mix를 따른다. 지워진 Mix면 비운다
	Input *mix = nullptr;
	const Switcher *sw = studio_.mixByNumber(s.mix, &mix);
	Input *preview = sw ? sw->preview() : nullptr, *program = sw ? sw->program() : nullptr;
	const bool legacy = s.layout == Layout::Legacy;
	auto frame = std::make_shared<Frame>();

	for (size_t i = 0; i < cells.size(); ++i) {
		const Cell &c = cells[i];
		Channel &ch = channels_[i];
		Item item;
		Input *in = c.role == Cell::Role::Preview  ? preview
			    : c.role == Cell::Role::Output ? program
							   : multiview::inputFor(s.places[size_t(c.slot)], studio_.inputs());
		const bool output = c.role == Cell::Role::Output;
		item.output = output && s.mix <= 1;
		if (output)
			item.source = mix ? mix->source() : nullptr; // Mix의 전환 · 오버레이까지
		else if (in)
			item.source = c.role == Cell::Role::Preview ? in->source() : in->monitorSource();

		// 소리: 출력 칸은 버스, 나머지는 입력
		Levels now;
		Input *heard = output || legacy ? nullptr : in;
		if (heard != ch.input || !ch.meter) {
			ch.meter = std::make_unique<AudioMeter>();
			ch.meter->attach(heard);
			ch.shown = {};
		}
		ch.input = in;
		if (output)
			now = buses[size_t(s.meterBus)];
		else if (heard)
			ch.meter->takePeaks(now.left, now.right);
		ch.shown.left = std::max(now.left, ch.shown.left - 1.5f); // LevelMeter처럼 천천히 내려온다
		ch.shown.right = std::max(now.right, ch.shown.right - 1.5f);
		item.levels = ch.shown;

		uint32_t colour = kTitleColour;
		if (output || (in && in == program))
			colour = outputColour;
		else if (c.role == Cell::Role::Preview || (in && in == preview))
			colour = previewColour;

		// 칸 안 자리: 픽셀로 계산한 뒤 1x1로
		const double gap = std::max(1.0, height / 540.0);
		const QRectF box = QRectF(c.rect.x() * width, c.rect.y() * height, c.rect.width() * width, c.rect.height() * height)
					   .adjusted(gap, gap, -gap, -gap);
		const auto unit = [&](const QRectF &r) {
			return QRectF(r.x() / width, r.y() / height, r.width() / width, r.height() / height);
		};
		if (legacy) {
			item.picture = unit(box);
			item.border = colour == kTitleColour ? 0 : colour;
		} else {
			const double bar = std::round(height * 0.012 + box.height() * 0.05);
			const double top = s.titleTop ? box.top() + bar : box.top();
			const double ph = box.height() - bar, pw = std::min(ph * width / height, box.width());
			const double meter = std::max(0.0, std::min(bar * 0.8, box.width() - pw - 2 * gap));
			const double left = box.left() + (box.width() - pw - 2 * gap - meter) / 2;
			item.title = unit(QRectF(box.left(), s.titleTop ? box.top() : box.bottom() - bar, box.width(), bar));
			item.picture = unit(QRectF(left, top, pw, ph));
			item.meter = unit(QRectF(left + pw + 2 * gap, top, meter, ph));
			QString text = in ? QStringLiteral("%1 %2").arg(in->number()).arg(QString::fromStdString(in->name())) : QString();
			if (c.role != Cell::Role::Slot && !s.inputTitles)
				text = output ? QStringLiteral("Output") : QStringLiteral("Preview");
			if (c.role != Cell::Role::Slot && mix)
				text = QStringLiteral("%1: %2").arg(QString::fromStdString(mix->name()), text);
			const QRect px = pixels(item.title, width, height);
			item.titleTexture = titleFor(ch.title, text, colour, px.width(), px.height());
		}
		frame->push_back(std::move(item));
	}
	std::shared_ptr<const Frame> old = std::move(frame);
	{
		std::lock_guard lock(mutex_);
		old.swap(frame_);
	}
	// old(옛 텍스처·소스 참조)는 잠금 밖에서 놓는다: 그래픽 컨텍스트를 기다리는 동안 draw()가 잠금을 기다리면 멈춘다
}

void MultiView::dropInput(Input *input)
{
	bool changed = !input;
	for (Channel &c : channels_)
		if (!input || c.input == input) {
			c.meter = nullptr;
			c.input = nullptr;
			changed = true;
		}
	if (!changed)
		return;
	auto frame = std::make_shared<Frame>();
	std::shared_ptr<const Frame> old;
	{
		std::lock_guard lock(mutex_);
		old = frame_;
	}
	if (old && input) {
		*frame = *old;
		for (Item &i : *frame)
			if (i.source == input->source() || i.source == input->monitorSource())
				i.source = nullptr;
	}
	std::shared_ptr<const Frame> next = std::move(frame);
	std::lock_guard lock(mutex_);
	frame_ = next; // 옛 화면은 old가 잡고 있어 잠금 밖에서 놓인다
}

Input *MultiView::inputAt(double x, double y) const
{
	const multiview::Settings &s = studio_.multiView(index_);
	for (const Cell &c : multiview::cells(s.layout, s.inputsOnly))
		if (c.role == Cell::Role::Slot && c.rect.contains(x, y))
			return multiview::inputFor(s.places[size_t(c.slot)], studio_.inputs());
	return nullptr;
}

void MultiView::draw(int x, int y, int cx, int cy)
{
	std::shared_ptr<const Frame> frame;
	{
		std::lock_guard lock(mutex_);
		frame = frame_;
		width_ = std::max(1, cx);
		height_ = std::max(1, cy);
	}
	obs_video_info ovi;
	if (!frame || cx < 1 || cy < 1 || !obs_get_video_info(&ovi))
		return;

	gs_viewport_push();
	gs_projection_push();
	gs_matrix_push();
	gs_matrix_identity();
	const bool srgb = gs_framebuffer_srgb_enabled();
	gs_enable_framebuffer_srgb(false);

	// 바탕 · 이름 · 미터
	const auto whole = [&]() {
		gs_set_viewport(x, y, cx, cy);
		gs_ortho(0, float(cx), 0, float(cy), -100, 100);
	};
	whole();
	solid(0, 0, float(cx), float(cy), 0x0a0f14);
	for (const Item &i : *frame) {
		const QRect p = pixels(i.picture, cx, cy), t = pixels(i.title, cx, cy), m = pixels(i.meter, cx, cy);
		solid(float(p.x()), float(p.y()), float(p.width()), float(p.height()), 0x000000);
		if (i.titleTexture && i.titleTexture->texture) {
			gs_effect_t *e = obs_get_base_effect(OBS_EFFECT_DEFAULT);
			gs_effect_set_texture(gs_effect_get_param_by_name(e, "image"), i.titleTexture->texture);
			gs_matrix_push();
			gs_matrix_translate3f(float(t.x()), float(t.y()), 0);
			while (gs_effect_loop(e, "Draw"))
				gs_draw_sprite(i.titleTexture->texture, 0, uint32_t(t.width()), uint32_t(t.height()));
			gs_matrix_pop();
		}
		if (m.width() > 2) {
			const int w = (m.width() - 1) / 2;
			meterBar(float(m.x()), float(m.y()), float(w), float(m.height()), i.levels.left);
			meterBar(float(m.x() + w + 1), float(m.y()), float(w), float(m.height()), i.levels.right);
		}
	}

	// 영상: 칸마다 뷰포트를 따로 두어 칸 밖으로 나가지 않게 한다
	gs_ortho(0, float(ovi.base_width), 0, float(ovi.base_height), -100, 100);
	for (const Item &i : *frame) {
		const QRect p = pixels(i.picture, cx, cy);
		if (p.width() < 1 || p.height() < 1 || (!i.output && !i.source))
			continue;
		gs_set_viewport(x + p.x(), y + p.y(), p.width(), p.height());
		if (i.output)
			obs_render_main_texture_src_color_only();
		else
			obs_source_video_render(i.source);
	}
	gs_load_vertexbuffer(nullptr);

	gs_enable_framebuffer_srgb(false);
	whole();
	const float b = std::max(2.0f, float(cy) / 180);
	for (const Item &i : *frame)
		if (i.border) {
			const QRect p = pixels(i.picture, cx, cy);
			const float l = float(p.x()), t = float(p.y()), w = float(p.width()), h = float(p.height());
			solid(l, t, w, b, i.border);
			solid(l, t + h - b, w, b, i.border);
			solid(l, t, b, h, i.border);
			solid(l + w - b, t, b, h, i.border);
		}

	gs_enable_framebuffer_srgb(srgb);
	gs_matrix_pop();
	gs_projection_pop();
	gs_viewport_pop();
}

QImage MultiView::grab(uint32_t cx, uint32_t cy)
{
	QImage out;
	obs_enter_graphics();
	gs_texrender_t *tr = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	gs_stagesurf_t *stage = gs_stagesurface_create(cx, cy, GS_RGBA);
	if (gs_texrender_begin(tr, cx, cy)) {
		vec4 clear;
		vec4_set(&clear, 0, 0, 0, 1);
		gs_clear(GS_CLEAR_COLOR, &clear, 0, 0);
		draw(0, 0, int(cx), int(cy));
		gs_texrender_end(tr);
		gs_stage_texture(stage, gs_texrender_get_texture(tr));
		uint8_t *data = nullptr;
		uint32_t line = 0;
		if (gs_stagesurface_map(stage, &data, &line)) {
			out = QImage(data, int(cx), int(cy), int(line), QImage::Format_RGBA8888).copy();
			gs_stagesurface_unmap(stage);
		}
	}
	gs_stagesurface_destroy(stage);
	gs_texrender_destroy(tr);
	obs_leave_graphics();
	return out;
}

} // namespace goyo::core
