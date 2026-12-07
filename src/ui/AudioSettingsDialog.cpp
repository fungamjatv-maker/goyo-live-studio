// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/AudioSettingsDialog.h"

#include "core/Input.h"
#include "core/Studio.h"
#include "ui/LevelMeter.h"
#include "ui/Theme.h"

#include <obs.h>

#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace goyo::ui {

namespace {

constexpr int kFaderSteps = 1000;
constexpr int kGainSteps = 10; // 게인 슬라이더 0.1 dB 단위

// 믹서와 같은 로그 페이더 눈금 (obs_fader, OBS_FADER_LOG)
float mulFromSlider(int v)
{
	obs_fader_t *f = obs_fader_create(OBS_FADER_LOG);
	obs_fader_set_deflection(f, float(v) / kFaderSteps);
	const float mul = obs_fader_get_mul(f);
	obs_fader_destroy(f);
	return mul;
}

int sliderFromMul(float mul)
{
	obs_fader_t *f = obs_fader_create(OBS_FADER_LOG);
	obs_fader_set_mul(f, mul);
	const int v = int(std::lround(obs_fader_get_deflection(f) * kFaderSteps));
	obs_fader_destroy(f);
	return v;
}

QString dbText(float mul)
{
	const float db = obs_mul_to_db(mul);
	if (!std::isfinite(db) || db <= -96.0f)
		return QStringLiteral("-∞ dB");
	return QStringLiteral("%1 dB").arg(double(db), 0, 'f', 1);
}

QString meterText(float db)
{
	return db <= -99.0f ? QStringLiteral("-∞") : QString::number(double(db), 'f', 1);
}

QSlider *vFader(QWidget *parent)
{
	auto *f = new QSlider(Qt::Vertical, parent);
	f->setObjectName(QStringLiteral("Fader"));
	f->setRange(0, kFaderSteps);
	f->setPageStep(50);
	f->setFocusPolicy(Qt::NoFocus);
	f->setMinimumHeight(190);
	return f;
}

QLabel *tag(const QString &text, QWidget *parent)
{
	auto *l = new QLabel(text, parent);
	l->setObjectName(QStringLiteral("AudioTag"));
	l->setAlignment(Qt::AlignCenter);
	l->setFixedHeight(20);
	return l;
}

QLabel *fieldLabel(const QString &text, QWidget *parent)
{
	auto *l = new QLabel(text, parent);
	l->setObjectName(QStringLiteral("AudioField"));
	l->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
	l->setFixedWidth(64);
	return l;
}

} // namespace

