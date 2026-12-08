// SPDX-License-Identifier: GPL-2.0-or-later
// 입력 썸네일 한 칸 (vMix 입력 창 방식).
// 제목 줄: 번호 + 이름(누르면 설정). 프로그램이면 초록, 프리뷰면 주황, 나머지는 회색 (vMix와 같음)
// 본문: 실시간 썸네일 (누르면 프리뷰, 끌면 순서 변경·모니터·색 탭으로 보내기, 두 번 누르면 설정)
//       + 오른쪽 세로 오디오 미터
// 미디어 위치 막대 (누르면 그 위치로 이동)
// 1줄: 오버레이 1~4, GO, Cut, Loop / 2줄: 오버레이 5~8, Audio, 설정(분류 색으로 칠해짐) (vMix 29, D-067)
// 이름 줄을 오른쪽 클릭하면 좁은 세로 칸으로 접힌다
#pragma once

#include "core/AudioMeter.h"
#include "core/Input.h"

#include <QFrame>
#include <QPoint>
#include <QString>

#include <array>
#include <vector>

class QComboBox;
class QLabel;
class QPushButton;
class QToolButton;

namespace goyo::core {
class Studio;
} // namespace goyo::core

namespace goyo::ui {

class DisplayWidget;
class LevelMeter;
class MediaBar;

// 입력 종류별 아이콘 이름 (resources/icons)
QString kindIconName(int kind);

// vMix식 분류 색: 화면 색, 이름, 스타일 시트용 키 (None은 회색 "전체")
QColor colorTagColor(const core::Studio &studio, core::Input::ColorTag tag);
QString colorTagLabel(core::Input::ColorTag tag);
// 분류 이름: 사용자가 붙인 이름, 없으면 색 이름
QString categoryName(const core::Studio &studio, core::Input::ColorTag tag);

// 입력 타일을 끌 때 쓰는 MIME 형식 (내용: 입력 번호)
inline constexpr const char *kInputMimeType = "application/x-goyo-input";

class InputTile : public QFrame {
	Q_OBJECT

public:
	InputTile(core::Studio &studio, core::Input *input, QWidget *parent = nullptr);
	~InputTile() override;

	core::Input *input() const { return input_; }
	// 이름·PGM/PVW·오버레이·음소거·반복 상태를 다시 읽어 표시
	void refresh();
	// 미터·미디어 위치 갱신 (메인 스레드 타이머)
	void tick();
	// Mix 입력: 썸네일 오른쪽 조작 칸의 폭 (없으면 0, D-083)
	int sideWidth() const;
	// 끌어다 놓기 대상 표시
	void setDropHighlight(bool on);

signals:
	void settingsRequested(core::Input *input);
	void changeRequested(core::Input *input); // 종류별 설정 창 (제목 편집 · 슬라이드쇼 · 주소)
	void removeRequested(core::Input *input);
	void renameRequested(core::Input *input);
	// PowerPoint 발표 파일을 다시 읽어 슬라이드를 새로 만든다
	void reloadSlidesRequested(core::Input *input);
	void collapseChanged(); // 타일 폭이 바뀌었으니 다시 놓기

protected:
	bool eventFilter(QObject *watched, QEvent *event) override;
	void moveEvent(QMoveEvent *event) override;
	void resizeEvent(QResizeEvent *event) override;
	void contextMenuEvent(QContextMenuEvent *event) override;
	void paintEvent(QPaintEvent *event) override;
	void mousePressEvent(QMouseEvent *event) override;

private:
	void select();
	void toggleCollapsed();
	void applyCollapsed();
	void showMenu(const QPoint &globalPos);
	void startDrag();
	void buildMix();
	void refreshMix();
	void chooseMixSource(bool output, core::Input *source);
	std::vector<core::Input *> mixSources() const;

	core::Studio &studio_;
	core::Input *input_;
	core::AudioMeter meter_;

	QWidget *side_ = nullptr; // Mix: Preview · Output · Cut · Fade
	QLabel *mixPreviewHead_ = nullptr, *mixOutputHead_ = nullptr;
	QComboBox *mixPreview_ = nullptr, *mixOutput_ = nullptr;
	QPushButton *mixCut_ = nullptr;
	QToolButton *mixFade_ = nullptr;
	QWidget *header_ = nullptr;
	QWidget *body_ = nullptr;
	QWidget *row1_ = nullptr;
	QWidget *row2_ = nullptr;
	QLabel *number_ = nullptr;
	QLabel *title_ = nullptr;
	DisplayWidget *display_ = nullptr;
	MediaBar *mediaBar_ = nullptr;
	QPushButton *go_ = nullptr;
	QPushButton *cut_ = nullptr;
	QPushButton *loop_ = nullptr;
	// PowerPoint · 사진 입력: Loop 자리에 ◀ 3/20 ▶ (D-061)
	QPushButton *slidePrev_ = nullptr;
	QPushButton *slideNext_ = nullptr;
	QLabel *slidePos_ = nullptr;
	std::array<QPushButton *, 8> overlays_{};
	QPushButton *audio_ = nullptr;
	QToolButton *gear_ = nullptr;
	LevelMeter *level_ = nullptr;

	QPoint pressPos_;
	bool pressed_ = false;
};

} // namespace goyo::ui
