// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/TitleEditor.h"

#include "core/Input.h"
#include "core/Studio.h"
#include "core/TitleDesign.h"
#include "core/TitlePresets.h"
#include "ui/DisplayWidget.h"
#include "ui/Theme.h"
#include "ui/TitleDesigner.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimeEdit>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace goyo::ui {

namespace {

namespace titles = core::titles;

// OBS 색(0xAABBGGRR) ↔ QColor
QColor toQColor(uint32_t abgr)
{
	return QColor(int(abgr & 0xFF), int((abgr >> 8) & 0xFF), int((abgr >> 16) & 0xFF), int((abgr >> 24) & 0xFF));
}

uint32_t fromQColor(const QColor &c)
{
	return (uint32_t(c.alpha()) << 24) | (uint32_t(c.blue()) << 16) | (uint32_t(c.green()) << 8) | uint32_t(c.red());
}

} // namespace

TitleEditor::TitleEditor(core::Studio &studio, core::Input *input, QWidget *parent)
	: QDialog(parent), studio_(studio), input_(input)
{
	setWindowTitle(QStringLiteral("Title Editor - %1").arg(QString::fromStdString(input->name())));
	resize(980, 560);
	original_ = input_->settings();
	working_ = obs_data_create();
	obs_data_apply(working_, original_);

	auto *root = new QHBoxLayout(this);
	root->setContentsMargins(14, 14, 14, 12);
	root->setSpacing(14);

	// ---- 왼쪽: 템플릿 목록 ----
	auto *left = new QVBoxLayout();
	left->addWidget(new QLabel(QStringLiteral("Template"), this));
	list_ = new QListWidget(this);
	list_->setObjectName(QStringLiteral("TitleList"));
	list_->setMinimumWidth(230);
	const QString current = QString::fromUtf8(obs_data_get_string(working_, "template"));
	int row = 0;
	if (titles::isCustom(working_))
		addChoice(QStringLiteral("Current Design"), original_); // 직접 만든 자막: 다른 것을 골라 보다 돌아올 수 있게
	for (const titles::TemplateInfo &t : titles::templates()) {
		if (current == QString::fromStdString(t.id))
			row = list_->count();
		OBSDataAutoRelease s = titles::defaultSettings(t.id);
		addChoice(QStringLiteral("%1\n%2").arg(QString::fromStdString(t.name), QString::fromStdString(t.description)), s);
	}
	for (const titles::Preset &p : titles::presets()) {
		OBSDataAutoRelease s = titles::designSettings(p.design);
		addChoice(QStringLiteral("%1\n%2").arg(QString::fromStdString(p.design.name), QString::fromStdString(p.description)), s);
	}
	for (const titles::UserTitle &t : titles::userTitles()) {
		OBSDataAutoRelease s = titles::designSettings(t.design);
		addChoice(QStringLiteral("%1\nMy Titles").arg(QString::fromStdString(t.design.name)), s);
	}
	list_->setCurrentRow(row);
	left->addWidget(list_, 1);
	left->addWidget(buildPresets());
	root->addLayout(left, 1);

	// ---- 오른쪽: 미리보기 + 필드 + 색 ----
	auto *right = new QVBoxLayout();
	right->setSpacing(10);
	preview_ = new DisplayWidget(core::VideoMonitor::Mode::Source, this);
	preview_->setFixedSize(640, 360);
	preview_->monitor().setInput(input_);
	right->addWidget(preview_, 0, Qt::AlignLeft);

	auto *fieldsBox = new QGroupBox(QStringLiteral("Text"), this);
	fieldsForm_ = new QFormLayout(fieldsBox);
	fieldsForm_->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	right->addWidget(fieldsBox);

	auto *colorsBox = new QGroupBox(QStringLiteral("Colour"), this);
	colorsBox_ = colorsBox;
	auto *colors = new QHBoxLayout(colorsBox);
	auto swatch = [this, colorsBox, colors](const QString &label, const char *key) {
		auto *b = new QPushButton(label, colorsBox);
		b->setProperty("colorKey", QString::fromLatin1(key));
		connect(b, &QPushButton::clicked, this, [this, b, key]() { pickColor(key, b); });
		colors->addWidget(b);
		return b;
	};
	accent_ = swatch(QStringLiteral("Accent"), "accent");
	accentText_ = swatch(QStringLiteral("Text on Accent"), "accent_text");
	bar_ = swatch(QStringLiteral("Bar"), "bar");
	barText_ = swatch(QStringLiteral("Text on Bar"), "bar_text");
	colors->addStretch(1);
	right->addWidget(colorsBox);
	auto *motion = new QHBoxLayout();
	motion->addWidget(buildAnimation(), 1);
	motion->addWidget(buildCountdown(), 1);
	right->addLayout(motion);

	auto *buttons = new QDialogButtonBox(this);
	QPushButton *design = buttons->addButton(QStringLiteral("Edit Design..."), QDialogButtonBox::ResetRole);
	design->setAutoDefault(false);
	design->setToolTip(QStringLiteral("Move, add and change text, rectangles and images"));
	connect(design, &QPushButton::clicked, this, &TitleEditor::editDesign);
	buttons->addButton(QStringLiteral("OK"), QDialogButtonBox::AcceptRole);
	buttons->addButton(QStringLiteral("Cancel"), QDialogButtonBox::RejectRole);
	connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	right->addStretch(1);
	right->addWidget(buttons);
	root->addLayout(right);

	connect(list_, &QListWidget::currentRowChanged, this, &TitleEditor::selectChoice);
	auto *timer = new QTimer(this);
	connect(timer, &QTimer::timeout, this, &TitleEditor::syncCountdown);
	timer->start(100);
	buildFields();
}