AudioSettingsDialog::AudioSettingsDialog(core::Studio &studio, core::Input *input, QWidget *parent)
	: QDialog(parent),
	  studio_(studio),
	  input_(input)
{
	setObjectName(QStringLiteral("AudioSettings"));
	setAttribute(Qt::WA_DeleteOnClose);
	setWindowTitle(QStringLiteral("Audio Settings - %1 %2")
			       .arg(input->number())
			       .arg(QString::fromStdString(input->name())));
	setMinimumSize(860, 440);

	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(0, 0, 0, 0);
	root->setSpacing(0);

	auto *body = new QHBoxLayout();
	body->setContentsMargins(0, 0, 0, 0);
	body->setSpacing(0);

	// ---- 왼쪽 탭 ----
	tabs_ = new QListWidget(this);
	tabs_->setObjectName(QStringLiteral("AudioTabs"));
	tabs_->setFixedWidth(128);
	tabs_->setFocusPolicy(Qt::NoFocus);
	for (const QString &t : {QStringLiteral("General"), QStringLiteral("EQ"), QStringLiteral("Compressor"), QStringLiteral("Noise Gate"),
				QStringLiteral("Channel Mixer"), QStringLiteral("Bus Mixer")})
		tabs_->addItem(t);
	body->addWidget(tabs_);

	// ---- 처리 전 / 처리 후 미터 ----
	auto *meters = new QWidget(this);
	meters->setObjectName(QStringLiteral("AudioMeters"));
	meters->setFixedWidth(150);
	auto *ml = new QHBoxLayout(meters);
	ml->setContentsMargins(10, 10, 10, 10);
	ml->setSpacing(8);
	ml->addWidget(meterColumn(QStringLiteral("Pre"), "pre", preMeter_, preL_, preR_));
	ml->addWidget(meterColumn(QStringLiteral("Post"), "post", postMeter_, postL_, postR_));
	meters->setToolTip(QStringLiteral("Pre: audio as received\nPost: after all effects and gain (before the input fader)"));
	body->addWidget(meters);

	// ---- 탭 내용 ----
	pages_ = new QStackedWidget(this);
	pages_->setObjectName(QStringLiteral("AudioPages"));
	pages_->addWidget(buildGeneral());
	pages_->addWidget(buildEq());
	pages_->addWidget(buildCompressor());
	pages_->addWidget(buildGate());
	pages_->addWidget(buildChannelMixer());
	pages_->addWidget(buildBusMixer());
	body->addWidget(pages_, 1);
	connect(tabs_, &QListWidget::currentRowChanged, pages_, &QStackedWidget::setCurrentIndex);
	tabs_->setCurrentRow(0);
	root->addLayout(body, 1);

	// ---- 아래 줄 ----
	auto *foot = new QWidget(this);
	foot->setObjectName(QStringLiteral("AudioFoot"));
	auto *fl = new QHBoxLayout(foot);
	fl->setContentsMargins(14, 8, 14, 8);
	fl->setSpacing(10);
	hpButton_ = new QToolButton(foot);
	hpButton_->setObjectName(QStringLiteral("AudioHp"));
	hpButton_->setIcon(theme::icon(QStringLiteral("headphones"), QColor(0x5f, 0xe0, 0x7c)));
	hpButton_->setToolTip(QStringLiteral("Headphones: click to switch between full volume and off"));
	fl->addWidget(hpButton_);
	hpSlider_ = new QSlider(Qt::Horizontal, foot);
	hpSlider_->setObjectName(QStringLiteral("Volume"));
	hpSlider_->setRange(0, kFaderSteps);
	hpSlider_->setFixedWidth(110);
	hpSlider_->setFocusPolicy(Qt::NoFocus);
	hpSlider_->setToolTip(QStringLiteral("Headphones volume of this input (recording and streaming are not affected)"));
	fl->addWidget(hpSlider_);
	hpValue_ = new QLabel(foot);
	hpValue_->setObjectName(QStringLiteral("AudioSmall"));
	hpValue_->setFixedWidth(58);
	fl->addWidget(hpValue_);
	fl->addSpacing(12);
	visible_ = new QCheckBox(QStringLiteral("Visible in Mixer"), foot);
	fl->addWidget(visible_);
	fl->addSpacing(14);
	pfl_ = new QCheckBox(QStringLiteral("Solo PFL"), foot);
	pfl_->setToolTip(QStringLiteral("Solo (S) listens before the input fader (off = AFL, after the fader)"));
	fl->addWidget(pfl_);
	fl->addStretch(1);
	auto *close = new QPushButton(QStringLiteral("Close"), foot);
	close->setObjectName(QStringLiteral("AudioClose"));
	close->setDefault(true);
	fl->addWidget(close);
	root->addWidget(foot);

	connect(close, &QPushButton::clicked, this, &QDialog::close);
	connect(hpSlider_, &QSlider::valueChanged, this,
		[this](int v) { edit([v](core::AudioOptions &o) { o.headphones = mulFromSlider(v); }); });
	connect(hpButton_, &QToolButton::clicked, this, [this]() {
		edit([](core::AudioOptions &o) { o.headphones = o.headphones > 0.0f ? 0.0f : 1.0f; });
	});
	connect(visible_, &QCheckBox::toggled, this,
		[this](bool on) { edit([on](core::AudioOptions &o) { o.visibleInMixer = on; }); });
	connect(pfl_, &QCheckBox::toggled, this, [this](bool on) { edit([on](core::AudioOptions &o) { o.soloPfl = on; }); });

	auto *timer = new QTimer(this);
	timer->setInterval(50);
	connect(timer, &QTimer::timeout, this, &AudioSettingsDialog::tick);
	timer->start();

	refresh();
}

