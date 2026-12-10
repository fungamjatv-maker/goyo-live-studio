// SPDX-License-Identifier: GPL-2.0-or-later
// 하단 툴바 (docs/design.png): 입력 추가, 녹화, 외부 출력, 방송 송출 ▼, 개별 녹화,
// 플레이리스트, 오른쪽 Overlay · ☰ · Statistics · Shortcuts · Snapshot · Lock (vMix 29, D-067). 5단계: 녹화·방송 송출, 7단계: 외부 출력, 8단계: 타이틀(자막 템플릿), 9단계: 플레이리스트, 10단계: 매크로,
// 개별 녹화(ISO, D-048). 리플레이는 만들지 않기로 해서 뺐다 (사용자 지시).
#pragma once

#include <QWidget>

#include <functional>

class QMenu;
class QPushButton;
class QToolButton;

namespace goyo::ui {

class BottomToolbar : public QWidget {
	Q_OBJECT

public:
	explicit BottomToolbar(QWidget *parent = nullptr);

	// 녹화 버튼 표시. tone: "" (대기), "live" (녹화 중), "warn" (시작·멈추는 중)
	void setRecordState(const QString &text, const QString &tone, const QString &tooltip);
	// 방송 송출 버튼 표시. tone: "" / "live" / "warn" (재접속 중 등)
	void setStreamState(const QString &text, const QString &tone, const QString &tooltip);
	// 방송 송출 버튼 옆 목적지 1~4 단추 (vMix처럼 하나씩 시작·정지, D-057).
	// state: "" 비어 있음(숨김) / "idle" / "live" / "warn" / "error"
	void setStreamDestinations(const QStringList &states, const QStringList &tooltips);
	// 세로 화면 단추 (D-113). tone: "" 꺼짐 / "on" 켜짐 / "live" 세로 송출 중 / "weak"
	void setVerticalState(const QString &text, const QString &tone, const QString &tooltip);
	// 인터넷 단추 (D-116): 방송 중 인터넷이 모자라면 주황/빨강
	void setSpeedState(const QString &text, const QString &tone, const QString &tooltip);
	// Add Input ▾ 메뉴 (vMix: 최근 파일 · Blank · Output · Preview · More). MainWindow가 열 때마다 채운다
	QMenu *addMenu() const { return addMenu_; }
	// 방송 송출 ▼ 메뉴 (MainWindow가 열 때마다 채널 목록으로 채운다)
	QMenu *streamMenu() const { return streamMenu_; }
	// 개별 녹화 버튼 표시. tone: "" / "live" / "warn"
	void setIsoState(const QString &text, const QString &tone, const QString &tooltip);
	// 외부 출력 버튼 표시. tone: "" / "live"
	void setExternalState(const QString &text, const QString &tone, const QString &tooltip);
	// 외부 출력 ▼ 메뉴 (MainWindow가 열 때마다 채운다)
	QMenu *externalMenu() const { return externalMenu_; }
	// ☰ 메뉴 (MainWindow가 열 때마다 채운다)
	QMenu *toolsMenu() const { return toolsMenu_; }
	QPushButton *lockButton() const { return lock_; }
	// 플레이리스트 버튼 표시. tone: "" / "live" (진행 중)
	void setPlaylistState(const QString &text, const QString &tone, const QString &tooltip);
	// 매크로 버튼 표시. tone: "" / "live" (실행 중)
	void setMacroState(const QString &tone, const QString &tooltip);

signals:
	// "입력 추가" 버튼 (입력 선택 창)
	void addInputDialogRequested();
	// core::Input::Kind 값
	void addInputRequested(int kind);
	void recordClicked();
	void recordSettingsRequested();
	void streamClicked();
	void streamSettingsRequested();
	// 목적지 단추 (slot 0~3)
	void streamDestinationClicked(int slot);
	void isoClicked();
	void isoSettingsRequested();
	void externalClicked();
	void externalSettingsRequested();
	void playlistClicked();
	void playlistSettingsRequested();
	void socialRequested(); // 소셜 창 (D-107)
	void speedTestRequested(); // 인터넷 속도 측정 창 (D-116)
	void verticalRequested(); // 세로 화면 창 (D-113, 톱니)
	void verticalClicked();   // 세로 목적지 송출 시작 · 정지
	// 매크로 버튼 (버튼 왼쪽 위 화면 좌표: 목록 메뉴를 띄울 자리)
	void macroClicked(const QPoint &globalPos);
	void overlaySettingsRequested();
	void statisticsRequested();
	void snapshotRequested();
	void lockToggled(bool on);

private:
	QPushButton *record_ = nullptr;
	QPushButton *stream_ = nullptr;
	QPushButton *vertical_ = nullptr;
	QPushButton *speed_ = nullptr;
	QMenu *addMenu_ = nullptr;
	QMenu *streamMenu_ = nullptr;
	QPushButton *streamDest_[4] = {};
	QPushButton *iso_ = nullptr;
	QPushButton *external_ = nullptr;
	QMenu *externalMenu_ = nullptr;
	QMenu *toolsMenu_ = nullptr;
	QPushButton *lock_ = nullptr;
	QPushButton *playlist_ = nullptr;
	QPushButton *macro_ = nullptr;
};

} // namespace goyo::ui
