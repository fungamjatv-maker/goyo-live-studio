// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/AudioMixerPanel.h"

#include "core/AudioMeter.h"
#include "core/Input.h"
#include "core/Studio.h"
#include "ui/LevelMeter.h"
#include "ui/ChannelList.h"
#include "ui/Prefs.h"
#include "ui/Theme.h"

#include <obs.h>

#include <QActionGroup>
#include <QButtonGroup>
#include <QDial>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedWidget>
#include <QSettings>
#include <QApplication>
#include <QEvent>
#include <QSlider>
#include <QStyle>
#include <QSignalBlocker>
#include <QToolButton>
#include <QMouseEvent>
#include <QPainter>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace goyo::ui {

namespace {

constexpr int kStripWidth = 100;   // 입력 스트립 (vMix와 같은 폭)
constexpr int kBusStripWidth = 72; // BUS A ~ D 스트립 (MASTER는 버튼 열이 있어 kStripWidth)
constexpr int kFaderSteps = 1000;
constexpr int kBusCount = core::AudioMixer::kBusCount;
constexpr const char *kHeadphoneNameKey = "audio/headphonesName";
constexpr const char *kHeadphoneIdKey = "audio/headphonesId";
constexpr const char *kHeadphoneVolumeKey = "audio/headphonesVolume"; // 다이얼 값 0~100

// 헤드폰 다이얼 0~100 → 배율. 0 = 무음, 1~100 = -60 dB ~ 0 dB (dB로 고르게, 귀에 자연스럽게)
float knobToMul(int v)
{
	if (v <= 0)
		return 0.0f;
	const float db = -60.0f + 60.0f * float(std::min(v, 100)) / 100.0f;
	return std::pow(10.0f, db / 20.0f);
}

// OBS 믹서와 같은 로그 페이더 눈금 (obs_fader, OBS_FADER_LOG: -96 ~ 0 dB)
class FaderScale {
public:
	FaderScale() : fader_(obs_fader_create(OBS_FADER_LOG)) {}
	~FaderScale() { obs_fader_destroy(fader_); }
	FaderScale(const FaderScale &) = delete;
	FaderScale &operator=(const FaderScale &) = delete;

	float mulFromSlider(int v)
	{
		obs_fader_set_deflection(fader_, float(v) / kFaderSteps);
		return obs_fader_get_mul(fader_);
	}
	int sliderFromMul(float mul)
	{
		obs_fader_set_db(fader_, obs_mul_to_db(mul));
		return int(std::lround(obs_fader_get_deflection(fader_) * kFaderSteps));
	}

private:
	obs_fader_t *fader_;
};

QString dbText(float mul)
{
	const float db = obs_mul_to_db(mul);
	if (!std::isfinite(db) || db <= -96.0f)
		return QStringLiteral("-∞ dB");
	return QStringLiteral("%1 dB").arg(double(db), 0, 'f', 1);
}

void repolish(QWidget *w)
{
	w->style()->unpolish(w);
	w->style()->polish(w);
}

QPushButton *stripButton(const QString &text, const char *role, const QString &tip, QWidget *parent)
{
	auto *b = new QPushButton(text, parent);
	b->setProperty("role", role);
	b->setCheckable(true);
	b->setToolTip(tip);
	b->setFocusPolicy(Qt::NoFocus);
	return b;
}

// Settings > Audio "Disable Mouse Scroll Wheel on Audio Mixers": 휠을 막대가 아니라 스크롤 영역으로 넘긴다
class WheelGuard : public QObject {
public:
	using QObject::QObject;
	bool eventFilter(QObject *, QEvent *event) override
	{
		if (event->type() != QEvent::Wheel || !prefs::flag(prefs::kMixerNoWheel))
			return false;
		event->ignore();
		return true;
	}
};

WheelGuard *wheelGuard()
{
	static auto *guard = new WheelGuard(qApp);
	return guard;
}

QSlider *makeFader(QWidget *parent)
{
	auto *f = new QSlider(Qt::Vertical, parent);
	f->setObjectName(QStringLiteral("Fader"));
	f->setRange(0, kFaderSteps);
	f->setPageStep(50);
	f->setFocusPolicy(Qt::NoFocus);
	f->installEventFilter(wheelGuard());
	return f;
}

// 스트립 왼쪽 열의 정사각형 버튼 (vMix: 설정 · S · AFV · 소리)
QToolButton *squareButton(const QString &text, const QString &iconName, const char *role, const QString &tip, QWidget *parent)
{
	auto *b = new QToolButton(parent);
	b->setProperty("role", role);
	if (!iconName.isEmpty()) {
		b->setIcon(theme::icon(iconName, QColor(0xe0, 0xe0, 0xe0)));
		b->setIconSize(QSize(13, 13));
	} else {
		b->setText(text);
	}
	b->setToolTip(tip);
	b->setFixedSize(24, 22);
	b->setFocusPolicy(Qt::NoFocus);
	return b;
}

// 페이더 옆 dB 눈금 (obs_fader 로그 눈금과 같은 위치)
class FaderTicks : public QWidget {
public:
	// mirrored: 페이더 오른쪽에 붙는 눈금 (긴 선이 왼쪽에서 시작)
	FaderTicks(bool mirrored, QWidget *parent)
		: QWidget(parent),
		  mirrored_(mirrored),
		  fader_(obs_fader_create(OBS_FADER_LOG))
	{
		setFixedWidth(7);
		setAttribute(Qt::WA_TransparentForMouseEvents);
	}
	~FaderTicks() override { obs_fader_destroy(fader_); }

protected:
	void paintEvent(QPaintEvent *) override
	{
		QPainter p(this);
		// 슬라이더 손잡이 반 높이만큼 위아래 여백 (QSlider#Fader 손잡이 12px)
		const double top = 6.0, bottom = height() - 6.0;
		// vMix처럼 촘촘한 짧은 눈금 + 주요 dB 위치는 긴 눈금
		auto tick = [&](double y, double len, const QColor &c) {
			p.fillRect(QRectF(mirrored_ ? 0.0 : width() - len, y, len, 1.0), c);
		};
		for (int i = 0; i <= 24; ++i)
			tick(top + (bottom - top) * i / 24.0, 2.0, QColor(0x3e, 0x3e, 0x3e));
		for (float db : {0.0f, -5.0f, -10.0f, -15.0f, -20.0f, -30.0f, -40.0f, -60.0f}) {
			obs_fader_set_db(fader_, db);
			const double y = bottom - (bottom - top) * double(obs_fader_get_deflection(fader_));
			tick(y, db == 0.0f ? 7.0 : 4.0, db == 0.0f ? QColor(0xd0, 0xd0, 0xd0) : QColor(0x74, 0x74, 0x74));
		}
		tick(bottom, 4.0, QColor(0x74, 0x74, 0x74));
	}

private:
	bool mirrored_ = false;
	obs_fader_t *fader_;
};

// 페이더 + 눈금 + L/R 미터 한 묶음
QHBoxLayout *faderBlock(QWidget *parent, QSlider *&fader, LevelMeter *&level)
{
	auto *body = new QHBoxLayout();
	body->setSpacing(1);
	body->addWidget(new FaderTicks(false, parent));
	fader = makeFader(parent);
	body->addWidget(fader);
	body->addWidget(new FaderTicks(true, parent));
	body->addSpacing(1);
	level = new LevelMeter(Qt::Vertical, parent);
	level->setFixedWidth(10); // vMix처럼 L/R 두 줄이 또렷하게
	body->addWidget(level);
	return body;
}

} // namespace

