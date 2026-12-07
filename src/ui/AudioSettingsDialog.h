// SPDX-License-Identifier: GPL-2.0-or-later
// 입력 오디오 설정 창 (vMix "Audio Settings", D-055). 믹서 스트립의 톱니 단추로 연다.
// 왼쪽 탭(일반 · EQ · 컴프레서 · 노이즈 게이트 · 채널 믹서 · 버스 믹서) | 처리 전/후 L·R 미터 | 탭 내용
// 아래 줄: 입력 헤드폰 볼륨 · 믹서에 보이기 · 솔로 PFL · 닫기
// 창을 연 채로 믹서를 만질 수 있게 모달이 아니다. 바꾸는 즉시 적용된다.
#pragma once

#include "core/InputAudio.h"

#include <QDialog>

#include <functional>

class QCheckBox;
class QComboBox;
class QLabel;
class QListWidget;
class QPushButton;
class QSlider;
class QSpinBox;
class QStackedWidget;
class QToolButton;

namespace goyo::core {
class Input;
class Studio;
} // namespace goyo::core

namespace goyo::ui {

class LevelMeter;

class AudioSettingsDialog : public QDialog {
	Q_OBJECT

public:
	AudioSettingsDialog(core::Studio &studio, core::Input *input, QWidget *parent = nullptr);
	~AudioSettingsDialog() override;

	core::Input *input() const { return input_; }
	// 다른 곳(믹서 등)에서 바뀐 값을 다시 보여 준다
	void refresh();
	// 탭 고르기 (0 일반, 1 EQ, 2 컴프레서, 3 노이즈 게이트, 4 채널 믹서, 5 버스 믹서)
	void showTab(int index);

private:
	QWidget *buildGeneral();
	QWidget *buildEq();
	QWidget *buildCompressor();
	QWidget *buildGate();
	QWidget *buildChannelMixer();
	QWidget *buildBusMixer();
	QWidget *meterColumn(const QString &title, const char *kind, LevelMeter *&meter, QLabel *&left, QLabel *&right);
	// 바꾼 값 하나를 적용
	void edit(const std::function<void(core::AudioOptions &)> &change);
	void tick();
	void updateGainLabel();

	core::Studio &studio_;
	core::Input *input_;
	bool refreshing_ = false;

	QListWidget *tabs_ = nullptr;
	QStackedWidget *pages_ = nullptr;

	// 처리 전 / 처리 후 미터와 숫자 (숫자는 0.3초 동안의 최대값)
	LevelMeter *preMeter_ = nullptr;
	LevelMeter *postMeter_ = nullptr;
	QLabel *preL_ = nullptr, *preR_ = nullptr, *postL_ = nullptr, *postR_ = nullptr;
	float hold_[4] = {-100.0f, -100.0f, -100.0f, -100.0f};
	int holdTicks_ = 0;

	// 일반
	QLabel *format_ = nullptr;
	QComboBox *channel_ = nullptr;
	QLabel *channelHint_ = nullptr;
	QSlider *gain_ = nullptr;
	QLabel *gainValue_ = nullptr;
	QCheckBox *autoGain_ = nullptr;
	QLabel *autoGainValue_ = nullptr;
	QSlider *delay_ = nullptr;
	QSpinBox *delayBox_ = nullptr;

	// EQ · 컴프레서 · 노이즈 게이트
	QCheckBox *eqOn_ = nullptr, *compOn_ = nullptr, *gateOn_ = nullptr;
	QSlider *eq_[10] = {};
	QLabel *eqValue_[10] = {};
	QSlider *ratio_ = nullptr, *compThreshold_ = nullptr, *gateThreshold_ = nullptr;
	QLabel *ratioValue_ = nullptr, *compThresholdValue_ = nullptr, *gateThresholdValue_ = nullptr;
	QLabel *compNow_ = nullptr, *gateNow_ = nullptr;

	// 채널 믹서
	QLabel *chTag_[2] = {};
	QSlider *chFader_[2] = {};
	LevelMeter *chMeter_[2] = {};
	QLabel *chValue_[2] = {};

	// 버스 믹서
	QSlider *busFader_[3] = {};
	QLabel *busValue_[3] = {};
	QPushButton *busOn_[3] = {};

	// 아래 줄
	QToolButton *hpButton_ = nullptr;
	QSlider *hpSlider_ = nullptr;
	QLabel *hpValue_ = nullptr;
	QCheckBox *visible_ = nullptr;
	QCheckBox *pfl_ = nullptr;
};

} // namespace goyo::ui
