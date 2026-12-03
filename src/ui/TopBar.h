// SPDX-License-Identifier: GPL-2.0-or-later
// 상단 메뉴 바 골격: 로고, 프로젝트 선택, 파일 버튼, 리허설 토글, 작업 탭, 창 제어
// (2단계에서는 배치만. 기능은 이후 단계에서 연결)
#pragma once

#include <QWidget>

class QButtonGroup;

namespace goyo::ui {

class TopBar : public QWidget {
	Q_OBJECT

public:
	explicit TopBar(QWidget *parent = nullptr);

protected:
	void mouseDoubleClickEvent(QMouseEvent *event) override;
	void mousePressEvent(QMouseEvent *event) override;

private:
	QButtonGroup *tabs_ = nullptr;
};

} // namespace goyo::ui
