// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/SettingsDialog.h"
#include "ui/VideoFormats.h"

#include "core/ObsCore.h"
#include "core/Outputs.h"
#include "core/SecretStore.h"
#include "core/Studio.h"
#include "core/Updater.h"
#include "core/WebController.h"
#include "ui/OutputDialogs.h"
#include "ui/Prefs.h"
#include "ui/ShortcutDialog.h"
#include "ui/VmixWidgets.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QGridLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <obs.h>

namespace goyo::ui {

namespace {

QLabel *note(const QString &text, QWidget *parent)
{
	auto *l = new QLabel(text, parent);
	l->setObjectName(QStringLiteral("DialogHelp"));
	l->setWordWrap(true);
	return l;
}

} // namespace

SettingsDialog::SettingsDialog(core::Studio &studio, Hooks hooks, QWidget *parent)
	: QDialog(parent),
	  studio_(studio),
	  hooks_(std::move(hooks))
{
	setWindowTitle(QStringLiteral("Settings"));
	resize(860, 640);
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(0, 0, 0, 0);
	root->setSpacing(0);
	tabs_ = new TabPages(this);
	root->addWidget(tabs_, 1);

	buildDisplay(tabs_->addPage(QStringLiteral("Display")));
	buildOptions(tabs_->addPage(QStringLiteral("Options")));
	embed(tabs_->addPage(QStringLiteral("Recording")), new RecordSettingsDialog(studio_.outputs(), this));
	embed(tabs_->addPage(QStringLiteral("External Output / NDI")), new ExternalOutputDialog(studio_, this));
	buildAudio(tabs_->addPage(QStringLiteral("Audio")));
	buildAudioOutputs(tabs_->addPage(QStringLiteral("Audio Outputs")));
	buildWeb(tabs_->addPage(QStringLiteral("Web Controller")));
	buildShortcuts(tabs_->addPage(QStringLiteral("Shortcuts")));
	buildAlerts(tabs_->addPage(QStringLiteral("Alerts")));
	buildAbout(tabs_->addPage(QStringLiteral("About")));

	// ---- 왼쪽 아래: Import · Export · Default ----
	auto *fl = new QHBoxLayout(tabs_->leftFooter());
	fl->setContentsMargins(5, 8, 5, 8);
	fl->setSpacing(4);
	const auto foot = [&](const QString &text) {
		auto *b = new QPushButton(text, tabs_->leftFooter());
		b->setAutoDefault(false);
		b->setObjectName(QStringLiteral("SettingsSide"));
		b->setFixedHeight(28);
		fl->addWidget(b);
		return b;
	};
	const QString filter = QStringLiteral("Settings (*.json)");
	connect(foot(QStringLiteral("Import")), &QPushButton::clicked, this, [this, filter]() {
		const QString file = QFileDialog::getOpenFileName(this, QStringLiteral("Import"), {}, filter);
		if (file.isEmpty())
			return;
		if (!prefs::importFrom(file)) {
			QMessageBox::warning(this, windowTitle(), QStringLiteral("This is not a settings file."));
			return;
		}
		emit replaced();
		reject();
	});
	connect(foot(QStringLiteral("Export")), &QPushButton::clicked, this, [this, filter]() {
		const QString file = QFileDialog::getSaveFileName(this, QStringLiteral("Export"), QStringLiteral("Settings.json"), filter);
		if (!file.isEmpty() && !prefs::exportTo(file))
			QMessageBox::warning(this, windowTitle(), QStringLiteral("Unable to save the file."));
	});
	connect(foot(QStringLiteral("Default")), &QPushButton::clicked, this, [this]() {
		if (!askConfirm(this, windowTitle(), QStringLiteral("Restore all settings to the defaults?"), QStringLiteral("Default")))
			return;
		prefs::reset();
		emit replaced();
		reject();
	});

	auto *bar = new QWidget(this);
	bar->setObjectName(QStringLiteral("VBottomBar"));
	bar->setAttribute(Qt::WA_StyledBackground);
	auto *bl = new QHBoxLayout(bar);
	bl->setContentsMargins(12, 8, 12, 8);
	bl->addStretch(1);
	auto *ok = new QPushButton(QStringLiteral("OK"), bar);
	auto *cancel = new QPushButton(QStringLiteral("Cancel"), bar);
	for (QPushButton *b : {ok, cancel})
		b->setObjectName(QStringLiteral("AudioClose"));
	ok->setFixedSize(100, 32);
	cancel->setFixedSize(100, 32);
	ok->setDefault(true);
	bl->addWidget(ok);
	bl->addWidget(cancel);
	root->addWidget(bar);
	connect(ok, &QPushButton::clicked, this, &SettingsDialog::accept);
	connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
}

void SettingsDialog::showTab(int index)
{
	tabs_->setCurrent(index);
}

QGridLayout *SettingsDialog::grid(QWidget *page)
{
	auto *g = new QGridLayout(page);
	g->setContentsMargins(20, 18, 20, 18);
	g->setVerticalSpacing(8);
	g->setHorizontalSpacing(12);
	g->setColumnStretch(1, 1);
	return g;
}

void SettingsDialog::embed(QWidget *page, QDialog *dialog)
{
	auto *v = new QVBoxLayout(page);
	v->setContentsMargins(4, 4, 4, 4);
	dialog->setParent(page, Qt::Widget);
	if (auto *buttons = dialog->findChild<QDialogButtonBox *>())
		buttons->hide();
	v->addWidget(dialog);
	v->addStretch(1);
	dialog->show();
	embedded_.push_back(dialog);
}

// ---------------------------------------------------------------- Display

void SettingsDialog::buildDisplay(QWidget *page)
{
	QGridLayout *g = grid(page);
	int r = 0;
	const auto add = [&](const QString &name, QWidget *w, Qt::Alignment align = {}) {
		g->addWidget(fieldLabel(name, page), r, 0);
		g->addWidget(w, r++, 1, align);
	};
	for (const bool preview : {true, false}) {
		auto *c = new ColourButton(page);
		c->setFixedSize(60, 22);
		c->setColour(preview ? prefs::previewColour() : prefs::outputColour());
		add(preview ? QStringLiteral("Preview Colour") : QStringLiteral("Output Colour"), c, Qt::AlignLeft);
		apply_.push_back([c, preview]() {
			prefs::setValue(preview ? "display/previewColour" : "display/outputColour", c->colour().name());
		});
	}

	auto *rate = new QComboBox(page);
	auto *size = new QComboBox(page);
	const core::VideoSettings now = core::VideoSettings::load();
	for (const auto &[w, h] : formats::kSizes) {
		size->addItem(formats::sizeText(w, h), QSize(int(w), int(h)));
		if (w == now.baseWidth && h == now.baseHeight)
			size->setCurrentIndex(size->count() - 1);
	}
	// 인터레이스(i)는 1920x1080에만 있다. 목록 값 = formats::kRates의 번호
	const auto fillRates = [rate, size, now]() {
		const QVariant keep = rate->currentData();
		const QSize s = size->currentData().toSize();
		rate->clear();
		int want = -1;
		for (int i = 0; i < int(std::size(formats::kRates)); ++i) {
			const formats::Rate &f = formats::kRates[i];
			core::VideoSettings v;
			if (!formats::make(uint32_t(s.width()), uint32_t(s.height()), f, v))
				continue;
			rate->addItem(QString::fromLatin1(f.label), i);
			if (keep.isValid() ? keep.toInt() == i : f.num == now.fpsNum && f.den == now.fpsDen && f.interlaced == now.interlaced)
				want = rate->count() - 1;
		}
		if (want < 0 && keep.isValid()) { // 59.94i에서 4K로 바꾸면 59.94p
			const formats::Rate &old = formats::kRates[keep.toInt()];
			for (int i = 0; i < rate->count(); ++i)
				if (formats::kRates[rate->itemData(i).toInt()].num == old.num && formats::kRates[rate->itemData(i).toInt()].den == old.den)
					want = i;
		}
		rate->setCurrentIndex(std::max(0, want));
	};
	fillRates();
	connect(size, &QComboBox::currentIndexChanged, rate, fillRates);
	add(QStringLiteral("Master Frame Rate"), rate);
	add(QStringLiteral("Output Size"), size);
	const bool busy = studio_.videoInUse();
	rate->setEnabled(!busy);
	size->setEnabled(!busy);
	g->addWidget(note(busy ? QStringLiteral("Stop Recording, Streaming, MultiCorder, DeckLink and NDI to change the Master Frame Rate and Output Size.")
			       : QStringLiteral("All inputs are converted to this frame rate and size. Match the frame rate to your cameras. "
						"Changing the Output Size reloads the inputs. 50i, 59.94i and 60i send NDI as interlaced; "
						"recordings and streams are progressive."),
			  page),
		     r++, 1);
	// 저장만 한다. 적용은 창이 닫힌 뒤 MainWindow::applyVideoSettings
	apply_.push_back([rate, size, now]() {
		core::VideoSettings v = now;
		const QSize s = size->currentData().toSize();
		formats::make(uint32_t(s.width()), uint32_t(s.height()), formats::kRates[rate->currentData().toInt()], v);
		if (!(v == now))
			v.save();
	});

	auto *input = new QComboBox(page);
	for (const auto &[label, w] : {std::pair{"Small", 210}, {"Normal", 260}, {"Large", 320}, {"Extra Large", 400}})
		input->addItem(QString::fromLatin1(label), w);
	input->setCurrentIndex(std::max(0, input->findData(prefs::value("display/inputSize", 260).toInt())));
	add(QStringLiteral("Input Size"), input);
	apply_.push_back([input]() { prefs::setValue("display/inputSize", input->currentData()); });
	g->setRowStretch(r, 1);
}

// ---------------------------------------------------------------- Options

void SettingsDialog::buildOptions(QWidget *page)
{
	auto *v = new QVBoxLayout(page);
	v->setContentsMargins(20, 14, 20, 14);
	v->setSpacing(7);
	const auto check = [this](const prefs::Flag &f, QWidget *parent) {
		auto *c = new QCheckBox(QString::fromLatin1(f.label), parent);
		c->setChecked(prefs::flag(f));
		apply_.push_back([c, &f]() { prefs::setFlag(f, c->isChecked()); });
		return c;
	};
	static const prefs::Flag *const flags[] = {
		&prefs::kStartMaximised, &prefs::kStartFullscreen, &prefs::kStartExternal,     &prefs::kRememberWindow,
		&prefs::kConfirmRecord,	 &prefs::kConfirmExternal, &prefs::kConfirmStream,     &prefs::kConfirmMultiCorder,
		&prefs::kConfirmClose};
	for (const prefs::Flag *f : flags)
		v->addWidget(check(*f, page));
	auto *box = new QGroupBox(QStringLiteral("Transition Display"), page);
	auto *bg = new QGridLayout(box);
	static const prefs::Flag *const shown[] = {&prefs::kShowQuickPlay, &prefs::kShowTransitions, &prefs::kShowFtb,
						   &prefs::kShowOverlay,   &prefs::kShowTBar,	      &prefs::kShowClocks};
	for (int i = 0; i < 6; ++i)
		bg->addWidget(check(*shown[i], box), i / 3, i % 3);
	v->addWidget(box);

	auto *g = new QGridLayout();
	g->setColumnStretch(1, 1);
	core::Switcher &sw = studio_.switcher();
	auto *effect = new QComboBox(page);
	fillEffects(effect, sw.quickSlot().effect, true, true);
	auto *ms = new QSpinBox(page);
	auto *ftb = new QSpinBox(page);
	for (QSpinBox *s : {ms, ftb}) {
		s->setRange(1, 60000);
		s->setSingleStep(100);
		s->setSuffix(QStringLiteral(" ms"));
	}
	ms->setValue(sw.quickSlot().ms);
	ftb->setValue(sw.fadeToBlackMs());
	g->addWidget(fieldLabel(QStringLiteral("QuickPlay Transition"), page), 0, 0);
	g->addWidget(effect, 0, 1);
	g->addWidget(fieldLabel(QStringLiteral("QuickPlay Duration"), page), 1, 0);
	g->addWidget(ms, 1, 1);
	g->addWidget(fieldLabel(QStringLiteral("Fade To Black Duration"), page), 2, 0);
	g->addWidget(ftb, 2, 1);
	v->addLayout(g);
	apply_.push_back([&sw, effect, ms, ftb]() {
		sw.setQuickSlot({core::TransitionEffect(effect->currentData().toInt()), ms->value()});
		sw.setFadeToBlackMs(ftb->value());
	});
	v->addWidget(check(prefs::kPreviewQuickPlay, page));
	v->addStretch(1);
}

// ---------------------------------------------------------------- Audio

void SettingsDialog::buildAudio(QWidget *page)
{
	QGridLayout *g = grid(page);
	int r = 0;
	const auto check = [this, page](const prefs::Flag &f) {
		auto *c = new QCheckBox(QString::fromLatin1(f.label), page);
		c->setChecked(prefs::flag(f));
		apply_.push_back([c, &f]() { prefs::setFlag(f, c->isChecked()); });
		return c;
	};
	for (const prefs::Flag *f : {&prefs::kAutoMix, &prefs::kInputMeters, &prefs::kMixerCategory, &prefs::kMixerNoWheel, &prefs::kFtbAudio})
		g->addWidget(check(*f), r++, 1);
	const auto spin = [page](int value) {
		auto *s = new QSpinBox(page);
		s->setRange(0, 1000);
		s->setSingleStep(5);
		s->setSuffix(QStringLiteral(" ms"));
		s->setValue(value);
		s->setFixedWidth(160);
		return s;
	};
	const auto head = [page](const QString &text) { return fieldLabel(text, page); };
	g->setRowMinimumHeight(r++, 8);
	auto *input = spin(prefs::value("options/inputDelay", 0).toInt());
	g->addWidget(head(QStringLiteral("Default Input Audio Delay")), r, 0);
	g->addWidget(input, r++, 1, Qt::AlignLeft);
	g->addWidget(note(QStringLiteral("Only for inputs added from now on."), page), r++, 1);
	g->addWidget(head(QStringLiteral("Default Input Solo Mode")), r, 0);
	g->addWidget(check(prefs::kSoloPfl), r++, 1);
	g->setRowMinimumHeight(r++, 8);
	auto *delay = spin(studio_.audio().syncOffsetMs());
	g->addWidget(head(QStringLiteral("Audio Delay")), r, 0);
	auto *automatic = new QCheckBox(QStringLiteral("Auto"), page);
	auto *line = new QHBoxLayout;
	line->setSpacing(12);
	line->addWidget(delay);
	line->addWidget(automatic);
	line->addStretch(1);
	g->addLayout(line, r++, 1);
	connect(automatic, &QCheckBox::toggled, delay, [delay](bool on) {
		delay->setEnabled(!on);
		if (on)
			delay->setValue(core::AudioMixer::autoSyncOffsetMs());
	});
	automatic->setChecked(studio_.audio().isSyncAuto());
	g->addWidget(note(QStringLiteral("Delays the audio of every input so it matches the picture. Auto follows the Master Frame Rate and delays cameras one frame less. "
					 "Untick it to set your own: increase if audio is earlier than video, decrease if it is later."),
			  page),
		     r++, 1);
	g->setRowStretch(r, 1);
	apply_.push_back([this, input, delay, automatic]() {
		prefs::setValue("options/inputDelay", input->value());
		if (automatic->isChecked())
			studio_.setAudioSyncAuto();
		else
			studio_.setAudioSyncOffsetMs(delay->value());
	});
}

void SettingsDialog::buildAudioOutputs(QWidget *page)
{
	QGridLayout *g = grid(page);
	// bus: 0 = MASTER, -1 = 헤드폰, 1 = A …
	std::vector<std::pair<QString, int>> rows = {{QStringLiteral("Master Output"), 0}, {QStringLiteral("Headphones"), -1}};
	for (int bus = 1; bus < core::AudioMixer::kBusCount; ++bus)
		rows.emplace_back(QString(QLatin1Char(core::AudioMixer::busLetter(bus))), bus);
	const auto devices = core::BusOutput::devices();
	int r = 0;
	for (const auto &[name, bus] : rows) {
		if (bus == 1)
			g->setRowMinimumHeight(r++, 14);
		auto *c = new QComboBox(page);
		c->addItem(QStringLiteral("None"), QString());
		if (bus > 0) // 장치로 내보내지 않고 버스만 켜기
			c->addItem(QStringLiteral("Enabled"), QString::fromLatin1(prefs::kBusEnabled));
		for (const auto &d : devices)
			c->addItem(QString::fromStdString(d.name), QString::fromStdString(d.id));
		core::AudioMixer &a = studio_.audio();
		QString now = QString::fromStdString(bus < 0 ? a.monitoringDeviceId() : a.busOutput(bus).deviceId());
		if (bus > 0 && now.isEmpty() && hooks_.busEnabled(bus))
			now = QString::fromLatin1(prefs::kBusEnabled);
		if (c->findData(now) < 0)
			c->addItem(QStringLiteral("(not connected)"), now);
		c->setCurrentIndex(c->findData(now));
		g->addWidget(fieldLabel(name, page), r, 0);
		g->addWidget(c, r++, 1);
		apply_.push_back([this, c, bus = bus, now]() {
			const QString id = c->currentData().toString();
			if (id != now)
				hooks_.setAudioDevice(bus, id.isEmpty() ? QString() : c->currentText(), id);
		});
	}
	g->addWidget(note(QStringLiteral("Headphones plays Master, or only the inputs with Solo enabled. If Master Output and Headphones use "
					 "the same device, only Headphones is heard. A to D are separate mixes: select the inputs with the "
					 "bus buttons of the Audio Mixer (right click A or B for C and D)."),
			  page),
		     r++, 1);
	g->setRowMinimumHeight(r++, 14);
	auto *def = new QComboBox(page);
	for (int bus = 0; bus < core::AudioMixer::kBusCount; ++bus)
		def->addItem(bus == 0 ? QStringLiteral("Master") : QString(QLatin1Char(core::AudioMixer::busLetter(bus))), 1 << bus);
	def->setCurrentIndex(std::max(0, def->findData(prefs::value("options/defaultBus", int(core::Input::BusMaster)).toInt())));
	g->addWidget(fieldLabel(QStringLiteral("Default Bus for New Inputs"), page), r, 0);
	g->addWidget(def, r++, 1);
	apply_.push_back([def]() { prefs::setValue("options/defaultBus", def->currentData()); });
	g->setRowStretch(r, 1);
}

// ---------------------------------------------------------------- Web Controller

void SettingsDialog::buildWeb(QWidget *page)
{
	QGridLayout *g = grid(page);
	auto *on = new QCheckBox(QStringLiteral("Enabled"), page);
	on->setChecked(prefs::flag(prefs::kWebEnabled));
	auto *port = new QSpinBox(page);
	port->setRange(1024, 65535);
	port->setValue(prefs::value("web/port", 8088).toInt());
	auto *user = new QLineEdit(prefs::value("web/user", QStringLiteral("admin")).toString(), page);
	auto *password = new QLineEdit(page);
	password->setEchoMode(QLineEdit::Password);
	const bool saved = core::secret::exists(core::WebController::kSecretKey);
	password->setPlaceholderText(saved ? QStringLiteral("(saved)") : QStringLiteral("None"));
	auto *clear = new QCheckBox(QStringLiteral("Remove the saved password"), page);
	clear->setVisible(saved);
	auto *address = new QLabel(page);
	address->setTextInteractionFlags(Qt::TextSelectableByMouse);
	const auto show = [address, port]() {
		address->setText(core::WebController::addresses(port->value()).join(QLatin1Char('\n')));
	};
	show();
	connect(port, &QSpinBox::valueChanged, address, show);
	g->addWidget(on, 0, 1);
	g->addWidget(fieldLabel(QStringLiteral("Port"), page), 1, 0);
	g->addWidget(port, 1, 1);
	g->addWidget(fieldLabel(QStringLiteral("Username"), page), 2, 0);
	g->addWidget(user, 2, 1);
	g->addWidget(fieldLabel(QStringLiteral("Password"), page), 3, 0);
	g->addWidget(password, 3, 1);
	g->addWidget(clear, 4, 1);
	g->addWidget(fieldLabel(QStringLiteral("Web Site Address"), page), 5, 0, Qt::AlignTop);
	g->addWidget(address, 5, 1);
	g->addWidget(note(QStringLiteral("Open the address on a phone, tablet or computer on the same network to control the production. "
					 "/tally/1 turns the phone into a tally light for input 1.\n"
					 "Without a password, anyone on the same network can control this program."),
			  page),
		     6, 1);
	g->setRowStretch(7, 1);
	apply_.push_back([this, on, port, user, password, clear]() {
		std::string error;
		if (!password->text().isEmpty())
			core::secret::store(core::WebController::kSecretKey, password->text().toStdString(), error);
		else if (clear->isChecked())
			core::secret::remove(core::WebController::kSecretKey, error);
		if (!error.empty())
			QMessageBox::warning(this, QStringLiteral("Web Controller"), QString::fromStdString(error));
		prefs::setFlag(prefs::kWebEnabled, on->isChecked());
		prefs::setValue("web/port", port->value());
		prefs::setValue("web/user", user->text().trimmed());
	});
}

// ---------------------------------------------------------------- Shortcuts

void SettingsDialog::buildShortcuts(QWidget *page)
{
	auto *g = new QGridLayout(page);
	g->setContentsMargins(10, 12, 10, 12);
	auto *t = new QTableWidget(0, 5, page);
	t->setHorizontalHeaderLabels({QStringLiteral("Key"), QStringLiteral("Function"), QStringLiteral("Value"), QStringLiteral("Input"),
				      QStringLiteral("Title")});
	t->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
	t->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
	t->verticalHeader()->hide();
	t->verticalHeader()->setDefaultSectionSize(22);
	for (int c = 0; const int w : {100, 170, 90, 120})
		t->setColumnWidth(c++, w);
	t->setEditTriggers(QAbstractItemView::NoEditTriggers);
	t->setSelectionBehavior(QAbstractItemView::SelectRows);
	t->setSelectionMode(QAbstractItemView::SingleSelection);
	g->addWidget(t, 0, 0);

	shortcuts_ = studio_.macros().macros();
	const auto fill = [this, t](int select) {
		t->setRowCount(int(shortcuts_.size()));
		for (int r = 0; r < int(shortcuts_.size()); ++r) {
			const core::Macros::Macro &m = shortcuts_[size_t(r)];
			const core::Macros::Step *s = m.steps.size() == 1 ? &m.steps.front() : nullptr;
			const QString cells[] = {
				QKeySequence::fromString(QString::fromStdString(m.shortcut), QKeySequence::PortableText)
					.toString(QKeySequence::NativeText),
				s ? QString::fromUtf8(core::Macros::info(s->action).label) : QStringLiteral("%1 functions").arg(m.steps.size()),
				s ? stepValueText(*s) : QString(),
				s && s->input ? QStringLiteral("%1 %2").arg(s->input->number()).arg(QString::fromStdString(s->input->name())) : QString(),
				QString::fromStdString(m.name)};
			for (int c = 0; c < 5; ++c)
				t->setItem(r, c, new QTableWidgetItem(cells[c]));
		}
		if (select >= 0 && select < t->rowCount())
			t->selectRow(select);
	};

	auto *order = new QVBoxLayout();
	auto *up = new QToolButton(page);
	auto *down = new QToolButton(page);
	up->setText(QStringLiteral("▲"));
	down->setText(QStringLiteral("▼"));
	order->addStretch(1);
	for (QToolButton *b : {up, down}) {
		b->setFixedSize(26, 24);
		b->setStyleSheet(QStringLiteral("padding: 0;"));
		order->addWidget(b);
	}
	order->addStretch(1);
	g->addLayout(order, 0, 1);

	auto *h = new QHBoxLayout();
	const auto button = [&](const QString &text) {
		auto *b = new QPushButton(text, page);
		b->setAutoDefault(false);
		b->setFixedSize(84, 28);
		h->addWidget(b);
		return b;
	};
	auto *add = button(QStringLiteral("Add"));
	auto *edit = button(QStringLiteral("Edit"));
	auto *clone = button(QStringLiteral("Clone"));
	auto *remove = button(QStringLiteral("Remove"));
	h->addStretch(1);
	auto *macros = button(QStringLiteral("Macros"));
	macros->setToolTip(QStringLiteral("Assign several functions to one key"));
	g->addLayout(h, 1, 0);

	const auto buttons = [this, t, edit, clone, remove, up, down]() {
		const int row = t->currentRow(), n = int(shortcuts_.size());
		const bool any = row >= 0 && row < n;
		for (QPushButton *b : {edit, clone, remove})
			b->setEnabled(any);
		up->setEnabled(any && row > 0);
		down->setEnabled(any && row < n - 1);
	};
	const auto changed = [this, fill, buttons](int select) {
		shortcutsChanged_ = true;
		fill(select);
		buttons();
	};
	// 기능이 여러 개인 것은 매크로 창에서
	const auto openMacros = [this]() {
		accept();
		if (result() == QDialog::Accepted)
			hooks_.showShortcuts();
	};
	const auto openEdit = [this, t, changed, openMacros]() {
		const int row = t->currentRow();
		if (row < 0 || row >= int(shortcuts_.size()))
			return;
		if (shortcuts_[size_t(row)].steps.size() > 1) {
			openMacros();
			return;
		}
		ShortcutDialog dlg(studio_, shortcuts_[size_t(row)], false, this);
		if (dlg.exec() != QDialog::Accepted)
			return;
		shortcuts_[size_t(row)] = dlg.macro();
		changed(row);
	};
	connect(add, &QPushButton::clicked, this, [this, changed]() {
		ShortcutDialog dlg(studio_, {}, true, this);
		if (dlg.exec() != QDialog::Accepted)
			return;
		shortcuts_.push_back(dlg.macro());
		changed(int(shortcuts_.size()) - 1);
	});
	connect(edit, &QPushButton::clicked, this, openEdit);
	connect(t, &QTableWidget::cellDoubleClicked, this, openEdit);
	connect(clone, &QPushButton::clicked, this, [this, t, changed]() {
		core::Macros::Macro m = shortcuts_[size_t(t->currentRow())];
		m.shortcut.clear(); // 같은 키가 둘이면 둘 다 동작하지 않는다
		shortcuts_.insert(shortcuts_.begin() + t->currentRow() + 1, m);
		changed(t->currentRow() + 1);
	});
	connect(remove, &QPushButton::clicked, this, [this, t, changed]() {
		const int row = t->currentRow();
		shortcuts_.erase(shortcuts_.begin() + row);
		changed(std::min(row, int(shortcuts_.size()) - 1));
	});
	const auto move = [this, t, changed](int by) {
		const int row = t->currentRow();
		std::swap(shortcuts_[size_t(row)], shortcuts_[size_t(row + by)]);
		changed(row + by);
	};
	connect(up, &QToolButton::clicked, this, [move]() { move(-1); });
	connect(down, &QToolButton::clicked, this, [move]() { move(1); });
	connect(macros, &QPushButton::clicked, this, openMacros);
	connect(t, &QTableWidget::itemSelectionChanged, this, buttons);
	fill(0);
	buttons();
	apply_.push_back([this]() {
		if (shortcutsChanged_)
			studio_.macros().setMacros(shortcuts_);
	});
}

// ---------------------------------------------------------------- Alerts

void SettingsDialog::buildAlerts(QWidget *page)
{
	auto *v = new QVBoxLayout(page);
	v->setContentsMargins(20, 18, 20, 18);
	v->setSpacing(10);
	const auto head = [page, v](const char *text) {
		auto *l = new QLabel(QString::fromLatin1(text), page);
		l->setObjectName(QStringLiteral("VBold"));
		v->addWidget(l);
	};
	const auto check = [this, page](const prefs::Flag &f) {
		auto *c = new QCheckBox(QString::fromLatin1(f.label), page);
		c->setChecked(prefs::flag(f));
		apply_.push_back([c, &f]() { prefs::setFlag(f, c->isChecked()); });
		return c;
	};
	head("Volume Alert");
	auto *h = new QHBoxLayout();
	h->addWidget(check(prefs::kAlertVolume));
	h->addSpacing(10);
	auto *db = new QSpinBox(page);
	db->setRange(-60, 0);
	db->setValue(prefs::value("alerts/volumeDb", -20).toInt());
	auto *seconds = new QSpinBox(page);
	seconds->setRange(1, 600);
	seconds->setValue(prefs::value("alerts/volumeSeconds", 5).toInt());
	h->addWidget(db);
	h->addWidget(new QLabel(QStringLiteral("dB for"), page));
	h->addWidget(seconds);
	h->addWidget(new QLabel(QStringLiteral("seconds."), page));
	h->addStretch(1);
	v->addLayout(h);
	v->addSpacing(8);
	head("Fade To Black Alert");
	v->addWidget(check(prefs::kAlertFtb));
	v->addSpacing(8);
	head("No Recording Alert");
	v->addWidget(check(prefs::kAlertRecording));
	v->addSpacing(8);
	v->addWidget(note(QStringLiteral("Alerts are shown above the Output window only. They are not recorded or streamed."), page));
	v->addStretch(1);
	apply_.push_back([db, seconds]() {
		prefs::setValue("alerts/volumeDb", db->value());
		prefs::setValue("alerts/volumeSeconds", seconds->value());
	});
}

void SettingsDialog::buildAbout(QWidget *page)
{
	auto *v = new QVBoxLayout(page);
	v->setContentsMargins(20, 18, 20, 18);
	v->setSpacing(10);
	auto *name = new QLabel(QStringLiteral("<h2>GOYO LIVE STUDIO</h2>Version %1<br>libobs %2")
					.arg(core::Updater::currentVersion(), QString::fromStdString(core::ObsCore::libobsVersion())),
				page);
	v->addWidget(name);
	v->addWidget(note(QStringLiteral("Free software under the GNU General Public License version 2 or later.\n"
					 "NDI® is a registered trademark of Vizrt NDI AB."),
			  page));
	auto *update = new QPushButton(QStringLiteral("Check for Updates"), page);
	v->addWidget(update, 0, Qt::AlignLeft);
	v->addStretch(1);
	connect(update, &QPushButton::clicked, this, [this]() {
		reject();
		hooks_.showUpdate();
	});
}

void SettingsDialog::accept()
{
	// 안에 넣은 창은 스스로 값을 확인한다. 틀리면 그 탭에 머문다
	for (QDialog *d : embedded_) {
		d->setResult(QDialog::Rejected);
		d->accept();
		if (d->result() != QDialog::Accepted) {
			tabs_->setCurrent(d == embedded_[0] ? 2 : 3);
			return;
		}
		d->show(); // accept가 숨기므로 다시 (다음 창이 실패하면 계속 보여야 한다)
	}
	for (const auto &fn : apply_)
		fn();
	QDialog::accept();
}

} // namespace goyo::ui
