// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/AudioMixerPanel.h"

#include "core/AudioMeter.h"
#include "core/Input.h"
#include "core/Studio.h"
#include "ui/LevelMeter.h"
#include "ui/ChannelList.h"
#include "ui/Theme.h"

#include <obs.h>

#include <QButtonGroup>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QSettings>
#include <QSlider>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace goyo::ui {

namespace {

constexpr int kStripWidth = 90;
constexpr int kFaderSteps = 1000;
constexpr const char *kHeadphoneNameKey = "audio/headphonesName";
constexpr const char *kHeadphoneIdKey = "audio/headphonesId";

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

QSlider *makeFader(QWidget *parent)
{
	auto *f = new QSlider(Qt::Vertical, parent);
	f->setObjectName(QStringLiteral("Fader"));
	f->setRange(0, kFaderSteps);
	f->setPageStep(50);
	f->setFocusPolicy(Qt::NoFocus);
	return f;
}

} // namespace

// ---------------------------------------------------------------- 입력 채널 스트립

class MixerStrip : public QFrame {
public:
	MixerStrip(core::Studio &studio, core::Input *input, QWidget *parent) : QFrame(parent), studio_(studio), input_(input)
	{
		setObjectName(QStringLiteral("MixerStrip"));
		setAttribute(Qt::WA_StyledBackground);
		setFixedWidth(kStripWidth);

		auto *l = new QVBoxLayout(this);
		l->setContentsMargins(5, 4, 5, 5);
		l->setSpacing(4);

		name_ = new QLabel(this);
		name_->setObjectName(QStringLiteral("StripName"));
		name_->setAlignment(Qt::AlignCenter);
		l->addWidget(name_);

		auto *body = new QHBoxLayout();
		body->setSpacing(4);
		body->addStretch(1);
		level_ = new LevelMeter(Qt::Vertical, this);
		level_->setFixedWidth(10);
		body->addWidget(level_);
		fader_ = makeFader(this);
		fader_->setToolTip(QStringLiteral("채널 볼륨"));
		body->addWidget(fader_);
		body->addStretch(1);
		l->addLayout(body, 1);

		db_ = new QLabel(this);
		db_->setObjectName(QStringLiteral("StripDb"));
		db_->setAlignment(Qt::AlignCenter);
		l->addWidget(db_);

		afv_ = stripButton(QStringLiteral("AFV"), "stripAfv",
				   QStringLiteral("Audio Follow Video: 프로그램·오버레이에 올라가 있을 때만 소리 내기"), this);
		l->addWidget(afv_);

		auto *ms = new QHBoxLayout();
		ms->setSpacing(3);
		mute_ = stripButton(QStringLiteral("M"), "stripMute", QStringLiteral("음소거"), this);
		solo_ = stripButton(QStringLiteral("S"), "stripSolo", QStringLiteral("솔로: 헤드폰에서 이 채널만 듣기"), this);
		ms->addWidget(mute_);
		ms->addWidget(solo_);
		l->addLayout(ms);

		auto *bl = new QHBoxLayout();
		bl->setSpacing(2);
		const struct {
			uint32_t bus;
			const char *text;
			const char *tip;
		} buses[] = {
			{core::Input::BusMaster, "M", "MASTER 버스로 보내기 (트랙 1)"},
			{core::Input::BusA, "A", "BUS A로 보내기 (트랙 2)"},
			{core::Input::BusB, "B", "BUS B로 보내기 (트랙 3)"},
		};
		for (int i = 0; i < 3; ++i) {
			auto *b = stripButton(QString::fromLatin1(buses[i].text), "stripBus", QString::fromUtf8(buses[i].tip),
					      this);
			bl->addWidget(b);
			busButtons_[i] = b;
			const uint32_t bus = buses[i].bus;
			connect(b, &QPushButton::toggled, this, [this, bus](bool on) { studio_.setInputBus(input_, bus, on); });
		}
		l->addLayout(bl);

		connect(fader_, &QSlider::valueChanged, this, [this](int v) {
			studio_.setInputVolume(input_, scale_.mulFromSlider(v));
		});
		connect(afv_, &QPushButton::toggled, this, [this](bool on) { studio_.setInputAfv(input_, on); });
		connect(mute_, &QPushButton::toggled, this, [this](bool on) { studio_.setInputMuted(input_, on); });
		connect(solo_, &QPushButton::toggled, this, [this](bool on) { studio_.setInputSolo(input_, on); });

		meter_.attach(input);
		refresh();
	}