AudioSettingsDialog::~AudioSettingsDialog() = default;

QWidget *AudioSettingsDialog::meterColumn(const QString &title, const char *kind, LevelMeter *&meter, QLabel *&left,
					  QLabel *&right)
{
	auto *w = new QWidget(this);
	auto *v = new QVBoxLayout(w);
	v->setContentsMargins(0, 0, 0, 0);
	v->setSpacing(4);
	auto *head = new QLabel(title, w);
	head->setObjectName(QStringLiteral("MeterHead"));
	head->setProperty("kind", kind);
	head->setAlignment(Qt::AlignCenter);
	head->setFixedHeight(20);
	v->addWidget(head);
	meter = new LevelMeter(Qt::Vertical, w);
	meter->setMinimumHeight(220);
	meter->setFixedWidth(46); // L·R 두 줄을 숫자 칸 폭에 맞춰 넓게
	v->addWidget(meter, 1, Qt::AlignHCenter);
	auto *nums = new QHBoxLayout();
	nums->setSpacing(3);
	left = new QLabel(QStringLiteral("-∞"), w);
	right = new QLabel(QStringLiteral("-∞"), w);
	for (QLabel *l : {left, right}) {
		l->setObjectName(QStringLiteral("MeterNum"));
		l->setAlignment(Qt::AlignCenter);
		nums->addWidget(l);
	}
	v->addLayout(nums);
	return w;
}

