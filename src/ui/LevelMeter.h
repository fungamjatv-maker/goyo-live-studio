// SPDX-License-Identifier: GPL-2.0-or-later
// 가로 세그먼트 L/R 레벨 미터 (초록 → 노랑 → 빨강)
#pragma once

#include <QWidget>

namespace goyo::ui {

class LevelMeter : public QWidget {
	Q_OBJECT

public:
	explicit LevelMeter(QWidget *parent = nullptr);

	// 새 피크(dBFS). 빠르게 올라가고 천천히 내려온다
	void setLevels(float leftDb, float rightDb);
	void reset();

	QSize sizeHint() const override { return {130, 18}; }

protected:
	void paintEvent(QPaintEvent *event) override;

private:
	static float decay(float shown, float incoming);

	float left_ = -100.0f;
	float right_ = -100.0f;
};

} // namespace goyo::ui
