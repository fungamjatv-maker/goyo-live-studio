// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/OutputDialogs.h"

#include "core/ExternalOutputs.h"
#include "core/Outputs.h"
#include "core/Studio.h"
#include "ui/MultiViewEdit.h"
#include "ui/ProjectorWindow.h"
#include "ui/Theme.h"

#include <QSet>
#include <QAbstractItemView>
#include <QAction>
#include <QStyle>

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

void addBuses(QComboBox *combo)
{
	for (int bus = 0; bus < core::AudioMixer::kBusCount; ++bus)
		combo->addItem(QString::fromUtf8(core::AudioMixer::busLabel(bus)), bus);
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
	// 녹화할 화면 (D-118): 클린 = 오버레이 1~8(자막 · 채팅 · 그래픽)을 뺀 본 출력
	feed_ = new QComboBox(this);
	feed_->addItem(QStringLiteral("Master (Output as seen, with titles and chat)"), QStringLiteral("master"));
	feed_->addItem(QStringLiteral("Clean (no overlays: titles, chat and graphics removed)"), QStringLiteral("clean"));
	feed_->addItem(QStringLiteral("Master + Clean (two files at once)"), QStringLiteral("both"));
	feed_->setCurrentIndex(std::max(0, feed_->findData(QString::fromStdString(s.feed))));
	feed_->setToolTip(QStringLiteral("Clean removes everything shown with the Overlay 1-8 buttons.\n"
					 "Titles or chat added straight into the Output (not as an overlay) stay in the picture."));
	form->addRow(QStringLiteral("Picture"), feed_);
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
	example->setWordWrap(false); // 한 줄 (줄바꿈 라벨은 칸 높이를 크게 잡는다)
	const auto showExample = [this, example]() {
		QAbstractButton *b = format_->checkedButton();
		const QString name = name_->text().trimmed().isEmpty() ? QStringLiteral("GOYO") : name_->text().trimmed();
		const QString tail = QStringLiteral(" %1.%2").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH-mm-ss")),
								   b ? b->property("format").toString() : QStringLiteral("mp4"));
		const QString feed = feed_->currentData().toString();
		example->setText(feed == QLatin1String("clean")  ? QStringLiteral("Example: %1 CLEAN%2").arg(name, tail)
				 : feed == QLatin1String("both") ? QStringLiteral("Example: %1%2  +  %1 CLEAN%2").arg(name, tail)
								 : QStringLiteral("Example: %1%2").arg(name, tail));
	};
	showExample();
	connect(name_, &QLineEdit::textChanged, this, showExample);
	connect(format_, &QButtonGroup::idClicked, this, showExample);
	connect(feed_, &QComboBox::currentIndexChanged, this, showExample);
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
	// 4K 50 이상: 고른 코덱과 상관없이 속도 우선 HEVC (D-092)
	const bool fast = core::Outputs::recordsFastHevc();
	if (fast) {
		auto *note = helpLabel(QStringLiteral("4K at 50 fps or more is always recorded as hardware HEVC (H.265)"), this);
		note->setWordWrap(false);
		int row = 0;
		QFormLayout::ItemRole role;
		form->getWidgetPosition(codec_, &row, &role);
		form->insertRow(row + 1, QString(), note);
		codec_->setEnabled(false);
	}
	const auto enable = [this, fast]() {
		bitrate_->setEnabled(quality_->currentData().toInt() == 0);
		hardware_->setEnabled(!fast && codec_->currentData().toString() == QLatin1String("h264")); // HEVC는 하드웨어만
	};
	enable();
	connect(quality_, &QComboBox::currentIndexChanged, this, enable);
	connect(codec_, &QComboBox::currentIndexChanged, this, enable);

	audio_ = new QComboBox(this);
	addBuses(audio_);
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
	wav_ = new QCheckBox(QStringLiteral("WAV File Record"), this);
	wav_->setToolTip(QStringLiteral("Save the audio to a separate uncompressed WAV file as well"));
	wav_->setChecked(s.wav);
	form->addRow(QString(), wav_);
	root->addLayout(form);
	root->addWidget(helpLabel(QStringLiteral("All formats are fault tolerant: the file can still be played after a power failure. "
						 "MultiCorder uses the same codec, quality and filename."),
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
	s.wav = wav_->isChecked();
	s.feed = feed_->currentData().toString().toStdString();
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
	setProperty("vmixDark", true);
	resize(760, 560);
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(0, 0, 0, 12);
	root->setSpacing(10);
	const auto button = [](const QString &text, QWidget *parent) {
		auto *b = new QPushButton(text, parent);
		b->setAutoDefault(false);
		return b;
	};

	// ---- 위: 형식 단추, Audio, New File Every | Start, Recording Setup ----
	auto *head = new QWidget(this);
	head->setObjectName(QStringLiteral("DarkHead"));
	auto *hl = new QHBoxLayout(head);
	hl->setContentsMargins(12, 12, 12, 12);
	hl->setSpacing(16);
	options_ = new QWidget(head);
	auto *left = new QVBoxLayout(options_);
	left->setContentsMargins(0, 0, 0, 0);
	auto *formats = new QHBoxLayout();
	formats->setSpacing(6);
	format_ = new QButtonGroup(this);
	for (const char *name : {"mp4", "mov", "mkv"}) {
		auto *b = button(QString::fromLatin1(name).toUpper(), options_);
		b->setCheckable(true);
		b->setMinimumSize(92, 30);
		b->setProperty("format", QString::fromLatin1(name));
		format_->addButton(b);
		formats->addWidget(b);
	}
	formats->addStretch(1);
	left->addLayout(formats);
	left->addStretch(1);
	auto *form = new QFormLayout();
	form->setLabelAlignment(Qt::AlignRight);
	audio_ = new QComboBox(options_);
	audio_->addItem(QStringLiteral("Input"), core::Outputs::IsoSettings::kInputAudio);
	audio_->setItemData(0, QStringLiteral("The audio of each input, regardless of its fader and mute"), Qt::ToolTipRole);
	addBuses(audio_);
	audio_->setMinimumWidth(220);
	form->addRow(QStringLiteral("Audio"), audio_);
	split_ = new QSpinBox(options_);
	split_->setRange(0, 24 * 60);
	split_->setSpecialValueText(QStringLiteral("None"));
	split_->setSuffix(QStringLiteral(" Minutes"));
	split_->setKeyboardTracking(false);
	split_->setMinimumWidth(220);
	form->addRow(QStringLiteral("New File Every"), split_);
	left->addLayout(form);
	hl->addWidget(options_, 1);
	auto *right = new QVBoxLayout();
	start_ = button({}, head);
	start_->setObjectName(QStringLiteral("PlaylistStart"));
	start_->setFixedSize(140, 110);
	right->addWidget(start_);
	right->addStretch(1);
	wav_ = button(QStringLiteral("WAV File Record"), head);
	wav_->setCheckable(true);
	wav_->setToolTip(QStringLiteral("Save the audio of each recording to a separate uncompressed WAV file as well"));
	setup_ = button(QStringLiteral("Recording Setup"), head);
	setup_->setToolTip(QStringLiteral("Codec, quality and filename"));
	for (QPushButton *b : {wav_, setup_}) {
		b->setFixedSize(140, 32);
		right->addWidget(b);
	}
	hl->addLayout(right);
	root->addWidget(head);

	table_ = new QTableWidget(0, 4, this);
	table_->setTextElideMode(Qt::ElideMiddle); // 폴더 경로는 끝이 중요하다
	table_->setHorizontalHeaderLabels({QStringLiteral("Input"), QStringLiteral("Duration"), QStringLiteral("Dropped Frames"), QStringLiteral("Folder")});
	table_->verticalHeader()->hide();
	table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
	table_->setSelectionMode(QAbstractItemView::ExtendedSelection);
	table_->setSelectionBehavior(QAbstractItemView::SelectRows);
	table_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
	table_->horizontalHeader()->setHighlightSections(false);
	table_->setColumnWidth(0, 200);
	table_->setColumnWidth(2, 120);
	const auto add = [this](const QString &name, int number, bool on) {
		const int r = table_->rowCount();
		table_->insertRow(r);
		auto *item = new QTableWidgetItem(name);
		item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
		item->setCheckState(on ? Qt::Checked : Qt::Unchecked);
		item->setData(Qt::UserRole, number);
		table_->setItem(r, 0, item);
		for (int c = 1; c < 4; ++c)
			table_->setItem(r, c, new QTableWidgetItem());
	};
	for (const auto &in : studio_.inputs())
		if (in->hasVideo())
			add(QStringLiteral("%1 %2").arg(in->number()).arg(QString::fromStdString(in->name())), in->number(), in->isIso());
	add(QStringLiteral("Output"), 0, studio_.outputs().isoSettings().output);
	table_->setShowGrid(false);
	auto *body = new QVBoxLayout();
	body->setContentsMargins(12, 0, 12, 0);
	body->setSpacing(10);
	root->addLayout(body, 1);
	body->addWidget(table_, 1);

	auto *row = new QHBoxLayout();
	auto *all = button(QStringLiteral("Select All"), this);
	auto *none = button(QStringLiteral("Select None"), this);
	auto *open = button(QStringLiteral("Open Recording Folder"), this);
	folder_ = button(QStringLiteral("Change Recording Folder"), this);
	for (QPushButton *b : {all, none, open, folder_})
		b->setMinimumHeight(32);
	row->addWidget(all);
	row->addWidget(none);
	row->addWidget(open);
	row->addStretch(1);
	folder_->setMinimumWidth(220);
	row->addWidget(folder_);
	body->addLayout(row);

	const auto setAll = [this](bool on) {
		for (int r = 0; r < table_->rowCount(); ++r)
			table_->item(r, 0)->setCheckState(on ? Qt::Checked : Qt::Unchecked);
	};
	connect(all, &QPushButton::clicked, this, [setAll]() { setAll(true); });
	connect(none, &QPushButton::clicked, this, [setAll]() { setAll(false); });
	connect(format_, &QButtonGroup::buttonClicked, this, [this](QAbstractButton *b) {
		editSettings([b](auto &s) { s.format = b->property("format").toString().toStdString(); });
	});
	connect(audio_, &QComboBox::activated, this, [this](int i) { editSettings([bus = audio_->itemData(i).toInt()](auto &s) { s.audio = bus; }); });
	connect(split_, &QSpinBox::valueChanged, this, [this](int m) { editSettings([m](auto &s) { s.splitMinutes = m; }); });
	connect(folder_, &QPushButton::clicked, this, &IsoDialog::changeFolder);
	folder_->setToolTip(QStringLiteral("Changes the highlighted sources, or all sources if none is highlighted"));
	connect(wav_, &QPushButton::clicked, this, [this](bool on) { editSettings([on](auto &s) { s.wav = on; }); });
	connect(setup_, &QPushButton::clicked, this, [this]() {
		emit recordSettingsRequested();
		split_->clearFocus(); // 입력 칸에 커서가 있으면 refresh()가 값을 건드리지 않는다
		refresh();
	});
	connect(open, &QPushButton::clicked, this, [this]() {
		// 고른 줄이 있으면 그 폴더
		const QList<QTableWidgetItem *> chosen = table_->selectedItems();
		const QString dir = QString::fromStdString(
			studio_.outputs().isoFolder(chosen.isEmpty() ? std::string() : ownFolder(table_->item(chosen.front()->row(), 0)->data(Qt::UserRole).toInt())));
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
	const core::Outputs::IsoSettings &s = out.isoSettings();
	const bool live = out.isIsoRecording(), stopping = out.isoState() == core::Outputs::State::Stopping;
	start_->setText(live ? QStringLiteral("Stop") : QStringLiteral("Start"));
	start_->setEnabled(!stopping);
	if (const QString tone = live ? QStringLiteral("live") : QString(); start_->property("tone").toString() != tone) {
		start_->setProperty("tone", tone);
		start_->style()->unpolish(start_);
		start_->style()->polish(start_);
	}
	// 개별 녹화 중에는 설정과 고른 입력을 바꿀 수 없다. 코덱·품질은 Record 중에도 바꿀 수 없다
	const bool busy = live || stopping;
	options_->setEnabled(!busy);
	folder_->setEnabled(!busy);
	wav_->setEnabled(!busy);
	setup_->setEnabled(!busy && !out.isRecording() && out.recordingState() != core::Outputs::State::Stopping);
	loading_ = true;
	for (QAbstractButton *b : format_->buttons())
		b->setChecked(b->property("format").toString().toStdString() == s.format);
	if (!audio_->view()->isVisible())
		audio_->setCurrentIndex(audio_->findData(s.audio));
	wav_->setChecked(s.wav);
	if (!split_->hasFocus())
		split_->setValue(s.splitMinutes);
	loading_ = false;
	const auto status = out.isoStatus();
	const int64_t started = out.isoStartedNs();
	for (int r = 0; r < table_->rowCount(); ++r) {
		const int number = table_->item(r, 0)->data(Qt::UserRole).toInt();
		const auto it = std::find_if(status.begin(), status.end(), [number](const auto &i) { return i.number == number; });
		Qt::ItemFlags flags = Qt::ItemIsSelectable | Qt::ItemIsEnabled;
		flags.setFlag(Qt::ItemIsUserCheckable, !busy);
		table_->item(r, 0)->setFlags(flags);
		const bool have = it != status.end(), recording = have && it->state == core::Outputs::State::Live;
		if (recording && started > 0)
			table_->item(r, 1)->setText(
				QTime(0, 0).addSecs(int((int64_t(os_gettime_ns()) - started) / 1000000000)).toString(QStringLiteral("HH:mm:ss")));
		table_->item(r, 2)->setText(have ? QString::number(it->dropped) : QString());
		const bool failed = have && !it->error.empty();
		table_->item(r, 3)->setText(failed ? QString::fromStdString(it->error)
						   : QDir::toNativeSeparators(QString::fromStdString(out.isoFolder(ownFolder(number)))));
		table_->item(r, 3)->setToolTip(have && !failed ? QFileInfo(QString::fromStdString(it->path)).fileName() : QString());
	}
}

// 입력 번호(0 = Output)의 폴더. 따로 정하지 않았으면 빈 문자열
std::string IsoDialog::ownFolder(int number) const
{
	if (number == 0)
		return studio_.outputs().isoSettings().outputFolder;
	const core::Input *in = studio_.inputByNumber(number);
	return in ? in->isoFolder() : std::string();
}

// vMix Change Recording Folder: 고른 줄만, 고른 줄이 없으면 모두 같은 폴더로
void IsoDialog::changeFolder()
{
	QSet<int> numbers;
	for (const QTableWidgetItem *item : table_->selectedItems())
		numbers.insert(table_->item(item->row(), 0)->data(Qt::UserRole).toInt());
	core::Outputs &out = studio_.outputs();
	const QString dir = QFileDialog::getExistingDirectory(
		this, QStringLiteral("Recording Folder"),
		QString::fromStdString(out.isoFolder(numbers.isEmpty() ? std::string() : ownFolder(*numbers.begin()))));
	if (dir.isEmpty())
		return;
	setFolder(numbers, dir.toStdString());
}

void IsoDialog::setFolder(const QSet<int> &numbers, const std::string &folder)
{
	const bool all = numbers.isEmpty();
	for (const auto &in : studio_.inputs())
		if (all || numbers.contains(in->number()))
			in->setIsoFolder(all ? std::string() : folder);
	changed_ = true;
	editSettings([&](auto &s) {
		if (all)
			s.folder = folder;
		if (all || numbers.contains(0))
			s.outputFolder = all ? std::string() : folder;
	});
}

void IsoDialog::applySelection()
{
	for (int r = 0; r < table_->rowCount(); ++r)
		if (table_->item(r, 0)->data(Qt::UserRole).toInt() == 0)
			editSettings([on = table_->item(r, 0)->checkState() == Qt::Checked](auto &s) { s.output = on; });
	for (int r = 0; r < table_->rowCount(); ++r)
		if (core::Input *in = studio_.inputByNumber(table_->item(r, 0)->data(Qt::UserRole).toInt()))
			if (const bool on = table_->item(r, 0)->checkState() == Qt::Checked; on != in->isIso()) {
				studio_.setIso(in, on);
				changed_ = true;
			}
}

void IsoDialog::editSettings(const std::function<void(core::Outputs::IsoSettings &)> &change)
{
	if (loading_)
		return;
	core::Outputs::IsoSettings s = studio_.outputs().isoSettings();
	const core::Outputs::IsoSettings before = s;
	change(s);
	if (!(s == before) && studio_.outputs().setIsoSettings(s))
		changed_ = true;
	refresh();
}

void IsoDialog::reject()
{
	applySelection();
	done(changed_ ? QDialog::Accepted : QDialog::Rejected);
}

// ---- 외부 출력 설정 ----
namespace {

// DeckLink · NDI의 화면: 본 출력, 클린, 또는 입력 하나 (0 = 본 출력, 1 = 지워진 입력, 2 = 클린(D-118), 그 밖에는 입력)
constexpr quintptr kCleanData = 2;
QComboBox *fromCombo(const core::Studio &studio, const core::ExternalOutputs::From &from, QWidget *parent)
{
	auto *c = new QComboBox(parent);
	c->addItem(QStringLiteral("Output (Master)"), quintptr(0));
	c->addItem(QStringLiteral("Clean (Output without overlays)"), kCleanData);
	for (const auto &in : studio.inputs())
		if (in->hasVideo())
			c->addItem(QStringLiteral("%1 %2").arg(in->number()).arg(QString::fromStdString(in->name())), quintptr(in.get()));
	if (from.onInput && !from.input)
		c->addItem(QStringLiteral("Input not found"), quintptr(1));
	c->setMaxVisibleItems(20);
	c->setCurrentIndex(std::max(0, c->findData(from.onInput ? (from.input ? quintptr(from.input) : quintptr(1))
							 : from.clean ? kCleanData
								      : quintptr(0))));
	return c;
}

core::ExternalOutputs::From fromOf(const QComboBox *c)
{
	const quintptr v = c->currentData().value<quintptr>();
	if (v == kCleanData)
		return {false, nullptr, true};
	return {v != 0, v > kCleanData ? reinterpret_cast<core::Input *>(v) : nullptr};
}

} // namespace

ExternalOutputDialog::ExternalOutputDialog(core::Studio &studio, QWidget *parent)
	: QDialog(parent), external_(studio.external())
{
	setWindowTitle(QStringLiteral("External Output Settings"));
	setProperty("light", true);
	setMinimumWidth(500);
	const core::ExternalOutputs::Settings &s = external_.settings();
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(16, 14, 16, 12);
	root->setSpacing(10);
	root->addWidget(helpLabel(QStringLiteral("The External button turns on the outputs enabled below. "
						 "Clean is the Output without Overlay 1-8 (titles, chat, graphics). "
						 "Select an input such as a Mix to send a different picture. The audio is always Master."),
				  this));

	// 전체화면 출력
	auto *fsBox = new QGroupBox(QStringLiteral("Fullscreen (display, projector, HDMI)"), this);
	auto *fsForm = new QFormLayout(fsBox);
	fsForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	fullscreen_ = new QCheckBox(QStringLiteral("Enabled"), fsBox);
	fullscreen_->setChecked(s.fullscreenEnabled);
	fsForm->addRow(fullscreen_);
	source_ = new QComboBox(fsBox);
	using Source = core::ExternalOutputs::Source;
	source_->addItem(QStringLiteral("Output"), int(Source::Output));
	source_->addItem(QStringLiteral("Preview"), int(Source::Preview));
	source_->addItem(QStringLiteral("MultiView"), int(Source::MultiView));
	source_->addItem(QStringLiteral("MultiView2"), int(Source::MultiView2));
	// 입력 하나만 (본 출력과 다른 화면: Mix 입력 등, D-083)
	for (const auto &in : studio.inputs())
		if (in->hasVideo())
			source_->addItem(QStringLiteral("%1 %2").arg(in->number()).arg(QString::fromStdString(in->name())), quintptr(in.get()));
	if (s.fullscreenSource == Source::Input && !s.fullscreenInput)
		source_->addItem(QStringLiteral("Input not found"), int(Source::Input));
	source_->setMaxVisibleItems(20);
	source_->setCurrentIndex(std::max(0, s.fullscreenInput && s.fullscreenSource == Source::Input
						     ? source_->findData(quintptr(s.fullscreenInput))
						     : source_->findData(int(s.fullscreenSource))));
	fsForm->addRow(QStringLiteral("Source"), source_);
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

	auto *mvBox = new QGroupBox(QStringLiteral("MultiView Layout"), this);
	auto *mvLayout = new QVBoxLayout(mvBox);
	multiView_ = new MultiViewEdit(studio, mvBox);
	mvLayout->addWidget(multiView_);
	root->addWidget(mvBox);

	// DeckLink 1, 2 (D-118): 예) 1 = 마스터, 2 = 클린을 서로 다른 단자로
	const bool available = core::ExternalOutputs::deckLinkAvailable();
	if (available)
		devices_ = core::ExternalOutputs::deckLinkDevices();
	auto *dlRow = new QHBoxLayout();
	for (int i = 0; i < 2; ++i) {
		core::ExternalOutputs::DeckLinkSlot slot =
			i == 0 ? core::ExternalOutputs::DeckLinkSlot{s.deckLinkEnabled, s.deckLinkFrom, s.deviceHash, s.deviceName, s.modeId, s.modeName, s.keyer}
			       : s.deckLink2;
		const bool fresh2 = i == 1 && slot.deviceHash.empty(); // 2를 처음 설정: 클린, 1과 다른 단자
		if (fresh2)
			slot.from = {false, nullptr, true};
		DeckLinkUi &u = dl_[size_t(i)];
		auto *box = new QGroupBox(i == 0 ? QStringLiteral("Blackmagic DeckLink 1 (SDI, HDMI)") : QStringLiteral("Blackmagic DeckLink 2"), this);
		auto *form = new QFormLayout(box);
		form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
		u.enabled = new QCheckBox(QStringLiteral("Enabled"), box);
		u.enabled->setChecked(slot.enabled);
		form->addRow(u.enabled);
		u.source = fromCombo(studio, slot.from, box);
		form->addRow(QStringLiteral("Source"), u.source);
		u.device = new QComboBox(box);
		u.mode = new QComboBox(box);
		u.keyer = new QComboBox(box);
		form->addRow(QStringLiteral("Device"), u.device);
		form->addRow(QStringLiteral("Mode"), u.mode);
		form->addRow(QStringLiteral("Alpha Channel"), u.keyer);
		for (const auto &d : devices_)
			u.device->addItem(QString::fromStdString(d.name), QString::fromStdString(d.hash));
		if (!slot.deviceHash.empty() && u.device->findData(QString::fromStdString(slot.deviceHash)) < 0)
			u.device->addItem(QStringLiteral("%1 (not connected)").arg(QString::fromStdString(slot.deviceName)),
					  QString::fromStdString(slot.deviceHash));
		// 2는 처음이면 1과 다른 장치(단자)를 고른다
		int at = u.device->findData(QString::fromStdString(slot.deviceHash));
		if (at < 0 && fresh2 && u.device->count() > 1)
			at = dl_[0].device->currentIndex() == 0 ? 1 : 0;
		u.device->setCurrentIndex(std::max(0, at));
		connect(u.device, &QComboBox::currentIndexChanged, this, [this, i]() { fillModes(i); });
		fillModes(i);
		if (!available) {
			form->addRow(helpLabel(QStringLiteral("The Blackmagic Desktop Video driver is not installed."), box));
		} else if (devices_.empty()) {
			form->addRow(helpLabel(QStringLiteral("No DeckLink devices connected."), box));
		} else if (i == 0) {
			form->addRow(helpLabel(QStringLiteral("Only modes with the Master Frame Rate are listed. For 1080i59.94 set the Master Frame Rate to 29.97p, for 1080i50 to 25p."), box));
		} else {
			form->addRow(helpLabel(QStringLiteral("Use a different device or connector from DeckLink 1, e.g. Master on 1 and Clean on 2."), box));
		}
		if (external_.deckLinkActive(i)) {
			form->addRow(helpLabel(QStringLiteral("Cannot be changed while this output is active."), box));
			box->setEnabled(false);
		} else if (!available || u.device->count() == 0) {
			u.enabled->setEnabled(slot.enabled); // 켜져 있던 값은 끌 수 있게
			u.device->setEnabled(false);
			u.mode->setEnabled(false);
			u.keyer->setEnabled(false);
		}
		dlRow->addWidget(box, 1);
	}
	root->addLayout(dlRow);

	// NDI
	auto *ndiBox = new QGroupBox(QStringLiteral("NDI (send to computers on the same network)"), this);
	auto *ndiForm = new QFormLayout(ndiBox);
	ndiForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	ndi_ = new QCheckBox(QStringLiteral("Enabled"), ndiBox);
	ndi_->setChecked(s.ndiEnabled);
	ndiForm->addRow(ndi_);
	ndiSource_ = fromCombo(studio, s.ndiFrom, ndiBox);
	ndiForm->addRow(QStringLiteral("Source"), ndiSource_);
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

void ExternalOutputDialog::fillModes(int slot)
{
	const core::ExternalOutputs::Settings &s = external_.settings();
	const int64_t savedMode = slot == 0 ? s.modeId : s.deckLink2.modeId;
	const std::string savedModeName = slot == 0 ? s.modeName : s.deckLink2.modeName;
	const int savedKeyer = slot == 0 ? s.keyer : s.deckLink2.keyer;
	DeckLinkUi &u = dl_[size_t(slot)];
	u.mode->clear();
	u.keyer->clear();
	const std::string hash = u.device->currentData().toString().toStdString();
	auto it = std::find_if(devices_.begin(), devices_.end(), [&](const auto &d) { return d.hash == hash; });
	if (it == devices_.end()) {
		// 연결 안 된 장치: 저장된 값만 보여 준다
		if (!savedModeName.empty())
			u.mode->addItem(QString::fromStdString(savedModeName), qlonglong(savedMode));
		u.keyer->addItem(QStringLiteral("Off"), 0);
		return;
	}
	for (const auto &m : it->modes)
		u.mode->addItem(QString::fromStdString(m.name), qlonglong(m.id));
	for (const auto &[value, text] : it->keyers)
		u.keyer->addItem(QString::fromStdString(text), value);
	// 2를 처음 고르면 1과 같은 모드
	const int64_t want = savedMode >= 0 ? savedMode : s.modeId;
	u.mode->setCurrentIndex(std::max(0, u.mode->findData(qlonglong(want))));
	u.keyer->setCurrentIndex(std::max(0, u.keyer->findData(savedKeyer)));
}

void ExternalOutputDialog::accept()
{
	core::ExternalOutputs::Settings s = external_.settings();
	s.fullscreenEnabled = fullscreen_->isChecked();
	// 작은 수 = 화면 종류, 그 밖에는 입력
	const quintptr source = source_->currentData().value<quintptr>();
	const bool input = source > quintptr(core::ExternalOutputs::Source::Input);
	s.fullscreenSource = input ? core::ExternalOutputs::Source::Input : core::ExternalOutputs::Source(int(source));
	s.fullscreenInput = input ? reinterpret_cast<core::Input *>(source) : nullptr;
	s.screenName = screen_->currentData().toString().toStdString();
	for (int i = 0; i < 2; ++i) {
		if (external_.deckLinkActive(i))
			continue;
		const DeckLinkUi &u = dl_[size_t(i)];
		core::ExternalOutputs::DeckLinkSlot slot =
			i == 0 ? core::ExternalOutputs::DeckLinkSlot{s.deckLinkEnabled, s.deckLinkFrom, s.deviceHash, s.deviceName, s.modeId, s.modeName, s.keyer}
			       : s.deckLink2;
		slot.enabled = u.enabled->isChecked();
		slot.from = fromOf(u.source);
		if (u.device->count() > 0) {
			slot.deviceHash = u.device->currentData().toString().toStdString();
			auto it = std::find_if(devices_.begin(), devices_.end(), [&](const auto &d) { return d.hash == slot.deviceHash; });
			if (it != devices_.end())
				slot.deviceName = it->name;
			slot.modeId = u.mode->count() > 0 ? u.mode->currentData().toLongLong() : -1;
			slot.modeName = u.mode->currentText().toStdString();
			slot.keyer = u.keyer->count() > 0 ? u.keyer->currentData().toInt() : 0;
		}
		if (slot.enabled && (slot.deviceHash.empty() || slot.modeId < 0)) {
			QMessageBox::warning(this, windowTitle(), QStringLiteral("Please select a device and mode for DeckLink %1.").arg(i + 1));
			return;
		}
		if (i == 0) {
			s.deckLinkEnabled = slot.enabled;
			s.deckLinkFrom = slot.from;
			s.deviceHash = slot.deviceHash;
			s.deviceName = slot.deviceName;
			s.modeId = slot.modeId;
			s.modeName = slot.modeName;
			s.keyer = slot.keyer;
		} else {
			s.deckLink2 = slot;
		}
	}
	if (s.deckLinkEnabled && s.deckLink2.enabled && s.deviceHash == s.deckLink2.deviceHash) {
		QMessageBox::warning(this, windowTitle(),
				     QStringLiteral("DeckLink 1 and DeckLink 2 use the same device. Select a different device (connector) for DeckLink 2."));
		return;
	}
	if (!external_.ndiActive()) {
		s.ndiEnabled = ndi_->isChecked();
		s.ndiFrom = fromOf(ndiSource_);
		const QString name = ndiName_->text().trimmed();
		s.ndiName = (name.isEmpty() ? ndiName_->placeholderText() : name).toStdString();
	}
	external_.setSettings(s);
	multiView_->apply();
	QDialog::accept();
}

} // namespace goyo::ui
