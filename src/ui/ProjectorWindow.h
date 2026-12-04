// SPDX-License-Identifier: GPL-2.0-or-later
// 외부 모니터 출력 창 (7단계, D-028). OBS 프론트엔드 OBSProjector와 같은 방식:
// 고른 화면의 geometry로 옮긴 뒤 showFullScreen, Esc로 닫기, 닫아도 앱은 끝나지 않음.
// - Program: 프로그램 최종 화면(출력 채널), Preview: 프리뷰 입력
// - 전체화면이면 마우스 커서를 숨긴다 (vMix 외부 출력처럼)
// - 오른쪽 클릭 메뉴: 화면 바꾸기, 창으로 보기, 닫기
#pragma once

#include <QPointer>
#include <QWidget>

#include <QScreen>

namespace goyo::core {
class Input;
}

namespace goyo::ui {

class DisplayWidget;

class ProjectorWindow : public QWidget {
	Q_OBJECT

public:
	enum class Kind { Program, Preview };

	// screen이 nullptr이면 일반 창
	ProjectorWindow(Kind kind, QScreen *screen, QWidget *parent = nullptr);
	~ProjectorWindow() override;

	Kind kind() const { return kind_; }
	// Preview 창이 그릴 입력
	void setInput(core::Input *input);
	// 전체화면으로 띄운 화면 (창이면 nullptr)
	QScreen *targetScreen() const { return screen_; }
	void showOnScreen(QScreen *screen);
	void showWindowed();

	// 화면 이름과 해상도 (메뉴 표시용)
	static QString screenLabel(QScreen *screen);

signals:
	void closed();

protected:
	void keyPressEvent(QKeyEvent *event) override;
	void contextMenuEvent(QContextMenuEvent *event) override;
	void closeEvent(QCloseEvent *event) override;

private:
	void updateTitle();

	Kind kind_;
	QPointer<QScreen> screen_;
	DisplayWidget *display_ = nullptr;
};

} // namespace goyo::ui
