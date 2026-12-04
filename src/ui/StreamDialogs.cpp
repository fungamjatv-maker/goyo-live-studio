// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/StreamDialogs.h"

#include "ui/OutputDialogs.h"
#include "ui/Theme.h"

#include <obs.h>
#include <util/platform.h>

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStyle>
#include <QTableWidget>
#include <QTimer>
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
	{"youtube", "YouTube", "YouTube"},
	{"chzzk", "치지직 (CHZZK)", "치지직"},
	{"soop", "SOOP (아프리카TV)", "SOOP"},
	{"twitch", "Twitch", "Twitch"},
	{"facebook", "Facebook Live", "Facebook"},
	{"custom", "사용자 지정 RTMP", "사용자 지정"},
	{"srt", "SRT", "SRT"},
};

bool isPlatformName(const QString &text)
{
	return std::any_of(std::begin(kPlatforms), std::end(kPlatforms),
			   [&](const auto &p) { return text == QString::fromUtf8(p.name); });
}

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
	setWindowTitle(QStringLiteral("송출 설정"));
	setMinimumWidth(720);

	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(18, 14, 18, 12);
	root->setSpacing(10);

	// ---- 목적지 1~5 ----
	auto *destRow = new QHBoxLayout();
	destRow->setSpacing(6);
	auto *destLabel = new QLabel(QStringLiteral("목적지"), this);
	destLabel->setObjectName(QStringLiteral("StreamField"));
	destRow->addWidget(destLabel);
	for (int i = 0; i < Outputs::kMaxChannels; ++i) {
		dest_[i] = new QPushButton(QString::number(i + 1), this);
		dest_[i]->setObjectName(QStringLiteral("StreamDest"));
		dest_[i]->setFixedSize(36, 30);
		dest_[i]->setCheckable(true);
		dest_[i]->setFocusPolicy(Qt::NoFocus);
		destRow->addWidget(dest_[i]);
		connect(dest_[i], &QPushButton::clicked, this, [this, i]() {
			if (i == slot_) {
				dest_[i]->setChecked(true);
				return;
			}
			if (!commit(false)) {
				dest_[i]->setChecked(false);
				return;
			}
			loadSlot(i);
		});
	}
	destRow->addSpacing(10);
	slotState_ = new QLabel(this);
	slotState_->setObjectName(QStringLiteral("DialogHelp"));
	destRow->addWidget(slotState_, 1);
	root->addLayout(destRow);

	auto *form = new QFormLayout();
	form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
	form->setHorizontalSpacing(12);
	form->setVerticalSpacing(8);

	// ---- 프로필 ----
	auto *profRow = new QHBoxLayout();
	profRow->setSpacing(6);
	profile_ = new QComboBox(this);
	profile_->setToolTip(QStringLiteral("목적지 묶음과 품질을 프로필로 저장해 두고 골라 씁니다 (예: 주일 예배, 행사)"));
	profRow->addWidget(profile_, 1);
	profileAdd_ = new QPushButton(QStringLiteral("추가"), this);
	profileAdd_->setToolTip(QStringLiteral("지금 프로필을 복사해 새 프로필을 만듭니다"));
	profileRename_ = new QPushButton(QStringLiteral("이름 바꾸기"), this);
	profileRemove_ = new QPushButton(QStringLiteral("삭제"), this);
	profRow->addWidget(profileAdd_);
	profRow->addWidget(profileRename_);
	profRow->addWidget(profileRemove_);
	form->addRow(QStringLiteral("프로필"), profRow);

	// ---- 목적지 내용 ----
	platform_ = new QComboBox(this);
	for (const auto &p : kPlatforms)
		platform_->addItem(QString::fromUtf8(p.label), QString::fromLatin1(p.key));
	form->addRow(QStringLiteral("플랫폼"), platform_);
	name_ = new QLineEdit(this);
	name_->setMaxLength(32);
	form->addRow(QStringLiteral("이름"), name_);
	server_ = new QLineEdit(this);
	server_->setPlaceholderText(QStringLiteral("rtmp://…  ·  rtmps://…  ·  srt://…"));
	form->addRow(QStringLiteral("URL"), server_);
	key_ = new QLineEdit(this);
	key_->setEchoMode(QLineEdit::Password);
	QAction *reveal = key_->addAction(theme::icon(QStringLiteral("search"), theme::kTextDim), QLineEdit::TrailingPosition);
	reveal->setToolTip(QStringLiteral("입력한 키 보기"));
	connect(reveal, &QAction::triggered, this, [this]() {
		key_->setEchoMode(key_->echoMode() == QLineEdit::Password ? QLineEdit::Normal : QLineEdit::Password);
	});
	form->addRow(QStringLiteral("스트림 키"), key_);
	keyHint_ = help(QString(), this);
	form->addRow(QString(), keyHint_);
	enabled_ = new QCheckBox(QStringLiteral("‘모두 시작’·‘방송 송출’ 버튼을 누르면 이 목적지도 함께 시작"), this);
	form->addRow(QString(), enabled_);

	// ---- 품질: 1번 품질 같이 쓰기 또는 이 목적지만 (vMix "Use Stream 1 Quality") ----
	useMain_ = new QCheckBox(QStringLiteral("1번 품질 같이 쓰기"), this);
	useMain_->setToolTip(QStringLiteral("끄면 이 목적지만 다른 품질(해상도·비트레이트·코덱)로 보냅니다.\n"
					    "품질이 다른 목적지마다 인코더가 하나씩 더 돕니다."));
	form->addRow(QString(), useMain_);
	auto *qRow = new QHBoxLayout();
	qRow->setSpacing(6);
	quality_ = new QComboBox(this);
	qRow->addWidget(quality_, 1);
	qualityGear_ = new QPushButton(this);
	qualityGear_->setIcon(theme::icon(QStringLiteral("gear"), QColor(0xe0, 0xe0, 0xe0)));
	qualityGear_->setFixedWidth(34);
	qualityGear_->setToolTip(QStringLiteral("품질 자세히 (비트레이트 · 인코딩 크기 · 코덱 · 키프레임 · 프로필)"));
	qRow->addWidget(qualityGear_);
	form->addRow(QStringLiteral("품질"), qRow);
	encoder_ = help(QString(), this);
	form->addRow(QStringLiteral("인코더"), encoder_);
	root->addLayout(form);
	root->addWidget(help(QStringLiteral("목적지 1~4. 스트림 키는 프로젝트 파일이 아니라 키체인(자격 증명 관리자)에 저장됩니다."),
			     this));

	// ---- 아래 줄 ----
	auto *foot = new QHBoxLayout();
	foot->setSpacing(8);
	startOne_ = new QPushButton(this);
	startOne_->setObjectName(QStringLiteral("StreamStartOne"));
	foot->addWidget(startOne_);
	auto *status = new QPushButton(QStringLiteral("상태 보기"), this);
	foot->addWidget(status);
	clear_ = new QPushButton(QStringLiteral("이 목적지 지우기"), this);
	foot->addWidget(clear_);
	foot->addStretch(1);
	startAll_ = new QPushButton(QStringLiteral("모두 시작"), this);
	startAll_->setObjectName(QStringLiteral("StreamStartAll"));
	stopAll_ = new QPushButton(QStringLiteral("모두 정지"), this);
	auto *save = new QPushButton(QStringLiteral("저장 후 닫기"), this);
	save->setDefault(true);
	foot->addWidget(startAll_);
	foot->addWidget(stopAll_);
	foot->addWidget(save);
	root->addLayout(foot);

	// ---- 연결 ----
	auto markDirty = [this]() {
		if (!loading_)
			dirty_ = true;
	};
	connect(name_, &QLineEdit::textEdited, this, markDirty);
	connect(key_, &QLineEdit::textEdited, this, markDirty);
	connect(enabled_, &QCheckBox::toggled, this, markDirty);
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
		if (!loading_)
			platformChanged();
	});
	// 주소를 직접 고치면 사용자 지정으로 (SRT 주소면 SRT로)
	connect(server_, &QLineEdit::textEdited, this, [this, markDirty](const QString &text) {
		markDirty();
		const std::string preset = platform_->currentData().toString().toStdString();
		const QString t = text.trimmed();
		QString want;
		if (t.startsWith(QLatin1String("srt://")))
			want = QStringLiteral("srt");
		else if (preset != "custom" && preset != "srt" && Outputs::presetServer(preset) != t.toStdString())
			want = QStringLiteral("custom");
		if (!want.isEmpty() && platform_->currentData().toString() != want) {
			const QSignalBlocker b(platform_);
			platform_->setCurrentIndex(platform_->findData(want));
		}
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
		const QString name = QInputDialog::getText(this, QStringLiteral("프로필 추가"),
							   QStringLiteral("새 프로필 이름 (지금 프로필을 복사합니다)"),
							   QLineEdit::Normal,
							   QStringLiteral("프로필 %1").arg(outputs_.profileNames().size() + 1), &ok)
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
	connect(profileRename_, &QPushButton::clicked, this, [this]() {
		const int index = outputs_.activeProfile();
		bool ok = false;
		const QString name = QInputDialog::getText(this, QStringLiteral("프로필 이름 바꾸기"), QStringLiteral("이름"),
							   QLineEdit::Normal,
							   QString::fromStdString(outputs_.profileNames()[size_t(index)]), &ok)
					     .trimmed();
		if (!ok || name.isEmpty())
			return;
		outputs_.renameProfile(index, name.toStdString());
		emit edited();
		reloadProfiles();
	});
	connect(profileRemove_, &QPushButton::clicked, this, [this]() {
		const int index = outputs_.activeProfile();
		const QString name = QString::fromStdString(outputs_.profileNames()[size_t(index)]);
		if (!askConfirm(this, QStringLiteral("프로필 삭제"),
				QStringLiteral("‘%1’ 프로필을 삭제할까요?\n이 프로필 목적지의 스트림 키도 키체인에서 지웁니다.").arg(name),
				QStringLiteral("삭제")))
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
			s.preset = p.key;
			s.width = p.width;
			s.height = p.height;
			s.fps = p.fps;
			s.videoBitrate = p.videoBitrate;
			setViewQuality(s);
		}
		reloadQuality();
	});
	connect(qualityGear_, &QPushButton::clicked, this, [this]() {
		const QString title = usesMain() ? QStringLiteral("송출 품질 — 1번 (같이 쓰는 목적지 포함)")
						 : QStringLiteral("송출 품질 — %1번만").arg(slot_ + 1);
		QualityDialog dlg(viewQuality(), title, this);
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
			QMessageBox::warning(this, windowTitle(), QStringLiteral("URL과 스트림 키를 먼저 입력하세요."));
			return;
		}
		std::string error;
		if (!outputs_.startChannel(c->id, error) && !error.empty())
			QMessageBox::warning(this, windowTitle(), QString::fromStdString(error));
	});
	connect(status, &QPushButton::clicked, this, &StreamDialog::statusRequested);
	connect(clear_, &QPushButton::clicked, this, [this]() {
		const Outputs::Channel *c = slotChannel(slot_);
		if (!c) {
			dirty_ = false;
			loadSlot(slot_);
			return;
		}
		if (!askConfirm(this, QStringLiteral("목적지 지우기"),
				QStringLiteral("%1번 목적지 ‘%2’를 지울까요?\n키체인에 저장된 스트림 키도 함께 지웁니다.")
					.arg(slot_ + 1)
					.arg(QString::fromStdString(c->name)),
				QStringLiteral("지우기")))
			return;
		dirty_ = false;
		outputs_.removeChannel(c->id);
		emit edited();
		loadSlot(slot_);
	});
	connect(startAll_, &QPushButton::clicked, this, [this]() {
		if (!commit(false))
			return;
		std::string error;
		const bool started = outputs_.startStreaming(error);
		if (!error.empty())
			QMessageBox::warning(this, windowTitle(),
					     started ? QStringLiteral("일부 목적지를 시작하지 못했습니다.\n\n%1")
							       .arg(QString::fromStdString(error))
						     : QString::fromStdString(error));
	});
	connect(stopAll_, &QPushButton::clicked, this, [this]() { outputs_.stopStreaming(); });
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
					     QStringLiteral("1번 품질을 쓰는 목적지가 송출 중이라 바꿀 수 없습니다. 먼저 멈추세요."));
		else
			emit edited();
	} else {
		slotQuality_ = q;
		dirty_ = true;
	}
}

