// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/InputSettingsDialog.h"

#include "core/ChatOverlay.h"
#include "core/Logging.h"
#include "core/Overlays.h"
#include "core/Slides.h"
#include "core/Studio.h"
#include "ui/DisplayWidget.h"
#include "ui/InputTile.h"
#include "ui/Theme.h"
#include "ui/ShortcutDialog.h"
#include "ui/VmixWidgets.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTableWidget>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>

namespace goyo::ui {

using core::Input;
using core::Look;
using core::Placement;

std::optional<std::pair<core::Placement, core::Border>> InputSettingsDialog::clipboard_;

namespace {

QSize canvasSize()
{
	obs_video_info ovi;
	return obs_get_video_info(&ovi) ? QSize(int(ovi.base_width), int(ovi.base_height)) : QSize(1920, 1080);
}

QString inputText(const Input *in)
{
	return QStringLiteral("%1 %2").arg(in->number()).arg(QString::fromStdString(in->name()));
}

QPushButton *button(const QString &text, QWidget *parent)
{
	auto *b = new QPushButton(text, parent);
	b->setAutoDefault(false);
	return b;
}

QVBoxLayout *pageLayout(QWidget *page)
{
	auto *v = new QVBoxLayout(page);
	v->setContentsMargins(16, 12, 16, 12);
	v->setSpacing(8);
	return v;
}

// ---- 색 바퀴 ↔ 빨강·초록·파랑: 빨강 0도 · 초록 120도 · 파랑 240도
void wheelToRgb(QPointF p, double scale, double base, float *rgb)
{
	for (int i = 0; i < 3; ++i) {
		const double a = i * 2.0 * M_PI / 3.0;
		rgb[i] = float(base + (p.x() * std::cos(a) + p.y() * std::sin(a)) * scale);
	}
}

QPointF rgbToWheel(const float *rgb, double scale, double base)
{
	double x = 0, y = 0;
	for (int i = 0; i < 3; ++i) {
		const double a = i * 2.0 * M_PI / 3.0;
		x += (rgb[i] - base) * std::cos(a);
		y += (rgb[i] - base) * std::sin(a);
	}
	return QPointF(x, y) * (2.0 / 3.0 / scale);
}

// ---- 레이어 배치 파일 (위치·자르기·테두리만, 입력은 빼고)
struct Layout {
	QString name;
	bool builtin = false;
	std::vector<std::pair<Placement, core::Border>> layers; // 10개
};

Placement box(float zoom, float x, float y)
{
	Placement p;
	p.zoom = zoom;
	p.panX = x;
	p.panY = y;
	return p;
}

// 세로로 긴 반쪽: 가운데만 잘라서 쓴다
Placement half(float x)
{
	Placement p;
	p.crop[0] = 0.25f;
	p.crop[2] = 0.75f;
	p.panX = x;
	return p;
}

std::vector<Layout> builtinLayouts()
{
	const auto make = [](const char *name, std::vector<Placement> places) {
		Layout l;
		l.name = QString::fromUtf8(name);
		l.builtin = true;
		l.layers.resize(core::picture::kLayerCount);
		for (size_t i = 0; i < places.size(); ++i)
			l.layers[i].first = places[i];
		return l;
	};
	return {
		make("Side by Side", {box(0.49f, -0.5f, 0), box(0.49f, 0.5f, 0)}),
		make("Split Screen", {half(-0.5f), half(0.5f)}),
		make("PiP Top Right", {box(1, 0, 0), box(0.3f, 0.65f, 0.65f)}),
		make("PiP Bottom Right", {box(1, 0, 0), box(0.3f, 0.65f, -0.65f)}),
		make("Large + 2", {box(0.64f, -0.34f, 0), box(0.32f, 0.66f, 0.33f), box(0.32f, 0.66f, -0.33f)}),
		make("4 Boxes", {box(0.49f, -0.5f, 0.5f), box(0.49f, 0.5f, 0.5f), box(0.49f, -0.5f, -0.5f), box(0.49f, 0.5f, -0.5f)}),
	};
}

std::string layoutFile()
{
	return core::logging::configDir() + "/layer-templates.json";
}

obs_data_t *layoutToData(const Layout &l)
{
	obs_data_t *d = obs_data_create();
	obs_data_set_string(d, "name", l.name.toUtf8().constData());
	OBSDataArrayAutoRelease list = obs_data_array_create();
	for (const auto &[p, b] : l.layers) {
		OBSDataAutoRelease item = obs_data_create();
		p.save(item);
		obs_data_set_int(item, "border_colour", b.colour);
		obs_data_set_double(item, "border_thickness", b.thickness);
		obs_data_set_double(item, "border_radius", b.radius);
		obs_data_array_push_back(list, item);
	}
	obs_data_set_array(d, "layers", list);
	return d;
}

Layout layoutFromData(obs_data_t *d)
{
	Layout l;
	l.name = QString::fromUtf8(obs_data_get_string(d, "name"));
	OBSDataArrayAutoRelease list = obs_data_get_array(d, "layers");
	l.layers.resize(core::picture::kLayerCount);
	for (size_t i = 0; list && i < obs_data_array_count(list) && i < l.layers.size(); ++i) {
		OBSDataAutoRelease item = obs_data_array_item(list, i);
		core::Border b;
		b.colour = uint32_t(obs_data_get_int(item, "border_colour"));
		b.thickness = float(obs_data_get_double(item, "border_thickness"));
		b.radius = float(obs_data_get_double(item, "border_radius"));
		l.layers[i] = {Placement::load(item), b};
	}
	return l;
}

std::vector<Layout> userLayouts()
{
	std::vector<Layout> out;
	OBSDataAutoRelease root = obs_data_create_from_json_file(layoutFile().c_str());
	OBSDataArrayAutoRelease list = root ? obs_data_get_array(root, "templates") : nullptr;
	for (size_t i = 0; list && i < obs_data_array_count(list); ++i) {
		OBSDataAutoRelease d = obs_data_array_item(list, i);
		out.push_back(layoutFromData(d));
	}
	return out;
}

void saveUserLayouts(const std::vector<Layout> &layouts)
{
	OBSDataAutoRelease root = obs_data_create();
	OBSDataArrayAutoRelease list = obs_data_array_create();
	for (const Layout &l : layouts) {
		OBSDataAutoRelease d = layoutToData(l);
		obs_data_array_push_back(list, d);
	}
	obs_data_set_array(root, "templates", list);
	obs_data_save_json_safe(root, layoutFile().c_str(), "tmp", "bak");
}

QIcon layoutIcon(const Layout &l)
{
	QPixmap pm(192, 108);
	pm.setDevicePixelRatio(2);
	pm.fill(Qt::black);
	QPainter p(&pm);
	p.setRenderHint(QPainter::Antialiasing);
	int n = 0;
	for (const auto &[place, border] : l.layers) {
		++n;
		if (place.isDefault() && n > 1)
			continue;
		const double w = 96, h = 54;
		p.save();
		p.translate(w / 2 * (1 + place.panX), h / 2 * (1 - place.panY));
		p.rotate(place.rotate);
		const double zx = place.zoom * place.zoomX, zy = place.zoom * place.zoomY;
		const QRectF r(QPointF((place.crop[0] - 0.5) * w * zx, (place.crop[1] - 0.5) * h * zy),
			       QPointF((place.crop[2] - 0.5) * w * zx, (place.crop[3] - 0.5) * h * zy));
		p.setPen(QPen(Qt::black, 1));
		p.setBrush(QColor(0x9fb6c8));
		p.drawRect(r);
		p.setPen(QColor(0x101010));
		p.drawText(r, Qt::AlignCenter, QString::number(n));
		p.restore();
	}
	return QIcon(pm);
}

// 채팅 상자 위치 · 크기 편집 (PRISM처럼 화면 위에서 끌어 옮기고 모서리 · 가장자리로 크기 조절). 값은 화면 대비 %
class ChatBoxEditor : public QWidget {
public:
	explicit ChatBoxEditor(QWidget *parent) : QWidget(parent)
	{
		setMinimumSize(320, 180);
		setMouseTracking(true);
		setToolTip(QStringLiteral("Drag the chat box to move it, drag its edges or corners to resize"));
	}
	std::function<void(QRectF)> onChanged; // 놓았을 때 (x, y, w, h %)
	void setBox(const QRectF &box)
	{
		box_ = box;
		update();
	}
	QSize sizeHint() const override { return {320, 180}; }
	bool hasHeightForWidth() const override { return true; }
	int heightForWidth(int w) const override { return w * 9 / 16; }

protected:
	QRectF screen() const
	{
		const double w = std::min<double>(width(), height() * 16.0 / 9.0);
		const double h = w * 9.0 / 16.0;
		return {(width() - w) / 2, (height() - h) / 2, w, h};
	}
	QRectF boxRect() const
	{
		const QRectF s = screen();
		return {s.x() + box_.x() / 100 * s.width(), s.y() + box_.y() / 100 * s.height(), box_.width() / 100 * s.width(),
			box_.height() / 100 * s.height()};
	}
	// 잡은 곳: 1 왼쪽 2 오른쪽 4 위 8 아래 (0이고 안쪽이면 옮기기)
	int edgesAt(const QPointF &p) const
	{
		const QRectF r = boxRect();
		constexpr double m = 7;
		if (!r.adjusted(-m, -m, m, m).contains(p))
			return -1;
		int e = 0;
		if (std::abs(p.x() - r.left()) < m)
			e |= 1;
		if (std::abs(p.x() - r.right()) < m)
			e |= 2;
		if (std::abs(p.y() - r.top()) < m)
			e |= 4;
		if (std::abs(p.y() - r.bottom()) < m)
			e |= 8;
		return e;
	}
	void paintEvent(QPaintEvent *) override
	{
		QPainter p(this);
		p.setRenderHint(QPainter::Antialiasing);
		const QRectF s = screen();
		p.fillRect(s, QColor(0x1c1e24));
		p.setPen(QColor(0x50545e));
		p.drawRect(s.adjusted(0.5, 0.5, -0.5, -0.5));
		const QRectF r = boxRect();
		p.fillRect(r, QColor(77, 171, 247, 70));
		p.setPen(QPen(QColor(0x4dabf7), 2));
		p.drawRect(r);
		// 상자 안 말풍선 모양 (아래부터 쌓임)
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(255, 255, 255, 150));
		const double lh = std::max(6.0, r.height() / 8);
		for (int i = 0; i < 4 && (i + 1) * lh * 1.4 < r.height(); ++i) {
			const QRectF line(r.left() + 6, r.bottom() - (i + 1) * lh * 1.4, (r.width() - 12) * (0.9 - 0.15 * (i % 3)), lh);
			p.drawRoundedRect(line, lh / 2, lh / 2);
		}
		p.setBrush(QColor(0x4dabf7));
		for (const QPointF &c : {r.topLeft(), r.topRight(), r.bottomLeft(), r.bottomRight()})
			p.drawRect(QRectF(c - QPointF(4, 4), QSizeF(8, 8)));
	}
	void mousePressEvent(QMouseEvent *e) override
	{
		grab_ = edgesAt(e->position());
		start_ = e->position();
		startBox_ = box_;
	}
	void mouseMoveEvent(QMouseEvent *e) override
	{
		if (!(e->buttons() & Qt::LeftButton) || grab_ < 0) {
			const int g = edgesAt(e->position());
			setCursor(g < 0                        ? Qt::ArrowCursor
				  : g == 0                    ? Qt::SizeAllCursor
				  : g == 5 || g == 10         ? Qt::SizeFDiagCursor
				  : g == 6 || g == 9          ? Qt::SizeBDiagCursor
				  : (g & 3)                   ? Qt::SizeHorCursor
							      : Qt::SizeVerCursor);
			return;
		}
		const QRectF s = screen();
		const double dx = (e->position().x() - start_.x()) / s.width() * 100;
		const double dy = (e->position().y() - start_.y()) / s.height() * 100;
		double l = startBox_.left(), t = startBox_.top(), r = startBox_.right(), b = startBox_.bottom();
		constexpr double kMin = 8;
		if (grab_ == 0) {
			const double w = r - l, h = b - t;
			l = std::clamp(l + dx, 0.0, 100 - w);
			t = std::clamp(t + dy, 0.0, 100 - h);
			r = l + w, b = t + h;
		} else {
			if (grab_ & 1)
				l = std::clamp(l + dx, 0.0, r - kMin);
			if (grab_ & 2)
				r = std::clamp(r + dx, l + kMin, 100.0);
			if (grab_ & 4)
				t = std::clamp(t + dy, 0.0, b - kMin);
			if (grab_ & 8)
				b = std::clamp(b + dy, t + kMin, 100.0);
		}
		box_ = QRectF(QPointF(std::round(l), std::round(t)), QPointF(std::round(r), std::round(b)));
		update();
	}
	void mouseReleaseEvent(QMouseEvent *) override
	{
		if (grab_ >= 0 && box_ != startBox_ && onChanged)
			onChanged(box_);
		grab_ = -1;
	}

private:
	QRectF box_{2, 35, 40, 60};
	QRectF startBox_;
	QPointF start_;
	int grab_ = -1;
};

} // namespace

