// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/StreamDialogs.h"

#include "core/AudioMixer.h"
#include "core/Logging.h"
#include "ui/OutputDialogs.h"
#include "ui/Theme.h"

#include <obs.h>
#include <util/platform.h>

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QScrollBar>
#include <QPlainTextEdit>
#include <QDesktopServices>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QStyle>
#include <QTableWidget>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <iterator>

namespace goyo::ui {

namespace {

using Outputs = core::Outputs;
using State = core::Outputs::State;

const struct {
	const char *key;
	const char *label;
	const char *name;
} kPlatforms[] = {
	{"none", "None", ""},
	{"youtube", "YouTube", "YouTube"},
	{"ytshorts", "YouTube Shorts (Vertical 9:16)", "YouTube Shorts"},
	{"chzzk", "CHZZK", "CHZZK"},
	{"soop", "SOOP (AfreecaTV)", "SOOP"},
	{"twitch", "Twitch", "Twitch"},
	{"facebook", "Facebook Live", "Facebook"},
	{"custom", "Custom RTMP Server", "Custom"},
	{"srt", "SRT", "SRT"},
	{"mb1", "Stream 1 Multi-Bitrate", "Stream 1 Multi"},
	{"mbcustom", "Custom Multi-Bitrate", "Multi-Bitrate"},
};

QLabel *help(const QString &text, QWidget *parent)
{
	auto *l = new QLabel(text, parent);
	l->setObjectName(QStringLiteral("DialogHelp"));
	l->setWordWrap(true);
	return l;
}

void repolish(QWidget *w)
{
	w->style()->unpolish(w);
	w->style()->polish(w);
}

bool busy(State s)
{
	return s != State::Idle && s != State::Error;
}

QString durationText(int64_t ns)
{
	const int64_t sec = ns / 1000000000;
	return QStringLiteral("%1:%2:%3")
		.arg(sec / 3600, 2, 10, QLatin1Char('0'))
		.arg((sec / 60) % 60, 2, 10, QLatin1Char('0'))
		.arg(sec % 60, 2, 10, QLatin1Char('0'));
}

} // namespace

// ================================================================ 송출 창

StreamDialog::StreamDialog(core::Outputs &outputs, const std::string &channelId, QWidget *parent)
	: QDialog(parent),
	  outputs_(outputs)
{
	setObjectName(QStringLiteral("StreamDialog"));
	setAttribute(Qt::WA_DeleteOnClose);
	setWindowTitle(QStringLiteral("Streaming Settings"));
	setMinimumWidth(640);

	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(18, 14, 18, 12);
	root->setSpacing(10);

	// vMix처럼 왼쪽에 굵은 이름, 오른쪽에 칸
	auto *form = new QFormLayout();
	form_ = form;
	form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
	form->setHorizontalSpacing(12);
	form->setVerticalSpacing(8);
	// 이름 칸 폭 고정: 목적지가 "없음"이라 긴 이름 줄이 숨겨져도 칸이 움직이지 않게
	auto fieldLabel = [this](const QString &text) {
		auto *l = new QLabel(text, this);
		l->setObjectName(QStringLiteral("StreamField"));
		l->setMinimumWidth(l->fontMetrics().horizontalAdvance(QStringLiteral("Stream Name or Key")) + 12);
		l->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
		return l;
	};

	// ---- 프로필 + 추가 · 삭제 ----
	auto *profRow = new QHBoxLayout();
	profRow->setSpacing(6);
	profile_ = new QComboBox(this);
	profile_->setToolTip(QStringLiteral("Save destinations and quality as a profile (for example Sunday Service, Event)"));
	profRow->addWidget(profile_, 1);
	profileAdd_ = new QPushButton(QStringLiteral("Add"), this);
	profileAdd_->setToolTip(QStringLiteral("Creates a new profile as a copy of the current one"));
	profileRemove_ = new QPushButton(QStringLiteral("Delete"), this);
	profRow->addWidget(profileAdd_);
	profRow->addWidget(profileRemove_);
	form->addRow(fieldLabel(QStringLiteral("Profile")), profRow);

	// ---- 목적지 번호 1~4 (고른 번호 = 초록, 송출 중 = 빨강) ----
	auto *destRow = new QHBoxLayout();
	destRow->setSpacing(6);
	for (int i = 0; i < Outputs::kMaxChannels; ++i) {
		dest_[i] = new QPushButton(QString::number(i + 1), this);
		dest_[i]->setObjectName(QStringLiteral("StreamDest"));
		dest_[i]->setFixedSize(38, 28);
		dest_[i]->setCheckable(true);
		dest_[i]->setFocusPolicy(Qt::NoFocus);
		destRow->addWidget(dest_[i]);
		// toggled: 마우스 클릭과 손쉬운 사용(AXPress) 모두 받는다
		connect(dest_[i], &QPushButton::toggled, this, [this, i](bool) {
			if (i == slot_ || !commit(false)) {
				refreshStatus(); // 고른 번호만 눌린 모양으로 되돌린다
				return;
			}
			loadSlot(i);
		});
	}
	destRow->addStretch(1);
	form->addRow(QString(), destRow);

	// ---- 목적지 · URL · 스트림 키 · 고급 ----
	platform_ = new QComboBox(this);
	for (const auto &p : kPlatforms)
		platform_->addItem(QString::fromUtf8(p.label), QString::fromLatin1(p.key));
	form->addRow(fieldLabel(QStringLiteral("Destination")), platform_);
	server_ = new QLineEdit(this);
	server_->setPlaceholderText(QStringLiteral("rtmp://…  ·  rtmps://…  ·  srt://…"));
	form->addRow(fieldLabel(QStringLiteral("URL")), server_);
	fieldRows_[0] = server_;
	key_ = new QLineEdit(this);
	key_->setEchoMode(QLineEdit::Password);
	QAction *reveal = key_->addAction(theme::icon(QStringLiteral("search"), theme::kTextDim), QLineEdit::TrailingPosition);
	reveal->setToolTip(QStringLiteral("Show the key"));
	connect(reveal, &QAction::triggered, this, [this]() {
		key_->setEchoMode(key_->echoMode() == QLineEdit::Password ? QLineEdit::Normal : QLineEdit::Password);
	});
	form->addRow(fieldLabel(QStringLiteral("Stream Name or Key")), key_);
	fieldRows_[1] = key_;
	auto *advWrap = new QWidget(this);
	auto *advRow = new QHBoxLayout(advWrap);
	advRow->setContentsMargins(0, 0, 0, 0);
	advRow->addStretch(1);
	advanced_ = new QPushButton(QStringLiteral("Advanced"), this);
	advanced_->setMinimumWidth(110);
	advanced_->setToolTip(QStringLiteral("RTMP authentication (Username and Password). Most platforms do not need it"));
	advRow->addWidget(advanced_);
	form->addRow(QString(), advWrap);
	fieldRows_[2] = advWrap;
	// 보낼 화면 (D-113): 가로 프로그램 또는 세로 화면
	canvas_ = new QComboBox(this);
	canvas_->addItem(QStringLiteral("16:9  Landscape (Program)"), QStringLiteral("main"));
	canvas_->addItem(QStringLiteral("9:16  Vertical Canvas (Shorts · TikTok · Reels)"), QStringLiteral("vertical"));
	canvas_->setToolTip(QStringLiteral("Vertical: sends the 9:16 screen designed in the Vertical window (button 9:16 Vertical at the bottom).\n"
					   "YouTube: use the vertical stream key from Dual stream in YouTube Studio."));
	form->addRow(fieldLabel(QStringLiteral("Screen")), canvas_);
	form->addItem(new QSpacerItem(0, 18, QSizePolicy::Minimum, QSizePolicy::Fixed));

	// ---- 1번 품질 같이 쓰기 · 품질 + 톱니 · 인코더 ----
	useMain_ = new QCheckBox(QStringLiteral("Use Quality from Stream 1"), this);
	useMain_->setToolTip(QStringLiteral("Turn off to send a different quality (size, bit rate, codec) to this destination.\n"
					    "Each different quality uses another encoder."));
	form->addRow(QString(), useMain_);
	auto *qRow = new QHBoxLayout();
	qRow->setSpacing(6);
	quality_ = new QComboBox(this);
	qRow->addWidget(quality_, 1);
	qualityGear_ = new QPushButton(this);
	qualityGear_->setIcon(theme::icon(QStringLiteral("gear"), QColor(0xe0, 0xe0, 0xe0)));
	qualityGear_->setFixedWidth(34);
	qualityGear_->setToolTip(QStringLiteral("Quality details (bit rate, encode size, codec, profile, audio)"));
	qRow->addWidget(qualityGear_);
	form->addRow(fieldLabel(QStringLiteral("Quality")), qRow);
	encoder_ = help(QString(), this);
	form->addRow(fieldLabel(QStringLiteral("Application")), encoder_);
	root->addLayout(form);
	root->addStretch(1);

	// ---- 아래 줄: 모두 시작 · N번 시작 · 상태 보기 · 저장 후 닫기 ----
	auto *foot = new QHBoxLayout();
	foot->setSpacing(8);
	startAll_ = new QPushButton(QStringLiteral("Start All"), this);
	startAll_->setObjectName(QStringLiteral("StreamStartAll"));
	startAll_->setMinimumWidth(110);
	foot->addWidget(startAll_);
	startOne_ = new QPushButton(this);
	startOne_->setObjectName(QStringLiteral("StreamStartOne"));
	startOne_->setMinimumWidth(110);
	foot->addWidget(startOne_);
	auto *status = new QPushButton(QStringLiteral("View Status"), this);
	status->setMinimumWidth(110);
	foot->addWidget(status);
	foot->addStretch(1);
	auto *save = new QPushButton(QStringLiteral("Save and Close"), this);
	save->setMinimumWidth(130);
	save->setDefault(true);
	foot->addWidget(save);
	root->addLayout(foot);

	// ---- 연결 ----
	auto markDirty = [this]() {
		if (!loading_)
			dirty_ = true;
	};
	connect(key_, &QLineEdit::textEdited, this, markDirty);
	connect(useMain_, &QCheckBox::toggled, this, [this, markDirty](bool on) {
		markDirty();
		// 처음 끌 때는 1번 품질에서 시작
		if (!on && !loading_ && slotQuality_.preset.empty())
			slotQuality_ = outputs_.streamSettings();
		if (!loading_) {
			reloadQuality();
			refreshStatus();
		}
	});
	connect(platform_, &QComboBox::currentIndexChanged, this, [this, markDirty]() {
		markDirty();
		if (!loading_) {
			if (platform_->currentData().toString() == QLatin1String("ytshorts"))
				canvas_->setCurrentIndex(1); // 쇼츠는 세로 화면
			platformChanged();
		}
	});
	connect(canvas_, &QComboBox::currentIndexChanged, this, [this, markDirty]() {
		markDirty();
		if (!loading_)
			refreshStatus();
	});
	// 주소를 직접 고치면 사용자 지정으로 (SRT 주소면 SRT로)
	connect(server_, &QLineEdit::textEdited, this, [this, markDirty](const QString &text) {
		markDirty();
		const std::string preset = platform_->currentData().toString().toStdString();
		const QString t = text.trimmed();
		QString want;
		if (t.startsWith(QLatin1String("srt://")))
			want = QStringLiteral("srt");
		else if (preset != "custom" && preset != "srt" && preset != "mbcustom" && Outputs::presetServer(preset) != t.toStdString())
			want = QStringLiteral("custom");
		if (!want.isEmpty() && platform_->currentData().toString() != want) {
			const QSignalBlocker b(platform_);
			platform_->setCurrentIndex(platform_->findData(want));
		}
	});
	connect(advanced_, &QPushButton::clicked, this, [this]() {
		const Outputs::Channel *c = slotChannel(slot_);
		const bool hasPass = !password_.isEmpty() || (!clearPassword_ && c && outputs_.hasStreamPassword(c->id));
		StreamAuthDialog dlg(username_, hasPass, this);
		if (dlg.exec() != QDialog::Accepted)
			return;
		username_ = dlg.username();
		password_ = dlg.password();
		clearPassword_ = dlg.clearPassword();
		if (!loading_)
			dirty_ = true;
	});

	connect(profile_, &QComboBox::activated, this, [this](int index) {
		if (index == outputs_.activeProfile())
			return;
		if (!commit(false) || !outputs_.selectProfile(index)) {
			reloadProfiles();
			return;
		}
		emit edited();
		loadSlot(0);
	});
	connect(profileAdd_, &QPushButton::clicked, this, [this]() {
		if (!commit(false))
			return;
		bool ok = false;
		const QString name = QInputDialog::getText(this, QStringLiteral("Add Profile"),
							   QStringLiteral("New profile name (copies the current profile)"),
							   QLineEdit::Normal,
							   QStringLiteral("Profile %1").arg(outputs_.profileNames().size() + 1), &ok)
					     .trimmed();
		if (!ok || name.isEmpty())
			return;
		std::string error;
		if (outputs_.addProfile(name.toStdString(), error) < 0) {
			QMessageBox::warning(this, windowTitle(), QString::fromStdString(error));
			return;
		}
		emit edited();
		loadSlot(0);
	});
	connect(profileRemove_, &QPushButton::clicked, this, [this]() {
		const int index = outputs_.activeProfile();
		const QString name = QString::fromStdString(outputs_.profileNames()[size_t(index)]);
		if (!askConfirm(this, QStringLiteral("Delete Profile"),
				QStringLiteral("Delete the profile '%1'?\nThe stream keys of its destinations are also deleted from the keychain.").arg(name),
				QStringLiteral("Delete")))
			return;
		dirty_ = false;
		if (outputs_.removeProfile(index)) {
			emit edited();
			loadSlot(0);
		}
	});

	connect(quality_, &QComboBox::activated, this, [this](int index) {
		const QString key = quality_->itemData(index).toString();
		for (const Outputs::QualityPreset &p : Outputs::qualityPresets()) {
			if (key != QLatin1String(p.key))
				continue;
			Outputs::StreamSettings s = viewQuality();
			Outputs::applyPreset(s, p);
			setViewQuality(s);
		}
		reloadQuality();
	});
	connect(qualityGear_, &QPushButton::clicked, this, [this]() {
		const QString title = usesMain() ? QStringLiteral("Streaming Quality - 1 (and destinations using it)")
						 : QStringLiteral("Streaming Quality - %1 only").arg(slot_ + 1);
		// 공통 설정은 1번 값을 보여 주고, 1번에서만 고친다 (vMix "Settings shared across all streams")
		Outputs::StreamSettings q = viewQuality();
		const Outputs::StreamSettings &main = outputs_.streamSettings();
		q.keyframeSec = main.keyframeSec;
		q.delaySec = main.delaySec;
		q.cbr = main.cbr;
		q.strictCbr = main.strictCbr;
		q.autoBitrate = main.autoBitrate;
		QualityDialog dlg(q, title, usesMain(), outputs_.inputList ? outputs_.inputList() : std::vector<std::pair<int, std::string>>{},
				  this);
		if (dlg.exec() == QDialog::Accepted)
			setViewQuality(dlg.result());
		reloadQuality();
	});

	connect(startOne_, &QPushButton::clicked, this, [this]() {
		const Outputs::Channel *c = slotChannel(slot_);
		if (c && busy(outputs_.status(c->id).state)) {
			outputs_.stopChannel(c->id);
			return;
		}
		if (!commit(false))
			return;
		c = slotChannel(slot_);
		if (!c) {
			QMessageBox::warning(this, windowTitle(), QStringLiteral("Please enter the URL and stream key first."));
			return;
		}
		std::string error;
		if (!outputs_.startChannel(c->id, error) && !error.empty())
			QMessageBox::warning(this, windowTitle(), QString::fromStdString(error));
	});
	connect(status, &QPushButton::clicked, this, &StreamDialog::statusRequested);
	// 모두 시작 ↔ 모두 정지 (송출 중이면 정지)
	connect(startAll_, &QPushButton::clicked, this, [this]() {
		if (outputs_.isStreaming()) {
			outputs_.stopStreaming();
			return;
		}
		if (!commit(false))
			return;
		std::string error;
		const bool started = outputs_.startStreaming(error);
		if (!error.empty())
			QMessageBox::warning(this, windowTitle(),
					     started ? QStringLiteral("Some destinations could not be started.\n\n%1")
							       .arg(QString::fromStdString(error))
						     : QString::fromStdString(error));
	});
	connect(save, &QPushButton::clicked, this, [this]() {
		if (commit(false))
			QDialog::accept();
	});

	reloadProfiles();
	// "new"면 비어 있는 첫 목적지, 채널 ID면 그 목적지, 비어 있으면 1번
	int start = 0;
	if (channelId == "new") {
		while (start < Outputs::kMaxChannels - 1 && outputs_.channelAt(start))
			++start;
	} else if (const Outputs::Channel *c = outputs_.channel(channelId)) {
		start = c->slot;
	}
	loadSlot(start);
}

const Outputs::Channel *StreamDialog::slotChannel(int slot) const
{
	return outputs_.channelAt(slot);
}

bool StreamDialog::usesMain() const
{
	// 1번 다중 비트레이트는 1번과 다른 품질이어야 뜻이 있다
	if (slot_ != 0 && platform_->currentData().toString().startsWith(QLatin1String("mb")))
		return false;
	return slot_ == 0 || useMain_->isChecked();
}

Outputs::StreamSettings StreamDialog::viewQuality() const
{
	return usesMain() ? outputs_.streamSettings() : slotQuality_;
}

void StreamDialog::setViewQuality(const Outputs::StreamSettings &q)
{
	if (usesMain()) {
		if (!outputs_.setStreamSettings(q))
			QMessageBox::warning(this, windowTitle(),
					     QStringLiteral("A destination using the quality of Stream 1 is streaming. Stop it first."));
		else
			emit edited();
		return;
	}
	slotQuality_ = q;
	dirty_ = true;
	// 공통 설정(키프레임·지연·CBR)은 1번 값이라 여기서 바꾸지 않는다
}

void StreamDialog::selectChannel(const std::string &channelId)
{
	int slot = 0;
	const bool shorts = channelId == "newshorts"; // 쇼츠 목적지 새로 (D-113): 빈 번호에 YouTube Shorts · 세로
	if (channelId == "new" || shorts) { // 비어 있는 첫 목적지 (새로 추가)
		while (slot < Outputs::kMaxChannels - 1 && outputs_.channelAt(slot))
			++slot;
		if (shorts && outputs_.channelAt(slot)) {
			QMessageBox::information(this, windowTitle(), QStringLiteral("All %1 destinations are in use. Clear one first.").arg(Outputs::kMaxChannels));
			return;
		}
	}
	if (shorts) {
		if (slot != slot_ && !commit(false))
			return;
		loadSlot(slot);
		platform_->setCurrentIndex(platform_->findData(QStringLiteral("ytshorts"))); // 세로 화면도 함께 고른다
		key_->setFocus();
		return;
	}
	if (channelId == "new") {
	} else if (const Outputs::Channel *c = outputs_.channel(channelId)) {
		slot = c->slot;
	}
	if (slot != slot_ && commit(false))
		loadSlot(slot);
}

void StreamDialog::reloadProfiles()
{
	const QSignalBlocker b(profile_);
	profile_->clear();
	for (const std::string &n : outputs_.profileNames())
		profile_->addItem(QString::fromStdString(n));
	profile_->setCurrentIndex(outputs_.activeProfile());
}

void StreamDialog::reloadQuality()
{
	const Outputs::StreamSettings s = viewQuality();
	const QSignalBlocker b(quality_);
	quality_->clear();
	for (const Outputs::QualityPreset &p : Outputs::qualityPresets())
		quality_->addItem(QString::fromUtf8(p.label), QString::fromLatin1(p.key));
	// 값이 같은 프리셋을 고른다. 다르면 지금 값을 보여 주는 "사용자 지정" 항목 (vMix "Custom ...")
	int idx = quality_->findData(QString::fromStdString(Outputs::matchPreset(s)));
	if (idx < 0) {
		quality_->addItem(QStringLiteral("Custom %1 AAC %2kbps")
					  .arg(QString::fromStdString(Outputs::qualitySummary(s)))
					  .arg(s.audioBitrate),
				  QStringLiteral("custom"));
		idx = quality_->count() - 1;
	}
	quality_->setCurrentIndex(idx);
	quality_->setToolTip(QString::fromStdString(Outputs::qualitySummary(s)));
	QString enc = QString::fromStdString(Outputs::encoderNameFor(s.codec)) +
		      QStringLiteral("  ·  Audio AAC %1 kbps · %2").arg(s.audioBitrate).arg(QString::fromLatin1(core::AudioMixer::busLabel(std::clamp(s.audioTrack, 0, core::AudioMixer::kBusCount - 1))));
	if (outputs_.streamSettings().delaySec > 0)
		enc += QStringLiteral("  ·  Delay %1 seconds").arg(outputs_.streamSettings().delaySec);
	encoder_->setText(enc);
}

void StreamDialog::loadSlot(int slot)
{
	slot = std::clamp(slot, 0, Outputs::kMaxChannels - 1);
	slot_ = slot;
	loading_ = true;
	if (auto *m = qobject_cast<QStandardItemModel *>(platform_->model()))
		for (const QString &k : {QStringLiteral("mb1"), QStringLiteral("mbcustom")})
			m->item(platform_->findData(k))->setEnabled(slot != 0);
	const Outputs::Channel *c = slotChannel(slot);
	useMain_->setChecked(!c || c->useMainQuality);
	canvas_->setCurrentIndex(c && c->canvas == "vertical" ? 1 : 0);
	slotQuality_ = c && !c->useMainQuality ? c->quality : outputs_.streamSettings();
	username_ = c ? QString::fromStdString(c->username) : QString();
	password_.clear();
	clearPassword_ = false;
	if (c) {
		int idx = platform_->findData(QString::fromStdString(c->preset));
		if (idx < 0 || c->preset == "none")
			idx = platform_->findData(QString::fromStdString(c->server).startsWith(QLatin1String("srt://"))
							  ? QStringLiteral("srt")
							  : QStringLiteral("custom"));
		platform_->setCurrentIndex(idx);
		server_->setText(QString::fromStdString(c->server));
		std::string saved;
		outputs_.streamKey(c->id, saved);
		savedKey_ = QString::fromStdString(saved);
		key_->setPlaceholderText(QStringLiteral("Key from the streaming platform"));
	} else {
		// 빈 목적지 = 없음 (vMix 2~5번 기본값 "None"). 1번은 바로 쓰도록 사용자 지정 RTMP
		platform_->setCurrentIndex(platform_->findData(slot == 0 ? QStringLiteral("custom") : QStringLiteral("none")));
		server_->clear();
		key_->setPlaceholderText(QStringLiteral("Key from the streaming platform"));
		savedKey_.clear();
		platformChanged();
	}
	// 저장된 키는 vMix처럼 ●●●로 채워 둔다 (돋보기로 보기). 고치지 않으면 다시 저장하지 않는다
	key_->setText(c ? savedKey_ : QString());
	key_->setEchoMode(QLineEdit::Password);
	loading_ = false;
	dirty_ = false;
	updateFieldRows();
	reloadProfiles();
	reloadQuality();
	refreshStatus();
}

void StreamDialog::updateFieldRows()
{
	// 목적지가 "없음"이면 URL·키·고급·1번 품질 같이 쓰기를 숨긴다 (vMix와 같음)
	const QString key = platform_->currentData().toString();
	const bool none = key == QLatin1String("none");
	const bool mb = key == QLatin1String("mb1"); // URL은 1번 목적지 것
	form_->setRowVisible(fieldRows_[0], !none && !mb);
	form_->setRowVisible(fieldRows_[1], !none);
	form_->setRowVisible(fieldRows_[2], !none);
	const bool multi = key.startsWith(QLatin1String("mb")); // 다중 비트레이트는 따로 정한 품질만
	form_->setRowVisible(useMain_, !none && !multi && slot_ != 0);
	form_->setRowVisible(canvas_, !none);
	key_->setPlaceholderText(mb ? QStringLiteral("Stream name of this quality (e.g. key1_720p)") : key_->placeholderText());
}

void StreamDialog::platformChanged()
{
	const std::string key = platform_->currentData().toString().toStdString();
	const std::string server = Outputs::presetServer(key);
	if (key == "mb1" || key == "mbcustom") {
		if (key == "mb1")
			server_->clear();
		if (slotQuality_.preset.empty() || useMain_->isChecked())
			slotQuality_ = outputs_.streamSettings();
		reloadQuality();
	} else if (!server.empty()) {
		server_->setText(QString::fromStdString(server));
	} else {
		// 다른 플랫폼 주소가 남아 있으면 비운다
		const QString now = server_->text().trimmed();
		for (const auto &p : kPlatforms)
			if (!Outputs::presetServer(p.key).empty() && now == QString::fromStdString(Outputs::presetServer(p.key)))
				server_->clear();
		server_->setPlaceholderText(key == "srt" ? QStringLiteral("srt://address:port?streamid=…")
							 : QStringLiteral("rtmp://…  ·  rtmps://…"));
	}
	updateFieldRows();
	refreshStatus();
}

bool StreamDialog::commit(bool quiet)
{
	if (!dirty_)
		return true;
	const Outputs::Channel *existing = slotChannel(slot_);
	auto fail = [&](const QString &text) {
		if (!quiet)
			QMessageBox::warning(this, windowTitle(), QStringLiteral("Destination %1: %2").arg(slot_ + 1).arg(text));
		return false;
	};

	// 목적지 "없음" = 이 번호를 비운다 (스트림 키도 키체인에서 지움)
	if (platform_->currentData().toString() == QLatin1String("none")) {
		if (existing) {
			if (busy(outputs_.status(existing->id).state))
				return fail(QStringLiteral("This destination is streaming. Stop it first."));
			if (!quiet && !askConfirm(this, QStringLiteral("Clear Destination"),
						  QStringLiteral("Clear destination %1 '%2'?\nThe stream key saved in the keychain is also deleted.")
							  .arg(slot_ + 1)
							  .arg(QString::fromStdString(existing->name)),
						  QStringLiteral("Clear")))
				return false;
			outputs_.removeChannel(existing->id);
			emit edited();
		}
		dirty_ = false;
		return true;
	}

	Outputs::Channel c;
	if (existing)
		c = *existing;
	else
		c.enabled = true;
	c.preset = platform_->currentData().toString().toStdString();
	c.server = server_->text().trimmed().toStdString();
	c.slot = slot_;
	c.useMainQuality = usesMain();
	c.canvas = canvas_->currentData().toString().toStdString();
	c.quality = slotQuality_;
	c.username = username_.trimmed().toStdString();
	// 이름 = 플랫폼 이름 (사용자 지정이면 서버 주소의 호스트)
	const int pi = std::max(0, platform_->currentIndex());
	c.name = kPlatforms[pi].name;
	if (c.preset == "custom" || c.preset == "srt" || c.preset == "mbcustom") {
		const QString host = QUrl(QString::fromStdString(c.server)).host();
		if (!host.isEmpty())
			c.name = host.toStdString();
	}
	std::string key = key_->text().trimmed().toStdString();
	if (existing && QString::fromStdString(key) == savedKey_)
		key.clear(); // 그대로 = 바꾸지 않음
	const QString server = QString::fromStdString(c.server);
	const bool srt = server.startsWith(QLatin1String("srt://")) || server.startsWith(QLatin1String("rist://"));

	// 새 목적지인데 키도 주소도 안 넣었으면 아무것도 만들지 않는다
	if (!existing && key.empty() && c.preset != "mb1" && (c.server.empty() || c.server == Outputs::presetServer(c.preset))) {
		dirty_ = false;
		return true;
	}
	if (c.preset == "mb1") {
		// 1번 서버로 보내므로 주소는 저장하지 않는다. 스트림 이름(키)만 있으면 된다
		c.server.clear();
		if (!outputs_.channelAt(0))
			return fail(QStringLiteral("Please set destination 1 first."));
		if (!existing && key.empty())
			return fail(QStringLiteral("Please enter the stream name (key) of this quality."));
	} else if (c.server.empty())
		return fail(QStringLiteral("Please enter the URL."));
	else if (!server.startsWith(QLatin1String("rtmp://")) && !server.startsWith(QLatin1String("rtmps://")) && !srt)
		return fail(QStringLiteral("The URL must start with rtmp://, rtmps:// or srt://."));
	if (!existing && key.empty() && !srt && c.preset != "mb1")
		return fail(QStringLiteral("Please enter the stream key."));

	std::string id;
	if (existing) {
		if (!outputs_.updateChannel(c))
			return fail(QStringLiteral("This destination is streaming. Stop it first."));
		id = c.id;
	} else {
		c.id.clear();
		id = outputs_.addChannel(c);
		if (id.empty())
			return fail(QStringLiteral("This destination is not available."));
	}
	// 다른 번호와 같은 키면 알린다 (한 키 = 화면 하나. 쇼츠는 따로 받은 세로 키) (D-115)
	if (!key.empty())
		for (const Outputs::Channel &o : outputs_.channels()) {
			std::string other;
			if (o.id != id && outputs_.streamKey(o.id, other) && other == key) {
				QMessageBox::warning(this, windowTitle(),
						     QStringLiteral("Destination %1 uses the same stream key as destination %2 (%3).\n\n"
								    "One stream key can carry only one picture, so both cannot stream at once.\n"
								    "For Shorts, use the separate vertical key from YouTube Studio.")
							     .arg(slot_ + 1)
							     .arg(o.slot + 1)
							     .arg(QString::fromStdString(o.name)));
				break;
			}
		}
	std::string error;
	if (!key.empty() && !outputs_.setStreamKey(id, key, error))
		return fail(QStringLiteral("Unable to save the stream key in the keychain.\n%1").arg(QString::fromStdString(error)));
	if ((!password_.isEmpty() || clearPassword_) &&
	    !outputs_.setStreamPassword(id, clearPassword_ ? std::string() : password_.toStdString(), error))
		return fail(QStringLiteral("Unable to save the password in the keychain.\n%1").arg(QString::fromStdString(error)));
	password_.clear();
	clearPassword_ = false;
	dirty_ = false;
	emit edited();
	if (!existing)
		loadSlot(slot_); // 버튼 색·키 안내를 새 목적지로
	return true;
}

void StreamDialog::reject()
{
	// 창 닫기(✕·Esc)도 고친 내용을 저장한다. 저장할 수 없는 내용이면 묻는다
	if (!commit(true) &&
	    !askConfirm(this, windowTitle(), QStringLiteral("The changes cannot be saved (check the URL and stream key).\nDiscard them and close?"),
			QStringLiteral("Discard and Close")))
		return;
	QDialog::reject();
}

void StreamDialog::refreshStatus()
{
	for (int i = 0; i < Outputs::kMaxChannels; ++i) {
		QPushButton *b = dest_[i];
		QString state = QStringLiteral("empty");
		QString tip = QStringLiteral("%1: None (click to set a destination)").arg(i + 1);
		if (const Outputs::Channel *ch = outputs_.channelAt(i)) {
			const Outputs::ChannelStatus st = outputs_.status(ch->id);
			state = st.state == State::Error           ? QStringLiteral("error")
				: st.state == State::Reconnecting  ? QStringLiteral("retry")
				: st.weak                           ? QStringLiteral("weak")
				: busy(st.state)                    ? QStringLiteral("live")
								    : QStringLiteral("idle");
			tip = QStringLiteral("%1: %2 - %3").arg(i + 1).arg(QString::fromStdString(ch->name),
									  QString::fromUtf8(Outputs::stateText(st.state)));
			if (st.state == State::Error && !st.error.empty())
				tip += QStringLiteral("\n") + QString::fromStdString(st.error);
			else if (st.state == State::Reconnecting)
				tip += QStringLiteral(" (in %1 seconds)").arg(st.retrySeconds);
		}
		if (b->property("state").toString() != state) {
			b->setProperty("state", state);
			repolish(b);
		}
		b->setToolTip(tip);
		const QSignalBlocker block(b);
		b->setChecked(i == slot_);
	}

	const bool none = platform_->currentData().toString() == QLatin1String("none");
	const Outputs::Channel *c = slotChannel(slot_);
	const Outputs::ChannelStatus st = c ? outputs_.status(c->id) : Outputs::ChannelStatus{};
	const bool live = c && busy(st.state);
	// N번 시작/정지: 목적지가 "없음"이면 숨긴다 (vMix)
	startOne_->setVisible(!none || live);
	startOne_->setText(live ? QStringLiteral("Stop %1").arg(slot_ + 1) : QStringLiteral("Start %1").arg(slot_ + 1));
	startOne_->setToolTip(c ? QStringLiteral("%1: %2").arg(slot_ + 1).arg(QString::fromUtf8(Outputs::stateText(st.state)))
				: QString());
	startOne_->setProperty("live", live);
	repolish(startOne_);

	// 송출 중인 목적지는 고칠 수 없다. 품질·프로필은 하나라도 송출 중이면 잠근다
	for (QWidget *w : std::initializer_list<QWidget *>{platform_, server_, key_, advanced_, useMain_})
		w->setEnabled(!live);
	// 품질: 1번 품질이면 그것을 쓰는 목적지가 송출 중일 때, 따로 정한 품질이면 이 목적지가 송출 중일 때 잠근다
	const bool qualityLocked = none || (usesMain() ? outputs_.mainQualityInUse() : live);
	quality_->setEnabled(!qualityLocked);
	qualityGear_->setEnabled(!qualityLocked);
	const bool any = outputs_.isStreaming();
	for (QWidget *w : std::initializer_list<QWidget *>{profile_, profileAdd_})
		w->setEnabled(!any);
	profileRemove_->setEnabled(!any && outputs_.profileNames().size() > 1);
	startAll_->setText(any ? QStringLiteral("Stop All") : QStringLiteral("Start All"));
	startAll_->setProperty("live", any);
	repolish(startAll_);
	startAll_->setEnabled(any || !outputs_.channels().empty() || dirty_);
}

// ================================================================ 품질 창 (vMix "Streaming Quality")

QualityDialog::QualityDialog(const core::Outputs::StreamSettings &initial, const QString &title, bool shared,
			     const std::vector<std::pair<int, std::string>> &inputs, QWidget *parent)
	: QDialog(parent),
	  initial_(initial)
{
	setObjectName(QStringLiteral("QualityDialog"));
	setWindowTitle(title);
	setMinimumWidth(600);
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(18, 14, 18, 12);
	root->setSpacing(8);

	auto heading = [this](const QString &t) {
		auto *l = new QLabel(t, this);
		l->setObjectName(QStringLiteral("StreamField"));
		return l;
	};

	// ---- 맨 위: 영상 비트레이트 · 인코딩 크기 · 오디오 비트레이트 ----
	auto *top = new QGridLayout();
	top->setHorizontalSpacing(10);
	top->setVerticalSpacing(4);
	top->addWidget(heading(QStringLiteral("Video Bit Rate")), 0, 0);
	top->addWidget(heading(QStringLiteral("Encode Size")), 0, 1, 1, 3);
	top->addWidget(heading(QStringLiteral("Audio Bit Rate")), 0, 4);
	video_ = new QComboBox(this);
	video_->setEditable(true);
	video_->setValidator(new QIntValidator(50, 100000, video_));
	// vMix 목록과 같음 (그보다 높은 값은 직접 입력, 2160p 프리셋 등)
	for (int b : {50, 100, 200, 300, 350, 500, 650, 800, 950, 1000, 1200, 1500, 1800, 2000, 2500, 3000, 3500, 4000,
		      4500, 6000, 8000, 10000, 12000, 14000})
		video_->addItem(QString::number(b));
	video_->setToolTip(QStringLiteral("kbps. Select from the list or enter a value"));
	top->addWidget(video_, 1, 0);
	width_ = new QSpinBox(this);
	width_->setRange(128, 7680);
	width_->setButtonSymbols(QAbstractSpinBox::NoButtons);
	height_ = new QSpinBox(this);
	height_->setRange(128, 4320);
	height_->setButtonSymbols(QAbstractSpinBox::NoButtons);
	top->addWidget(width_, 1, 1);
	auto *x = new QLabel(QStringLiteral("×"), this);
	x->setAlignment(Qt::AlignCenter);
	top->addWidget(x, 1, 2);
	top->addWidget(height_, 1, 3);
	audio_ = new QComboBox(this);
	for (int b : {320, 256, 224, 192, 160, 128, 112, 96, 80, 64})
		audio_->addItem(QString::number(b), b);
	audio_->setToolTip(QStringLiteral("kbps"));
	top->addWidget(audio_, 1, 4);
	top->setColumnStretch(0, 2);
	top->setColumnStretch(1, 1);
	top->setColumnStretch(3, 1);
	top->setColumnStretch(4, 2);
	root->addLayout(top);
	root->addSpacing(6);

	auto *form = new QFormLayout();
	form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
	form->setHorizontalSpacing(12);
	form->setVerticalSpacing(6);

	// ---- 영상 ----
	form->addRow(heading(QStringLiteral("Video")), new QWidget(this));
	source_ = new QComboBox(this);
	source_->addItem(QStringLiteral("Output"), 0);
	for (const auto &[number, name] : inputs)
		source_->addItem(QStringLiteral("%1  %2").arg(number).arg(QString::fromStdString(name)), number);
	source_->setToolTip(QStringLiteral("A single input can be sent instead of the Output (for example a clean camera).\n"
					   "Audio follows the channel (bus) below"));
	form->addRow(QStringLiteral("Source"), source_);
	codec_ = new QComboBox(this);
	for (const std::string &c : Outputs::availableCodecs())
		codec_->addItem(QString::fromStdString(Outputs::codecLabel(c)), QString::fromStdString(c));
	codec_->setToolTip(QStringLiteral("Only codecs available on this computer are listed.\n"
					  "Use HEVC and AV1 only where they are accepted, such as YouTube (CHZZK, SOOP and Twitch need H.264)"));
	form->addRow(QStringLiteral("Format"), codec_);
	profile_ = new QComboBox(this);
	form->addRow(QStringLiteral("Profile"), profile_);
	speed_ = new QComboBox(this);
	speed_->setToolTip(QStringLiteral("Encoder speed preset. Default if the hardware encoder has no choice"));
	form->addRow(QStringLiteral("Preset"), speed_);
	aspect_ = new QComboBox(this);
	aspect_->addItem(QStringLiteral("Source"), QStringLiteral("original"));
	aspect_->addItem(QStringLiteral("Square (1:1)"), QStringLiteral("square"));
	aspect_->addItem(QStringLiteral("Vertical (9:16)"), QStringLiteral("vertical"));
	aspect_->setToolTip(QStringLiteral("Crops the centre for vertical streams such as Shorts and Reels.\nDisplays and recording are not affected"));
	form->addRow(QStringLiteral("Aspect Ratio / Crop"), aspect_);

	// ---- 오디오 ----
	form->addRow(heading(QStringLiteral("Audio")), new QWidget(this));
	auto *afmt = new QComboBox(this);
	afmt->addItem(QStringLiteral("AAC"));
	afmt->setEnabled(false);
	form->addRow(QStringLiteral("Format"), afmt);
	track_ = new QComboBox(this);
	for (int bus = 0; bus < core::AudioMixer::kBusCount; ++bus)
		track_->addItem(QString::fromLatin1(core::AudioMixer::busLabel(bus)), bus);
	track_->setToolTip(QStringLiteral("Audio bus to stream"));
	form->addRow(QStringLiteral("Channel"), track_);

	// ---- 모든 목적지 공통 설정 (1번에서만 고친다) ----
	form->addRow(heading(QStringLiteral("Settings for all destinations")), new QWidget(this));
	keyframe_ = new QComboBox(this);
	for (int k = 1; k <= 10; ++k)
		keyframe_->addItem(QStringLiteral("%1 seconds").arg(k), k);
	keyframe_->setToolTip(QStringLiteral("Keyframe interval. Most platforms recommend 2 seconds (CHZZK 1 second)"));
	form->addRow(QStringLiteral("Keyframe Interval"), keyframe_);
	delay_ = new QComboBox(this);
	for (int d : {0, 5, 10, 15, 20, 25, 30, 35, 40, 60, 120, 180, 240, 300})
		delay_->addItem(QStringLiteral("%1 seconds").arg(d), d);
	form->addRow(QStringLiteral("Stream Delay"), delay_);
	auto *checks = new QHBoxLayout();
	cbr_ = new QCheckBox(QStringLiteral("Constant Bit Rate (CBR)"), this);
	strict_ = new QCheckBox(QStringLiteral("Strict CBR"), this);
	strict_->setToolTip(QStringLiteral("Keeps the bit rate from exceeding the set value (VideoToolbox maximum bit rate)"));
	checks->addWidget(cbr_);
	checks->addWidget(strict_);
	checks->addStretch(1);
	form->addRow(QString(), checks);
	// 자동 비트레이트 (D-112): 인터넷이 밀리면 화질을 잠깐 낮춰 끊김을 막고, 나아지면 4초마다 10%씩 되돌린다
	auto_ = new QCheckBox(QStringLiteral("Auto Bitrate (lower the bit rate when the connection is slow)"), this);
	auto_->setToolTip(QStringLiteral("When the internet connection cannot keep up, the video bit rate is lowered for a moment"
					 " instead of dropping frames or disconnecting, then raised back step by step.\n"
					 "Works with CBR and RTMP destinations. Not used together with Stream Delay."));
	form->addRow(QString(), auto_);
	root->addLayout(form);
	for (QWidget *w : std::initializer_list<QWidget *>{keyframe_, delay_, cbr_, strict_, auto_})
		w->setEnabled(shared);
	if (!shared)
		root->addWidget(help(QStringLiteral("Change these settings in the quality of destination 1."), this));

	// vMix처럼 저장 · 취소 순서 (QDialogButtonBox는 Mac에서 순서를 바꾸므로 직접 놓는다)
	auto *buttons = new QHBoxLayout();
	buttons->addStretch(1);
	auto *ok = new QPushButton(QStringLiteral("Save"), this);
	auto *cancel = new QPushButton(QStringLiteral("Cancel"), this);
	for (QPushButton *b : {ok, cancel}) {
		b->setMinimumWidth(130);
		buttons->addWidget(b);
	}
	ok->setDefault(true);
	connect(ok, &QPushButton::clicked, this, &QDialog::accept);
	connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
	root->addLayout(buttons);

	// ---- 값 채우기 ----
	const Outputs::StreamSettings &s = initial_;
	obs_video_info ovi = {};
	obs_get_video_info(&ovi);
	video_->setCurrentText(QString::number(s.videoBitrate));
	width_->setValue(s.width > 0 ? s.width : int(ovi.output_width));
	height_->setValue(s.height > 0 ? s.height : int(ovi.output_height));
	int ai = audio_->findData(s.audioBitrate);
	if (ai < 0) {
		audio_->addItem(QString::number(s.audioBitrate), s.audioBitrate);
		ai = audio_->count() - 1;
	}
	audio_->setCurrentIndex(ai);
	codec_->setCurrentIndex(std::max(0, codec_->findData(QString::fromStdString(s.codec))));
	updateProfiles();
	profile_->setCurrentIndex(std::max(0, profile_->findData(QString::fromStdString(s.profile))));
	updateSpeeds();
	track_->setCurrentIndex(std::max(0, track_->findData(s.audioTrack)));
	aspect_->setCurrentIndex(std::max(0, aspect_->findData(QString::fromStdString(s.aspect))));
	int si = source_->findData(s.sourceInput);
	if (si < 0) {
		source_->addItem(QStringLiteral("%1  (missing input)").arg(s.sourceInput), s.sourceInput);
		si = source_->count() - 1;
	}
	source_->setCurrentIndex(si);
	int ki = keyframe_->findData(s.keyframeSec);
	keyframe_->setCurrentIndex(ki < 0 ? 1 : ki);
	int di = delay_->findData(s.delaySec);
	if (di < 0) {
		delay_->addItem(QStringLiteral("%1 seconds").arg(s.delaySec), s.delaySec);
		di = delay_->count() - 1;
	}
	delay_->setCurrentIndex(di);
	cbr_->setChecked(s.cbr);
	strict_->setChecked(s.strictCbr);
	auto_->setChecked(s.autoBitrate);

	connect(codec_, &QComboBox::activated, this, [this]() {
		updateProfiles();
		updateSpeeds();
	});
	// 비율을 바꾸면 인코딩 크기도 그 비율로 (긴 변 유지: 1280×720 → 세로 720×1280, 정사각형 720×720)
	connect(aspect_, &QComboBox::activated, this, [this]() {
		const QString a = aspect_->currentData().toString();
		const int w = width_->value(), h = height_->value();
		const int shortSide = std::min(w, h), longSide = std::max(w, h);
		if (a == QLatin1String("vertical")) {
			width_->setValue(shortSide);
			height_->setValue(longSide);
		} else if (a == QLatin1String("square")) {
			width_->setValue(shortSide);
			height_->setValue(shortSide);
		} else if (h > w || h == w) {
			height_->setValue(shortSide);
			width_->setValue((shortSide * 16 / 9 + 1) & ~1);
		}
	});
}

void QualityDialog::updateProfiles()
{
	const QString keep = profile_->currentData().toString();
	const QSignalBlocker b(profile_);
	profile_->clear();
	if (codec_->currentData().toString() == QLatin1String("h264")) {
		profile_->addItem(QStringLiteral("Baseline"), QStringLiteral("baseline"));
		profile_->addItem(QStringLiteral("Main"), QStringLiteral("main"));
		profile_->addItem(QStringLiteral("High"), QStringLiteral("high"));
	} else {
		profile_->addItem(QStringLiteral("Main"), QStringLiteral("main"));
	}
	profile_->setCurrentIndex(std::max(0, profile_->findData(keep.isEmpty() ? QString::fromStdString(initial_.profile) : keep)));
}

void QualityDialog::updateSpeeds()
{
	const QString keep = speed_->count() ? speed_->currentData().toString() : QString::fromStdString(initial_.speed);
	speed_->clear();
	speed_->addItem(QStringLiteral("Default"), QString());
	for (const auto &[value, name] : Outputs::speedOptions(codec_->currentData().toString().toStdString()))
		speed_->addItem(QString::fromStdString(name), QString::fromStdString(value));
	speed_->setEnabled(speed_->count() > 1);
	speed_->setCurrentIndex(std::max(0, speed_->findData(keep)));
}

Outputs::StreamSettings QualityDialog::result() const
{
	Outputs::StreamSettings s = initial_;
	s.videoBitrate = std::max(50, video_->currentText().toInt());
	obs_video_info ovi = {};
	obs_get_video_info(&ovi);
	s.width = width_->value();
	s.height = height_->value();
	s.audioBitrate = audio_->currentData().toInt();
	s.codec = codec_->currentData().toString().toStdString();
	s.profile = profile_->currentData().toString().toStdString();
	s.speed = speed_->currentData().toString().toStdString();
	s.audioTrack = track_->currentData().toInt();
	s.aspect = aspect_->currentData().toString().toStdString();
	s.sourceInput = source_->currentData().toInt();
	s.keyframeSec = keyframe_->currentData().toInt();
	s.delaySec = delay_->currentData().toInt();
	s.cbr = cbr_->isChecked();
	s.strictCbr = strict_->isChecked();
	s.autoBitrate = auto_->isChecked();
	s.preset = Outputs::matchPreset(s);
	return s;
}

// ================================================================ 고급 (vMix "Advanced")

StreamAuthDialog::StreamAuthDialog(const QString &username, bool hasPassword, QWidget *parent) : QDialog(parent)
{
	setWindowTitle(QStringLiteral("Advanced"));
	setMinimumWidth(420);
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(18, 14, 18, 12);
	auto *form = new QFormLayout();
	form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
	auto *head = new QLabel(QStringLiteral("Streaming Authentication"), this);
	head->setObjectName(QStringLiteral("StreamField"));
	form->addRow(QString(), head);
	user_ = new QLineEdit(username, this);
	form->addRow(QStringLiteral("Username"), user_);
	pass_ = new QLineEdit(this);
	pass_->setEchoMode(QLineEdit::Password);
	pass_->setPlaceholderText(hasPassword ? QStringLiteral("Saved in the keychain. Enter only to change") : QString());
	form->addRow(QStringLiteral("Password"), pass_);
	root->addLayout(form);
	root->addWidget(help(QStringLiteral("Enter only if the server requires RTMP authentication. Most platforms do not need it."), this));
	auto *buttons = new QDialogButtonBox(this);
	buttons->addButton(QStringLiteral("OK"), QDialogButtonBox::AcceptRole)->setDefault(true);
	buttons->addButton(QStringLiteral("Cancel"), QDialogButtonBox::RejectRole);
	connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	root->addWidget(buttons);
}

QString StreamAuthDialog::username() const
{
	return user_->text().trimmed();
}

QString StreamAuthDialog::password() const
{
	return username().isEmpty() ? QString() : pass_->text();
}

bool StreamAuthDialog::clearPassword() const
{
	return username().isEmpty();
}

// ================================================================ 상태 창

StreamStatusDialog::StreamStatusDialog(core::Outputs &outputs, QWidget *parent) : QDialog(parent), outputs_(outputs)
{
	setAttribute(Qt::WA_DeleteOnClose);
	setWindowTitle(QStringLiteral("Streaming Status"));
	resize(640, 400);
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(12, 12, 12, 12);
	root->setSpacing(10);
	text_ = new QPlainTextEdit(this);
	text_->setObjectName(QStringLiteral("StreamStatusText"));
	text_->setReadOnly(true);
	text_->setLineWrapMode(QPlainTextEdit::NoWrap);
	root->addWidget(text_, 1);
	auto *foot = new QHBoxLayout();
	auto *logs = new QPushButton(QStringLiteral("View Log File"), this);
	logs->setMinimumWidth(140);
	logs->setToolTip(QStringLiteral("Opens the log folder of the app"));
	connect(logs, &QPushButton::clicked, this, []() {
		QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdString(core::logging::logDir())));
	});
	foot->addWidget(logs);
	foot->addStretch(1);
	auto *close = new QPushButton(QStringLiteral("Close"), this);
	close->setMinimumWidth(140);
	connect(close, &QPushButton::clicked, this, &QDialog::close);
	foot->addWidget(close);
	root->addLayout(foot);

	auto *timer = new QTimer(this);
	timer->setInterval(1000);
	connect(timer, &QTimer::timeout, this, &StreamStatusDialog::tick);
	timer->start();
	tick();
}