// 세로 띠 (vMix OUTPUTS / INPUTS): 글자를 왼쪽으로 90도 돌려 아래에서 위로 읽는다
class SideLabel : public QWidget {
public:
	SideLabel(const QString &text, QWidget *parent) : QWidget(parent), text_(text)
	{
		setFixedWidth(22);
		setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
	}

protected:
	void paintEvent(QPaintEvent *) override
	{
		QPainter p(this);
		p.fillRect(rect(), QColor(0x1d, 0x5f, 0xa8));
		// vMix는 영어(OUTPUTS)를 눕혀 쓰지만 한글은 눕히면 읽기 어려워 글자를 바로 세워 위아래로 쌓는다
		QFont f = font();
		f.setPixelSize(13);
		f.setBold(true);
		p.setFont(f);
		p.setPen(QColor(0xf0, 0xf4, 0xfa));
		const int lineH = 18;
		const int n = int(text_.size());
		int y = (height() - n * lineH) / 2;
		for (const QChar c : text_) {
			p.drawText(QRect(0, y, width(), lineH), Qt::AlignCenter, QString(c));
			y += lineH;
		}
	}

private:
	QString text_;
};

namespace {

// 좌우 균형 슬라이더 (vMix: 이름 아래 작은 가로 막대). 두 번 누르면 가운데로
constexpr int kPanSteps = 100;
constexpr int kPanRowHeight = 14;
constexpr int kBottomRowHeight = 22;
constexpr int kBusButton = 20; // 버스 스트립 아래 줄의 단추 셋

class PanSlider : public QSlider {
public:
	explicit PanSlider(QWidget *parent) : QSlider(Qt::Horizontal, parent)
	{
		setObjectName(QStringLiteral("Pan"));
		setRange(0, kPanSteps);
		setPageStep(10);
		setValue(kPanSteps / 2);
		setFixedHeight(kPanRowHeight);
		setFocusPolicy(Qt::NoFocus);
		installEventFilter(wheelGuard());
	}

protected:
	void mouseDoubleClickEvent(QMouseEvent *) override { setValue(kPanSteps / 2); }
};

QString panText(int v)
{
	const int d = v - kPanSteps / 2;
	if (d == 0)
		return QStringLiteral("Balance: Centre (double click to centre)");
	return QStringLiteral("Balance: %1 %2 (double click to centre)")
		.arg(d < 0 ? QStringLiteral("Left") : QStringLiteral("Right"))
		.arg(std::abs(d) * 2);
}

// 헤드폰 볼륨 다이얼 (vMix: MASTER 아래 둥근 손잡이). 0~100, 위로 끌거나 휠로 돌린다
class Knob : public QDial {
public:
	explicit Knob(QWidget *parent) : QDial(parent)
	{
		setObjectName(QStringLiteral("HeadphoneKnob"));
		setRange(0, 100);
		setNotchesVisible(false);
		setWrapping(false);
		setFixedSize(22, 22);
		setFocusPolicy(Qt::NoFocus);
		installEventFilter(wheelGuard());
	}

protected:
	void paintEvent(QPaintEvent *) override
	{
		QPainter p(this);
		p.setRenderHint(QPainter::Antialiasing);
		const QRectF r = QRectF(rect()).adjusted(2.5, 2.5, -2.5, -2.5);
		// 바깥 호: 0 = 왼쪽 아래(225도) ~ 100 = 오른쪽 아래(-45도), 켜진 만큼 초록
		const double t = double(value() - minimum()) / std::max(1, maximum() - minimum());
		p.setPen(QPen(QColor(0x0a, 0x0a, 0x0a), 2.0));
		p.drawArc(r.adjusted(-1.5, -1.5, 1.5, 1.5), 225 * 16, -270 * 16);
		if (isEnabled() && t > 0.0) {
			p.setPen(QPen(QColor(0x2f, 0xa3, 0x4a), 2.0));
			p.drawArc(r.adjusted(-1.5, -1.5, 1.5, 1.5), 225 * 16, int(-270 * 16 * t));
		}
		// 손잡이
		QRadialGradient g(r.center() - QPointF(2, 2), r.width());
		g.setColorAt(0.0, isEnabled() ? QColor(0x6a, 0x6a, 0x6a) : QColor(0x3a, 0x3a, 0x3a));
		g.setColorAt(1.0, QColor(0x26, 0x26, 0x26));
		p.setPen(QPen(QColor(0x4a, 0x4a, 0x4a), 1.0));
		p.setBrush(g);
		p.drawEllipse(r.adjusted(1.5, 1.5, -1.5, -1.5));
		// 표시 선
		const double a = (225.0 - 270.0 * t) * M_PI / 180.0;
		const QPointF c = r.center();
		const double rad = r.width() / 2.0 - 2.0;
		p.setPen(QPen(isEnabled() ? QColor(0xf0, 0xf0, 0xf0) : QColor(0x70, 0x70, 0x70), 1.6, Qt::SolidLine,
			      Qt::RoundCap));
		p.drawLine(c + QPointF(std::cos(a), -std::sin(a)) * rad * 0.25, c + QPointF(std::cos(a), -std::sin(a)) * rad);
	}
};

QString busLabel(int bus)
{
	return QString::fromLatin1(core::AudioMixer::busLabel(bus)).toUpper();
}
QString busLetter(int bus)
{
	return QString(QLatin1Char(core::AudioMixer::busLetter(bus)));
}

// 페이더 아래 한 줄 (버스 단추 또는 헤드폰). 모든 스트립이 같은 높이라 페이더 길이가 맞는다
QHBoxLayout *bottomRow(QVBoxLayout *strip, QWidget *parent)
{
	auto *row = new QWidget(parent);
	row->setFixedHeight(kBottomRowHeight);
	auto *l = new QHBoxLayout(row);
	l->setContentsMargins(4, 0, 4, 0);
	l->setSpacing(2);
	strip->addWidget(row);
	return l;
}

} // namespace

// ---------------------------------------------------------------- 입력 채널 스트립