QWidget *AudioSettingsDialog::buildGeneral()
{
	auto *page = new QWidget(this);
	auto *g = new QGridLayout(page);
	g->setContentsMargins(22, 18, 22, 18);
	g->setHorizontalSpacing(12);
	g->setVerticalSpacing(14);
	g->setColumnStretch(1, 1);
	int row = 0;

	g->addWidget(fieldLabel(QStringLiteral("Format"), page), row, 0);
	format_ = new QLabel(page);
	format_->setObjectName(QStringLiteral("AudioFormat"));
	g->addWidget(format_, row++, 1, 1, 3);

	g->addWidget(fieldLabel(QStringLiteral("Channel"), page), row, 0);
	channel_ = new QComboBox(page);
	channel_->addItem(QStringLiteral("Stereo (All)"), int(core::ChannelMode::Stereo));
	channel_->addItem(QStringLiteral("Left only (Mono)"), int(core::ChannelMode::MonoLeft));
	channel_->addItem(QStringLiteral("Right only (Mono)"), int(core::ChannelMode::MonoRight));
	channel_->addItem(QStringLiteral("Separate Left and Right (2 microphones)"), int(core::ChannelMode::SeparateMono));
	g->addWidget(channel_, row++, 1, 1, 3);
	channelHint_ = new QLabel(page);
	channelHint_->setObjectName(QStringLiteral("AudioHint"));
	channelHint_->setWordWrap(true);
	g->addWidget(channelHint_, row++, 1, 1, 3);

	g->addWidget(fieldLabel(QStringLiteral("Gain"), page), row, 0);
	gain_ = new QSlider(Qt::Horizontal, page);
	gain_->setObjectName(QStringLiteral("AudioSlider"));
	gain_->setRange(0, int(core::AudioOptions::kMaxGainDb) * kGainSteps);
	gain_->setPageStep(10);
	gain_->setTickPosition(QSlider::TicksBelow);
	gain_->setTickInterval(3 * kGainSteps);
	gain_->setToolTip(QStringLiteral("Increase volume by 0 to +24 dB"));
	g->addWidget(gain_, row, 1);
	gainValue_ = new QLabel(page);
	gainValue_->setObjectName(QStringLiteral("AudioValue"));
	gainValue_->setFixedWidth(76);
	gainValue_->setAlignment(Qt::AlignCenter);
	g->addWidget(gainValue_, row, 2);
	auto *gainReset = new QPushButton(QStringLiteral("Reset"), page);
	g->addWidget(gainReset, row++, 3);

	autoGain_ = new QCheckBox(QStringLiteral("Automatic Gain Control"), page);
	autoGain_->setToolTip(QStringLiteral("Follows the speech level and adjusts between -12 and +24 dB (applied after Gain)"));
	g->addWidget(autoGain_, row, 1);
	autoGainValue_ = new QLabel(page);
	autoGainValue_->setObjectName(QStringLiteral("AudioSmall"));
	g->addWidget(autoGainValue_, row++, 2, 1, 2);

	g->addWidget(fieldLabel(QStringLiteral("Delay"), page), row, 0);
	delay_ = new QSlider(Qt::Horizontal, page);
	delay_->setObjectName(QStringLiteral("AudioSlider"));
	delay_->setRange(0, core::AudioOptions::kMaxDelayMs);
	delay_->setPageStep(10);
	delay_->setToolTip(QStringLiteral("Delays the audio of this input only (when audio is earlier than video)"));
	g->addWidget(delay_, row, 1);
	delayBox_ = new QSpinBox(page);
	delayBox_->setRange(0, core::AudioOptions::kMaxDelayMs);
	delayBox_->setSuffix(QStringLiteral(" ms"));
	delayBox_->setFixedWidth(76);
	g->addWidget(delayBox_, row, 2);
	auto *delayReset = new QPushButton(QStringLiteral("Reset"), page);
	g->addWidget(delayReset, row++, 3);

	auto *note = new QLabel(QStringLiteral("Channel → Channel Mixer → Noise Gate → EQ → Compressor → Gain → Automatic Gain Control → Fader"), page);
	note->setObjectName(QStringLiteral("AudioHint"));
	g->addWidget(note, row++, 1, 1, 3);
	g->setRowStretch(row, 1);

	connect(channel_, &QComboBox::activated, this, [this](int idx) {
		const auto mode = core::ChannelMode(channel_->itemData(idx).toInt());
		edit([mode](core::AudioOptions &o) { o.channel = mode; });
	});
	connect(gain_, &QSlider::valueChanged, this, [this](int v) {
		edit([v](core::AudioOptions &o) { o.gainDb = float(v) / kGainSteps; });
		updateGainLabel();
	});
	connect(gainReset, &QPushButton::clicked, this, [this]() { gain_->setValue(0); });
	connect(autoGain_, &QCheckBox::toggled, this, [this](bool on) { edit([on](core::AudioOptions &o) { o.autoGain = on; }); });
	connect(delay_, &QSlider::valueChanged, this, [this](int v) {
		const QSignalBlocker b(delayBox_);
		delayBox_->setValue(v);
		edit([v](core::AudioOptions &o) { o.delayMs = v; });
	});
	connect(delayBox_, &QSpinBox::valueChanged, this, [this](int v) { delay_->setValue(v); });
	connect(delayReset, &QPushButton::clicked, this, [this]() { delay_->setValue(0); });
	return page;
}

QWidget *AudioSettingsDialog::buildEq()
{
	auto *page = new QWidget(this);
	auto *v = new QVBoxLayout(page);
	v->setContentsMargins(22, 14, 22, 14);
	auto *top = new QHBoxLayout();
	eqOn_ = new QCheckBox(QStringLiteral("Enable"), page);
	top->addWidget(eqOn_);
	top->addStretch(1);
	auto *reset = new QPushButton(QStringLiteral("Reset"), page);
	top->addWidget(reset);
	v->addLayout(top);
	auto *row = new QHBoxLayout();
	row->setSpacing(6);
	for (int b = 0; b < 10; ++b) {
		auto *col = new QVBoxLayout();
		col->setSpacing(4);
		eqValue_[b] = new QLabel(page);
		eqValue_[b]->setObjectName(QStringLiteral("AudioSmall"));
		eqValue_[b]->setAlignment(Qt::AlignCenter);
		eqValue_[b]->setMinimumWidth(38);
		col->addWidget(eqValue_[b]);
		eq_[b] = vFader(page);
		const int range = int(core::AudioOptions::kMaxEqDb) * kGainSteps;
		eq_[b]->setRange(-range, range);
		eq_[b]->setPageStep(kGainSteps);
		eq_[b]->setToolTip(QStringLiteral("-12 to +12 dB"));
		col->addWidget(eq_[b], 1, Qt::AlignHCenter);
		const int hz = core::AudioOptions::kEqHz[size_t(b)];
		col->addWidget(tag(hz < 1000 ? QString::number(hz) : QStringLiteral("%1k").arg(hz / 1000), page));
		row->addLayout(col);
		connect(eq_[b], &QSlider::valueChanged, this, [this, b](int val) {
			edit([b, val](core::AudioOptions &o) { o.eqDb[size_t(b)] = float(val) / kGainSteps; });
			eqValue_[b]->setText(QString::number(double(val) / kGainSteps, 'f', 1));
		});
	}
	v->addLayout(row, 1);
	connect(eqOn_, &QCheckBox::toggled, this, [this](bool on) { edit([on](core::AudioOptions &o) { o.eqOn = on; }); });
	connect(reset, &QPushButton::clicked, this, [this]() {
		for (QSlider *s : eq_)
			s->setValue(0);
	});
	return page;
}

