// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/ShortcutDialog.h"

#include "core/Input.h"
#include "core/Studio.h"
#include "ui/VmixWidgets.h"

#include <QComboBox>
#include <QGridLayout>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

namespace goyo::ui {

using Macros = core::Macros;

QString mixText(const Macros::Step &s)
{
	return !s.onMix ? QStringLiteral("Output") : s.mix ? QString::fromStdString(s.mix->name()) : QStringLiteral("Mix not found");
}

void fillMixes(QComboBox *combo, const core::Studio &studio, const Macros::Step &s)
{
	combo->addItem(QStringLiteral("1 Output"), quintptr(0));
	for (const auto &in : studio.inputs())
		if (in->mixer())
			combo->addItem(QStringLiteral("%1 %2").arg(studio.mixNumber(in.get())).arg(QString::fromStdString(in->name())),
				       quintptr(in.get()));
	if (s.onMix && !s.mix)
		combo->addItem(mixText(s), quintptr(1)); // 지워진 Mix: 고르기 전까지 본 출력으로 바꾸지 않는다
	combo->setCurrentIndex(std::max(0, combo->findData(s.onMix ? (s.mix ? quintptr(s.mix) : quintptr(1)) : quintptr(0))));
}

void readMix(const QComboBox *combo, bool used, Macros::Step &s)
{
	const quintptr v = used ? combo->currentData().value<quintptr>() : 0;
	s.onMix = v != 0;
	s.mix = v > 1 ? reinterpret_cast<core::Input *>(v) : nullptr;
}

static QString plainValueText(const Macros::Step &s)
{
	switch (Macros::info(s.action).value) {
	case Macros::Value::Effect:
		return QString::fromUtf8(core::transitions::label(core::transitions::fromInt(s.value)));
	case Macros::Value::Channel:
		return QStringLiteral("Overlay %1").arg(s.value + 1);
	case Macros::Value::Ms:
		return QStringLiteral("%1 ms").arg(s.value);
	case Macros::Value::Percent:
		return QStringLiteral("%1%").arg(s.value);
	case Macros::Value::Number:
		return QString::number(s.value);
	case Macros::Value::None:
		break;
	}
	return {};
}

QString stepValueText(const Macros::Step &s)
{
	const QString value = plainValueText(s);
	if (!s.onMix)
		return value;
	return value.isEmpty() ? mixText(s) : value + QStringLiteral(", ") + mixText(s);
}

ShortcutDialog::ShortcutDialog(core::Studio &studio, const Macros::Macro &macro, bool adding, QWidget *parent)
	: QDialog(parent),
	  macro_(macro)
{
	setWindowTitle(adding ? QStringLiteral("Add Shortcut") : QStringLiteral("Edit Shortcut"));
	if (macro_.steps.empty())
		macro_.steps.emplace_back();
	const Macros::Step step = macro_.steps.front();
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(0, 0, 0, 0);
	root->setSpacing(0);
	auto *tabs = new TabPages(this);
	root->addWidget(tabs, 1);
	QWidget *page = tabs->addPage(QStringLiteral("General"));
	auto *g = new QGridLayout(page);
	g->setContentsMargins(16, 14, 16, 14);
	g->setHorizontalSpacing(10);
	g->setVerticalSpacing(8);
	g->setColumnStretch(1, 1);

	key_ = new QKeySequenceEdit(QKeySequence::fromString(QString::fromStdString(macro_.shortcut), QKeySequence::PortableText), page);
	key_->setMaximumSequenceLength(1);
	auto *find = new QPushButton(QStringLiteral("Find ..."), page);
	find->setAutoDefault(false);
	find->setToolTip(QStringLiteral("Click, then press the key to use"));
	connect(find, &QPushButton::clicked, this, [this]() {
		key_->clear();
		key_->setFocus();
	});
	g->addWidget(fieldLabel(QStringLiteral("Key"), page), 0, 0);
	g->addWidget(key_, 0, 1);
	g->addWidget(find, 0, 2);
	g->setRowMinimumHeight(1, 20);

	function_ = new QComboBox(page);
	function_->setMaxVisibleItems(20);
	for (const Macros::ActionInfo &a : Macros::actions())
		if (a.action != Macros::Action::Wait) // 기다리기는 여러 기능을 이을 때만 뜻이 있다
			function_->addItem(QString::fromUtf8(a.label), int(a.action));
	function_->setCurrentIndex(std::max(0, function_->findData(int(step.action))));
	g->addWidget(fieldLabel(QStringLiteral("Function"), page), 2, 0);
	g->addWidget(function_, 2, 1, 1, 2);

	valueLabel_ = fieldLabel(QString(), page);
	choice_ = new QComboBox(page);
	number_ = new QSpinBox(page);
	g->addWidget(valueLabel_, 3, 0);
	g->addWidget(choice_, 3, 1, 1, 2);
	g->addWidget(number_, 4, 1, 1, 2);

	inputLabel_ = fieldLabel(QStringLiteral("Input"), page);
	input_ = new QComboBox(page);
	for (const auto &in : studio.inputs())
		input_->addItem(QStringLiteral("%1 %2").arg(in->number()).arg(QString::fromStdString(in->name())), quintptr(in.get()));
	input_->setCurrentIndex(input_->findData(quintptr(step.input ? step.input : adding ? studio.switcher().preview() : nullptr)));
	g->addWidget(inputLabel_, 5, 0);
	g->addWidget(input_, 5, 1, 1, 2);
	mixLabel_ = fieldLabel(QStringLiteral("Mix"), page);
	mix_ = new QComboBox(page);
	fillMixes(mix_, studio, step);
	g->addWidget(mixLabel_, 6, 0);
	g->addWidget(mix_, 6, 1, 1, 2);
	g->setRowStretch(7, 1);

	title_ = new QLineEdit(QString::fromStdString(macro_.name), page);
	g->addWidget(fieldLabel(QStringLiteral("Title"), page), 8, 0);
	g->addWidget(title_, 8, 1, 1, 2);

	auto *foot = new QWidget(this);
	foot->setObjectName(QStringLiteral("AudioFoot"));
	foot->setAttribute(Qt::WA_StyledBackground);
	auto *fl = new QHBoxLayout(foot);
	fl->setContentsMargins(8, 8, 8, 8);
	fl->addStretch(1);
	auto *ok = new QPushButton(QStringLiteral("OK"), foot);
	auto *cancel = new QPushButton(QStringLiteral("Cancel"), foot);
	ok->setFixedSize(100, 32);
	cancel->setFixedSize(100, 32);
	for (QPushButton *b : {ok, cancel}) {
		b->setObjectName(QStringLiteral("AudioClose"));
		b->setAutoDefault(false); // Return도 단축키로 고를 수 있게
		fl->addWidget(b);
	}
	root->addWidget(foot);
	connect(ok, &QPushButton::clicked, this, &QDialog::accept);
	connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
	connect(function_, &QComboBox::currentIndexChanged, this, [this]() {
		const Macros::ActionInfo &info = Macros::info(Macros::Action(function_->currentData().toInt()));
		if (info.value != shown_)
			macro_.steps.front().value = info.defaultValue;
		showFields();
	});
	showFields();
	resize(570, 400);
	if (adding)
		key_->setFocus();
}

void ShortcutDialog::showFields()
{
	const Macros::ActionInfo &info = Macros::info(Macros::Action(function_->currentData().toInt()));
	const int value = macro_.steps.front().value;
	const bool list = info.value == Macros::Value::Effect || info.value == Macros::Value::Channel;
	const bool number = info.value == Macros::Value::Ms || info.value == Macros::Value::Percent || info.value == Macros::Value::Number;
	inputLabel_->setVisible(info.needsInput);
	input_->setVisible(info.needsInput);
	mixLabel_->setVisible(info.mix && mix_->count() > 1);
	mix_->setVisible(info.mix && mix_->count() > 1);
	valueLabel_->setVisible(list || number);
	choice_->setVisible(list);
	number_->setVisible(number);
	if (info.value != shown_) {
		choice_->clear();
		if (info.value == Macros::Value::Effect) {
			fillEffects(choice_, core::transitions::fromInt(value), true, true);
		} else if (info.value == Macros::Value::Channel) {
			for (int c = 0; c < core::Overlays::kCount; ++c)
				choice_->addItem(QStringLiteral("Overlay %1").arg(c + 1), c);
			choice_->setCurrentIndex(std::clamp(value, 0, core::Overlays::kCount - 1));
		} else if (number) {
			const bool ms = info.value == Macros::Value::Ms, plain = info.value == Macros::Value::Number;
			number_->setRange(plain ? 1 : 0, ms ? 3600000 : plain ? 9999 : 100);
			number_->setSuffix(ms ? QStringLiteral(" ms") : plain ? QString() : QStringLiteral(" %"));
			number_->setValue(value);
		}
	}
	valueLabel_->setText(info.value == Macros::Value::Effect ? QStringLiteral("Transition")
			     : info.value == Macros::Value::Channel ? QStringLiteral("Overlay")
			     : info.value == Macros::Value::Ms	    ? QStringLiteral("Duration")
								    : QStringLiteral("Value"));
	shown_ = info.value;
}

Macros::Macro ShortcutDialog::macro() const
{
	Macros::Macro m = macro_;
	Macros::Step &s = m.steps.front();
	const Macros::ActionInfo &info = Macros::info(Macros::Action(function_->currentData().toInt()));
	s.action = info.action;
	readMix(mix_, info.mix, s);
	s.input = info.needsInput ? reinterpret_cast<core::Input *>(input_->currentData().value<quintptr>()) : nullptr;
	if (info.value == Macros::Value::Effect || info.value == Macros::Value::Channel)
		s.value = choice_->currentData().toInt();
	else if (info.value == Macros::Value::Ms || info.value == Macros::Value::Percent || info.value == Macros::Value::Number)
		s.value = number_->value();
	else
		s.value = 0;
	m.shortcut = key_->keySequence().toString(QKeySequence::PortableText).toStdString();
	const QString title = title_->text().trimmed();
	m.name = (title.isEmpty() ? function_->currentText() : title).toStdString();
	return m;
}

} // namespace goyo::ui
