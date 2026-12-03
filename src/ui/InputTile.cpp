// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/InputTile.h"

#include "core/Input.h"
#include "core/Studio.h"
#include "ui/DisplayWidget.h"
#include "ui/LevelMeter.h"
#include "ui/Theme.h"

#include <QContextMenuEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

namespace goyo::ui {

namespace {

void repolish(QWidget *w)
{
	w->style()->unpolish(w);
	w->style()->polish(w);
}

void setProp(QWidget *w, const char *name, const QVariant &value)
{
	if (w->property(name) == value)
		return;
	w->setProperty(name, value);
	repolish(w);
}

} // namespace

QString kindIconName(int kind)
{
	switch (core::Input::Kind(kind)) {
	case core::Input::Kind::Camera:
		return QStringLiteral("camera");
	case core::Input::Kind::Screen:
		return QStringLiteral("monitor");
	case core::Input::Kind::Media:
		return QStringLiteral("film");
	case core::Input::Kind::Image:
		return QStringLiteral("image");
	case core::Input::Kind::Title:
		return QStringLiteral("text");
	case core::Input::Kind::Srt:
		return QStringLiteral("phone");
	case core::Input::Kind::Color:
		return QStringLiteral("palette");
	}
	return QStringLiteral("monitor");
}

InputTile::InputTile(core::Studio &studio, core::Input *input, QWidget *parent)
	: QFrame(parent),
	  studio_(studio),
	  input_(input)
{
	setObjectName(QStringLiteral("InputTile"));
	setAttribute(Qt::WA_StyledBackground);

	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(1, 1, 1, 1);
	root->setSpacing(0);

	// ---- 헤더 ----
	auto *header = new QWidget(this);
	header->setObjectName(QStringLiteral("TileHeader"));
	header->setAttribute(Qt::WA_StyledBackground);
	header->setFixedHeight(28);
	auto *hl = new QHBoxLayout(header);
	hl->setContentsMargins(8, 0, 4, 0);
	hl->setSpacing(6);
	kindIcon_ = new QLabel(header);
	kindIcon_->setPixmap(theme::icon(kindIconName(int(input->kind()))).pixmap(16, 16));
	hl->addWidget(kindIcon_);
	title_ = new QLabel(header);
	title_->setObjectName(QStringLiteral("TileTitle"));
	hl->addWidget(title_, 1);
	badge_ = new QLabel(header);
	badge_->setObjectName(QStringLiteral("TileBadge"));
	badge_->hide();
	hl->addWidget(badge_);
	auto *close = new QToolButton(header);
	close->setProperty("role", "icon");
	close->setIcon(theme::icon(QStringLiteral("x")));
	close->setIconSize(QSize(14, 14));
	close->setToolTip(QStringLiteral("입력 삭제"));
	hl->addWidget(close);
	root->addWidget(header);

	// ---- 썸네일 ----
	display_ = new DisplayWidget(core::VideoMonitor::Mode::Source, this);
	display_->setMinimumSize(80, 45);
	display_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
	display_->monitor().setInput(input);
	display_->installEventFilter(this);
	header->installEventFilter(this);
	root->addWidget(display_, 1);

	// ---- 하단 ----
	auto *footer = new QWidget(this);
	footer->setObjectName(QStringLiteral("TileFooter"));
	footer->setAttribute(Qt::WA_StyledBackground);
	footer->setFixedHeight(28);
	auto *fl = new QHBoxLayout(footer);
	fl->setContentsMargins(4, 2, 4, 2);
	fl->setSpacing(3);
	for (int i = 0; i < 4; ++i) {
		auto *b = new QPushButton(QString::number(i + 1), footer);
		b->setProperty("role", "overlay");
		b->setToolTip(QStringLiteral("오버레이 %1번 채널에 올리기/내리기").arg(i + 1));
		b->setFocusPolicy(Qt::NoFocus);
		fl->addWidget(b);
		overlays_[i] = b;
		connect(b, &QPushButton::clicked, this, [this, i]() { studio_.overlays().toggle(i, input_); });
	}
	fl->addSpacing(4);
	auto_ = new QPushButton(QStringLiteral("AUTO"), footer);
	auto_->setProperty("role", "tileAuto");
	auto_->setToolTip(QStringLiteral("이 입력을 마지막 효과로 프로그램에 전환"));
	auto_->setFocusPolicy(Qt::NoFocus);
	fl->addWidget(auto_);
	fl->addSpacing(2);
	mute_ = new QToolButton(footer);
	mute_->setProperty("role", "icon");
	mute_->setCheckable(true);
	mute_->setIconSize(QSize(16, 16));
	mute_->setToolTip(QStringLiteral("음소거"));
	fl->addWidget(mute_);
	level_ = new LevelMeter(footer);
	level_->setFixedHeight(14);
	level_->setMinimumWidth(40);
	fl->addWidget(level_, 1);
	auto *gear = new QToolButton(footer);
	gear->setProperty("role", "icon");
	gear->setIcon(theme::icon(QStringLiteral("gear")));
	gear->setIconSize(QSize(16, 16));
	gear->setToolTip(QStringLiteral("입력 설정"));
	fl->addWidget(gear);
	root->addWidget(footer);

	connect(close, &QToolButton::clicked, this, [this]() { emit removeRequested(input_); });
	connect(gear, &QToolButton::clicked, this, [this]() { emit settingsRequested(input_); });
	connect(mute_, &QToolButton::toggled, this, [this](bool on) {
		input_->setMuted(on);
		mute_->setIcon(theme::icon(on ? QStringLiteral("speaker-mute") : QStringLiteral("speaker")));
	});
	connect(auto_, &QPushButton::clicked, this, [this]() {
		core::Switcher &sw = studio_.switcher();
		if (sw.program() == input_ || sw.isTransitioning())
			return;
		sw.setPreview(input_);
		const auto effect = sw.lastEffect() == core::Switcher::Effect::Cut ? core::Switcher::Effect::Fade
										   : sw.lastEffect();
		sw.autoTransition(effect);
	});

	meter_.attach(input);
	refresh();
}

InputTile::~InputTile()
{
	// 볼륨미터와 화면을 입력보다 먼저 뗀다
	meter_.attach(nullptr);
	display_->monitor().setInput(nullptr);
}

void InputTile::refresh()
{
	title_->setText(QStringLiteral("<b>%1</b>&nbsp;&nbsp;%2")
				.arg(input_->number(), 2, 10, QLatin1Char('0'))
				.arg(QString::fromStdString(input_->name()).toHtmlEscaped()));
	setToolTip(QString::fromStdString(input_->name()));

	core::Switcher &sw = studio_.switcher();
	const char *state = "";
	if (sw.program() == input_)
		state = "program";
	else if (sw.preview() == input_)
		state = "preview";
	setProp(this, "state", QString::fromLatin1(state));
	if (*state) {
		badge_->setText(sw.program() == input_ ? QStringLiteral("PGM") : QStringLiteral("PVW"));
		setProp(badge_, "state", QString::fromLatin1(state));
		badge_->show();
	} else {
		badge_->hide();
	}
	for (QWidget *w : findChildren<QWidget *>(QStringLiteral("TileHeader")))
		setProp(w, "state", QString::fromLatin1(state));

	for (int i = 0; i < 4; ++i)
		setProp(overlays_[i], "on", studio_.overlays().input(i) == input_);

	const bool muted = input_->isMuted();
	mute_->blockSignals(true);
	mute_->setChecked(muted);
	mute_->blockSignals(false);
	mute_->setIcon(theme::icon(muted ? QStringLiteral("speaker-mute") : QStringLiteral("speaker")));
	mute_->setEnabled(input_->hasAudio());
	auto_->setEnabled(sw.program() != input_ && !sw.isTransitioning());
}

void InputTile::tick()
{
	float l, r;
	meter_.takePeaks(l, r);
	level_->setLevels(l, r);
}

void InputTile::select()
{
	studio_.switcher().setPreview(input_);
}

bool InputTile::eventFilter(QObject *watched, QEvent *event)
{
	// 썸네일(네이티브 위젯)과 헤더 클릭도 타일 클릭으로 처리
	switch (event->type()) {
	case QEvent::MouseButtonPress: {
		auto *me = static_cast<QMouseEvent *>(event);
		if (me->button() == Qt::LeftButton)
			select();
		else if (me->button() == Qt::RightButton)
			showMenu(me->globalPosition().toPoint());
		return true;
	}
	case QEvent::MouseButtonDblClick:
		if (static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton)
			emit settingsRequested(input_);
		return true;
	default:
		break;
	}
	return QFrame::eventFilter(watched, event);
}

void InputTile::mousePressEvent(QMouseEvent *event)
{
	if (event->button() == Qt::LeftButton)
		select();
	QFrame::mousePressEvent(event);
}

void InputTile::mouseDoubleClickEvent(QMouseEvent *event)
{
	if (event->button() == Qt::LeftButton)
		emit settingsRequested(input_);
}

void InputTile::contextMenuEvent(QContextMenuEvent *event)
{
	showMenu(event->globalPos());
}

void InputTile::showMenu(const QPoint &globalPos)
{
	QMenu menu(this);
	menu.addAction(QStringLiteral("프리뷰로 보내기"), this, [this]() { select(); });
	menu.addAction(QStringLiteral("설정…"), this, [this]() { emit settingsRequested(input_); });
	menu.addAction(QStringLiteral("이름 바꾸기…"), this, [this]() { emit renameRequested(input_); });
	QAction *fav = menu.addAction(QStringLiteral("즐겨찾기"));
	fav->setCheckable(true);
	fav->setChecked(input_->isFavorite());
	connect(fav, &QAction::toggled, this, [this](bool on) { studio_.setFavorite(input_, on); });
	if (input_->isMedia()) {
		menu.addSeparator();
		menu.addAction(QStringLiteral("처음부터 재생"), this, [this]() { input_->restart(); });
	}
	menu.addSeparator();
	menu.addAction(QStringLiteral("삭제"), this, [this]() { emit removeRequested(input_); });
	menu.exec(globalPos);
}

} // namespace goyo::ui
