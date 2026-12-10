// SPDX-License-Identifier: GPL-2.0-or-later
// 세로 화면 창 (9:16, D-113): 세로 화면 켜기 · 꾸밈 고르기 · 자리 · 채팅 · 목적지마다 가로/세로 고르기
// 왼쪽 = 휴대폰 모양 실시간 미리보기 (쇼츠 앱이 가리는 곳 표시), 오른쪽 = 설정
#pragma once

#include "core/VerticalCanvas.h"

#include <QWidget>

#include <array>

class QAbstractButton;
class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QVBoxLayout;

namespace goyo::core {
class Studio;
}

namespace goyo::ui {

class ColourButton;
class DisplayWidget;
class ValueRow;

class VerticalWindow : public QWidget {
	Q_OBJECT

public:
	VerticalWindow(core::Studio &studio, QWidget *parent = nullptr);

	// 1초마다 (MainWindow): 송출 상태 · 입력 목록
	void refresh();
	// 창 모습 + 미리보기 (시험용 그림, 다른 창에 가려도 됨)
	QImage snapshot();

signals:
	void changed();                 // 꾸밈이 바뀜 (프로젝트 저장 표시)
	void streamSettingsRequested(); // 송출 설정 창 열기
	void addShortsRequested();      // 송출 설정 창에서 빈 번호에 YouTube Shorts 목적지 새로
	void destinationsChanged();     // 목적지의 가로/세로를 바꿈

private:
	void load();      // core 값 → 화면
	void apply();     // 화면 → core
	void pickStyle(const QString &style);
	void fillInputs();
	void fillDestinations();
	void updateVisibility();

	core::Studio &studio_;
	bool loading_ = false;
	QPushButton *toggle_ = nullptr;
	QLabel *liveBadge_ = nullptr;
	DisplayWidget *display_ = nullptr;
	QCheckBox *guides_ = nullptr;
	std::array<QAbstractButton *, 4> tiles_{};
	ValueRow *zoom_ = nullptr, *offsetY_ = nullptr, *panX_ = nullptr, *split_ = nullptr, *dim_ = nullptr, *radius_ = nullptr;
	QWidget *zoomRow_ = nullptr, *offsetRow_ = nullptr, *panRow_ = nullptr, *splitRow_ = nullptr, *splitInRow_ = nullptr,
		*dimRow_ = nullptr, *cardRow_ = nullptr;
	QComboBox *splitInput_ = nullptr;
	ColourButton *accent_ = nullptr;
	QCheckBox *border_ = nullptr;
	QComboBox *chat_ = nullptr;
	ValueRow *chatY_ = nullptr, *chatH_ = nullptr, *chatScale_ = nullptr;
	QLabel *chatHint_ = nullptr;
	QVBoxLayout *destList_ = nullptr;
	// 쇼츠 클립 (D-117): 사용자가 켜고, 사용자가 눌러 저장
	void refreshClip();
	void saveClip();
	QPushButton *clipToggle_ = nullptr;
	QComboBox *clipLength_ = nullptr;
	QPushButton *clipSave_ = nullptr;
	QLabel *clipState_ = nullptr;
	int clipSavedSeen_ = 0;
	QString destKey_; // 마지막으로 그린 목적지 목록 (같으면 다시 만들지 않음)
	QString inputsKey_;
	core::VerticalLayout shown_; // 화면에 보이는 값 (프로젝트를 다시 열면 달라진다)
};

} // namespace goyo::ui