namespace {

// 이름 | 막대 | 값 | Reset
QSlider *sliderRow(QGridLayout *g, int row, const QString &name, int min, int max, int def, QLabel *&value, QWidget *page)
{
	g->addWidget(fieldLabel(name, page), row, 0);
	auto *s = new QSlider(Qt::Horizontal, page);
	s->setObjectName(QStringLiteral("AudioSlider"));
	s->setRange(min, max);
	s->setPageStep(10);
	g->addWidget(s, row, 1);
	value = new QLabel(page);
	value->setObjectName(QStringLiteral("AudioValue"));
	value->setFixedWidth(76);
	value->setAlignment(Qt::AlignCenter);
	g->addWidget(value, row, 2);
	auto *reset = new QPushButton(QStringLiteral("Reset"), page);
	g->addWidget(reset, row, 3);
	QObject::connect(reset, &QPushButton::clicked, s, [s, def]() { s->setValue(def); });
	return s;
}

QGridLayout *effectGrid(QWidget *page)
{
	auto *g = new QGridLayout(page);
	g->setContentsMargins(22, 18, 22, 18);
	g->setHorizontalSpacing(12);
	g->setVerticalSpacing(14);
	g->setColumnStretch(1, 1);
	g->setRowStretch(9, 1);
	return g;
}

QString tenths(int v, const QString &unit)
{
	return QString::number(double(v) / kGainSteps, 'f', 1) + unit;
}

} // namespace

QWidget *AudioSettingsDialog::buildCompressor()
{
	auto *page = new QWidget(this);
	QGridLayout *g = effectGrid(page);
	compOn_ = new QCheckBox(QStringLiteral("Enable"), page);
	g->addWidget(compOn_, 0, 1);
	ratio_ = sliderRow(g, 1, QStringLiteral("Ratio"), kGainSteps, int(core::AudioOptions::kMaxRatio) * kGainSteps, kGainSteps, ratioValue_, page);
	compThreshold_ = sliderRow(g, 2, QStringLiteral("Threshold"), -60 * kGainSteps, 0, -18 * kGainSteps, compThresholdValue_, page);
	compNow_ = new QLabel(page);
	compNow_->setObjectName(QStringLiteral("AudioSmall"));
	g->addWidget(compNow_, 3, 1);
	auto *note = new QLabel(QStringLiteral("Audio above the Threshold is reduced by the Ratio. 1:1 does nothing."), page);
	note->setObjectName(QStringLiteral("AudioHint"));
	g->addWidget(note, 4, 1, 1, 3);
	connect(compOn_, &QCheckBox::toggled, this, [this](bool on) { edit([on](core::AudioOptions &o) { o.compOn = on; }); });
	connect(ratio_, &QSlider::valueChanged, this, [this](int v) {
		edit([v](core::AudioOptions &o) { o.compRatio = float(v) / kGainSteps; });
		ratioValue_->setText(tenths(v, QStringLiteral(":1")));
	});
	connect(compThreshold_, &QSlider::valueChanged, this, [this](int v) {
		edit([v](core::AudioOptions &o) { o.compThreshold = float(v) / kGainSteps; });
		compThresholdValue_->setText(tenths(v, QStringLiteral(" dB")));
	});
	return page;
}