class MixerStrip : public QFrame {
public:
	MixerStrip(AudioMixerPanel *panel, core::Studio &studio, core::Input *input, QWidget *parent)
		: QFrame(parent),
		  studio_(studio),
		  input_(input)
	{
		setObjectName(QStringLiteral("MixerStrip"));
		setAttribute(Qt::WA_StyledBackground);
		setFixedWidth(kStripWidth);

		auto *l = new QVBoxLayout(this);
		l->setContentsMargins(0, 0, 0, 4);
		l->setSpacing(4);

		name_ = new QLabel(this);
		name_->setObjectName(QStringLiteral("StripName"));
		name_->setAlignment(Qt::AlignCenter);
		name_->setFixedHeight(18);
		l->addWidget(name_);

		auto *panRow = new QHBoxLayout();
		panRow->setContentsMargins(8, 0, 8, 0);
		pan_ = new PanSlider(this);
		panRow->addWidget(pan_);
		l->addLayout(panRow);

		// 왼쪽 버튼 열 + 페이더·미터
		auto *body = new QHBoxLayout();
		body->setContentsMargins(4, 0, 4, 0);
		body->setSpacing(4);
		auto *col = new QVBoxLayout();
		col->setSpacing(3);
		auto *gear = squareButton(QString(), QStringLiteral("gear"), "stripTool", QStringLiteral("Input Settings"), this);
		solo_ = squareButton(QStringLiteral("S"), QString(), "stripSolo", QStringLiteral("Solo: hear only this channel in the headphones"),
				     this);
		afv_ = squareButton(QStringLiteral("⇄"), QString(), "stripAfv",
				    QStringLiteral("Automatically mix audio: sound is on only while the input is in the Output or an Overlay"), this);
		audio_ = squareButton(QString(), QStringLiteral("speaker"), "stripAudio",
				      QStringLiteral("Audio On / Off (green = on)"), this);
		for (QToolButton *b : {solo_, afv_, audio_})
			b->setCheckable(true);
		for (QToolButton *b : {gear, solo_, afv_, audio_})
			col->addWidget(b);
		col->addStretch(1);
		body->addLayout(col);
		// 스테레오·한쪽만: 페이더 하나 + L/R 미터
		stereoBlock_ = new QWidget(this);
		stereoBlock_->setLayout(faderBlock(stereoBlock_, fader_, level_));
		stereoBlock_->layout()->setContentsMargins(0, 0, 0, 0);
		body->addWidget(stereoBlock_, 1);
		// 좌우 따로 (vMix Separate Mono): L·R 페이더와 미터를 나란히 (D-054)
		separateBlock_ = new QWidget(this);
		{
			auto *sl = new QHBoxLayout(separateBlock_);
			sl->setContentsMargins(0, 0, 0, 0);
			sl->setSpacing(3);
			static const char *names[2] = {"L", "R"};
			for (int c = 0; c < 2; ++c) {
				auto *cl = new QVBoxLayout();
				cl->setSpacing(2);
				auto *tag = new QLabel(QString::fromLatin1(names[c]), separateBlock_);
				tag->setObjectName(QStringLiteral("ChannelTag"));
				tag->setAlignment(Qt::AlignCenter);
				cl->addWidget(tag);
				auto *row = new QHBoxLayout();
				row->setSpacing(1);
				chFader_[c] = makeFader(separateBlock_);
				row->addWidget(chFader_[c]);
				chLevel_[c] = new LevelMeter(Qt::Vertical, separateBlock_);
				chLevel_[c]->setFixedWidth(6);
				row->addWidget(chLevel_[c]);
				cl->addLayout(row, 1);
				sl->addLayout(cl);
				connect(chFader_[c], &QSlider::valueChanged, this, [this, c](int v) {
					studio_.setInputChannelGain(input_, c, scale_.mulFromSlider(v));
				});
			}
		}
		body->addWidget(separateBlock_, 1);
		l->addLayout(body, 1);

		auto *bl = bottomRow(l, this);
		for (int i = 0; i < kBusCount; ++i) {
			auto *b = stripButton(busLetter(i), "stripBus", QString(), this);
			b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred); // 단추가 늘어도 스트립 폭은 그대로
			bl->addWidget(b, 1);
			busButtons_[i] = b;
			connect(b, &QPushButton::toggled, this, [this, i](bool on) { studio_.setInputBus(input_, 1u << i, on); });
			if (i == 0)
				continue;
			// vMix: A·B 단추 오른쪽 클릭으로 나머지 버스를 고른다
			b->setContextMenuPolicy(Qt::CustomContextMenu);
			connect(b, &QWidget::customContextMenuRequested, this, [this, panel, b](const QPoint &at) {
				auto *menu = new QMenu(this);
				menu->setAttribute(Qt::WA_DeleteOnClose);
				panel->fillBusMenu(menu, input_);
				menu->popup(b->mapToGlobal(at));
			});
		}

		connect(fader_, &QSlider::valueChanged, this, [this](int v) {
			studio_.setInputVolume(input_, scale_.mulFromSlider(v));
		});
		connect(pan_, &QSlider::valueChanged, this, [this](int v) {
			pan_->setToolTip(panText(v));
			studio_.setInputBalance(input_, float(v) / kPanSteps);
		});
		// vMix처럼 톱니 단추는 이 입력의 오디오 설정 창을 연다 (D-055)
		gear->setToolTip(QStringLiteral("Audio Settings"));
		connect(gear, &QToolButton::clicked, this, [panel, input]() { emit panel->inputAudioRequested(input); });
		connect(afv_, &QToolButton::toggled, this, [this](bool on) { studio_.setInputAfv(input_, on); });
		connect(audio_, &QToolButton::toggled, this, [this](bool on) { studio_.setInputMuted(input_, !on); });
		connect(solo_, &QToolButton::toggled, this, [this](bool on) { studio_.setInputSolo(input_, on); });

		meter_.attach(input);
		refresh();
	}

	~MixerStrip() override { meter_.attach(nullptr); }

	static QString modeText(core::ChannelMode m)
	{
		switch (m) {
		case core::ChannelMode::MonoLeft:
			return QStringLiteral("Left only (Mono)");
		case core::ChannelMode::MonoRight:
			return QStringLiteral("Right only (Mono)");
		case core::ChannelMode::SeparateMono:
			return QStringLiteral("Separate Left and Right");
		default:
			return QStringLiteral("Stereo");
		}
	}

	core::Input *input() const { return input_; }

	void refresh()
	{
		const QString full = QStringLiteral("%1  %2").arg(input_->number()).arg(QString::fromStdString(input_->name()));
		name_->setText(name_->fontMetrics().elidedText(full, Qt::ElideRight, kStripWidth - 8));
		name_->setToolTip(QStringLiteral("%1\nChannel: %2").arg(full, modeText(input_->channelMode())));

		const core::ChannelMode mode = input_->channelMode();
		const bool separate = mode == core::ChannelMode::SeparateMono;
		if (stereoBlock_->isHidden() != separate)
			stereoBlock_->setHidden(separate);
		if (separateBlock_->isHidden() == separate)
			separateBlock_->setHidden(!separate);
		static const char *chName[2] = {"L (left microphone)", "R (right microphone)"};
		for (int c = 0; c < 2; ++c) {
			const QSignalBlocker bc(chFader_[c]);
			chFader_[c]->setValue(scale_.sliderFromMul(input_->channelGain(c)));
			chFader_[c]->setToolTip(
				QStringLiteral("%1 Volume %2").arg(QString::fromUtf8(chName[c]), dbText(input_->channelGain(c))));
		}

		const QSignalBlocker b1(fader_), b2(afv_), b3(audio_), b4(solo_), b5(pan_);
		fader_->setValue(scale_.sliderFromMul(input_->volume()));
		fader_->setToolTip(QStringLiteral("Volume %1").arg(dbText(input_->volume())));
		pan_->setValue(int(std::lround(input_->balance() * kPanSteps)));
		pan_->setToolTip(panText(pan_->value()));
		afv_->setChecked(input_->isAfv());
		audio_->setChecked(!input_->isMuted());
		audio_->setIcon(theme::icon(input_->isMuted() ? QStringLiteral("speaker-mute") : QStringLiteral("speaker"),
					    QColor(0xf0, 0xf0, 0xf0)));
		solo_->setChecked(input_->isSolo());
		const bool all = prefs::flag(prefs::kAllBusButtons);
		QStringList hidden; // 단추가 없는 버스 중 켜진 것
		for (int i = 0; i < kBusCount; ++i) {
			const QSignalBlocker bb(busButtons_[i]);
			const bool on = input_->buses() & (1u << i);
			busButtons_[i]->setChecked(on);
			busButtons_[i]->setVisible(all || i < 3);
			if (on && !all && i >= 3)
				hidden << busLetter(i);
		}
		for (int i = 0; i < kBusCount; ++i) {
			QString tip = QStringLiteral("Send to %1").arg(i == 0 ? QStringLiteral("Master") : busLabel(i));
			if (i > 0)
				tip += QStringLiteral("\nRight click for more buses");
			if (i > 0 && !hidden.isEmpty())
				tip += QStringLiteral("\nAlso sent to: %1").arg(hidden.join(QStringLiteral(", ")));
			busButtons_[i]->setToolTip(tip);
		}

		// 지금 소리가 나가는 채널(AFV 꺼짐, 또는 AFV 켜짐 + 프로그램·오버레이에 있음)은 이름 칸을 밝힌다
		const bool live = !input_->isMuted() && obs_source_active(input_->content());
		if (property("live").toBool() != live) {
			setProperty("live", live);
			repolish(this);
			repolish(name_);
		}
	}

	void tick()
	{
		float l, r;
		meter_.takePeaks(l, r);
		level_->setLevels(l, r);
		if (input_->channelMode() == core::ChannelMode::SeparateMono) {
			input_->takeChannelPeaks(0, l, r, true);
			chLevel_[0]->setLevels(l, l);
			chLevel_[1]->setLevels(r, r);
		}
	}

