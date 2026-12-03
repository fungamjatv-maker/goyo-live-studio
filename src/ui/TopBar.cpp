// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/TopBar.h"

#include "ui/Theme.h"

#include <QButtonGroup>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
#include <QToolButton>
#include <QWindow>

namespace goyo::ui {

namespace {

QPushButton *fileButton(const QString &iconName, const QString &text, QWidget *parent)
{
	auto *b = new QPushButton(theme::icon(iconName), text, parent);
	b->setProperty("role", "file");
	b->setIconSize(QSize(16, 16));
	b->setToolTip(text);
	return b;
}

} // namespace

TopBar::TopBar(QWidget *parent) : QWidget(parent)
{
	setObjectName(QStringLiteral("TopBar"));
	setAttribute(Qt::WA_StyledBackground);
	setFixedHeight(40);

	auto *l = new QHBoxLayout(this);
	l->setContentsMargins(14, 0, 10, 0);
	l->setSpacing(8);

	// ---- 로고 ----
	auto *logoIcon = new QLabel(this);
	logoIcon->setPixmap(theme::icon(QStringLiteral("logo"), theme::kAccent).pixmap(22, 22));
	l->addWidget(logoIcon);
	auto *goyo = new QLabel(QStringLiteral("GOYO"), this);
	goyo->setObjectName(QStringLiteral("LogoGoyo"));
	auto *studio = new QLabel(QStringLiteral("LIVE STUDIO"), this);
	studio->setObjectName(QStringLiteral("LogoStudio"));
	l->addWidget(goyo);
	l->addSpacing(2);
	l->addWidget(studio);

	l->addSpacing(10);
	auto *sep = new QLabel(QStringLiteral("|"), this);
	sep->setObjectName(QStringLiteral("TopSeparator"));
	l->addWidget(sep);
	l->addSpacing(6);

	// ---- 프로젝트 선택 ----
	project_ = new QToolButton(this);
	project_->setObjectName(QStringLiteral("ProjectSelector"));
	project_->setIcon(theme::icon(QStringLiteral("chevron-down")));
	project_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
	project_->setLayoutDirection(Qt::RightToLeft); // 화살표를 글자 오른쪽에
	project_->setPopupMode(QToolButton::InstantPopup);
	project_->setToolTip(QStringLiteral("최근 프로젝트"));
	projectMenu_ = new QMenu(project_);
	project_->setMenu(projectMenu_);
	l->addWidget(project_);
	setProjectName(QStringLiteral("새 프로젝트"), false);
	setRecentProjects({});
	l->addSpacing(14);

	// ---- 파일 버튼 ----
	auto *newBtn = fileButton(QStringLiteral("file-new"), QStringLiteral("새로 만들기"), this);
	auto *openBtn = fileButton(QStringLiteral("folder"), QStringLiteral("열기"), this);
	auto *saveBtn = fileButton(QStringLiteral("save"), QStringLiteral("저장"), this);
	auto *saveAsBtn = fileButton(QStringLiteral("save-as"), QStringLiteral("다른 이름으로"), this);
	for (QPushButton *b : {newBtn, openBtn, saveBtn, saveAsBtn}) {
		b->setFocusPolicy(Qt::NoFocus);
		l->addWidget(b);
	}
	connect(newBtn, &QPushButton::clicked, this, &TopBar::newRequested);
	connect(openBtn, &QPushButton::clicked, this, &TopBar::openRequested);
	connect(saveBtn, &QPushButton::clicked, this, &TopBar::saveRequested);
	connect(saveAsBtn, &QPushButton::clicked, this, &TopBar::saveAsRequested);

	l->addStretch(1);

	// ---- 리허설 토글 ----
	auto *rehearsal = new QPushButton(theme::icon(QStringLiteral("logo"), theme::kAccent),
					  QStringLiteral("리허설"), this);
	rehearsal->setObjectName(QStringLiteral("Rehearsal"));
	rehearsal->setIconSize(QSize(10, 10));
	rehearsal->setCheckable(true);
	rehearsal->setToolTip(QStringLiteral("리허설 모드 (이후 단계에서 구현)"));
	l->addWidget(rehearsal);
	l->addSpacing(16);

	// ---- 작업 탭 ----
	tabs_ = new QButtonGroup(this);
	tabs_->setExclusive(true);
	const QString tabNames[] = {QStringLiteral("제작"), QStringLiteral("송출"), QStringLiteral("오디오"),
				    QStringLiteral("리플레이")};
	for (int i = 0; i < 4; ++i) {
		auto *b = new QPushButton(tabNames[i], this);
		b->setProperty("role", "tab");
		b->setCheckable(true);
		if (i != 0)
			b->setToolTip(QStringLiteral("%1 화면 (이후 단계)").arg(tabNames[i]));
		tabs_->addButton(b, i);
		l->addWidget(b);
	}
	auto *settings = new QPushButton(theme::icon(QStringLiteral("gear")), QStringLiteral("설정"), this);
	settings->setProperty("role", "tab");
	settings->setCheckable(true);
	settings->setToolTip(QStringLiteral("설정 (이후 단계)"));
	tabs_->addButton(settings, 4);
	l->addWidget(settings);
	tabs_->button(0)->setChecked(true);

	// ---- 창 제어 ----
#ifndef Q_OS_MACOS
	// macOS는 시스템 제목 표시줄(신호등 버튼)을 그대로 쓴다. 다른 OS는 프레임 없는 창용 버튼
	l->addSpacing(12);
	const std::pair<const char *, const char *> controls[] = {
		{"minimize", "최소화"}, {"maximize", "최대화"}, {"close", "닫기"}};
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
		projectMenu_->addAction(QStringLiteral("최근 프로젝트 없음"))->setEnabled(false);
		return;
	}
	for (const QString &path : paths) {
		QAction *a = projectMenu_->addAction(QFileInfo(path).completeBaseName());
		a->setToolTip(path);
		connect(a, &QAction::triggered, this, [this, path]() { emit recentRequested(path); });
	}
}

void TopBar::mousePressEvent(QMouseEvent *event)
{
	// 빈 곳을 끌어 창 이동 (프레임 없는 창일 때)
	if (event->button() == Qt::LeftButton && window()->windowHandle() &&
	    (window()->windowFlags() & Qt::FramelessWindowHint))
		window()->windowHandle()->startSystemMove();
	QWidget::mousePressEvent(event);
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
