// SPDX-License-Identifier: GPL-2.0-or-later
// 하단 툴바 (docs/design.png): 입력 추가 ▼, 녹화, 방송 송출 ▼, 외부 출력, 개별 녹화, 리플레이,
// 플레이리스트, 타이틀, 매크로. 5단계: 녹화·방송 송출, 7단계: 외부 출력, 8단계: 타이틀(자막 템플릿), 9단계: 플레이리스트, 10단계: 매크로 동작. 나머지는 이후 단계.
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

	// 입력 추가 메뉴 항목 채우기 (툴바 버튼과 macOS 메뉴 막대가 같이 사용)
	static void fillAddInputMenu(QMenu *menu, QObject *context, const std::function<void(int)> &onAdd);

	// 녹화 버튼 표시. tone: "" (대기), "live" (녹화 중), "warn" (시작·멈추는 중)
	void setRecordState(const QString &text, const QString &tone, const QString &tooltip);
	// 방송 송출 버튼 표시. tone: "" / "live" / "warn" (재접속 중 등)
	void setStreamState(const QString &text, const QString &tone, const QString &tooltip);
	// 방송 송출 ▼ 메뉴 (MainWindow가 열 때마다 채널 목록으로 채운다)
	QMenu *streamMenu() const { return streamMenu_; }
	// 외부 출력 버튼 표시. tone: "" / "live"
	void setExternalState(const QString &text, const QString &tone, const QString &tooltip);
	// 외부 출력 ▼ 메뉴 (MainWindow가 열 때마다 채운다)
	QMenu *externalMenu() const { return externalMenu_; }
	// 타이틀 ▼ 메뉴 (MainWindow가 열 때마다 자막 입력 목록으로 채운다)
	QMenu *titleMenu() const { return titleMenu_; }
	// 플레이리스트 버튼 표시. tone: "" / "live" (진행 중)
	void setPlaylistState(const QString &text, const QString &tone, const QString &tooltip);
	// 매크로 버튼 표시. tone: "" / "live" (실행 중)
	void setMacroState(const QString &text, const QString &tone, const QString &tooltip);

signals:
	// core::Input::Kind 값
	void addInputRequested(int kind);
	void recordClicked();
	void recordSettingsRequested();
	void streamClicked();
	void streamSettingsRequested();
	void externalClicked();
	void externalSettingsRequested();
	void titleClicked();
	void playlistClicked();
	void playlistSettingsRequested();
	// 매크로 버튼 (버튼 왼쪽 위 화면 좌표: 목록 메뉴를 띄울 자리)
	void macroClicked(const QPoint &globalPos);
	void macroSettingsRequested();

private:
	QPushButton *record_ = nullptr;
	QPushButton *stream_ = nullptr;
	QMenu *streamMenu_ = nullptr;
	QPushButton *external_ = nullptr;
	QMenu *externalMenu_ = nullptr;
	QMenu *titleMenu_ = nullptr;
	QPushButton *playlist_ = nullptr;
	QPushButton *macro_ = nullptr;
};

} // namespace goyo::ui
