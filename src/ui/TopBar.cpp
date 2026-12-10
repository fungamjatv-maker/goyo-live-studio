// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/TopBar.h"

#include "ui/Theme.h"

#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
#include <QStyle>
#include <QToolButton>
#include <QWindow>

namespace goyo::ui {

namespace {

QPushButton *fileButton(const QString &iconName, const QString &text, QWidget *parent)
{
	auto *b = iconName.isEmpty() ? new QPushButton(text, parent) : new QPushButton(theme::icon(iconName), text, parent);
	b->setProperty("role", "file");
	b->setIconSize(QSize(14, 14));
	b->setToolTip(text);
	return b;
}

} // namespace

TopBar::TopBar(QWidget *parent) : QWidget(parent)
{
	setObjectName(QStringLiteral("TopBar"));
	setAttribute(Qt::WA_StyledBackground);
	setFixedHeight(32);

	auto *l = new QHBoxLayout(this);
	l->setContentsMargins(10, 0, 8, 0);
	l->setSpacing(4);

	// ---- 로고 (작게) ----
	auto *logoIcon = new QLabel(this);
	logoIcon->setPixmap(theme::icon(QStringLiteral("logo"), theme::kAccent).pixmap(14, 14));
	l->addWidget(logoIcon);
	auto *logo = new QLabel(QStringLiteral("GOYO LIVE STUDIO"), this);
	logo->setObjectName(QStringLiteral("LogoGoyo"));
	l->addWidget(logo);
	l->addSpacing(10);

	// ---- 프로젝트 이름 (최근 프로젝트 메뉴) ----
	project_ = new QToolButton(this);
	project_->setObjectName(QStringLiteral("ProjectSelector"));
	project_->setIcon(theme::icon(QStringLiteral("chevron-down")));
	project_->setIconSize(QSize(10, 10));
	project_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
	project_->setLayoutDirection(Qt::RightToLeft); // 화살표를 글자 오른쪽에
	project_->setPopupMode(QToolButton::InstantPopup);
	project_->setToolTip(QStringLiteral("Recent"));
	projectMenu_ = new QMenu(project_);
	project_->setMenu(projectMenu_);
	l->addWidget(project_);
	setProjectName(QStringLiteral("New Preset"), false);
	setRecentProjects({});
	l->addSpacing(8);

	// ---- 파일 버튼 (vMix: New / Open / Save / Save As) ----
	auto *newBtn = fileButton(QString(), QStringLiteral("New"), this);
	auto *openBtn = new QToolButton(this); // ▾ = 최근 프로젝트
	openBtn->setProperty("role", "topMenu");
	openBtn->setProperty("split", true);
	openBtn->setText(QStringLiteral("Open"));
	openBtn->setToolTip(QStringLiteral("Open Preset. Arrow: recent presets"));
	openBtn->setPopupMode(QToolButton::MenuButtonPopup);
	openBtn->setMenu(projectMenu_);
	auto *saveBtn = fileButton(QString(), QStringLiteral("Save"), this);
	auto *saveAsBtn = fileButton(QString(), QStringLiteral("Save As"), this);
	auto *lastBtn = fileButton(QString(), QStringLiteral("Last"), this);
	lastBtn->setToolTip(QStringLiteral("Load the last preset that was saved automatically"));
	for (QAbstractButton *b : std::initializer_list<QAbstractButton *>{newBtn, openBtn, saveBtn, saveAsBtn, lastBtn}) {
		b->setFocusPolicy(Qt::NoFocus);
		l->addWidget(b);
	}
	connect(newBtn, &QPushButton::clicked, this, &TopBar::newRequested);
	connect(lastBtn, &QPushButton::clicked, this, &TopBar::lastRequested);
	connect(openBtn, &QToolButton::clicked, this, &TopBar::openRequested);
	connect(saveBtn, &QPushButton::clicked, this, &TopBar::saveRequested);
	connect(saveAsBtn, &QPushButton::clicked, this, &TopBar::saveAsRequested);

	l->addStretch(1);

	// ---- 오른쪽: 전체화면 ▼ · 설정 ▼ · ? ----
	auto menuButton = [this, l](const QString &text, const QString &tip, QMenu *&menu) {
		auto *b = new QToolButton(this);
		b->setProperty("role", "topMenu");
		b->setText(text);
		b->setToolTip(tip);
		b->setPopupMode(QToolButton::InstantPopup);
		b->setFocusPolicy(Qt::NoFocus);
		menu = new QMenu(b);
		b->setMenu(menu);
		l->addWidget(b);
		return b;
	};
	// Fullscreen: 막대 한가운데에 파란 단추 (vMix처럼). 레이아웃에 넣지 않고 resizeEvent에서 가운데로 옮긴다
	fullscreenButton_ = menuButton(QStringLiteral("Fullscreen  ▾"), QStringLiteral("Show the Output or Preview on a display"), fullscreenMenu_);
	l->removeWidget(fullscreenButton_);
	fullscreenButton_->setObjectName(QStringLiteral("FullscreenButton"));
	fullscreenButton_->setMinimumWidth(120);
	auto *pause = fileButton(QString(), QStringLiteral("Pause Inputs"), this);
	pause->setToolTip(QStringLiteral("Pause all playing inputs"));
	auto *basic = fileButton(QString(), QStringLiteral("Basic"), this);
	basic->setToolTip(QStringLiteral("Show only the Output. Clicking an input sends it directly to Output"));
	for (QPushButton *b : {pause, basic}) {
		b->setFocusPolicy(Qt::NoFocus);
		l->addWidget(b);
	}
	connect(pause, &QPushButton::clicked, this, &TopBar::pauseInputsRequested);
	connect(basic, &QPushButton::clicked, this, [this, basic]() {
		basic_ = !basic_;
		basic->setText(basic_ ? QStringLiteral("Advanced") : QStringLiteral("Basic"));
		emit basicToggled(basic_);
	});
	settingsButton_ = menuButton(QStringLiteral("Settings"), QStringLiteral("Settings"), settingsMenu_);
	settingsButton_->setProperty("split", true);
	settingsButton_->setPopupMode(QToolButton::MenuButtonPopup);
	connect(settingsButton_, &QToolButton::clicked, this, &TopBar::settingsRequested);
	menuButton(QStringLiteral("?"), QStringLiteral("Help"), helpMenu_);

	// ---- 창 제어 ----
	for (QAbstractButton *b : findChildren<QAbstractButton *>())
		if (b != project_)
			b->setFixedHeight(24); // 단추 종류가 달라도 같은 높이

#ifndef Q_OS_MACOS
	// macOS는 시스템 제목 표시줄(신호등 버튼)을 그대로 쓴다. 다른 OS는 프레임 없는 창용 버튼
	l->addSpacing(12);
	const std::pair<const char *, const char *> controls[] = {
		{"minimize", "Minimise"}, {"maximize", "Maximise"}, {"close", "Close"}};
	for (const auto &[iconName, tip] : controls) {
		auto *b = new QPushButton(theme::icon(QString::fromLatin1(iconName)), QString(), this);
		b->setProperty("role", "window");
		b->setToolTip(QString::fromUtf8(tip));
		b->setIconSize(QSize(16, 16));
		l->addWidget(b);
		const QString name = QString::fromLatin1(iconName);
		connect(b, &QPushButton::clicked, this, [this, name]() {
			QWidget *w = window();
			if (name == QLatin1String("minimize"))
				w->showMinimized();
			else if (name == QLatin1String("maximize"))
				w->isMaximized() ? w->showNormal() : w->showMaximized();
			else
				w->close();
		});
	}
#endif
}

void TopBar::setProjectName(const QString &name, bool modified)
{
	project_->setText(modified ? name + QStringLiteral(" •") : name);
}

void TopBar::setRecentProjects(const QStringList &paths)
{
	projectMenu_->clear();
	if (paths.isEmpty()) {
		projectMenu_->addAction(QStringLiteral("No recent presets"))->setEnabled(false);
		return;
	}
	for (const QString &path : paths) {
		QAction *a = projectMenu_->addAction(QFileInfo(path).completeBaseName());
		a->setToolTip(path);
		connect(a, &QAction::triggered, this, [this, path]() { emit recentRequested(path); });
	}
	projectMenu_->addSeparator();
	projectMenu_->addAction(QStringLiteral("Clear"), this, &TopBar::clearRecentRequested);
}

void TopBar::mousePressEvent(QMouseEvent *event)
{
	// 빈 곳을 끌어 창 이동 (프레임 없는 창일 때)
	if (event->button() == Qt::LeftButton && window()->windowHandle() &&
	    (window()->windowFlags() & Qt::FramelessWindowHint))
		window()->windowHandle()->startSystemMove();
	QWidget::mousePressEvent(event);
}

void TopBar::setUpdateBadge(const QString &version)
{
	// 새 버전이 있으면 "설정 ●" (초록 점) + 툴팁
	settingsButton_->setText(version.isEmpty() ? QStringLiteral("Settings") : QStringLiteral("Settings ●"));
	settingsButton_->setToolTip(version.isEmpty() ? QStringLiteral("Settings")
						      : QStringLiteral("Settings. Version %1 is available (Settings > Update)").arg(version));
	settingsButton_->setProperty("update", !version.isEmpty());
	settingsButton_->style()->unpolish(settingsButton_);
	settingsButton_->style()->polish(settingsButton_);
}

void TopBar::resizeEvent(QResizeEvent *event)
{
	QWidget::resizeEvent(event);
	placeFullscreen();
}

void TopBar::placeFullscreen()
{
	if (!fullscreenButton_)
		return;
	const QSize s(std::max(fullscreenButton_->sizeHint().width(), fullscreenButton_->minimumWidth()), 24);
	// 창이 좁아 가운데가 왼쪽 단추(New … Last)와 겹치면 그 오른쪽 끝에 붙인다
	int leftEnd = 0;
	for (QWidget *w : findChildren<QWidget *>(Qt::FindDirectChildrenOnly))
		if (w != fullscreenButton_ && w->isVisible() && w->geometry().center().x() < width() / 2)
			leftEnd = std::max(leftEnd, w->geometry().right());
	const int x = std::max((width() - s.width()) / 2, leftEnd + 12);
	fullscreenButton_->setGeometry(x, (height() - s.height()) / 2, s.width(), s.height());
	fullscreenButton_->raise();
}

void TopBar::mouseDoubleClickEvent(QMouseEvent *event)
{
	if (window()->windowFlags() & Qt::FramelessWindowHint) {
		QWidget *w = window();
		w->isMaximized() ? w->showNormal() : w->showMaximized();
	}
	QWidget::mouseDoubleClickEvent(event);
}

} // namespace goyo::ui
