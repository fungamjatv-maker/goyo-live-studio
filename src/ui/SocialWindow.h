// SPDX-License-Identifier: GPL-2.0-or-later
// 소셜 창 (vMix Social 방식, D-107): 라이브 주소로(키 · 로그인 없이, D-108) 또는 유튜브 로그인으로 내 방송 채팅을 받고,
// 들어온 댓글(Incoming) → 대기열(Queue) → Go Live로 고른 자막(Title) 입력에 이름 · 내용을 채워 오버레이로 띄운다.
#pragma once

#include <QJsonObject>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QSpinBox;
class QTimer;

namespace goyo::core {
class Studio;
class YouTubeAuth;
class ChatSource;
} // namespace goyo::core

namespace goyo::ui {

class SocialWindow : public QWidget {
public:
	SocialWindow(core::Studio &studio, QWidget *parent);
	~SocialWindow() override;

protected:
	void showEvent(QShowEvent *e) override;

private:
	void refreshAccount();
	void refreshTitles();
	void connectChat(bool on);
	void pull();
	void addItem(QListWidget *list, const QJsonObject &m, int row = -1);
	void queueSelected();
	void goLive(QListWidgetItem *item = nullptr);
	void goOff();

	core::Studio &studio_;
	core::YouTubeAuth *auth_;
	core::ChatSource *chat_ = nullptr;
	QLabel *account_ = nullptr;
	QPushButton *signIn_ = nullptr;
	QLineEdit *url_ = nullptr;
	QPushButton *connect_ = nullptr;
	QLabel *status_ = nullptr;
	QListWidget *incoming_ = nullptr;
	QListWidget *queue_ = nullptr;
	QLabel *live_ = nullptr;
	QComboBox *title_ = nullptr;
	QSpinBox *overlay_ = nullptr;
	QCheckBox *autoApprove_ = nullptr;
	QCheckBox *autoPlay_ = nullptr;
	QSpinBox *interval_ = nullptr;
	QTimer *pullTimer_ = nullptr;
	QTimer *autoTimer_ = nullptr;
	int liveInput_ = 0; // 띄운 자막 입력 번호 (0 = 없음)
};

} // namespace goyo::ui
