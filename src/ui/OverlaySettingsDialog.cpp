// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/OverlaySettingsDialog.h"

#include "core/Input.h"
#include "core/Studio.h"
#include "ui/VmixWidgets.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QSpinBox>
#include <QVBoxLayout>

#include <cmath>

namespace goyo::ui {

using core::Placement;

// ---------------------------------------------------------------- 자리 그림

PlacementBox::PlacementBox(QWidget *parent) : QWidget(parent)
{
	setFixedSize(256, 144);
	setCursor(Qt::SizeAllCursor);
	setToolTip(QStringLiteral("Drag to move. Hold Shift and drag to resize"));
}

void PlacementBox::setPlacement(const Placement &p)
{
	place_ = p;
	update();
}

void PlacementBox::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.setRenderHint(QPainter::Antialiasing);
	p.fillRect(rect(), QColor(0x202020));
	p.translate(width() / 2.0 * (1 + place_.panX), height() / 2.0 * (1 - place_.panY));
	p.rotate(place_.rotate);
	const double w = width() * place_.zoom * place_.zoomX, h = height() * place_.zoom * place_.zoomY;
	p.setPen(QPen(QColor(0xff5050), 1));
	p.setBrush(QColor(0xc03030));
	p.drawRect(QRectF(-w / 2, -h / 2, w, h));
}

void PlacementBox::mousePressEvent(QMouseEvent *e)
{
	from_ = e->position();
	start_ = place_;
}

void PlacementBox::mouseMoveEvent(QMouseEvent *e)
{
	const QPointF d = e->position() - from_;
	Placement p = start_;
	if (e->modifiers() & Qt::ShiftModifier) {
		p.zoom = std::clamp(p.zoom * float(std::exp((d.x() - d.y()) / width() * 2)), 0.02f, 5.0f);
	} else {
		p.panX += float(d.x() * 2 / width());
		p.panY -= float(d.y() * 2 / height());
	}
	setPlacement(p);
	emit edited(p);
}

// ---------------------------------------------------------------- 창

