// SPDX-License-Identifier: GPL-2.0-or-later
// 세그먼트 L/R 레벨 미터 (초록 → 노랑 → 빨강). 가로(믹서) 또는 세로(입력 타일, vMix식)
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
};

} // namespace goyo::ui
