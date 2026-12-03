// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/MainWindow.h"

namespace goyo::ui {

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent)
{
	setWindowTitle(QStringLiteral("GOYO LIVE STUDIO"));
	// design.png 기준 크기
	resize(1672, 941);
	// 다크 테마 바탕색 (세부 스타일은 2단계에서)
	setStyleSheet(QStringLiteral("QMainWindow { background-color: #15161d; }"));
}

} // namespace goyo::ui
