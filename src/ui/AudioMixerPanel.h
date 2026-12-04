// SPDX-License-Identifier: GPL-2.0-or-later
// 오른쪽 패널 (design.png): 위 탭(오디오 믹서 · 송출 채널 · 모바일 · 채팅)과 오디오 믹서.
// 채널 스트립: 이름, 세로 레벨 미터 + 페이더, dB, AFV, M(음소거)/S(솔로), M/A/B 버스 보내기.
// 맨 오른쪽 스트립은 버스(MASTER / BUS A / BUS B) 스트립: "버스 라우팅" 줄에서 고른 버스의 레벨을 보이고,
// MASTER일 때 마스터 페이더를 움직인다. 헤드폰 장치는 버스 라우팅 줄의 헤드폰 버튼으로 고른다.
#pragma once

#include <QFrame>
#include <QString>

#include <map>

class QButtonGroup;
class QHBoxLayout;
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

	// 헤드폰 장치를 앱 설정에서 다시 적용 (시작할 때)
	void restoreHeadphones();
	// 헤드폰 장치 메뉴 채우기 ("사용 안 함" + 장치 목록). 메뉴 막대에서도 쓴다
	void fillHeadphonesMenu(QMenu *menu);

signals:
	// 프로젝트에 저장되는 송출 채널·설정이 바뀜
	void outputsEdited();

private:
	void relayout();
	void setHeadphones(const QString &name, const QString &id);
	void updateHeadphonesButton();

	core::Studio &studio_;
	QScrollArea *scroll_ = nullptr;
	QWidget *strips_ = nullptr;
	QHBoxLayout *stripLayout_ = nullptr;
	QLabel *emptyHint_ = nullptr;
	BusStrip *bus_ = nullptr;
	QButtonGroup *busGroup_ = nullptr;
	QToolButton *headphones_ = nullptr;
	QStackedWidget *pages_ = nullptr;
	QButtonGroup *tabGroup_ = nullptr;
	ChannelList *channels_ = nullptr;
	ChannelList *channelsFull_ = nullptr;
	QString headphoneName_;
	std::map<core::Input *, MixerStrip *> inputStrips_;
};

} // namespace goyo::ui