// ---------------------------------------------------------------- 창

InputSettingsDialog::InputSettingsDialog(core::Studio &studio, Input *input, QWidget *parent)
	: QDialog(parent),
	  studio_(studio),
	  input_(input)
{
	setObjectName(QStringLiteral("InputSettings"));
	setWindowTitle(QStringLiteral("Input: %1").arg(inputText(input)));
	resize(860, 800);
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(0, 0, 0, 0);
	root->setSpacing(0);

	tabs_ = new TabPages(this);
	root->addWidget(tabs_, 1);
	buildGeneral(tabs_->addPage(QStringLiteral("General")));
	if (input->hasVideo()) {
		buildAdjust(tabs_->addPage(QStringLiteral("Colour Adjust")));
		keyTab_ = 2;
		buildKey(tabs_->addPage(QStringLiteral("Colour Key")));
		buildCorrection(tabs_->addPage(QStringLiteral("Colour Correction"), false));
		buildEffects(tabs_->addPage(QStringLiteral("Effects")));
		positionTab_ = 5;
		buildPosition(tabs_->addPage(QStringLiteral("Position")));
		layersTab_ = 6;
		buildLayers(tabs_->addPage(QStringLiteral("Layers")));
	}
	buildTriggers(tabs_->addPage(QStringLiteral("Triggers")));
	if (input->hasVideo())
		buildAdvanced(tabs_->addPage(QStringLiteral("Advanced")));

	auto *fl = new QVBoxLayout(tabs_->leftFooter());
	fl->setContentsMargins(10, 8, 10, 10);
	auto *copy = button(QStringLiteral("Copy From..."), tabs_->leftFooter());
	copy->setProperty("role", "vdark");
	fl->addWidget(copy);
	connect(copy, &QPushButton::clicked, this, &InputSettingsDialog::copyFrom);

	// ---- 아래: 이 입력의 화면
	auto *view = new QWidget(this);
	view->setObjectName(QStringLiteral("VBar"));
	view->setAttribute(Qt::WA_StyledBackground);
	auto *vh = new QHBoxLayout(view);
	vh->setContentsMargins(8, 8, 8, 8);
	vh->setSpacing(8);
	display_ = new DisplayWidget(core::VideoMonitor::Mode::Source, view);
	display_->setFixedHeight(315);
	display_->monitor().setInput(input_);
	display_->installEventFilter(this);
	display_->setMouseTracking(true);
	vh->addWidget(display_, 1);
	auto *side = new QVBoxLayout();
	side->setSpacing(6);
	auto *safe = new QToolButton(view);
	safe->setCheckable(true);
	safe->setIcon(theme::icon(QStringLiteral("safe-area"), Qt::white));
	safe->setToolTip(QStringLiteral("Safe Areas"));
	side->addWidget(safe, 0, Qt::AlignHCenter);
	connect(safe, &QToolButton::toggled, this, [this](bool on) { display_->monitor().setSafeAreasVisible(on); });
	auto *zoom = new QSlider(Qt::Vertical, view);
	zoom->setObjectName(QStringLiteral("VSlider"));
	zoom->setRange(25, 100);
	zoom->setValue(100);
	zoom->setToolTip(QStringLiteral("Zoom this preview (does not change the input)"));
	side->addWidget(zoom, 1, Qt::AlignHCenter);
	connect(zoom, &QSlider::valueChanged, this, [this](int v) { display_->monitor().setViewZoom(float(v) / 100.0f); });
	vh->addLayout(side);
	root->addWidget(view);
	view->setVisible(input->hasVideo());

	connect(tabs_, &TabPages::changed, this, [this](int) {
		updateOutline();
		if (pick_)
			pick_->setChecked(false);
	});
	refresh();
	updateOutline();
}

InputSettingsDialog::~InputSettingsDialog()
{
	display_->monitor().setInput(nullptr);
}

void InputSettingsDialog::showTab(int index)
{
	tabs_->setCurrent(index);
}

void InputSettingsDialog::refresh()
{
	loading_ = true;
	setWindowTitle(QStringLiteral("Input: %1").arg(inputText(input_)));
	for (const auto &f : reload_)
		f();
	loading_ = false;
	updateOutline();
}

void InputSettingsDialog::editLook(const Change &change)
{
	if (loading_)
		return;
	Look l = input_->look();
	change(l);
	studio_.setInputLook(input_, l);
}

void InputSettingsDialog::editOptions(const std::function<void(core::InputOptions &)> &change)
{
	if (loading_)
		return;
	core::InputOptions o = input_->options();
	change(o);
	studio_.setInputOptions(input_, o);
}

void InputSettingsDialog::fillInputs(QComboBox *combo, const Input *current, const QString &none) const
{
	const QSignalBlocker block(combo);
	combo->clear();
	combo->addItem(none, quintptr(0));
	for (const auto &in : studio_.inputs())
		if (in.get() != input_ && in->hasVideo())
			combo->addItem(inputText(in.get()), quintptr(in.get()));
	combo->setCurrentIndex(std::max(0, combo->findData(quintptr(current))));
}

// ---------------------------------------------------------------- General