void StreamDialog::selectChannel(const std::string &channelId)
{
	int slot = 0;
	if (channelId == "new") { // 비어 있는 첫 목적지 (새로 추가)
		while (slot < Outputs::kMaxChannels - 1 && outputs_.channelAt(slot))
			++slot;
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
	int idx = quality_->findData(QString::fromStdString(s.preset));
	if (idx < 0) {
		// 프리셋과 다르면 지금 값을 보여 주는 "사용자 지정" 항목
		quality_->addItem(QStringLiteral("사용자 지정 · %1").arg(QString::fromStdString(Outputs::qualitySummary(s))),
				  QStringLiteral("custom"));
		idx = quality_->count() - 1;
	} else if (s.codec != "h264") {
		quality_->setItemText(idx, quality_->itemText(idx) + QStringLiteral(" · ") +
						   QString::fromStdString(Outputs::codecLabel(s.codec)));
	}
	quality_->setCurrentIndex(idx);
	quality_->setToolTip(QString::fromStdString(Outputs::qualitySummary(s)));
	QString enc = QString::fromStdString(Outputs::encoderNameFor(s.codec)) +
		      QStringLiteral("  ·  오디오 AAC %1 kbps · MASTER").arg(s.audioBitrate);
	if (s.delaySec > 0)
		enc += QStringLiteral("  ·  지연 %1초").arg(s.delaySec);
	encoder_->setText(enc);
}

void StreamDialog::loadSlot(int slot)
{
	slot = std::clamp(slot, 0, Outputs::kMaxChannels - 1);
	slot_ = slot;
	loading_ = true;
	const Outputs::Channel *c = slotChannel(slot);
	useMain_->setVisible(slot != 0);
	useMain_->setChecked(!c || c->useMainQuality);
	slotQuality_ = c && !c->useMainQuality ? c->quality : outputs_.streamSettings();
	if (c) {
		int idx = platform_->findData(QString::fromStdString(c->preset));
		if (idx < 0)
			idx = platform_->findData(QString::fromStdString(c->server).startsWith(QLatin1String("srt://"))
							  ? QStringLiteral("srt")
							  : QStringLiteral("custom"));
		platform_->setCurrentIndex(idx);
		name_->setText(QString::fromStdString(c->name));
		server_->setText(QString::fromStdString(c->server));
		enabled_->setChecked(c->enabled);
		const bool hasKey = outputs_.hasStreamKey(c->id);
		key_->setPlaceholderText(hasKey ? QStringLiteral("저장됨 · 바꿀 때만 입력") : QStringLiteral("방송 플랫폼에서 받은 키"));
		keyHint_->setText(hasKey ? QStringLiteral("스트림 키가 키체인에 저장되어 있습니다.")
					 : QStringLiteral("스트림 키가 없습니다. 플랫폼에서 받은 키를 넣으세요."));
	} else {
		platform_->setCurrentIndex(0);
		name_->clear();
		server_->clear();
		enabled_->setChecked(true);
		key_->setPlaceholderText(QStringLiteral("방송 플랫폼에서 받은 키"));
		keyHint_->setText(QStringLiteral("비어 있는 목적지입니다. 플랫폼을 고르고 스트림 키를 넣으면 %1번 목적지가 됩니다.")
					  .arg(slot + 1));
		platformChanged();
	}
	key_->clear();
	key_->setEchoMode(QLineEdit::Password);
	lastAutoName_ = name_->text();
	loading_ = false;
	dirty_ = false;
	reloadProfiles();
	reloadQuality();
	refreshStatus();
}

void StreamDialog::platformChanged()
{
	const int i = std::max(0, platform_->currentIndex());
	const std::string key = platform_->currentData().toString().toStdString();
	// 이름을 손대지 않았으면 플랫폼 이름으로
	if (name_->text().isEmpty() || name_->text() == lastAutoName_ || isPlatformName(name_->text()))
		name_->setText(QString::fromUtf8(kPlatforms[i].name));
	lastAutoName_ = name_->text();
	const std::string server = Outputs::presetServer(key);
	if (!server.empty()) {
		server_->setText(QString::fromStdString(server));
	} else {
		// 다른 플랫폼 주소가 남아 있으면 비운다
		const QString now = server_->text().trimmed();
		for (const auto &p : kPlatforms)
			if (!Outputs::presetServer(p.key).empty() && now == QString::fromStdString(Outputs::presetServer(p.key)))
				server_->clear();
		server_->setPlaceholderText(key == "srt" ? QStringLiteral("srt://주소:포트?streamid=…")
							 : QStringLiteral("rtmp://…  ·  rtmps://…"));
	}
}

bool StreamDialog::commit(bool quiet)
{
	if (!dirty_)
		return true;
	const Outputs::Channel *existing = slotChannel(slot_);
	Outputs::Channel c;
	if (existing)
		c = *existing;
	c.preset = platform_->currentData().toString().toStdString();
	c.name = name_->text().trimmed().toStdString();
	c.server = server_->text().trimmed().toStdString();
	c.enabled = enabled_->isChecked();
	c.slot = slot_;
	c.useMainQuality = usesMain();
	c.quality = slotQuality_;
	if (c.name.empty())
		c.name = platform_->currentText().toStdString();
	const std::string key = key_->text().trimmed().toStdString();
	const QString server = QString::fromStdString(c.server);
	const bool srt = server.startsWith(QLatin1String("srt://")) || server.startsWith(QLatin1String("rist://"));

	auto fail = [&](const QString &text) {
		if (!quiet)
			QMessageBox::warning(this, windowTitle(), QStringLiteral("%1번 목적지: %2").arg(slot_ + 1).arg(text));
		return false;
	};
	// 새 목적지인데 키도 주소도 안 넣었으면 아무것도 만들지 않는다
	if (!existing && key.empty() && (c.server.empty() || c.server == Outputs::presetServer(c.preset))) {
		dirty_ = false;
		return true;
	}
	if (c.server.empty())
		return fail(QStringLiteral("URL을 입력하세요."));
	if (!server.startsWith(QLatin1String("rtmp://")) && !server.startsWith(QLatin1String("rtmps://")) && !srt)
		return fail(QStringLiteral("URL은 rtmp://, rtmps://, srt:// 중 하나로 시작해야 합니다."));
	if (!existing && key.empty() && !srt)
		return fail(QStringLiteral("스트림 키를 입력하세요."));

	std::string id;
	if (existing) {
		if (!outputs_.updateChannel(c))
			return fail(QStringLiteral("송출 중인 목적지는 바꿀 수 없습니다. 먼저 멈추세요."));
		id = c.id;
	} else {
		c.id.clear();
		id = outputs_.addChannel(c);
		if (id.empty())
			return fail(QStringLiteral("이 목적지 자리를 쓸 수 없습니다."));
	}
	if (!key.empty()) {
		std::string error;
		if (!outputs_.setStreamKey(id, key, error))
			return fail(QStringLiteral("스트림 키를 키체인에 저장하지 못했습니다.\n%1").arg(QString::fromStdString(error)));
	}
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
	    !askConfirm(this, windowTitle(), QStringLiteral("고친 목적지 내용을 저장할 수 없습니다 (URL·스트림 키 확인).\n버리고 닫을까요?"),
			QStringLiteral("버리고 닫기")))
		return;
	QDialog::reject();
}

