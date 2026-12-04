// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/BottomToolbar.h"

#include "core/Input.h"
#include "ui/InputTile.h"
#include "ui/Theme.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QToolButton>

namespace goyo::ui {

namespace {

using Kind = core::Input::Kind;

// 버튼 + 오른쪽 톱니를 한 덩어리로 (design.png의 툴바 항목 모양)
QWidget *toolGroup(QWidget *parent, const QIcon &icon, const QString &text, const QString &tooltip, bool gear,
		   bool extension = false)
{
	auto *box = new QWidget(parent);
	box->setObjectName(QStringLiteral("ToolGroup"));
	box->setAttribute(Qt::WA_StyledBackground);
	auto *l = new QHBoxLayout(box);
	l->setContentsMargins(0, 0, 0, 0);
	l->setSpacing(0);
	auto *b = new QPushButton(icon, text, box);
	b->setProperty("role", "tool");
	b->setIconSize(QSize(18, 18));
	b->setToolTip(tooltip);
	b->setEnabled(false);
	l->addWidget(b, 1);
	if (extension) {
		auto *tag = new QLabel(QStringLiteral("확장"), box);
		tag->setObjectName(QStringLiteral("ExtensionTag"));
		l->addWidget(tag);
		l->addSpacing(8);
	}
	if (gear) {
		auto *g = new QToolButton(box);
		g->setProperty("role", "toolGear");
		g->setIcon(theme::icon(QStringLiteral("gear")));
		g->setIconSize(QSize(16, 16));
		g->setEnabled(false);
		l->addWidget(g);
	}
	box->setEnabled(false);
	box->setToolTip(tooltip);
	return box;
}

} // namespace

void BottomToolbar::fillAddInputMenu(QMenu *menu, QObject *context, const std::function<void(int)> &onAdd)
{
	struct Item {
		Kind kind;
		QString text;
	};
	const Item items[] = {
		{Kind::Camera, QStringLiteral("카메라")},
		{Kind::Screen, QStringLiteral("화면 캡처")},
		{Kind::Media, QStringLiteral("미디어 파일…")},
		{Kind::Image, QStringLiteral("이미지…")},
		{Kind::Title, QStringLiteral("타이틀 (텍스트)")},
		{Kind::Srt, QStringLiteral("SRT 수신 (모바일·원격)")},
		{Kind::Audio, QStringLiteral("오디오 장치 (마이크·라인 입력)")},
		{Kind::Color, QStringLiteral("단색")},
	};
	for (const Item &it : items) {
		QAction *a = menu->addAction(theme::icon(kindIconName(int(it.kind))), it.text);
		const int kind = int(it.kind);
		QObject::connect(a, &QAction::triggered, context, [onAdd, kind]() { onAdd(kind); });
	}
	menu->addSeparator();
	QAction *browser = menu->addAction(QStringLiteral("브라우저 (이후 단계)"));
	browser->setEnabled(false);
}

BottomToolbar::BottomToolbar(QWidget *parent) : QWidget(parent)
{
	setObjectName(QStringLiteral("BottomToolbar"));
	auto *l = new QHBoxLayout(this);
	l->setContentsMargins(0, 0, 0, 0);
	l->setSpacing(10);

	// ---- 입력 추가 ▼ ----
	auto *add = new QToolButton(this);
	add->setObjectName(QStringLiteral("AddInput"));
	add->setText(QStringLiteral("입력 추가"));
	add->setIcon(theme::icon(QStringLiteral("plus"), Qt::white));
	add->setIconSize(QSize(18, 18));
	add->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
	add->setPopupMode(QToolButton::InstantPopup);
	add->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
	add->setMinimumWidth(164);
	auto *menu = new QMenu(add);
	fillAddInputMenu(menu, this, [this](int kind) { emit addInputRequested(kind); });
	add->setMenu(menu);
	l->addWidget(add);

	const QString later = QStringLiteral("%1 (이후 단계에서 구현)");
	l->addWidget(toolGroup(this, theme::icon(QStringLiteral("record")), QStringLiteral("녹화"),
			       later.arg(QStringLiteral("녹화")), true), 1);
	l->addWidget(toolGroup(this, theme::icon(QStringLiteral("broadcast")), QStringLiteral("방송 송출"),
			       later.arg(QStringLiteral("방송 송출")), true), 1);
	l->addWidget(toolGroup(this, theme::icon(QStringLiteral("monitor")), QStringLiteral("외부 출력"),
			       later.arg(QStringLiteral("외부 출력")), true), 1);
	l->addWidget(toolGroup(this, theme::icon(QStringLiteral("camera")), QStringLiteral("개별 녹화"),
			       QStringLiteral("개별 녹화 (확장 기능)"), false, true), 1);
	l->addWidget(toolGroup(this, theme::icon(QStringLiteral("replay")), QStringLiteral("리플레이"),
			       QStringLiteral("리플레이 (확장 기능)"), false, true), 1);
	l->addWidget(toolGroup(this, theme::icon(QStringLiteral("playlist")), QStringLiteral("플레이리스트"),
			       later.arg(QStringLiteral("플레이리스트")), true), 1);
	l->addWidget(toolGroup(this, theme::icon(QStringLiteral("text")), QStringLiteral("타이틀"),
			       later.arg(QStringLiteral("타이틀 편집")), true), 1);
	l->addWidget(toolGroup(this, theme::icon(QStringLiteral("macro")), QStringLiteral("매크로"),
			       later.arg(QStringLiteral("매크로")), true), 1);
}

} // namespace goyo::ui