private:
	core::Studio &studio_;
	core::Input *input_;
	core::AudioMeter meter_;
	FaderScale scale_;
	QLabel *name_ = nullptr;
	LevelMeter *level_ = nullptr;
	QSlider *fader_ = nullptr;
	QSlider *pan_ = nullptr;
	QToolButton *afv_ = nullptr;
	QToolButton *audio_ = nullptr;
	QToolButton *solo_ = nullptr;
	QPushButton *busButtons_[kBusCount] = {};
	QWidget *stereoBlock_ = nullptr;
	QWidget *separateBlock_ = nullptr;
	QSlider *chFader_[2] = {};
	LevelMeter *chLevel_[2] = {};
};

// ---------------------------------------------------------------- 출력 스트립 (MASTER / BUS A ~ D)

class BusStrip : public QFrame {
public:
	BusStrip(core::Studio &studio, int bus, QWidget *parent) : QFrame(parent), studio_(studio), bus_(bus)
	{
		setObjectName(QStringLiteral("MixerStrip"));
		setProperty("bus", true);
		setAttribute(Qt::WA_StyledBackground);
		setFixedWidth(bus == 0 ? kStripWidth : kBusStripWidth);

		auto *l = new QVBoxLayout(this);
		l->setContentsMargins(0, 0, 0, 4);
		l->setSpacing(4);

		auto *name = new QLabel(busLabel(bus), this);
		name->setObjectName(QStringLiteral("StripName"));
		name->setProperty("master", bus == 0);
		name->setAlignment(Qt::AlignCenter);
		name->setFixedHeight(18);
		name->setToolTip(QStringLiteral("Recorded and streamed on audio track %1").arg(bus + 1));
		l->addWidget(name);
		l->addSpacing(kPanRowHeight); // 입력 스트립의 좌우 균형 줄 자리 (페이더 높이 맞춤)

		auto *body = new QHBoxLayout();
		body->setContentsMargins(4, 0, 4, 0);
		body->setSpacing(4);
		if (bus == 0) {
			column_ = new QVBoxLayout();
			column_->setSpacing(3);
			body->addLayout(column_);
		}
		body->addLayout(faderBlock(this, fader_, level_), 1);
		l->addLayout(body, 1);
		bottom_ = bottomRow(l, this);
		if (bus > 0) {
			// vMix: 버스 아래 M = 이 버스를 MASTER와 헤드폰에도 섞기
			toMaster_ = stripButton(QStringLiteral("M"), "stripBus", QStringLiteral("Send %1 to Master and Headphones").arg(busLabel(bus)), this);
			toMaster_->setFixedWidth(kBusButton);
			bottom_->addWidget(toMaster_);
			connect(toMaster_, &QPushButton::toggled, this, [this](bool on) { studio_.setBusToMaster(bus_, on); });
		}

		connect(fader_, &QSlider::valueChanged, this, [this](int v) {
			const float mul = scale_.mulFromSlider(v);
			if (bus_ == 0)
				studio_.setMasterVolume(mul);
			else
				studio_.setBusVolume(bus_, mul);
		});
		refresh();
	}

	// MASTER 스트립 왼쪽 열에 버튼 넣기 (설정·헤드폰)
	void addColumnButton(QToolButton *b)
	{
		if (column_)
			column_->addWidget(b);
	}
	void addColumnSpacing(int px)
	{
		if (column_)
			column_->addSpacing(px);
	}
	// MASTER 소리 켜기/끄기 버튼 (vMix: 초록 스피커). 열 맨 아래에 넣는다
	void finishColumn()
	{
		if (!column_)
			return;
		mute_ = squareButton(QString(), QStringLiteral("speaker"), "stripAudio",
				     QStringLiteral("Master Audio On / Off (green = on)\nBuses A to D are not affected. Headphones are muted too"), this);
		mute_->setCheckable(true);
		connect(mute_, &QToolButton::toggled, this, [this](bool on) { studio_.setMasterMuted(!on); });
		column_->addWidget(mute_);
		column_->addStretch(1);
	}
	// 아래 줄에 넣기 (MASTER: 헤드폰 장치 버튼 · 헤드폰 볼륨 다이얼)
	void addBottomWidget(QWidget *w) { bottom_->addWidget(w); }
	void finishBottom() { bottom_->addStretch(1); }

	void refresh()
	{
		const bool master = bus_ == 0;
		const QSignalBlocker block(fader_);
		const float mul = studio_.audio().busVolume(bus_);
		fader_->setValue(scale_.sliderFromMul(mul));
		if (toMaster_) {
			const QSignalBlocker bt(toMaster_);
			toMaster_->setChecked(studio_.audio().busToMaster(bus_));
		}
		if (mute_) {
			const bool muted = studio_.audio().isMasterMuted();
			const QSignalBlocker bm(mute_);
			mute_->setChecked(!muted);
			mute_->setIcon(theme::icon(muted ? QStringLiteral("speaker-mute") : QStringLiteral("speaker"),
						   QColor(0xf0, 0xf0, 0xf0)));
		}
		fader_->setToolTip(master ? QStringLiteral("Master Volume %1 (applies to every input sent to Master)").arg(dbText(mul))
					  : QStringLiteral("%1 Volume %2 (applies to every input sent to this bus, independent of Master)")
						    .arg(busLabel(bus_), dbText(mul)));
	}

	void tick()
	{
		float l, r;
		studio_.audio().takeBusPeaks(bus_, l, r);
		level_->setLevels(l, r);
	}

private:
	core::Studio &studio_;
	FaderScale scale_;
	int bus_ = 0;
	QVBoxLayout *column_ = nullptr;
	QHBoxLayout *bottom_ = nullptr;
	QToolButton *mute_ = nullptr;
	QPushButton *toMaster_ = nullptr;
	LevelMeter *level_ = nullptr;
	QSlider *fader_ = nullptr;
};

// ---------------------------------------------------------------- 패널

