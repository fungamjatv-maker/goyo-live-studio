// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/LevelMeter.h"

#include <QPainter>

#include <algorithm>

namespace goyo::ui {

namespace {

constexpr float kMinDb = -60.0f;
constexpr int kSegments = 22;
constexpr float kDecayPerTick = 1.5f; // 약 30Hz 갱신 기준 dB 감소량

QColor segmentColor(float db, bool lit)
{
	QColor c;
	if (db >= -6.0f)
		c = QColor(0xe5, 0x39, 0x35);
	else if (db >= -12.0f)
		c = QColor(0xf5, 0x9e, 0x0b);
	else if (db >= -20.0f)
		c = QColor(0xe6, 0xd2, 0x2e);
	else
		c = QColor(0x3d, 0xd1, 0x4a);
	if (!lit)
		c = c.darker(420);
	return c;
}

} // namespace

LevelMeter::LevelMeter(QWidget *parent) : LevelMeter(Qt::Horizontal, parent) {}

LevelMeter::LevelMeter(Qt::Orientation orientation, QWidget *parent) : QWidget(parent), orientation_(orientation)
{
	if (orientation_ == Qt::Horizontal) {
		setMinimumWidth(80);
		setFixedHeight(18);
	} else {
		setFixedWidth(8);
		setMinimumHeight(30);
	}
}

float LevelMeter::decay(float shown, float incoming)
{
	return std::max(incoming, shown - kDecayPerTick);
}

void LevelMeter::setLevels(float leftDb, float rightDb)
{
	const float l = decay(left_, leftDb);
	const float r = decay(right_, rightDb);
	if (l != left_ || r != right_) {
		left_ = l;
		right_ = r;
		update();
	}
}

void LevelMeter::reset()
{
	left_ = right_ = -100.0f;
	update();
}

void LevelMeter::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.setRenderHint(QPainter::Antialiasing, false);

	if (orientation_ == Qt::Vertical) {
		// 세로: 아래에서 위로, 왼쪽 열 L / 오른쪽 열 R
		p.fillRect(rect(), QColor(0x0d0e12));
		const double colW = (width() - 1) / 2.0;
		const double segH = double(height()) / kSegments;
		auto drawCol = [&](double x, float db) {
			for (int i = 0; i < kSegments; ++i) {
				const float segDb = kMinDb + (-kMinDb) * float(i + 1) / kSegments;
				const bool lit = db >= segDb - (-kMinDb) / kSegments;
				const QRectF r(x, height() - (i + 1) * segH + 0.5, colW - 0.5, segH - 1.0);
				p.fillRect(r, segmentColor(segDb, lit));
			}
		};
		drawCol(0.0, left_);
		drawCol(colW + 1.0, right_);
		return;
	}

	const int rowH = 6;
	const int gap = 2;
	const int top = (height() - (rowH * 2 + gap)) / 2;
	const double segW = double(width()) / kSegments;

	auto drawRow = [&](int y, float db) {
		for (int i = 0; i < kSegments; ++i) {
			const float segDb = kMinDb + (-kMinDb) * float(i + 1) / kSegments;
			const bool lit = db >= segDb - (-kMinDb) / kSegments;
			const QRectF r(i * segW + 0.5, y, segW - 1.5, rowH);
			p.fillRect(r, segmentColor(segDb, lit));
		}
	};
	drawRow(top, left_);
	drawRow(top + rowH + gap, right_);
}

} // namespace goyo::ui
