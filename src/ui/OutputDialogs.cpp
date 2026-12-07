// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/OutputDialogs.h"

#include "core/ExternalOutputs.h"
#include "core/Outputs.h"
#include "core/Studio.h"
#include "ui/ProjectorWindow.h"
#include "ui/Theme.h"

#include <QAction>

#include <algorithm>
#include <QButtonGroup>
#include <QDateTime>
#include <QHeaderView>
#include <QTableWidget>
#include <QTimer>
#include <QCheckBox>

#include <util/platform.h>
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
	buttons->addButton(QStringLiteral("Cancel"), QDialogButtonBox::RejectRole);
	QPushButton *ok = buttons->addButton(QStringLiteral("OK"), QDialogButtonBox::AcceptRole);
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

} // namespace

bool askConfirm(QWidget *parent, const QString &title, const QString &text, const QString &yesText)
{
	QMessageBox box(QMessageBox::Question, title, text, QMessageBox::NoButton, parent);
	QPushButton *yes = box.addButton(yesText, QMessageBox::AcceptRole);
	QPushButton *no = box.addButton(QStringLiteral("Cancel"), QMessageBox::RejectRole);
	box.setDefaultButton(no);
	box.exec();
	return box.clickedButton() == yes;
}

// ---------------------------------------------------------------- 녹화 설정

