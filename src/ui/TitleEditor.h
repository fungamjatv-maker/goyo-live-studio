// SPDX-License-Identifier: GPL-2.0-or-later
// 자막 템플릿 편집 창 (8단계, D-030). vMix 타이틀 편집기처럼:
// - 왼쪽: 템플릿 목록과 My Titles (바꾸면 같은 이름의 필드 글자는 그대로 옮김)
// - Edit Design: 지금 자막을 Title Designer로 고친다 (D-075)
// - 오른쪽 위: 실시간 미리보기 (이 입력을 그대로 그림), 아래: 필드 글자와 색
// - Presets: 글자 묶음을 저장하고 골라 쓴다, CSV (D-078)
// - Animation · Countdown: 나타나기 · 사라지기와 카운트다운 (D-077)
// - 고치는 대로 바로 입력에 반영 (프로그램·오버레이에 올라가 있으면 방송에도 바로 바뀜), 취소하면 원래대로
#pragma once

#include <obs.hpp>

#include <QDialog>
#include <QList>

#include <string>
#include <vector>

class QComboBox;
class QFormLayout;
class QListWidget;
class QPushButton;
class QTimer;

namespace goyo::core {
class Input;
class Studio;
} // namespace goyo::core

namespace goyo::ui {

class DisplayWidget;
class MotionEdit;

class TitleEditor : public QDialog {
	Q_OBJECT

public:
	TitleEditor(core::Studio &studio, core::Input *input, QWidget *parent = nullptr);
	~TitleEditor() override;

	void accept() override;
	void reject() override;

private:
	void addChoice(const QString &text, obs_data_t *settings);
	void selectChoice(int row);
	void editDesign();
	void buildFields();
	void apply();
	QWidget *buildAnimation();
	QWidget *buildCountdown();
	void countdownSettings();
	QWidget *buildPresets();
	void refreshPresets(int select);
	void recallPreset(int row);
	void importPresets();
	void exportPresets();
	void showField(const std::string &key); // working_의 글자를 칸에
	void syncCountdown(); // 카운트다운이 바꾼 글자를 칸에 맞춘다
	void pickColor(const char *key, QPushButton *button);
	void refreshSwatch(QPushButton *button, uint32_t abgr);

	core::Studio &studio_;
	core::Input *input_;
	OBSDataAutoRelease original_; // 취소용
	OBSDataAutoRelease working_;  // 편집 중인 설정
	QListWidget *list_ = nullptr;
	DisplayWidget *preview_ = nullptr;
	QFormLayout *fieldsForm_ = nullptr;
	QList<QWidget *> fieldEdits_;
	QWidget *colorsBox_ = nullptr;
	std::vector<OBSData> choices_; // 목록 순서
	QPushButton *accent_ = nullptr;
	QPushButton *bar_ = nullptr;
	QPushButton *accentText_ = nullptr;
	QPushButton *barText_ = nullptr;
	MotionEdit *in_ = nullptr, *out_ = nullptr;
	QTimer *showAgain_ = nullptr; // Out을 본 뒤 다시 보이게
	QWidget *countdownBox_ = nullptr;
	QComboBox *countdownKey_ = nullptr;
	QListWidget *presets_ = nullptr;
	QPushButton *presetRemove_ = nullptr, *presetUpdate_ = nullptr, *presetClear_ = nullptr, *presetExport_ = nullptr;
	bool building_ = false;
};

} // namespace goyo::ui