QWidget *TitleEditor::buildAnimation()
{
	using titles::Phase;
	auto *box = new QGroupBox(QStringLiteral("Animation"), this);
	auto *form = new QFormLayout(box);
	form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	showAgain_ = new QTimer(this);
	showAgain_->setSingleShot(true);
	connect(showAgain_, &QTimer::timeout, this, [this]() { titles::play(input_->content(), Phase::Rest); });
	const auto row = [&](Phase phase, const QString &label) {
		auto *edit = new MotionEdit(phase, false, box);
		auto *play = new QPushButton(QStringLiteral("▶"), box);
		play->setAutoDefault(false);
		play->setFixedWidth(34);
		play->setStyleSheet(QStringLiteral("padding: 0;"));
		play->setToolTip(phase == Phase::In ? QStringLiteral("TransitionIn") : QStringLiteral("TransitionOut"));
		connect(edit, &MotionEdit::edited, this, [this, phase, edit]() {
			titles::setMotion(working_, phase, edit->motion());
			apply();
		});
		connect(play, &QPushButton::clicked, this, [this, phase]() {
			showAgain_->stop();
			titles::play(input_->content(), phase);
			if (phase == Phase::Out)
				showAgain_->start(titles::totalMs(input_->content(), phase) + 700);
		});
		auto *h = new QHBoxLayout();
		h->addWidget(edit, 1);
		h->addWidget(play);
		form->addRow(label, h);
		return edit;
	};
	in_ = row(Phase::In, QStringLiteral("In"));
	out_ = row(Phase::Out, QStringLiteral("Out"));
	return box;
}