AudioMixerPanel::AudioMixerPanel(core::Studio &studio, QWidget *parent) : QFrame(parent), studio_(studio)
{
	setObjectName(QStringLiteral("RightPanel"));
	setAttribute(Qt::WA_StyledBackground);

	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(0, 0, 0, 0);
	root->setSpacing(0);

	// ---- 위 탭 (vMix: 오른쪽 위 "Audio Mixer" 탭 + 초록 줄) ----
	auto *tabBar = new QWidget(this);
	tabBar->setObjectName(QStringLiteral("PanelTabBar"));
	tabBar->setAttribute(Qt::WA_StyledBackground);
	auto *tabs = new QHBoxLayout(tabBar);
	tabs->setContentsMargins(0, 0, 0, 2); // 아래 초록 줄이 끝까지 보이게
	tabs->setSpacing(2);
	// vMix: 믹서 왼쪽 위 핀 = 믹서를 따로 떼어 낸 창으로 (다시 누르거나 창을 닫으면 제자리로, D-042)
	pin_ = new QToolButton(tabBar);
	pin_->setObjectName(QStringLiteral("PanelPin"));
	pin_->setIcon(theme::icon(QStringLiteral("pin"), QColor(0xe8, 0xe8, 0xe8)));
	pin_->setIconSize(QSize(13, 13));
	pin_->setFocusPolicy(Qt::NoFocus);
	pin_->setCheckable(true);
	pin_->setToolTip(QStringLiteral("Pop out the Audio Mixer"));
	// 클릭·접근성 토글 모두 받도록 toggled (setDetached는 신호를 막고 표시만 바꿈)
	connect(pin_, &QToolButton::toggled, this, [this](bool on) { emit detachRequested(on); });
	tabs->addWidget(pin_);
	tabs->addStretch(1);
	auto *tabGroup = new QButtonGroup(this);
	tabGroup->setExclusive(true);
	const std::pair<const char *, const char *> tabItems[] = {{"Audio Mixer", "speaker"}, {"Streaming", "broadcast"}};
	for (int i = 0; i < 2; ++i) {
		auto *t = new QPushButton(theme::icon(QString::fromLatin1(tabItems[i].second), QColor(0xe8, 0xe8, 0xe8)),
					  QLatin1Char(' ') + QString::fromUtf8(tabItems[i].first), tabBar);
		t->setProperty("role", "panelTab");
		t->setIconSize(QSize(13, 13));
		t->setCheckable(true);
		t->setChecked(i == 0);
		t->setFocusPolicy(Qt::NoFocus);
		tabGroup->addButton(t, i);
		tabs->addWidget(t);
	}
	root->addWidget(tabBar);
	tabBar_ = tabBar;

	pages_ = new QStackedWidget(this);
	root->addWidget(pages_, 1);
	connect(tabGroup, &QButtonGroup::idToggled, this, [this](int id, bool on) {
		if (on && id < pages_->count())
			pages_->setCurrentIndex(id);
	});
	tabGroup_ = tabGroup;

	// ---- 믹서: [출력] MASTER · BUS A ~ D | [입력] 입력 스트립 ----
	auto *mixerPage = new QWidget(pages_);
	mixerPage->setObjectName(QStringLiteral("MixerPage"));
	pages_->addWidget(mixerPage);
	auto *mixer = new QHBoxLayout(mixerPage);
	mixer->setContentsMargins(6, 6, 6, 6);
	mixer->setSpacing(4);

	outputsLabel_ = new SideLabel(QStringLiteral("Outputs"), mixerPage);
	mixer->addWidget(outputsLabel_, 0, Qt::AlignTop);
	for (int i = 0; i < kBusCount; ++i) {
		buses_[i] = new BusStrip(studio_, i, mixerPage);
		mixer->addWidget(buses_[i], 0, Qt::AlignTop);
	}
	auto *audioGear = squareButton(QString(), QStringLiteral("gear"), "stripTool", QStringLiteral("Audio Settings"), buses_[0]);
	connect(audioGear, &QToolButton::clicked, this, [this]() { emit busAudioRequested(0); });
	buses_[0]->addColumnButton(audioGear);
	buses_[0]->addColumnSpacing(10);
	auto *info = squareButton(QStringLiteral("i"), QString(), "stripTool", QStringLiteral("Audio Status"), buses_[0]);
	info->setObjectName(QStringLiteral("AudioInfo"));
	connect(info, &QToolButton::clicked, this,
		[this, info]() { showAudioInfo(info->mapToGlobal(QPoint(info->width() + 4, 0))); });
	buses_[0]->addColumnButton(info);
	headphones_ = squareButton(QString(), QStringLiteral("headphones"), "stripTool", QString(), buses_[0]);
	headphones_->setObjectName(QStringLiteral("Headphones"));
	headphones_->setPopupMode(QToolButton::InstantPopup);
	auto *hpMenu = new QMenu(headphones_);
	connect(hpMenu, &QMenu::aboutToShow, this, [this, hpMenu]() { fillHeadphonesMenu(hpMenu); });
	headphones_->setMenu(hpMenu);
	buses_[0]->finishColumn();
	buses_[0]->addBottomWidget(headphones_);
	hpKnob_ = new Knob(buses_[0]);
	connect(hpKnob_, &QDial::valueChanged, this, [this](int v) {
		studio_.audio().setHeadphoneVolume(knobToMul(v));
		QSettings().setValue(QString::fromLatin1(kHeadphoneVolumeKey), v);
		updateHeadphoneKnob();
	});
	buses_[0]->addBottomWidget(hpKnob_);
	buses_[0]->finishBottom();
	// BUS A ~ D: 아래 줄에 출력 장치 버튼 (vMix Audio Outputs)
	for (int bus = 1; bus < kBusCount; ++bus) {
		auto *b = squareButton(QString(), QStringLiteral("speaker"), "stripTool", QString(), buses_[bus]);
		b->setObjectName(QStringLiteral("BusDevice"));
		b->setFixedWidth(kBusButton);
		b->setPopupMode(QToolButton::InstantPopup);
		auto *menu = new QMenu(b);
		connect(menu, &QMenu::aboutToShow, this, [this, menu, bus]() { fillBusDeviceMenu(menu, bus); });
		b->setMenu(menu);
		// 설정 톱니 (D-072) + 장치 버튼
		auto *gear = squareButton(QString(), QStringLiteral("gear"), "stripTool", QStringLiteral("Audio Settings"), buses_[bus]);
		gear->setFixedWidth(kBusButton);
		connect(gear, &QToolButton::clicked, this, [this, bus]() { emit busAudioRequested(bus); });
		buses_[bus]->addBottomWidget(gear);
		buses_[bus]->addBottomWidget(b);
		busDevices_[bus - 1] = b;
		updateBusDeviceButton(bus);
	}

	mixer->addSpacing(4);
	inputsLabel_ = new SideLabel(QStringLiteral("Input"), mixerPage);
	mixer->addWidget(inputsLabel_, 0, Qt::AlignTop);
	scroll_ = new QScrollArea(mixerPage);
	scroll_->setObjectName(QStringLiteral("MixerScroll"));
	scroll_->setFrameShape(QFrame::NoFrame);
	scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	scroll_->setMinimumHeight(0);
	scroll_->setWidgetResizable(true);
	strips_ = new QWidget();
	strips_->setObjectName(QStringLiteral("MixerStrips"));
	scroll_->setWidget(strips_);
	scroll_->installEventFilter(this); // 크기가 바뀌면 줄을 다시 나눈다
	mixer->addWidget(scroll_, 1);
	emptyHint_ = new QLabel(QStringLiteral("No inputs with audio\nAdd an audio or video input\nto see it here"),
				scroll_->viewport());
	emptyHint_->setObjectName(QStringLiteral("InputEmptyHint"));
	emptyHint_->setAlignment(Qt::AlignCenter);
	emptyHint_->setAttribute(Qt::WA_TransparentForMouseEvents);

	// ---- 송출 채널 탭 ----
	channelsFull_ = new ChannelList(studio_, true, pages_);
	pages_->addWidget(channelsFull_);
	connect(channelsFull_, &ChannelList::edited, this, &AudioMixerPanel::outputsEdited);

	updateHeadphonesButton();
	syncInputs();
}

