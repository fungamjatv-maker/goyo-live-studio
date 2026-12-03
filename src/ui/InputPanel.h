// SPDX-License-Identifier: GPL-2.0-or-later
// 입력 영역: 필터 탭(전체·카메라·모바일·미디어·타이틀·즐겨찾기), 검색창, 입력 썸네일 격자(4열, 2줄 보임).
#pragma once

#include <QStringList>
#include <QWidget>

#include <map>

class QButtonGroup;
class QGridLayout;
class QLineEdit;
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
	enum class Filter { All, Camera, Mobile, Media, Title, Favorite };

	explicit InputPanel(core::Studio &studio, QWidget *parent = nullptr);

	// 입력 목록 변경: 새 입력은 타일을 만들고, 사라진 입력의 타일은 지운다
	void syncInputs();
	// 입력이 해제되기 직전 (화면·미터를 먼저 떼야 함)
	void dropInput(core::Input *input);
	// PGM/PVW·오버레이 표시 갱신
	void refreshStates();
	void tick();

	// 파일 목록에서 입력을 만들 수 있는 파일인지 (끌어다 놓기 판단용)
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
	bool matches(const core::Input *input) const;
	InputTile *tileAt(const QPoint &panelPos) const;
	void setDropTarget(InputTile *tile, bool panel);
	void relayout();
	void resizeTiles();

	core::Studio &studio_;
	QButtonGroup *filters_ = nullptr;
	QLineEdit *search_ = nullptr;
	QScrollArea *scroll_ = nullptr;
	QWidget *grid_ = nullptr;
	QGridLayout *gridLayout_ = nullptr;
	std::map<core::Input *, InputTile *> tiles_;
	QWidget *addTile_ = nullptr; // 격자 끝의 "입력 추가 / 파일 끌어다 놓기" 칸
	InputTile *dropTile_ = nullptr;
	Filter filter_ = Filter::All;
};

} // namespace goyo::ui
