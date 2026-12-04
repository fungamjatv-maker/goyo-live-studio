// SPDX-License-Identifier: GPL-2.0-or-later
// 메인 창 (docs/design.png 레이아웃)
#pragma once

#include "ui/SoakRunner.h"

#include <QMainWindow>

#include <memory>
#include <string>
#include <vector>

class QMenu;
class QTimer;

namespace goyo::core {
class Performance;
class Input;
class Studio;
} // namespace goyo::core

namespace goyo::ui {

class AudioMixerPanel;
class BottomToolbar;
class SoakRunner;
class StatusBar;
class InputPanel;
class MonitorPanel;
class TopBar;
class TransitionPanel;

class MainWindow : public QMainWindow {
	Q_OBJECT

public:
	struct Options {
		QString projectPath; // 시작할 때 열 프로젝트 (없으면 빈 프로젝트)
		SoakOptions soak;    // 장시간 테스트 모드 (--soak)
	};

	explicit MainWindow(const Options &options, QWidget *parent = nullptr);
	~MainWindow() override;

	// 시험용 (--record-for): 녹화를 seconds초 한 뒤 멈추고 앱을 종료한다
	void startRecordingForTest(int seconds);

protected:
	void closeEvent(QCloseEvent *event) override;

private:
	void onSwitcherChanged();

	// ---- 입력 ----
	void addInput(int kind);
	// 파일로 입력 만들기 (영상·음악 → 미디어, 그림 → 이미지, .goyo → 프로젝트 열기). 만든 입력 목록
	std::vector<core::Input *> addFiles(const QStringList &paths);
	void showAddMenu(const QPoint &globalPos);
	void editInput(core::Input *input);
	void removeInput(core::Input *input);
	void renameInput(core::Input *input);

	// ---- 녹화·송출 (D-025) ----
	void toggleRecording();
	void toggleStreaming();
	void editRecordSettings();
	void fillStreamMenu(QMenu *menu);
	void refreshOutputs();

	// ---- 프로젝트 파일 ----
	void newProject();
	void openProject();
	bool openProjectFile(const QString &path);
	bool saveProject();
	bool saveProjectAs();
	bool writeProject(const QString &path);
	// 저장하지 않은 변경이 있으면 물어본다. 계속해도 되면 true
	bool maybeSave();
	void setModified(bool modified);
	void updateTitle();
	void addRecent(const QString &path);

	// 소멸자에서 화면 위젯을 먼저 지운 뒤 해제한다 (libobs 객체 해제 순서)
	std::unique_ptr<core::Studio> studio_;

	TopBar *topBar_ = nullptr;
	MonitorPanel *preview_ = nullptr;
	MonitorPanel *program_ = nullptr;
	TransitionPanel *transitions_ = nullptr;
	InputPanel *inputs_ = nullptr;
	AudioMixerPanel *mixer_ = nullptr;
	BottomToolbar *toolbar_ = nullptr;
	StatusBar *statusBar_ = nullptr;
	SoakRunner *soak_ = nullptr;
	std::unique_ptr<core::Performance> perf_; // studio_의 출력을 읽으므로 먼저 해제
	QTimer *meterTimer_ = nullptr;
	QTimer *outputsTimer_ = nullptr;
	int lastRecordState_ = 0;

	QString projectPath_;
	bool modified_ = false;
	bool loading_ = false;
};

} // namespace goyo::ui