void InputSettingsDialog::buildGeneral(QWidget *page)
{
	auto *outer = new QVBoxLayout(page);
	outer->setContentsMargins(0, 0, 0, 0);
	auto *headRow = new QWidget(page);
	headRow->setObjectName(QStringLiteral("VBar"));
	headRow->setAttribute(Qt::WA_StyledBackground);
	auto *hl = new QHBoxLayout(headRow);
	hl->setContentsMargins(0, 0, 10, 0);
	auto *head = new QLabel(headRow);
	head->setObjectName(QStringLiteral("VHead"));
	hl->addWidget(head, 1);
	auto *change = button(QStringLiteral("Change"), headRow);
	change->setProperty("role", "vdark");
	change->setToolTip(QStringLiteral("Change the source of this input and keep all settings"));
	hl->addWidget(change);
	connect(change, &QPushButton::clicked, this, [this]() { emit changeRequested(input_); });
	change->setEnabled(input_->kind() != Input::Kind::Virtual && input_->kind() != Input::Kind::Mix);
	outer->addWidget(headRow);
	auto *body = new QHBoxLayout();
	body->setContentsMargins(16, 12, 16, 12);
	body->setSpacing(24);
	outer->addLayout(body, 1);

	auto *g = new QGridLayout();
	g->setHorizontalSpacing(10);
	g->setVerticalSpacing(8);
	g->setColumnStretch(1, 1);
	body->addLayout(g, 1);
	int row = 0;
	const auto add = [&](const QString &name, QWidget *w) {
		g->addWidget(fieldLabel(name, page), row, 0);
		g->addWidget(w, row++, 1);
	};
	auto *name = new QLineEdit(page);
	add(QStringLiteral("Name"), name);
	connect(name, &QLineEdit::editingFinished, this, [this, name]() {
		const QString t = name->text().trimmed();
		if (!loading_ && !t.isEmpty() && t.toStdString() != input_->name())
			studio_.renameInput(input_, t.toStdString());
	});
	reload_.push_back([this, name, head]() {
		name->setText(QString::fromStdString(input_->name()));
		head->setText(inputText(input_));
	});

	const std::pair<const char *, const char *> actions[] = {{"Preview", "preview"}, {"Transition", "transition"}, {"Cut", "cut"},
								 {"QuickPlay", "quickplay"}, {"None", "none"}};
	const auto combo = [&](const QString &label, auto items, const std::function<std::string &(core::InputOptions &)> &field) {
		auto *c = new QComboBox(page);
		for (const auto &[text, value] : items)
			c->addItem(QString::fromUtf8(text), QString::fromUtf8(value));
		add(label, c);
		connect(c, &QComboBox::currentIndexChanged, this, [this, c, field]() {
			editOptions([&](core::InputOptions &o) { field(o) = c->currentData().toString().toStdString(); });
		});
		reload_.push_back([this, c, field]() {
			core::InputOptions o = input_->options();
			c->setCurrentIndex(std::max(0, c->findData(QString::fromStdString(field(o)))));
		});
		return c;
	};
	combo(QStringLiteral("Mouse Click Action"), std::to_array(actions),
	      [](core::InputOptions &o) -> std::string & { return o.clickAction; });
	combo(QStringLiteral("GO Action"), std::to_array(actions), [](core::InputOptions &o) -> std::string & { return o.goAction; });
	const std::pair<const char *, const char *> aspects[] = {
		{"Source", ""}, {"Widescreen 16:9", "16:9"}, {"Normal 4:3", "4:3"}, {"Square 1:1", "1:1"}, {"Stretch", "stretch"}};
	if (input_->hasVideo() && !input_->isSlideshow())
		combo(QStringLiteral("Aspect Ratio"), std::to_array(aspects),
		      [](core::InputOptions &o) -> std::string & { return o.aspect; });

	auto *cats = new QWidget(page);
	auto *cl = new QHBoxLayout(cats);
	cl->setContentsMargins(0, 0, 0, 0);
	cl->setSpacing(3);
	for (int i = 0; i < Input::kColorTagCount; ++i) {
		if (!studio_.categoryUsed(Input::ColorTag(i)))
			continue;
		auto *b = new QPushButton(cats);
		b->setCheckable(true);
		b->setAutoDefault(false);
		b->setFixedSize(26, 20);
		const QColor c = colorTagColor(studio_, Input::ColorTag(i));
		b->setStyleSheet(QStringLiteral("QPushButton { background: %1; border: 1px solid #808080; } "
						"QPushButton:checked { background: %1; border: 3px solid #101010; }")
					 .arg(c.name()));
		connect(b, &QPushButton::clicked, this, [this, i]() {
			studio_.setColorTag(input_, Input::ColorTag(i));
			refresh();
		});
		reload_.push_back([this, b, i]() { b->setChecked(int(input_->colorTag()) == i); });
		cl->addWidget(b);
	}
	cl->addStretch(1);
	add(QStringLiteral("Category"), cats);

	if (input_->hasVideo()) {
		auto *info = new QLineEdit(page);
		info->setReadOnly(true);
		add(QStringLiteral("Resolution"), info);
		reload_.push_back([this, info]() {
			const uint32_t w = input_->content() ? obs_source_get_width(input_->content()) : 0;
			info->setText(w ? QStringLiteral("%1x%2").arg(w).arg(obs_source_get_height(input_->content()))
					: QStringLiteral("None"));
		});
	}
	if (input_->hasScan()) {
		auto *c = new QComboBox(page);
		c->addItem(QString(), QString());
		c->addItem(QStringLiteral("Progressive (p)"), QStringLiteral("p"));
		c->addItem(QStringLiteral("Interlaced (i)"), QStringLiteral("i"));
		c->setToolTip(QStringLiteral("Change this only if you see lines in moving parts, or if the picture looks soft"));
		add(QStringLiteral("Video Scan"), c);
		connect(c, &QComboBox::currentIndexChanged, this, [this, c]() {
			if (loading_)
				return;
			input_->setScan(c->currentData().toString().toStdString());
			if (studio_.onInputEdited)
				studio_.onInputEdited();
		});
		reload_.push_back([this, c]() {
			const core::scan::Type t = input_->detectedScan();
			c->setItemText(0, core::scan::isInterlaced(t)              ? QStringLiteral("Auto - Interlaced")
					  : t == core::scan::Type::Progressive ? QStringLiteral("Auto - Progressive")
									       : QStringLiteral("Auto"));
			c->setCurrentIndex(std::max(0, c->findData(QString::fromStdString(input_->scan()))));
		});
	}
	if (input_->hasVideo()) {
		// 가운데 빈 곳에 슬라이드 단추만: 16:9 · 4:3 (발표만) | 수동 · 자동 (D-061의 슬라이드 설정 창과 같은 값).
		// 이 입력이 발표·사진이 아니면 레이어에 올린 첫 발표·사진 입력을 조정한다 (기본배경 위에 PPT를 올린 경우)
		const auto slideTarget = [this]() -> Input * {
			if (input_->isSlideshow())
				return input_;
			for (int i = 0; i < core::picture::kLayerCount; ++i)
				if (Input *in = input_->layer(i).input; in && in->isSlideshow())
					return in;
			return nullptr;
		};
		auto *bar = new QWidget(page);
		auto *bl = new QHBoxLayout(bar);
		bl->setContentsMargins(0, 16, 0, 0);
		bl->setSpacing(4);
		auto *target = new QLabel(bar);
		bl->addWidget(target);
		const auto toggle = [&](const QString &text, const QString &tip) {
			auto *b = new QPushButton(text, bar);
			b->setCheckable(true);
			b->setAutoDefault(false);
			b->setMinimumSize(72, 30);
			b->setToolTip(tip);
			bl->addWidget(b);
			return b;
		};
		auto *wide = toggle(QStringLiteral("16:9"), QStringLiteral("Fills the screen"));
		auto *normal = toggle(QStringLiteral("4:3"), QStringLiteral("Keeps the sides empty"));
		auto *gap = new QWidget(bar);
		gap->setFixedWidth(20);
		bl->addWidget(gap);
		auto *manual = toggle(QStringLiteral("Manual"), QStringLiteral("Next slide with Space or Enter"));
		auto *autoPlay = toggle(QStringLiteral("Auto"), QStringLiteral("Advances automatically at the Auto Play Interval"));
		bl->addStretch(1);
		const auto setAspect = [this, slideTarget](const char *value) {
			Input *in = slideTarget();
			if (loading_ || !in)
				return;
			OBSDataAutoRelease s = in->settings();
			obs_data_set_string(s, "aspect", value);
			in->updateSettings(s);
			if (studio_.onInputEdited)
				studio_.onInputEdited();
			refresh();
		};
		const auto setAuto = [this, slideTarget](bool on) {
			Input *in = slideTarget();
			if (loading_ || !in)
				return;
			in->setSlideAuto(on);
			if (studio_.onInputEdited)
				studio_.onInputEdited();
			refresh();
		};
		connect(wide, &QPushButton::clicked, this, [setAspect]() { setAspect("16:9"); });
		connect(normal, &QPushButton::clicked, this, [setAspect]() { setAspect("4:3"); });
		connect(manual, &QPushButton::clicked, this, [setAuto]() { setAuto(false); });
		connect(autoPlay, &QPushButton::clicked, this, [setAuto]() { setAuto(true); });
		reload_.push_back([this, slideTarget, bar, target, wide, normal, gap, manual, autoPlay]() {
			Input *in = slideTarget();
			bar->setVisible(in != nullptr);
			if (!in)
				return;
			target->setText(in == input_ ? QString() : QStringLiteral("%1 ").arg(QString::fromStdString(in->name())));
			target->setVisible(in != input_);
			const bool ppt = in->kind() == Input::Kind::PowerPoint;
			wide->setVisible(ppt);
			normal->setVisible(ppt);
			gap->setVisible(ppt);
			OBSDataAutoRelease s = in->settings();
			std::string value = obs_data_get_string(s, "aspect");
			if (const auto files = in->slideFiles(); value.empty() && !files.empty())
				value = core::slides::naturalAspect(files.front());
			wide->setChecked(value != "4:3");
			normal->setChecked(value == "4:3");
			manual->setChecked(!in->isSlideAuto());
			autoPlay->setChecked(in->isSlideAuto());
		});
		g->addWidget(bar, row++, 0, 1, 2);
	}
	if (std::string chatId; core::chat_overlay::parse(input_->userUrl(), chatId)) {
		// 유튜브 채팅 오버레이 (D-106): 화면 위 상자를 끌어 위치 · 크기, 옆에서 모양
		auto *chat = new QWidget(page);
		auto *cl = new QHBoxLayout(chat);
		cl->setContentsMargins(0, 16, 0, 0);
		auto *editor = new ChatBoxEditor(chat);
		cl->addWidget(editor, 1);
		auto *form = new QFormLayout();
		cl->addLayout(form);
		auto *style = new QComboBox(chat);
		style->addItem(QStringLiteral("Bubble"), QStringLiteral("bubble"));
		style->addItem(QStringLiteral("Plain text"), QStringLiteral("plain"));
		style->addItem(QStringLiteral("Card"), QStringLiteral("card"));
		const auto spin = [chat](int lo, int hi, const QString &suffix) {
			auto *s = new QSpinBox(chat);
			s->setRange(lo, hi);
			s->setSuffix(suffix);
			return s;
		};
		auto *size = spin(12, 96, QStringLiteral(" px"));
		auto *max = spin(1, 30, QString());
		auto *hold = spin(0, 600, QStringLiteral(" s"));
		hold->setSpecialValueText(QStringLiteral("Always"));
		auto *align = new QComboBox(chat);
		align->addItem(QStringLiteral("Left"), QStringLiteral("left"));
		align->addItem(QStringLiteral("Right"), QStringLiteral("right"));
		auto *avatar = new QCheckBox(QStringLiteral("Profile pictures"), chat);
		form->addRow(QStringLiteral("Style"), style);
		form->addRow(QStringLiteral("Font Size"), size);
		form->addRow(QStringLiteral("Max Messages"), max);
		form->addRow(QStringLiteral("Show For"), hold);
		form->addRow(QStringLiteral("Align"), align);
		form->addRow(QString(), avatar);
		// 바꾼 값을 주소에 넣는다 (잇따른 변경은 0.4초 모아서 한 번에: 페이지를 매번 다시 읽지 않게)
		auto *apply = new QTimer(chat);
		apply->setSingleShot(true);
		apply->setInterval(400);
		auto box = std::make_shared<QRectF>();
		connect(apply, &QTimer::timeout, this, [this, style, size, max, hold, align, avatar, box]() {
			if (input_->kind() != Input::Kind::Browser)
				return;
			QUrl url(QString::fromStdString(input_->userUrl()));
			QUrlQuery q(url);
			const auto set = [&q](const char *k, const QString &v) {
				q.removeAllQueryItems(QString::fromLatin1(k));
				q.addQueryItem(QString::fromLatin1(k), v);
			};
			set("style", style->currentData().toString());
			set("size", QString::number(size->value()));
			set("max", QString::number(max->value()));
			set("hold", QString::number(hold->value()));
			set("align", align->currentData().toString());
			set("avatar", avatar->isChecked() ? QStringLiteral("1") : QStringLiteral("0"));
			set("x", QString::number(box->x()));
			set("y", QString::number(box->y()));
			set("w", QString::number(box->width()));
			set("h", QString::number(box->height()));
			url.setQuery(q);
			OBSDataAutoRelease s = input_->settings();
			obs_data_set_string(s, "url", url.toString(QUrl::FullyEncoded).toUtf8().constData());
			input_->updateSettings(s);
			if (studio_.onInputEdited)
				studio_.onInputEdited();
		});
		const auto changed = [this, apply]() {
			if (!loading_)
				apply->start();
		};
		editor->onChanged = [box, changed](QRectF r) {
			*box = r;
			changed();
		};
		connect(style, &QComboBox::currentIndexChanged, this, changed);
		connect(align, &QComboBox::currentIndexChanged, this, changed);
		connect(size, &QSpinBox::valueChanged, this, changed);
		connect(max, &QSpinBox::valueChanged, this, changed);
		connect(hold, &QSpinBox::valueChanged, this, changed);
		connect(avatar, &QCheckBox::toggled, this, changed);
		reload_.push_back([this, editor, style, size, max, hold, align, avatar, box]() {
			const QUrlQuery q(QUrl(QString::fromStdString(input_->userUrl())));
			const auto num = [&q](const char *k, double def) {
				bool ok = false;
				const double v = q.queryItemValue(QString::fromLatin1(k)).toDouble(&ok);
				return ok ? v : def;
			};
			*box = QRectF(num("x", 2), num("y", 35), num("w", 40), num("h", 60));
			editor->setBox(*box);
			style->setCurrentIndex(std::max(0, style->findData(q.queryItemValue(QStringLiteral("style")))));
			align->setCurrentIndex(std::max(0, align->findData(q.queryItemValue(QStringLiteral("align")))));
			size->setValue(int(num("size", 28)));
			max->setValue(int(num("max", 8)));
			hold->setValue(int(num("hold", 0)));
			avatar->setChecked(q.queryItemValue(QStringLiteral("avatar")) != QLatin1String("0"));
		});
		g->addWidget(chat, row++, 0, 1, 2);
	}
	g->setRowStretch(row, 1);

	auto *right = new QVBoxLayout();
	right->setSpacing(7);
	body->addLayout(right, 1);
	const auto lookCheck = [&](const QString &text, bool Look::*field) {
		auto *c = new QCheckBox(text, page);
		right->addWidget(c);
		connect(c, &QCheckBox::toggled, this, [this, field](bool on) { editLook([&](Look &l) { l.*field = on; }); });
		reload_.push_back([this, c, field]() { c->setChecked(input_->look().*field); });
	};
	if (input_->hasVideo()) {
		lookCheck(QStringLiteral("Deinterlace Blend"), &Look::deinterlaceBlend);
		lookCheck(QStringLiteral("Sharpen"), &Look::sharpen);
		lookCheck(QStringLiteral("Mirror"), &Look::mirror);
	}
	if (input_->hasAudio()) {
		auto *c = new QCheckBox(QStringLiteral("Automatically mix audio"), page);
		right->addWidget(c);
		connect(c, &QCheckBox::toggled, this, [this](bool on) {
			if (!loading_)
				studio_.setInputAfv(input_, on);
		});
		reload_.push_back([this, c]() { c->setChecked(input_->isAfv()); });
	}
	const auto optionCheck = [&](const QString &text, bool core::InputOptions::*field) {
		auto *c = new QCheckBox(text, page);
		right->addWidget(c);
		connect(c, &QCheckBox::toggled, this,
			[this, field](bool on) { editOptions([&](core::InputOptions &o) { o.*field = on; }); });
		reload_.push_back([this, c, field]() { c->setChecked(input_->options().*field); });
	};
	if (input_->isMedia()) {
		optionCheck(QStringLiteral("Automatically Play with Transition"), &core::InputOptions::autoPlay);
		optionCheck(QStringLiteral("Automatically Restart with Transition"), &core::InputOptions::autoRestart);
		optionCheck(QStringLiteral("Automatically Pause after Transition"), &core::InputOptions::autoPause);
	}
	right->addStretch(1);
	auto *audio = button(QStringLiteral("Audio Settings"), page);
	audio->setEnabled(input_->hasAudio());
	right->addWidget(audio);
	connect(audio, &QPushButton::clicked, this, [this]() { emit audioRequested(input_); });
	auto *virt = button(QStringLiteral("Create Virtual Input"), page);
	virt->setEnabled(input_->hasVideo());
	virt->setToolTip(QStringLiteral("New input that shows the same picture with its own settings"));
	right->addWidget(virt);
	connect(virt, &QPushButton::clicked, this, [this]() { studio_.createVirtual(input_); });
}

