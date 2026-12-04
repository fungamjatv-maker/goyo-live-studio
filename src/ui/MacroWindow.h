// SPDX-License-Identifier: GPL-2.0-or-later
// 매크로 창 (10단계, D-032). 왼쪽 매크로 목록, 오른쪽 선택한 매크로의 이름·단축키·단계 편집.
// 고치는 대로 바로 core::Macros에 반영된다 (플레이리스트 창과 같은 방식). 비모달.
#pragma once

#include <QDialog>
#include <QString>

class QKeySequenceEdit;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QTableWidget;

namespace goyo::core {
class Studio;
} // namespace goyo::core

namespace goyo::ui {

class MacroWindow : public QDialog {
	Q_OBJECT

public:
	MacroWindow(core::Studio &studio, QWidget *parent = nullptr);

	// 목록·실행 상태·입력이 바뀐 뒤 (MainWindow가 부름)
	void refresh();
	// 이 매크로를 골라 보여 줌
	void selectMacro(int id);
	// 입력 목록·이름이 바뀐 뒤 (입력 칸 목록을 다시 만든다)
	void refreshInputs();

signals:
	// 편집으로 프로젝트가 바뀜
	void edited();

private:
	int selectedId() const;
	void rebuildList();
	void rebuildEditor();
	void rebuildSteps();
	// 선택한 매크로의 단계 구성 (밖에서 바뀌었는지 비교: 입력 삭제·프로젝트 열기)
	QString signature() const;
	void updateRunButton();
	void checkShortcut();

	core::Studio &studio_;
	QListWidget *list_ = nullptr;
	QLineEdit *name_ = nullptr;
	QKeySequenceEdit *shortcut_ = nullptr;
	QLabel *shortcutNote_ = nullptr;
	QTableWidget *steps_ = nullptr;
	QPushButton *run_ = nullptr;
	QWidget *editor_ = nullptr;
	int shownId_ = 0;
	QString shownSignature_;
	bool building_ = false;
};

} // namespace goyo::ui
