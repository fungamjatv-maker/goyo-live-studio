// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/ProjectorWindow.h"
#include "ui/DisplayWidget.h"

#include <QCloseEvent>
#include <QContextMenuEvent>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMenu>
#include <QScreen>
#include <QVBoxLayout>

namespace goyo::ui {

ProjectorWindow::ProjectorWindow(Kind kind, QScreen *screen, QWidget *parent)
	: QWidget(parent, Qt::Window), kind_(kind)
{
	setAttribute(Qt::WA_DeleteOnClose, true);
	setAttribute(Qt::WA_QuitOnClose, false); // 마지막 창이어도 앱 종료 안 함 (OBSProjector와 같음)
	setStyleSheet(QStringLiteral("background: black;"));

	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	display_ = new DisplayWidget(kind == Kind::Program ? core::VideoMonitor::Mode::ProgramOutput
							   : core::VideoMonitor::Mode::Source,
				     this);
	display_->setContextMenuPolicy(Qt::NoContextMenu); // 오른쪽 클릭은 이 창이 받는다
	layout->addWidget(display_);

	updateTitle();
	if (screen)
		showOnScreen(screen);
	else
		showWindowed();
}

ProjectorWindow::~ProjectorWindow() = default;

QString ProjectorWindow::screenLabel(QScreen *screen)
{
	if (!screen)
		return {};
	const QSize size = screen->size() * screen->devicePixelRatio();
	return QStringLiteral("%1 (%2×%3)").arg(screen->name()).arg(size.width()).arg(size.height());
}

void ProjectorWindow::updateTitle()
{
	const QString what = kind_ == Kind::Program ? QStringLiteral("Output") : QStringLiteral("Preview");
	setWindowTitle(QStringLiteral("External - %1").arg(what));
}

void ProjectorWindow::setInput(core::Input *input)
{
	if (kind_ == Kind::Preview)
		display_->monitor().setInput(input);
}

void ProjectorWindow::showOnScreen(QScreen *screen)
{
	screen_ = screen;
	if (isFullScreen())
		showNormal();
	// OBSProjector::SetMonitor 와 같은 순서
	setGeometry(screen->geometry());
	showFullScreen();
	setCursor(Qt::BlankCursor);
}

void ProjectorWindow::showWindowed()
{
	screen_ = nullptr;
	if (isFullScreen())
		showNormal();
	unsetCursor();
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
	if (screen_)
		setCursor(Qt::BlankCursor);
}

void ProjectorWindow::closeEvent(QCloseEvent *event)
{
	emit closed();
	QWidget::closeEvent(event);
}

} // namespace goyo::ui
