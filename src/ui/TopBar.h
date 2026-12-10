// SPDX-License-Identifier: GPL-2.0-or-later
// 상단 바 (vMix 상단 줄 배치, D-033): 왼쪽 로고·프로젝트·파일 버튼, 오른쪽 전체화면 ▼ · 설정 ▼ · ?
// 오른쪽 메뉴는 MainWindow가 열 때마다 채운다
#pragma once

#include <QWidget>

class QMenu;
class QToolButton;

namespace goyo::ui {

class TopBar : public QWidget {
	Q_OBJECT

public:
	explicit TopBar(QWidget *parent = nullptr);

	// 프로젝트 이름 표시 (modified면 뒤에 •)
	void setProjectName(const QString &name, bool modified);
	// 프로젝트 선택 메뉴의 최근 프로젝트 목록
	void setRecentProjects(const QStringList &paths);
	// 전체화면(외부 모니터) ▼, 설정 ▼, 도움말 ? 메뉴 (MainWindow가 aboutToShow에서 채움)
	QMenu *fullscreenMenu() const { return fullscreenMenu_; }
	QMenu *settingsMenu() const { return settingsMenu_; }
	QMenu *helpMenu() const { return helpMenu_; }
	// 새 버전이 있으면 설정 버튼에 표시 (빈 값이면 지움)
	void setUpdateBadge(const QString &version);

signals:
	void newRequested();
	void openRequested();
	void saveRequested();
	void saveAsRequested();
	void recentRequested(const QString &path);
	void clearRecentRequested();
	void lastRequested();
	void pauseInputsRequested();
	void basicToggled(bool on);
	void settingsRequested();

protected:
	void mouseDoubleClickEvent(QMouseEvent *event) override;
	void mousePressEvent(QMouseEvent *event) override;
	void resizeEvent(QResizeEvent *event) override;

private:
	bool basic_ = false;
	QMenu *fullscreenMenu_ = nullptr;
	QToolButton *fullscreenButton_ = nullptr; // 막대 한가운데 (vMix처럼), 레이아웃 밖에서 직접 놓는다
	void placeFullscreen();
	QMenu *settingsMenu_ = nullptr;
	QToolButton *settingsButton_ = nullptr;
	QMenu *helpMenu_ = nullptr;
	QToolButton *project_ = nullptr;
	QMenu *projectMenu_ = nullptr;
};

} // namespace goyo::ui