RecordSettingsDialog::RecordSettingsDialog(core::Outputs &outputs, QWidget *parent) : QDialog(parent), outputs_(outputs)
{
	setWindowTitle(QStringLiteral("Recording Setup"));
	setProperty("light", true);
	setMinimumWidth(560);
	const core::Outputs::RecordSettings &s = outputs_.recordSettings();
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(16, 14, 16, 12);
	root->setSpacing(10);

	// 위: 파일 형식 단추 (vMix)
	auto *formats = new QHBoxLayout();
	formats->setSpacing(4);
	format_ = new QButtonGroup(this);
	const char *names[] = {"mp4", "mov", "mkv"};
	for (int i = 0; i < 3; ++i) {
		auto *b = new QPushButton(QString::fromLatin1(names[i]).toUpper(), this);
		b->setCheckable(true);
		b->setAutoDefault(false);
		b->setMinimumWidth(80);
		b->setProperty("format", QString::fromLatin1(names[i]));
		b->setChecked(s.format == names[i]);
		format_->addButton(b, i);
		formats->addWidget(b);
	}
	formats->addStretch(1);
	root->addLayout(formats);

	auto *form = new QFormLayout();
	form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	form->setLabelAlignment(Qt::AlignRight);
	auto *folderRow = new QHBoxLayout();
	folder_ = new QLineEdit(QString::fromStdString(outputs_.recordFolder()), this);
	auto *browse = new QPushButton(QStringLiteral("Browse"), this);
	browse->setAutoDefault(false);
	connect(browse, &QPushButton::clicked, this, [this]() {
		const QString dir = QFileDialog::getExistingDirectory(this, QStringLiteral("Recording Folder"), folder_->text());
		if (!dir.isEmpty())
			folder_->setText(QDir::toNativeSeparators(dir));
	});
	folderRow->addWidget(folder_, 1);
	folderRow->addWidget(browse);
	form->addRow(QStringLiteral("Folder"), folderRow);
	name_ = new QLineEdit(QString::fromStdString(s.name), this);
	form->addRow(QStringLiteral("Filename"), name_);
	auto *example = helpLabel({}, this);
	const auto showExample = [this, example]() {
		QAbstractButton *b = format_->checkedButton();
		example->setText(QStringLiteral("Example: %1 %2.%3")
					 .arg(name_->text().trimmed().isEmpty() ? QStringLiteral("GOYO") : name_->text().trimmed(),
					      QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH-mm-ss")),
					      b ? b->property("format").toString() : QStringLiteral("mp4")));
	};
	showExample();
	connect(name_, &QLineEdit::textChanged, this, showExample);
	connect(format_, &QButtonGroup::idClicked, this, showExample);
	form->addRow(QString(), example);

	codec_ = new QComboBox(this);
	for (const std::string &c : core::Outputs::availableCodecs())
		if (c != "av1")
			codec_->addItem(QString::fromStdString(core::Outputs::codecLabel(c)), QString::fromStdString(c));
	codec_->setCurrentIndex(std::max(0, codec_->findData(QString::fromStdString(s.codec))));
	form->addRow(QStringLiteral("Codec"), codec_);
	quality_ = new QComboBox(this);
	quality_->addItem(QStringLiteral("High Quality (normal file size)"), 50);
	quality_->addItem(QStringLiteral("Very High Quality (large file)"), 70);
	quality_->addItem(QStringLiteral("Bit Rate"), 0);
	quality_->setCurrentIndex(s.bitrate > 0 ? 2 : s.quality >= 70 ? 1 : 0);
	form->addRow(QStringLiteral("Quality"), quality_);
	bitrate_ = new QSpinBox(this);
	bitrate_->setRange(1, 300);
	bitrate_->setSuffix(QStringLiteral(" Mbps"));
	bitrate_->setValue(s.bitrate > 0 ? std::max(1, s.bitrate / 1000) : 25);
	form->addRow(QStringLiteral("Bit Rate"), bitrate_);
	hardware_ = new QCheckBox(QStringLiteral("Use Hardware Encoder"), this);
	hardware_->setChecked(s.hardware);
	form->addRow(QString(), hardware_);
	const auto enable = [this]() {
		bitrate_->setEnabled(quality_->currentData().toInt() == 0);
		hardware_->setEnabled(codec_->currentData().toString() == QLatin1String("h264")); // HEVC는 하드웨어만
	};
	enable();
	connect(quality_, &QComboBox::currentIndexChanged, this, enable);
	connect(codec_, &QComboBox::currentIndexChanged, this, enable);

	audio_ = new QComboBox(this);
	audio_->addItems({QStringLiteral("Master"), QStringLiteral("Bus A"), QStringLiteral("Bus B")});
	audio_->setCurrentIndex(s.audioTrack);
	form->addRow(QStringLiteral("Audio"), audio_);
	audioBitrate_ = new QComboBox(this);
	for (int k : {96, 128, 160, 192, 256, 320})
		audioBitrate_->addItem(QStringLiteral("%1 kbps").arg(k), k);
	audioBitrate_->setCurrentIndex(std::max(0, audioBitrate_->findData(s.audioBitrate)));
	form->addRow(QStringLiteral("Audio Bit Rate"), audioBitrate_);
	split_ = new QSpinBox(this);
	split_->setRange(0, 24 * 60);
	split_->setSuffix(QStringLiteral(" minutes"));
	split_->setSpecialValueText(QStringLiteral("Off"));
	split_->setValue(s.splitMinutes);
	form->addRow(QStringLiteral("New File Every"), split_);
	root->addLayout(form);
	root->addWidget(helpLabel(QStringLiteral("All formats are fault tolerant: the file can still be played after a power failure. "
						 "MultiCorder uses the same settings."),
				  this));
	root->addWidget(okCancel(this));
}

void RecordSettingsDialog::accept()
{
	core::Outputs::RecordSettings s = outputs_.recordSettings();
	const core::Outputs::RecordSettings before = s;
	const QString folder = folder_->text().trimmed();
	// 기본 폴더 그대로면 빈 값으로 저장 (다른 컴퓨터에서 열어도 그 컴퓨터의 동영상 폴더)
	const bool keepDefault = outputs_.recordSettings().folder.empty() &&
				 folder == QString::fromStdString(outputs_.recordFolder());
	s.folder = keepDefault ? std::string() : folder.toStdString();
	s.format = format_->checkedButton() ? format_->checkedButton()->property("format").toString().toStdString() : "mp4";
	s.name = name_->text().trimmed().isEmpty() ? "GOYO" : name_->text().trimmed().toStdString();
	s.codec = codec_->currentData().toString().toStdString();
	const int q = quality_->currentData().toInt();
	s.bitrate = q == 0 ? bitrate_->value() * 1000 : 0;
	if (q > 0)
		s.quality = q;
	s.hardware = hardware_->isChecked();
	s.audioTrack = audio_->currentIndex();
	s.audioBitrate = audioBitrate_->currentData().toInt();
	s.splitMinutes = split_->value();
	// Settings 창 안에 있을 때는 녹화 중이어도 바꾼 것이 없으면 그대로 닫힌다
	if (!(s == before) && !outputs_.setRecordSettings(s)) {
		QMessageBox::warning(this, windowTitle(), QStringLiteral("Cannot be changed while recording."));
		return;
	}
	QDialog::accept();
}

