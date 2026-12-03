// SPDX-License-Identifier: GPL-2.0-or-later
// 가운데 전환 패널: QUICK PLAY, CUT, FADE▼, MERGE▼, WIPE▼, FTB, 전환 시간, 번호 1~8, T-bar
#pragma once

#include "core/Switcher.h"

#include <QWidget>

#include <array>

class QComboBox;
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

private:
	QToolButton *splitButton(const QString &text);

	core::Studio &studio_;
	QPushButton *quickPlay_ = nullptr;
	QPushButton *cut_ = nullptr;
	QToolButton *fade_ = nullptr;
	QToolButton *merge_ = nullptr;
	QToolButton *wipe_ = nullptr;
	QPushButton *ftb_ = nullptr;
	QComboBox *duration_ = nullptr;
	std::array<QPushButton *, 8> numbers_{};
	QSlider *tbar_ = nullptr;
	core::Switcher::Effect quickEffect_ = core::Switcher::Effect::Fade; // QUICK PLAY가 쓸 효과
};

} // namespace goyo::ui