AudioMixerPanel::~AudioMixerPanel()
{
	for (auto &[input, strip] : inputStrips_)
		delete strip;
	inputStrips_.clear();
}

void AudioMixerPanel::syncInputs()
{
	const auto &inputs = studio_.inputs();
	for (auto it = inputStrips_.begin(); it != inputStrips_.end();) {
		// 지워졌거나 "믹서에 보이기"를 끈 입력은 스트립을 뺀다
		const bool alive = std::any_of(inputs.begin(), inputs.end(), [&](const std::unique_ptr<core::Input> &in) {
			return in.get() == it->first && in->audioOptions().visibleInMixer;
		});
		if (!alive) {
			shown_.erase(std::remove(shown_.begin(), shown_.end(), it->second), shown_.end());
			delete it->second;
			it = inputStrips_.erase(it);
		} else {
			++it;
		}
	}
	for (const auto &in : inputs) {
		if (!in->hasAudio() || !in->audioOptions().visibleInMixer || inputStrips_.count(in.get()))
			continue;
		inputStrips_[in.get()] = new MixerStrip(this, studio_, in.get(), strips_);
	}
	relayout();
	refresh();
}

void AudioMixerPanel::dropInput(core::Input *input)
{
	auto it = inputStrips_.find(input);
	if (it == inputStrips_.end())
		return;
	shown_.erase(std::remove(shown_.begin(), shown_.end(), it->second), shown_.end());
	delete it->second;
	inputStrips_.erase(it);
}

void AudioMixerPanel::relayout()
{
	shown_.clear();
	for (const auto &in : studio_.inputs()) {
		auto it = inputStrips_.find(in.get());
		if (it == inputStrips_.end())
			continue;
		const bool shown = !filter_ || filter_(in.get());
		it->second->setVisible(shown);
		if (shown)
			shown_.push_back(it->second);
	}
	emptyHint_->setVisible(shown_.empty());
	fitWidth();
	placeStrips();
	emptyHint_->setGeometry(QRect(QPoint(0, 0), scroll_->viewport()->size()));
}

void AudioMixerPanel::refresh()
{
	for (auto &[input, strip] : inputStrips_)
		strip->refresh();
	for (BusStrip *b : buses_)
		b->refresh();
	// vMix처럼 BUS A ~ D는 쓰일 때만 보인다: 켰거나 출력 장치가 정해졌거나, 어떤 입력이 그 버스로 보내고 있을 때
	for (int bus = 1; bus < kBusCount; ++bus) {
		bool used = busEnabled_[bus] || !studio_.audio().busOutput(bus).deviceId().empty() || studio_.audio().busToMaster(bus);
		for (const auto &in : studio_.inputs())
			used = used || (in->hasAudio() && (in->buses() & (1u << bus)));
		if (buses_[bus]->isVisibleTo(this) != used)
			buses_[bus]->setVisible(used);
	}
	fitWidth();
}

namespace {
constexpr int kPageMargin = 6, kStripGap = 4, kSideWidth = 22, kScrollBar = 8;
constexpr int kAutoStrips = 3;     // 폭을 정하지 않았을 때 한 줄에 보일 입력 스트립
constexpr int kInputsMinWidth = 290; // 입력 창에 남길 폭 (타일 하나)
} // namespace

// 입력 스트립을 뺀 폭: 여백 · [출력] · MASTER · 보이는 버스 · [입력] · 스크롤 막대
int AudioMixerPanel::busesWidth() const
{
	int w = kPageMargin * 2 + kSideWidth + kStripGap + kStripWidth;
	for (int bus = 1; bus < kBusCount; ++bus)
		if (buses_[bus]->isVisibleTo(this))
			w += kStripGap + kBusStripWidth;
	return w + kStripGap + 4 + kStripGap + kSideWidth + kStripGap + kScrollBar + 2;
}

void AudioMixerPanel::fitWidth()
{
	const auto strips = [](int n) { return n * kStripWidth + (n - 1) * kStripGap; };
	const int n = int(shown_.size()), base = busesWidth();
	if (detached_ || fill_) {
		// 떼어 낸 창이나 아래 줄을 채울 때는 폭을 고정하지 않는다 (처음 떼어 낼 때의 폭만 알려 줌)
		fitted_ = std::clamp(base + (n > 0 ? strips(n) : 180), 300, 900);
		return;
	}
	const int least = base + strips(1);
	const int most = std::max(least, (parentWidget() ? parentWidget()->width() : 1280) - kInputsMinWidth);
	const int w = std::clamp(userWidth_ > 0 ? userWidth_ : base + (n > 0 ? strips(std::min(n, kAutoStrips)) : 180), least, most);
	if (minimumWidth() != w || maximumWidth() != w)
		setFixedWidth(w);
}

void AudioMixerPanel::setUserWidth(int width)
{
	userWidth_ = width;
	fitWidth();
}

void AudioMixerPanel::setRowPanelHeight(int height)
{
	if (rowPanelHeight_ == height)
		return;
	rowPanelHeight_ = height;
	placeStrips();
}

int AudioMixerPanel::stripMinHeight() const
{
	int h = 0;
	for (const BusStrip *b : buses_)
		h = std::max(h, b->minimumSizeHint().height());
	for (const MixerStrip *s : shown_)
		h = std::max(h, s->minimumSizeHint().height());
	return h;
}

int AudioMixerPanel::lowestHeight() const
{
	return tabBar_->sizeHint().height() + kPageMargin * 2 + stripMinHeight();
}

void AudioMixerPanel::placeStrips()
{
	const int n = int(shown_.size()), least = stripMinHeight();
	const QSize area = scroll_->size();
	const auto columns = [](int width) { return std::max(1, (width + kStripGap) / (kStripWidth + kStripGap)); };
	const auto rowsFor = [n](int cols) { return std::max(1, (n + cols - 1) / cols); };
	const auto total = [](int rows, int h) { return rows * h + (rows - 1) * kStripGap; };
	// 메인 창 안: 줄 높이는 정해져 있고 자리가 모자랄 때만 줄인다. 떼어 낸 창: 창 높이를 줄 수로 나눠 채운다
	const auto rowHeight = [&](int rows) {
		const int room = (area.height() - (rows - 1) * kStripGap) / rows;
		const int fixed = rowPanelHeight_ - tabBar_->sizeHint().height() - kPageMargin * 2;
		return std::max(least, detached_ ? room : std::min(area.height(), fixed));
	};
	int cols = columns(area.width());
	if (total(rowsFor(cols), rowHeight(rowsFor(cols))) > area.height())
		cols = columns(area.width() - kScrollBar); // 세로 스크롤 막대 자리
	const int rows = rowsFor(cols), h = rowHeight(rows), all = total(rows, h);
	for (int i = 0; i < n; ++i)
		shown_[size_t(i)]->setGeometry((i % cols) * (kStripWidth + kStripGap), (i / cols) * (h + kStripGap), kStripWidth, h);
	strips_->setMinimumHeight(all);
	scroll_->verticalScrollBar()->setSingleStep(std::max(1, h / 4));
	for (BusStrip *b : buses_)
		b->setFixedHeight(h);
	outputsLabel_->setFixedHeight(h);
	inputsLabel_->setFixedHeight(std::max(h, std::min(all, area.height())));
	emptyHint_->setGeometry(QRect(QPoint(0, 0), scroll_->viewport()->size()));
	setMinimumHeight(lowestHeight()); // 지금 줄 높이가 아니라 스트립이 잘리지 않는 높이까지 줄일 수 있게
}