// ---- 개별 녹화(ISO) 설정 (D-048, vMix MultiCorder 모양 D-069) ----
IsoDialog::IsoDialog(core::Studio &studio, QWidget *parent) : QDialog(parent), studio_(studio)
{
	setWindowTitle(QStringLiteral("MultiCorder"));
	setProperty("light", true);
	resize(680, 440);
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(14, 12, 14, 12);
	root->setSpacing(8);

	auto *top = new QHBoxLayout();
	start_ = new QPushButton(this);
	start_->setMinimumSize(120, 44);
	start_->setAutoDefault(false);
	top->addWidget(start_);
	summary_ = helpLabel({}, this);
	top->addWidget(summary_, 1);
	auto *settings = new QPushButton(QStringLiteral("Recording Setup"), this);
	settings->setAutoDefault(false);
	top->addWidget(settings);
	root->addLayout(top);

	table_ = new QTableWidget(0, 4, this);
	table_->setHorizontalHeaderLabels({QStringLiteral("Input"), QStringLiteral("Status"), QStringLiteral("Duration"), QStringLiteral("File")});
	table_->verticalHeader()->hide();
	table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
	table_->setSelectionMode(QAbstractItemView::NoSelection);
	table_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
	table_->setColumnWidth(0, 200);
	for (const auto &in : studio_.inputs()) {
		if (!in->hasVideo())
			continue;
		const int r = table_->rowCount();
		table_->insertRow(r);
		auto *item = new QTableWidgetItem(QStringLiteral("%1 %2").arg(in->number()).arg(QString::fromStdString(in->name())));
		item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
		item->setCheckState(in->isIso() ? Qt::Checked : Qt::Unchecked);
		item->setData(Qt::UserRole, in->number());
		table_->setItem(r, 0, item);
		for (int c = 1; c < 4; ++c)
			table_->setItem(r, c, new QTableWidgetItem());
	}
	root->addWidget(table_, 1);

	auto *row = new QHBoxLayout();
	auto *all = new QPushButton(QStringLiteral("Select All"), this);
	auto *none = new QPushButton(QStringLiteral("Select None"), this);
	auto *folder = new QPushButton(QStringLiteral("Open Recording Folder"), this);
	for (QPushButton *b : {all, none, folder}) {
		b->setAutoDefault(false);
		row->addWidget(b);
	}
	row->addStretch(1);
	root->addLayout(row);
	root->addWidget(okCancel(this));

	const auto setAll = [this](bool on) {
		for (int r = 0; r < table_->rowCount(); ++r)
			table_->item(r, 0)->setCheckState(on ? Qt::Checked : Qt::Unchecked);
	};
	connect(all, &QPushButton::clicked, this, [setAll]() { setAll(true); });
	connect(none, &QPushButton::clicked, this, [setAll]() { setAll(false); });
	connect(settings, &QPushButton::clicked, this, [this]() {
		emit recordSettingsRequested();
		refresh();
	});
	connect(folder, &QPushButton::clicked, this, [this]() {
		const QString dir = QString::fromStdString(studio_.outputs().recordFolder());
		QDir().mkpath(dir);
		QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
	});
	connect(start_, &QPushButton::clicked, this, [this]() {
		core::Outputs &out = studio_.outputs();
		if (out.isIsoRecording()) {
			out.stopIso();
		} else {
			applySelection();
			std::string error;
			studio_.startIsoRecording(error);
			if (!error.empty())
				QMessageBox::warning(this, windowTitle(), QString::fromStdString(error));
		}
		refresh();
	});
	auto *timer = new QTimer(this);
	timer->setInterval(500);
	connect(timer, &QTimer::timeout, this, &IsoDialog::refresh);
	timer->start();
	refresh();
}

