// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/SettingsDialog.h"

#include "core/ObsCore.h"
#include "core/Outputs.h"
#include "core/SecretStore.h"
#include "core/Studio.h"
#include "core/Updater.h"
#include "core/WebController.h"
#include "ui/OutputDialogs.h"
#include "ui/Prefs.h"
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
#include <QVBoxLayout>

#include <obs.h>

namespace goyo::ui {

namespace {

struct Rate {
	const char *label;
	int num, den;
};
constexpr Rate kRates[] = {{"23.98p", 24000, 1001}, {"24p", 24, 1},	    {"25p", 25, 1}, {"29.97p", 30000, 1001},
			   {"30p", 30, 1},	    {"50p", 50, 1},	    {"59.94p", 60000, 1001}, {"60p", 60, 1}};

constexpr std::pair<int, int> kSizes[] = {{1280, 720}, {1920, 1080}, {2560, 1440}, {3840, 2160},
					  {1080, 1920}, {1080, 1080}, {1024, 768}};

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
	embed(tabs_->addPage(QStringLiteral("External Output / NDI")), new ExternalOutputDialog(studio_.external(), this));
	buildAudio(tabs_->addPage(QStringLiteral("Audio")));
	buildAudioOutputs(tabs_->addPage(QStringLiteral("Audio Outputs")));
	buildWeb(tabs_->addPage(QStringLiteral("Web Controller")));
	buildShortcuts(tabs_->addPage(QStringLiteral("Shortcuts")));
	buildAlerts(tabs_->addPage(QStringLiteral("Alerts")));
	buildAbout(tabs_->addPage(QStringLiteral("About")));

