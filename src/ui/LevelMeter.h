// SPDX-License-Identifier: GPL-2.0-or-later
// L/R 레벨 미터 (초록 → 노랑 → 빨강).
// 가로: 세그먼트 막대. 세로(믹서·입력 타일, vMix식): 얇은 연속 막대 + 피크 유지 선
#pragma once

#include <QWidget>

namespace goyo::ui {

class LevelMeter : public QWidget {
	Q_OBJECT

public:
	explicit LevelMeter(QWidget *parent = nullptr);
	explicit LevelMeter(Qt::Orientation orientation, QWidget *parent = nullptr);

	// 새 피크(dBFS). 빠르게 올라가고 천천히 내려온다
	void setLevels(float leftDb, float rightDb);
	void reset();

	QSize sizeHint() const override { return orientation_ == Qt::Horizontal ? QSize(130, 18) : QSize(8, 80); }

protected:
	void paintEvent(QPaintEvent *event) override;

private:
	static float decay(float shown, float incoming);

	Qt::Orientation orientation_ = Qt::Horizontal;
	float left_ = -100.0f;
	float right_ = -100.0f;
	// 피크 유지 (세로 모드): 잠시 머문 뒤 내려온다
	float peakLeft_ = -100.0f;
	float peakRight_ = -100.0f;
	int holdLeft_ = 0;
	int holdRight_ = 0;
};

} // namespace goyo::ui