void IsoDialog::refresh()
{
	core::Outputs &out = studio_.outputs();
	const core::Outputs::RecordSettings &s = out.recordSettings();
	start_->setText(out.isIsoRecording() ? QStringLiteral("Stop") : QStringLiteral("Start"));
	start_->setEnabled(out.isoState() != core::Outputs::State::Stopping);
	summary_->setText(QStringLiteral("%1, %2, audio %3\n%4")
				  .arg(QString::fromStdString(s.format).toUpper(),
				       QString::fromStdString(core::Outputs::codecLabel(s.codec)),
				       QStringList{QStringLiteral("Master"), QStringLiteral("Bus A"), QStringLiteral("Bus B")}[s.audioTrack],
				       QDir::toNativeSeparators(QString::fromStdString(out.recordFolder()))));
	const auto status = out.isoStatus();
	const int64_t started = out.isoStartedNs();
	for (int r = 0; r < table_->rowCount(); ++r) {
		const int number = table_->item(r, 0)->data(Qt::UserRole).toInt();
		const auto it = std::find_if(status.begin(), status.end(), [number](const auto &i) { return i.number == number; });
		const bool have = it != status.end(), live = have && it->state == core::Outputs::State::Live;
		table_->item(r, 1)->setText(!have ? QString() : live ? QStringLiteral("Recording")
						  : it->state == core::Outputs::State::Idle ? QStringLiteral("Saved")
						  : QString::fromUtf8(core::Outputs::stateText(it->state)));
		if (live && started > 0)
			table_->item(r, 2)->setText(
				QTime(0, 0).addSecs(int((int64_t(os_gettime_ns()) - started) / 1000000000)).toString(QStringLiteral("HH:mm:ss")));
		table_->item(r, 3)->setText(!have ? QString()
					    : it->error.empty() ? QFileInfo(QString::fromStdString(it->path)).fileName()
								: QString::fromStdString(it->error));
	}
}

void IsoDialog::applySelection()
{
	for (int r = 0; r < table_->rowCount(); ++r)
		if (core::Input *in = studio_.inputByNumber(table_->item(r, 0)->data(Qt::UserRole).toInt()))
			studio_.setIso(in, table_->item(r, 0)->checkState() == Qt::Checked);
}

void IsoDialog::accept()
{
	applySelection();
	QDialog::accept();
}