// ---------------------------------------------------------------- 색

ValueRow *InputSettingsDialog::lookRow(QGridLayout *g, int row, const QString &name, const QColor &colour, double min, double max,
				       double def, int decimals, const std::function<float &(Look &)> &field)
{
	QWidget *page = g->parentWidget();
	g->addWidget(fieldLabel(name, page, colour), row, 0);
	auto *r = new ValueRow(min, max, def, decimals, false, page);
	g->addWidget(r, row, 1);
	connect(r, &ValueRow::edited, this, [this, field](double v) { editLook([&](Look &l) { field(l) = float(v); }); });
	reload_.push_back([this, r, field]() {
		Look l = input_->look();
		r->setValue(field(l));
	});
	return r;
}

void InputSettingsDialog::buildAdjust(QWidget *page)
{
	auto *v = pageLayout(page);
	auto *g = new QGridLayout();
	g->setVerticalSpacing(8);
	v->addLayout(g);
	int r = 0;
	lookRow(g, r++, QStringLiteral("Red"), QColor(0xc00000), -255, 255, 0, 0, [](Look &l) -> float & { return l.red; });
	lookRow(g, r++, QStringLiteral("Green"), QColor(0x008000), -255, 255, 0, 0, [](Look &l) -> float & { return l.green; });
	lookRow(g, r++, QStringLiteral("Blue"), QColor(0x0000c0), -255, 255, 0, 0, [](Look &l) -> float & { return l.blue; });
	lookRow(g, r++, QStringLiteral("Saturation"), QColor(0x800080), 0, 2, 1, 2, [](Look &l) -> float & { return l.saturation; });
	lookRow(g, r++, QStringLiteral("Black Stretch"), {}, 0, 254, 0, 0, [](Look &l) -> float & { return l.blackStretch; });
	lookRow(g, r++, QStringLiteral("White Stretch"), {}, 1, 255, 255, 0, [](Look &l) -> float & { return l.whiteStretch; });
	auto *levels = new QHBoxLayout();
	const auto level = [&](const QString &text, const Change &change) {
		auto *b = button(text, page);
		levels->addWidget(b);
		connect(b, &QPushButton::clicked, this, [this, change]() {
			editLook(change);
			refresh();
		});
	};
	level(QStringLiteral("Auto"), [this](Look &l) { core::picture::autoStretch(input_->rawSource(), l); });
	level(QStringLiteral("0-255"), [](Look &l) { l.blackStretch = 0, l.whiteStretch = 255; });
	level(QStringLiteral("16-235"), [](Look &l) { l.blackStretch = 16, l.whiteStretch = 235; });
	levels->addStretch(1);
	g->addLayout(levels, r++, 1);
	lookRow(g, r++, QStringLiteral("Alpha"), {}, 0, 255, 255, 0, [](Look &l) -> float & { return l.alpha; });
	const auto check = [&](const QString &text, bool Look::*field) {
		auto *c = new QCheckBox(text, page);
		g->addWidget(c, r++, 1);
		connect(c, &QCheckBox::toggled, this, [this, field](bool on) { editLook([&](Look &l) { l.*field = on; }); });
		reload_.push_back([this, c, field]() { c->setChecked(input_->look().*field); });
	};
	check(QStringLiteral("Premultiplied Alpha"), &Look::premultiplied);
	check(QStringLiteral("Rec. 601 to 709"), &Look::rec601);
	v->addStretch(1);
	auto *bottom = new QHBoxLayout();
	auto *wb = button(QStringLiteral("Auto White Balance"), page);
	auto *reset = button(QStringLiteral("Reset"), page);
	bottom->addWidget(wb);
	bottom->addStretch(1);
	bottom->addWidget(reset);
	v->addLayout(bottom);
	connect(wb, &QPushButton::clicked, this, [this]() {
		editLook([this](Look &l) { core::picture::autoWhiteBalance(input_->rawSource(), l); });
		refresh();
	});
	connect(reset, &QPushButton::clicked, this, [this]() {
		editLook([](Look &l) {
			const Look d;
			l.red = l.green = l.blue = 0;
			l.saturation = d.saturation;
			l.blackStretch = d.blackStretch;
			l.whiteStretch = d.whiteStretch;
			l.alpha = d.alpha;
			l.premultiplied = l.rec601 = false;
		});
		refresh();
	});
}

void InputSettingsDialog::buildKey(QWidget *page)
{
	auto *v = pageLayout(page);
	auto *top = new QHBoxLayout();
	auto *on = new QCheckBox(QStringLiteral("Colour Key"), page);
	on->setMinimumWidth(on->fontMetrics().horizontalAdvance(on->text()) + 30);
	top->addWidget(on);
	connect(on, &QCheckBox::toggled, this, [this](bool b) { editLook([&](Look &l) { l.keyOn = b; }); });
	auto *swatch = new ColourButton(page);
	top->addWidget(swatch);
	connect(swatch, &ColourButton::edited, this, [this](const QColor &c) {
		editLook([&](Look &l) { l.keyColour = c.rgb() & 0xFFFFFF, l.keyOn = true; });
		refresh();
	});
	reload_.push_back([this, on, swatch]() {
		on->setChecked(input_->look().keyOn);
		swatch->setColour(QColor::fromRgb(input_->look().keyColour));
	});
	pick_ = button(QStringLiteral("Auto Colour Key"), page);
	pick_->setCheckable(true);
	pick_->setToolTip(QStringLiteral("Click here, then click the colour to remove in the preview below"));
	top->addWidget(pick_);
	connect(pick_, &QPushButton::toggled, this, [this](bool b) { display_->setCursor(b ? Qt::CrossCursor : Qt::ArrowCursor); });
	top->addStretch(1);
	v->addLayout(top);

	auto *g = new QGridLayout();
	g->setVerticalSpacing(7);
	v->addLayout(g);
	int r = 0;
	lookRow(g, r++, QStringLiteral("Chroma Key"), {}, 0, 1, 0, 2, [](Look &l) -> float & { return l.chroma; });
	auto *filter = new QCheckBox(QStringLiteral("Chroma Key Filter"), page);
	filter->setMinimumWidth(filter->fontMetrics().horizontalAdvance(filter->text()) + 30);
	g->addWidget(filter, r, 0);
	auto *amount = new ValueRow(0, 1, 0, 2, false, page);
	g->addWidget(amount, r++, 1);
	connect(filter, &QCheckBox::toggled, this, [this](bool b) { editLook([&](Look &l) { l.chromaFilterOn = b; }); });
	connect(amount, &ValueRow::edited, this, [this](double x) { editLook([&](Look &l) { l.chromaFilter = float(x); }); });
	auto *aa = new QComboBox(page);
	for (const char *t : {"Off", "Low", "Medium", "High"})
		aa->addItem(QString::fromUtf8(t));
	g->addWidget(fieldLabel(QStringLiteral("Anti Aliasing"), page), r, 0);
	g->addWidget(aa, r++, 1, Qt::AlignLeft);
	connect(aa, &QComboBox::currentIndexChanged, this, [this](int i) { editLook([&](Look &l) { l.antiAliasing = i; }); });
	reload_.push_back([this, filter, amount, aa]() {
		filter->setChecked(input_->look().chromaFilterOn);
		amount->setValue(input_->look().chromaFilter);
		aa->setCurrentIndex(input_->look().antiAliasing);
	});
	const char *names[] = {"Red Tolerance", "Green Tolerance", "Blue Tolerance"};
	const QColor colours[] = {QColor(0xc00000), QColor(0x008000), QColor(0x0000c0)};
	for (int i = 0; i < 3; ++i)
		lookRow(g, r++, QString::fromUtf8(names[i]), colours[i], 0, 255, 0, 0,
			[i](Look &l) -> float & { return l.keyTolerance[i]; });

	auto *presets = new QHBoxLayout();
	presets->addWidget(new QLabel(QStringLiteral("Auto Chroma Key"), page));
	// 초록·파랑 배경에 맞춘 세 가지 시작값 (약하게 · 보통 · 세게)
	const struct {
		float tolerance, chroma, filter;
	} values[] = {{60, 0.25f, 0.2f}, {80, 0.5f, 0.4f}, {100, 0.8f, 0.6f}};
	for (int i = 0; i < 3; ++i) {
		auto *b = button(QString::number(i + 1), page);
		b->setFixedWidth(36);
		presets->addWidget(b);
		connect(b, &QPushButton::clicked, this, [this, p = values[i]]() {
			editLook([&](Look &l) {
				l.keyOn = true;
				std::fill(std::begin(l.keyTolerance), std::end(l.keyTolerance), p.tolerance);
				l.chroma = p.chroma;
				l.chromaFilterOn = true;
				l.chromaFilter = p.filter;
				l.antiAliasing = 1;
			});
			refresh();
		});
	}
	presets->addStretch(1);
	auto *reset = button(QStringLiteral("Reset"), page);
	presets->addWidget(reset);
	v->addLayout(presets);
	connect(reset, &QPushButton::clicked, this, [this]() {
		editLook([](Look &l) {
			const Look d;
			l.keyOn = false;
			l.keyColour = d.keyColour;
			std::fill(std::begin(l.keyTolerance), std::end(l.keyTolerance), 0.0f);
			l.chroma = l.chromaFilter = l.lumaKey = 0;
			l.chromaFilterOn = false;
			l.antiAliasing = 0;
		});
		studio_.setInputKey(input_, nullptr);
		refresh();
	});

	auto *g2 = new QGridLayout();
	v->addLayout(g2);
	lookRow(g2, 0, QStringLiteral("Luma Key"), {}, 0, 255, 0, 0, [](Look &l) -> float & { return l.lumaKey; });
	auto *key = new QComboBox(page);
	g2->addWidget(fieldLabel(QStringLiteral("Key/Fill Input"), page), 1, 0);
	g2->addWidget(key, 1, 1);
	connect(key, &QComboBox::currentIndexChanged, this, [this, key]() {
		if (!loading_)
			studio_.setInputKey(input_, reinterpret_cast<Input *>(key->currentData().value<quintptr>()));
	});
	reload_.push_back([this, key]() { fillInputs(key, input_->keyInput(), QStringLiteral("None")); });
	v->addStretch(1);
}