void StreamDialog::refreshStatus()
{
	const auto &channels = outputs_.channels();
	for (int i = 0; i < Outputs::kMaxChannels; ++i) {
		QPushButton *b = dest_[i];
		QString state = QStringLiteral("empty");
		QString tip = QStringLiteral("%1번: 비어 있음 (눌러서 새 목적지)").arg(i + 1);
		if (const Outputs::Channel *ch = outputs_.channelAt(i)) {
			const Outputs::ChannelStatus st = outputs_.status(ch->id);
			state = st.state == State::Error           ? QStringLiteral("error")
				: st.state == State::Reconnecting  ? QStringLiteral("retry")
				: busy(st.state)                    ? QStringLiteral("live")
								    : QStringLiteral("idle");
			tip = QStringLiteral("%1번: %2 — %3")
				      .arg(i + 1)
				      .arg(QString::fromStdString(ch->name), QString::fromUtf8(Outputs::stateText(st.state)));
		}
		if (b->property("state").toString() != state) {
			b->setProperty("state", state);
			repolish(b);
		}
		b->setToolTip(tip);
		b->setChecked(i == slot_);
	}

	const Outputs::Channel *c = slotChannel(slot_);
	const Outputs::ChannelStatus st = c ? outputs_.status(c->id) : Outputs::ChannelStatus{};
	const bool live = c && busy(st.state);
	startOne_->setText(live ? QStringLiteral("%1번 정지").arg(slot_ + 1) : QStringLiteral("%1번 시작").arg(slot_ + 1));
	startOne_->setProperty("live", live);
	repolish(startOne_);
	QString text;
	if (!c)
		text = QStringLiteral("%1번: 새 목적지").arg(slot_ + 1);
	else if (st.state == State::Error)
		text = QStringLiteral("%1번: 오류 — %2").arg(slot_ + 1).arg(QString::fromStdString(st.error));
	else if (st.state == State::Reconnecting)
		text = QStringLiteral("%1번: 재접속 중 (%2초 뒤)").arg(slot_ + 1).arg(st.retrySeconds);
	else
		text = QStringLiteral("%1번: %2").arg(slot_ + 1).arg(QString::fromUtf8(Outputs::stateText(st.state)));
	slotState_->setText(slotState_->fontMetrics().elidedText(text, Qt::ElideRight, 380));
	slotState_->setToolTip(text);

	// 송출 중인 목적지는 고칠 수 없다. 품질·프로필은 하나라도 송출 중이면 잠근다
	for (QWidget *w : std::initializer_list<QWidget *>{platform_, name_, server_, key_, enabled_, clear_, useMain_})
		w->setEnabled(!live);
	// 품질: 1번 품질이면 그것을 쓰는 목적지가 송출 중일 때, 따로 정한 품질이면 이 목적지가 송출 중일 때 잠근다
	const bool qualityLocked = usesMain() ? outputs_.mainQualityInUse() : live;
	quality_->setEnabled(!qualityLocked);
	qualityGear_->setEnabled(!qualityLocked);
	const bool any = outputs_.isStreaming();
	for (QWidget *w : std::initializer_list<QWidget *>{profile_, profileAdd_, profileRemove_})
		w->setEnabled(!any);
	profileRemove_->setEnabled(!any && outputs_.profileNames().size() > 1);
	stopAll_->setEnabled(any);
	startAll_->setEnabled(!channels.empty() || dirty_);
}

