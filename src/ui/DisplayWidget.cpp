// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/DisplayWidget.h"

#include <QPlatformSurfaceEvent>
#include <QResizeEvent>
#include <QWindow>

namespace goyo::ui {

DisplayWidget::DisplayWidget(core::VideoMonitor::Mode mode, QWidget *parent) : QWidget(parent), monitor_(mode)
{
	// frontend/widgets/OBSQTDisplay.cpp 와 같은 속성
	setAttribute(Qt::WA_PaintOnScreen);
	setAttribute(Qt::WA_StaticContents);
	setAttribute(Qt::WA_NoSystemBackground);
	setAttribute(Qt::WA_OpaquePaintEvent);
	setAttribute(Qt::WA_DontCreateNativeAncestors);
	setAttribute(Qt::WA_NativeWindow);

	setMinimumSize(160, 90);

	connect(windowHandle(), &QWindow::visibleChanged, this, [this](bool visible) {
		if (!visible)
			return;
		if (!monitor_.isCreated()) {
			createDisplay();
		} else {
			const QSize size = pixelSize();
			monitor_.resize(size.width(), size.height());
		}
	});
	connect(windowHandle(), &QWindow::screenChanged, this, [this](QScreen *) {
		createDisplay();
		const QSize size = pixelSize();
		monitor_.resize(size.width(), size.height());
		monitor_.updateColorSpace();
	});

	// 네이티브 표면이 없어지기 직전에 obs_display를 먼저 해제한다
	windowHandle()->installEventFilter(this);
}

DisplayWidget::~DisplayWidget()
{
	monitor_.destroy();
}

QSize DisplayWidget::pixelSize() const
{
	return size() * devicePixelRatioF();
}

void DisplayWidget::createDisplay()
{
	if (monitor_.isCreated() || !windowHandle() || !windowHandle()->isExposed())
		return;
	const QSize size = pixelSize();
	monitor_.create(reinterpret_cast<void *>(windowHandle()->winId()), size.width(), size.height());
}

void DisplayWidget::paintEvent(QPaintEvent *event)
{
	createDisplay();
	QWidget::paintEvent(event);
}

void DisplayWidget::resizeEvent(QResizeEvent *event)
{
	QWidget::resizeEvent(event);
	createDisplay();
	if (isVisible() && monitor_.isCreated()) {
		const QSize size = pixelSize();
		monitor_.resize(size.width(), size.height());
	}
}

void DisplayWidget::moveEvent(QMoveEvent *event)
{
	QWidget::moveEvent(event);
	monitor_.updateColorSpace();
}

void DisplayWidget::syncNativePosition()
{
	QWidget *native = nativeParentWidget();
	QWindow *window = windowHandle();
	if (!native || !window)
		return;
	const QRect want(mapTo(native, QPoint(0, 0)), size());
	if (window->geometry() != want)
		window->setGeometry(want);
}

bool DisplayWidget::eventFilter(QObject *watched, QEvent *event)
{
	if (event->type() == QEvent::PlatformSurface) {
		auto *surfaceEvent = static_cast<QPlatformSurfaceEvent *>(event);
		if (surfaceEvent->surfaceEventType() == QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed)
			monitor_.destroy();
	}
	return QWidget::eventFilter(watched, event);
}

} // namespace goyo::ui