OverlaySettingsDialog::OverlaySettingsDialog(core::Studio &studio, int channel, QWidget *parent)
	: QDialog(parent),
	  studio_(studio)
{
	setWindowTitle(QStringLiteral("Overlay Settings"));
	setProperty("light", true);
	setMinimumWidth(620);
	for (int i = 0; i < core::Overlays::kCount; ++i)
		overlays_[size_t(i)] = studio_.overlays().settings(i);
	for (int i = 0; i < core::transitions::kStingerCount; ++i)
		stingers_[size_t(i)] = {studio_.stingerInput(i), studio_.switcher().stinger(i).cutPointMs};

	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(16, 14, 16, 12);
	root->setSpacing(10);
	auto *g = new QGridLayout();
	g->setColumnStretch(1, 1);
	g->setVerticalSpacing(7);
	root->addLayout(g);
	int r = 0;
	const auto add = [&](const QString &name, QWidget *w) {
		g->addWidget(fieldLabel(name, this), r, 0);
		g->addWidget(w, r++, 1);
	};
	number_ = new QComboBox(this);
	for (int i = 0; i < core::Overlays::kCount; ++i)
		number_->addItem(QStringLiteral("Overlay %1").arg(i + 1));
	for (int i = 0; i < core::transitions::kStingerCount; ++i)
		number_->addItem(QStringLiteral("Stinger %1").arg(i + 1));
	add(QStringLiteral("Number"), number_);
	type_ = new QComboBox(this);
	type_->addItem(QStringLiteral("Fullscreen"));
	type_->addItem(QStringLiteral("Picture In Picture"));
	add(QStringLiteral("Type"), type_);
	effect_ = new QComboBox(this);
	fillEffects(effect_, core::TransitionEffect::Fade, false, true);
	// Merge는 앞뒤 화면이 있어야 하는 효과라 오버레이에서는 페이드와 같다
	add(QStringLiteral("Effect"), effect_);
	const auto ms = [this](int max, const QString &special) {
		auto *s = new QSpinBox(this);
		s->setRange(0, max);
		s->setSingleStep(100);
		s->setSuffix(QStringLiteral(" Milliseconds"));
		if (!special.isEmpty())
			s->setSpecialValueText(special);
		return s;
	};
	effectMs_ = ms(60000, {});
	add(QStringLiteral("Effect Duration"), effectMs_);
	duration_ = ms(3600000, QStringLiteral("0 (stay on until turned off)"));
	add(QStringLiteral("Duration"), duration_);
	stingerInput_ = new QComboBox(this);
	stingerInput_->addItem(QStringLiteral("None"), quintptr(0));
	for (const auto &in : studio_.inputs())
		if (in->kind() == core::Input::Kind::Media)
			stingerInput_->addItem(QStringLiteral("%1 %2").arg(in->number()).arg(QString::fromStdString(in->name())),
					       quintptr(in.get()));
	stingerInput_->setToolTip(QStringLiteral("Video or Image Sequence input that is played over the transition"));
	add(QStringLiteral("Stinger Input"), stingerInput_);
	cut_ = ms(60000, {});
	cut_->setToolTip(QStringLiteral("Time when the Output changes underneath the stinger"));
	add(QStringLiteral("Stinger Cut Point"), cut_);
	alpha_ = new ValueRow(0, 255, 255, 0, false, this);
	add(QStringLiteral("Alpha"), alpha_);

	pip_ = new QGroupBox(QStringLiteral("Picture In Picture Location"), this);
	auto *ph = new QHBoxLayout(pip_);
	auto *pg = new QGridLayout();
	pg->setVerticalSpacing(4);
	ph->addLayout(pg, 1);
	static float Placement::*const fields[] = {&Placement::zoom,  &Placement::zoomX, &Placement::zoomY,
						   &Placement::panX, &Placement::panY,  &Placement::rotate};
	const char *names[] = {"Zoom", "Zoom X", "Zoom Y", "Pan X", "Pan Y", "Rotate"};
	for (int i = 0; i < 6; ++i) {
		const bool zoom = i < 3, pan = i == 3 || i == 4;
		place_[size_t(i)] = new ValueRow(zoom ? 0 : pan ? -2 : -360, zoom ? 5 : pan ? 2 : 360, i == 0 ? 0.5 : zoom ? 1 : 0,
						 i == 5 ? 1 : 3, true, pip_);
		pg->addWidget(fieldLabel(QString::fromUtf8(names[i]), pip_), i, 0);
		pg->addWidget(place_[size_t(i)], i, 1);
		connect(place_[size_t(i)], &ValueRow::edited, this, [this, i](double v) {
			current().place.*fields[i] = float(v);
			box_->setPlacement(current().place);
		});
	}
	box_ = new PlacementBox(pip_);
	ph->addWidget(box_, 0, Qt::AlignTop);
	connect(box_, &PlacementBox::edited, this, [this](const Placement &p) {
		current().place = p;
		for (int i = 0; i < 6; ++i)
			place_[size_t(i)]->setValue(p.*fields[i]);
	});
	root->addWidget(pip_);

	border_ = new QGroupBox(QStringLiteral("Border"), this);
	auto *bl = new QHBoxLayout(border_);
	bl->addWidget(new QLabel(QStringLiteral("Colour"), border_));
	colour_ = new ColourButton(border_);
	bl->addWidget(colour_);
	bl->addWidget(new QLabel(QStringLiteral("Thickness"), border_));
	thickness_ = new ValueRow(0, 100, 0, 0, false, border_);
	bl->addWidget(thickness_, 1);
	bl->addWidget(new QLabel(QStringLiteral("Radius"), border_));
	radius_ = new ValueRow(0, 1, 0, 2, false, border_);
	bl->addWidget(radius_, 1);
	root->addWidget(border_);
	root->addStretch(1);

	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
	root->addWidget(buttons);
	connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

	connect(number_, &QComboBox::currentIndexChanged, this, [this]() { load(); });
	connect(type_, &QComboBox::currentIndexChanged, this, [this](int i) {
		if (loading_)
			return;
		current().pip = i == 1;
		load();
	});
	connect(effect_, &QComboBox::currentIndexChanged, this, [this]() {
		if (!loading_)
			current().effect = core::TransitionEffect(effect_->currentData().toInt());
	});
	connect(effectMs_, &QSpinBox::valueChanged, this, [this](int v) {
		if (!loading_)
			current().effectMs = v;
	});
	connect(duration_, &QSpinBox::valueChanged, this, [this](int v) {
		if (!loading_)
			current().durationMs = v;
	});
	connect(alpha_, &ValueRow::edited, this, [this](double v) { current().alpha = int(v); });
	connect(colour_, &ColourButton::edited, this, [this](const QColor &c) { current().border.colour = c.rgb() & 0xFFFFFF; });
	connect(thickness_, &ValueRow::edited, this, [this](double v) { current().border.thickness = float(v); });
	connect(radius_, &ValueRow::edited, this, [this](double v) { current().border.radius = float(v); });
	connect(stingerInput_, &QComboBox::currentIndexChanged, this, [this]() {
		if (loading_ || !stinger())
			return;
		Stinger &s = stingers_[size_t(number_->currentIndex() - core::Overlays::kCount)];
		s.input = reinterpret_cast<core::Input *>(stingerInput_->currentData().value<quintptr>());
		// 처음 고르면 영상 가운데에서 바꾼다
		if (s.input && s.cutMs == 0) {
			s.cutMs = int(s.input->mediaDurationMs() / 2);
			load();
		}
	});
	connect(cut_, &QSpinBox::valueChanged, this, [this](int v) {
		if (!loading_ && stinger())
			stingers_[size_t(number_->currentIndex() - core::Overlays::kCount)].cutMs = v;
	});
	number_->setCurrentIndex(channel);
	load();
}