void InputSettingsDialog::buildCorrection(QWidget *page)
{
	auto *v = pageLayout(page);
	auto *top = new QHBoxLayout();
	auto *on = button(QStringLiteral("ON"), page);
	on->setCheckable(true);
	on->setObjectName(QStringLiteral("CorrectionOn"));
	top->addWidget(on);
	connect(on, &QPushButton::toggled, this, [this](bool b) { editLook([&](Look &l) { l.correctionOn = b; }); });
	reload_.push_back([this, on]() { on->setChecked(input_->look().correctionOn); });
	auto *mode = button(QStringLiteral("Display: Colour Wheels"), page);
	top->addWidget(mode);
	top->addStretch(1);
	auto *presets = button(QStringLiteral("Presets"), page);
	auto *menu = new QMenu(presets);
	presets->setMenu(menu);
	top->addWidget(presets);
	v->addLayout(top);

	auto *groups = new QHBoxLayout();
	groups->setSpacing(18);
	v->addLayout(groups);
	struct Group {
		const char *name;
		float (Look::*field)[4];
		double scale, base, lumMin, lumMax;
	};
	const Group defs[] = {{"Lift", &Look::lift, 0.25, 0, -0.5, 0.5},
			      {"Gamma", &Look::gamma, 0.5, 0, -1, 1},
			      {"Gain", &Look::gain, 0.5, 1, 0, 2}};
	std::vector<QStackedWidget *> stacks;
	for (const Group &d : defs) {
		auto *col = new QVBoxLayout();
		col->setSpacing(5);
		auto *title = new QHBoxLayout();
		title->addWidget(new QLabel(QStringLiteral("<b>%1</b>").arg(QString::fromUtf8(d.name)), page));
		title->addStretch(1);
		auto *reset = button(QStringLiteral("Reset"), page);
		title->addWidget(reset);
		col->addLayout(title);
		auto *stack = new QStackedWidget(page);
		stack->setFixedHeight(140);
		stacks.push_back(stack);
		auto *wheelPage = new QWidget(stack);
		auto *wl = new QHBoxLayout(wheelPage);
		wl->setContentsMargins(0, 0, 0, 0);
		auto *wheel = new ColourWheel(wheelPage);
		wl->addWidget(wheel);
		auto *lum = new QSlider(Qt::Vertical, wheelPage);
		lum->setRange(0, 1000);
		lum->setToolTip(QStringLiteral("Luminance"));
		wl->addWidget(lum);
		stack->addWidget(wheelPage);
		auto *barPage = new QWidget(stack);
		auto *bl = new QHBoxLayout(barPage);
		bl->setContentsMargins(0, 0, 0, 0);
		QSlider *bars[3];
		for (int i = 0; i < 3; ++i) {
			bars[i] = new QSlider(Qt::Vertical, barPage);
			bars[i]->setRange(0, 1000);
			const char *c[] = {"#e04040", "#40c040", "#4080ff"};
			bars[i]->setStyleSheet(QStringLiteral("QSlider::groove:vertical { width: 6px; background: %1; } "
							      "QSlider::handle:vertical { height: 10px; margin: 0 -6px; background: #ffffff; }")
						       .arg(QString::fromUtf8(c[i])));
			bl->addWidget(bars[i]);
		}
		stack->addWidget(barPage);
		col->addWidget(stack);
		auto *values = new QLabel(page);
		values->setAlignment(Qt::AlignCenter);
		col->addWidget(values);
		groups->addLayout(col, 1);

		const double lo = d.base - d.scale, hi = d.base + d.scale;
		connect(wheel, &ColourWheel::edited, this, [this, d](QPointF p) {
			editLook([&](Look &l) { wheelToRgb(p, d.scale, d.base, l.*d.field); });
			refresh();
		});
		connect(lum, &QSlider::valueChanged, this, [this, d](int x) {
			if (loading_)
				return;
			editLook([&](Look &l) { (l.*d.field)[3] = float(d.lumMin + (d.lumMax - d.lumMin) * x / 1000.0); });
			refresh();
		});
		for (int i = 0; i < 3; ++i)
			connect(bars[i], &QSlider::valueChanged, this, [this, d, i, lo, hi](int x) {
				if (loading_)
					return;
				editLook([&](Look &l) { (l.*d.field)[i] = float(lo + (hi - lo) * x / 1000.0); });
				refresh();
			});
		connect(reset, &QPushButton::clicked, this, [this, d]() {
			editLook([&](Look &l) { std::fill_n(l.*d.field, 4, float(d.base)); });
			refresh();
		});
		reload_.push_back([this, d, wheel, lum, values, b0 = bars[0], b1 = bars[1], b2 = bars[2], lo, hi]() {
			const Look &l = input_->look();
			const float *f = l.*d.field;
			wheel->setPoint(rgbToWheel(f, d.scale, d.base));
			lum->setValue(int(std::lround((f[3] - d.lumMin) / (d.lumMax - d.lumMin) * 1000.0)));
			QSlider *b[] = {b0, b1, b2};
			for (int i = 0; i < 3; ++i)
				b[i]->setValue(int(std::lround((f[i] - lo) / (hi - lo) * 1000.0)));
			values->setText(QStringLiteral("Y %1   R %2   G %3   B %4")
						.arg(f[3], 0, 'f', 2)
						.arg(f[0], 0, 'f', 2)
						.arg(f[1], 0, 'f', 2)
						.arg(f[2], 0, 'f', 2));
		});
	}
	connect(mode, &QPushButton::clicked, this, [mode, stacks]() {
		const int next = stacks.front()->currentIndex() ? 0 : 1;
		for (QStackedWidget *s : stacks)
			s->setCurrentIndex(next);
		mode->setText(next ? QStringLiteral("Display: Colour Bars") : QStringLiteral("Display: Colour Wheels"));
	});

	auto *g = new QGridLayout();
	v->addLayout(g);
	lookRow(g, 0, QStringLiteral("Hue"), {}, -180, 180, 0, 0, [](Look &l) -> float & { return l.hue; });
	lookRow(g, 1, QStringLiteral("Saturation"), {}, 0, 2, 1, 2, [](Look &l) -> float & { return l.ccSaturation; });
	v->addStretch(1);
	auto *bottom = new QHBoxLayout();
	auto *autoBtn = button(QStringLiteral("Basic Auto Correct"), page);
	auto *resetAll = button(QStringLiteral("Reset"), page);
	bottom->addWidget(autoBtn);
	bottom->addStretch(1);
	bottom->addWidget(resetAll);
	v->addLayout(bottom);

	const auto copyCorrection = [](const Look &from, Look &to) {
		std::copy_n(from.lift, 4, to.lift);
		std::copy_n(from.gamma, 4, to.gamma);
		std::copy_n(from.gain, 4, to.gain);
		to.hue = from.hue;
		to.ccSaturation = from.ccSaturation;
	};
	connect(autoBtn, &QPushButton::clicked, this, [this]() {
		editLook([this](Look &l) { core::picture::autoCorrect(input_->rawSource(), l); });
		refresh();
	});
	connect(resetAll, &QPushButton::clicked, this, [this, copyCorrection]() {
		editLook([&](Look &l) { copyCorrection(Look(), l); });
		refresh();
	});
	menu->addAction(QStringLiteral("Import..."), this, [this, copyCorrection]() {
		const QString f = QFileDialog::getOpenFileName(this, QStringLiteral("Import Colour Correction"), QString(),
							       QStringLiteral("Colour Correction (*.json)"));
		if (f.isEmpty())
			return;
		OBSDataAutoRelease d = obs_data_create_from_json_file(f.toUtf8().constData());
		if (!d || !obs_data_has_user_value(d, "lift")) {
			QMessageBox::warning(this, QStringLiteral("Import"), QStringLiteral("This file has no colour correction settings."));
			return;
		}
		const Look from = Look::load(d);
		editLook([&](Look &l) { copyCorrection(from, l); });
		refresh();
	});
	menu->addAction(QStringLiteral("Export..."), this, [this, copyCorrection]() {
		const QString f = QFileDialog::getSaveFileName(this, QStringLiteral("Export Colour Correction"),
							       QStringLiteral("Colour Correction.json"),
							       QStringLiteral("Colour Correction (*.json)"));
		if (f.isEmpty())
			return;
		Look l;
		copyCorrection(input_->look(), l);
		OBSDataAutoRelease d = l.save();
		if (!obs_data_save_json_safe(d, f.toUtf8().constData(), "tmp", "bak"))
			QMessageBox::warning(this, QStringLiteral("Export"), QStringLiteral("Unable to save the file."));
	});
}

// ---------------------------------------------------------------- Effects

