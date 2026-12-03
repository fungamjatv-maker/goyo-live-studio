// SPDX-License-Identifier: GPL-2.0-or-later
// PREVIEW / PROGRAM 모니터 패널: 색상 헤더 + 실시간 화면 + 하단 바(재생, 타임코드, 미터, 볼륨)
#pragma once

#include "core/AudioMeter.h"

#include <QFrame>

class QLabel;
class QSlider;
class QToolButton;

namespace goyo::core {
class Input;
}

namespace goyo::ui {

class DisplayWidget;
class LevelMeter;

class MonitorPanel : public QFrame {
	Q_OBJECT

public:
	enum class Kind { Preview, Program };

	explicit MonitorPanel(Kind kind, QWidget *parent = nullptr);

	void setInput(core::Input *input);
	core::Input *input() const { return input_; }
	// 메인 스레드 타이머에서 호출 (미터, 타임코드 갱신)
	void tick();

private:
	void updateTitle();
	void updateTransport();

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
