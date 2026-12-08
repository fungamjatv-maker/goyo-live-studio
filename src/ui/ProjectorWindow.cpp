// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/ProjectorWindow.h"
#include "ui/DisplayWidget.h"

#include "core/MultiView.h"
#include "core/Studio.h"

#include <QCloseEvent>
#include <QContextMenuEvent>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QScreen>
#include <QVBoxLayout>

namespace goyo::ui {

ProjectorWindow::ProjectorWindow(core::Studio &studio, Kind kind, QScreen *screen, core::Input *input)
	: QWidget(nullptr, Qt::Window), studio_(studio), kind_(kind)
{
	setAttribute(Qt::WA_DeleteOnClose, true);
	setAttribute(Qt::WA_QuitOnClose, false); // 마지막 창이어도 앱 종료 안 함 (OBSProjector와 같음)
	setStyleSheet(QStringLiteral("background: black;"));

	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	setKind(kind, input);
	if (screen)
		showOnScreen(screen);
	else
		showWindowed();
}

ProjectorWindow::~ProjectorWindow()
{
	delete display_; // 렌더 스레드가 multi_를 더 쓰지 않게 먼저
}

void ProjectorWindow::setKind(Kind kind, core::Input *input)
{
	input_ = kind == Kind::Input ? input : nullptr;
	if (display_ && kind == kind_) {
		if (kind == Kind::Input)
			display_->monitor().setInput(input_);
		updateTitle();
		updateCursor(); // 누르기 설정이 바뀌었을 수 있다
		return;
	}
	using Mode = core::VideoMonitor::Mode;
	const bool multi = kind == Kind::MultiView || kind == Kind::MultiView2;
	delete display_;
	kind_ = kind;
	multi_ = multi ? std::make_unique<core::MultiView>(studio_, kind == Kind::MultiView ? 0 : 1) : nullptr;
	display_ = new DisplayWidget(kind == Kind::Program ? Mode::ProgramOutput : multi ? Mode::Multi : Mode::Source, this);
	display_->monitor().setMultiView(multi_.get());
	display_->setContextMenuPolicy(Qt::NoContextMenu); // 오른쪽 클릭은 이 창이 받는다
	layout()->addWidget(display_);
	if (kind == Kind::Preview)
		setInput(studio_.switcher().preview());
	else if (kind == Kind::Input)
		display_->monitor().setInput(input_);
	updateTitle();
	updateCursor();
}

bool ProjectorWindow::clickable() const
{
	return multi_ && studio_.multiView(kind_ == Kind::MultiView ? 0 : 1).clickSelect;
}

void ProjectorWindow::updateCursor()
{
	if (screen_ && !clickable())
		setCursor(Qt::BlankCursor);
	else
		unsetCursor();
}

QString ProjectorWindow::kindName(Kind kind)
{
	switch (kind) {
	case Kind::Program:
		return QStringLiteral("Output");
	case Kind::Preview:
		return QStringLiteral("Preview");
	case Kind::MultiView:
		return QStringLiteral("MultiView");
	case Kind::MultiView2:
		return QStringLiteral("MultiView2");
	case Kind::Input:
		return QStringLiteral("Input");
	}
	return {};
}

QString ProjectorWindow::screenLabel(QScreen *screen)
{
	if (!screen)
		return {};
	const QSize size = screen->size() * screen->devicePixelRatio();
	return QStringLiteral("%1 (%2×%3)").arg(screen->name()).arg(size.width()).arg(size.height());
}

void ProjectorWindow::updateTitle()
{
	setWindowTitle(QStringLiteral("External - %1").arg(input_ ? QString::fromStdString(input_->name()) : kindName(kind_)));
}

void ProjectorWindow::setInput(core::Input *input)
{
	if (kind_ == Kind::Preview)
		display_->monitor().setInput(input);
}

void ProjectorWindow::dropInput(const core::Input *input)
{
	if (!input_ || input_ != input)
		return;
	input_ = nullptr;
	display_->monitor().setInput(nullptr);
	updateTitle();
}

void ProjectorWindow::showOnScreen(QScreen *screen)
{
	screen_ = screen;
	if (isFullScreen())
		showNormal();
	// OBSProjector::SetMonitor 와 같은 순서
	setGeometry(screen->geometry());
	showFullScreen();
	updateCursor();
}

void ProjectorWindow::showWindowed()
{
	screen_ = nullptr;
	if (isFullScreen())
		showNormal();
	updateCursor();
	resize(960, 540);
	show();
	raise();
	activateWindow();
}

void ProjectorWindow::keyPressEvent(QKeyEvent *event)
{
	if (event->key() == Qt::Key_Escape) {
		close();
		return;
	}
	QWidget::keyPressEvent(event);
}

void ProjectorWindow::contextMenuEvent(QContextMenuEvent *event)
{
	QMenu menu(this);
	QMenu *screens = menu.addMenu(QStringLiteral("Fullscreen"));
	for (QScreen *s : QGuiApplication::screens()) {
		QAction *a = screens->addAction(screenLabel(s), this, [this, s]() { showOnScreen(s); });
		a->setCheckable(true);
		a->setChecked(s == screen_);
	}
	QAction *windowed = menu.addAction(QStringLiteral("Show in Window"), this, &ProjectorWindow::showWindowed);
	windowed->setEnabled(screen_ != nullptr);
	menu.addSeparator();
	menu.addAction(QStringLiteral("Close"), this, &QWidget::close);
	unsetCursor();
	menu.exec(event->globalPos());
	updateCursor();
}

// vMix "Enable Click to select Input"
void ProjectorWindow::mousePressEvent(QMouseEvent *event)
{
	if (event->button() != Qt::LeftButton || !clickable()) {
		QWidget::mousePressEvent(event);
		return;
	}
	double x, y;
	obs_video_info ovi;
	const QPointF p = display_->mapFrom(this, event->position());
	if (core::VideoMonitor::mapToCanvas(p.x(), p.y(), uint32_t(display_->width()), uint32_t(display_->height()), x, y) && obs_get_video_info(&ovi))
		if (core::Input *in = multi_->inputAt(x / ovi.base_width, y / ovi.base_height))
			if (core::Switcher *sw = studio_.mixByNumber(studio_.multiView(kind_ == Kind::MultiView ? 0 : 1).mix); sw && !sw->wouldLoop(in))
				sw->setPreview(in);
}

void ProjectorWindow::closeEvent(QCloseEvent *event)
{
	if (multi_)
		multi_->dropInput(nullptr); // 창은 조금 뒤에 지워진다. 그 사이 입력이 없어져도 되게
	emit closed();
	QWidget::closeEvent(event);
}

} // namespace goyo::ui
