// SPDX-License-Identifier: GPL-2.0-or-later
// 앱 설정 (vMix Settings 창, D-068). 이 컴퓨터에 저장되고 프로젝트 파일과는 따로다.
// 전환 · 녹화 · 외부 출력처럼 프로젝트에 저장하는 값은 여기 없다
#pragma once

#include <QColor>
#include <QString>
#include <QVariant>

namespace goyo::ui::prefs {

struct Flag {
	const char *key;
	const char *label;
	bool def;
};

// Options
inline constexpr Flag kStartMaximised{"options/startMaximised", "Start Maximised", false};
inline constexpr Flag kStartFullscreen{"options/startFullscreen", "Start Fullscreen display", false};
inline constexpr Flag kStartExternal{"options/startExternal", "Start External Output", false};
inline constexpr Flag kRememberWindow{"options/rememberWindow", "Remember Window Position", true};
inline constexpr Flag kConfirmRecord{"options/confirmRecord", "Display confirmation for Record button", false};
inline constexpr Flag kConfirmExternal{"options/confirmExternal", "Display confirmation for External button", false};
inline constexpr Flag kConfirmStream{"options/confirmStream", "Display confirmation for Stream button", true};
inline constexpr Flag kConfirmMultiCorder{"options/confirmMultiCorder", "Display confirmation for MultiCorder button", false};
inline constexpr Flag kConfirmClose{"options/confirmClose", "Display confirmation for Input Close button", true};
inline constexpr Flag kPreviewQuickPlay{"options/previewQuickPlay", "Activate QuickPlay by clicking Preview Window", false};
inline constexpr Flag kShowQuickPlay{"options/showQuickPlay", "Quick Play", true};
inline constexpr Flag kShowTransitions{"options/showTransitions", "Transitions 2-4", true};
inline constexpr Flag kShowFtb{"options/showFtb", "FTB", true};
inline constexpr Flag kShowOverlay{"options/showOverlay", "Overlay", true};
inline constexpr Flag kShowTBar{"options/showTBar", "T-Bar", true};
inline constexpr Flag kShowClocks{"options/showClocks", "Production Clocks", true};
// Audio
inline constexpr Flag kInputMeters{"options/inputMeters", "Show Audio Meter next to Inputs", true};
inline constexpr Flag kAutoMix{"options/autoMix", "Automatically Mix Audio for new inputs", true};
inline constexpr Flag kMixerCategory{"options/mixerCategory", "Hide Audio Mixers based on selected Category", false};
inline constexpr Flag kMixerNoWheel{"options/mixerNoWheel", "Disable Mouse Scroll Wheel on Audio Mixers", false};
inline constexpr Flag kAllBusButtons{"audio/allBusButtons", "Show all Bus Buttons", false};
inline constexpr const char *kBusEnabled = "enabled"; // 버스 출력 장치 자리의 값: 장치 없이 켬 (vMix "Enabled")
inline constexpr Flag kFtbAudio{"options/ftbAudio", "Fade To Black includes Audio", true};
inline constexpr Flag kSoloPfl{"options/soloPfl", "PFL", false}; // 값: options/inputDelay(ms), options/defaultBus(버스 비트)
// Alerts
inline constexpr Flag kAlertVolume{"alerts/volume", "Display alert on UI when Volume drops below", false};
inline constexpr Flag kAlertFtb{"alerts/ftb", "Display alert on UI when Fade To Black (FTB) enabled", false};
inline constexpr Flag kAlertRecording{"alerts/recording", "Display alert on UI when NOT Recording", false};
// Web Controller
inline constexpr Flag kWebEnabled{"web/enabled", "Enabled", false};

bool flag(const Flag &f);
void setFlag(const Flag &f, bool on);
QVariant value(const char *key, const QVariant &def);
void setValue(const char *key, const QVariant &value);

// 프리뷰 · 출력 색 (vMix Display > Preview/Output Colour)
QColor previewColour();
QColor outputColour();
QString colourStyle(); // 기본 스타일 뒤에 붙이는 색 규칙

// 설정 창이 다루는 값만 파일로 내보내기 · 가져오기 · 처음 값으로
bool exportTo(const QString &file);
bool importFrom(const QString &file);
void reset();

} // namespace goyo::ui::prefs
