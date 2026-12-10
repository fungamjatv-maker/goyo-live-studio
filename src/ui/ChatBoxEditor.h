// SPDX-License-Identifier: GPL-2.0-or-later
// 유튜브 채팅 오버레이 상자 편집기 (D-107). 입력 추가 창과 입력 설정 General이 함께 쓴다
#pragma once

#include <QMouseEvent>
#include <QPainter>
#include <QWidget>

#include <algorithm>
#include <cmath>
#include <functional>

namespace goyo::ui {

// 채팅 상자 위치 · 크기 편집 (PRISM처럼 화면 위에서 끌어 옮기고 모서리 · 가장자리로 크기 조절). 값은 화면 대비 %
class ChatBoxEditor : public QWidget {
public:
	explicit ChatBoxEditor(QWidget *parent) : QWidget(parent)
	{
		setMinimumSize(320, 180);
		setMouseTracking(true);
		setToolTip(QStringLiteral("Drag the chat box to move it, drag its edges or corners to resize"));
	}
	std::function<void(QRectF)> onChanged; // 놓았을 때 (x, y, w, h %)
	QRectF box() const { return box_; }
	void setBox(const QRectF &box)
	{
		box_ = box;
		update();
	}
	QSize sizeHint() const override { return {320, 180}; }
	bool hasHeightForWidth() const override { return true; }
	int heightForWidth(int w) const override { return w * 9 / 16; }

protected:
	QRectF screen() const
	{
		const double w = std::min<double>(width(), height() * 16.0 / 9.0);
		const double h = w * 9.0 / 16.0;
		return {(width() - w) / 2, (height() - h) / 2, w, h};
	}
	QRectF boxRect() const
	{
		const QRectF s = screen();
		return {s.x() + box_.x() / 100 * s.width(), s.y() + box_.y() / 100 * s.height(), box_.width() / 100 * s.width(),
			box_.height() / 100 * s.height()};
	}
	// 잡은 곳: 1 왼쪽 2 오른쪽 4 위 8 아래 (0이고 안쪽이면 옮기기)
	int edgesAt(const QPointF &p) const
	{
		const QRectF r = boxRect();
		constexpr double m = 7;
		if (!r.adjusted(-m, -m, m, m).contains(p))
			return -1;
		int e = 0;
		if (std::abs(p.x() - r.left()) < m)
			e |= 1;
		if (std::abs(p.x() - r.right()) < m)
			e |= 2;
		if (std::abs(p.y() - r.top()) < m)
			e |= 4;
		if (std::abs(p.y() - r.bottom()) < m)
			e |= 8;
		return e;
	}
	void paintEvent(QPaintEvent *) override
	{
		QPainter p(this);
		p.setRenderHint(QPainter::Antialiasing);
		const QRectF s = screen();
		p.fillRect(s, QColor(0x1c1e24));
		p.setPen(QColor(0x50545e));
		p.drawRect(s.adjusted(0.5, 0.5, -0.5, -0.5));
		const QRectF r = boxRect();
		p.fillRect(r, QColor(77, 171, 247, 70));
		p.setPen(QPen(QColor(0x4dabf7), 2));
		p.drawRect(r);
		// 상자 안 말풍선 모양 (아래부터 쌓임)
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(255, 255, 255, 150));
		const double lh = std::max(6.0, r.height() / 8);
		for (int i = 0; i < 4 && (i + 1) * lh * 1.4 < r.height(); ++i) {
			const QRectF line(r.left() + 6, r.bottom() - (i + 1) * lh * 1.4, (r.width() - 12) * (0.9 - 0.15 * (i % 3)), lh);
			p.drawRoundedRect(line, lh / 2, lh / 2);
		}
		p.setBrush(QColor(0x4dabf7));
		for (const QPointF &c : {r.topLeft(), r.topRight(), r.bottomLeft(), r.bottomRight()})
			p.drawRect(QRectF(c - QPointF(4, 4), QSizeF(8, 8)));
	}
	void mousePressEvent(QMouseEvent *e) override
	{
		grab_ = edgesAt(e->position());
		start_ = e->position();
		startBox_ = box_;
	}
	void mouseMoveEvent(QMouseEvent *e) override
	{
		if (!(e->buttons() & Qt::LeftButton) || grab_ < 0) {
			const int g = edgesAt(e->position());
			setCursor(g < 0                        ? Qt::ArrowCursor
				  : g == 0                    ? Qt::SizeAllCursor
				  : g == 5 || g == 10         ? Qt::SizeFDiagCursor
				  : g == 6 || g == 9          ? Qt::SizeBDiagCursor
				  : (g & 3)                   ? Qt::SizeHorCursor
							      : Qt::SizeVerCursor);
			return;
		}
		const QRectF s = screen();
		const double dx = (e->position().x() - start_.x()) / s.width() * 100;
		const double dy = (e->position().y() - start_.y()) / s.height() * 100;
		double l = startBox_.left(), t = startBox_.top(), r = startBox_.right(), b = startBox_.bottom();
		constexpr double kMin = 8;
		if (grab_ == 0) {
			const double w = r - l, h = b - t;
			l = std::clamp(l + dx, 0.0, 100 - w);
			t = std::clamp(t + dy, 0.0, 100 - h);
			r = l + w, b = t + h;
		} else {
			if (grab_ & 1)
				l = std::clamp(l + dx, 0.0, r - kMin);
			if (grab_ & 2)
				r = std::clamp(r + dx, l + kMin, 100.0);
			if (grab_ & 4)
				t = std::clamp(t + dy, 0.0, b - kMin);
			if (grab_ & 8)
				b = std::clamp(b + dy, t + kMin, 100.0);
		}
		box_ = QRectF(QPointF(std::round(l), std::round(t)), QPointF(std::round(r), std::round(b)));
		update();
	}
	void mouseReleaseEvent(QMouseEvent *) override
	{
		if (grab_ >= 0 && box_ != startBox_ && onChanged)
			onChanged(box_);
		grab_ = -1;
	}

private:
	QRectF box_{2, 35, 40, 60};
	QRectF startBox_;
	QPointF start_;
	int grab_ = -1;
};

} // namespace goyo::ui
