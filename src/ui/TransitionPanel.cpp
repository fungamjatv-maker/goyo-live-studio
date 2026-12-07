// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/TransitionPanel.h"

#include "core/Input.h"
#include "core/Studio.h"

#include <QActionGroup>

#include <algorithm>
#include <QComboBox>
#include <QDateTime>
#include <QFrame>
#include <QLabel>
#include <QGridLayout>
#include <QMenu>
#include <QPushButton>
#include <QSlider>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <util/platform.h>

namespace goyo::ui {

namespace {

constexpr int kTBarPrecision = 1024;
constexpr int kDurations[] = {100, 200, 300, 500, 750, 1000, 1500, 2000, 3000};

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
	layout->setSpacing(4);

	Switcher &sw = studio_.switcher();

	// ---- 현재 시간 (맨 위, 모니터 제목 줄 높이부터 시작) ----
	{
		QLabel *pill = nullptr;
		layout->addWidget(clockBox(QStringLiteral("NowBox"), pill, nowTime_, 66)); // ON AIR 칸과 같은 높이·간격
		pill->setText(QStringLiteral("Time"));
		nowTime_->setToolTip(QStringLiteral("Current time of this computer"));
	}

	// QUICK PLAY: 마지막으로 고른 효과(FADE/WIPE)로 자동 전환
	quickPlay_ = new QPushButton(QStringLiteral("Quick Play"), this);
	quickPlay_->setProperty("role", "transition");
	quickPlay_->setToolTip(QStringLiteral("Transition with the last used effect"));
	layout->addWidget(quickPlay_);

	cut_ = new QPushButton(QStringLiteral("Cut"), this);
	cut_->setProperty("role", "transition");
	cut_->setToolTip(QStringLiteral("Cut Preview to Output"));
	layout->addWidget(cut_);

	// FADE ▼
	fade_ = splitButton(QStringLiteral("Fade"));
	{
		auto *menu = new QMenu(fade_);
		auto *group = new QActionGroup(menu);
		auto *cross = menu->addAction(QStringLiteral("Cross Fade"));
		auto *black = menu->addAction(QStringLiteral("Fade through Black"));
		for (QAction *a : {cross, black}) {
			a->setCheckable(true);
			group->addAction(a);
		}
		cross->setChecked(true);
		connect(cross, &QAction::triggered, this, [this]() {
			studio_.switcher().setFadeStyle(Switcher::FadeStyle::CrossFade);
		});
		connect(black, &QAction::triggered, this, [this]() {
			studio_.switcher().setFadeStyle(Switcher::FadeStyle::ThroughBlack);
		});
		fade_->setMenu(menu);
	}
	layout->addWidget(fade_);

	// MERGE ▼ (이후 단계)
	merge_ = splitButton(QStringLiteral("Merge"));
	merge_->setEnabled(false);
	merge_->setToolTip(QStringLiteral("Merge (not available yet)"));
	layout->addWidget(merge_);

	// WIPE ▼
	wipe_ = splitButton(QStringLiteral("Wipe"));
	{
		auto *menu = new QMenu(wipe_);
		auto *group = new QActionGroup(menu);
		const std::pair<QString, Switcher::WipeStyle> styles[] = {
			{QStringLiteral("Left to Right"), Switcher::WipeStyle::LeftToRight},
			{QStringLiteral("Top to Bottom"), Switcher::WipeStyle::TopToBottom},
			{QStringLiteral("Diagonal"), Switcher::WipeStyle::Diagonal},
			{QStringLiteral("Iris"), Switcher::WipeStyle::Iris},
		};
		for (const auto &[label, style] : styles) {
			QAction *a = menu->addAction(label);
			a->setCheckable(true);
			a->setChecked(style == sw.wipeStyle());
			group->addAction(a);
			const Switcher::WipeStyle s = style;
			connect(a, &QAction::triggered, this, [this, s]() { studio_.switcher().setWipeStyle(s); });
		}
		wipe_->setMenu(menu);
	}
	layout->addWidget(wipe_);

	ftb_ = new QPushButton(QStringLiteral("FTB"), this);
	ftb_->setObjectName(QStringLiteral("FTB"));
	ftb_->setProperty("role", "transition");
	ftb_->setToolTip(QStringLiteral("Fade To Black. Click again to return"));
	layout->addWidget(ftb_);