	~MixerStrip() override { meter_.attach(nullptr); }

	core::Input *input() const { return input_; }

	void refresh()
	{
		const QString full = QStringLiteral("%1 %2").arg(input_->number()).arg(QString::fromStdString(input_->name()));
		name_->setText(name_->fontMetrics().elidedText(full, Qt::ElideRight, kStripWidth - 12));
		name_->setToolTip(full);

		const QSignalBlocker b1(fader_), b2(afv_), b3(mute_), b4(solo_);
		fader_->setValue(scale_.sliderFromMul(input_->volume()));
		db_->setText(dbText(input_->volume()));
		afv_->setChecked(input_->isAfv());
		mute_->setChecked(input_->isMuted());
		solo_->setChecked(input_->isSolo());
		const uint32_t bits[] = {core::Input::BusMaster, core::Input::BusA, core::Input::BusB};
		for (int i = 0; i < 3; ++i) {
			const QSignalBlocker bb(busButtons_[i]);
			busButtons_[i]->setChecked((input_->buses() & bits[i]) != 0);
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
	}

private:
	core::Studio &studio_;
	core::Input *input_;
	core::AudioMeter meter_;
	FaderScale scale_;
	QLabel *name_ = nullptr;
	LevelMeter *level_ = nullptr;
	QSlider *fader_ = nullptr;
	QLabel *db_ = nullptr;
	QPushButton *afv_ = nullptr;
	QPushButton *mute_ = nullptr;
	QPushButton *solo_ = nullptr;
	QPushButton *busButtons_[3] = {};
};

// ---------------------------------------------------------------- 버스 스트립 (MASTER / BUS A / BUS B)

class BusStrip : public QFrame {
public:
	BusStrip(core::Studio &studio, QWidget *parent) : QFrame(parent), studio_(studio)
	{
		setObjectName(QStringLiteral("MixerStrip"));
		setProperty("bus", true);
		setAttribute(Qt::WA_StyledBackground);
		setFixedWidth(kStripWidth);

		auto *l = new QVBoxLayout(this);
		l->setContentsMargins(5, 4, 5, 5);
		l->setSpacing(4);

		name_ = new QLabel(this);
		name_->setObjectName(QStringLiteral("StripName"));
		name_->setAlignment(Qt::AlignCenter);
		l->addWidget(name_);

		auto *body = new QHBoxLayout();
		body->setSpacing(4);
		body->addStretch(1);
		level_ = new LevelMeter(Qt::Vertical, this);
		level_->setFixedWidth(10);
		body->addWidget(level_);
		fader_ = makeFader(this);
		body->addWidget(fader_);
		body->addStretch(1);
		l->addLayout(body, 1);

		db_ = new QLabel(this);
		db_->setObjectName(QStringLiteral("StripDb"));
		db_->setAlignment(Qt::AlignCenter);
		l->addWidget(db_);

		track_ = new QLabel(this);
		track_->setObjectName(QStringLiteral("StripTrack"));
		track_->setAlignment(Qt::AlignCenter);
		track_->setWordWrap(true);
		track_->setMinimumHeight(70);
		l->addWidget(track_);

		connect(fader_, &QSlider::valueChanged, this,
			[this](int v) { studio_.setMasterVolume(scale_.mulFromSlider(v)); });
		setBus(0);
	}