QWidget *AudioSettingsDialog::buildGate()
{
	auto *page = new QWidget(this);
	QGridLayout *g = effectGrid(page);
	gateOn_ = new QCheckBox(QStringLiteral("Enable"), page);
	g->addWidget(gateOn_, 0, 1);
	gateThreshold_ = sliderRow(g, 1, QStringLiteral("Threshold"), -100 * kGainSteps, 0, -100 * kGainSteps, gateThresholdValue_, page);
	gateNow_ = new QLabel(page);
	gateNow_->setObjectName(QStringLiteral("AudioSmall"));
	g->addWidget(gateNow_, 2, 1);
	auto *note = new QLabel(QStringLiteral("Fades out the audio when it drops below the Threshold."), page);
	note->setObjectName(QStringLiteral("AudioHint"));
	g->addWidget(note, 3, 1, 1, 3);
	connect(gateOn_, &QCheckBox::toggled, this, [this](bool on) { edit([on](core::AudioOptions &o) { o.gateOn = on; }); });
	connect(gateThreshold_, &QSlider::valueChanged, this, [this](int v) {
		edit([v](core::AudioOptions &o) { o.gateThreshold = float(v) / kGainSteps; });
		gateThresholdValue_->setText(tenths(v, QStringLiteral(" dB")));
	});
	return page;
}

QWidget *AudioSettingsDialog::buildChannelMixer()
{
	auto *page = new QWidget(this);
	auto *v = new QVBoxLayout(page);
	v->setContentsMargins(26, 14, 22, 14);
	auto *row = new QHBoxLayout();
	row->setSpacing(36);
	for (int c = 0; c < 2; ++c) {
		auto *col = new QVBoxLayout();
		col->setSpacing(6);
		chTag_[c] = tag(c == 0 ? QStringLiteral("L") : QStringLiteral("R"), page);
		chTag_[c]->setFixedWidth(64);
		col->addWidget(chTag_[c], 0, Qt::AlignHCenter);
		auto *fz = new QHBoxLayout();
		fz->setSpacing(6);
		chFader_[c] = vFader(page);
		fz->addWidget(chFader_[c]);
		chMeter_[c] = new LevelMeter(Qt::Vertical, page);
		chMeter_[c]->setFixedWidth(10);
		fz->addWidget(chMeter_[c]);
		col->addLayout(fz, 1);
		chValue_[c] = new QLabel(page);
		chValue_[c]->setObjectName(QStringLiteral("AudioValue"));
		chValue_[c]->setAlignment(Qt::AlignCenter);
		col->addWidget(chValue_[c]);
		row->addLayout(col);
		connect(chFader_[c], &QSlider::valueChanged, this, [this, c](int val) {
			const float mul = mulFromSlider(val);
			edit([c, mul](core::AudioOptions &o) { o.channelGain[c] = mul; });
			chValue_[c]->setText(dbText(mul));
		});
	}
	row->addStretch(1);
	v->addLayout(row, 1);
	auto *note = new QLabel(QStringLiteral("Sets the L and R volume separately while keeping stereo.\n"
					      "(independent of the fader and gain, applied before Gain)"),
				page);
	note->setObjectName(QStringLiteral("AudioHint"));
	v->addWidget(note);
	return page;
}