	duration_ = new QComboBox(this);
	for (int ms : kDurations)
		duration_->addItem(QStringLiteral("%1 ms").arg(ms), ms);
	duration_->setCurrentIndex(duration_->findData(sw.durationMs()));
	duration_->setToolTip(QStringLiteral("Duration"));
	layout->addWidget(duration_);

	layout->addSpacing(4);

	// 번호 버튼 1~8: 해당 입력을 프리뷰로
	auto *grid = new QGridLayout();
	grid->setSpacing(3);
	for (int i = 0; i < 8; ++i) {
		auto *b = new QPushButton(QString::number(i + 1), this);
		b->setProperty("role", "number");
		b->setToolTip(QStringLiteral("Preview input %1").arg(i + 1));
		grid->addWidget(b, i / 4, i % 4);
		numbers_[i] = b;
		connect(b, &QPushButton::clicked, this, [this, i]() {
			if (core::Input *in = studio_.inputByNumber(i + 1))
				studio_.switcher().setPreview(in);
		});
	}
	layout->addLayout(grid);

	layout->addSpacing(2);
	tbar_ = new QSlider(Qt::Horizontal, this);
	tbar_->setObjectName(QStringLiteral("TBar"));
	tbar_->setRange(0, kTBarPrecision);
	tbar_->setFixedHeight(44);
	tbar_->setPageStep(0); // 트랙 클릭으로 값이 튀지 않게 (끌어서만 조작)
	tbar_->setFocusPolicy(Qt::NoFocus);
	tbar_->setToolTip(QStringLiteral("T-Bar: drag for a manual transition"));
	layout->addWidget(tbar_);

	layout->addStretch(1);

	// ---- ON AIR 송출 시간 (맨 아래, 모니터 아래 조작줄과 끝을 맞춤) ----
	onAirBox_ = clockBox(QStringLiteral("OnAirBox"), onAirPill_, onAirTime_, 66);
	layout->addWidget(onAirBox_);
	setOnAir(false, 0);

	auto *clock = new QTimer(this);
	clock->setInterval(200); // 초가 바뀌는 순간을 놓치지 않게 자주 보고, 글자는 바뀔 때만 갱신
	connect(clock, &QTimer::timeout, this, &TransitionPanel::tickClocks);
	clock->start();
	tickClocks();

	// ---- 동작 연결 ----
	connect(quickPlay_, &QPushButton::clicked, this, [this]() {
		studio_.switcher().autoTransition(quickEffect_);
	});
	connect(cut_, &QPushButton::clicked, this, [this]() { studio_.switcher().cut(); });
	connect(fade_, &QToolButton::clicked, this, [this]() {
		quickEffect_ = Switcher::Effect::Fade;
		studio_.switcher().autoTransition(Switcher::Effect::Fade);
	});
	connect(wipe_, &QToolButton::clicked, this, [this]() {
		quickEffect_ = Switcher::Effect::Wipe;
		studio_.switcher().autoTransition(Switcher::Effect::Wipe);
	});
	connect(ftb_, &QPushButton::clicked, this, [this]() {
		studio_.switcher().toggleFadeToBlack();
	});
	connect(duration_, &QComboBox::currentIndexChanged, this,
		[this](int) { studio_.switcher().setDurationMs(duration_->currentData().toInt()); });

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

	refresh();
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

void TransitionPanel::refresh()
{
	Switcher &s = studio_.switcher();
	const bool busy = s.isTransitioning();
	const bool hasPreview = s.preview() != nullptr;

	quickPlay_->setEnabled(!busy && hasPreview);
	cut_->setEnabled(!busy && hasPreview);
	fade_->setEnabled(!busy && hasPreview);
	wipe_->setEnabled(!busy && hasPreview);
	ftb_->setEnabled(!busy || s.isBlack());
	// 체크 버튼 대신 속성으로 상태 표시 (상태의 원본은 Switcher)
	const bool black = s.isBlack();
	if (ftb_->property("active").toBool() != black) {
		ftb_->setProperty("active", black);
		repolish(ftb_);
	}

	for (int i = 0; i < 8; ++i) {
		core::Input *in = studio_.inputByNumber(i + 1);
		QPushButton *b = numbers_[i];
		b->setEnabled(in != nullptr);
		const char *state = "";
		if (in && in == s.program())
			state = "program";
		else if (in && in == s.preview())
			state = "preview";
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
	v->setContentsMargins(4, 6, 4, 5);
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