void StreamStatusDialog::tick()
{
	const auto stats = outputs_.channelStats();
	const int64_t now = int64_t(os_gettime_ns());
	QStringList lines;
	for (const Outputs::ChannelStats &cs : stats) {
		const Outputs::ChannelStatus st = outputs_.status(cs.id);
		const Outputs::Channel *c = outputs_.channel(cs.id);
		Sample &smp = samples_[cs.id];
		if (cs.totalBytes < smp.bytes || !busy(cs.state)) {
			smp = Sample{};
		} else if (smp.ns > 0 && now > smp.ns) {
			smp.kbps = double(cs.totalBytes - smp.bytes) * 8.0 / 1000.0 / (double(now - smp.ns) / 1e9);
		}
		smp.bytes = cs.totalBytes;
		smp.ns = now;

		QString line = QStringLiteral("Stream %1 (%2): %3")
				       .arg(c ? c->slot + 1 : 0)
				       .arg(QString::fromStdString(cs.name), QString::fromUtf8(Outputs::stateText(cs.state)));
		const bool live = cs.state == State::Live || cs.state == State::Reconnecting;
		if (cs.state == State::Reconnecting)
			line += QStringLiteral(" (in %1 seconds)").arg(st.retrySeconds);
		if (live && st.startedNs > 0)
			line += QStringLiteral("  ·  %1").arg(durationText(now - st.startedNs));
		if (cs.state == State::Live && smp.kbps > 0)
			line += QStringLiteral("  ·  %1 kbps").arg(qRound(smp.kbps));
		if (live) {
			const double dropPct = cs.totalFrames > 0 ? 100.0 * double(cs.droppedFrames) / double(cs.totalFrames) : 0.0;
			line += QStringLiteral("  ·  Dropped %1 (%2%)").arg(cs.droppedFrames).arg(dropPct, 0, 'f', 1);
		}
		if (st.autoBitrate && cs.state == State::Live)
			line += QStringLiteral("  ·  Auto bitrate %1 / %2 kbps").arg(st.videoKbps).arg(st.targetKbps);
		if (st.weak)
			line += QStringLiteral("  ·  WEAK SIGNAL (congestion %1%)").arg(qRound(st.congestion * 100));
		if (st.reconnects > 0)
			line += QStringLiteral("  ·  Reconnected %1 times").arg(st.reconnects);
		if (cs.state == State::Error && !st.error.empty())
			line += QStringLiteral("  —  ") + QString::fromStdString(st.error);
		lines << line;
		if (c)
			lines << QStringLiteral("    %1  ·  %2")
					 .arg(QString::fromStdString(Outputs::qualitySummary(outputs_.effectiveQuality(*c))),
					      QString::fromStdString(Outputs::encoderNameFor(outputs_.effectiveQuality(*c).codec)));
	}
	if (stats.empty())
		lines << QStringLiteral("No destinations. Set them in Streaming Settings.");
	if (!outputs_.streamLog().empty()) {
		lines << QString() << QStringLiteral("---- Log ----");
		for (const std::string &l : outputs_.streamLog())
			lines << QString::fromStdString(l);
	}
	const QString text = lines.join(QLatin1Char('\n'));
	if (text == text_->toPlainText())
		return;
	// 읽던 자리를 지킨다 (맨 아래를 보고 있었으면 계속 맨 아래)
	QScrollBar *bar = text_->verticalScrollBar();
	const bool atEnd = bar->value() >= bar->maximum() - 2;
	const int keep = bar->value();
	text_->setPlainText(text);
	bar->setValue(atEnd ? bar->maximum() : keep);
}

} // namespace goyo::ui