void InputSettingsDialog::buildEffects(QWidget *page)
{
	auto *v = pageLayout(page);
	auto *row = new QHBoxLayout();
	effects_ = new QListWidget(page);
	row->addWidget(effects_, 1);
	auto *side = new QVBoxLayout();
	auto *add = button(QStringLiteral("+"), page);
	auto *menu = new QMenu(add);
	add->setMenu(menu);
	add->setProperty("iconOnly", true); // "+"만 (작은 화살표 없이)
	auto *remove = button(QStringLiteral("-"), page);
	auto *up = button(QStringLiteral("▲"), page);
	auto *down = button(QStringLiteral("▼"), page);
	for (QPushButton *b : {add, remove, up, down}) {
		b->setFixedWidth(44);
		side->addWidget(b);
	}
	side->addStretch(1);
	row->addLayout(side);
	v->addLayout(row, 1);

	const auto addEffect = [this](core::Effect::Type type, const char *name) {
		editLook([&](Look &l) {
			core::Effect e;
			e.type = type;
			e.name = name;
			e.strength = type == core::Effect::Type::Blur ? 0.5f : 1.0f;
			l.effects.push_back(e);
		});
		refreshEffects();
		effects_->setCurrentRow(effects_->count() - 1);
	};
	menu->addAction(QStringLiteral("Gaussian Blur"), this, [=]() { addEffect(core::Effect::Type::Blur, "Gaussian Blur"); });
	menu->addAction(QStringLiteral("LUT"), this, [=]() { addEffect(core::Effect::Type::Lut, "LUT"); });
	menu->addAction(QStringLiteral("Alpha Mask"), this, [=]() { addEffect(core::Effect::Type::Mask, "Alpha Mask"); });
	connect(remove, &QPushButton::clicked, this, [this]() {
		const int i = effects_->currentRow();
		if (i < 0)
			return;
		editLook([&](Look &l) { l.effects.erase(l.effects.begin() + i); });
		refreshEffects();
	});
	const auto move = [this](int delta) {
		const int i = effects_->currentRow(), j = i + delta;
		if (i < 0 || j < 0 || j >= effects_->count())
			return;
		editLook([&](Look &l) { std::swap(l.effects[size_t(i)], l.effects[size_t(j)]); });
		refreshEffects();
		effects_->setCurrentRow(j);
	};
	connect(up, &QPushButton::clicked, this, [move]() { move(-1); });
	connect(down, &QPushButton::clicked, this, [move]() { move(1); });
	// 앞의 네모 = 켜기/끄기, 이름은 두 번 눌러 바꾼다
	connect(effects_, &QListWidget::itemChanged, this, [this](QListWidgetItem *item) {
		const int i = effects_->row(item);
		editLook([&](Look &l) {
			if (i >= 0 && size_t(i) < l.effects.size()) {
				l.effects[size_t(i)].name = item->text().toStdString();
				l.effects[size_t(i)].on = item->checkState() == Qt::Checked;
			}
		});
	});

	effectBox_ = new QWidget(page);
	auto *g = new QGridLayout(effectBox_);
	g->setContentsMargins(0, 0, 0, 0);
	g->setVerticalSpacing(7);
	const auto edit = [this](const std::function<void(core::Effect &)> &change) {
		const int i = effects_->currentRow();
		editLook([&](Look &l) {
			if (i >= 0 && size_t(i) < l.effects.size())
				change(l.effects[size_t(i)]);
		});
	};
	auto *fileLabel = fieldLabel(QStringLiteral("File"), effectBox_);
	auto *fileRow = new QWidget(effectBox_);
	auto *fl = new QHBoxLayout(fileRow);
	fl->setContentsMargins(0, 0, 0, 0);
	auto *file = new QLineEdit(fileRow);
	file->setReadOnly(true);
	fl->addWidget(file, 1);
	auto *browse = button(QStringLiteral("Browse..."), fileRow);
	fl->addWidget(browse);
	g->addWidget(fileLabel, 0, 0);
	g->addWidget(fileRow, 0, 1);
	auto *strength = new ValueRow(0, 1, 0.5, 2, false, effectBox_);
	g->addWidget(fieldLabel(QStringLiteral("Strength"), effectBox_), 1, 0);
	g->addWidget(strength, 1, 1);
	connect(strength, &ValueRow::edited, this, [edit](double x) { edit([x](core::Effect &e) { e.strength = float(x); }); });
	ValueRow *crops[4];
	const QSize canvas = canvasSize();
	const char *cropNames[] = {"Crop X1", "Crop Y1", "Crop X2", "Crop Y2"};
	for (int i = 0; i < 4; ++i) {
		const double size = i % 2 ? canvas.height() : canvas.width();
		crops[i] = new ValueRow(0, size, i < 2 ? 0 : size, 0, false, effectBox_);
		g->addWidget(fieldLabel(QString::fromUtf8(cropNames[i]), effectBox_), 2 + i, 0);
		g->addWidget(crops[i], 2 + i, 1);
		connect(crops[i], &ValueRow::edited, this,
			[edit, i, size](double x) { edit([&](core::Effect &e) { e.crop[i] = float(x / size); }); });
	}
	connect(browse, &QPushButton::clicked, this, [this, edit, file]() {
		const int i = effects_->currentRow();
		if (i < 0)
			return;
		const bool lut = input_->look().effects[size_t(i)].type == core::Effect::Type::Lut;
		const QString f = QFileDialog::getOpenFileName(this, lut ? QStringLiteral("Select LUT") : QStringLiteral("Select Alpha Mask"),
							       QString(),
							       lut ? QStringLiteral("LUT (*.cube *.png)") : QStringLiteral("PNG (*.png)"));
		if (f.isEmpty())
			return;
		edit([&](core::Effect &e) { e.file = f.toStdString(); });
		file->setText(f);
	});
	v->addWidget(effectBox_);
	connect(effects_, &QListWidget::currentRowChanged, this,
		[this, strength, file, fileLabel, fileRow, c0 = crops[0], c1 = crops[1], c2 = crops[2], c3 = crops[3], canvas](int i) {
			const auto &list = input_->look().effects;
			const bool ok = i >= 0 && size_t(i) < list.size();
			effectBox_->setEnabled(ok);
			if (!ok)
				return;
			const core::Effect &e = list[size_t(i)];
			strength->setValue(e.strength);
			file->setText(QString::fromStdString(e.file));
			fileLabel->setVisible(e.type != core::Effect::Type::Blur);
			fileRow->setVisible(e.type != core::Effect::Type::Blur);
			ValueRow *c[] = {c0, c1, c2, c3};
			for (int k = 0; k < 4; ++k)
				c[k]->setValue(e.crop[k] * float(k % 2 ? canvas.height() : canvas.width()));
		});
	effectBox_->setEnabled(false);
	reload_.push_back([this]() { refreshEffects(); });
}

void InputSettingsDialog::refreshEffects()
{
	const int row = effects_->currentRow();
	{
		const QSignalBlocker block(effects_);
		effects_->clear();
		for (const core::Effect &e : input_->look().effects) {
			auto *item = new QListWidgetItem(QString::fromStdString(e.name), effects_);
			item->setFlags(item->flags() | Qt::ItemIsEditable | Qt::ItemIsUserCheckable);
			item->setCheckState(e.on ? Qt::Checked : Qt::Unchecked);
		}
	}
	effects_->setCurrentRow(std::min(std::max(0, row), effects_->count() - 1));
	effectBox_->setEnabled(effects_->count() > 0);
}

// ---------------------------------------------------------------- Position

Placement InputSettingsDialog::placement() const
{
	return target_ < 0 ? input_->position() : input_->layer(target_).place;
}

void InputSettingsDialog::setPlacement(const Placement &p)
{
	if (target_ < 0) {
		studio_.setInputPosition(input_, p);
	} else {
		core::Layer l = input_->layer(target_);
		l.place = p;
		studio_.setInputLayer(input_, target_, l);
	}
	updateOutline();
}

void InputSettingsDialog::setTarget(int target)
{
	target_ = target;
	refresh();
}

void InputSettingsDialog::updateOutline()
{
	if (!input_->hasVideo())
		return;
	const bool show = (tabs_->current() == positionTab_ && (target_ < 0 || input_->layer(target_).input)) ||
			  (tabs_->current() == layersTab_ && target_ >= 0 && input_->layer(target_).input);
	const Placement p = placement();
	display_->monitor().setOutline(show && !(target_ < 0 && p.isDefault()) ? &p : nullptr);
}

void InputSettingsDialog::buildPosition(QWidget *page)
{
	auto *v = pageLayout(page);
	auto *top = new QHBoxLayout();
	targetBox_ = new QComboBox(page);
	targetBox_->addItem(QStringLiteral("Main"), -1);
	for (int i = 0; i < core::picture::kLayerCount; ++i)
		targetBox_->addItem(QStringLiteral("Layer %1").arg(i + 1), i);
	top->addWidget(targetBox_, 1);
	connect(targetBox_, &QComboBox::currentIndexChanged, this, [this](int i) {
		if (!loading_)
			setTarget(i - 1);
	});
	auto *copy = button(QStringLiteral("Copy"), page);
	auto *paste = button(QStringLiteral("Paste"), page);
	top->addWidget(copy);
	top->addWidget(paste);
	v->addLayout(top);
	connect(copy, &QPushButton::clicked, this, [this]() {
		clipboard_ = {placement(), target_ < 0 ? core::Border() : input_->layer(target_).border};
	});
	connect(paste, &QPushButton::clicked, this, [this]() {
		if (!clipboard_)
			return;
		setPlacement(clipboard_->first);
		if (target_ >= 0) {
			core::Layer l = input_->layer(target_);
			l.border = clipboard_->second;
			studio_.setInputLayer(input_, target_, l);
		}
		refresh();
	});

	auto *g = new QGridLayout();
	g->setVerticalSpacing(5);
	v->addLayout(g);
	int r = 0;
	const QSize canvas = canvasSize();
	const auto add = [&](const char *name, double min, double max, double def, int decimals, double scale,
			     const std::function<float &(Placement &)> &field) {
		auto *row = new ValueRow(min, max, def, decimals, true, page);
		g->addWidget(fieldLabel(QString::fromUtf8(name), page), r, 0);
		g->addWidget(row, r++, 1);
		connect(row, &ValueRow::edited, this, [this, field, scale](double x) {
			if (loading_)
				return;
			Placement p = placement();
			field(p) = float(x / scale);
			setPlacement(p);
		});
		reload_.push_back([this, row, field, scale]() {
			Placement p = placement();
			row->setValue(field(p) * scale);
		});
	};
	add("Zoom", 0, 5, 1, 3, 1, [](Placement &p) -> float & { return p.zoom; });
	add("Zoom X", 0, 5, 1, 3, 1, [](Placement &p) -> float & { return p.zoomX; });
	add("Zoom Y", 0, 5, 1, 3, 1, [](Placement &p) -> float & { return p.zoomY; });
	add("Pan X", -2, 2, 0, 3, 1, [](Placement &p) -> float & { return p.panX; });
	add("Pan Y", -2, 2, 0, 3, 1, [](Placement &p) -> float & { return p.panY; });
	add("Rotate", -360, 360, 0, 1, 1, [](Placement &p) -> float & { return p.rotate; });
	const char *crop[] = {"Crop X1", "Crop Y1", "Crop X2", "Crop Y2"};
	for (int i = 0; i < 4; ++i) {
		const double size = i % 2 ? canvas.height() : canvas.width();
		add(crop[i], 0, size, i < 2 ? 0 : size, 0, size, [i](Placement &p) -> float & { return p.crop[i]; });
	}
	auto *border = new QWidget(page);
	auto *bl = new QHBoxLayout(border);
	bl->setContentsMargins(0, 0, 0, 0);
	auto *bc = new ColourButton(border);
	auto *bt = new ValueRow(0, 100, 0, 0, false, border);
	auto *br = new ValueRow(0, 1, 0, 2, false, border);
	bl->addWidget(bc);
	bl->addWidget(new QLabel(QStringLiteral("Thickness"), border));
	bl->addWidget(bt, 1);
	bl->addWidget(new QLabel(QStringLiteral("Radius"), border));
	bl->addWidget(br, 1);
	auto *borderLabel = fieldLabel(QStringLiteral("Border"), page);
	g->addWidget(borderLabel, r, 0);
	g->addWidget(border, r++, 1);
	const auto editBorder = [this](const std::function<void(core::Border &)> &change) {
		if (loading_ || target_ < 0)
			return;
		core::Layer l = input_->layer(target_);
		change(l.border);
		studio_.setInputLayer(input_, target_, l);
	};
	connect(bc, &ColourButton::edited, this,
		[editBorder](const QColor &c) { editBorder([&](core::Border &b) { b.colour = c.rgb() & 0xFFFFFF; }); });
	connect(bt, &ValueRow::edited, this, [editBorder](double x) { editBorder([&](core::Border &b) { b.thickness = float(x); }); });
	connect(br, &ValueRow::edited, this, [editBorder](double x) { editBorder([&](core::Border &b) { b.radius = float(x); }); });
	reload_.push_back([this, bc, bt, br, border, borderLabel]() {
		border->setVisible(target_ >= 0);
		borderLabel->setVisible(target_ >= 0);
		if (target_ >= 0) {
			const core::Border &b = input_->layer(target_).border;
			bc->setColour(QColor::fromRgb(b.colour));
			bt->setValue(b.thickness);
			br->setValue(b.radius);
		}
		targetBox_->setCurrentIndex(target_ + 1);
	});

	v->addStretch(1);
	auto *bottom = new QHBoxLayout();
	auto *rot = button(QStringLiteral("Rotate 90"), page);
	auto *all = button(QStringLiteral("Reset All"), page);
	bottom->addWidget(rot);
	bottom->addStretch(1);
	bottom->addWidget(all);
	v->addLayout(bottom);
	connect(rot, &QPushButton::clicked, this, [this, canvas]() {
		// 90도 돌리고, 옆으로 누운 그림이 화면 안에 들어오게 크기를 맞춘다
		Placement p = placement();
		const bool wasSide = int(std::lround(std::fabs(p.rotate) / 90.0f)) % 2 == 1;
		const float fit = float(canvas.height()) / float(canvas.width());
		p.rotate = std::fmod(p.rotate + 90.0f, 360.0f);
		p.zoom = wasSide ? p.zoom / fit : p.zoom * fit;
		setPlacement(p);
		refresh();
	});
	connect(all, &QPushButton::clicked, this, [this]() {
		setPlacement(Placement());
		refresh();
	});
}