// ---- 외부 출력 설정 ----
ExternalOutputDialog::ExternalOutputDialog(core::ExternalOutputs &external, QWidget *parent)
	: QDialog(parent), external_(external)
{
	setWindowTitle(QStringLiteral("External Output Settings"));
	setProperty("light", true);
	setMinimumWidth(500);
	const core::ExternalOutputs::Settings &s = external_.settings();
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(16, 14, 16, 12);
	root->setSpacing(10);
	root->addWidget(helpLabel(QStringLiteral("The External button turns on the outputs enabled below. "
						 "They show the Output including overlays."),
				  this));

	// 전체화면 출력
	auto *fsBox = new QGroupBox(QStringLiteral("Fullscreen (display, projector, HDMI)"), this);
	auto *fsForm = new QFormLayout(fsBox);
	fsForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	fullscreen_ = new QCheckBox(QStringLiteral("Enabled"), fsBox);
	fullscreen_->setChecked(s.fullscreenEnabled);
	fsForm->addRow(fullscreen_);
	screen_ = new QComboBox(fsBox);
	screen_->addItem(QStringLiteral("Auto (first display that is not the main one, otherwise a window)"), QString());
	for (QScreen *sc : QGuiApplication::screens())
		screen_->addItem(ProjectorWindow::screenLabel(sc), sc->name());
	const int found = screen_->findData(QString::fromStdString(s.screenName));
	if (found >= 0) {
		screen_->setCurrentIndex(found);
	} else if (!s.screenName.empty()) {
		// 저장된 화면이 지금 연결돼 있지 않음: 이름을 남겨 둔다
		screen_->addItem(QStringLiteral("%1 (not connected)").arg(QString::fromStdString(s.screenName)),
				 QString::fromStdString(s.screenName));
		screen_->setCurrentIndex(screen_->count() - 1);
	}
	fsForm->addRow(QStringLiteral("Display"), screen_);
	root->addWidget(fsBox);

	// DeckLink
	auto *dlBox = new QGroupBox(QStringLiteral("Blackmagic DeckLink (SDI, HDMI)"), this);
	auto *dlForm = new QFormLayout(dlBox);
	dlForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	deckLink_ = new QCheckBox(QStringLiteral("Enabled"), dlBox);
	deckLink_->setChecked(s.deckLinkEnabled);
	dlForm->addRow(deckLink_);
	device_ = new QComboBox(dlBox);
	mode_ = new QComboBox(dlBox);
	keyer_ = new QComboBox(dlBox);
	dlForm->addRow(QStringLiteral("Device"), device_);
	dlForm->addRow(QStringLiteral("Mode"), mode_);
	dlForm->addRow(QStringLiteral("Alpha Channel"), keyer_);
	const bool available = core::ExternalOutputs::deckLinkAvailable();
	if (available)
		devices_ = core::ExternalOutputs::deckLinkDevices();
	for (const auto &d : devices_)
		device_->addItem(QString::fromStdString(d.name), QString::fromStdString(d.hash));
	if (!s.deviceHash.empty() && device_->findData(QString::fromStdString(s.deviceHash)) < 0)
		device_->addItem(QStringLiteral("%1 (not connected)").arg(QString::fromStdString(s.deviceName)),
				 QString::fromStdString(s.deviceHash));
	device_->setCurrentIndex(std::max(0, device_->findData(QString::fromStdString(s.deviceHash))));
	connect(device_, &QComboBox::currentIndexChanged, this, &ExternalOutputDialog::fillModes);
	fillModes();
	if (!available) {
		dlForm->addRow(helpLabel(QStringLiteral("The Blackmagic Desktop Video driver is not installed."),
					 dlBox));
	} else if (devices_.empty()) {
		dlForm->addRow(helpLabel(QStringLiteral("No DeckLink devices connected."), dlBox));
	} else {
		dlForm->addRow(helpLabel(QStringLiteral("Only modes with the Master Frame Rate are listed."), dlBox));
	}
	if (external_.deckLinkActive()) {
		dlForm->addRow(helpLabel(QStringLiteral("Cannot be changed while the DeckLink output is active."), dlBox));
		dlBox->setEnabled(false);
	} else if (!available || device_->count() == 0) {
		deckLink_->setEnabled(s.deckLinkEnabled); // 켜져 있던 값은 끌 수 있게
		device_->setEnabled(false);
		mode_->setEnabled(false);
		keyer_->setEnabled(false);
	}
	root->addWidget(dlBox);

	// NDI
	auto *ndiBox = new QGroupBox(QStringLiteral("NDI (send to computers on the same network)"), this);
	auto *ndiForm = new QFormLayout(ndiBox);
	ndiForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	ndi_ = new QCheckBox(QStringLiteral("Enabled"), ndiBox);
	ndi_->setChecked(s.ndiEnabled);
	ndiForm->addRow(ndi_);
	ndiName_ = new QLineEdit(QString::fromStdString(s.ndiName), ndiBox);
	ndiName_->setPlaceholderText(QStringLiteral("GOYO LIVE STUDIO"));
	ndiForm->addRow(QStringLiteral("Name"), ndiName_);
	std::string ndiError;
	if (core::ExternalOutputs::ndiAvailable(&ndiError)) {
		ndiForm->addRow(helpLabel(QStringLiteral("Shown to receivers as \"COMPUTER (%1)\".")
						  .arg(ndiName_->text().isEmpty() ? ndiName_->placeholderText() : ndiName_->text()),
					  ndiBox));
	} else {
		ndiForm->addRow(helpLabel(QStringLiteral("The NDI runtime is not installed. Install NDI Tools or the NDI runtime from ndi.video "
							 "and start the app again."),
					  ndiBox));
		ndi_->setEnabled(s.ndiEnabled);
		ndiName_->setEnabled(false);
	}
	if (external_.ndiActive()) {
		ndiForm->addRow(helpLabel(QStringLiteral("Cannot be changed while the NDI output is active."), ndiBox));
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
		keyer_->addItem(QStringLiteral("Off"), 0);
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
			QMessageBox::warning(this, windowTitle(), QStringLiteral("Please select a DeckLink device and mode."));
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
