// SPDX-License-Identifier: GPL-2.0-or-later
// 가운데 전환 패널: 현재 시간, QUICK PLAY, CUT, 전환 단추 4개(효과·시간을 고르는 ▾), FTB, 번호 1~8, T-bar, ON AIR 송출 시간 (D-053)
#pragma once

#include "core/Switcher.h"

#include <QWidget>

#include <array>

class QFrame;
class QLabel;
class QPushButton;
class QSlider;
class QToolButton;

namespace goyo::core {
class Studio;
}

namespace goyo::ui {

class TransitionPanel : public QWidget {
	Q_OBJECT

public:
	explicit TransitionPanel(core::Studio &studio, QWidget *parent = nullptr);

	// 스위처 상태가 바뀌면 호출 (버튼 강조, 활성 상태)
	void refresh();
	// Settings > Options의 Transition Display
	void applyPrefs();
	// 송출 상태 (MainWindow가 1초마다). startedNs = 가장 먼저 송출을 시작한 채널의 시작 시각 (os_gettime_ns)
	void setOnAir(bool live, int64_t startedNs);

private:
	QToolButton *splitButton(const QString &text);
	void showSlotMenu(int slot); // vMix 전환 단추의 ▾: 효과 목록 + 시간
signals:
	void edited(); // 전환 단추 설정이 바뀜

private:
	// 빨간 테두리 상자 + 둥근 이름표 + 큰 시간 (현재 시간, ON AIR 공통 모양)
	QFrame *clockBox(const QString &objectName, QLabel *&pill, QLabel *&time, int height);
	void tickClocks();

	core::Studio &studio_;
	QPushButton *quickPlay_ = nullptr;
	QPushButton *cut_ = nullptr;
	std::array<QToolButton *, core::Switcher::kSlotCount> slots_{};
	QPushButton *ftb_ = nullptr;
	std::array<QPushButton *, 8> numbers_{};
	QSlider *tbar_ = nullptr;
	QFrame *nowBox_ = nullptr;
	QWidget *overlayBox_ = nullptr;
	QLabel *nowTime_ = nullptr;
	QFrame *onAirBox_ = nullptr;
	QLabel *onAirPill_ = nullptr;
	QLabel *onAirTime_ = nullptr;
	bool onAir_ = false;
	int64_t onAirSinceNs_ = 0;
};

} // namespace goyo::ui
