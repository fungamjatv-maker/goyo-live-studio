// SPDX-License-Identifier: GPL-2.0-or-later
// 입력 영역 (vMix 입력 목록 방식): 모든 입력이 번호 순으로 놓인다.
// 왼쪽 위 색 탭 (vMix Categories): 회색 = 전체, 빨강·초록·주황·보라·청록·파랑 = 그 색으로 분류한 입력만,
// 돋보기 = 이름 검색. 색 탭을 오른쪽 클릭하면 분류마다 이름을 붙이는 창이 열리고, 이름은 탭 위에 보인다. 타일을 색 탭 위에 끌어다 놓으면 그 색으로 분류된다 (회색에 놓으면 분류 해제).
// 빈 곳을 두 번 누르거나 오른쪽 클릭하면 입력 추가 메뉴, Finder에서 파일을 끌어다 놓으면 입력 생성.
#pragma once

#include "core/Input.h"

#include <QStringList>
#include <QWidget>

#include <array>
#include <map>

class QButtonGroup;
class QFrame;
class QLabel;
class QMimeData;
class QScrollArea;
class QToolButton;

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
	// vMix "Input Categories" 창 (색 탭 오른쪽 클릭, 메뉴 입력 › 입력 분류 이름). tab: 처음 입력할 분류
	void editCategories(int tab);
	// 지금 고른 탭에 보이는 입력인지 (오디오 믹서도 같은 분류만 보일 때)
	bool matchesFilter(const core::Input *input) const;

	// 타일 rows줄이 딱 들어가는 패널 높이 (vMix: 아래 영역 높이 = 입력 줄 수, D-044)
	int heightForRows(int rows) const;
	// 한 줄 늘 때 늘어나는 높이
	static int rowStep();
	// 믹서 높이 (보통 크기 타일 한 줄). 입력 크기를 바꿔도 그대로
	int mixerHeight() const;
	void applyPrefs()
	{
		refreshStates();
		resizeTiles();
	}

	// 떼어 낸 창에 있는지 (핀 버튼 표시)
	void setDetached(bool detached);
	bool isDetached() const { return detached_; }

	// 입력을 만들 수 있는 로컬 파일 목록 (끌어다 놓기 판단용)
	static QStringList droppableFiles(const QMimeData *mime);

signals:
	void filterChanged(); // 고른 탭 · 검색어가 바뀜
	void addRequested(const QPoint &globalPos);
	void filesDropped(const QStringList &paths);
	void settingsRequested(core::Input *input);
	void changeRequested(core::Input *input); // 종류별 설정 창 (제목 편집 · 슬라이드쇼 · 주소)
	void removeRequested(core::Input *input);
	void renameRequested(core::Input *input);
	void reloadSlidesRequested(core::Input *input);
	// 핀 버튼: true = 떼어 내기, false = 제자리로
	void detachRequested(bool detach);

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
	// 그 위치의 색 탭 번호 (0 = 회색 전체, 그다음 분류, 맨 끝 = 검색, 없으면 -1)
	int tabAt(const QPoint &panelPos) const;
	void setDropTarget(InputTile *tile, bool panel, int tab = -1);
	void selectTab(int tab);
	// 탭 글자(분류 이름)·도움말 갱신
	void refreshTabs();
	void colourLine();
	void askSearch();

	static constexpr int kSearchTab = core::Input::kColorTagCount;

	core::Studio &studio_;
	std::array<QToolButton *, kSearchTab + 1> tabs_{};
	QButtonGroup *tabGroup_ = nullptr;
	QLabel *filterLabel_ = nullptr; // 검색어 표시
	QFrame *line_ = nullptr;        // 선택한 분류 색 구분선
	int tab_ = 0;                    // 선택된 탭
	QString query_;                  // 검색어 (검색 탭일 때)
	int dropTab_ = -1;
	bool searchPending_ = false;
	QScrollArea *scroll_ = nullptr;
	QWidget *grid_ = nullptr;
	QToolButton *pin_ = nullptr;
	QWidget *bar_ = nullptr; // 색 탭 줄
	bool detached_ = false;
	QLabel *emptyHint_ = nullptr; // 입력이 없을 때 빈 곳에 보이는 안내
	std::map<core::Input *, InputTile *> tiles_;
	InputTile *dropTile_ = nullptr;
};

} // namespace goyo::ui
