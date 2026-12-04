// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/LevelMeter.h"

#include <QPainter>

#include <algorithm>

namespace goyo::ui {

namespace {

constexpr float kMinDb = -60.0f;
constexpr int kSegments = 22;
constexpr float kDecayPerTick = 1.5f; // 약 30Hz 갱신 기준 dB 감소량
constexpr int kPeakHoldTicks = 30;     // 피크 선이 머무는 시간 (약 1초)
constexpr float kPeakDecayPerTick = 0.8f;

// 피크 유지: 새 값이 더 크면 올리고, 머문 시간이 지나면 천천히 내린다
void holdPeak(float &peak, int &hold, float level)
{
	if (level >= peak) {
		peak = level;
		hold = kPeakHoldTicks;
	} else if (hold > 0) {
		--hold;
	} else {
		peak = std::max(level, peak - kPeakDecayPerTick);
	}
}

// dB → 0~1 (kMinDb ~ 0 dB 선형)
double dbRatio(float db)
{
	return std::clamp(double(db - kMinDb) / double(-kMinDb), 0.0, 1.0);
}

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
	const float pl = peakLeft_, pr = peakRight_;
	holdPeak(peakLeft_, holdLeft_, l);
	holdPeak(peakRight_, holdRight_, r);
	if (l != left_ || r != right_ || pl != peakLeft_ || pr != peakRight_) {
		left_ = l;
		right_ = r;
		update();
	}
}

void LevelMeter::reset()
{
	left_ = right_ = -100.0f;
	peakLeft_ = peakRight_ = -100.0f;
	holdLeft_ = holdRight_ = 0;
	update();
}

void LevelMeter::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.setRenderHint(QPainter::Antialiasing, false);

	if (orientation_ == Qt::Vertical) {
		// 세로 (vMix식): 검은 홈 안에 아래에서 위로 차오르는 연속 막대 두 줄 (왼쪽 L, 오른쪽 R)
		p.fillRect(rect(), QColor(0x05, 0x05, 0x06));
		const int inner = height() - 2;
		const double colW = (width() - 3) / 2.0;
		auto drawCol = [&](double x, float db, float peak) {
			const double h = inner * dbRatio(db);
			if (h >= 1.0) {
				QLinearGradient g(0, height() - 1, 0, 1);
				g.setColorAt(0.0, QColor(0x2a, 0xb8, 0x3c));
				g.setColorAt(dbRatio(-20.0f), QColor(0x3d, 0xd1, 0x4a));
				g.setColorAt(dbRatio(-12.0f), QColor(0xe6, 0xd2, 0x2e));
				g.setColorAt(dbRatio(-6.0f), QColor(0xf5, 0x9e, 0x0b));
				g.setColorAt(dbRatio(-3.0f), QColor(0xe5, 0x39, 0x35));
				g.setColorAt(1.0, QColor(0xe5, 0x39, 0x35));
				p.fillRect(QRectF(x, height() - 1 - h, colW, h), g);
			}
			if (peak > kMinDb) {
				const double y = height() - 1 - inner * dbRatio(peak);
				p.fillRect(QRectF(x, std::max(1.0, y - 1.0), colW, 1.0),
					   peak >= -6.0f ? QColor(0xff, 0x6a, 0x5e) : QColor(0xd8, 0xf0, 0xd8));
			}
		};
		drawCol(1.0, left_, peakLeft_);
		drawCol(2.0 + colW, right_, peakRight_);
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
