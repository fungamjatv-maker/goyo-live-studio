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
#include <QPainter>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace goyo::ui {

namespace {

constexpr int kStripWidth = 96;    // 입력 스트립
constexpr int kBusStripWidth = 74; // 출력(버스) 스트립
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
	explicit FaderTicks(QWidget *parent) : QWidget(parent), fader_(obs_fader_create(OBS_FADER_LOG))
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
		for (float db : {0.0f, -5.0f, -10.0f, -15.0f, -20.0f, -30.0f, -40.0f, -60.0f}) {
			obs_fader_set_db(fader_, db);
			const double y = bottom - (bottom - top) * double(obs_fader_get_deflection(fader_));
			p.fillRect(QRectF(db == 0.0f ? 0.0 : 2.0, y, db == 0.0f ? 7.0 : 5.0, 1.0),
				   db == 0.0f ? QColor(0xd0, 0xd0, 0xd0) : QColor(0x6a, 0x6a, 0x6a));
		}
		p.fillRect(QRectF(0, bottom, 7.0, 1.0), QColor(0x6a, 0x6a, 0x6a));
	}

private:
	obs_fader_t *fader_;
};

// 페이더 + 눈금 + L/R 미터 한 묶음
QHBoxLayout *faderBlock(QWidget *parent, QSlider *&fader, LevelMeter *&level)
{
	auto *body = new QHBoxLayout();
	body->setSpacing(1);
	body->addWidget(new FaderTicks(parent));
	fader = makeFader(parent);
	body->addWidget(fader);
	level = new LevelMeter(Qt::Vertical, parent);
	level->setFixedWidth(9);
	body->addWidget(level);
	return body;
}

// 세로 띠 (vMix OUTPUTS / INPUTS): 글자를 위에서 아래로 한 자씩
class SideLabel : public QWidget {
public:
	SideLabel(const QString &text, QWidget *parent) : QWidget(parent), text_(text)
	{
		setFixedWidth(18);
		setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
	}

protected:
	void paintEvent(QPaintEvent *) override
	{
		QPainter p(this);
		p.fillRect(rect(), QColor(0x1d, 0x5f, 0xa8));
		QFont f = font();
		f.setPixelSize(11);
		f.setBold(true);
		p.setFont(f);
		p.setPen(QColor(0xf0, 0xf4, 0xfa));
		const int lineH = 14;
		int y = (height() - lineH * int(text_.size())) / 2;
		for (const QChar c : text_) {
			p.drawText(QRect(0, y, width(), lineH), Qt::AlignCenter, QString(c));
			y += lineH;
		}
	}

private:
	QString text_;
};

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

		// 왼쪽 버튼 열 + 페이더·미터
		auto *body = new QHBoxLayout();
		body->setContentsMargins(4, 0, 4, 0);
		body->setSpacing(4);
		auto *col = new QVBoxLayout();
		col->setSpacing(3);
		auto *gear = squareButton(QString(), QStringLiteral("gear"), "stripTool", QStringLiteral("입력 설정"), this);
		solo_ = squareButton(QStringLiteral("S"), QString(), "stripSolo", QStringLiteral("솔로: 헤드폰에서 이 채널만 듣기"),
				     this);
		afv_ = squareButton(QStringLiteral("⇄"), QString(), "stripAfv",
				    QStringLiteral("AFV (Audio Follow Video): 프로그램·오버레이에 올라가 있을 때만 소리 내기"), this);
		audio_ = squareButton(QString(), QStringLiteral("speaker"), "stripAudio",
				      QStringLiteral("소리 켜기/끄기 (초록 = 켜짐)"), this);
		for (QToolButton *b : {solo_, afv_, audio_})
			b->setCheckable(true);
		for (QToolButton *b : {gear, solo_, afv_, audio_})
			col->addWidget(b);
		col->addStretch(1);
		body->addLayout(col);
		body->addLayout(faderBlock(this, fader_, level_), 1);
		l->addLayout(body, 1);

		db_ = new QLabel(this);
		db_->setObjectName(QStringLiteral("StripDb"));
		db_->setAlignment(Qt::AlignCenter);
		l->addWidget(db_);

		auto *bl = new QHBoxLayout();
		bl->setContentsMargins(4, 0, 4, 0);
		bl->setSpacing(2);
		const struct {
			uint32_t bus;
			const char *text;
			const char *tip;
		} buses[] = {
			{core::Input::BusMaster, "M", "MASTER로 보내기 (트랙 1)"},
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
		connect(gear, &QToolButton::clicked, panel, [panel, input]() { emit panel->inputSettingsRequested(input); });
		connect(afv_, &QToolButton::toggled, this, [this](bool on) { studio_.setInputAfv(input_, on); });
		connect(audio_, &QToolButton::toggled, this, [this](bool on) { studio_.setInputMuted(input_, !on); });
		connect(solo_, &QToolButton::toggled, this, [this](bool on) { studio_.setInputSolo(input_, on); });

		meter_.attach(input);
		refresh();
	}

	~MixerStrip() override { meter_.attach(nullptr); }

	core::Input *input() const { return input_; }

	void refresh()
	{
		const QString full = QStringLiteral("%1  %2").arg(input_->number()).arg(QString::fromStdString(input_->name()));
		name_->setText(name_->fontMetrics().elidedText(full, Qt::ElideRight, kStripWidth - 8));
		name_->setToolTip(full);

		const QSignalBlocker b1(fader_), b2(afv_), b3(audio_), b4(solo_);
		fader_->setValue(scale_.sliderFromMul(input_->volume()));
		fader_->setToolTip(QStringLiteral("볼륨 %1").arg(dbText(input_->volume())));
		db_->setText(dbText(input_->volume()));
		afv_->setChecked(input_->isAfv());
		audio_->setChecked(!input_->isMuted());
		audio_->setIcon(theme::icon(input_->isMuted() ? QStringLiteral("speaker-mute") : QStringLiteral("speaker"),
					    QColor(0xf0, 0xf0, 0xf0)));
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
	QToolButton *afv_ = nullptr;
	QToolButton *audio_ = nullptr;
	QToolButton *solo_ = nullptr;
	QPushButton *busButtons_[3] = {};
};

