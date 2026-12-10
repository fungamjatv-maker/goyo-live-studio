// SPDX-License-Identifier: GPL-2.0-or-later
// 오디오 설정 창 (vMix "Audio Settings", D-055·D-072). 믹서의 입력·MASTER·버스 스트립의 톱니 단추로 연다.
// 왼쪽 탭(일반 · 플러그인 · EQ · 컴프레서 · 노이즈 게이트 · 채널 믹서 · 버스 믹서) | 처리 전/후 L·R 미터 | 탭 내용
// 아래 줄: 입력 헤드폰 볼륨 · 믹서에 보이기 · 솔로 PFL · 닫기
// 버스 창에는 입력에만 뜻이 있는 것(버스 믹서, 아래 줄의 헤드폰·보이기·PFL)이 없다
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
class PluginPage;
class SettingsMeter;

class AudioSettingsDialog : public QDialog {
	Q_OBJECT

public:
	AudioSettingsDialog(core::Studio &studio, core::Input *input, QWidget *parent = nullptr);
	// bus: 0 = MASTER, 1 = BUS A …
	AudioSettingsDialog(core::Studio &studio, int bus, QWidget *parent = nullptr);
	~AudioSettingsDialog() override;

	core::Input *input() const { return input_; } // 버스 창이면 없음
	int bus() const { return bus_; }              // 입력 창이면 -1
	// 다른 곳(믹서 등)에서 바뀐 값을 다시 보여 준다
	void refresh();
	// 탭 고르기 (0 일반, 1 플러그인, 2 EQ, 3 컴프레서, 4 노이즈 게이트, 5 채널 믹서, 6 버스 믹서)
	void showTab(int index);

private:
	void build(const QString &name);
	QWidget *buildFoot();
	const core::AudioOptions &options() const;
	QWidget *buildGeneral();
	QWidget *buildEq();
	QWidget *buildCompressor();
	QWidget *buildGate();
	QWidget *buildNoise();   // 노이즈 제거 (D-119)
	QWidget *buildDucking(); // 자동 덕킹 (D-119)
	QWidget *buildChannelMixer();
	QWidget *buildBusMixer();
	// 바꾼 값 하나를 적용
	void edit(const std::function<void(core::AudioOptions &)> &change);
	void tick();

	core::Studio &studio_;
	core::Input *input_ = nullptr;
	int bus_ = -1;
	bool refreshing_ = false;

	QListWidget *tabs_ = nullptr;
	QStackedWidget *pages_ = nullptr;
	PluginPage *plugins_ = nullptr;

	// 처리 전 / 처리 후 미터와 숫자 (숫자는 0.3초 동안의 최대값)
	SettingsMeter *meter_ = nullptr;
	QLabel *meterValue_[4] = {};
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
	// 노이즈 제거 · 자동 덕킹 (D-119, 입력만)
	QComboBox *denoise_ = nullptr;
	QSlider *denoiseLevel_ = nullptr;
	QLabel *denoiseLevelValue_ = nullptr, *denoiseHint_ = nullptr;
	QCheckBox *duckVoice_ = nullptr, *duckMusic_ = nullptr;
	QSlider *duckThreshold_ = nullptr, *duckAmount_ = nullptr;
	QLabel *duckThresholdValue_ = nullptr, *duckAmountValue_ = nullptr, *duckNow_ = nullptr;

	// 채널 믹서
	QLabel *chTag_[2] = {};
	QSlider *chFader_[2] = {};
	LevelMeter *chMeter_[2] = {};
	QLabel *chValue_[2] = {};

	// 버스 믹서
	QSlider *busFader_[core::AudioOptions::kBuses] = {};
	QLabel *busValue_[core::AudioOptions::kBuses] = {};
	QPushButton *busOn_[core::AudioOptions::kBuses] = {};

	// 아래 줄
	QToolButton *hpButton_ = nullptr;
	QSlider *hpSlider_ = nullptr;
	QLabel *hpValue_ = nullptr;
	QCheckBox *visible_ = nullptr;
	QCheckBox *pfl_ = nullptr;
};

} // namespace goyo::ui