	void setBus(int bus)
	{
		bus_ = bus;
		static const char *names[] = {"MASTER", "BUS A", "BUS B"};
		name_->setText(QString::fromLatin1(names[bus]));
		level_->reset();
		refresh();
	}

	void refresh()
	{
		const bool master = bus_ == 0;
		const QSignalBlocker block(fader_);
		const float mul = master ? studio_.audio().masterVolume() : 1.0f;
		fader_->setValue(scale_.sliderFromMul(mul));
		fader_->setEnabled(master);
		fader_->setToolTip(master ? QStringLiteral("마스터 볼륨 (모든 입력 볼륨에 곱해짐)")
					  : QStringLiteral("버스 볼륨 조절은 아직 지원하지 않습니다 (레벨 표시만)"));
		db_->setText(master ? dbText(mul) : QStringLiteral("레벨"));
		track_->setText(QStringLiteral("트랙 %1\n녹화·송출에서\n이 트랙 사용").arg(bus_ + 1));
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
	QLabel *name_ = nullptr;
	LevelMeter *level_ = nullptr;
	QSlider *fader_ = nullptr;
	QLabel *db_ = nullptr;
	QLabel *track_ = nullptr;
};

// ---------------------------------------------------------------- 패널

AudioMixerPanel::AudioMixerPanel(core::Studio &studio, QWidget *parent) : QFrame(parent), studio_(studio)
{
	setObjectName(QStringLiteral("RightPanel"));
	setAttribute(Qt::WA_StyledBackground);

	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(8, 8, 8, 8);
	root->setSpacing(8);

	// ---- 위 탭 (design.png): 오디오 믹서 · 송출 채널. 모바일·채팅은 이후 단계 ----
	auto *tabs = new QHBoxLayout();
	tabs->setSpacing(6);
	const struct {
		const char *text;
		const char *tip;
	} tabItems[] = {
		{"오디오 믹서", ""},
		{"송출 채널", ""},
		{"모바일", "모바일 (이후 단계)"},
		{"채팅", "채팅 (이후 단계)"},
	};
	auto *tabGroup = new QButtonGroup(this);
	tabGroup->setExclusive(true);
	for (int i = 0; i < 4; ++i) {
		auto *t = new QPushButton(QString::fromUtf8(tabItems[i].text), this);
		t->setProperty("role", "panelTab");
		t->setCheckable(true);
		t->setChecked(i == 0);
		t->setEnabled(i < 2);
		t->setFocusPolicy(Qt::NoFocus);
		if (*tabItems[i].tip)
			t->setToolTip(QString::fromUtf8(tabItems[i].tip));
		tabGroup->addButton(t, i);
		tabs->addWidget(t, 1);
	}
	root->addLayout(tabs);

	pages_ = new QStackedWidget(this);
	root->addWidget(pages_, 1);
	connect(tabGroup, &QButtonGroup::idToggled, this, [this](int id, bool on) {
		if (on && id < pages_->count())
			pages_->setCurrentIndex(id);
	});
	tabGroup_ = tabGroup;
	auto *mixerPage = new QWidget(pages_);
	pages_->addWidget(mixerPage);
	auto *page = new QVBoxLayout(mixerPage);
	page->setContentsMargins(0, 0, 0, 0);
	page->setSpacing(8);

	// ---- 채널 스트립 (가로 스크롤) + 버스 스트립 ----
	auto *mixer = new QHBoxLayout();
	mixer->setSpacing(6);
	scroll_ = new QScrollArea(this);
	scroll_->setObjectName(QStringLiteral("MixerScroll"));
	scroll_->setFrameShape(QFrame::NoFrame);
	scroll_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	scroll_->setWidgetResizable(true);
	strips_ = new QWidget();
	strips_->setObjectName(QStringLiteral("MixerStrips"));
	stripLayout_ = new QHBoxLayout(strips_);
	stripLayout_->setContentsMargins(0, 0, 0, 0);
	stripLayout_->setSpacing(6);
	stripLayout_->setAlignment(Qt::AlignLeft);
	scroll_->setWidget(strips_);
	mixer->addWidget(scroll_, 1);
	emptyHint_ = new QLabel(QStringLiteral("오디오가 있는 입력이 없습니다\n입력 추가 › 오디오 장치(마이크)나\n미디어 파일을 추가하세요"),
				scroll_->viewport());
	emptyHint_->setObjectName(QStringLiteral("InputEmptyHint"));
	emptyHint_->setAlignment(Qt::AlignCenter);
	emptyHint_->setAttribute(Qt::WA_TransparentForMouseEvents);
	bus_ = new BusStrip(studio_, this);
	mixer->addWidget(bus_);
	page->addLayout(mixer, 1);

	// ---- 버스 라우팅 줄: 버스 스트립에 보일 버스 선택, 헤드폰 장치, 믹스마이너스(이후) ----
	auto *routing = new QHBoxLayout();
	routing->setSpacing(6);
	auto *routingLabel = new QLabel(QStringLiteral("버스 라우팅"), this);
	routingLabel->setObjectName(QStringLiteral("RoutingLabel"));
	routing->addWidget(routingLabel);
	busGroup_ = new QButtonGroup(this);
	busGroup_->setExclusive(true);
	const char *busNames[] = {"MASTER", "BUS A", "BUS B"};
	for (int i = 0; i < 3; ++i) {
		auto *b = new QPushButton(QString::fromLatin1(busNames[i]), this);
		b->setProperty("role", "busSelect");
		b->setCheckable(true);
		b->setChecked(i == 0);
		b->setFocusPolicy(Qt::NoFocus);
		b->setToolTip(QStringLiteral("오른쪽 버스 스트립에 %1 레벨 보기").arg(QString::fromLatin1(busNames[i])));
		busGroup_->addButton(b, i);
		routing->addWidget(b);
	}
	connect(busGroup_, &QButtonGroup::idToggled, this, [this](int id, bool on) {
		if (on)
			bus_->setBus(id);
	});
	routing->addStretch(1);
	headphones_ = new QToolButton(this);
	headphones_->setObjectName(QStringLiteral("Headphones"));
	headphones_->setIcon(theme::icon(QStringLiteral("headphones")));
	headphones_->setIconSize(QSize(14, 14));
	headphones_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
	headphones_->setPopupMode(QToolButton::InstantPopup);
	auto *hpMenu = new QMenu(headphones_);
	connect(hpMenu, &QMenu::aboutToShow, this, [this, hpMenu]() { fillHeadphonesMenu(hpMenu); });
	headphones_->setMenu(hpMenu);
	routing->addWidget(headphones_);
	auto *mixMinus = new QPushButton(QStringLiteral("믹스마이너스"), this);
	mixMinus->setProperty("role", "busSelect");
	mixMinus->setEnabled(false);
	mixMinus->setToolTip(QStringLiteral("믹스마이너스 설정 (원격 게스트 단계에서)"));
	routing->addWidget(mixMinus);
	page->addLayout(routing);

	// ---- 송출 채널 목록 (짧은 목록). 추가·삭제·채널별 시작은 "송출 채널" 탭 ----
	channels_ = new ChannelList(studio_, false, mixerPage);
	channels_->setFixedHeight(90);
	page->addWidget(channels_);

	// ---- 송출 채널 탭 ----
	channelsFull_ = new ChannelList(studio_, true, pages_);
	pages_->addWidget(channelsFull_);
	connect(channels_, &ChannelList::edited, this, &AudioMixerPanel::outputsEdited);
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
		const bool alive = std::any_of(inputs.begin(), inputs.end(), [&](const std::unique_ptr<core::Input> &in) {
			return in.get() == it->first;
		});
		if (!alive) {
			delete it->second;
			it = inputStrips_.erase(it);
		} else {
			++it;
		}
	}
	for (const auto &in : inputs) {
		if (!in->hasAudio() || inputStrips_.count(in.get()))
			continue;
		inputStrips_[in.get()] = new MixerStrip(studio_, in.get(), strips_);
	}
	relayout();
	refresh();
}

void AudioMixerPanel::dropInput(core::Input *input)
{
	auto it = inputStrips_.find(input);
	if (it == inputStrips_.end())
		return;
	delete it->second;
	inputStrips_.erase(it);
}

void AudioMixerPanel::relayout()
{
	while (stripLayout_->count() > 0)
		delete stripLayout_->takeAt(0);
	int count = 0;
	for (const auto &in : studio_.inputs()) {
		auto it = inputStrips_.find(in.get());
		if (it == inputStrips_.end())
			continue;
		stripLayout_->addWidget(it->second);
		++count;
	}
	stripLayout_->addStretch(1);
	emptyHint_->setVisible(count == 0);
	emptyHint_->setGeometry(QRect(QPoint(0, 0), scroll_->viewport()->size()));
}

void AudioMixerPanel::refresh()
{
	for (auto &[input, strip] : inputStrips_)
		strip->refresh();
	bus_->refresh();
}

void AudioMixerPanel::tick()
{
	for (auto &[input, strip] : inputStrips_)
		strip->tick();
	bus_->tick();
	if (emptyHint_->isVisible())
		emptyHint_->setGeometry(QRect(QPoint(0, 0), scroll_->viewport()->size()));
}

// ---------------------------------------------------------------- 헤드폰

void AudioMixerPanel::fillHeadphonesMenu(QMenu *menu)
{
	menu->clear();
	const QString current = QString::fromStdString(studio_.audio().monitoringDeviceId());
	QAction *off = menu->addAction(QStringLiteral("사용 안 함"));
	off->setCheckable(true);
	off->setChecked(current.isEmpty());
	connect(off, &QAction::triggered, this, [this]() { setHeadphones(QString(), QString()); });
	menu->addSeparator();
	for (const auto &dev : core::AudioMixer::monitoringDevices()) {
		const QString name = QString::fromStdString(dev.name);
		const QString id = QString::fromStdString(dev.id);
		QAction *a = menu->addAction(name);
		a->setCheckable(true);
		a->setChecked(id == current);
		connect(a, &QAction::triggered, this, [this, name, id]() { setHeadphones(name, id); });
	}
}

void AudioMixerPanel::setHeadphones(const QString &name, const QString &id)
{
	if (!studio_.audio().setMonitoringDevice(name.toStdString(), id.toStdString()))
		return;
	headphoneName_ = name;
	updateHeadphonesButton();
	QSettings settings;
	settings.setValue(QString::fromLatin1(kHeadphoneNameKey), name);
	settings.setValue(QString::fromLatin1(kHeadphoneIdKey), id);
}

void AudioMixerPanel::updateHeadphonesButton()
{
	const bool on = !studio_.audio().monitoringDeviceId().empty();
	headphones_->setText(on ? headphoneName_ : QStringLiteral("헤드폰 끔"));
	headphones_->setToolTip(QStringLiteral("헤드폰(모니터) 출력 장치\n솔로가 없으면 MASTER로 나가는 입력, "
					       "솔로가 있으면 솔로 입력만 들립니다"));
	if (headphones_->property("on").toBool() != on) {
		headphones_->setProperty("on", on);
		repolish(headphones_);
	}
}

void AudioMixerPanel::restoreHeadphones()
{
	QSettings settings;
	const QString id = settings.value(QString::fromLatin1(kHeadphoneIdKey)).toString();
	const QString name = settings.value(QString::fromLatin1(kHeadphoneNameKey)).toString();
	if (!id.isEmpty())
		setHeadphones(name, id);
}

void AudioMixerPanel::refreshOutputs()
{
	channels_->refresh();
	channelsFull_->refresh();
}

void AudioMixerPanel::showChannelsTab()
{
	if (QAbstractButton *b = tabGroup_->button(1))
		b->setChecked(true);
}

} // namespace goyo::ui