bool OverlaySettingsDialog::stinger() const
{
	return number_->currentIndex() >= core::Overlays::kCount;
}

core::Overlays::Settings &OverlaySettingsDialog::current()
{
	return overlays_[size_t(std::min(number_->currentIndex(), core::Overlays::kCount - 1))];
}

void OverlaySettingsDialog::load()
{
	loading_ = true;
	const bool st = stinger();
	for (QWidget *w : std::initializer_list<QWidget *>{type_, effect_, effectMs_, duration_, alpha_})
		w->setEnabled(!st);
	stingerInput_->setEnabled(st);
	cut_->setEnabled(st);
	if (st) {
		const Stinger &s = stingers_[size_t(number_->currentIndex() - core::Overlays::kCount)];
		stingerInput_->setCurrentIndex(std::max(0, stingerInput_->findData(quintptr(s.input))));
		cut_->setValue(s.cutMs);
	} else {
		const core::Overlays::Settings &o = current();
		type_->setCurrentIndex(o.pip ? 1 : 0);
		effect_->setCurrentIndex(std::max(0, effect_->findData(int(o.effect))));
		effectMs_->setValue(o.effectMs);
		duration_->setValue(o.durationMs);
		alpha_->setValue(o.alpha);
		emit box_->edited(o.place); // 막대도 함께
		box_->setPlacement(o.place);
		colour_->setColour(QColor::fromRgb(o.border.colour));
		thickness_->setValue(o.border.thickness);
		radius_->setValue(o.border.radius);
	}
	pip_->setEnabled(!st && current().pip);
	border_->setEnabled(!st && current().pip);
	loading_ = false;
}

void OverlaySettingsDialog::accept()
{
	for (int i = 0; i < core::Overlays::kCount; ++i)
		studio_.overlays().setSettings(i, overlays_[size_t(i)]);
	for (int i = 0; i < core::transitions::kStingerCount; ++i)
		studio_.setStinger(i, stingers_[size_t(i)].input, stingers_[size_t(i)].cutMs);
	QDialog::accept();
}

} // namespace goyo::ui