QWidget *TitleEditor::buildCountdown()
{
	auto *box = new QGroupBox(QStringLiteral("Countdown"), this);
	countdownBox_ = box;
	auto *form = new QFormLayout(box);
	form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	countdownKey_ = new QComboBox(box);
	countdownKey_->setToolTip(QStringLiteral("The text that shows the time"));
	form->addRow(QStringLiteral("Text"), countdownKey_);
	connect(countdownKey_, &QComboBox::activated, this, [this]() {
		core::Countdown::Settings s = core::Countdown::Settings::load(working_);
		s.key = countdownKey_->currentData().toString().toStdString();
		s.save(working_);
		apply();
	});
	auto *h = new QHBoxLayout();
	h->setSpacing(4);
	const auto button = [&](const QString &text, const QString &tip, void (core::Countdown::*action)(core::Input *)) {
		auto *b = new QPushButton(text, box);
		b->setAutoDefault(false);
		b->setFixedWidth(34);
		b->setStyleSheet(QStringLiteral("padding: 0;"));
		b->setToolTip(tip);
		connect(b, &QPushButton::clicked, this, [this, action]() {
			core::Countdown::Settings::load(working_).save(working_);
			apply();
			(studio_.countdown().*action)(input_);
			syncCountdown();
		});
		h->addWidget(b);
	};
	button(QStringLiteral("▶"), QStringLiteral("Start"), &core::Countdown::start);
	button(QStringLiteral("❚❚"), QStringLiteral("Pause / Resume"), &core::Countdown::pause);
	button(QStringLiteral("■"), QStringLiteral("Stop and reset"), &core::Countdown::stop);
	auto *settings = new QPushButton(QStringLiteral("Settings"), box);
	settings->setAutoDefault(false);
	connect(settings, &QPushButton::clicked, this, &TitleEditor::countdownSettings);
	h->addStretch(1);
	h->addWidget(settings);
	form->addRow(h);
	return box;
}

QWidget *TitleEditor::buildPresets()
{
	auto *box = new QWidget(this);
	auto *l = new QVBoxLayout(box);
	l->setContentsMargins(0, 4, 0, 0);
	l->addWidget(new QLabel(QStringLiteral("Presets"), box));
	presets_ = new QListWidget(box);
	presets_->setObjectName(QStringLiteral("PresetList"));
	presets_->setFixedHeight(170);
	presets_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	presets_->setDragDropMode(QAbstractItemView::InternalMove);
	presets_->setToolTip(QStringLiteral("Click to use the saved text. Drag to change the order"));
	l->addWidget(presets_);
	const auto button = [&](QHBoxLayout *row, const QString &text, const QString &tip, int stretch) {
		auto *b = new QPushButton(text, box);
		b->setAutoDefault(false);
		b->setToolTip(tip);
		b->setStyleSheet(QStringLiteral("padding-left: 4px; padding-right: 4px;"));
		row->addWidget(b, stretch);
		return b;
	};
	auto *row = new QHBoxLayout();
	row->setSpacing(4);
	QPushButton *add = button(row, QStringLiteral("+"), QStringLiteral("Save the text as a new preset"), 1);
	presetRemove_ = button(row, QStringLiteral("−"), QStringLiteral("Delete the selected preset"), 1);
	presetUpdate_ = button(row, QStringLiteral("Update"), QStringLiteral("Save the text to the selected preset"), 2);
	l->addLayout(row);
	row = new QHBoxLayout();
	row->setSpacing(4);
	presetClear_ = button(row, QStringLiteral("Clear"), QStringLiteral("Delete all presets"), 1);
	QPushButton *load = button(row, QStringLiteral("Import"), QStringLiteral("Add presets from a CSV file"), 1);
	presetExport_ = button(row, QStringLiteral("Export"), QStringLiteral("Save the presets as a CSV file"), 1);
	l->addLayout(row);

	const auto store = [this](const std::vector<titles::TextPreset> &list, int select) {
		titles::setTextPresets(working_, list);
		titles::setCurrentPreset(working_, select);
		refreshPresets(select);
		apply();
	};
	connect(presets_, &QListWidget::currentRowChanged, this, &TitleEditor::recallPreset);
	connect(presets_, &QListWidget::itemClicked, this, [this]() { recallPreset(presets_->currentRow()); }); // 고른 것을 다시 누름
	connect(presets_->model(), &QAbstractItemModel::rowsMoved, this, [this]() {
		const std::vector<titles::TextPreset> before = titles::textPresets(working_);
		std::vector<titles::TextPreset> list;
		for (int i = 0; i < presets_->count(); ++i)
			list.push_back(before[size_t(presets_->item(i)->data(Qt::UserRole).toInt())]);
		titles::setTextPresets(working_, list);
		titles::setCurrentPreset(working_, presets_->currentRow());
		apply();
		// 옮기기가 끝난 뒤에 번호를 다시 매긴다
		QTimer::singleShot(0, this, [this]() { refreshPresets(titles::currentPreset(working_)); });
	});
	connect(add, &QPushButton::clicked, this, [this, store]() {
		std::vector<titles::TextPreset> list = titles::textPresets(working_);
		list.push_back(titles::presetFrom(working_));
		store(list, int(list.size()) - 1);
	});
	connect(presetUpdate_, &QPushButton::clicked, this, [this, store]() {
		std::vector<titles::TextPreset> list = titles::textPresets(working_);
		const int i = presets_->currentRow();
		if (i < 0)
			return;
		list[size_t(i)] = titles::presetFrom(working_);
		store(list, i);
	});
	connect(presetRemove_, &QPushButton::clicked, this, [this, store]() {
		std::vector<titles::TextPreset> list = titles::textPresets(working_);
		const int i = presets_->currentRow();
		if (i < 0)
			return;
		list.erase(list.begin() + i);
		store(list, -1); // 방송 중인 글자는 바꾸지 않는다
	});
	connect(presetClear_, &QPushButton::clicked, this, [this, store]() {
		if (QMessageBox::question(this, windowTitle(), QStringLiteral("Delete all presets of this title?")) == QMessageBox::Yes)
			store({}, -1);
	});
	connect(load, &QPushButton::clicked, this, &TitleEditor::importPresets);
	connect(presetExport_, &QPushButton::clicked, this, &TitleEditor::exportPresets);
	return box;
}

