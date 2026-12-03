// SPDX-License-Identifier: GPL-2.0-or-later
// libobs 화면을 그리는 네이티브 위젯 (OBS Studio의 OBSQTDisplay와 같은 방식).
// 실제 렌더링은 core::VideoMonitor가 하고, 이 위젯은 창 핸들·크기만 넘긴다.
#pragma once

#include "core/VideoMonitor.h"

#include <QWidget>

namespace goyo::ui {

class DisplayWidget : public QWidget {
	Q_OBJECT

public:
	explicit DisplayWidget(core::VideoMonitor::Mode mode, QWidget *parent = nullptr);
	~DisplayWidget() override;

	core::VideoMonitor &monitor() { return monitor_; }
	QPaintEngine *paintEngine() const override { return nullptr; }

protected:
	void paintEvent(QPaintEvent *event) override;
	void resizeEvent(QResizeEvent *event) override;
	void moveEvent(QMoveEvent *event) override;
	bool eventFilter(QObject *watched, QEvent *event) override;

private:
	void createDisplay();
	QSize pixelSize() const;

	core::VideoMonitor monitor_;
};

} // namespace goyo::ui
