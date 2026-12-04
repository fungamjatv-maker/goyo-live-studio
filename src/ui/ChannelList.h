// SPDX-License-Identifier: GPL-2.0-or-later
// 송출 채널 목록 (design.png 오른쪽 패널 아래: 아이콘 · 이름 · 상태 점과 글자 · 해상도/비트레이트 · 설정).
// compact: 오디오 믹서 탭 아래의 짧은 목록. full: "송출 채널" 탭 (추가·삭제·채널별 시작/정지·오류 표시).
#pragma once

#include <QFrame>

#include <string>
#include <vector>

class QLabel;
class QVBoxLayout;

namespace goyo::core {
class Studio;
}

namespace goyo::ui {

class ChannelRow;

class ChannelList : public QFrame {
	Q_OBJECT

public:
	ChannelList(core::Studio &studio, bool full, QWidget *parent = nullptr);

	// 채널 목록·상태 갱신 (core::Outputs::onChanged, 1초 타이머)
	void refresh();

	// 대화상자 (메뉴 막대·툴바에서도 부른다)
	void addChannel();
	void editChannel(const std::string &id);
	void removeChannel(const std::string &id);
	void editStreamSettings();

signals:
	// 프로젝트에 저장되는 채널·송출 설정이 바뀜 (상태 변화는 아님)
	void edited();

private:
	void rebuild();

	core::Studio &studio_;
	bool full_;
	QVBoxLayout *rows_ = nullptr;
	QLabel *empty_ = nullptr;
	QLabel *encoder_ = nullptr;
	std::vector<std::string> ids_;
	std::vector<ChannelRow *> rowWidgets_;
};

} // namespace goyo::ui
