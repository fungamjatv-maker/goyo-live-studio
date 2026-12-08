// SPDX-License-Identifier: GPL-2.0-or-later
// 오른쪽 패널 (vMix 오디오 믹서 배치, D-033): 위 탭(오디오 믹서 · 송출 채널)과 오디오 믹서.
// [출력] MASTER · BUS A ~ D 스트립 | [입력] 입력마다 스트립. 폭에 안 들어가면 아래 줄로 넘어가고 세로로 스크롤 (D-090)
// 입력 스트립: 이름 / 좌우 균형 / 왼쪽 버튼 열(설정·솔로·AFV·소리 켜짐) + 양쪽 눈금 페이더 + L/R 미터 / M·A·B 버스
// MASTER 스트립: 설정(오디오 메뉴) · i(오디오 상태) · 소리 켜기/끄기 버튼, 마스터 페이더,
//              아래 줄 헤드폰 장치 버튼 + 헤드폰 볼륨 다이얼(헤드폰 믹스에만, D-040). BUS A ~ D 페이더 = 버스 볼륨 (D-037)
// dB 값은 페이더 툴팁으로 (vMix처럼 글자 없이)
#pragma once

#include "core/AudioMixer.h"

#include <QFrame>
#include <QString>

#include <functional>
#include <map>
#include <vector>

class QButtonGroup;
class QDial;
class QLabel;
class QMenu;
class QScrollArea;
class QStackedWidget;
class QToolButton;

namespace goyo::core {
class Input;
class Studio;
} // namespace goyo::core

namespace goyo::ui {

class ChannelList;
class SideLabel;
class MixerStrip;
class BusStrip;

class AudioMixerPanel : public QFrame {
	Q_OBJECT

public:
	explicit AudioMixerPanel(core::Studio &studio, QWidget *parent = nullptr);
	~AudioMixerPanel() override;

	// 입력 목록 변경: 오디오가 있는 입력마다 스트립을 만들고, 사라진 입력의 스트립은 지운다
	void syncInputs();
	// 입력이 해제되기 직전 (미터를 먼저 뗀다)
	void dropInput(core::Input *input);
	// 볼륨·음소거·AFV·버스·솔로·마스터 표시 갱신
	void refresh();
	// 미터 갱신 (메인 스레드 타이머)
	void tick();

	// 송출 채널 목록 갱신 (상태·채널 변경, 1초마다)
	void refreshOutputs();
	// "송출 채널" 탭으로
	void showChannelsTab();
	ChannelList *channelList() const { return channelsFull_; }

	// 헤드폰 장치·버스 출력 장치를 앱 설정에서 다시 적용 (시작할 때)
	void restoreHeadphones();
	// 헤드폰 장치 메뉴 채우기 ("사용 안 함" + 장치 목록). 메뉴 막대에서도 쓴다
	void fillHeadphonesMenu(QMenu *menu);
	// Settings > Audio Outputs. bus -1 = 헤드폰, 0 = MASTER, 1 = A … id가 prefs::kBusEnabled면 장치 없이 켠다
	bool isBusEnabled(int bus) const { return busEnabled_[bus]; }
	void chooseDevice(int bus, const QString &name, const QString &id);
	// 보일 입력 고르기 (빈 값 = 모두)
	void setFilter(std::function<bool(const core::Input *)> filter);
	void relayout();
	// 입력의 버스 단추 메뉴: A ~ D 켜고 끄기, Show all Bus Buttons
	void fillBusMenu(QMenu *menu, core::Input *input);

	// 떼어 낸 창에 있는지 (핀 버튼 표시, 폭 고정 해제)
	void setDetached(bool detached);
	bool isDetached() const { return detached_; }
	// 입력 창을 떼어 냈을 때 아래 줄 전체 폭을 채움 (폭 고정 해제)
	void setFillWidth(bool fill);
	// 메인 창 안에서 사용자가 정한 폭 (0 = 자동: 입력 스트립 3개까지). 화면에 들어가는 만큼만 쓴다
	void setUserWidth(int width);
	// 메인 창 크기가 바뀌면 다시 부른다
	void fitWidth();
	// 메인 창 안에서 스트립 한 줄의 높이가 이만큼인 패널 높이 (창을 키워도 페이더는 늘어나지 않는다)
	void setRowPanelHeight(int height);
	// 스트립이 잘리지 않는 가장 낮은 패널 높이
	int lowestHeight() const;
	// 스트립이 다 들어가는 폭 (떼어 낼 때 창 크기)
	int fittedWidth();

signals:
	// 프로젝트에 저장되는 송출 채널·설정이 바뀜
	void outputsEdited();
	// 입력 스트립의 설정 버튼
	void inputSettingsRequested(core::Input *input);
	// 입력 스트립 톱니: 그 입력의 오디오 설정 창 열기
	void inputAudioRequested(core::Input *input);
	// MASTER 스트립의 설정 버튼 (오디오 메뉴를 띄울 화면 좌표)
	void busAudioRequested(int bus); // 버스 오디오 설정 창 (0 = MASTER, 1 = A …)
	// 핀 버튼: true = 떼어 내기, false = 제자리로
	void detachRequested(bool detach);

protected:
	bool eventFilter(QObject *watched, QEvent *event) override;

private:
	// 보이는 스트립을 폭에 맞춰 줄을 바꿔 놓는다
	void placeStrips();
	int busesWidth() const;
	int stripMinHeight() const;
	// interactive: 사용자가 메뉴에서 고름 (실패하면 알림, 앱 설정에 저장)
	void setHeadphones(const QString &name, const QString &id, bool interactive);
	void updateHeadphonesButton();
	// 헤드폰 볼륨 다이얼 툴팁·켜짐 갱신 (헤드폰 장치가 없으면 흐리게)
	void updateHeadphoneKnob();
	// 버스 출력 장치 (bus 1 = A …). interactive: 사용자가 고름 (실패하면 알림, 앱 설정에 저장)
	void fillBusDeviceMenu(QMenu *menu, int bus);
	bool setBusDevice(int bus, const QString &name, const QString &id, bool interactive);
	void updateBusDeviceButton(int bus);
	// MASTER "i": 샘플레이트·채널·마스터·싱크·헤드폰·입력·솔로 상태를 작은 창으로
	void showAudioInfo(const QPoint &globalPos);
	QString audioInfoText();

	core::Studio &studio_;
	QScrollArea *scroll_ = nullptr;
	QWidget *strips_ = nullptr;
	QWidget *tabBar_ = nullptr;
	SideLabel *outputsLabel_ = nullptr, *inputsLabel_ = nullptr;
	std::vector<MixerStrip *> shown_; // 보이는 입력 스트립 (입력 차례대로)
	int userWidth_ = 0;
	int rowPanelHeight_ = 0;
	QLabel *emptyHint_ = nullptr;
	BusStrip *buses_[core::AudioMixer::kBusCount] = {};
	bool busEnabled_[core::AudioMixer::kBusCount] = {}; // vMix Audio Outputs "Enabled"
	QToolButton *headphones_ = nullptr;
	QDial *hpKnob_ = nullptr;
	QToolButton *busDevices_[core::AudioMixer::kBusCount - 1] = {};
	QStackedWidget *pages_ = nullptr;
	QButtonGroup *tabGroup_ = nullptr;
	ChannelList *channelsFull_ = nullptr;
	QString headphoneName_;
	QToolButton *pin_ = nullptr;
	bool detached_ = false;
	bool fill_ = false;
	int fitted_ = 0;
	std::map<core::Input *, MixerStrip *> inputStrips_;
	std::function<bool(const core::Input *)> filter_;
};

} // namespace goyo::ui
