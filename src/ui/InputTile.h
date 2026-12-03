// SPDX-License-Identifier: GPL-2.0-or-later
// 입력 썸네일 한 칸 (docs/design.png 왼쪽 아래).
// 헤더: 종류 아이콘 + 번호 + 이름 + PGM/PVW 뱃지 + 닫기, 본문: 실시간 썸네일,
// 하단: 오버레이 1~4, AUTO, 음소거, 미니 미터, 설정.
#pragma once

#include "core/AudioMeter.h"

#include <QFrame>
#include <QString>

#include <array>

class QLabel;
class QPushButton;
class QToolButton;

namespace goyo::core {
class Input;
class Studio;
} // namespace goyo::core

namespace goyo::ui {

class DisplayWidget;
class LevelMeter;

// 입력 종류별 아이콘 이름 (resources/icons)
QString kindIconName(int kind);

class InputTile : public QFrame {
	Q_OBJECT

public:
	InputTile(core::Studio &studio, core::Input *input, QWidget *parent = nullptr);
	~InputTile() override;

	core::Input *input() const { return input_; }
	// 이름·PGM/PVW·오버레이·음소거 상태를 다시 읽어 표시
	void refresh();
	// 미터 갱신 (메인 스레드 타이머)
	void tick();

signals:
	void settingsRequested(core::Input *input);
	void removeRequested(core::Input *input);
	void renameRequested(core::Input *input);

protected:
	bool eventFilter(QObject *watched, QEvent *event) override;
	void mousePressEvent(QMouseEvent *event) override;
	void mouseDoubleClickEvent(QMouseEvent *event) override;
	void contextMenuEvent(QContextMenuEvent *event) override;

private:
	void select();
	void showMenu(const QPoint &globalPos);

	core::Studio &studio_;
	core::Input *input_;
	core::AudioMeter meter_;

	QLabel *kindIcon_ = nullptr;
	QLabel *title_ = nullptr;
	QLabel *badge_ = nullptr;
	DisplayWidget *display_ = nullptr;
	std::array<QPushButton *, 4> overlays_{};
	QPushButton *auto_ = nullptr;
	QToolButton *mute_ = nullptr;
	LevelMeter *level_ = nullptr;
};

} // namespace goyo::ui
