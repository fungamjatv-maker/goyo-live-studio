// SPDX-License-Identifier: GPL-2.0-or-later
// 메인 창 (docs/design.png 레이아웃)
#pragma once

#include <QMainWindow>

#include <memory>
#include <string>

class QTimer;

namespace goyo::core {
class Studio;
}

namespace goyo::ui {

class MonitorPanel;
class TransitionPanel;

class MainWindow : public QMainWindow {
	Q_OBJECT

public:
	// testMediaPath: 개발용 테스트 미디어 파일 (없으면 단색 입력만)
	explicit MainWindow(const std::string &testMediaPath, QWidget *parent = nullptr);
	~MainWindow() override;

private:
	void onSwitcherChanged();
	QWidget *buildPlaceholder(const QString &text);

	// 소멸자에서 화면 위젯을 먼저 지운 뒤 해제한다 (libobs 객체 해제 순서)
	std::unique_ptr<core::Studio> studio_;

	MonitorPanel *preview_ = nullptr;
	MonitorPanel *program_ = nullptr;
	TransitionPanel *transitions_ = nullptr;
	QTimer *meterTimer_ = nullptr;
};

} // namespace goyo::ui