QWidget *AudioSettingsDialog::buildBusMixer()
{
	auto *page = new QWidget(this);
	auto *v = new QVBoxLayout(page);
	v->setContentsMargins(26, 14, 22, 14);
	auto *row = new QHBoxLayout();
	row->setSpacing(30);
	static const char *names[3] = {"M", "A", "B"};
	static const char *tips[3] = {"Master", "BUS A", "BUS B"};
	const uint32_t bits[3] = {core::Input::BusMaster, core::Input::BusA, core::Input::BusB};
	for (int b = 0; b < 3; ++b) {
		auto *col = new QVBoxLayout();
		col->setSpacing(6);
		auto *t = tag(QString::fromLatin1(names[b]), page);
		t->setFixedWidth(44);
		t->setToolTip(QString::fromUtf8(tips[b]));
		col->addWidget(t, 0, Qt::AlignHCenter);
		busFader_[b] = vFader(page);
		busFader_[b]->setToolTip(QStringLiteral("Amount of this input sent to %1").arg(QString::fromUtf8(tips[b])));
		col->addWidget(busFader_[b], 1, Qt::AlignHCenter);
		busValue_[b] = new QLabel(page);
		busValue_[b]->setObjectName(QStringLiteral("AudioSmall"));
		busValue_[b]->setAlignment(Qt::AlignCenter);
		col->addWidget(busValue_[b]);
		busOn_[b] = new QPushButton(QString::fromLatin1(names[b]), page);
		busOn_[b]->setProperty("role", "stripBus");
		busOn_[b]->setCheckable(true);
		busOn_[b]->setFixedSize(30, 24);
		busOn_[b]->setToolTip(QStringLiteral("Send to %1 On / Off").arg(QString::fromUtf8(tips[b])));
		col->addWidget(busOn_[b], 0, Qt::AlignHCenter);
		row->addLayout(col);
		connect(busFader_[b], &QSlider::valueChanged, this, [this, b](int val) {
			const float mul = mulFromSlider(val);
			edit([b, mul](core::AudioOptions &o) { o.busGain[b] = mul; });
			busValue_[b]->setText(dbText(mul));
		});
		const uint32_t bit = bits[b];
		connect(busOn_[b], &QPushButton::toggled, this, [this, bit](bool on) {
			if (!refreshing_)
				studio_.setInputBus(input_, bit, on);
		});
	}
	row->addStretch(1);
	v->addLayout(row, 1);
	auto *note = new QLabel(QStringLiteral("Sets how much of this input is sent to each bus. The buttons match M, A and B in the mixer."), page);
	note->setObjectName(QStringLiteral("AudioHint"));
	v->addWidget(note);
	return page;
}

void AudioSettingsDialog::edit(const std::function<void(core::AudioOptions &)> &change)
{
	if (refreshing_)
		return;
	core::AudioOptions o = input_->audioOptions();
	change(o);
	studio_.setInputAudioOptions(input_, o);
}

void AudioSettingsDialog::updateGainLabel()
{
	gainValue_->setText(QStringLiteral("+%1 dB").arg(double(input_->audioOptions().gainDb), 0, 'f', 1));
}