// ---------------------------------------------------------------- 출력 스트립 (MASTER / BUS A / BUS B)

class BusStrip : public QFrame {
public:
	// bus: 0 = MASTER, 1 = BUS A, 2 = BUS B
	BusStrip(core::Studio &studio, int bus, QWidget *parent) : QFrame(parent), studio_(studio), bus_(bus)
	{
		static const char *names[] = {"MASTER", "BUS A", "BUS B"};
		setObjectName(QStringLiteral("MixerStrip"));
		setProperty("bus", true);
		setAttribute(Qt::WA_StyledBackground);
		setFixedWidth(bus == 0 ? kBusStripWidth + 26 : kBusStripWidth);

		auto *l = new QVBoxLayout(this);
		l->setContentsMargins(0, 0, 0, 4);
		l->setSpacing(4);

		auto *name = new QLabel(QString::fromLatin1(names[bus]), this);
		name->setObjectName(QStringLiteral("StripName"));
		name->setProperty("master", bus == 0);
		name->setAlignment(Qt::AlignCenter);
		name->setFixedHeight(18);
		l->addWidget(name);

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

		db_ = new QLabel(this);
		db_->setObjectName(QStringLiteral("StripDb"));
		db_->setAlignment(Qt::AlignCenter);
		l->addWidget(db_);

		auto *track = new QLabel(QStringLiteral("트랙 %1").arg(bus + 1), this);
		track->setObjectName(QStringLiteral("StripTrack"));
		track->setAlignment(Qt::AlignCenter);
		track->setFixedHeight(22);
		track->setToolTip(QStringLiteral("녹화·송출에서 오디오 트랙 %1로 나갑니다").arg(bus + 1));
		l->addWidget(track);

		connect(fader_, &QSlider::valueChanged, this,
			[this](int v) { studio_.setMasterVolume(scale_.mulFromSlider(v)); });
		refresh();
	}

