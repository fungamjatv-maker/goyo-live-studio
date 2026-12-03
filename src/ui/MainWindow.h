// SPDX-License-Identifier: GPL-2.0-or-later
// 메인 창. 1단계에서는 빈 창만 띄운다 (화면 구성은 2단계부터 docs/design.png 기준).
#pragma once

#include <QMainWindow>

namespace goyo::ui {

class MainWindow : public QMainWindow {
	Q_OBJECT

public:
	explicit MainWindow(QWidget *parent = nullptr);
};

} // namespace goyo::ui
