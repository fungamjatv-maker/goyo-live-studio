// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/BottomToolbar.h"

#include "core/Input.h"
#include "ui/InputTile.h"
#include "ui/Theme.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QStyle>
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

// 동작하는 툴바 항목: 버튼 [+ ▼] + 톱니
QWidget *activeGroup(QWidget *parent, const QIcon &icon, const QString &text, QPushButton *&button, QToolButton *&gear,
		     QToolButton **drop = nullptr)
{
	auto *box = new QWidget(parent);
	box->setObjectName(QStringLiteral("ToolGroup"));
	box->setAttribute(Qt::WA_StyledBackground);
	auto *l = new QHBoxLayout(box);
	l->setContentsMargins(0, 0, 0, 0);
	l->setSpacing(0);
	button = new QPushButton(icon, text, box);
	button->setProperty("role", "tool");
	button->setIconSize(QSize(18, 18));
	button->setFocusPolicy(Qt::NoFocus);
	l->addWidget(button, 1);
	if (drop) {
		*drop = new QToolButton(box);
		(*drop)->setProperty("role", "toolDrop");
		(*drop)->setIcon(theme::icon(QStringLiteral("chevron-down")));
		(*drop)->setIconSize(QSize(12, 12));
		(*drop)->setPopupMode(QToolButton::InstantPopup);
		(*drop)->setFocusPolicy(Qt::NoFocus);
		l->addWidget(*drop);
	}
	gear = new QToolButton(box);
	gear->setProperty("role", "toolGear");
	gear->setIcon(theme::icon(QStringLiteral("gear")));
	gear->setIconSize(QSize(16, 16));
	gear->setFocusPolicy(Qt::NoFocus);
	l->addWidget(gear);
	return box;
}

void setTone(QWidget *w, const QString &tone)
{
	if (w->property("tone").toString() == tone)
		return;
	w->setProperty("tone", tone);
	w->style()->unpolish(w);
	w->style()->polish(w);
}

} // namespace

void BottomToolbar::setRecordState(const QString &text, const QString &tone, const QString &tooltip)
{
	record_->setText(text);
	record_->setToolTip(tooltip);
	setTone(record_, tone);
}

void BottomToolbar::setMacroState(const QString &text, const QString &tone, const QString &tooltip)
{
	macro_->setText(text);
	macro_->setToolTip(tooltip);
	setTone(macro_, tone);
}

void BottomToolbar::setPlaylistState(const QString &text, const QString &tone, const QString &tooltip)
{
	playlist_->setText(text);
	playlist_->setToolTip(tooltip);
	setTone(playlist_, tone);
}

void BottomToolbar::setStreamState(const QString &text, const QString &tone, const QString &tooltip)
{
	stream_->setText(text);
	stream_->setToolTip(tooltip);
	setTone(stream_, tone);
}