// ---------------------------------------------------------------- Layers

void InputSettingsDialog::buildLayers(QWidget *page)
{
	auto *h = new QHBoxLayout(page);
	h->setContentsMargins(16, 12, 16, 12);
	h->setSpacing(16);
	auto *g = new QGridLayout();
	g->setVerticalSpacing(5);
	g->setColumnStretch(2, 1);
	h->addLayout(g, 1);
	for (int i = 0; i < core::picture::kLayerCount; ++i) {
		auto *num = button(QString::number(i + 1), page);
		num->setFixedWidth(44);
		num->setCheckable(true);
		num->setToolTip(QStringLiteral("Select this layer"));
		g->addWidget(num, i, 0);
		auto *on = new QCheckBox(page);
		on->setToolTip(QStringLiteral("Show / Hide"));
		g->addWidget(on, i, 1);
		auto *combo = new QComboBox(page);
		g->addWidget(combo, i, 2);
		auto *edit = button(QStringLiteral("Edit"), page);
		g->addWidget(edit, i, 3);
		connect(num, &QPushButton::clicked, this, [this, i]() { setTarget(i); });
		connect(on, &QCheckBox::toggled, this, [this, i](bool b) {
			if (loading_)
				return;
			core::Layer l = input_->layer(i);
			l.on = b;
			studio_.setInputLayer(input_, i, l);
		});
		connect(combo, &QComboBox::currentIndexChanged, this, [this, i, combo]() {
			if (loading_)
				return;
			core::Layer l = input_->layer(i);
			l.input = reinterpret_cast<Input *>(combo->currentData().value<quintptr>());
			l.on = true;
			if (!studio_.setInputLayer(input_, i, l))
				QMessageBox::information(this, QStringLiteral("Layers"),
							 QStringLiteral("This input already contains the current input and cannot be "
									"used as a layer."));
			setTarget(i);
		});
		connect(edit, &QPushButton::clicked, this, [this, i]() {
			setTarget(i);
			tabs_->setCurrent(positionTab_);
		});
		reload_.push_back([this, i, num, on, combo, edit]() {
			const core::Layer &l = input_->layer(i);
			num->setChecked(target_ == i);
			on->setChecked(l.input && l.on);
			on->setEnabled(l.input);
			edit->setEnabled(l.input);
			fillInputs(combo, l.input, QStringLiteral("None"));
		});
	}
	auto *right = new QVBoxLayout();
	h->addLayout(right, 1);
	templates_ = new QListWidget(page);
	templates_->setViewMode(QListView::IconMode);
	templates_->setIconSize(QSize(96, 54));
	templates_->setGridSize(QSize(112, 80));
	templates_->setMovement(QListView::Static);
	templates_->setResizeMode(QListView::Adjust);
	right->addWidget(templates_, 1);
	auto *bl = new QHBoxLayout();
	right->addLayout(bl);
	auto *imp = button(QStringLiteral("Import"), page);
	auto *exp = button(QStringLiteral("Export"), page);
	auto *add = button(QStringLiteral("Add"), page);
	auto *remove = button(QStringLiteral("Remove"), page);
	for (QPushButton *b : {imp, exp, add, remove})
		bl->addWidget(b);

	const auto apply = [this](const Layout &t) {
		for (int i = 0; i < core::picture::kLayerCount; ++i) {
			core::Layer l = input_->layer(i);
			l.place = t.layers[size_t(i)].first;
			l.border = t.layers[size_t(i)].second;
			studio_.setInputLayer(input_, i, l);
		}
		refresh();
	};
	const auto current = [this](const QString &name) {
		Layout l;
		l.name = name;
		for (int i = 0; i < core::picture::kLayerCount; ++i)
			l.layers.push_back({input_->layer(i).place, input_->layer(i).border});
		return l;
	};
	connect(templates_, &QListWidget::itemClicked, this, [this, apply](QListWidgetItem *item) {
		const auto built = builtinLayouts(), user = userLayouts();
		const size_t i = size_t(templates_->row(item));
		if (i < built.size())
			apply(built[i]);
		else if (i - built.size() < user.size())
			apply(user[i - built.size()]);
	});
	connect(add, &QPushButton::clicked, this, [this, current]() {
		bool ok = false;
		const QString name = QInputDialog::getText(this, QStringLiteral("Add Template"), QStringLiteral("Name"), QLineEdit::Normal,
							   QStringLiteral("Template"), &ok);
		if (!ok || name.trimmed().isEmpty())
			return;
		auto user = userLayouts();
		user.push_back(current(name.trimmed()));
		saveUserLayouts(user);
		refreshTemplates();
	});
	connect(remove, &QPushButton::clicked, this, [this]() {
		const int i = templates_->currentRow() - int(builtinLayouts().size());
		auto user = userLayouts();
		if (i < 0 || size_t(i) >= user.size())
			return;
		user.erase(user.begin() + i);
		saveUserLayouts(user);
		refreshTemplates();
	});
	connect(exp, &QPushButton::clicked, this, [this, current]() {
		const QString f = QFileDialog::getSaveFileName(this, QStringLiteral("Export Layers"), QStringLiteral("Layers.json"),
							       QStringLiteral("Layers (*.json)"));
		if (f.isEmpty())
			return;
		OBSDataAutoRelease d = layoutToData(current(QFileInfo(f).completeBaseName()));
		if (!obs_data_save_json_safe(d, f.toUtf8().constData(), "tmp", "bak"))
			QMessageBox::warning(this, QStringLiteral("Export"), QStringLiteral("Unable to save the file."));
	});
	connect(imp, &QPushButton::clicked, this, [this, apply]() {
		const QString f = QFileDialog::getOpenFileName(this, QStringLiteral("Import Layers"), QString(),
							       QStringLiteral("Layers (*.json)"));
		if (f.isEmpty())
			return;
		OBSDataAutoRelease d = obs_data_create_from_json_file(f.toUtf8().constData());
		if (!d || !obs_data_has_user_value(d, "layers")) {
			QMessageBox::warning(this, QStringLiteral("Import"), QStringLiteral("This file has no layer settings."));
			return;
		}
		apply(layoutFromData(d));
	});
	refreshTemplates();
}

void InputSettingsDialog::refreshTemplates()
{
	templates_->clear();
	for (const auto &list : {builtinLayouts(), userLayouts()})
		for (const Layout &l : list)
			new QListWidgetItem(layoutIcon(l), l.name, templates_);
}

// ---------------------------------------------------------------- 화면에서 끌기

int InputSettingsDialog::hitLayer(double x, double y) const
{
	const QSize c = canvasSize();
	for (int i = core::picture::kLayerCount - 1; i >= 0; --i) {
		const core::Layer &l = input_->layer(i);
		if (!l.input || !l.on)
			continue;
		double px = x, py = y;
		l.place.unmap(px, py);
		const double u = px / c.width(), v = py / c.height();
		if (u >= l.place.crop[0] && u <= l.place.crop[2] && v >= l.place.crop[1] && v <= l.place.crop[3])
			return i;
	}
	return -1;
}

bool InputSettingsDialog::eventFilter(QObject *watched, QEvent *event)
{
	if (watched != display_)
		return QDialog::eventFilter(watched, event);
	const bool layers = tabs_->current() == layersTab_, position = tabs_->current() == positionTab_;
	const QSize c = canvasSize();
	const auto canvasPos = [&](QPointF pos, double &x, double &y) {
		return display_->monitor().toCanvas(pos.x(), pos.y(), uint32_t(display_->width()), uint32_t(display_->height()), x, y);
	};
	if (event->type() == QEvent::MouseButtonPress) {
		auto *me = static_cast<QMouseEvent *>(event);
		double x = 0, y = 0;
		const bool inside = canvasPos(me->position(), x, y);
		if (pick_ && pick_->isChecked() && tabs_->current() == keyTab_) {
			if (inside) {
				double px = x, py = y;
				input_->position().unmap(px, py);
				const uint32_t colour = core::picture::pickColour(input_->rawSource(), px / c.width(), py / c.height());
				editLook([&](Look &l) {
					l.keyColour = colour;
					l.keyOn = true;
					if (l.keyTolerance[0] + l.keyTolerance[1] + l.keyTolerance[2] == 0)
						std::fill(std::begin(l.keyTolerance), std::end(l.keyTolerance), 40.0f);
				});
				pick_->setChecked(false);
				refresh();
			}
			return true;
		}
		if (me->button() != Qt::LeftButton || (!layers && !position))
			return false;
		if (layers) {
			const int hit = hitLayer(x, y);
			if (hit < 0)
				return true;
			if (hit != target_)
				setTarget(hit);
		}
		drag_ = Drag{me->position(), placement()};
		return true;
	}
	if (event->type() == QEvent::MouseMove && drag_) {
		auto *me = static_cast<QMouseEvent *>(event);
		double x0, y0, x1, y1;
		canvasPos(drag_->from, x0, y0);
		canvasPos(me->position(), x1, y1);
		Placement p = drag_->start;
		if (me->modifiers() & Qt::ShiftModifier) {
			p.zoom = std::clamp(p.zoom * float(std::exp((x1 - x0 + y0 - y1) / c.width() * 2.0)), 0.02f, 5.0f);
		} else {
			// 화면 가운데와 가장자리에 가까우면 붙는다
			const auto snap = [](float centre, float lo, float hi) {
				const float near = 0.02f;
				if (std::fabs(centre) < near)
					return 0.0f;
				if (std::fabs(centre + lo + 1) < near)
					return -1 - lo;
				if (std::fabs(centre + hi - 1) < near)
					return 1 - hi;
				return centre;
			};
			const float zx = p.zoom * p.zoomX, zy = p.zoom * p.zoomY;
			p.panX = snap(p.panX + float((x1 - x0) * 2 / c.width()), (p.crop[0] * 2 - 1) * zx, (p.crop[2] * 2 - 1) * zx);
			p.panY = snap(p.panY - float((y1 - y0) * 2 / c.height()), (1 - p.crop[3] * 2) * zy, (1 - p.crop[1] * 2) * zy);
		}
		setPlacement(p);
		refresh();
		return true;
	}
	if (event->type() == QEvent::MouseButtonRelease && drag_) {
		drag_.reset();
		return true;
	}
	if (event->type() == QEvent::Wheel && (position || (layers && target_ >= 0))) {
		auto *we = static_cast<QWheelEvent *>(event);
		Placement p = placement();
		p.zoom = std::clamp(p.zoom * float(std::exp(we->angleDelta().y() / 2400.0)), 0.02f, 5.0f);
		setPlacement(p);
		refresh();
		return true;
	}
	return QDialog::eventFilter(watched, event);
}

// ---------------------------------------------------------------- Triggers

