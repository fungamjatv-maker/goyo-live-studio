// SPDX-License-Identifier: GPL-2.0-or-later
// PREVIEW / PROGRAM 모니터 패널: 색상 헤더 + 실시간 화면 + 하단 바(재생, 타임코드, 미터, 볼륨)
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

signals:
	// 입력 타일을 이 모니터에 끌어다 놓음 (입력 번호)
	void inputDropped(int number);
	// 파일을 이 모니터에 끌어다 놓음
	void filesDropped(const QStringList &paths);
	// 외부 모니터 출력 버튼 (메뉴를 띄울 위치)
	void projectorRequested(const QPoint &globalPos);

protected:
	void dragEnterEvent(QDragEnterEvent *event) override;
	void dragLeaveEvent(QDragLeaveEvent *event) override;
	void dropEvent(QDropEvent *event) override;

private:
	void setDropActive(bool on);
	void updateTitle();
	void updateTransport();

	core::Studio &studio_;
	Kind kind_;
	core::Input *input_ = nullptr;
	core::AudioMeter meter_;

	QLabel *title_ = nullptr;
	DisplayWidget *display_ = nullptr;
	QToolButton *playPause_ = nullptr;
	QLabel *timecode_ = nullptr;
	LevelMeter *levels_ = nullptr;
	QToolButton *mute_ = nullptr;
	QSlider *volume_ = nullptr;
};

} // namespace goyo::ui
