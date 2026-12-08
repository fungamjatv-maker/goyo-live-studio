// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/TransitionPanel.h"

#include "core/Input.h"
#include "core/Studio.h"
#include "ui/Prefs.h"


#include <algorithm>
#include <QDateTime>
#include <QFrame>
#include <QLabel>
#include <QGridLayout>
#include <QMenu>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QWidgetAction>
#include <QVBoxLayout>

#include <util/platform.h>

namespace goyo::ui {

namespace {

constexpr int kTBarPrecision = 1024;
constexpr int kButtonMin = 20;
constexpr int kTBarHeight = 44;
constexpr int kClockHeights[] = {60, 26}; // 보통, 한 줄

using Switcher = core::Switcher;

void repolish(QWidget *w)
{
	w->style()->unpolish(w);
	w->style()->polish(w);
}

} // namespace

TransitionPanel::TransitionPanel(core::Studio &studio, QWidget *parent) : QWidget(parent), studio_(studio)
{
	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(5);

	// ---- 현재 시간 (맨 위, 모니터 제목 줄 높이부터 시작) ----
	{
		nowBox_ = clockBox(QStringLiteral("NowBox"), nowPill_, nowTime_, 60);
		layout->addWidget(nowBox_); // ON AIR 칸과 같은 높이·간격
		nowPill_->setText(QStringLiteral("Time"));
		nowTime_->setToolTip(QStringLiteral("Current time of this computer"));
	}

	// 전환 단추는 모두 같은 높이. 자리가 넉넉하면 vMix 높이(35)까지 함께 커진다
	const auto addButton = [layout](QWidget *b) {
		b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
		b->setMinimumHeight(kButtonMin);
		b->setMaximumHeight(35);
		layout->addWidget(b, 100);
	};

	quickPlay_ = new QPushButton(QStringLiteral("Quick Play"), this);
	quickPlay_->setProperty("role", "transition");
	quickPlay_->setToolTip(QStringLiteral("Transition Preview to Output with the QuickPlay effect (Settings > Options)"));
	addButton(quickPlay_);

	cut_ = new QPushButton(QStringLiteral("Cut"), this);
	cut_->setProperty("role", "transition");
	cut_->setToolTip(QStringLiteral("Cut Preview to Output"));
	addButton(cut_);

	for (int i = 0; i < Switcher::kSlotCount; ++i) {
		QToolButton *b = splitButton(QString());
		b->setToolTip(QStringLiteral("Transition %1. Click the arrow to change the effect and duration").arg(i + 1));
		auto *menu = new QMenu(b);
		b->setMenu(menu);
		connect(menu, &QMenu::aboutToShow, this, [this, i]() { showSlotMenu(i); });
		connect(b, &QToolButton::clicked, this, [this, i]() { studio_.switcher().runSlot(i); });
		addButton(b);
		slots_[size_t(i)] = b;
	}

	ftb_ = new QPushButton(QStringLiteral("FTB"), this);
	ftb_->setObjectName(QStringLiteral("FTB"));
	ftb_->setProperty("role", "transition");
	ftb_->setToolTip(QStringLiteral("Fade To Black. Click again to return"));
	addButton(ftb_);

	// 번호 버튼 1~8: 프리뷰 입력을 그 오버레이로, 켜져 있으면 내림 (vMix Overlay 단추)
	overlayBox_ = new QWidget(this);
	auto *grid = new QGridLayout(overlayBox_);
	grid->setContentsMargins(0, 0, 0, 0);
	grid->setSpacing(3);
	for (int i = 0; i < 8; ++i) {
		auto *b = new QPushButton(QString::number(i + 1), overlayBox_);
		b->setProperty("role", "number");
		b->setToolTip(QStringLiteral("Overlay %1: show the Preview input, or turn off").arg(i + 1));
		grid->addWidget(b, i / 4, i % 4);
		numbers_[i] = b;
		connect(b, &QPushButton::clicked, this, [this, i]() {
			core::Overlays &o = studio_.overlays();
			if (o.input(i))
				o.hide(i);
			else if (core::Input *in = studio_.switcher().preview())
				o.show(i, in);
		});
	}
	layout->addWidget(overlayBox_);

	tbar_ = new QSlider(Qt::Horizontal, this);
	tbar_->setObjectName(QStringLiteral("TBar"));
	tbar_->setRange(0, kTBarPrecision);
	tbar_->setFixedHeight(kTBarHeight);
	tbar_->setPageStep(0); // 트랙 클릭으로 값이 튀지 않게 (끌어서만 조작)
	tbar_->setFocusPolicy(Qt::NoFocus);
	tbar_->setToolTip(QStringLiteral("T-Bar: drag for a manual transition"));
	layout->addWidget(tbar_);
	layout->addSpacing(3); // 손잡이가 아래 시계 칸에 닿지 않게

	layout->addStretch(1);

	// ---- ON AIR 송출 시간 (맨 아래, 모니터 아래 조작줄과 끝을 맞춤) ----
	onAirBox_ = clockBox(QStringLiteral("OnAirBox"), onAirPill_, onAirTime_, 60);
	layout->addWidget(onAirBox_);
	setOnAir(false, 0);

	auto *clock = new QTimer(this);
	clock->setInterval(200); // 초가 바뀌는 순간을 놓치지 않게 자주 보고, 글자는 바뀔 때만 갱신
	connect(clock, &QTimer::timeout, this, &TransitionPanel::tickClocks);
	clock->start();
	tickClocks();

	// ---- 동작 연결 ----
	connect(quickPlay_, &QPushButton::clicked, this, [this]() {
		studio_.switcher().quickPlay();
	});
	connect(cut_, &QPushButton::clicked, this, [this]() { studio_.switcher().cut(); });
	connect(ftb_, &QPushButton::clicked, this, [this]() {
		studio_.switcher().toggleFadeToBlack();
	});
	connect(tbar_, &QSlider::valueChanged, this, [this](int v) {
		studio_.switcher().setManualPosition(float(v) / float(kTBarPrecision));
	});
	connect(tbar_, &QSlider::sliderReleased, this, [this]() {
		Switcher &s = studio_.switcher();
		s.releaseManual();
		if (!s.isManualActive()) {
			tbar_->blockSignals(true);
			tbar_->setValue(0);
			tbar_->blockSignals(false);
		}
	});

	applyPrefs();
	refresh();
}

void TransitionPanel::applyPrefs()
{
	// vMix Settings > Options > Transition Display
	quickPlay_->setVisible(prefs::flag(prefs::kShowQuickPlay));
	for (int i = 1; i < Switcher::kSlotCount; ++i)
		slots_[size_t(i)]->setVisible(prefs::flag(prefs::kShowTransitions));
	ftb_->setVisible(prefs::flag(prefs::kShowFtb));
	overlayBox_->setVisible(prefs::flag(prefs::kShowOverlay));
	fitHeight();
}

void TransitionPanel::resizeEvent(QResizeEvent *event)
{
	QWidget::resizeEvent(event);
	fitHeight();
}

void TransitionPanel::fitHeight()
{
	const bool wantBar = prefs::flag(prefs::kShowTBar), wantClocks = prefs::flag(prefs::kShowClocks);
	int buttons = 1; // Cut과 첫 전환 단추는 늘 보인다
	for (const QWidget *b : std::initializer_list<const QWidget *>{quickPlay_, ftb_})
		buttons += !b->isHidden();
	for (const QToolButton *b : slots_)
		buttons += !b->isHidden();
	const auto need = [&](int spacing, bool bar, int clock) {
		return buttons * (kButtonMin + spacing) + (overlayBox_->isHidden() ? 0 : overlayBox_->sizeHint().height() + spacing) +
		       (bar ? kTBarHeight + spacing : 0) + 3 + (clock > 0 ? 2 * (clock + spacing) : 0);
	};
	const int h = height();
	const int level = need(5, wantBar, kClockHeights[0]) <= h ? 0 : 1;
	const int spacing = level == 0 ? 5 : 3;
	const bool clocks = wantClocks && need(spacing, wantBar, kClockHeights[level]) <= h;
	layout()->setSpacing(spacing);
	tbar_->setVisible(wantBar && need(spacing, true, 0) <= h);
	nowBox_->setVisible(clocks);
	onAirBox_->setVisible(clocks);
	if (level == clockLevel_)
		return;
	clockLevel_ = level;
	for (QFrame *box : {nowBox_, onAirBox_}) {
		box->setFixedHeight(kClockHeights[level]);
		box->layout()->setContentsMargins(4, level ? 0 : 5, 4, level ? 0 : 3);
	}
	nowPill_->setVisible(level == 0);
	onAirPill_->setVisible(level == 0);
}

QToolButton *TransitionPanel::splitButton(const QString &text)
{
	auto *b = new QToolButton(this);
	b->setText(text);
	b->setProperty("role", "transition");
	b->setPopupMode(QToolButton::MenuButtonPopup);
	b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	b->setToolButtonStyle(Qt::ToolButtonTextOnly);
	return b;
}

void TransitionPanel::showSlotMenu(int slot)
{
	QMenu *menu = slots_[size_t(slot)]->menu();
	menu->clear();
	const Switcher::Slot now = studio_.switcher().slot(slot);
	for (core::TransitionEffect e : core::transitions::menu(true, false)) {
		QAction *a = menu->addAction(QString::fromUtf8(core::transitions::label(e)));
		a->setCheckable(true);
		a->setChecked(e == now.effect);
		connect(a, &QAction::triggered, this, [this, slot, e]() {
			studio_.switcher().setSlot(slot, {e, studio_.switcher().slot(slot).ms});
			emit edited();
		});
	}
	menu->addSeparator();
	auto *box = new QWidget(menu);
	auto *v = new QVBoxLayout(box);
	v->setContentsMargins(10, 4, 10, 6);
	v->setSpacing(4);
	auto *label = new QLabel(QStringLiteral("<b>Duration Milliseconds</b>"), box);
	v->addWidget(label);
	auto *ms = new QSpinBox(box);
	ms->setRange(1, 60000);
	ms->setSingleStep(100);
	ms->setValue(now.ms);
	ms->setObjectName(QStringLiteral("SlotDuration"));
	v->addWidget(ms);
	connect(ms, &QSpinBox::valueChanged, this, [this, slot](int value) {
		studio_.switcher().setSlot(slot, {studio_.switcher().slot(slot).effect, value});
		emit edited();
	});
	auto *wa = new QWidgetAction(menu);
	wa->setDefaultWidget(box);
	menu->addAction(wa);
}

void TransitionPanel::refresh()
{
	Switcher &s = studio_.switcher();
	const bool busy = s.isTransitioning();
	const bool hasPreview = s.preview() != nullptr;

	quickPlay_->setEnabled(!busy && hasPreview);
	cut_->setEnabled(!busy && hasPreview);
	for (int i = 0; i < Switcher::kSlotCount; ++i) {
		const auto effect = s.slot(i).effect;
		slots_[size_t(i)]->setText(QString::fromUtf8(core::transitions::label(effect)));
		// 효과를 못 쓰는 Stinger여도 ▾는 열 수 있어야 하므로 단추는 끄지 않는다
		slots_[size_t(i)]->setProperty("dim", busy || !hasPreview || !s.isEffectAvailable(effect));
	}
	ftb_->setEnabled(!busy || s.isBlack());
	// 체크 버튼 대신 속성으로 상태 표시 (상태의 원본은 Switcher)
	const bool black = s.isBlack();
	if (ftb_->property("active").toBool() != black) {
		ftb_->setProperty("active", black);
		repolish(ftb_);
	}

	for (int i = 0; i < 8; ++i) {
		QPushButton *b = numbers_[i];
		const bool on = studio_.overlays().input(i) != nullptr;
		b->setEnabled(on || hasPreview);
		const char *state = on ? "program" : "";
		if (b->property("state").toString() != QLatin1String(state)) {
			b->setProperty("state", state);
			repolish(b);
		}
	}

	// 전환이 끝나면 T-bar를 처음 위치로
	if (!s.isManualActive() && !tbar_->isSliderDown() && tbar_->value() != 0) {
		tbar_->blockSignals(true);
		tbar_->setValue(0);
		tbar_->blockSignals(false);
	}
}

QFrame *TransitionPanel::clockBox(const QString &objectName, QLabel *&pill, QLabel *&time, int height)
{
	auto *box = new QFrame(this);
	box->setObjectName(objectName);
	box->setProperty("clockBox", true);
	box->setFixedHeight(height);
	auto *v = new QVBoxLayout(box);
	v->setContentsMargins(4, 5, 4, 3);
	v->setSpacing(0);

	pill = new QLabel(box);
	pill->setObjectName(QStringLiteral("ClockPill"));
	pill->setAlignment(Qt::AlignCenter);
	pill->setFixedSize(72, 17);
	v->addWidget(pill, 0, Qt::AlignHCenter);
	v->addStretch(1);

	time = new QLabel(QStringLiteral("00:00:00"), box);
	time->setObjectName(QStringLiteral("ClockTime"));
	time->setAlignment(Qt::AlignCenter);
	QFont f = time->font();
	f.setPixelSize(22);
	f.setWeight(QFont::Bold);
	f.setFeature(QFont::Tag("tnum"), 1); // 숫자 폭을 같게 해서 초가 바뀔 때 글자가 흔들리지 않게
	time->setFont(f);
	v->addWidget(time);
	return box;
}

void TransitionPanel::setOnAir(bool live, int64_t startedNs)
{
	const bool changed = live != onAir_ || !onAirBox_->property("live").isValid();
	onAir_ = live;
	onAirSinceNs_ = live ? startedNs : 0;
	if (changed) {
		onAirPill_->setText(live ? QStringLiteral("● ON AIR") : QStringLiteral("OFF AIR"));
		onAirBox_->setToolTip(live ? QStringLiteral("Streaming: time since the start")
					   : QStringLiteral("Not streaming"));
		onAirBox_->setProperty("live", live);
		for (QWidget *w : {static_cast<QWidget *>(onAirBox_), static_cast<QWidget *>(onAirPill_),
				   static_cast<QWidget *>(onAirTime_)})
			repolish(w);
	}
	tickClocks();
}

void TransitionPanel::tickClocks()
{
	const QString now = QTime::currentTime().toString(QStringLiteral("HH:mm:ss"));
	if (nowTime_->text() != now)
		nowTime_->setText(now);

	QString elapsed = QStringLiteral("00:00:00");
	if (onAir_ && onAirSinceNs_ > 0) {
		const int64_t sec = std::max<int64_t>(0, (int64_t(os_gettime_ns()) - onAirSinceNs_) / 1000000000);
		elapsed = QStringLiteral("%1:%2:%3")
				  .arg(sec / 3600, 2, 10, QLatin1Char('0'))
				  .arg((sec / 60) % 60, 2, 10, QLatin1Char('0'))
				  .arg(sec % 60, 2, 10, QLatin1Char('0'));
	}
	if (onAirTime_->text() != elapsed)
		onAirTime_->setText(elapsed);
}

} // namespace goyo::ui