bool AudioMixerPanel::eventFilter(QObject *watched, QEvent *event)
{
	if (watched == scroll_ && event->type() == QEvent::Resize)
		placeStrips();
	return QFrame::eventFilter(watched, event);
}

void AudioMixerPanel::setDetached(bool detached)
{
	detached_ = detached;
	{
		const QSignalBlocker block(pin_);
		pin_->setChecked(detached);
	}
	pin_->setToolTip(detached ? QStringLiteral("Return the Audio Mixer to the main window")
				  : QStringLiteral("Pop out the Audio Mixer"));
	if (detached) {
		setMinimumWidth(300);
		setMaximumWidth(QWIDGETSIZE_MAX);
	}
	fitWidth();
	placeStrips();
}

void AudioMixerPanel::setFillWidth(bool fill)
{
	if (fill_ == fill)
		return;
	fill_ = fill;
	if (fill) {
		setMinimumWidth(300);
		setMaximumWidth(QWIDGETSIZE_MAX);
	}
	fitWidth();
}

int AudioMixerPanel::fittedWidth()
{
	const bool was = detached_;
	detached_ = true;
	fitWidth();
	detached_ = was;
	return fitted_;
}

void AudioMixerPanel::tick()
{
	for (auto &[input, strip] : inputStrips_)
		strip->tick();
	for (BusStrip *b : buses_)
		b->tick();
	if (emptyHint_->isVisible())
		emptyHint_->setGeometry(QRect(QPoint(0, 0), scroll_->viewport()->size()));
}

namespace {
QString busKey(int bus, const char *what)
{
	return QStringLiteral("audio/bus%1%2").arg(busLetter(bus), QLatin1String(what));
}
} // namespace

// ---------------------------------------------------------------- 오디오 상태 (MASTER "i")

QString AudioMixerPanel::audioInfoText()
{
	obs_audio_info oai = {};
	const bool ok = obs_get_audio_info(&oai);
	const auto &audio = studio_.audio();
	int count = 0, muted = 0;
	QStringList solo;
	for (const auto &in : studio_.inputs()) {
		if (!in->hasAudio())
			continue;
		++count;
		if (in->isMuted())
			++muted;
		if (in->isSolo())
			solo << QString::fromStdString(in->name());
	}
	const bool hp = !audio.monitoringDeviceId().empty();
	QString speakers = QStringLiteral("-");
	if (ok)
		speakers = oai.speakers == SPEAKERS_MONO ? QStringLiteral("Mono")
			   : oai.speakers == SPEAKERS_STEREO ? QStringLiteral("Stereo")
							     : QStringLiteral("%1 Channels").arg(int(oai.speakers));
	const QString row = QStringLiteral("<tr><td style='color:#9a9a9a; padding-right:12px'>%1</td><td>%2</td></tr>");
	QString html = QStringLiteral("<b>Audio Status</b><table style='margin-top:6px'>");
	html += row.arg(QStringLiteral("Sample Rate"), ok ? QStringLiteral("%1 Hz").arg(oai.samples_per_sec) : QStringLiteral("-"));
	html += row.arg(QStringLiteral("Channel"), speakers);
	html += row.arg(QStringLiteral("MASTER"),
			audio.isMasterMuted() ? QStringLiteral("<span style='color:#ff6a5e'>Off</span>")
					      : dbText(audio.masterVolume()));
	for (int bus = 1; bus < kBusCount; ++bus) {
		if (!buses_[bus]->isVisibleTo(this))
			continue;
		const auto &out = audio.busOutput(bus);
		QString text = dbText(audio.busVolume(bus));
		if (audio.busToMaster(bus))
			text += QStringLiteral(" · to Master");
		if (!out.deviceId().empty())
			text += QStringLiteral(" · ") + QString::fromStdString(out.deviceName()).toHtmlEscaped();
		html += row.arg(busLabel(bus), text);
	}
	html += row.arg(QStringLiteral("Audio Delay"), audio.isSyncAuto() ? QStringLiteral("%1 ms · Cameras %2 ms (Auto)").arg(audio.syncOffsetMs()).arg(core::AudioMixer::autoSyncOffsetMs(true))
						   : QStringLiteral("%1 ms").arg(audio.syncOffsetMs()));
	html += row.arg(QStringLiteral("Headphones"), hp ? headphoneName_.toHtmlEscaped() : QStringLiteral("Disabled"));
	if (hp)
		html += row.arg(QStringLiteral("Headphones Volume"), dbText(audio.headphoneVolume()));
	html += row.arg(QStringLiteral("Audio Input"), QStringLiteral("%1 (%2 off)").arg(count).arg(muted));
	html += row.arg(QStringLiteral("Solo"), solo.isEmpty() ? QStringLiteral("None") : solo.join(QStringLiteral(", ")).toHtmlEscaped());
	html += QStringLiteral("</table>");
	return html;
}

void AudioMixerPanel::showAudioInfo(const QPoint &globalPos)
{
	// 바깥을 누르면 닫히는 작은 창
	auto *popup = new QFrame(this, Qt::Popup);
	popup->setObjectName(QStringLiteral("AudioInfoPopup"));
	popup->setAttribute(Qt::WA_DeleteOnClose);
	popup->setAttribute(Qt::WA_StyledBackground);
	auto *l = new QVBoxLayout(popup);
	l->setContentsMargins(10, 8, 10, 8);
	auto *label = new QLabel(audioInfoText(), popup);
	label->setTextFormat(Qt::RichText);
	l->addWidget(label);
	popup->adjustSize();
	popup->move(globalPos);
	popup->show();
}

// ---------------------------------------------------------------- 헤드폰

void AudioMixerPanel::fillHeadphonesMenu(QMenu *menu)
{
	menu->clear();
	const QString current = QString::fromStdString(studio_.audio().monitoringDeviceId());
	QAction *off = menu->addAction(QStringLiteral("Disabled"));
	off->setCheckable(true);
	off->setChecked(current.isEmpty());
	connect(off, &QAction::triggered, this, [this]() { setHeadphones(QString(), QString(), true); });
	menu->addSeparator();
	for (const auto &dev : core::AudioMixer::monitoringDevices()) {
		const QString name = QString::fromStdString(dev.name);
		const QString id = QString::fromStdString(dev.id);
		QAction *a = menu->addAction(name);
		a->setCheckable(true);
		a->setChecked(id == current);
		connect(a, &QAction::triggered, this, [this, name, id]() { setHeadphones(name, id, true); });
	}
}

