// SPDX-License-Identifier: GPL-2.0-or-later
// vMix Overlay Settings (D-065): 오버레이 1~8과 Stinger 1~8의 효과 · 시간 · 화면 속 화면 · 테두리
#pragma once

#include "core/Overlays.h"

#include <QDialog>

#include <array>

class QComboBox;
class QGroupBox;
class QSpinBox;

namespace goyo::core {
class Studio;
}

namespace goyo::ui {

class ColourButton;
class PlacementBox;
class ValueRow;

class OverlaySettingsDialog : public QDialog {
	Q_OBJECT
public:
	OverlaySettingsDialog(core::Studio &studio, int channel, QWidget *parent = nullptr);
	void accept() override;

private:
	struct Stinger {
		core::Input *input = nullptr;
		int cutMs = 0;
	};
	void load(); // 고른 번호의 값을 화면에
	bool stinger() const;
	core::Overlays::Settings &current();

	core::Studio &studio_;
	std::array<core::Overlays::Settings, core::Overlays::kCount> overlays_; // OK를 누를 때 적용
	std::array<Stinger, core::transitions::kStingerCount> stingers_;
	bool loading_ = false;
	QComboBox *number_, *type_, *effect_, *stingerInput_;
	QSpinBox *effectMs_, *duration_, *cut_;
	ValueRow *alpha_;
	std::array<ValueRow *, 6> place_{};
	PlacementBox *box_;
	QGroupBox *pip_, *border_;
	ColourButton *colour_;
	ValueRow *thickness_, *radius_;
};

// 화면 속 화면의 자리를 보여 주고 끌어서 옮긴다 (Shift = 크기)
class PlacementBox : public QWidget {
	Q_OBJECT
public:
	explicit PlacementBox(QWidget *parent = nullptr);
	void setPlacement(const core::Placement &p);
signals:
	void edited(const core::Placement &p);

protected:
	void paintEvent(QPaintEvent *) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;

private:
	core::Placement place_, start_;
	QPointF from_;
};

} // namespace goyo::ui
