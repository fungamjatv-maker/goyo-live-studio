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

// 동작하는 툴바 항목: 버튼 [+ ▼] + 톱니
QWidget *activeGroup(QWidget *parent, const QIcon &icon, const QString &text, QPushButton *&button, QToolButton *&gear,
		     QToolButton **drop = nullptr)
{
	auto *box = new QWidget(parent);
	box->setObjectName(QStringLiteral("ToolGroup"));
	box->setAttribute(Qt::WA_StyledBackground);
	auto *l = new QHBoxLayout(box);
	l->setContentsMargins(1, 1, 1, 1); // 테두리 안쪽
	l->setSpacing(0);
	// vMix처럼 톱니가 왼쪽
	gear = new QToolButton(box);
	gear->setProperty("role", "toolGear");
	gear->setIcon(theme::icon(QStringLiteral("gear"), Qt::white));
	gear->setIconSize(QSize(13, 13));
	gear->setFocusPolicy(Qt::NoFocus);
	gear->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
	l->addWidget(gear);
	button = new QPushButton(icon, text, box);
	button->setProperty("role", "tool");
	button->setIconSize(QSize(14, 14));
	button->setFocusPolicy(Qt::NoFocus);
	button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
	l->addWidget(button, 1);
	if (drop) {
		*drop = new QToolButton(box);
		(*drop)->setProperty("role", "toolDrop");
		(*drop)->setIcon(theme::icon(QStringLiteral("chevron-down")));
		(*drop)->setIconSize(QSize(10, 10));
		(*drop)->setPopupMode(QToolButton::InstantPopup);
		(*drop)->setFocusPolicy(Qt::NoFocus);
		(*drop)->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
		l->addWidget(*drop);
	}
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

void BottomToolbar::setIsoState(const QString &text, const QString &tone, const QString &tooltip)
{
	iso_->setText(text);
	iso_->setToolTip(tooltip);
	setTone(iso_, tone);
}

void BottomToolbar::setMacroState(const QString &tone, const QString &tooltip)
{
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

void BottomToolbar::setVerticalState(const QString &text, const QString &tone, const QString &tooltip)
{
	if (vertical_->text() == text && vertical_->property("tone").toString() == tone && vertical_->toolTip() == tooltip)
		return;
	vertical_->setText(text);
	vertical_->setToolTip(tooltip);
	setTone(vertical_, tone);
}

void BottomToolbar::setSpeedState(const QString &text, const QString &tone, const QString &tooltip)
{
	if (!speed_ || (speed_->text() == text && speed_->property("tone").toString() == tone && speed_->toolTip() == tooltip))
		return;
	speed_->setText(text);
	speed_->setToolTip(tooltip);
	setTone(speed_, tone);
}

void BottomToolbar::setStreamDestinations(const QStringList &states, const QStringList &tooltips)
{
	for (int i = 0; i < 4; ++i) {
		const QString st = i < states.size() ? states[i] : QString();
		streamDest_[i]->setVisible(!st.isEmpty());
		streamDest_[i]->setToolTip(i < tooltips.size() ? tooltips[i] : QString());
		setTone(streamDest_[i], st);
	}
}

void BottomToolbar::setExternalState(const QString &text, const QString &tone, const QString &tooltip)
{
	external_->setText(text);
	external_->setToolTip(tooltip);
	setTone(external_, tone);
}

BottomToolbar::BottomToolbar(QWidget *parent) : QWidget(parent)
{
	setObjectName(QStringLiteral("BottomToolbar"));
	setAttribute(Qt::WA_StyledBackground);
	auto *l = new QHBoxLayout(this);
	l->setContentsMargins(6, 5, 6, 5);
	l->setSpacing(4);

	// ---- 입력 추가: vMix처럼 "입력 선택" 창을 연다 (D-061) ----
	auto *add = new QToolButton(this);
	add->setObjectName(QStringLiteral("AddInput"));
	add->setText(QStringLiteral("Add Input"));
	add->setIcon(theme::icon(QStringLiteral("plus"), Qt::white));
	add->setIconSize(QSize(14, 14));
	add->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
	add->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
	add->setMinimumWidth(120);
	add->setPopupMode(QToolButton::MenuButtonPopup);
	addMenu_ = new QMenu(add);
	add->setMenu(addMenu_);
	connect(add, &QToolButton::clicked, this, &BottomToolbar::addInputDialogRequested);
	l->addWidget(add);

	QToolButton *recordGear = nullptr;
	l->addWidget(activeGroup(this, theme::icon(QStringLiteral("record")), QStringLiteral("Record"), record_, recordGear), 1);
	record_->setObjectName(QStringLiteral("RecordButton"));
	recordGear->setToolTip(QStringLiteral("Recording Setup"));
	connect(record_, &QPushButton::clicked, this, &BottomToolbar::recordClicked);
	connect(recordGear, &QToolButton::clicked, this, &BottomToolbar::recordSettingsRequested);

	// ---- 외부 출력 (7단계): 누르면 설정에서 켠 출력(전체화면·DeckLink)을 함께 켜고 끈다 ----
	QToolButton *externalGear = nullptr;
	QToolButton *externalDrop = nullptr;
	l->addWidget(activeGroup(this, theme::icon(QStringLiteral("monitor")), QStringLiteral("External"), external_,
				 externalGear, &externalDrop),
		     1);
	external_->setObjectName(QStringLiteral("ExternalButton"));
	externalMenu_ = new QMenu(externalDrop);
	externalDrop->setMenu(externalMenu_);
	externalDrop->setToolTip(QStringLiteral("Turn individual outputs on or off"));
	externalGear->setToolTip(QStringLiteral("External Output Settings"));
	connect(external_, &QPushButton::clicked, this, &BottomToolbar::externalClicked);
	connect(externalGear, &QToolButton::clicked, this, &BottomToolbar::externalSettingsRequested);
	QToolButton *streamGear = nullptr;
	QToolButton *streamDrop = nullptr;
	QWidget *streamGroup = activeGroup(this, theme::icon(QStringLiteral("broadcast")), QStringLiteral("Stream"), stream_,
					   streamGear, &streamDrop);
	{
		// 목적지 1~4 단추: 큰 버튼은 모두 시작·정지, 번호 단추는 그 목적지만 (vMix 개별 송출)
		auto *gl = static_cast<QHBoxLayout *>(streamGroup->layout());
		auto *dests = new QWidget(streamGroup);
		auto *dl = new QHBoxLayout(dests);
		dl->setContentsMargins(3, 0, 3, 0);
		dl->setSpacing(2);
		for (int i = 0; i < 4; ++i) {
			streamDest_[i] = new QPushButton(QString::number(i + 1), dests);
			streamDest_[i]->setObjectName(QStringLiteral("StreamDestMini"));
			streamDest_[i]->setFixedSize(20, 20);
			streamDest_[i]->setFocusPolicy(Qt::NoFocus);
			streamDest_[i]->hide();
			dl->addWidget(streamDest_[i]);
			connect(streamDest_[i], &QPushButton::clicked, this, [this, i]() { emit streamDestinationClicked(i); });
		}
		gl->insertWidget(gl->count() - 1, dests);
	}
	l->addWidget(streamGroup, 1);
	stream_->setObjectName(QStringLiteral("StreamButton"));
	// ---- 세로 화면 (D-113): 송출 바로 옆에 눈에 띄게 ----
	// 단추 = 세로 목적지 송출 시작 · 정지, 톱니 = 세로 화면 창 (다른 단추들과 같은 모양)
	QToolButton *verticalGear = nullptr;
	l->addWidget(activeGroup(this, QIcon(), QStringLiteral("9:16  Vertical"), vertical_, verticalGear), 1);
	vertical_->setObjectName(QStringLiteral("VerticalButton"));
	vertical_->setMinimumWidth(130);
	vertical_->setCursor(Qt::PointingHandCursor);
	vertical_->setToolTip(QStringLiteral("Start or stop the vertical (9:16) destinations"));
	verticalGear->setToolTip(QStringLiteral("Vertical Canvas Settings (layout, chat, destinations)"));
	connect(vertical_, &QPushButton::clicked, this, &BottomToolbar::verticalClicked);
	connect(verticalGear, &QToolButton::clicked, this, &BottomToolbar::verticalRequested);
	streamMenu_ = new QMenu(streamDrop);
	streamDrop->setMenu(streamMenu_);
	streamDrop->setToolTip(QStringLiteral("Start All Streams, start or stop each destination, view status"));
	streamGear->setToolTip(QStringLiteral("Streaming Settings"));
	connect(stream_, &QPushButton::clicked, this, &BottomToolbar::streamClicked);
	connect(streamGear, &QToolButton::clicked, this, &BottomToolbar::streamSettingsRequested);
	// ---- 개별 녹화 (ISO, D-048): 누르면 고른 입력을 모두 따로 녹화·정지, 톱니로 입력 고르기 ----
	QToolButton *isoGear = nullptr;
	l->addWidget(activeGroup(this, theme::icon(QStringLiteral("camera")), QStringLiteral("MultiCorder"), iso_, isoGear), 1);
	iso_->setObjectName(QStringLiteral("IsoButton"));
	isoGear->setToolTip(QStringLiteral("MultiCorder Settings (select inputs to record)"));
	connect(iso_, &QPushButton::clicked, this, &BottomToolbar::isoClicked);
	connect(isoGear, &QToolButton::clicked, this, &BottomToolbar::isoSettingsRequested);
	// ---- 플레이리스트 (9단계): 누르면 시작·정지, 톱니로 플레이리스트 창 ----
	QToolButton *playlistGear = nullptr;
	l->addWidget(activeGroup(this, theme::icon(QStringLiteral("playlist")), QStringLiteral("PlayList"), playlist_,
				 playlistGear),
		     1);
	playlist_->setObjectName(QStringLiteral("PlaylistButton"));
	playlistGear->setToolTip(QStringLiteral("PlayList Window"));
	connect(playlist_, &QPushButton::clicked, this, &BottomToolbar::playlistClicked);
	connect(playlistGear, &QToolButton::clicked, this, &BottomToolbar::playlistSettingsRequested);
	// ---- 소셜 (vMix Social, D-107): 누르면 소셜 창 (댓글 골라 자막으로) ----
	QToolButton *socialGear = nullptr;
	QPushButton *social = nullptr;
	l->addWidget(activeGroup(this, theme::icon(QStringLiteral("chat")), QStringLiteral("Social"), social, socialGear), 1);
	social->setObjectName(QStringLiteral("SocialButton"));
	social->setToolTip(QStringLiteral("Social: pick YouTube comments and show them on a title"));
	socialGear->setToolTip(QStringLiteral("Social Window"));
	connect(social, &QPushButton::clicked, this, &BottomToolbar::socialRequested);
	connect(socialGear, &QToolButton::clicked, this, &BottomToolbar::socialRequested);
	// ---- 인터넷 속도 (D-116): 누르면 속도 측정 창. 방송 중 인터넷이 모자라면 색이 바뀐다 ----
	QToolButton *speedGear = nullptr;
	l->addWidget(activeGroup(this, theme::icon(QStringLiteral("globe")), QStringLiteral("Speed Test"), speed_, speedGear), 1);
	speed_->setObjectName(QStringLiteral("SpeedButton"));
	speed_->setToolTip(QStringLiteral("Test the upload speed and get the recommended quality for each destination"));
	speedGear->setToolTip(QStringLiteral("Internet Speed Test"));
	connect(speed_, &QPushButton::clicked, this, &BottomToolbar::speedTestRequested);
	connect(speedGear, &QToolButton::clicked, this, &BottomToolbar::speedTestRequested);
	// ---- 오른쪽 (vMix): Overlay · ☰ · Statistics · Shortcuts · Snapshot · Lock (D-067) ----
	l->addStretch(1);
	auto *overlay = new QPushButton(QStringLiteral("Overlay"), this);
	overlay->setProperty("role", "corner");
	overlay->setFocusPolicy(Qt::NoFocus);
	overlay->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
	overlay->setToolTip(QStringLiteral("Overlay Settings"));
	l->addWidget(overlay);
	connect(overlay, &QPushButton::clicked, this, &BottomToolbar::overlaySettingsRequested);
	const auto corner = [this, l](const char *icon, const QString &tip) {
		auto *b = new QPushButton(theme::icon(QString::fromLatin1(icon), Qt::white), QString(), this);
		b->setProperty("role", "corner");
		b->setIconSize(QSize(15, 15));
		b->setFocusPolicy(Qt::NoFocus);
		b->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
		b->setFixedWidth(30);
		b->setToolTip(tip);
		l->addWidget(b);
		return b;
	};
	auto *tools = corner("menu", QStringLiteral("Tools"));
	toolsMenu_ = new QMenu(tools);
	connect(tools, &QPushButton::clicked, this, [this, tools]() {
		// aboutToShow에서 채우므로 크기는 채운 뒤에 안다
		emit toolsMenu_->aboutToShow();
		const QSize size = toolsMenu_->sizeHint();
		const QPoint corner = tools->mapToGlobal(QPoint(tools->width(), 0));
		toolsMenu_->popup(corner - QPoint(size.width(), size.height()));
	});
	connect(corner("stats", QStringLiteral("Statistics")), &QPushButton::clicked, this, &BottomToolbar::statisticsRequested);
	macro_ = corner("grid", QStringLiteral("Shortcuts"));
	macro_->setObjectName(QStringLiteral("MacroButton"));
	connect(macro_, &QPushButton::clicked, this, [this]() { emit macroClicked(macro_->mapToGlobal(QPoint(0, 0))); });
	connect(corner("snapshot", QStringLiteral("Create a snapshot of the Output")), &QPushButton::clicked, this,
		&BottomToolbar::snapshotRequested);
	lock_ = corner("lock", QStringLiteral("Lock the window to prevent accidental clicks"));
	lock_->setCheckable(true);
	connect(lock_, &QPushButton::toggled, this, &BottomToolbar::lockToggled);
}

} // namespace goyo::ui
