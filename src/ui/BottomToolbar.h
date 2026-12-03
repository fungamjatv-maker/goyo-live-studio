// SPDX-License-Identifier: GPL-2.0-or-later
// 하단 툴바 (docs/design.png): 입력 추가 ▼, 녹화, 방송 송출 ▼, 외부 출력, 개별 녹화, 리플레이,
// 플레이리스트, 타이틀, 매크로. 3단계에서는 "입력 추가"만 동작하고 나머지는 이후 단계.
#pragma once

#include <QWidget>

#include <functional>

class QMenu;

namespace goyo::ui {

class BottomToolbar : public QWidget {
	Q_OBJECT

public:
	explicit BottomToolbar(QWidget *parent = nullptr);

	// 입력 추가 메뉴 항목 채우기 (툴바 버튼과 macOS 메뉴 막대가 같이 사용)
	static void fillAddInputMenu(QMenu *menu, QObject *context, const std::function<void(int)> &onAdd);

signals:
	// core::Input::Kind 값
	void addInputRequested(int kind);
};

} // namespace goyo::ui