void TitleEditor::refreshPresets(int select)
{
	const QSignalBlocker block(presets_);
	presets_->clear();
	const std::vector<titles::TextPreset> list = titles::textPresets(working_);
	const std::vector<titles::Field> fields = titles::fieldsOf(working_);
	for (int i = 0; i < int(list.size()); ++i) {
		auto *item = new QListWidgetItem(
			QStringLiteral("%1  %2").arg(i + 1).arg(QString::fromStdString(titles::presetLabel(list[size_t(i)], fields))), presets_);
		item->setData(Qt::UserRole, i);
		item->setFlags(item->flags() & ~Qt::ItemIsDropEnabled);
	}
	presets_->setCurrentRow(select < int(list.size()) ? select : -1);
	const bool have = presets_->currentRow() >= 0;
	presetRemove_->setEnabled(have);
	presetUpdate_->setEnabled(have);
	presetClear_->setEnabled(!list.empty());
	presetExport_->setEnabled(!list.empty());
}

void TitleEditor::recallPreset(int row)
{
	const std::vector<titles::TextPreset> list = titles::textPresets(working_);
	const bool have = row >= 0 && row < int(list.size());
	presetRemove_->setEnabled(have);
	presetUpdate_->setEnabled(have);
	if (!have)
		return;
	titles::applyPreset(working_, list[size_t(row)],
			    studio_.countdown().currentMs(input_) >= 0 ? core::Countdown::Settings::load(working_).key : std::string());
	titles::setCurrentPreset(working_, row);
	for (const titles::Field &f : titles::fieldsOf(working_))
		showField(f.key);
	apply();
}

