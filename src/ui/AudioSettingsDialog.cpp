// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/AudioSettingsDialog.h"

#include "core/Input.h"
#include "core/Studio.h"
#include "ui/LevelMeter.h"
#include "ui/PluginWidgets.h"
#include "ui/Theme.h"

#include <obs.h>

#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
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
	return db <= -99.0f ? QStringLiteral("-Inf") : QString::number(double(db), 'f', 1);
}

// 눈금 있는 막대 (스타일시트를 쓰면 Qt가 눈금을 그리지 않아서 직접 그린다). 모양은 테마의 AudioSlider
class TickSlider : public QSlider {
public:
	TickSlider(Qt::Orientation o, int ticks, QWidget *parent) : QSlider(o, parent), ticks_(ticks)
	{
		setObjectName(QStringLiteral("AudioSlider"));
		if (o == Qt::Vertical)
			setFixedWidth(34);
	}

protected:
	void paintEvent(QPaintEvent *e) override
	{
		{
			QPainter p(this);
			p.setPen(QColor(0xc8, 0xcc, 0xd0));
			constexpr int half = 5; // 손잡이 두께의 반
			const bool v = orientation() == Qt::Vertical;
			const int length = (v ? height() : width()) - 2 * half;
			for (int i = 0; i <= ticks_; ++i) {
				const int at = half + length * i / ticks_;
				if (v) {
					p.drawLine(1, at, 4, at);
					p.drawLine(width() - 5, at, width() - 2, at);
				} else {
					p.drawLine(at, height() - 4, at, height() - 2);
				}
			}
		}
		QSlider::paintEvent(e);
	}

private:
	int ticks_;
};

