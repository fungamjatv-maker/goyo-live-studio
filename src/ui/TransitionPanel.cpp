// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/TransitionPanel.h"

#include "core/Input.h"
#include "core/Studio.h"

#include <QActionGroup>
#include <QComboBox>
#include <QGridLayout>
#include <QMenu>
#include <QPushButton>
#include <QSlider>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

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
	layout->setContentsMargins(0, 22, 0, 0); // 모니터 제목 줄 높이만큼 내려서 화면과 맞춤
	layout->setSpacing(4);

	Switcher &sw = studio_.switcher();

	// QUICK PLAY: 마지막으로 고른 효과(FADE/WIPE)로 자동 전환
	quickPlay_ = new QPushButton(QStringLiteral("Quick Play"), this);
	quickPlay_->setProperty("role", "transition");
	quickPlay_->setToolTip(QStringLiteral("마지막으로 사용한 효과로 자동 전환"));
	layout->addWidget(quickPlay_);

	cut_ = new QPushButton(QStringLiteral("Cut"), this);
	cut_->setProperty("role", "transition");
	cut_->setToolTip(QStringLiteral("프리뷰를 프로그램으로 즉시 전환"));
	layout->addWidget(cut_);

	// FADE ▼
	fade_ = splitButton(QStringLiteral("Fade"));
	{
		auto *menu = new QMenu(fade_);
		auto *group = new QActionGroup(menu);
		auto *cross = menu->addAction(QStringLiteral("크로스 페이드"));
		auto *black = menu->addAction(QStringLiteral("검정 경유 페이드"));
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
	merge_->setToolTip(QStringLiteral("Merge (이후 단계에서 구현)"));
	layout->addWidget(merge_);

	// WIPE ▼
	wipe_ = splitButton(QStringLiteral("Wipe"));
	{
		auto *menu = new QMenu(wipe_);
		auto *group = new QActionGroup(menu);
		const std::pair<QString, Switcher::WipeStyle> styles[] = {
			{QStringLiteral("왼쪽 → 오른쪽"), Switcher::WipeStyle::LeftToRight},
			{QStringLiteral("위 → 아래"), Switcher::WipeStyle::TopToBottom},
			{QStringLiteral("대각선"), Switcher::WipeStyle::Diagonal},
			{QStringLiteral("원형"), Switcher::WipeStyle::Iris},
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
	ftb_->setToolTip(QStringLiteral("검은 화면으로 페이드 / 다시 누르면 복귀"));
	layout->addWidget(ftb_);

	duration_ = new QComboBox(this);
	for (int ms : kDurations)
		duration_->addItem(QStringLiteral("%1 ms").arg(ms), ms);
	duration_->setCurrentIndex(duration_->findData(sw.durationMs()));
	duration_->setToolTip(QStringLiteral("전환 시간"));
	layout->addWidget(duration_);

	layout->addSpacing(4);

	// 번호 버튼 1~8: 해당 입력을 프리뷰로
	auto *grid = new QGridLayout();
	grid->setSpacing(3);
	for (int i = 0; i < 8; ++i) {
		auto *b = new QPushButton(QString::number(i + 1), this);
		b->setProperty("role", "number");
		b->setToolTip(QStringLiteral("%1번 입력을 프리뷰로").arg(i + 1));
		grid->addWidget(b, i / 4, i % 4);
		numbers_[i] = b;
		connect(b, &QPushButton::clicked, this, [this, i]() {
			if (core::Input *in = studio_.inputByNumber(i + 1))
				studio_.switcher().setPreview(in);
		});
	}
	layout->addLayout(grid);

	layout->addStretch(1);

	tbar_ = new QSlider(Qt::Horizontal, this);
	tbar_->setObjectName(QStringLiteral("TBar"));
	tbar_->setRange(0, kTBarPrecision);
	tbar_->setFixedHeight(54);
	tbar_->setPageStep(0); // 트랙 클릭으로 값이 튀지 않게 (끌어서만 조작)
	tbar_->setFocusPolicy(Qt::NoFocus);
	tbar_->setToolTip(QStringLiteral("T-bar: 끌어서 수동 전환"));
	layout->addWidget(tbar_);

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

} // namespace goyo::ui