void TitleEditor::importPresets()
{
	const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("Import Presets"),
							  QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation),
							  QStringLiteral("CSV (*.csv *.txt)"));
	if (path.isEmpty())
		return;
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly)) {
		QMessageBox::warning(this, windowTitle(), QStringLiteral("Unable to read the file."));
		return;
	}
	const std::vector<titles::TextPreset> add =
		titles::presetsFromCsv(file.read(32 * 1024 * 1024).toStdString(), titles::fieldsOf(working_));
	if (add.empty()) {
		QMessageBox::information(this, windowTitle(), QStringLiteral("The file has no text to import."));
		return;
	}
	std::vector<titles::TextPreset> list = titles::textPresets(working_);
	list.insert(list.end(), add.begin(), add.end());
	titles::setTextPresets(working_, list);
	refreshPresets(titles::currentPreset(working_));
	apply();
}

void TitleEditor::exportPresets()
{
	QString path = QFileDialog::getSaveFileName(
		this, QStringLiteral("Export Presets"),
		QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + QLatin1Char('/') +
			QString::fromStdString(input_->name()).replace(QLatin1Char('/'), QLatin1Char('-')) + QStringLiteral(".csv"),
		QStringLiteral("CSV (*.csv)"));
	if (path.isEmpty())
		return;
	const QByteArray csv = QByteArray::fromStdString(titles::presetsToCsv(titles::textPresets(working_), titles::fieldsOf(working_)));
	QSaveFile file(path);
	if (!file.open(QIODevice::WriteOnly) || file.write(csv) != csv.size() || !file.commit())
		QMessageBox::warning(this, windowTitle(), QStringLiteral("Unable to save the file."));
}

void TitleEditor::countdownSettings()
{
	using core::Countdown;
	Countdown::Settings s = Countdown::Settings::load(working_);
	Countdown &cd = studio_.countdown();
	QDialog dlg(this);
	dlg.setObjectName(QStringLiteral("CountdownSettings"));
	dlg.setWindowTitle(QStringLiteral("Countdown Settings"));
	auto *root = new QVBoxLayout(&dlg);
	auto *form = new QFormLayout();
	form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
	form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	const auto time = [&dlg](int64_t ms) {
		auto *t = new QTimeEdit(QTime::fromMSecsSinceStartOfDay(int(std::clamp<int64_t>(ms, 0, 86399000))), &dlg);
		t->setDisplayFormat(QStringLiteral("HH:mm:ss"));
		t->setMinimumWidth(170);
		return t;
	};
	auto *duration = time(s.durationMs);
	auto *stop = time(s.stopMs);
	auto *stopLabel = new QLabel(&dlg);
	auto *format = new QComboBox(&dlg);
	for (int i = 0; i < Countdown::kFormatCount; ++i)
		format->addItem(QString::fromUtf8(Countdown::formatLabel(Countdown::Format(i))));
	format->setCurrentIndex(int(s.format));
	auto *reverse = new QCheckBox(QStringLiteral("Reverse"), &dlg);
	reverse->setChecked(s.reverse);
	reverse->setToolTip(QStringLiteral("Count up"));
	auto *zero = new QCheckBox(QStringLiteral("Display 00:00:00 when Stopped"), &dlg);
	zero->setChecked(s.zeroWhenStopped);
	const int64_t now = cd.currentMs(input_);
	auto *current = time(std::max<int64_t>(0, (now + 999) / 1000 * 1000));
	const QTime shown = current->time();
	current->setEnabled(now >= 0); // 시작한 뒤에만
	form->addRow(QStringLiteral("Duration"), duration);
	form->addRow(stopLabel, stop);
	form->addRow(QStringLiteral("Display Format"), format);
	form->addRow(QString(), reverse);
	form->addRow(QString(), zero);
	form->addRow(QStringLiteral("Current Time"), current);
	root->addLayout(form);
	const auto name = [stopLabel, reverse]() {
		stopLabel->setText(reverse->isChecked() ? QStringLiteral("Start Time") : QStringLiteral("Stop Time"));
	};
	connect(reverse, &QCheckBox::toggled, &dlg, name);
	name();
	auto *buttons = new QDialogButtonBox(&dlg);
	buttons->addButton(QStringLiteral("OK"), QDialogButtonBox::AcceptRole);
	buttons->addButton(QStringLiteral("Cancel"), QDialogButtonBox::RejectRole);
	connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
	root->addWidget(buttons);
	if (dlg.exec() != QDialog::Accepted)
		return;
	s.durationMs = duration->time().msecsSinceStartOfDay();
	s.stopMs = stop->time().msecsSinceStartOfDay();
	s.format = Countdown::Format(format->currentIndex());
	s.reverse = reverse->isChecked();
	s.zeroWhenStopped = zero->isChecked();
	s.save(working_);
	apply();
	if (current->time() != shown)
		cd.setCurrentMs(input_, current->time().msecsSinceStartOfDay());
	cd.settingsChanged(input_);
	syncCountdown();
}