QSlider *vFader(QWidget *parent, int ticks = 10)
{
	auto *f = new TickSlider(Qt::Vertical, ticks, parent);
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

// 처리 전(하늘) L·R | 처리 후(초록) L·R 막대와 dBFS 눈금. 낮은 소리도 보이게 휜 눈금이고, -36 · -18 dB에서 밝기가 바뀐다
class SettingsMeter : public QWidget {
public:
	static constexpr int kBar = 32, kGap = 2, kPair = 5, kScale = 34;

	explicit SettingsMeter(QWidget *parent) : QWidget(parent)
	{
		setFixedWidth(4 * kBar + 2 * kGap + kPair + kScale);
		setMinimumHeight(290);
	}
	static int barX(int i) { return i * kBar + (i > 0 ? kGap : 0) + (i > 1 ? kPair : 0) + (i > 2 ? kGap : 0); }
	void setLevels(const float (&db)[4])
	{
		for (int i = 0; i < 4; ++i)
			shown_[i] = std::max(db[i], std::max(-100.0f, shown_[i] - 2.5f)); // 50 ms마다
		update();
	}

protected:
	void paintEvent(QPaintEvent *) override
	{
		QPainter p(this);
		static const QColor pre[3] = {QColor(0x00, 0x80, 0x80), QColor(0x00, 0xc0, 0xc0), QColor(0x00, 0xff, 0xff)};
		static const QColor post[3] = {QColor(0x00, 0x80, 0x00), QColor(0x00, 0xc0, 0x00), QColor(0x00, 0xff, 0x00)};
		for (int i = 0; i < 4; ++i) {
			const int x = barX(i);
			p.fillRect(x, 0, kBar, height(), QColor(0x0a, 0x0f, 0x12));
			const float from[4] = {-100.0f, -36.0f, -18.0f, 0.0f};
			for (int band = 0; band < 3 && shown_[i] > from[band]; ++band) {
				const int bottom = band == 0 ? height() : y(from[band]), top = y(std::min(shown_[i], from[band + 1]));
				p.fillRect(x, top, kBar, bottom - top, (i < 2 ? pre : post)[band]);
			}
		}
		QFont f = font();
		f.setPixelSize(12);
		p.setFont(f);
		p.setPen(QColor(0xff, 0xff, 0xff));
		const int x = barX(3) + kBar;
		for (int db : {1, 3, 6, 9, 12, 18, 24, 36, 90}) {
			const int at = y(float(-db));
			p.drawLine(x + 1, at, x + 4, at);
			p.drawText(QRect(x + 5, at, kScale - 5, 14), Qt::AlignLeft | Qt::AlignVCenter, QString::number(db));
		}
	}

private:
	int y(float db) const { return int(std::lround(height() * (1.0 - std::pow(10.0, double(db) * 0.0129)))); }
	float shown_[4] = {-100.0f, -100.0f, -100.0f, -100.0f};
};

AudioSettingsDialog::AudioSettingsDialog(core::Studio &studio, core::Input *input, QWidget *parent)
	: QDialog(parent),
	  studio_(studio),
	  input_(input)
{
	build(QStringLiteral("%1 %2").arg(input->number()).arg(QString::fromStdString(input->name())));
}

AudioSettingsDialog::AudioSettingsDialog(core::Studio &studio, int bus, QWidget *parent)
	: QDialog(parent),
	  studio_(studio),
	  bus_(bus)
{
	build(QString::fromLatin1(core::AudioMixer::busLabel(bus)));
}

void AudioSettingsDialog::build(const QString &name)
{
	setObjectName(QStringLiteral("AudioSettings"));
	setAttribute(Qt::WA_DeleteOnClose);
	setWindowTitle(QStringLiteral("Audio Settings - %1").arg(name));
	setFixedSize(876, 430); // vMix처럼 크기를 바꿀 수 없다

	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(0, 0, 0, 0);
	root->setSpacing(0);
	auto *body = new QHBoxLayout();
	body->setContentsMargins(0, 0, 0, 0);
	body->setSpacing(0);

	// ---- 왼쪽 탭 ----
	tabs_ = new QListWidget(this);
	tabs_->setObjectName(QStringLiteral("AudioTabs"));
	tabs_->setFixedWidth(114);
	tabs_->setFocusPolicy(Qt::NoFocus);
	tabs_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	body->addWidget(tabs_);

	// ---- 처리 전 / 처리 후 미터 ----
	auto *meters = new QWidget(this);
	auto *ml = new QVBoxLayout(meters);
	ml->setContentsMargins(6, 4, 6, 4);
	ml->setSpacing(3);
	auto *heads = new QHBoxLayout();
	heads->setSpacing(SettingsMeter::kPair);
	for (const QString &t : {QStringLiteral("Pre"), QStringLiteral("Post")}) {
		auto *head = new QLabel(t, meters);
		head->setObjectName(QStringLiteral("MeterHead"));
		head->setAlignment(Qt::AlignCenter);
		head->setFixedSize(2 * SettingsMeter::kBar + SettingsMeter::kGap, 23);
		heads->addWidget(head);
	}
	heads->addStretch(1);
	ml->addLayout(heads);
	meter_ = new SettingsMeter(meters);
	ml->addWidget(meter_, 1);
	auto *nums = new QWidget(meters);
	nums->setFixedHeight(22);
	for (int i = 0; i < 4; ++i) {
		meterValue_[i] = new QLabel(QStringLiteral("-Inf"), nums);
		meterValue_[i]->setObjectName(QStringLiteral("MeterNum"));
		meterValue_[i]->setAlignment(Qt::AlignCenter);
		meterValue_[i]->setGeometry(SettingsMeter::barX(i), 0, SettingsMeter::kBar, 22);
	}
	auto *unit = new QLabel(QStringLiteral("dBFS"), nums);
	unit->setObjectName(QStringLiteral("AudioSmall"));
	unit->setGeometry(SettingsMeter::barX(3) + SettingsMeter::kBar + 3, 0, SettingsMeter::kScale - 3, 22);
	ml->addWidget(nums);
	meters->setToolTip(input_ ? QStringLiteral("Pre: audio as received\nPost: after all effects and gain (before the input fader)")
				  : QStringLiteral("Pre: mix of all inputs sent to this bus\nPost: after all effects, gain, delay and the fader"));
	body->addWidget(meters);

	// ---- 탭 내용 ----
	pages_ = new QStackedWidget(this);
	pages_->setObjectName(QStringLiteral("AudioPages"));
	const auto add = [this](const QString &title, QWidget *page) {
		tabs_->addItem(title);
		pages_->addWidget(page);
	};
	add(QStringLiteral("General"), buildGeneral());
	plugins_ = new PluginPage(input_ ? input_->plugins() : &studio_.audio().busPlugins(bus_), name, [s = &studio_]() { s->pluginsChanged(); }, this);
	add(QStringLiteral("Plugins"), plugins_);
	add(QStringLiteral("EQ"), buildEq());
	add(QStringLiteral("Compressor"), buildCompressor());
	add(QStringLiteral("Noise Gate"), buildGate());
	if (input_) {
		add(QStringLiteral("Noise Removal"), buildNoise());
		add(QStringLiteral("Ducking"), buildDucking());
	}
	add(QStringLiteral("Channel Mixer"), buildChannelMixer());
	if (input_)
		add(QStringLiteral("Bus Mixer"), buildBusMixer());
	body->addWidget(pages_, 1);
	connect(tabs_, &QListWidget::currentRowChanged, pages_, &QStackedWidget::setCurrentIndex);
	tabs_->setCurrentRow(0);
	root->addLayout(body, 1);
	root->addWidget(buildFoot());

	auto *timer = new QTimer(this);
	timer->setInterval(50);
	connect(timer, &QTimer::timeout, this, &AudioSettingsDialog::tick);
	timer->start();

	refresh();
}

QWidget *AudioSettingsDialog::buildFoot()
{
	auto *foot = new QWidget(this);
	foot->setObjectName(QStringLiteral("AudioFoot"));
	foot->setAttribute(Qt::WA_StyledBackground);
	auto *fl = new QHBoxLayout(foot);
	fl->setContentsMargins(14, 7, 8, 7);
	fl->setSpacing(10);
	if (input_) {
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

		connect(hpSlider_, &QSlider::valueChanged, this,
			[this](int v) { edit([v](core::AudioOptions &o) { o.headphones = mulFromSlider(v); }); });
		connect(hpButton_, &QToolButton::clicked, this, [this]() {
			edit([](core::AudioOptions &o) { o.headphones = o.headphones > 0.0f ? 0.0f : 1.0f; });
		});
		connect(visible_, &QCheckBox::toggled, this,
			[this](bool on) { edit([on](core::AudioOptions &o) { o.visibleInMixer = on; }); });
		connect(pfl_, &QCheckBox::toggled, this, [this](bool on) { edit([on](core::AudioOptions &o) { o.soloPfl = on; }); });
	}
	fl->addStretch(1);
	auto *close = new QPushButton(QStringLiteral("Close"), foot);
	close->setObjectName(QStringLiteral("AudioClose"));
	close->setDefault(true);
	close->setFixedSize(100, 32);
	fl->addWidget(close);
	connect(close, &QPushButton::clicked, this, &QDialog::close);
	return foot;
}

const core::AudioOptions &AudioSettingsDialog::options() const
{
	return input_ ? input_->audioOptions() : studio_.audio().busOptions(bus_);
}

AudioSettingsDialog::~AudioSettingsDialog() = default;

namespace {

// 이름 | 막대, 아래에 값 | Reset. 값 자리에 다른 위젯을 넣을 수 있다
QSlider *sliderRow(QGridLayout *g, int row, const QString &name, int min, int max, int def, int tick, QWidget *value, QWidget *page)
{
	g->addWidget(fieldLabel(name, page), row, 0);
	auto *s = new TickSlider(Qt::Horizontal, (max - min) / tick, page);
	s->setRange(min, max);
	s->setPageStep(10);
	s->setFixedWidth(250);
	s->setFixedHeight(30);
	g->addWidget(s, row, 1);
	g->addWidget(value, row + 1, 1, Qt::AlignHCenter);
	auto *reset = new QPushButton(QStringLiteral("Reset"), page);
	reset->setFixedSize(80, 27);
	g->addWidget(reset, row, 2);
	QObject::connect(reset, &QPushButton::clicked, s, [s, def]() { s->setValue(def); });
	return s;
}

QLabel *valueLabel(QWidget *page)
{
	auto *l = new QLabel(page);
	l->setObjectName(QStringLiteral("AudioValue"));
	l->setAlignment(Qt::AlignCenter);
	return l;
}

QLabel *smallLabel(QWidget *page)
{
	auto *l = new QLabel(page);
	l->setObjectName(QStringLiteral("AudioSmall"));
	return l;
}

QGridLayout *effectGrid(QWidget *page)
{
	auto *g = new QGridLayout(page);
	g->setContentsMargins(14, 12, 14, 12);
	g->setHorizontalSpacing(12);
	g->setVerticalSpacing(7);
	g->setColumnMinimumWidth(0, 120);
	g->setColumnStretch(4, 1);
	g->setRowStretch(12, 1);
	return g;
}

QString tenths(double v, const QString &unit)
{
	return QString::number(std::round(v * 10.0) / 10.0) + unit;
}

} // namespace

QWidget *AudioSettingsDialog::buildGeneral()
{
	auto *page = new QWidget(this);
	QGridLayout *g = effectGrid(page);

	g->addWidget(fieldLabel(QStringLiteral("Format"), page), 0, 0);
	format_ = new QLabel(page);
	format_->setObjectName(QStringLiteral("AudioFormat"));
	g->addWidget(format_, 0, 1, 1, 2);

	g->addWidget(fieldLabel(QStringLiteral("Channel"), page), 1, 0);
	channel_ = new QComboBox(page);
	channel_->addItem(QStringLiteral("All"), int(core::ChannelMode::Stereo));
	channel_->addItem(QStringLiteral("Left (Mono)"), int(core::ChannelMode::MonoLeft));
	channel_->addItem(QStringLiteral("Right (Mono)"), int(core::ChannelMode::MonoRight));
	channel_->addItem(input_ ? QStringLiteral("SeparateMono (2 microphones)") : QStringLiteral("Left + Right (Mono)"),
			  int(core::ChannelMode::SeparateMono));
	g->addWidget(channel_, 1, 1, 1, 2);
	channelHint_ = new QLabel(page);
	channelHint_->setObjectName(QStringLiteral("AudioHint"));
	channelHint_->setWordWrap(true);
	channelHint_->setMinimumHeight(30);
	g->addWidget(channelHint_, 2, 1, 1, 2);

	gainValue_ = valueLabel(page);
	gain_ = sliderRow(g, 3, QStringLiteral("Gain"), 0, int(core::AudioOptions::kMaxGainDb) * kGainSteps, 0, kGainSteps, gainValue_, page);
	gain_->setToolTip(QStringLiteral("Increase volume by 0 to +24 dB"));
	autoGain_ = new QCheckBox(QStringLiteral("Automatic Gain Control"), page);
	autoGain_->setToolTip(QStringLiteral("Follows the audio level and adjusts between -12 and +24 dB (applied after Gain)"));
	g->addWidget(autoGain_, 4, 2, 1, 2);
	autoGainValue_ = smallLabel(page);
	g->addWidget(autoGainValue_, 5, 2, 1, 2);

	auto *delayValue = new QWidget(page);
	auto *dl = new QHBoxLayout(delayValue);
	dl->setContentsMargins(0, 0, 0, 0);
	delayBox_ = new QSpinBox(delayValue);
	delayBox_->setRange(0, core::AudioOptions::kMaxDelayMs);
	delayBox_->setButtonSymbols(QAbstractSpinBox::NoButtons);
	delayBox_->setAlignment(Qt::AlignCenter);
	delayBox_->setFixedWidth(80);
	dl->addWidget(delayBox_);
	auto *ms = smallLabel(delayValue);
	ms->setText(QStringLiteral("milliseconds"));
	dl->addWidget(ms);
	delay_ = sliderRow(g, 6, QStringLiteral("Delay"), 0, core::AudioOptions::kMaxDelayMs, 0, 50, delayValue, page);
	delay_->setToolTip(input_ ? QStringLiteral("Delays the audio of this input only (when audio is earlier than video)")
				  : QStringLiteral("Delays the audio of this bus (when audio is earlier than video)"));

	connect(channel_, &QComboBox::activated, this, [this](int idx) {
		const auto mode = core::ChannelMode(channel_->itemData(idx).toInt());
		edit([mode](core::AudioOptions &o) { o.channel = mode; });
	});
	connect(gain_, &QSlider::valueChanged, this, [this](int v) {
		edit([v](core::AudioOptions &o) { o.gainDb = float(v) / kGainSteps; });
	});
	connect(autoGain_, &QCheckBox::toggled, this, [this](bool on) { edit([on](core::AudioOptions &o) { o.autoGain = on; }); });
	connect(delay_, &QSlider::valueChanged, this, [this](int v) {
		const QSignalBlocker b(delayBox_);
		delayBox_->setValue(v);
		edit([v](core::AudioOptions &o) { o.delayMs = v; });
	});
	connect(delayBox_, &QSpinBox::valueChanged, this, [this](int v) { delay_->setValue(v); });
	return page;
}

QWidget *AudioSettingsDialog::buildEq()
{
	auto *page = new QWidget(this);
	auto *v = new QVBoxLayout(page);
	v->setContentsMargins(14, 10, 14, 10);
	auto *top = new QHBoxLayout();
	eqOn_ = new QCheckBox(QStringLiteral("Enable EQ"), page);
	top->addWidget(eqOn_);
	top->addStretch(1);
	auto *reset = new QPushButton(QStringLiteral("Reset"), page);
	reset->setFixedSize(80, 30);
	top->addWidget(reset);
	v->addLayout(top);

	auto *g = new QGridLayout();
	g->setHorizontalSpacing(4);
	g->setVerticalSpacing(4);
	g->setRowStretch(1, 1);
	const auto side = [g, page](const QString &text, int row, Qt::Alignment align) {
		auto *l = new QLabel(text, page);
		l->setObjectName(QStringLiteral("AudioField"));
		g->addWidget(l, row, 0, Qt::AlignRight | align);
	};
	side(QStringLiteral("+12db"), 1, Qt::AlignTop);
	side(QStringLiteral("0db"), 1, Qt::AlignVCenter);
	side(QStringLiteral("-12db"), 1, Qt::AlignBottom);
	side(QStringLiteral("Hz"), 2, Qt::AlignVCenter);
	for (int b = 0; b < 10; ++b) {
		eq_[b] = vFader(page, 8);
		const int range = int(core::AudioOptions::kMaxEqDb) * kGainSteps;
		eq_[b]->setRange(-range, range);
		eq_[b]->setPageStep(kGainSteps);
		g->addWidget(eq_[b], 1, b + 1, Qt::AlignHCenter);
		g->setColumnStretch(b + 1, 1);
		const int hz = core::AudioOptions::kEqHz[size_t(b)];
		auto *l = smallLabel(page);
		l->setText(hz < 1000 ? QString::number(hz) : QStringLiteral("%1k").arg(hz / 1000));
		g->addWidget(l, 2, b + 1, Qt::AlignHCenter);
		eqValue_[b] = smallLabel(page);
		eqValue_[b]->setAlignment(Qt::AlignCenter);
		eqValue_[b]->setMinimumWidth(34);
		g->addWidget(eqValue_[b], 0, b + 1, Qt::AlignHCenter);
		connect(eq_[b], &QSlider::valueChanged, this,
			[this, b](int val) { edit([b, val](core::AudioOptions &o) { o.eqDb[size_t(b)] = float(val) / kGainSteps; }); });
	}
	v->addLayout(g, 1);
	connect(eqOn_, &QCheckBox::toggled, this, [this](bool on) { edit([on](core::AudioOptions &o) { o.eqOn = on; }); });
	connect(reset, &QPushButton::clicked, this, [this]() { edit([](core::AudioOptions &o) { o.eqDb = {}; }); });
	return page;
}

QWidget *AudioSettingsDialog::buildCompressor()
{
	auto *page = new QWidget(this);
	QGridLayout *g = effectGrid(page);
	compOn_ = new QCheckBox(QStringLiteral("Enable Compressor"), page);
	g->addWidget(compOn_, 0, 0, 1, 2);
	ratioValue_ = valueLabel(page);
	ratio_ = sliderRow(g, 1, QStringLiteral("Ratio"), kGainSteps, int(core::AudioOptions::kMaxRatio) * kGainSteps, kGainSteps,
			   kGainSteps, ratioValue_, page);
	compThresholdValue_ = valueLabel(page);
	compThreshold_ = sliderRow(g, 3, QStringLiteral("Threshold"), -60 * kGainSteps, 0, -18 * kGainSteps, 3 * kGainSteps,
				   compThresholdValue_, page);
	compNow_ = smallLabel(page);
	g->addWidget(compNow_, 5, 1, Qt::AlignHCenter);
	connect(compOn_, &QCheckBox::toggled, this, [this](bool on) { edit([on](core::AudioOptions &o) { o.compOn = on; }); });
	connect(ratio_, &QSlider::valueChanged, this,
		[this](int v) { edit([v](core::AudioOptions &o) { o.compRatio = float(v) / kGainSteps; }); });
	connect(compThreshold_, &QSlider::valueChanged, this,
		[this](int v) { edit([v](core::AudioOptions &o) { o.compThreshold = float(v) / kGainSteps; }); });
	return page;
}

QWidget *AudioSettingsDialog::buildGate()
{
	auto *page = new QWidget(this);
	QGridLayout *g = effectGrid(page);
	gateOn_ = new QCheckBox(QStringLiteral("Enable Noise Gate"), page);
	g->addWidget(gateOn_, 0, 0, 1, 2);
	gateThresholdValue_ = valueLabel(page);
	gateThreshold_ = sliderRow(g, 1, QStringLiteral("Threshold"), -100 * kGainSteps, 0, -100 * kGainSteps, 5 * kGainSteps,
				   gateThresholdValue_, page);
	gateNow_ = smallLabel(page);
	g->addWidget(gateNow_, 3, 1, Qt::AlignHCenter);
	connect(gateOn_, &QCheckBox::toggled, this, [this](bool on) { edit([on](core::AudioOptions &o) { o.gateOn = on; }); });
	connect(gateThreshold_, &QSlider::valueChanged, this,
		[this](int v) { edit([v](core::AudioOptions &o) { o.gateThreshold = float(v) / kGainSteps; }); });
	return page;
}

// 노이즈 제거 (D-119): OBS 공식 노이즈 억제 필터. 키보드 · 선풍기 · 에어컨 같은 계속되는 잡음을 줄인다
QWidget *AudioSettingsDialog::buildNoise()
{
	auto *page = new QWidget(this);
	QGridLayout *g = effectGrid(page);
	g->addWidget(fieldLabel(QStringLiteral("Method"), page), 0, 0);
	denoise_ = new QComboBox(page);
	denoise_->addItem(QStringLiteral("Off"), 0);
	denoise_->addItem(QStringLiteral("AI (RNNoise) - recommended for voice"), 1);
	denoise_->addItem(QStringLiteral("Light (Speex) - adjustable"), 2);
	denoise_->setFixedWidth(250);
	g->addWidget(denoise_, 0, 1);
	denoiseLevelValue_ = valueLabel(page);
	denoiseLevel_ = sliderRow(g, 1, QStringLiteral("Strength"), -60, -5, -30, 5, denoiseLevelValue_, page);
	denoiseLevel_->setToolTip(QStringLiteral("Light only: further left removes more noise"));
	denoiseHint_ = new QLabel(QStringLiteral("Removes steady background noise such as keyboards, fans and air conditioners from a microphone.\n"
						 "AI works best for speech. Use it on microphones, not on music."),
				  page);
	denoiseHint_->setObjectName(QStringLiteral("AudioHint"));
	denoiseHint_->setWordWrap(true);
	g->addWidget(denoiseHint_, 3, 0, 1, 4);
	connect(denoise_, &QComboBox::activated, this, [this](int idx) {
		const int mode = denoise_->itemData(idx).toInt();
		edit([mode](core::AudioOptions &o) { o.denoise = mode; });
	});
	connect(denoiseLevel_, &QSlider::valueChanged, this, [this](int v) { edit([v](core::AudioOptions &o) { o.denoiseLevel = v; }); });
	return page;
}

// 자동 덕킹 (D-119): 목소리 입력이 말하면 음악 입력이 저절로 작아진다
QWidget *AudioSettingsDialog::buildDucking()
{
	auto *page = new QWidget(this);
	QGridLayout *g = effectGrid(page);
	duckVoice_ = new QCheckBox(QStringLiteral("Voice: when this input speaks, lower the music"), page);
	duckVoice_->setToolTip(QStringLiteral("Turn on for microphones. A muted microphone or one with its fader down does not lower the music."));
	g->addWidget(duckVoice_, 0, 0, 1, 3);
	duckThresholdValue_ = valueLabel(page);
	duckThreshold_ = sliderRow(g, 1, QStringLiteral("Threshold"), -70 * kGainSteps, -5 * kGainSteps, -40 * kGainSteps,
				   5 * kGainSteps, duckThresholdValue_, page);
	duckMusic_ = new QCheckBox(QStringLiteral("Music: lower this input while someone speaks"), page);
	duckMusic_->setToolTip(QStringLiteral("Turn on for background music, videos and playlists."));
	g->addWidget(duckMusic_, 3, 0, 1, 3);
	duckAmountValue_ = valueLabel(page);
	duckAmount_ = sliderRow(g, 4, QStringLiteral("Lower By"), -40 * kGainSteps, -3 * kGainSteps, -15 * kGainSteps, 3 * kGainSteps,
				duckAmountValue_, page);
	duckNow_ = smallLabel(page);
	g->addWidget(duckNow_, 6, 1, Qt::AlignHCenter);
	auto *hint = new QLabel(QStringLiteral("Tick Voice on your microphones and Music on the background music. The music goes down "
					       "smoothly when anyone speaks and comes back about a second after they stop."),
				page);
	hint->setObjectName(QStringLiteral("AudioHint"));
	hint->setWordWrap(true);
	g->addWidget(hint, 7, 0, 1, 4);
	connect(duckVoice_, &QCheckBox::toggled, this, [this](bool on) { edit([on](core::AudioOptions &o) { o.duckVoice = on; }); });
	connect(duckMusic_, &QCheckBox::toggled, this, [this](bool on) { edit([on](core::AudioOptions &o) { o.duckMusic = on; }); });
	connect(duckThreshold_, &QSlider::valueChanged, this,
		[this](int v) { edit([v](core::AudioOptions &o) { o.duckThresholdDb = float(v) / kGainSteps; }); });
	connect(duckAmount_, &QSlider::valueChanged, this,
		[this](int v) { edit([v](core::AudioOptions &o) { o.duckAmountDb = float(v) / kGainSteps; }); });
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
	for (int b = 0; b < core::AudioMixer::kBusCount; ++b) {
		const QString letter(QLatin1Char(core::AudioMixer::busLetter(b)));
		const QString label = QString::fromLatin1(core::AudioMixer::busLabel(b));
		auto *col = new QVBoxLayout();
		col->setSpacing(6);
		auto *t = tag(letter, page);
		t->setFixedWidth(44);
		t->setToolTip(label);
		col->addWidget(t, 0, Qt::AlignHCenter);
		busFader_[b] = vFader(page);
		busFader_[b]->setToolTip(QStringLiteral("Amount of this input sent to %1").arg(label));
		col->addWidget(busFader_[b], 1, Qt::AlignHCenter);
		busValue_[b] = new QLabel(page);
		busValue_[b]->setObjectName(QStringLiteral("AudioSmall"));
		busValue_[b]->setAlignment(Qt::AlignCenter);
		col->addWidget(busValue_[b]);
		busOn_[b] = new QPushButton(letter, page);
		busOn_[b]->setProperty("role", "stripBus");
		busOn_[b]->setCheckable(true);
		busOn_[b]->setFixedSize(30, 24);
		busOn_[b]->setToolTip(QStringLiteral("Send to %1 On / Off").arg(label));
		col->addWidget(busOn_[b], 0, Qt::AlignHCenter);
		row->addLayout(col);
		connect(busFader_[b], &QSlider::valueChanged, this, [this, b](int val) {
			const float mul = mulFromSlider(val);
			edit([b, mul](core::AudioOptions &o) { o.busGain[size_t(b)] = mul; });
			busValue_[b]->setText(dbText(mul));
		});
		connect(busOn_[b], &QPushButton::toggled, this, [this, bit = 1u << b](bool on) {
			if (!refreshing_)
				studio_.setInputBus(input_, bit, on);
		});
	}
	row->addStretch(1);
	v->addLayout(row, 1);
	auto *note = new QLabel(QStringLiteral("Sets how much of this input is sent to each bus. The buttons match the bus buttons in the mixer."), page);
	note->setObjectName(QStringLiteral("AudioHint"));
	v->addWidget(note);
	return page;
}

void AudioSettingsDialog::edit(const std::function<void(core::AudioOptions &)> &change)
{
	if (refreshing_)
		return;
	core::AudioOptions o = options();
	change(o);
	if (input_)
		studio_.setInputAudioOptions(input_, o);
	else
		studio_.setBusOptions(bus_, o);
}

void AudioSettingsDialog::refresh()
{
	refreshing_ = true;
	const core::AudioOptions o = options();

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
		channelHint_->setText(QStringLiteral("Plays left and right on both sides, with separate volumes in "
						     "Channel Mixer"));
		break;
	}
	gain_->setValue(int(std::lround(o.gainDb * kGainSteps)));
	plugins_->refresh();
	gainValue_->setText(tenths(o.gainDb, QStringLiteral(" dB")));
	autoGain_->setChecked(o.autoGain);
	delay_->setValue(o.delayMs);
	delayBox_->setValue(o.delayMs);

	eqOn_->setChecked(o.eqOn);
	for (int b = 0; b < 10; ++b) {
		eq_[b]->setValue(int(std::lround(o.eqDb[size_t(b)] * kGainSteps)));
		eqValue_[b]->setText(tenths(o.eqDb[size_t(b)], QString()));
	}
	compOn_->setChecked(o.compOn);
	ratio_->setValue(int(std::lround(o.compRatio * kGainSteps)));
	ratioValue_->setText(tenths(o.compRatio, QStringLiteral(":1")));
	compThreshold_->setValue(int(std::lround(o.compThreshold * kGainSteps)));
	compThresholdValue_->setText(tenths(o.compThreshold, QStringLiteral(" dB")));
	gateOn_->setChecked(o.gateOn);
	gateThreshold_->setValue(int(std::lround(o.gateThreshold * kGainSteps)));
	gateThresholdValue_->setText(tenths(o.gateThreshold, QStringLiteral(" dB")));

	const bool separate = o.channel == core::ChannelMode::SeparateMono;
	for (int c = 0; c < 2; ++c) {
		chFader_[c]->setValue(sliderFromMul(o.channelGain[c]));
		chValue_[c]->setText(dbText(o.channelGain[c]));
		chTag_[c]->setText(c == 0 ? (separate && input_ ? QStringLiteral("L Microphone") : QStringLiteral("L"))
					  : (separate && input_ ? QStringLiteral("R Microphone") : QStringLiteral("R")));
	}
	// 한쪽만 쓰는 채널에서는 안 쓰는 쪽 볼륨을 흐리게
	chFader_[0]->setEnabled(o.channel != core::ChannelMode::MonoRight);
	chFader_[1]->setEnabled(o.channel != core::ChannelMode::MonoLeft);

	if (!input_) {
		refreshing_ = false;
		return;
	}
	denoise_->setCurrentIndex(std::max(0, denoise_->findData(o.denoise)));
	denoiseLevel_->setValue(o.denoiseLevel);
	denoiseLevelValue_->setText(QStringLiteral("%1 dB").arg(o.denoiseLevel));
	denoiseLevel_->setEnabled(o.denoise == 2);
	duckVoice_->setChecked(o.duckVoice);
	duckThreshold_->setValue(int(std::lround(o.duckThresholdDb * kGainSteps)));
	duckThresholdValue_->setText(tenths(o.duckThresholdDb, QStringLiteral(" dB")));
	duckThreshold_->setEnabled(o.duckVoice);
	duckMusic_->setChecked(o.duckMusic);
	duckAmount_->setValue(int(std::lround(o.duckAmountDb * kGainSteps)));
	duckAmountValue_->setText(tenths(o.duckAmountDb, QStringLiteral(" dB")));
	duckAmount_->setEnabled(o.duckMusic);
	for (int b = 0; b < core::AudioMixer::kBusCount; ++b) {
		busFader_[b]->setValue(sliderFromMul(o.busGain[size_t(b)]));
		busValue_[b]->setText(dbText(o.busGain[size_t(b)]));
		busOn_[b]->setChecked((input_->buses() & (1u << b)) != 0);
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
	core::AudioMixer &audio = studio_.audio();
	float v[4], l, r, agc, comp;
	bool open;
	if (input_) {
		input_->takeInputPeaks(v[0], v[1]);
		input_->takeOutputPeaks(v[2], v[3]);
		input_->takeChannelPeaks(1, l, r, false);
		agc = input_->autoGainDb();
		comp = input_->compressorDb();
		open = input_->isGateOpen();
	} else {
		audio.takeBusPrePeaks(bus_, v[0], v[1]);
		audio.takeBusPeaks(bus_, v[2], v[3], 1);
		audio.takeBusChannelPeaks(bus_, l, r);
		agc = audio.busState(bus_).agcDb.load();
		comp = audio.busState(bus_).compDb.load();
		open = audio.busState(bus_).gateOpen.load();
	}
	meter_->setLevels(v);
	chMeter_[0]->setLevels(l, l);
	chMeter_[1]->setLevels(r, r);
	for (int i = 0; i < 4; ++i)
		hold_[i] = std::max(hold_[i], v[i]);
	if (++holdTicks_ < 6) // 0.3초마다 숫자 갱신
		return;
	holdTicks_ = 0;
	for (int i = 0; i < 4; ++i) {
		meterValue_[i]->setText(meterText(hold_[i]));
		hold_[i] = -100.0f;
	}
	const core::AudioOptions &o = options();
	autoGainValue_->setText(o.autoGain ? QStringLiteral("Now %1%2 dB").arg(agc >= 0 ? QStringLiteral("+") : QString()).arg(double(agc), 0, 'f', 1)
					   : QString());
	compNow_->setText(o.compOn ? QStringLiteral("Now %1 dB").arg(double(comp), 0, 'f', 1) : QString());
	gateNow_->setText(!o.gateOn ? QString() : open ? QStringLiteral("Open") : QStringLiteral("Closed"));
	if (input_ && duckNow_) {
		QStringList now;
		if (o.duckVoice)
			now << (input_->isSpeaking() ? QStringLiteral("Speaking") : QStringLiteral("Quiet"));
		if (o.duckMusic && !o.duckVoice)
			now << QStringLiteral("Now %1 dB").arg(double(input_->duckingDb()), 0, 'f', 1);
		duckNow_->setText(now.join(QStringLiteral("  ·  ")));
	}
}

} // namespace goyo::ui
