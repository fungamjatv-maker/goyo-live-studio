// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/OutputDialogs.h"

#include "core/ExternalOutputs.h"
#include "core/Outputs.h"
#include "core/Studio.h"
#include "ui/ProjectorWindow.h"
#include "ui/Theme.h"

#include <QAction>

#include <algorithm>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QUrl>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QScreen>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QScrollArea>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

namespace goyo::ui {

namespace {

QDialogButtonBox *okCancel(QDialog *dialog)
{
	auto *buttons = new QDialogButtonBox(dialog);
	buttons->addButton(QStringLiteral("취소"), QDialogButtonBox::RejectRole);
	QPushButton *ok = buttons->addButton(QStringLiteral("확인"), QDialogButtonBox::AcceptRole);
	ok->setDefault(true);
	QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
	QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
	return buttons;
}

QLabel *helpLabel(const QString &text, QWidget *parent)
{
	auto *l = new QLabel(text, parent);
	l->setObjectName(QStringLiteral("DialogHelp"));
	l->setWordWrap(true);
	return l;
}

const struct {
	const char *key;
	const char *label;
	const char *name;
} kPresets[] = {
	{"youtube", "YouTube", "YouTube"},
	{"chzzk", "치지직 (CHZZK)", "CHZZK"},
	{"custom", "사용자 지정 (RTMP · SRT)", "사용자 지정"},
};

} // namespace

bool askConfirm(QWidget *parent, const QString &title, const QString &text, const QString &yesText)
{
	QMessageBox box(QMessageBox::Question, title, text, QMessageBox::NoButton, parent);
	QPushButton *yes = box.addButton(yesText, QMessageBox::AcceptRole);
	QPushButton *no = box.addButton(QStringLiteral("취소"), QMessageBox::RejectRole);
	box.setDefaultButton(no);
	box.exec();
	return box.clickedButton() == yes;
}

// ---------------------------------------------------------------- 채널

ChannelDialog::ChannelDialog(core::Outputs &outputs, const std::string &channelId, QWidget *parent)
	: QDialog(parent), outputs_(outputs), id_(channelId)
{
	const core::Outputs::Channel *existing = outputs_.channel(id_);
	if (!existing)
		id_.clear();
	setWindowTitle(existing ? QStringLiteral("송출 채널 설정") : QStringLiteral("송출 채널 추가"));
	setMinimumWidth(460);

	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(16, 14, 16, 12);
	root->setSpacing(10);

	auto *form = new QFormLayout();
	form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	form->setHorizontalSpacing(12);
	form->setVerticalSpacing(8);
	preset_ = new QComboBox(this);
	for (const auto &p : kPresets)
		preset_->addItem(QString::fromUtf8(p.label), QString::fromLatin1(p.key));
	form->addRow(QStringLiteral("플랫폼"), preset_);

	name_ = new QLineEdit(this);
	name_->setMaxLength(32);
	form->addRow(QStringLiteral("이름"), name_);

	server_ = new QLineEdit(this);
	server_->setPlaceholderText(QStringLiteral("rtmp://…  ·  rtmps://…  ·  srt://…"));
	form->addRow(QStringLiteral("서버 주소"), server_);

	key_ = new QLineEdit(this);
	key_->setEchoMode(QLineEdit::Password);
	// 입력 중인 값만 잠깐 볼 수 있다 (저장된 키는 화면에 불러오지 않음)
	QAction *reveal = key_->addAction(theme::icon(QStringLiteral("search"), theme::kTextDim), QLineEdit::TrailingPosition);
	reveal->setToolTip(QStringLiteral("입력한 키 보기"));
	connect(reveal, &QAction::triggered, this, [this]() {
		key_->setEchoMode(key_->echoMode() == QLineEdit::Password ? QLineEdit::Normal : QLineEdit::Password);
	});
	form->addRow(QStringLiteral("스트림 키"), key_);
	root->addLayout(form);

	keyHint_ = helpLabel(QString(), this);
	root->addWidget(keyHint_);

	enabled_ = new QCheckBox(QStringLiteral("‘방송 송출’ 버튼을 누르면 이 채널도 함께 시작"), this);
	root->addWidget(enabled_);
	root->addWidget(okCancel(this));

	const bool hasKey = existing && outputs_.hasStreamKey(id_);
	keyHint_->setText(hasKey ? QStringLiteral("스트림 키가 키체인에 저장되어 있습니다. 바꿀 때만 새 키를 입력하세요.")
				 : QStringLiteral("스트림 키는 프로젝트 파일이 아니라 운영체제 키체인(자격 증명 관리자)에 저장됩니다."));
	key_->setPlaceholderText(hasKey ? QStringLiteral("저장됨 · 바꿀 때만 입력") : QStringLiteral("방송 플랫폼에서 받은 키"));

	if (existing) {
		const int idx = preset_->findData(QString::fromStdString(existing->preset));
		preset_->setCurrentIndex(idx >= 0 ? idx : 2);
		name_->setText(QString::fromStdString(existing->name));
		server_->setText(QString::fromStdString(existing->server));
		enabled_->setChecked(existing->enabled);
	} else {
		preset_->setCurrentIndex(0);
		enabled_->setChecked(true);
	}
	lastPresetName_ = name_->text();
	connect(preset_, &QComboBox::currentIndexChanged, this, &ChannelDialog::presetChanged);
	// 주소를 직접 고치면 사용자 지정으로 (YouTube 백업 서버 같은 다른 주소도 쓸 수 있게)
	connect(server_, &QLineEdit::textChanged, this, [this](const QString &text) {
		const std::string preset = preset_->currentData().toString().toStdString();
		if (preset != "custom" && core::Outputs::presetServer(preset) != text.trimmed().toStdString()) {
			const QSignalBlocker block(preset_);
			preset_->setCurrentIndex(preset_->findData(QStringLiteral("custom")));
		}
	});
	if (!existing)
		presetChanged();
}

void ChannelDialog::presetChanged()
{
	const int i = std::max(0, preset_->currentIndex());
	const std::string key = preset_->currentData().toString().toStdString();
	// 이름을 손대지 않았으면 플랫폼 이름으로 바꾼다
	if (name_->text().isEmpty() || name_->text() == lastPresetName_ ||
	    std::any_of(std::begin(kPresets), std::end(kPresets),
			[&](const auto &p) { return name_->text() == QString::fromUtf8(p.name); }))
		name_->setText(QString::fromUtf8(kPresets[i].name));
	lastPresetName_ = name_->text();
	const std::string server = core::Outputs::presetServer(key);
	if (!server.empty())
		server_->setText(QString::fromStdString(server));
	else if (core::Outputs::presetServer("youtube") == server_->text().toStdString() ||
		 core::Outputs::presetServer("chzzk") == server_->text().toStdString())
		server_->clear();
}

void ChannelDialog::accept()
{
	core::Outputs::Channel c;
	c.id = id_;
	c.preset = preset_->currentData().toString().toStdString();
	c.name = name_->text().trimmed().toStdString();
	c.server = server_->text().trimmed().toStdString();
	c.enabled = enabled_->isChecked();
	if (c.name.empty())
		c.name = preset_->currentText().toStdString();
	if (c.server.empty()) {
		QMessageBox::warning(this, windowTitle(), QStringLiteral("서버 주소를 입력하세요."));
		return;
	}
	const QString server = QString::fromStdString(c.server);
	if (!server.startsWith(QLatin1String("rtmp://")) && !server.startsWith(QLatin1String("rtmps://")) &&
	    !server.startsWith(QLatin1String("srt://")) && !server.startsWith(QLatin1String("rist://"))) {
		QMessageBox::warning(this, windowTitle(),
				     QStringLiteral("서버 주소는 rtmp://, rtmps://, srt:// 중 하나로 시작해야 합니다."));
		return;
	}
	const std::string key = key_->text().trimmed().toStdString();
	const bool isNew = id_.empty();
	if (isNew && key.empty() && !server.startsWith(QLatin1String("srt://"))) {
		QMessageBox::warning(this, windowTitle(), QStringLiteral("스트림 키를 입력하세요."));
		return;
	}

	if (isNew) {
		id_ = outputs_.addChannel(c);
	} else if (!outputs_.updateChannel(c)) {
		QMessageBox::warning(this, windowTitle(), QStringLiteral("송출 중인 채널은 바꿀 수 없습니다. 먼저 멈추세요."));
		return;
	}
	if (!key.empty()) {
		std::string error;
		if (!outputs_.setStreamKey(id_, key, error)) {
			QMessageBox::warning(this, windowTitle(),
					     QStringLiteral("스트림 키를 키체인에 저장하지 못했습니다.\n%1")
						     .arg(QString::fromStdString(error)));
			return;
		}
	}
	key_->clear();
	QDialog::accept();
}

// ---------------------------------------------------------------- 송출 설정

StreamSettingsDialog::StreamSettingsDialog(core::Outputs &outputs, QWidget *parent) : QDialog(parent), outputs_(outputs)
{
	setWindowTitle(QStringLiteral("송출 설정"));
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(16, 14, 16, 12);
	root->setSpacing(10);
	root->addWidget(helpLabel(QStringLiteral("모든 송출 채널이 인코더 한 벌을 함께 씁니다 (같은 화질·비트레이트).\n"
						 "영상 인코더: %1 · 출력 %2")
					  .arg(QString::fromStdString(outputs_.videoEncoderName()),
					       QString::fromStdString(core::Outputs::videoSummary())),
				  this));
	auto *form = new QFormLayout();
	form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	video_ = new QSpinBox(this);
	video_->setRange(500, 51000);
	video_->setSingleStep(500);
	video_->setSuffix(QStringLiteral(" kbps"));
	video_->setGroupSeparatorShown(true);
	video_->setValue(outputs_.streamSettings().videoBitrate);
	form->addRow(QStringLiteral("영상 비트레이트"), video_);
	audio_ = new QComboBox(this);
	for (int b : {96, 128, 160, 192, 256, 320})
		audio_->addItem(QStringLiteral("%1 kbps").arg(b), b);
	audio_->setCurrentIndex(std::max(0, audio_->findData(outputs_.streamSettings().audioBitrate)));
	form->addRow(QStringLiteral("오디오 비트레이트"), audio_);
	root->addLayout(form);
	root->addWidget(okCancel(this));
}

void StreamSettingsDialog::accept()
{
	core::Outputs::StreamSettings s;
	s.videoBitrate = video_->value();
	s.audioBitrate = audio_->currentData().toInt();
	if (!outputs_.setStreamSettings(s)) {
		QMessageBox::warning(this, windowTitle(), QStringLiteral("송출 중에는 바꿀 수 없습니다. 모든 채널을 멈춘 뒤 바꾸세요."));
		return;
	}
	QDialog::accept();
}

// ---------------------------------------------------------------- 녹화 설정

RecordSettingsDialog::RecordSettingsDialog(core::Outputs &outputs, QWidget *parent) : QDialog(parent), outputs_(outputs)
{
	setWindowTitle(QStringLiteral("녹화 설정"));
	setMinimumWidth(480);
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(16, 14, 16, 12);
	root->setSpacing(10);
	root->addWidget(helpLabel(QStringLiteral("프로그램 화면과 MASTER 버스 소리를 녹화합니다. 영상 인코더: %1")
					  .arg(QString::fromStdString(outputs_.videoEncoderName())),
				  this));
	auto *form = new QFormLayout();
	form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	auto *folderRow = new QHBoxLayout();
	folder_ = new QLineEdit(QString::fromStdString(outputs_.recordFolder()), this);
	auto *browse = new QPushButton(QStringLiteral("찾아보기…"), this);
	connect(browse, &QPushButton::clicked, this, [this]() {
		const QString dir = QFileDialog::getExistingDirectory(this, QStringLiteral("녹화 폴더"), folder_->text());
		if (!dir.isEmpty())
			folder_->setText(QDir::toNativeSeparators(dir));
	});
	folderRow->addWidget(folder_, 1);
	folderRow->addWidget(browse);
	form->addRow(QStringLiteral("폴더"), folderRow);
	format_ = new QComboBox(this);
	format_->addItem(QStringLiteral("MP4 (하이브리드 · 갑자기 꺼져도 복구 가능)"), QStringLiteral("mp4"));
	format_->addItem(QStringLiteral("MKV"), QStringLiteral("mkv"));
	format_->setCurrentIndex(outputs_.recordSettings().format == "mkv" ? 1 : 0);
	form->addRow(QStringLiteral("형식"), format_);
	quality_ = new QComboBox(this);
	quality_->addItem(QStringLiteral("높은 품질 (보통 파일 크기)"), 50);
	quality_->addItem(QStringLiteral("매우 높은 품질 (큰 파일)"), 70);
	quality_->setCurrentIndex(outputs_.recordSettings().quality >= 70 ? 1 : 0);
	form->addRow(QStringLiteral("품질"), quality_);
	root->addLayout(form);
	root->addWidget(okCancel(this));
}

void RecordSettingsDialog::accept()
{
	core::Outputs::RecordSettings s;
	const QString folder = folder_->text().trimmed();
	// 기본 폴더 그대로면 빈 값으로 저장 (다른 컴퓨터에서 열어도 그 컴퓨터의 동영상 폴더)
	const bool keepDefault = outputs_.recordSettings().folder.empty() &&
				 folder == QString::fromStdString(outputs_.recordFolder());
	s.folder = keepDefault ? std::string() : folder.toStdString();
	s.format = format_->currentData().toString().toStdString();
	s.quality = quality_->currentData().toInt();
	if (!outputs_.setRecordSettings(s)) {
		QMessageBox::warning(this, windowTitle(), QStringLiteral("녹화 중에는 바꿀 수 없습니다."));
		return;
	}
	QDialog::accept();
}

// ---- 개별 녹화(ISO) 설정 (D-048) ----
IsoDialog::IsoDialog(core::Studio &studio, QWidget *parent) : QDialog(parent), studio_(studio)
{
	setWindowTitle(QStringLiteral("개별 녹화 설정"));
	setMinimumWidth(500);
	core::Outputs &out = studio_.outputs();
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(16, 14, 16, 12);
	root->setSpacing(10);
	const QString format = out.recordSettings().format == "mkv" ? QStringLiteral("MKV") : QStringLiteral("MP4");
	root->addWidget(helpLabel(QStringLiteral("고른 입력마다 영상을 파일 하나씩 따로 녹화합니다. 전환·오버레이 없이 입력 그대로이고, "
						 "소리는 MASTER 버스입니다 (편집할 때 맞추기 쉽게 모든 파일이 같은 소리).\n"
						 "폴더·형식·품질은 녹화 설정을 따릅니다: %1 · %2")
					  .arg(QDir::toNativeSeparators(QString::fromStdString(out.recordFolder())), format),
				  this));

	// 영상이 있는 입력마다 체크 상자 (입력이 많으면 스크롤)
	auto *scroll = new QScrollArea(this);
	scroll->setObjectName(QStringLiteral("IsoScroll"));
	scroll->setWidgetResizable(true);
	scroll->setMinimumHeight(200);
	auto *box = new QWidget(scroll);
	box->setObjectName(QStringLiteral("IsoInputs"));
	auto *boxLayout = new QVBoxLayout(box);
	boxLayout->setContentsMargins(10, 8, 10, 8);
	boxLayout->setSpacing(6);
	for (const auto &in : studio_.inputs()) {
		if (!in->hasVideo())
			continue;
		auto *check = new QCheckBox(
			QStringLiteral("%1   %2").arg(in->number()).arg(QString::fromStdString(in->name())), box);
		check->setChecked(in->isIso());
		boxLayout->addWidget(check);
		boxes_.push_back({in->number(), check});
	}
	if (boxes_.empty())
		boxLayout->addWidget(helpLabel(QStringLiteral("영상이 있는 입력이 없습니다"), box));
	boxLayout->addStretch(1);
	scroll->setWidget(box);
	root->addWidget(scroll, 1);

	auto *row = new QHBoxLayout();
	auto *all = new QPushButton(QStringLiteral("모두 고르기"), this);
	auto *none = new QPushButton(QStringLiteral("모두 빼기"), this);
	auto *settings = new QPushButton(QStringLiteral("녹화 설정…"), this);
	auto *folder = new QPushButton(QStringLiteral("녹화 폴더 열기"), this);
	auto setAll = [this](bool on) {
		for (auto &b : boxes_)
			b.second->setChecked(on);
	};
	connect(all, &QPushButton::clicked, this, [setAll]() { setAll(true); });
	connect(none, &QPushButton::clicked, this, [setAll]() { setAll(false); });
	connect(settings, &QPushButton::clicked, this, &IsoDialog::recordSettingsRequested);
	connect(folder, &QPushButton::clicked, this, [&out]() {
		const QString dir = QString::fromStdString(out.recordFolder());
		QDir().mkpath(dir);
		QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
	});
	row->addWidget(all);
	row->addWidget(none);
	row->addStretch(1);
	row->addWidget(settings);
	row->addWidget(folder);
	root->addLayout(row);

	// 지금(또는 마지막) 개별 녹화 파일
	const auto status = out.isoStatus();
	if (!status.empty()) {
		QStringList lines;
		for (const auto &st : status) {
			const QString file = QFileInfo(QString::fromStdString(st.path)).fileName();
			lines << (st.state == core::Outputs::State::Error
					  ? QStringLiteral("%1 %2: 오류 — %3")
						    .arg(st.number)
						    .arg(QString::fromStdString(st.name), QString::fromStdString(st.error))
					  : QStringLiteral("%1 — %2").arg(file, QString::fromUtf8(core::Outputs::stateText(st.state))));
		}
		auto *files = helpLabel((out.isIsoRecording() ? QStringLiteral("녹화 중 (고른 입력은 다음 시작부터 바뀝니다):\n")
							      : QStringLiteral("마지막 개별 녹화:\n")) +
						lines.join(QLatin1Char('\n')),
					this);
		files->setTextInteractionFlags(Qt::TextSelectableByMouse);
		root->addWidget(files);
	}
	root->addWidget(okCancel(this));
}

void IsoDialog::accept()
{
	for (const auto &b : boxes_)
		for (const auto &in : studio_.inputs())
			if (in->number() == b.first)
				studio_.setIso(in.get(), b.second->isChecked());
	QDialog::accept();
}

// ---- 외부 출력 설정 ----
ExternalOutputDialog::ExternalOutputDialog(core::ExternalOutputs &external, QWidget *parent)
	: QDialog(parent), external_(external)
{
	setWindowTitle(QStringLiteral("외부 출력 설정"));
	setMinimumWidth(500);
	const core::ExternalOutputs::Settings &s = external_.settings();
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(16, 14, 16, 12);
	root->setSpacing(10);
	root->addWidget(helpLabel(QStringLiteral("하단 툴바의 외부 출력 버튼을 누르면 아래에서 켠 출력이 함께 켜집니다. "
						 "출력되는 화면은 PROGRAM(오버레이 포함)입니다."),
				  this));

	// 전체화면 출력
	auto *fsBox = new QGroupBox(QStringLiteral("전체화면 출력 (모니터·프로젝터·HDMI)"), this);
	auto *fsForm = new QFormLayout(fsBox);
	fsForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	fullscreen_ = new QCheckBox(QStringLiteral("사용"), fsBox);
	fullscreen_->setChecked(s.fullscreenEnabled);
	fsForm->addRow(fullscreen_);
	screen_ = new QComboBox(fsBox);
	screen_->addItem(QStringLiteral("자동 (주 화면이 아닌 첫 화면, 없으면 창)"), QString());
	for (QScreen *sc : QGuiApplication::screens())
		screen_->addItem(ProjectorWindow::screenLabel(sc), sc->name());
	const int found = screen_->findData(QString::fromStdString(s.screenName));
	if (found >= 0) {
		screen_->setCurrentIndex(found);
	} else if (!s.screenName.empty()) {
		// 저장된 화면이 지금 연결돼 있지 않음: 이름을 남겨 둔다
		screen_->addItem(QStringLiteral("%1 (연결 안 됨)").arg(QString::fromStdString(s.screenName)),
				 QString::fromStdString(s.screenName));
		screen_->setCurrentIndex(screen_->count() - 1);
	}
	fsForm->addRow(QStringLiteral("화면"), screen_);
	root->addWidget(fsBox);

	// DeckLink
	auto *dlBox = new QGroupBox(QStringLiteral("Blackmagic DeckLink (SDI·HDMI 카드)"), this);
	auto *dlForm = new QFormLayout(dlBox);
	dlForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	deckLink_ = new QCheckBox(QStringLiteral("사용"), dlBox);
	deckLink_->setChecked(s.deckLinkEnabled);
	dlForm->addRow(deckLink_);
	device_ = new QComboBox(dlBox);
	mode_ = new QComboBox(dlBox);
	keyer_ = new QComboBox(dlBox);
	dlForm->addRow(QStringLiteral("장치"), device_);
	dlForm->addRow(QStringLiteral("모드"), mode_);
	dlForm->addRow(QStringLiteral("키어"), keyer_);
	const bool available = core::ExternalOutputs::deckLinkAvailable();
	if (available)
		devices_ = core::ExternalOutputs::deckLinkDevices();
	for (const auto &d : devices_)
		device_->addItem(QString::fromStdString(d.name), QString::fromStdString(d.hash));
	if (!s.deviceHash.empty() && device_->findData(QString::fromStdString(s.deviceHash)) < 0)
		device_->addItem(QStringLiteral("%1 (연결 안 됨)").arg(QString::fromStdString(s.deviceName)),
				 QString::fromStdString(s.deviceHash));
	device_->setCurrentIndex(std::max(0, device_->findData(QString::fromStdString(s.deviceHash))));
	connect(device_, &QComboBox::currentIndexChanged, this, &ExternalOutputDialog::fillModes);
	fillModes();
	if (!available) {
		dlForm->addRow(helpLabel(QStringLiteral("Blackmagic Desktop Video 드라이버가 설치되어 있지 않아 쓸 수 없습니다."),
					 dlBox));
	} else if (devices_.empty()) {
		dlForm->addRow(helpLabel(QStringLiteral("연결된 DeckLink 장치가 없습니다."), dlBox));
	} else {
		dlForm->addRow(helpLabel(QStringLiteral("모드 목록에는 지금 프로젝트와 같은 프레임레이트만 나옵니다."), dlBox));
	}
	if (external_.deckLinkActive()) {
		dlForm->addRow(helpLabel(QStringLiteral("DeckLink 출력 중에는 바꿀 수 없습니다."), dlBox));
		dlBox->setEnabled(false);
	} else if (!available || device_->count() == 0) {
		deckLink_->setEnabled(s.deckLinkEnabled); // 켜져 있던 값은 끌 수 있게
		device_->setEnabled(false);
		mode_->setEnabled(false);
		keyer_->setEnabled(false);
	}
	root->addWidget(dlBox);

	// NDI
	auto *ndiBox = new QGroupBox(QStringLiteral("NDI (같은 네트워크의 컴퓨터·장비로 보내기)"), this);
	auto *ndiForm = new QFormLayout(ndiBox);
	ndiForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	ndi_ = new QCheckBox(QStringLiteral("사용"), ndiBox);
	ndi_->setChecked(s.ndiEnabled);
	ndiForm->addRow(ndi_);
	ndiName_ = new QLineEdit(QString::fromStdString(s.ndiName), ndiBox);
	ndiName_->setPlaceholderText(QStringLiteral("GOYO LIVE STUDIO"));
	ndiForm->addRow(QStringLiteral("이름"), ndiName_);
	std::string ndiError;
	if (core::ExternalOutputs::ndiAvailable(&ndiError)) {
		ndiForm->addRow(helpLabel(QStringLiteral("받는 쪽에는 \"컴퓨터 이름 (%1)\"으로 보입니다.")
						  .arg(ndiName_->text().isEmpty() ? ndiName_->placeholderText() : ndiName_->text()),
					  ndiBox));
	} else {
		ndiForm->addRow(helpLabel(QStringLiteral("NDI 런타임이 없어 쓸 수 없습니다. ndi.video에서 NDI Tools(또는 NDI 런타임)를 "
							 "설치한 뒤 앱을 다시 실행하세요."),
					  ndiBox));
		ndi_->setEnabled(s.ndiEnabled);
		ndiName_->setEnabled(false);
	}
	if (external_.ndiActive()) {
		ndiForm->addRow(helpLabel(QStringLiteral("NDI 출력 중에는 바꿀 수 없습니다."), ndiBox));
		ndiBox->setEnabled(false);
	}
	// NDI SDK 라이선스: 제품에 NDI를 쓸 때 상표 고지를 넣는다
	ndiForm->addRow(helpLabel(QStringLiteral("NDI® is a registered trademark of Vizrt NDI AB. https://ndi.video"), ndiBox));
	root->addWidget(ndiBox);

	root->addWidget(okCancel(this));
}

void ExternalOutputDialog::fillModes()
{
	const core::ExternalOutputs::Settings &s = external_.settings();
	mode_->clear();
	keyer_->clear();
	const std::string hash = device_->currentData().toString().toStdString();
	auto it = std::find_if(devices_.begin(), devices_.end(), [&](const auto &d) { return d.hash == hash; });
	if (it == devices_.end()) {
		// 연결 안 된 장치: 저장된 값만 보여 준다
		if (!s.modeName.empty())
			mode_->addItem(QString::fromStdString(s.modeName), qlonglong(s.modeId));
		keyer_->addItem(QStringLiteral("끔"), 0);
		return;
	}
	for (const auto &m : it->modes)
		mode_->addItem(QString::fromStdString(m.name), qlonglong(m.id));
	for (const auto &[value, text] : it->keyers)
		keyer_->addItem(QString::fromStdString(text), value);
	mode_->setCurrentIndex(std::max(0, mode_->findData(qlonglong(s.modeId))));
	keyer_->setCurrentIndex(std::max(0, keyer_->findData(s.keyer)));
}

void ExternalOutputDialog::accept()
{
	core::ExternalOutputs::Settings s = external_.settings();
	s.fullscreenEnabled = fullscreen_->isChecked();
	s.screenName = screen_->currentData().toString().toStdString();
	if (!external_.deckLinkActive()) {
		s.deckLinkEnabled = deckLink_->isChecked();
		if (device_->count() > 0) {
			s.deviceHash = device_->currentData().toString().toStdString();
			auto it = std::find_if(devices_.begin(), devices_.end(),
					       [&](const auto &d) { return d.hash == s.deviceHash; });
			if (it != devices_.end())
				s.deviceName = it->name;
			s.modeId = mode_->count() > 0 ? mode_->currentData().toLongLong() : -1;
			s.modeName = mode_->currentText().toStdString();
			s.keyer = keyer_->count() > 0 ? keyer_->currentData().toInt() : 0;
		}
		if (s.deckLinkEnabled && (s.deviceHash.empty() || s.modeId < 0)) {
			QMessageBox::warning(this, windowTitle(), QStringLiteral("DeckLink 장치와 모드를 고르세요."));
			return;
		}
	}
	if (!external_.ndiActive()) {
		s.ndiEnabled = ndi_->isChecked();
		const QString name = ndiName_->text().trimmed();
		s.ndiName = (name.isEmpty() ? ndiName_->placeholderText() : name).toStdString();
	}
	external_.setSettings(s);
	QDialog::accept();
}

} // namespace goyo::ui