	// ---- 왼쪽 아래: Import · Export · Default ----
	auto *fl = new QVBoxLayout(tabs_->leftFooter());
	fl->setContentsMargins(8, 8, 8, 8);
	fl->setSpacing(5);
	const auto foot = [&](const QString &text) {
		auto *b = new QPushButton(text, tabs_->leftFooter());
		b->setAutoDefault(false);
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
	for (const Rate &f : kRates) {
		rate->addItem(QString::fromLatin1(f.label), QPoint(f.num, f.den));
		if (uint32_t(f.num) == now.fpsNum && uint32_t(f.den) == now.fpsDen)
			rate->setCurrentIndex(rate->count() - 1);
	}
	for (const auto &[w, h] : kSizes) {
		size->addItem(QStringLiteral("%1x%2").arg(w).arg(h), QSize(w, h));
		if (uint32_t(w) == now.baseWidth && uint32_t(h) == now.baseHeight)
			size->setCurrentIndex(size->count() - 1);
	}
	add(QStringLiteral("Master Frame Rate"), rate);
	add(QStringLiteral("Output Size"), size);
	g->addWidget(note(QStringLiteral("The Master Frame Rate and Output Size change when the program is started again. "
					 "Match the frame rate to your cameras."),
			  page),
		     r++, 1);
	apply_.push_back([this, rate, size, now]() {
		core::VideoSettings v = now;
		const QPoint f = rate->currentData().toPoint();
		const QSize s = size->currentData().toSize();
		v.fpsNum = uint32_t(f.x());
		v.fpsDen = uint32_t(f.y());
		v.baseWidth = v.outputWidth = uint32_t(s.width());
		v.baseHeight = v.outputHeight = uint32_t(s.height());
		if (v == now)
			return;
		v.save();
		obs_video_info ovi = {};
		obs_get_video_info(&ovi);
		restart_ = ovi.fps_num != v.fpsNum || ovi.fps_den != v.fpsDen || ovi.base_width != v.baseWidth || ovi.base_height != v.baseHeight;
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
	v->setSpacing(5);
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
	auto *v = new QVBoxLayout(page);
	v->setContentsMargins(20, 18, 20, 18);
	v->setSpacing(8);
	for (const prefs::Flag *f : {&prefs::kInputMeters}) {
		auto *c = new QCheckBox(QString::fromLatin1(f->label), page);
		c->setChecked(prefs::flag(*f));
		v->addWidget(c);
		apply_.push_back([c, f]() { prefs::setFlag(*f, c->isChecked()); });
	}
	auto *h = new QHBoxLayout();
	auto *delay = new QSpinBox(page);
	delay->setRange(0, 1000);
	delay->setSingleStep(5);
	delay->setSuffix(QStringLiteral(" ms"));
	delay->setValue(studio_.audio().syncOffsetMs());
	h->addWidget(new QLabel(QStringLiteral("Input Audio Delay"), page));
	h->addWidget(delay);
	h->addStretch(1);
	v->addLayout(h);
	v->addWidget(note(QStringLiteral("Delays the audio of every input so it matches the picture. The default is %1 ms. "
					 "Increase it if audio is earlier than video, decrease it if audio is later.")
				  .arg(core::AudioMixer::kDefaultSyncOffsetMs),
			  page));
	v->addStretch(1);
	apply_.push_back([this, delay]() {
		if (delay->value() != studio_.audio().syncOffsetMs())
			studio_.setAudioSyncOffsetMs(delay->value());
	});
}

void SettingsDialog::buildAudioOutputs(QWidget *page)
{
	QGridLayout *g = grid(page);
	const char *names[] = {"Headphones", "A", "B"};
	const auto devices = core::BusOutput::devices();
	for (int bus = 0; bus < 3; ++bus) {
		auto *c = new QComboBox(page);
		c->addItem(QStringLiteral("None"), QString());
		for (const auto &d : devices)
			c->addItem(QString::fromStdString(d.name), QString::fromStdString(d.id));
		core::AudioMixer &a = studio_.audio();
		const QString now = QString::fromStdString(bus == 0 ? a.monitoringDeviceId() : a.busOutput(bus).deviceId());
		if (c->findData(now) < 0)
			c->addItem(QStringLiteral("(not connected)"), now);
		c->setCurrentIndex(c->findData(now));
		g->addWidget(fieldLabel(QString::fromLatin1(names[bus]), page), bus, 0);
		g->addWidget(c, bus, 1);
		apply_.push_back([this, c, bus, now]() {
			const QString id = c->currentData().toString();
			if (id != now)
				hooks_.setAudioDevice(bus, id.isEmpty() ? QString() : c->currentText(), id);
		});
	}
	g->addWidget(note(QStringLiteral("Headphones plays Master, or only the inputs with Solo enabled. "
					 "A and B are separate mixes: select the inputs with the A and B buttons of the Audio Mixer."),
			  page),
		     3, 1);
	g->setRowStretch(4, 1);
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
	auto *v = new QVBoxLayout(page);
	v->setContentsMargins(14, 14, 14, 14);
	auto *t = new QTableWidget(0, 3, page);
	t->setHorizontalHeaderLabels({QStringLiteral("Key"), QStringLiteral("Name"), QStringLiteral("Functions")});
	t->verticalHeader()->hide();
	t->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
	t->setColumnWidth(0, 110);
	t->setColumnWidth(1, 170);
	t->setEditTriggers(QAbstractItemView::NoEditTriggers);
	t->setSelectionBehavior(QAbstractItemView::SelectRows);
	for (const auto &m : studio_.macros().macros()) {
		QStringList steps;
		for (const auto &s : m.steps)
			steps << QString::fromUtf8(core::Macros::info(s.action).label) +
					 (s.input ? QStringLiteral(" %1").arg(s.input->number()) : QString());
		const int r = t->rowCount();
		t->insertRow(r);
		t->setItem(r, 0, new QTableWidgetItem(QString::fromStdString(m.shortcut)));
		t->setItem(r, 1, new QTableWidgetItem(QString::fromStdString(m.name)));
		t->setItem(r, 2, new QTableWidgetItem(steps.join(QStringLiteral(", "))));
	}
	v->addWidget(t, 1);
	auto *edit = new QPushButton(QStringLiteral("Add / Edit"), page);
	v->addWidget(edit, 0, Qt::AlignLeft);
	const auto open = [this]() {
		accept();
		if (result() == QDialog::Accepted)
			hooks_.showShortcuts();
	};
	connect(edit, &QPushButton::clicked, this, open);
	connect(t, &QTableWidget::cellDoubleClicked, this, open);
}

// ---------------------------------------------------------------- Alerts

void SettingsDialog::buildAlerts(QWidget *page)
{
	auto *v = new QVBoxLayout(page);
	v->setContentsMargins(20, 18, 20, 18);
	v->setSpacing(8);
	const auto check = [this, page](const prefs::Flag &f) {
		auto *c = new QCheckBox(QString::fromLatin1(f.label), page);
		c->setChecked(prefs::flag(f));
		apply_.push_back([c, &f]() { prefs::setFlag(f, c->isChecked()); });
		return c;
	};
	auto *h = new QHBoxLayout();
	h->addWidget(check(prefs::kAlertVolume));
	h->addSpacing(6);
	h->addWidget(new QLabel(QStringLiteral("when Master is below"), page));
	auto *db = new QSpinBox(page);
	db->setRange(-60, 0);
	db->setSuffix(QStringLiteral(" dB"));
	db->setValue(prefs::value("alerts/volumeDb", -20).toInt());
	h->addWidget(db);
	h->addWidget(new QLabel(QStringLiteral("for 5 seconds"), page));
	h->addStretch(1);
	v->addLayout(h);
	v->addWidget(check(prefs::kAlertFtb));
	v->addWidget(check(prefs::kAlertRecording));
	v->addWidget(note(QStringLiteral("Alerts are shown above the Output window only. They are not recorded or streamed."), page));
	v->addStretch(1);
	apply_.push_back([db]() { prefs::setValue("alerts/volumeDb", db->value()); });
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