void TitleEditor::syncCountdown()
{
	const std::string key = core::Countdown::Settings::load(working_).key;
	OBSDataAutoRelease live = input_->settings();
	const std::string text = titles::fieldText(live, key);
	if (key.empty() || text == titles::fieldText(working_, key))
		return;
	titles::setFieldText(working_, key, text);
	showField(key);
}

void TitleEditor::showField(const std::string &key)
{
	const std::string text = titles::fieldText(working_, key);
	building_ = true;
	const std::vector<titles::Field> fields = titles::fieldsOf(working_);
	for (size_t i = 0; i < fields.size() && i < size_t(fieldEdits_.size()); ++i) {
		if (fields[i].key != key)
			continue;
		if (auto *area = qobject_cast<QPlainTextEdit *>(fieldEdits_[qsizetype(i)]))
			area->setPlainText(QString::fromStdString(text));
		else if (auto *line = qobject_cast<QLineEdit *>(fieldEdits_[qsizetype(i)]))
			line->setText(QString::fromStdString(text));
	}
	building_ = false;
}

TitleEditor::~TitleEditor()
{
	if (showAgain_->isActive())
		titles::play(input_->content(), titles::Phase::Rest);
	preview_->monitor().setInput(nullptr);
}

void TitleEditor::addChoice(const QString &text, obs_data_t *settings)
{
	auto *item = new QListWidgetItem(text, list_);
	item->setSizeHint(QSize(220, 52));
	choices_.emplace_back(settings);
}

void TitleEditor::selectChoice(int row)
{
	if (row < 0)
		return;
	// 고른 것의 처음 설정에서 시작한다. 기본 템플릿끼리는 같은 키의 글자를 옮긴다 (직접 만든 자막의 키는 디자인마다 뜻이 다르다)
	OBSDataAutoRelease next = obs_data_create();
	obs_data_apply(next, choices_[size_t(row)]);
	const bool custom = titles::isCustom(next);
	for (const titles::Field &f : titles::fieldsOf(next))
		if (!custom && !titles::isCustom(working_) && obs_data_has_user_value(working_, ("f_" + f.key).c_str()))
			titles::setFieldText(next, f.key, titles::fieldText(working_, f.key));
	if (!custom && !titles::isCustom(working_))
		for (const titles::Phase phase : {titles::Phase::In, titles::Phase::Out})
			titles::setMotion(next, phase, titles::motionOf(working_, phase));
	// 저장한 글자 묶음은 자막을 바꿔도 그대로 둔다
	titles::setTextPresets(next, titles::textPresets(working_));
	titles::setCurrentPreset(next, -1);
	studio_.countdown().forgetInput(input_); // 새 자막의 다른 글자에 시간을 쓰지 않게
	working_ = obs_data_create();
	obs_data_apply(working_, next);
	buildFields();
	apply();
}

