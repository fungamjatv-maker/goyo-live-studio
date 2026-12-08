// SPDX-License-Identifier: GPL-2.0-or-later
// vMix 설정 창 공통 부품 (D-064): 검은 왼쪽 탭 + 흰 페이지, 이름 · 값 · 막대 · Reset 한 줄
// 모양은 Theme.cpp의 VTabs · light="true" 규칙
#pragma once

#include "core/Switcher.h"

#include <QColor>
#include <QImage>
#include <QPointF>
#include <QWidget>

#include <functional>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QHBoxLayout;
class QLabel;
class QListWidget;
class QMenu;
class QPushButton;
class QSlider;
class QStackedWidget;

namespace goyo::ui {

// 왼쪽 탭 목록 + 오른쪽 페이지
class TabPages : public QWidget {
	Q_OBJECT
public:
	explicit TabPages(QWidget *parent = nullptr);
	// light: 흰 페이지 (아니면 어두운 페이지). 돌려준 위젯에 레이아웃을 만든다
	QWidget *addPage(const QString &title, bool light = true);
	int current() const;
	void setCurrent(int index);
	void setPageVisible(int index, bool visible);
	// 왼쪽 목록 아래에 단추를 놓는 자리
	QWidget *leftFooter();

signals:
	void changed(int index);

private:
	QListWidget *list_;
	QStackedWidget *stack_;
	QWidget *footer_;
};

// 막대 한 줄: 막대 + 값 칸 (+ Reset)
class ValueRow : public QWidget {
	Q_OBJECT
public:
	ValueRow(double min, double max, double def, int decimals, bool reset, QWidget *parent = nullptr);
	double value() const;
	// 신호 없이 값만
	void setValue(double v);
	double defaultValue() const { return def_; }
	QSlider *slider() const { return slider_; }

signals:
	void edited(double value); // 사람이 바꿈

private:
	void change(double v, bool fromSlider);
	double min_, max_, def_;
	QSlider *slider_;
	QDoubleSpinBox *box_;
};

// 색 네모 (누르면 색 고르기)
class ColourButton : public QWidget {
	Q_OBJECT
public:
	explicit ColourButton(QWidget *parent = nullptr);
	void setColour(const QColor &c);
	QColor colour() const { return colour_; }

signals:
	void edited(const QColor &colour);

protected:
	void paintEvent(QPaintEvent *) override;
	void mousePressEvent(QMouseEvent *) override;

private:
	QColor colour_ = Qt::white;
};

// 색 바퀴 (Lift · Gamma · Gain): 가운데 = 색 없음
class ColourWheel : public QWidget {
	Q_OBJECT
public:
	explicit ColourWheel(QWidget *parent = nullptr);
	void setPoint(QPointF p); // -1 ~ 1
	QSize sizeHint() const override { return {130, 130}; }

signals:
	void edited(QPointF p);

protected:
	void paintEvent(QPaintEvent *) override;
	void mousePressEvent(QMouseEvent *) override;
	void mouseMoveEvent(QMouseEvent *) override;

private:
	void pick(QPointF pos);
	QPointF point_;
	QImage wheel_;
};

// 전환 효과 목록을 채운다 (값 = TransitionEffect 번호)
void fillEffects(QComboBox *combo, core::TransitionEffect current, bool stingers, bool cut);

// 전환 단추의 화살표 메뉴: 효과 목록과 시간. 바뀔 때마다 edited
void fillTransitionMenu(QMenu *menu, const core::Switcher::Slot &now, std::function<void(const core::Switcher::Slot &)> edited);

// 오른쪽에 맞춘 "이름:" 글자
QLabel *fieldLabel(const QString &text, QWidget *parent, const QColor &colour = {});

} // namespace goyo::ui