	// MASTER 스트립 왼쪽 열에 버튼 넣기 (설정·헤드폰)
	void addColumnButton(QToolButton *b)
	{
		if (column_)
			column_->addWidget(b);
	}
	void finishColumn()
	{
		if (column_)
			column_->addStretch(1);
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
		db_->setText(master ? dbText(mul) : QStringLiteral("—"));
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
	LevelMeter *level_ = nullptr;
	QSlider *fader_ = nullptr;
	QLabel *db_ = nullptr;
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
	tabs->setContentsMargins(0, 0, 0, 0);
	tabs->setSpacing(2);
	tabs->addStretch(1);
	auto *tabGroup = new QButtonGroup(this);
	tabGroup->setExclusive(true);
	const std::pair<const char *, const char *> tabItems[] = {{"오디오 믹서", "speaker"}, {"송출 채널", "broadcast"}};
	for (int i = 0; i < 2; ++i) {
		auto *t = new QPushButton(theme::icon(QString::fromLatin1(tabItems[i].second), QColor(0xe8, 0xe8, 0xe8)),
					  QString::fromUtf8(tabItems[i].first), tabBar);
		t->setProperty("role", "panelTab");
		t->setIconSize(QSize(13, 13));
		t->setCheckable(true);
		t->setChecked(i == 0);
		t->setFocusPolicy(Qt::NoFocus);
		tabGroup->addButton(t, i);
		tabs->addWidget(t);
	}
	root->addWidget(tabBar);

	pages_ = new QStackedWidget(this);
	root->addWidget(pages_, 1);
	connect(tabGroup, &QButtonGroup::idToggled, this, [this](int id, bool on) {
		if (on && id < pages_->count())
			pages_->setCurrentIndex(id);
	});
	tabGroup_ = tabGroup;

	// ---- 믹서: [출력] MASTER · BUS A · BUS B | [입력] 입력 스트립 ----
	auto *mixerPage = new QWidget(pages_);
	mixerPage->setObjectName(QStringLiteral("MixerPage"));
	pages_->addWidget(mixerPage);
	auto *mixer = new QHBoxLayout(mixerPage);
	mixer->setContentsMargins(6, 6, 6, 6);
	mixer->setSpacing(4);

	mixer->addWidget(new SideLabel(QStringLiteral("출력"), mixerPage));
	for (int i = 0; i < 3; ++i) {
		buses_[i] = new BusStrip(studio_, i, mixerPage);
		mixer->addWidget(buses_[i]);
	}
	auto *audioGear = squareButton(QString(), QStringLiteral("gear"), "stripTool", QStringLiteral("오디오 설정"), buses_[0]);
	connect(audioGear, &QToolButton::clicked, this,
		[this, audioGear]() { emit audioSettingsRequested(audioGear->mapToGlobal(QPoint(0, audioGear->height()))); });
	buses_[0]->addColumnButton(audioGear);
	headphones_ = squareButton(QString(), QStringLiteral("headphones"), "stripTool", QString(), buses_[0]);
	headphones_->setObjectName(QStringLiteral("Headphones"));
	headphones_->setPopupMode(QToolButton::InstantPopup);
	auto *hpMenu = new QMenu(headphones_);
	connect(hpMenu, &QMenu::aboutToShow, this, [this, hpMenu]() { fillHeadphonesMenu(hpMenu); });
	headphones_->setMenu(hpMenu);
	buses_[0]->addColumnButton(headphones_);
	buses_[0]->finishColumn();

	mixer->addSpacing(4);
	mixer->addWidget(new SideLabel(QStringLiteral("입력"), mixerPage));
	scroll_ = new QScrollArea(mixerPage);
	scroll_->setObjectName(QStringLiteral("MixerScroll"));
	scroll_->setFrameShape(QFrame::NoFrame);
	scroll_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	scroll_->setWidgetResizable(true);
	strips_ = new QWidget();
	strips_->setObjectName(QStringLiteral("MixerStrips"));
	stripLayout_ = new QHBoxLayout(strips_);
	stripLayout_->setContentsMargins(0, 0, 0, 0);
	stripLayout_->setSpacing(4);
	stripLayout_->setAlignment(Qt::AlignLeft);
	scroll_->setWidget(strips_);
	mixer->addWidget(scroll_, 1);
	emptyHint_ = new QLabel(QStringLiteral("오디오가 있는 입력이 없습니다\n마이크·미디어 입력을 추가하면\n여기에 채널이 생깁니다"),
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
	for (BusStrip *b : buses_)
		b->refresh();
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
	headphones_->setToolTip(QStringLiteral("헤드폰(모니터) 출력 장치: %1\n솔로가 없으면 MASTER로 나가는 입력, "
					       "솔로가 있으면 솔로 입력만 들립니다")
					.arg(on ? headphoneName_ : QStringLiteral("사용 안 함")));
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
	channelsFull_->refresh();
}

void AudioMixerPanel::showChannelsTab()
{
	if (QAbstractButton *b = tabGroup_->button(1))
		b->setChecked(true);
}

} // namespace goyo::ui