// ================================================================ 품질 창

QualityDialog::QualityDialog(core::Outputs &outputs, QWidget *parent) : QDialog(parent), outputs_(outputs)
{
	setWindowTitle(QStringLiteral("송출 품질"));
	setMinimumWidth(560);
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(18, 14, 18, 12);
	root->setSpacing(10);

	auto *top = new QFormLayout();
	top->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	preset_ = new QComboBox(this);
	for (const Outputs::QualityPreset &p : Outputs::qualityPresets())
		preset_->addItem(QString::fromUtf8(p.label), QString::fromLatin1(p.key));
	preset_->addItem(QStringLiteral("사용자 지정"), QStringLiteral("custom"));
	top->addRow(QStringLiteral("프리셋"), preset_);
	root->addLayout(top);

	auto *g = new QGridLayout();
	g->setHorizontalSpacing(12);
	g->setVerticalSpacing(8);
	g->setColumnStretch(1, 1);
	g->setColumnStretch(3, 1);
	auto label = [this](const QString &t) {
		auto *l = new QLabel(t, this);
		l->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
		return l;
	};
	video_ = new QSpinBox(this);
	video_->setRange(300, 51000);
	video_->setSingleStep(500);
	video_->setSuffix(QStringLiteral(" kbps"));
	g->addWidget(label(QStringLiteral("영상 비트레이트")), 0, 0);
	g->addWidget(video_, 0, 1);
	audio_ = new QComboBox(this);
	for (int b : {96, 128, 160, 192, 256, 320})
		audio_->addItem(QStringLiteral("%1 kbps").arg(b), b);
	g->addWidget(label(QStringLiteral("오디오 비트레이트")), 0, 2);
	g->addWidget(audio_, 0, 3);

	size_ = new QComboBox(this);
	obs_video_info ovi = {};
	obs_get_video_info(&ovi);
	size_->addItem(QStringLiteral("출력 그대로 (%1×%2)").arg(ovi.output_width).arg(ovi.output_height), QSize(0, 0));
	for (const QSize &s : {QSize(1920, 1080), QSize(1280, 720), QSize(852, 480), QSize(640, 360)})
		size_->addItem(QStringLiteral("%1×%2").arg(s.width()).arg(s.height()), s);
	g->addWidget(label(QStringLiteral("인코딩 크기")), 1, 0);
	g->addWidget(size_, 1, 1);
	codec_ = new QComboBox(this);
	for (const std::string &c : Outputs::availableCodecs())
		codec_->addItem(QString::fromStdString(Outputs::codecLabel(c)), QString::fromStdString(c));
	codec_->setToolTip(QStringLiteral("이 컴퓨터에서 하드웨어로 쓸 수 있는 코덱만 나옵니다.\n"
					  "HEVC·AV1은 YouTube처럼 받아 주는 곳에서만 쓰세요 (치지직·SOOP·Twitch는 H.264)"));
	g->addWidget(label(QStringLiteral("코덱")), 1, 2);
	g->addWidget(codec_, 1, 3);

	keyframe_ = new QSpinBox(this);
	keyframe_->setRange(1, 10);
	keyframe_->setSuffix(QStringLiteral(" 초"));
	keyframe_->setToolTip(QStringLiteral("키프레임 간격. 대부분의 플랫폼은 2초를 권장합니다 (치지직은 1초)"));
	g->addWidget(label(QStringLiteral("키프레임")), 2, 0);
	g->addWidget(keyframe_, 2, 1);
	profile_ = new QComboBox(this);
	g->addWidget(label(QStringLiteral("프로필")), 2, 2);
	g->addWidget(profile_, 2, 3);
	cbr_ = new QCheckBox(QStringLiteral("고정 비트레이트 (CBR) — 방송 플랫폼 권장"), this);
	g->addWidget(cbr_, 3, 1, 1, 3);
	root->addLayout(g);

	root->addWidget(help(QStringLiteral("모든 목적지가 이 품질로 나갑니다. 송출 중에는 바꿀 수 없습니다.\n"
					    "인코딩 크기를 줄이면 GPU에서 줄여 보냅니다 (화면 출력·녹화 크기는 그대로)."),
			     this));
	auto *buttons = new QDialogButtonBox(this);
	buttons->addButton(QStringLiteral("취소"), QDialogButtonBox::RejectRole);
	QPushButton *ok = buttons->addButton(QStringLiteral("확인"), QDialogButtonBox::AcceptRole);
	ok->setDefault(true);
	connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	root->addWidget(buttons);

	// 값 채우기
	loading_ = true;
	const Outputs::StreamSettings &s = outputs_.streamSettings();
	video_->setValue(s.videoBitrate);
	audio_->setCurrentIndex(std::max(0, audio_->findData(s.audioBitrate)));
	int si = size_->findData(QSize(s.width, s.height));
	if (si < 0) {
		size_->addItem(QStringLiteral("%1×%2").arg(s.width).arg(s.height), QSize(s.width, s.height));
		si = size_->count() - 1;
	}
	size_->setCurrentIndex(si);
	codec_->setCurrentIndex(std::max(0, codec_->findData(QString::fromStdString(s.codec))));
	keyframe_->setValue(s.keyframeSec);
	updateProfiles();
	profile_->setCurrentIndex(std::max(0, profile_->findData(QString::fromStdString(s.profile))));
	cbr_->setChecked(s.cbr);
	preset_->setCurrentIndex(std::max(0, preset_->findData(QString::fromStdString(s.preset))));
	loading_ = false;

	connect(preset_, &QComboBox::activated, this, &QualityDialog::applyPreset);
	connect(video_, &QSpinBox::valueChanged, this, &QualityDialog::markCustom);
	connect(size_, &QComboBox::activated, this, &QualityDialog::markCustom);
	connect(codec_, &QComboBox::activated, this, [this]() {
		updateProfiles();
		markCustom();
	});
	connect(keyframe_, &QSpinBox::valueChanged, this, &QualityDialog::markCustom);
	connect(cbr_, &QCheckBox::toggled, this, &QualityDialog::markCustom);
}

