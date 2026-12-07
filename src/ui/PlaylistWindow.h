// SPDX-License-Identifier: GPL-2.0-or-later
// vMix PlayList 창 (D-031, D-070): 왼쪽 Available Inputs, 오른쪽 Playlist, 가운데 > <.
// 항목을 두 번 누르면 시작 위치 · 길이 · 전환 · 보일 곳을 고친다.
// 창을 닫아도 플레이리스트는 계속 진행된다 (하단 PlayList 단추로도 시작·정지).
#pragma once

#include <QDialog>

class QCheckBox;
class QComboBox;
class QLabel;
class QListWidget;
class QProgressBar;
class QPushButton;
class QTableWidget;

namespace goyo::core {
class Studio;
} // namespace goyo::core

namespace goyo::ui {

class PlaylistWindow : public QDialog {
	Q_OBJECT

public:
	PlaylistWindow(core::Studio &studio, QWidget *parent = nullptr);

	// 항목·상태가 바뀐 뒤 (MainWindow가 부름)
	void refresh();
	// 진행 표시만 (타이머)
	void tickProgress();
	void editEntry(int row);

signals:
	// 편집으로 프로젝트가 바뀜
	void edited();

private:
	int selectedRow() const;
	void addSelected();

	core::Studio &studio_;
	QComboBox *lists_ = nullptr;
	QListWidget *available_ = nullptr;
	QTableWidget *table_ = nullptr;
	QLabel *status_ = nullptr;
	QProgressBar *progress_ = nullptr;
	QCheckBox *loop_ = nullptr, *fromSelected_ = nullptr, *clearOverlays_ = nullptr, *manual_ = nullptr;
	QPushButton *startStop_ = nullptr;
	bool building_ = false;
};

} // namespace goyo::ui
