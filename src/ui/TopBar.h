// SPDX-License-Identifier: GPL-2.0-or-later
// 상단 메뉴 바 골격: 로고, 프로젝트 선택, 파일 버튼, 리허설 토글, 작업 탭, 창 제어
// (2단계에서는 배치만. 기능은 이후 단계에서 연결)
#pragma once

#include <QWidget>

class QButtonGroup;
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

signals:
	void newRequested();
	void openRequested();
	void saveRequested();
	void saveAsRequested();
	void recentRequested(const QString &path);

protected:
	void mouseDoubleClickEvent(QMouseEvent *event) override;
	void mousePressEvent(QMouseEvent *event) override;

private:
	QButtonGroup *tabs_ = nullptr;
	QToolButton *project_ = nullptr;
	QMenu *projectMenu_ = nullptr;
};

} // namespace goyo::ui
