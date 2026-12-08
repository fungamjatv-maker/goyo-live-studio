// SPDX-License-Identifier: GPL-2.0-or-later
// 외부 모니터 출력 창 (7단계, D-028). OBS 프론트엔드 OBSProjector와 같은 방식:
// 고른 화면의 geometry로 옮긴 뒤 showFullScreen, Esc로 닫기, 닫아도 앱은 끝나지 않음.
// - Program: 프로그램 최종 화면(출력 채널), Preview: 프리뷰 입력, MultiView: 여러 입력을 한 화면에 (D-079)
// - 전체화면이면 마우스 커서를 숨긴다 (vMix 외부 출력처럼)
// - 오른쪽 클릭 메뉴: 화면 바꾸기, 창으로 보기, 닫기
#pragma once

#include <QPointer>
#include <QWidget>

#include <QScreen>

#include <memory>

namespace goyo::core {
class Input;
class MultiView;
class Studio;
}

namespace goyo::ui {

class DisplayWidget;

class ProjectorWindow : public QWidget {
	Q_OBJECT

public:
	enum class Kind { Program, Preview, MultiView, MultiView2, Input }; // Input: 고른 입력 하나 (Mix 입력 등, D-083)
	static QString kindName(Kind kind);

	// screen이 nullptr이면 일반 창
	ProjectorWindow(core::Studio &studio, Kind kind, QScreen *screen, core::Input *input = nullptr);
	~ProjectorWindow() override;

	Kind kind() const { return kind_; }
	void setKind(Kind kind, core::Input *input = nullptr);
	// Kind::Input이 보여 주는 입력
	core::Input *input() const { return input_; }
	void dropInput(const core::Input *input); // 지워지는 입력이면 검은 화면으로
	// MultiView 창이면 그 화면, 아니면 nullptr
	core::MultiView *multiView() { return multi_.get(); }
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
	void mousePressEvent(QMouseEvent *event) override;

private:
	void updateTitle();
	void updateCursor();
	bool clickable() const;

	core::Studio &studio_;
	Kind kind_;
	core::Input *input_ = nullptr;
	std::unique_ptr<core::MultiView> multi_; // display_보다 나중에 없앤다
	QPointer<QScreen> screen_;
	DisplayWidget *display_ = nullptr;
};

} // namespace goyo::ui