void QualityDialog::updateProfiles()
{
	const QString keep = profile_->currentData().toString();
	const QSignalBlocker b(profile_);
	profile_->clear();
	if (codec_->currentData().toString() == QLatin1String("h264")) {
		profile_->addItem(QStringLiteral("High (권장)"), QStringLiteral("high"));
		profile_->addItem(QStringLiteral("Main"), QStringLiteral("main"));
		profile_->addItem(QStringLiteral("Baseline (오래된 기기)"), QStringLiteral("baseline"));
	} else {
		profile_->addItem(QStringLiteral("Main"), QStringLiteral("main"));
	}
	profile_->setCurrentIndex(std::max(0, profile_->findData(keep)));
}

void QualityDialog::applyPreset()
{
	const QString key = preset_->currentData().toString();
	for (const Outputs::QualityPreset &p : Outputs::qualityPresets()) {
		if (key != QLatin1String(p.key))
			continue;
		loading_ = true;
		video_->setValue(p.videoBitrate);
		size_->setCurrentIndex(std::max(0, size_->findData(QSize(p.width, p.height))));
		codec_->setCurrentIndex(0);
		updateProfiles();
		keyframe_->setValue(2);
		cbr_->setChecked(true);
		loading_ = false;
	}
}

void QualityDialog::markCustom()
{
	if (loading_)
		return;
	preset_->setCurrentIndex(preset_->findData(QStringLiteral("custom")));
}