void TitleEditor::editDesign()
{
	TitleDesigner dlg(titles::designOf(working_), TitleDesigner::Mode::Input, this);
	if (dlg.exec() != QDialog::Accepted)
		return;
	const core::Countdown::Settings countdown = core::Countdown::Settings::load(working_);
	const bool counting = obs_data_has_user_value(working_, "cd_ms");
	const std::vector<titles::TextPreset> presets = titles::textPresets(working_);
	const int preset = titles::currentPreset(working_);
	working_ = titles::designSettings(dlg.design());
	titles::setTextPresets(working_, presets);
	titles::setCurrentPreset(working_, preset);
	if (counting)
		countdown.save(working_);
	{
		const QSignalBlocker block(list_); // 이제 목록의 어느 것과도 다르다
		list_->setCurrentRow(-1);
	}
	buildFields();
	apply();
}

void TitleEditor::buildFields()
{
	building_ = true;
	while (fieldsForm_->rowCount() > 0)
		fieldsForm_->removeRow(0);
	fieldEdits_.clear();
	const bool custom = titles::isCustom(working_);
	colorsBox_->setVisible(!custom); // 직접 만든 자막의 색은 Edit Design에서
	for (const titles::Field &f : titles::fieldsOf(working_)) {
		QWidget *edit = titleFieldEdit(
			custom, QString::fromStdString(titles::fieldText(working_, f.key)),
			[this, key = f.key](const QString &text) {
				if (building_)
					return;
				titles::setFieldText(working_, key, text.toStdString());
				apply();
			},
			this);
		if (auto *line = qobject_cast<QLineEdit *>(edit))
			line->setPlaceholderText(QString::fromStdString(f.defaultText));
		fieldsForm_->addRow(QString::fromStdString(f.label), edit);
		fieldEdits_ << edit;
	}
	refreshSwatch(accent_, uint32_t(obs_data_get_int(working_, "accent")));
	refreshSwatch(accentText_, uint32_t(obs_data_get_int(working_, "accent_text")));
	refreshSwatch(bar_, uint32_t(obs_data_get_int(working_, "bar")));
	refreshSwatch(barText_, uint32_t(obs_data_get_int(working_, "bar_text")));
	in_->setMotion(titles::motionOf(working_, titles::Phase::In));
	out_->setMotion(titles::motionOf(working_, titles::Phase::Out));
	countdownKey_->clear();
	for (const titles::Field &f : titles::fieldsOf(working_))
		countdownKey_->addItem(QString::fromStdString(f.label), QString::fromStdString(f.key));
	countdownKey_->setCurrentIndex(countdownKey_->findData(QString::fromStdString(core::Countdown::Settings::load(working_).key)));
	countdownBox_->setEnabled(countdownKey_->count() > 0);
	refreshPresets(titles::currentPreset(working_));
	if (!fieldEdits_.isEmpty())
		fieldEdits_.front()->setFocus();
	building_ = false;
}

void TitleEditor::refreshSwatch(QPushButton *button, uint32_t abgr)
{
	const QColor c = toQColor(abgr);
	const QColor fg = qGray(c.rgb()) > 150 ? QColor(20, 20, 26) : QColor(255, 255, 255);
	button->setStyleSheet(QStringLiteral("QPushButton { background-color: %1; color: %2; border: 1px solid #607081;"
					     " border-radius: 2px; padding: 5px 12px; }")
				      .arg(c.name(QColor::HexRgb), fg.name()));
}

void TitleEditor::pickColor(const char *key, QPushButton *button)
{
	const uint32_t before = uint32_t(obs_data_get_int(working_, key));
	const QColor chosen = QColorDialog::getColor(toQColor(before), this, button->text(),
						     QColorDialog::ShowAlphaChannel);
	if (!chosen.isValid())
		return;
	obs_data_set_int(working_, key, fromQColor(chosen));
	refreshSwatch(button, fromQColor(chosen));
	apply();
}

void TitleEditor::apply()
{
	input_->updateSettings(working_);
}

void TitleEditor::accept()
{
	apply();
	QDialog::accept();
}

void TitleEditor::reject()
{
	// 취소: 열기 전 설정으로 되돌린다 (템플릿이 바뀌었으면 장면도 다시 만들어짐)
	input_->resetSettings(original_);
	QDialog::reject();
}

} // namespace goyo::ui
