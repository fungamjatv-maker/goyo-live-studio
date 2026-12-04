// SPDX-License-Identifier: GPL-2.0-or-later
// 하단 상태바 (design.png): ● 1080p30 | 렌더 2.1 ms | CPU 18% | GPU 24% | 드롭 0 | 녹화 여유 120 GB …… 메모리 | 운영체제.
// 값은 core::Performance가 1초마다 모은 PerfSample. 색 기준은 OBS 통계 창(OBSBasicStats)과 같다.
#pragma once

#include <QFrame>

class QLabel;

namespace goyo::core {
struct PerfSample;
}

namespace goyo::ui {

class StatusBar : public QFrame {
	Q_OBJECT

public:
	explicit StatusBar(QWidget *parent = nullptr);
	void update(const core::PerfSample &sample);

private:
	QLabel *dot_ = nullptr;
	QLabel *format_ = nullptr;
	QLabel *render_ = nullptr;
	QLabel *cpu_ = nullptr;
	QLabel *gpu_ = nullptr;
	QLabel *drops_ = nullptr;
	QLabel *disk_ = nullptr;
	QLabel *memory_ = nullptr;
	QLabel *platform_ = nullptr;
};

} // namespace goyo::ui