void QualityDialog::accept()
{
	Outputs::StreamSettings s = outputs_.streamSettings();
	s.preset = preset_->currentData().toString().toStdString();
	s.videoBitrate = video_->value();
	s.audioBitrate = audio_->currentData().toInt();
	const QSize size = size_->currentData().toSize();
	s.width = size.width();
	s.height = size.height();
	s.codec = codec_->currentData().toString().toStdString();
	s.keyframeSec = keyframe_->value();
	s.profile = profile_->currentData().toString().toStdString();
	s.cbr = cbr_->isChecked();
	if (!outputs_.setStreamSettings(s)) {
		QMessageBox::warning(this, windowTitle(), QStringLiteral("송출 중에는 바꿀 수 없습니다. 모든 목적지를 멈춘 뒤 바꾸세요."));
		return;
	}
	QDialog::accept();
}

// ================================================================ 상태 창

StreamStatusDialog::StreamStatusDialog(core::Outputs &outputs, QWidget *parent) : QDialog(parent), outputs_(outputs)
{
	setAttribute(Qt::WA_DeleteOnClose);
	setWindowTitle(QStringLiteral("송출 상태"));
	resize(760, 280);
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(14, 12, 14, 12);
	table_ = new QTableWidget(0, 7, this);
	table_->setObjectName(QStringLiteral("StreamStatus"));
	table_->setHorizontalHeaderLabels({QStringLiteral("#"), QStringLiteral("목적지"), QStringLiteral("상태"),
					   QStringLiteral("송출 시간"), QStringLiteral("비트레이트"),
					   QStringLiteral("버린 프레임"), QStringLiteral("재접속")});
	table_->verticalHeader()->hide();
	table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
	table_->setSelectionMode(QAbstractItemView::NoSelection);
	table_->setFocusPolicy(Qt::NoFocus);
	table_->setShowGrid(false);
	table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
	table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
	table_->setColumnWidth(0, 34);
	table_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
	root->addWidget(table_, 1);
	summary_ = help(QString(), this);
	root->addWidget(summary_);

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
	table_->setRowCount(int(stats.size()));
	for (size_t i = 0; i < stats.size(); ++i) {
		const Outputs::ChannelStats &cs = stats[i];
		const Outputs::ChannelStatus st = outputs_.status(cs.id);
		Sample &smp = samples_[cs.id];
		if (cs.totalBytes < smp.bytes || !busy(cs.state)) {
			smp = Sample{};
		} else if (smp.ns > 0 && now > smp.ns) {
			smp.kbps = double(cs.totalBytes - smp.bytes) * 8.0 / 1000.0 / (double(now - smp.ns) / 1e9);
		}
		smp.bytes = cs.totalBytes;
		smp.ns = now;

		QString state = QString::fromUtf8(Outputs::stateText(cs.state));
		QColor dot(0x80, 0x80, 0x80);
		if (cs.state == State::Live) {
			dot = QColor(0xe5, 0x39, 0x35);
		} else if (cs.state == State::Reconnecting) {
			state += QStringLiteral(" (%1초 뒤)").arg(st.retrySeconds);
			dot = QColor(0xf5, 0x9e, 0x0b);
		} else if (cs.state == State::Error) {
			dot = QColor(0xa3, 0x33, 0x33);
		} else if (cs.state == State::Starting) {
			dot = QColor(0xf5, 0x9e, 0x0b);
		}
		const bool live = cs.state == State::Live || cs.state == State::Reconnecting;
		const double dropPct = cs.totalFrames > 0 ? 100.0 * double(cs.droppedFrames) / double(cs.totalFrames) : 0.0;
		const QString cells[7] = {
			QString::number(i + 1),
			QString::fromStdString(cs.name),
			QStringLiteral("●  ") + state,
			live && st.startedNs > 0 ? durationText(now - st.startedNs) : QStringLiteral("—"),
			cs.state == State::Live && smp.kbps > 0 ? QStringLiteral("%1 Mbps").arg(smp.kbps / 1000.0, 0, 'f', 2)
								: QStringLiteral("—"),
			live ? QStringLiteral("%1 (%2%)").arg(cs.droppedFrames).arg(dropPct, 0, 'f', 1) : QStringLiteral("—"),
			QStringLiteral("%1회").arg(st.reconnects),
		};
		for (int c = 0; c < 7; ++c) {
			QTableWidgetItem *item = table_->item(int(i), c);
			if (!item) {
				item = new QTableWidgetItem();
				table_->setItem(int(i), c, item);
			}
			item->setText(cells[c]);
			if (c == 2) {
				item->setForeground(dot);
				item->setToolTip(QString::fromStdString(st.error));
			}
		}
	}
	const Outputs::StreamSettings &q = outputs_.streamSettings();
	summary_->setText(stats.empty() ? QStringLiteral("목적지가 없습니다. 송출 설정에서 추가하세요.")
					: QStringLiteral("품질: %1  ·  인코더: %2")
						  .arg(QString::fromStdString(Outputs::qualitySummary(q)),
						       QString::fromStdString(outputs_.videoEncoderName())));
}

} // namespace goyo::ui
