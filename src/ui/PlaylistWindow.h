// SPDX-License-Identifier: GPL-2.0-or-later
// 플레이리스트 창 (9단계, D-031). vMix Playlist 창처럼 항목 목록을 편집하고 시작·정지·이전·다음을 한다.
// 창을 닫아도 플레이리스트는 계속 진행된다 (하단 툴바 플레이리스트 버튼으로도 시작·정지).
#pragma once

#include <QDialog>
#include <QList>

class QCheckBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QTableWidget;

namespace goyo::core {
class Input;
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

signals:
	// 편집으로 프로젝트가 바뀜
	void edited();

private:
	void rebuildTable();
	void updateHighlight();
	int selectedRow() const;
	void showAddMenu();

	core::Studio &studio_;
	QTableWidget *table_ = nullptr;
	QLabel *status_ = nullptr;
	QProgressBar *progress_ = nullptr;
	QCheckBox *loop_ = nullptr;
	QPushButton *startStop_ = nullptr;
	QPushButton *add_ = nullptr;
	QList<const core::Input *> shownInputs_; // 표가 그리는 항목의 입력 (구조가 바뀌었는지 비교)
	bool building_ = false;
};

} // namespace goyo::ui