void InputSettingsDialog::buildTriggers(QWidget *page)
{
	auto *v = pageLayout(page);
	auto *row = new QHBoxLayout();
	v->addLayout(row, 1);
	triggers_ = new QTableWidget(0, 5, page);
	triggers_->setHorizontalHeaderLabels({QStringLiteral("Trigger"), QStringLiteral("Function"), QStringLiteral("Input"),
					      QStringLiteral("Delay"), QStringLiteral("Value")});
	triggers_->verticalHeader()->hide();
	triggers_->setSelectionBehavior(QAbstractItemView::SelectRows);
	triggers_->setSelectionMode(QAbstractItemView::SingleSelection);
	triggers_->setEditTriggers(QAbstractItemView::NoEditTriggers);
	triggers_->setShowGrid(false);
	triggers_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
	row->addWidget(triggers_, 1);
	auto *side = new QVBoxLayout();
	auto *up = button(QStringLiteral("▲"), page);
	auto *down = button(QStringLiteral("▼"), page);
	side->addWidget(up);
	side->addWidget(down);
	side->addStretch(1);
	row->addLayout(side);
	auto *bottom = new QHBoxLayout();
	auto *add = button(QStringLiteral("Add"), page);
	auto *edit = button(QStringLiteral("Edit"), page);
	auto *remove = button(QStringLiteral("Delete"), page);
	for (QPushButton *b : {add, edit, remove})
		bottom->addWidget(b);
	bottom->addStretch(1);
	v->addLayout(bottom);
	connect(add, &QPushButton::clicked, this, [this]() { editTrigger(-1); });
	connect(edit, &QPushButton::clicked, this, [this]() {
		if (triggers_->currentRow() >= 0)
			editTrigger(triggers_->currentRow());
	});
	connect(triggers_, &QTableWidget::cellDoubleClicked, this, [this](int r, int) { editTrigger(r); });
	connect(remove, &QPushButton::clicked, this, [this]() {
		const int i = triggers_->currentRow();
		auto list = studio_.triggers().of(input_);
		if (i < 0 || size_t(i) >= list.size())
			return;
		list.erase(list.begin() + i);
		studio_.setInputTriggers(input_, list);
		refresh();
	});
	const auto move = [this](int delta) {
		auto list = studio_.triggers().of(input_);
		const int i = triggers_->currentRow(), j = i + delta;
		if (i < 0 || j < 0 || size_t(j) >= list.size())
			return;
		std::swap(list[size_t(i)], list[size_t(j)]);
		studio_.setInputTriggers(input_, list);
		refresh();
		triggers_->selectRow(j);
	};
	connect(up, &QPushButton::clicked, this, [move]() { move(-1); });
	connect(down, &QPushButton::clicked, this, [move]() { move(1); });
	reload_.push_back([this]() {
		const auto &list = studio_.triggers().of(input_);
		const int selected = triggers_->currentRow();
		triggers_->setRowCount(int(list.size()));
		for (int r = 0; r < int(list.size()); ++r) {
			const core::Triggers::Trigger &t = list[size_t(r)];
			const auto &info = core::Macros::info(t.step.action);
			QString event = QString::fromUtf8(core::Triggers::eventLabel(t.event));
			if (core::Triggers::needsTime(t.event))
				event += QStringLiteral(" (%1 s)").arg(t.timeMs / 1000.0);
			QString value;
			if (info.value == core::Macros::Value::Effect)
				value = QString::fromUtf8(core::transitions::label(core::transitions::fromInt(t.step.value)));
			else if (info.value == core::Macros::Value::Channel)
				value = QString::number(t.step.value + 1);
			else if (info.value != core::Macros::Value::None)
				value = QString::number(t.step.value);
			if (t.step.onMix)
				value += (value.isEmpty() ? QString() : QStringLiteral(", ")) + mixText(t.step);
			const QString cells[] = {event, QString::fromUtf8(info.label), t.step.input ? inputText(t.step.input) : QString(),
						 QString::number(t.delayMs), value};
			for (int c = 0; c < 5; ++c)
				triggers_->setItem(r, c, new QTableWidgetItem(cells[c]));
		}
		if (selected >= 0)
			triggers_->selectRow(std::min(selected, triggers_->rowCount() - 1));
	});
}

void InputSettingsDialog::editTrigger(int row)
{
	using core::Macros;
	using core::Triggers;
	auto list = studio_.triggers().of(input_);
	Triggers::Trigger t = row >= 0 && size_t(row) < list.size() ? list[size_t(row)] : Triggers::Trigger();
	QDialog dlg(this);
	dlg.setWindowTitle(row < 0 ? QStringLiteral("Add Trigger") : QStringLiteral("Edit Trigger"));
	dlg.setProperty("light", true);
	dlg.setMinimumWidth(440);
	auto *g = new QGridLayout(&dlg);
	g->setColumnStretch(1, 1);
	auto *event = new QComboBox(&dlg);
	for (int i = 0; i < Triggers::kEventCount; ++i)
		event->addItem(QString::fromUtf8(Triggers::eventLabel(Triggers::Event(i))), i);
	event->setCurrentIndex(int(t.event));
	auto *time = new QDoubleSpinBox(&dlg);
	time->setRange(0, 360000);
	time->setDecimals(1);
	time->setSuffix(QStringLiteral(" seconds"));
	time->setValue(t.timeMs / 1000.0);
	auto *action = new QComboBox(&dlg);
	for (const auto &a : Macros::actions())
		if (a.action != Macros::Action::Wait) // 늦추기는 Delay로
			action->addItem(QString::fromUtf8(a.label), int(a.action));
	action->setCurrentIndex(std::max(0, action->findData(int(t.step.action))));
	auto *target = new QComboBox(&dlg);
	for (const auto &in : studio_.inputs())
		target->addItem(inputText(in.get()), quintptr(in.get()));
	target->setCurrentIndex(std::max(0, target->findData(quintptr(t.step.input ? t.step.input : input_))));
	auto *effect = new QComboBox(&dlg);
	fillEffects(effect, core::transitions::fromInt(t.step.value), true, true);
	auto *number = new QSpinBox(&dlg);
	auto *mix = new QComboBox(&dlg);
	fillMixes(mix, studio_, t.step);
	auto *delay = new QSpinBox(&dlg);
	delay->setRange(0, Triggers::kMaxDelayMs);
	delay->setSingleStep(100);
	delay->setSuffix(QStringLiteral(" ms"));
	delay->setValue(t.delayMs);
	const std::pair<QString, QWidget *> rows[] = {{QStringLiteral("Trigger"), event},   {QStringLiteral("Time"), time},
						      {QStringLiteral("Function"), action}, {QStringLiteral("Input"), target},
						      {QStringLiteral("Effect"), effect},   {QStringLiteral("Value"), number},
						      {QStringLiteral("Mix"), mix},	    {QStringLiteral("Delay"), delay}};
	std::vector<QLabel *> labels;
	int r = 0;
	for (const auto &[name, w] : rows) {
		labels.push_back(fieldLabel(name, &dlg));
		g->addWidget(labels.back(), r, 0);
		g->addWidget(w, r++, 1);
	}
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
	g->addWidget(buttons, r, 0, 1, 2);
	connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
	const auto show = [&](int i, QWidget *w, bool on) {
		labels[size_t(i)]->setVisible(on);
		w->setVisible(on);
	};
	const auto update = [&](bool first) {
		const auto &info = Macros::info(Macros::Action(action->currentData().toInt()));
		show(1, time, Triggers::needsTime(Triggers::Event(event->currentData().toInt())));
		show(3, target, info.needsInput);
		show(4, effect, info.value == Macros::Value::Effect);
		show(6, mix, info.mix && mix->count() > 1);
		const bool channel = info.value == Macros::Value::Channel, percent = info.value == Macros::Value::Percent,
			   plain = info.value == Macros::Value::Number;
		show(5, number, channel || percent || plain);
		labels[5]->setText(channel ? QStringLiteral("Overlay") : plain ? QStringLiteral("Value") : QStringLiteral("Volume %"));
		number->setRange(channel || plain ? 1 : 0, channel ? core::Overlays::kCount : plain ? 9999 : 100);
		number->setValue((first ? t.step.value : info.defaultValue) + (channel ? 1 : 0));
	};
	connect(action, &QComboBox::currentIndexChanged, &dlg, [&]() { update(false); });
	connect(event, &QComboBox::currentIndexChanged, &dlg, [&]() { update(true); });
	update(true);
	if (dlg.exec() != QDialog::Accepted)
		return;
	const auto &info = Macros::info(Macros::Action(action->currentData().toInt()));
	t.event = Triggers::Event(event->currentData().toInt());
	t.timeMs = int(time->value() * 1000.0);
	t.delayMs = delay->value();
	t.step.action = info.action;
	readMix(mix, info.mix, t.step);
	t.step.input = info.needsInput ? reinterpret_cast<Input *>(target->currentData().value<quintptr>()) : nullptr;
	t.step.value = info.value == Macros::Value::Effect    ? effect->currentData().toInt()
		       : info.value == Macros::Value::Channel ? number->value() - 1
		       : info.value == Macros::Value::Percent || info.value == Macros::Value::Number ? number->value()
							      : 0;
	list = studio_.triggers().of(input_);
	if (row >= 0 && size_t(row) < list.size())
		list[size_t(row)] = t;
	else
		list.push_back(t);
	studio_.setInputTriggers(input_, list);
	refresh();
}

// ---------------------------------------------------------------- Advanced · Copy From

void InputSettingsDialog::buildAdvanced(QWidget *page)
{
	auto *v = pageLayout(page);
	auto *h = new QHBoxLayout();
	h->addWidget(new QLabel(QStringLiteral("Delay"), page));
	auto *frames = new QSpinBox(page);
	frames->setRange(0, core::InputOptions::kMaxDelayFrames);
	h->addWidget(frames);
	h->addWidget(new QLabel(QStringLiteral("Frames"), page));
	auto *apply = button(QStringLiteral("Apply"), page);
	h->addWidget(apply);
	h->addStretch(1);
	v->addLayout(h);
	auto *hint = new QLabel(QStringLiteral("Delays the video of this input only. Use Audio Settings to delay the audio."), page);
	hint->setObjectName(QStringLiteral("VHint"));
	v->addWidget(hint);
	v->addStretch(1);
	connect(apply, &QPushButton::clicked, this,
		[this, frames]() { editOptions([&](core::InputOptions &o) { o.delayFrames = frames->value(); }); });
	reload_.push_back([this, frames]() { frames->setValue(input_->options().delayFrames); });
}

void InputSettingsDialog::copyFrom()
{
	QDialog dlg(this);
	dlg.setWindowTitle(QStringLiteral("Copy Input Settings From"));
	dlg.setProperty("light", true);
	dlg.setMinimumWidth(380);
	auto *v = new QVBoxLayout(&dlg);
	auto *source = new QComboBox(&dlg);
	for (const auto &in : studio_.inputs())
		if (in.get() != input_)
			source->addItem(inputText(in.get()), quintptr(in.get()));
	v->addWidget(new QLabel(QStringLiteral("Source"), &dlg));
	v->addWidget(source);
	QCheckBox *checks[4];
	const char *names[] = {"Triggers", "Layers", "Colour Adjust, Key and Correction", "Effects"};
	for (int i = 0; i < 4; ++i) {
		checks[i] = new QCheckBox(QString::fromUtf8(names[i]), &dlg);
		checks[i]->setChecked(true);
		v->addWidget(checks[i]);
	}
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
	buttons->button(QDialogButtonBox::Ok)->setEnabled(source->count() > 0);
	v->addWidget(buttons);
	connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
	if (dlg.exec() != QDialog::Accepted)
		return;
	studio_.copyInputSettings(reinterpret_cast<Input *>(source->currentData().value<quintptr>()), input_, checks[0]->isChecked(),
				  checks[1]->isChecked(), checks[2]->isChecked(), checks[3]->isChecked());
	refresh();
}

} // namespace goyo::ui
