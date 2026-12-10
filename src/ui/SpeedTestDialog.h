// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// 인터넷 속도 측정 + 목적지별 권장 화질 (D-116)
// - 측정: core::SpeedTest (송출 중에는 송출과 회선을 나눠 쓰므로 막는다)
// - 방송 중 실제로 나간 속도(observedKbps)를 받으면 측정 없이 그 값으로 권장 (경고 막대 "다음 방송 화질 맞추기")

#include <QDialog>
#include <vector>

class QLabel;
class QProgressBar;
class QPushButton;
class QGridLayout;

namespace goyo::core {
class Outputs;
class SpeedTest;
} // namespace goyo::core

namespace goyo::ui {

class SpeedTestDialog : public QDialog {
	Q_OBJECT
public:
	// observedKbps > 0 이면 "이번 방송에서 실제로 보낸 속도"로 권장만 한다 (측정은 Test Again)
	SpeedTestDialog(core::Outputs &outputs, double observedKbps, QWidget *parent = nullptr);

	void startTest();

signals:
	void applied(); // 권장 화질을 적용함

private:
	void showResult(double kbps, int latencyMs, const QString &source);
	void fillTable();
	void apply();
	void refreshApply();

	core::Outputs &outputs_;
	core::SpeedTest *test_ = nullptr;
	QLabel *speed_ = nullptr;
	QLabel *detail_ = nullptr;
	QProgressBar *bar_ = nullptr;
	QGridLayout *table_ = nullptr;
	QWidget *tableBox_ = nullptr;
	QLabel *note_ = nullptr;
	QPushButton *again_ = nullptr;
	QPushButton *apply_ = nullptr;
	double kbps_ = 0;     // 보여 주는 속도
	double planKbps_ = 0; // 권장 계산에 넣는 올리기 속도
	int landscapeKbps_ = 0;
	int verticalKbps_ = 0;
};

} // namespace goyo::ui