void AudioMixerPanel::setHeadphones(const QString &name, const QString &id, bool interactive)
{
	std::string error;
	const bool ok = studio_.audio().setMonitoringDevice(name.toStdString(), id.toStdString(), error);
	if (!ok) {
		blog(LOG_WARNING, "[audio] 헤드폰 장치: %s", error.c_str());
		if (interactive)
			QMessageBox::warning(this, QStringLiteral("Headphones Device"), QString::fromStdString(error));
	}
	headphoneName_ = ok ? name : QString();
	updateHeadphonesButton();
	if (interactive || ok) {
		QSettings settings;
		settings.setValue(QString::fromLatin1(kHeadphoneNameKey), ok ? name : QString());
		settings.setValue(QString::fromLatin1(kHeadphoneIdKey), ok ? id : QString());
	}
}

void AudioMixerPanel::chooseDevice(int bus, const QString &name, const QString &id)
{
	if (bus < 0)
		setHeadphones(name, id, true);
	else
		setBusDevice(bus, name, id, true);
}

void AudioMixerPanel::setFilter(std::function<bool(const core::Input *)> filter)
{
	filter_ = std::move(filter);
	relayout();
}

void AudioMixerPanel::updateHeadphoneKnob()
{
	const bool on = !studio_.audio().monitoringDeviceId().empty();
	hpKnob_->setEnabled(on);
	hpKnob_->setToolTip(on ? QStringLiteral("Headphones Volume %1 (headphones only, recording and streaming are not affected)")
				       .arg(dbText(studio_.audio().headphoneVolume()))
			       : QStringLiteral("Headphones Volume: select a headphones device first"));
}

void AudioMixerPanel::updateHeadphonesButton()
{
	const bool on = !studio_.audio().monitoringDeviceId().empty();
	headphones_->setToolTip(QStringLiteral("Headphones device: %1\nPlays Master, or only the inputs "
					       "with Solo enabled")
					.arg(on ? headphoneName_ : QStringLiteral("Disabled")));
	if (headphones_->property("on").toBool() != on) {
		headphones_->setProperty("on", on);
		repolish(headphones_);
	}
	updateHeadphoneKnob();
}

// ---------------------------------------------------------------- 버스 단추 메뉴와 출력 장치 (D-038, D-081)

void AudioMixerPanel::fillBusMenu(QMenu *menu, core::Input *input)
{
	const int number = input->number(); // 메뉴가 떠 있는 동안 입력이 지워질 수 있다
	for (int bus = 1; bus < kBusCount; ++bus) {
		QAction *a = menu->addAction(busLetter(bus));
		a->setCheckable(true);
		a->setChecked(input->buses() & (1u << bus));
		connect(a, &QAction::triggered, this, [this, number, bus](bool on) {
			if (core::Input *in = studio_.inputByNumber(number))
				studio_.setInputBus(in, 1u << bus, on);
		});
	}
	menu->addSeparator();
	QAction *all = menu->addAction(QString::fromLatin1(prefs::kAllBusButtons.label));
	all->setCheckable(true);
	all->setChecked(prefs::flag(prefs::kAllBusButtons));
	connect(all, &QAction::triggered, this, [this](bool on) {
		prefs::setFlag(prefs::kAllBusButtons, on);
		refresh();
	});
}

void AudioMixerPanel::fillBusDeviceMenu(QMenu *menu, int bus)
{
	menu->clear();
	const QString current = QString::fromStdString(studio_.audio().busOutput(bus).deviceId());
	QAction *off = menu->addAction(QStringLiteral("None"));
	off->setCheckable(true);
	off->setChecked(current.isEmpty() && !busEnabled_[bus]);
	connect(off, &QAction::triggered, this, [this, bus]() { setBusDevice(bus, QString(), QString(), true); });
	QAction *enabled = menu->addAction(QStringLiteral("Enabled"));
	enabled->setCheckable(true);
	enabled->setChecked(current.isEmpty() && busEnabled_[bus]);
	connect(enabled, &QAction::triggered, this, [this, bus]() { setBusDevice(bus, QString(), QString::fromLatin1(prefs::kBusEnabled), true); });
	menu->addSeparator();
	for (const auto &dev : core::BusOutput::devices()) {
		const QString name = QString::fromStdString(dev.name);
		const QString id = QString::fromStdString(dev.id);
		QAction *a = menu->addAction(name);
		a->setCheckable(true);
		a->setChecked(id == current);
		connect(a, &QAction::triggered, this, [this, bus, name, id]() { setBusDevice(bus, name, id, true); });
	}
}

bool AudioMixerPanel::setBusDevice(int bus, const QString &name, const QString &id, bool interactive)
{
	std::string error;
	// Enabled: 장치로 내보내지 않고 버스만 켠다 (녹화·송출에서 고르거나 MASTER로 보낼 때)
	busEnabled_[bus] = id == QLatin1String(prefs::kBusEnabled);
	const bool ok = studio_.audio().busOutput(bus).setDevice(name.toStdString(), busEnabled_[bus] ? std::string() : id.toStdString(), error);
	if (!ok) {
		blog(LOG_WARNING, "[bus-out] %s: %s", busLabel(bus).toUtf8().constData(), error.c_str());
		if (interactive)
			QMessageBox::warning(this, QStringLiteral("%1 Output Device").arg(busLabel(bus)),
					     QString::fromStdString(error));
	}
	if (interactive || ok) {
		// 사용자가 고른 것은 실패해도 "끔"으로 저장 (다음 시작 때 같은 오류가 반복되지 않게)
		QSettings settings;
		settings.setValue(busKey(bus, "DeviceName"), ok ? name : QString());
		settings.setValue(busKey(bus, "DeviceId"), ok ? id : QString());
	}
	if (bus == 0)
		studio_.audio().syncMasterOutput();
	else
		updateBusDeviceButton(bus);
	refresh();
	return ok;
}

void AudioMixerPanel::updateBusDeviceButton(int bus)
{
	QToolButton *b = busDevices_[bus - 1];
	if (!b)
		return;
	const auto &out = studio_.audio().busOutput(bus);
	const bool on = !out.deviceId().empty();
	b->setToolTip(QStringLiteral("%1 output device: %2\nPlays the inputs sent to this bus (independent of Master)")
			      .arg(busLabel(bus), on ? QString::fromStdString(out.deviceName()) : QStringLiteral("None")));
	if (b->property("on").toBool() != on) {
		b->setProperty("on", on);
		repolish(b);
	}
}

void AudioMixerPanel::restoreHeadphones()
{
	QSettings busSettings;
	for (int bus = 0; bus < kBusCount; ++bus) {
		const QString id = busSettings.value(busKey(bus, "DeviceId")).toString();
		if (!id.isEmpty())
			setBusDevice(bus, busSettings.value(busKey(bus, "DeviceName")).toString(), id, false);
	}

	QSettings settings;
	const QString id = settings.value(QString::fromLatin1(kHeadphoneIdKey)).toString();
	const QString name = settings.value(QString::fromLatin1(kHeadphoneNameKey)).toString();
	{
		// 헤드폰 볼륨 (없으면 0 dB). 장치보다 먼저 맞춰 켜지는 순간부터 그 볼륨
		const int v = std::clamp(settings.value(QString::fromLatin1(kHeadphoneVolumeKey), 100).toInt(), 0, 100);
		const QSignalBlocker block(hpKnob_);
		hpKnob_->setValue(v);
		studio_.audio().setHeadphoneVolume(knobToMul(v));
	}
	if (!id.isEmpty())
		setHeadphones(name, id, false);
}

void AudioMixerPanel::refreshOutputs()
{
	channelsFull_->refresh();
}

void AudioMixerPanel::showChannelsTab()
{
	if (QAbstractButton *b = tabGroup_->button(1))
		b->setChecked(true);
}

} // namespace goyo::ui
