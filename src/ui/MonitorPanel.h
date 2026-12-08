// SPDX-License-Identifier: GPL-2.0-or-later
// PREVIEW / PROGRAM 모니터 패널 (vMix 배치, D-033): 얇은 색 제목 줄 + 실시간 화면 +
// 하단 바(재생/일시정지, 처음부터, 위치 막대, 타임코드, L/R 미터, 소리, 볼륨, 외부 모니터)
#pragma once

#include "core/AudioMeter.h"

#include <QFrame>
#include <QStringList>

class QLabel;
class QSlider;
class QToolButton;

namespace goyo::core {
class Input;
class Studio;
}

namespace goyo::ui {

class DisplayWidget;
class LevelMeter;
class PositionSlider;

class MonitorPanel : public QFrame {
	Q_OBJECT

public:
	enum class Kind { Preview, Program };

	MonitorPanel(core::Studio &studio, Kind kind, QWidget *parent = nullptr);
	// 볼륨·음소거 표시 갱신 (믹서 등 다른 곳에서 바뀌었을 때)
	void refreshAudio();

	void setInput(core::Input *input);
	core::Input *input() const { return input_; }
	// 입력 번호·이름이 바뀌었을 때 헤더 제목 다시 쓰기
	void refreshTitle() { updateTitle(); }
	// 메인 스레드 타이머에서 호출 (미터, 타임코드 갱신)
	void tick();
	// 출력 제목 줄의 경고 (Settings > Alerts). 빈 글자 = 없음
	void setAlert(const QString &text);

signals:
	// 입력 타일을 이 모니터에 끌어다 놓음 (입력 번호)
	void inputDropped(int number);
	// 파일을 이 모니터에 끌어다 놓음
	void filesDropped(const QStringList &paths);
	// 외부 모니터 출력 버튼 (메뉴를 띄울 위치)
	void projectorRequested(const QPoint &globalPos);
	void clicked(); // 화면을 누름 (Settings > Options > Activate QuickPlay by clicking Preview Window)
	// 웹 브라우저 입력의 오른쪽 메뉴 "속성…"
	void settingsRequested(core::Input *input);
	void changeRequested(core::Input *input); // 종류별 설정 창 (제목 편집 · 슬라이드쇼 · 주소)

protected:
	void dragEnterEvent(QDragEnterEvent *event) override;
	void dragLeaveEvent(QDragLeaveEvent *event) override;
	void dropEvent(QDropEvent *event) override;
	bool eventFilter(QObject *watched, QEvent *event) override;

private:
	void setDropActive(bool on);
	void updateTitle();
	void updateTransport();
	void seekToSlider();
	// 웹 브라우저 입력 조작 (vMix: 프리뷰·프로그램 화면에서 직접 클릭, D-051)
	bool handleInteraction(QEvent *event);
	void showBrowserMenu(const QPoint &globalPos);
	void setKeyboard(bool on);

	core::Studio &studio_;
	Kind kind_;
	core::Input *input_ = nullptr;
	core::AudioMeter meter_;

	QLabel *number_ = nullptr;
	QLabel *title_ = nullptr;
	QLabel *alert_ = nullptr;
	DisplayWidget *display_ = nullptr;
	QToolButton *playPause_ = nullptr;
	QToolButton *restart_ = nullptr;
	QToolButton *previous_ = nullptr; // 슬라이드쇼 입력만
	QToolButton *next_ = nullptr;
	PositionSlider *position_ = nullptr; // 미디어·슬라이드 위치 (누르거나 끌어서 이동)
	int transportLook_ = -1;
	QLabel *timecode_ = nullptr;
	LevelMeter *levels_ = nullptr;
	QToolButton *mute_ = nullptr;
	QSlider *volume_ = nullptr;
};

} // namespace goyo::ui