void AudioSettingsDialog::refresh()
{
	refreshing_ = true;
	const core::AudioOptions &o = input_->audioOptions();

	obs_audio_info oai = {};
	if (obs_get_audio_info(&oai))
		format_->setText(QStringLiteral("%1 Hz 32 Bit Float %2 Channels")
					 .arg(oai.samples_per_sec)
					 .arg(get_audio_channels(oai.speakers)));

	channel_->setCurrentIndex(std::max(0, channel_->findData(int(o.channel))));
	switch (o.channel) {
	case core::ChannelMode::Stereo:
		channelHint_->setText(QStringLiteral("Left and right as received. Use Channel Mixer for separate L and R volume"));
		break;
	case core::ChannelMode::MonoLeft:
		channelHint_->setText(QStringLiteral("Left channel on both sides (right is discarded)"));
		break;
	case core::ChannelMode::MonoRight:
		channelHint_->setText(QStringLiteral("Right channel on both sides (left is discarded)"));
		break;
	case core::ChannelMode::SeparateMono:
		channelHint_->setText(QStringLiteral("Adjusts two microphones on left and right separately and plays both on both sides. "
						     "The mixer shows L and R faders"));
		break;
	}
	gain_->setValue(int(std::lround(o.gainDb * kGainSteps)));
	updateGainLabel();
	autoGain_->setChecked(o.autoGain);
	delay_->setValue(o.delayMs);
	delayBox_->setValue(o.delayMs);

	eqOn_->setChecked(o.eqOn);
	for (int b = 0; b < 10; ++b) {
		eq_[b]->setValue(int(std::lround(o.eqDb[size_t(b)] * kGainSteps)));
		eqValue_[b]->setText(QString::number(double(o.eqDb[size_t(b)]), 'f', 1));
	}
	compOn_->setChecked(o.compOn);
	ratio_->setValue(int(std::lround(o.compRatio * kGainSteps)));
	ratioValue_->setText(tenths(ratio_->value(), QStringLiteral(":1")));
	compThreshold_->setValue(int(std::lround(o.compThreshold * kGainSteps)));
	compThresholdValue_->setText(tenths(compThreshold_->value(), QStringLiteral(" dB")));
	gateOn_->setChecked(o.gateOn);
	gateThreshold_->setValue(int(std::lround(o.gateThreshold * kGainSteps)));
	gateThresholdValue_->setText(tenths(gateThreshold_->value(), QStringLiteral(" dB")));

	const bool separate = o.channel == core::ChannelMode::SeparateMono;
	for (int c = 0; c < 2; ++c) {
		chFader_[c]->setValue(sliderFromMul(o.channelGain[c]));
		chValue_[c]->setText(dbText(o.channelGain[c]));
		chTag_[c]->setText(c == 0 ? (separate ? QStringLiteral("L Microphone") : QStringLiteral("L"))
					  : (separate ? QStringLiteral("R Microphone") : QStringLiteral("R")));
	}
	// 한쪽만 쓰는 채널에서는 안 쓰는 쪽 볼륨을 흐리게
	chFader_[0]->setEnabled(o.channel != core::ChannelMode::MonoRight);
	chFader_[1]->setEnabled(o.channel != core::ChannelMode::MonoLeft);

	const uint32_t bits[3] = {core::Input::BusMaster, core::Input::BusA, core::Input::BusB};
	for (int b = 0; b < 3; ++b) {
		busFader_[b]->setValue(sliderFromMul(o.busGain[b]));
		busValue_[b]->setText(dbText(o.busGain[b]));
		busOn_[b]->setChecked((input_->buses() & bits[b]) != 0);
	}

	hpSlider_->setValue(sliderFromMul(o.headphones));
	hpValue_->setText(dbText(o.headphones));
	hpButton_->setIcon(theme::icon(QStringLiteral("headphones"),
				       o.headphones > 0.0f ? QColor(0x5f, 0xe0, 0x7c) : QColor(0x70, 0x70, 0x70)));
	visible_->setChecked(o.visibleInMixer);
	pfl_->setChecked(o.soloPfl);
	refreshing_ = false;
}

void AudioSettingsDialog::showTab(int index)
{
	if (index >= 0 && index < tabs_->count())
		tabs_->setCurrentRow(index);
}

void AudioSettingsDialog::tick()
{
	float v[4];
	input_->takeInputPeaks(v[0], v[1]);
	input_->takeOutputPeaks(v[2], v[3]);
	preMeter_->setLevels(v[0], v[1]);
	postMeter_->setLevels(v[2], v[3]);
	for (int i = 0; i < 4; ++i)
		hold_[i] = std::max(hold_[i], v[i]);
	if (++holdTicks_ >= 6) { // 0.3초마다 숫자 갱신
		QLabel *labels[4] = {preL_, preR_, postL_, postR_};
		for (int i = 0; i < 4; ++i) {
			labels[i]->setText(meterText(hold_[i]));
			hold_[i] = -100.0f;
		}
		holdTicks_ = 0;
		const core::AudioOptions &o = input_->audioOptions();
		autoGainValue_->setText(o.autoGain ? QStringLiteral("Now %1%2 dB")
								.arg(input_->autoGainDb() >= 0 ? QStringLiteral("+") : QString())
								.arg(double(input_->autoGainDb()), 0, 'f', 1)
						   : QString());
		compNow_->setText(o.compOn ? QStringLiteral("Now %1 dB").arg(double(input_->compressorDb()), 0, 'f', 1) : QString());
		gateNow_->setText(!o.gateOn ? QString() : input_->isGateOpen() ? QStringLiteral("Open") : QStringLiteral("Closed"));
	}
	float l, r;
	input_->takeChannelPeaks(1, l, r, false);
	chMeter_[0]->setLevels(l, l);
	chMeter_[1]->setLevels(r, r);
}

} // namespace goyo::ui