void BottomToolbar::setExternalState(const QString &text, const QString &tone, const QString &tooltip)
{
	external_->setText(text);
	external_->setToolTip(tooltip);
	setTone(external_, tone);
}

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
		{Kind::Template, QStringLiteral("자막 템플릿…")},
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
	{
		QAction *a = menu->addAction(theme::icon(kindIconName(int(Kind::SyncTest))),
					     QStringLiteral("싱크 테스트 (플래시·비프)"));
		QObject::connect(a, &QAction::triggered, context, [onAdd]() { onAdd(int(Kind::SyncTest)); });
	}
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

	QToolButton *recordGear = nullptr;
	l->addWidget(activeGroup(this, theme::icon(QStringLiteral("record")), QStringLiteral("녹화"), record_, recordGear), 1);
	record_->setObjectName(QStringLiteral("RecordButton"));
	recordGear->setToolTip(QStringLiteral("녹화 설정"));
	connect(record_, &QPushButton::clicked, this, &BottomToolbar::recordClicked);
	connect(recordGear, &QToolButton::clicked, this, &BottomToolbar::recordSettingsRequested);

	QToolButton *streamGear = nullptr;
	QToolButton *streamDrop = nullptr;
	l->addWidget(activeGroup(this, theme::icon(QStringLiteral("broadcast")), QStringLiteral("방송 송출"), stream_,
				 streamGear, &streamDrop),
		     1);
	stream_->setObjectName(QStringLiteral("StreamButton"));
	streamMenu_ = new QMenu(streamDrop);
	streamDrop->setMenu(streamMenu_);
	streamDrop->setToolTip(QStringLiteral("채널별 송출"));
	streamGear->setToolTip(QStringLiteral("송출 설정"));
	connect(stream_, &QPushButton::clicked, this, &BottomToolbar::streamClicked);
	connect(streamGear, &QToolButton::clicked, this, &BottomToolbar::streamSettingsRequested);
	// ---- 외부 출력 (7단계): 누르면 설정에서 켠 출력(전체화면·DeckLink)을 함께 켜고 끈다 ----
	QToolButton *externalGear = nullptr;
	QToolButton *externalDrop = nullptr;
	l->addWidget(activeGroup(this, theme::icon(QStringLiteral("monitor")), QStringLiteral("외부 출력"), external_,
				 externalGear, &externalDrop),
		     1);
	external_->setObjectName(QStringLiteral("ExternalButton"));
	externalMenu_ = new QMenu(externalDrop);
	externalDrop->setMenu(externalMenu_);
	externalDrop->setToolTip(QStringLiteral("출력별 켜기·끄기"));
	externalGear->setToolTip(QStringLiteral("외부 출력 설정"));
	connect(external_, &QPushButton::clicked, this, &BottomToolbar::externalClicked);
	connect(externalGear, &QToolButton::clicked, this, &BottomToolbar::externalSettingsRequested);
	l->addWidget(toolGroup(this, theme::icon(QStringLiteral("camera")), QStringLiteral("개별 녹화"),
			       QStringLiteral("개별 녹화 (확장 기능)"), false, true), 1);
	l->addWidget(toolGroup(this, theme::icon(QStringLiteral("replay")), QStringLiteral("리플레이"),
			       QStringLiteral("리플레이 (확장 기능)"), false, true), 1);
	// ---- 플레이리스트 (9단계): 누르면 시작·정지, 톱니로 플레이리스트 창 ----
	QToolButton *playlistGear = nullptr;
	l->addWidget(activeGroup(this, theme::icon(QStringLiteral("playlist")), QStringLiteral("플레이리스트"), playlist_,
				 playlistGear),
		     1);
	playlist_->setObjectName(QStringLiteral("PlaylistButton"));
	playlistGear->setToolTip(QStringLiteral("플레이리스트 창"));
	connect(playlist_, &QPushButton::clicked, this, &BottomToolbar::playlistClicked);
	connect(playlistGear, &QToolButton::clicked, this, &BottomToolbar::playlistSettingsRequested);
	// ---- 타이틀 (8단계): 누르면 자막 편집, ▼ 자막 입력 목록·새 자막 ----
	QToolButton *titleGear = nullptr;
	QToolButton *titleDrop = nullptr;
	QPushButton *title = nullptr;
	l->addWidget(activeGroup(this, theme::icon(QStringLiteral("text")), QStringLiteral("타이틀"), title, titleGear,
				 &titleDrop),
		     1);
	title->setToolTip(QStringLiteral("자막 편집 (프리뷰의 자막, 없으면 새 자막 템플릿)"));
	titleMenu_ = new QMenu(titleDrop);
	titleDrop->setMenu(titleMenu_);
	titleDrop->setToolTip(QStringLiteral("자막 입력 고르기"));
	titleGear->setToolTip(QStringLiteral("새 자막 템플릿"));
	connect(title, &QPushButton::clicked, this, &BottomToolbar::titleClicked);
	connect(titleGear, &QToolButton::clicked, this, [this]() { emit addInputRequested(int(Kind::Template)); });
	// ---- 매크로 (10단계): 누르면 매크로 목록(실행), 톱니로 매크로 창 ----
	QToolButton *macroGear = nullptr;
	l->addWidget(activeGroup(this, theme::icon(QStringLiteral("macro")), QStringLiteral("매크로"), macro_, macroGear), 1);
	macro_->setObjectName(QStringLiteral("MacroButton"));
	macroGear->setToolTip(QStringLiteral("매크로 창"));
	connect(macro_, &QPushButton::clicked, this,
		[this]() { emit macroClicked(macro_->mapToGlobal(QPoint(0, 0))); });
	connect(macroGear, &QToolButton::clicked, this, &BottomToolbar::macroSettingsRequested);
}

} // namespace goyo::ui
