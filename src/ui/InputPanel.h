// SPDX-License-Identifier: GPL-2.0-or-later
// 입력 영역 (vMix 입력 목록 방식): 분류 탭·검색 없이 모든 입력이 한 곳에 번호 순으로 놓인다.
// 빈 곳을 두 번 누르거나 오른쪽 클릭하면 입력 추가 메뉴, Finder에서 파일을 끌어다 놓으면 입력 생성.
#pragma once

#include <QStringList>
#include <QWidget>

#include <map>

class QGridLayout;
class QLabel;
class QMimeData;
class QScrollArea;

namespace goyo::core {
class Input;
class Studio;
} // namespace goyo::core

namespace goyo::ui {

class InputTile;

class InputPanel : public QWidget {
	Q_OBJECT

public:
	explicit InputPanel(core::Studio &studio, QWidget *parent = nullptr);

	// 입력 목록 변경: 새 입력은 타일을 만들고, 사라진 입력의 타일은 지운다
	void syncInputs();
	// 입력이 해제되기 직전 (화면·미터를 먼저 떼야 함)
	void dropInput(core::Input *input);
	// PGM/PVW·오버레이 표시 갱신
	void refreshStates();
	void tick();

	// 입력을 만들 수 있는 로컬 파일 목록 (끌어다 놓기 판단용)
	static QStringList droppableFiles(const QMimeData *mime);

signals:
	void addRequested(const QPoint &globalPos);
	void filesDropped(const QStringList &paths);
	void settingsRequested(core::Input *input);
	void removeRequested(core::Input *input);
	void renameRequested(core::Input *input);

protected:
	bool eventFilter(QObject *watched, QEvent *event) override;
	void dragEnterEvent(QDragEnterEvent *event) override;
	void dragMoveEvent(QDragMoveEvent *event) override;
	void dragLeaveEvent(QDragLeaveEvent *event) override;
	void dropEvent(QDropEvent *event) override;

private:
	void relayout();
	void resizeTiles();
	InputTile *tileAt(const QPoint &panelPos) const;
	void setDropTarget(InputTile *tile, bool panel);

	core::Studio &studio_;
	QScrollArea *scroll_ = nullptr;
	QWidget *grid_ = nullptr;
	QGridLayout *gridLayout_ = nullptr;
	QLabel *emptyHint_ = nullptr; // 입력이 없을 때 빈 곳에 보이는 안내
	std::map<core::Input *, InputTile *> tiles_;
	InputTile *dropTile_ = nullptr;
};

} // namespace goyo::ui
