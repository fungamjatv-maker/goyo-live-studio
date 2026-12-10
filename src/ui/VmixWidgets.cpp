// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/VmixWidgets.h"

#include <QColorDialog>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QScrollArea>
#include <QFrame>
#include <QVBoxLayout>
#include <QWidgetAction>

#include <algorithm>
#include <cmath>
#include <memory>

namespace goyo::ui {

QLabel *fieldLabel(const QString &text, QWidget *parent, const QColor &colour)
{
	auto *l = new QLabel(text, parent);
	l->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
	// 최소 폭을 직접 정하면 글자 길이가 무시되므로 긴 글자는 그만큼 넓힌다
	l->setMinimumWidth(std::max(90, l->fontMetrics().horizontalAdvance(text) + 4));
	if (colour.isValid())
		l->setStyleSheet(QStringLiteral("color: %1;").arg(colour.name()));
	return l;
}

// ---------------------------------------------------------------- 탭

TabPages::TabPages(QWidget *parent) : QWidget(parent)
{
	auto *h = new QHBoxLayout(this);
	h->setContentsMargins(0, 0, 0, 0);
	h->setSpacing(0);
	auto *left = new QWidget(this);
	left->setObjectName(QStringLiteral("VTabsSide"));
	left->setAttribute(Qt::WA_StyledBackground);
	left->setFixedWidth(168);
	auto *lv = new QVBoxLayout(left);
	lv->setContentsMargins(0, 0, 0, 0);
	lv->setSpacing(0);
	list_ = new QListWidget(left);
	list_->setObjectName(QStringLiteral("VTabs"));
	list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	lv->addWidget(list_, 1);
	footer_ = new QWidget(left);
	lv->addWidget(footer_);
	h->addWidget(left);
	stack_ = new QStackedWidget(this);
	h->addWidget(stack_, 1);
	connect(list_, &QListWidget::currentRowChanged, this, [this](int row) {
		if (row < 0)
			return;
		stack_->setCurrentIndex(row);
		emit changed(row);
	});
}

QWidget *TabPages::addPage(const QString &title, bool light)
{
	// 페이지가 창보다 길면 줄여서 겹치지 않고 스크롤되게 (작은 화면에서 채팅 견본 · 위치 편집기가 잘리던 문제)
	auto *scroll = new QScrollArea(stack_);
	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	auto *page = new QWidget(scroll);
	page->setObjectName(QStringLiteral("VPage"));
	page->setProperty("light", light);
	page->setAttribute(Qt::WA_StyledBackground);
	scroll->setWidget(page);
	stack_->addWidget(scroll);
	list_->addItem(title);
	if (list_->count() == 1)
		list_->setCurrentRow(0);
	return page;
}

int TabPages::current() const
{
	return list_->currentRow();
}

void TabPages::setCurrent(int index)
{
	list_->setCurrentRow(index);
}

void TabPages::setPageVisible(int index, bool visible)
{
	list_->item(index)->setHidden(!visible);
}

QWidget *TabPages::leftFooter()
{
	return footer_;
}

// ---------------------------------------------------------------- 막대 한 줄

ValueRow::ValueRow(double min, double max, double def, int decimals, bool reset, QWidget *parent)
	: QWidget(parent),
	  min_(min),
	  max_(max),
	  def_(def)
{
	auto *h = new QHBoxLayout(this);
	h->setContentsMargins(0, 0, 0, 0);
	h->setSpacing(8);
	slider_ = new QSlider(Qt::Horizontal, this);
	slider_->setObjectName(QStringLiteral("VSlider"));
	slider_->setRange(0, 1000);
	slider_->setMinimumWidth(120);
	h->addWidget(slider_, 1);
	box_ = new QDoubleSpinBox(this);
	box_->setRange(min, max);
	box_->setDecimals(decimals);
	box_->setSingleStep(decimals ? 0.01 : 1.0);
	box_->setButtonSymbols(QAbstractSpinBox::NoButtons);
	box_->setFixedWidth(64);
	box_->setKeyboardTracking(false);
	h->addWidget(box_);
	if (reset) {
		auto *r = new QPushButton(QStringLiteral("Reset"), this);
		r->setFixedWidth(64);
		r->setAutoDefault(false);
		h->addWidget(r);
		connect(r, &QPushButton::clicked, this, [this]() { change(def_, false); });
	}
	connect(slider_, &QSlider::valueChanged, this,
		[this](int v) { change(min_ + (max_ - min_) * v / 1000.0, true); });
	connect(box_, &QDoubleSpinBox::valueChanged, this, [this](double v) { change(v, false); });
	setValue(def);
}

double ValueRow::value() const
{
	return box_->value();
}

void ValueRow::setValue(double v)
{
	const QSignalBlocker a(slider_), b(box_);
	box_->setValue(v);
	slider_->setValue(int(std::lround((std::clamp(v, min_, max_) - min_) / (max_ - min_) * 1000.0)));
}

void ValueRow::change(double v, bool fromSlider)
{
	{
		const QSignalBlocker a(slider_), b(box_);
		box_->setValue(v);
		if (!fromSlider)
			slider_->setValue(int(std::lround((v - min_) / (max_ - min_) * 1000.0)));
	}
	emit edited(box_->value());
}

// ---------------------------------------------------------------- 색

ColourButton::ColourButton(QWidget *parent) : QWidget(parent)
{
	setFixedSize(34, 20);
	setCursor(Qt::PointingHandCursor);
}

void ColourButton::setColour(const QColor &c)
{
	colour_ = c;
	update();
}

void ColourButton::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.setPen(QColor(0x707070));
	p.setBrush(colour_);
	p.drawRect(rect().adjusted(0, 0, -1, -1));
}

void ColourButton::mousePressEvent(QMouseEvent *)
{
	const QColor c = QColorDialog::getColor(colour_, window(), QStringLiteral("Select Colour"));
	if (!c.isValid())
		return;
	setColour(c);
	emit edited(c);
}

ColourWheel::ColourWheel(QWidget *parent) : QWidget(parent)
{
	setFixedSize(sizeHint());
	setCursor(Qt::CrossCursor);
	const int n = 256;
	wheel_ = QImage(n, n, QImage::Format_ARGB32_Premultiplied);
	wheel_.fill(Qt::transparent);
	for (int y = 0; y < n; ++y)
		for (int x = 0; x < n; ++x) {
			const double dx = (x + 0.5) / (n / 2.0) - 1.0, dy = 1.0 - (y + 0.5) / (n / 2.0);
			const double r = std::hypot(dx, dy);
			if (r > 1.0)
				continue;
			double a = std::atan2(dy, dx) / (2.0 * M_PI);
			if (a < 0)
				a += 1.0;
			// 가운데는 어두운 회색, 둘레로 갈수록 색
			const QColor c = QColor::fromHsvF(float(a), float(r), float(0.25 + 0.65 * r));
			wheel_.setPixelColor(x, y, c);
		}
}

void ColourWheel::setPoint(QPointF p)
{
	point_ = p;
	update();
}

void ColourWheel::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.setRenderHint(QPainter::Antialiasing);
	p.setRenderHint(QPainter::SmoothPixmapTransform);
	const QRectF r = QRectF(rect()).adjusted(3, 3, -3, -3);
	p.drawImage(r, wheel_);
	p.setPen(QPen(QColor(0x8a8a8a), 1.5));
	p.drawEllipse(r);
	const QPointF c(r.center().x() + point_.x() * r.width() / 2, r.center().y() - point_.y() * r.height() / 2);
	p.setPen(QPen(Qt::white, 2));
	p.drawEllipse(c, 5, 5);
}

void ColourWheel::pick(QPointF pos)
{
	const QRectF r = QRectF(rect()).adjusted(3, 3, -3, -3);
	QPointF p((pos.x() - r.center().x()) / (r.width() / 2), (r.center().y() - pos.y()) / (r.height() / 2));
	const double len = std::hypot(p.x(), p.y());
	if (len > 1)
		p /= len;
	setPoint(p);
	emit edited(p);
}

void ColourWheel::mousePressEvent(QMouseEvent *e)
{
	pick(e->position());
}

void ColourWheel::mouseMoveEvent(QMouseEvent *e)
{
	if (e->buttons() & Qt::LeftButton)
		pick(e->position());
}

void fillEffects(QComboBox *combo, core::TransitionEffect current, bool stingers, bool cut)
{
	for (core::TransitionEffect e : core::transitions::menu(stingers, cut))
		combo->addItem(QString::fromUtf8(core::transitions::label(e)), int(e));
	combo->setCurrentIndex(std::max(0, combo->findData(int(current))));
}

void fillTransitionMenu(QMenu *menu, const core::Switcher::Slot &now, std::function<void(const core::Switcher::Slot &)> edited)
{
	menu->clear();
	auto slot = std::make_shared<core::Switcher::Slot>(now);
	for (core::TransitionEffect e : core::transitions::menu(true, false)) {
		QAction *a = menu->addAction(QString::fromUtf8(core::transitions::label(e)));
		a->setCheckable(true);
		a->setChecked(e == now.effect);
		QObject::connect(a, &QAction::triggered, menu, [slot, e, edited]() {
			slot->effect = e;
			edited(*slot);
		});
	}
	menu->addSeparator();
	auto *box = new QWidget(menu);
	auto *v = new QVBoxLayout(box);
	v->setContentsMargins(10, 4, 10, 6);
	v->setSpacing(4);
	v->addWidget(new QLabel(QStringLiteral("<b>Duration Milliseconds</b>"), box));
	auto *ms = new QSpinBox(box);
	ms->setRange(1, 60000);
	ms->setSingleStep(100);
	ms->setValue(now.ms);
	ms->setObjectName(QStringLiteral("SlotDuration"));
	v->addWidget(ms);
	QObject::connect(ms, &QSpinBox::valueChanged, menu, [slot, edited](int value) {
		slot->ms = value;
		edited(*slot);
	});
	auto *wa = new QWidgetAction(menu);
	wa->setDefaultWidget(box);
	menu->addAction(wa);
}

} // namespace goyo::ui
