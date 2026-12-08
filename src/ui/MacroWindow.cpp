// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/MacroWindow.h"

#include "ui/VmixWidgets.h"

#include "core/Input.h"
#include "core/Studio.h"
#include "ui/ShortcutDialog.h"
#include "ui/Theme.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace goyo::ui {

namespace {

using Macros = core::Macros;
using Effect = core::Switcher::Effect;

enum Column { ColNumber, ColAction, ColInput, ColValue, ColMix, ColCount };

QString macroSignature(const Macros::Macro &m)
{
	QString s;
	for (const Macros::Step &st : m.steps)
		s += QStringLiteral("%1:%2:%3;").arg(int(st.action)).arg(quintptr(st.input)).arg(st.value);
	return s;
}

QString inputLabel(const core::Input *in)
{
	return in ? QStringLiteral("%1  %2").arg(in->number()).arg(QString::fromStdString(in->name()))
		  : QStringLiteral("(no input)");
}

// 앱이 이미 쓰는 단축키 (파일 메뉴)
bool isReserved(const QKeySequence &seq)
{
	for (auto key : {QKeySequence::New, QKeySequence::Open, QKeySequence::Save, QKeySequence::SaveAs})
		if (QKeySequence::keyBindings(key).contains(seq))
			return true;
	return false;
}

} // namespace

MacroWindow::MacroWindow(core::Studio &studio, QWidget *parent) : QDialog(parent), studio_(studio)
{
	setWindowTitle(QStringLiteral("Macros"));
	resize(880, 500);
	auto *root = new QHBoxLayout(this);
	root->setContentsMargins(14, 12, 14, 12);
	root->setSpacing(14);

	// ---- 왼쪽: 매크로 목록 ----
	auto *left = new QVBoxLayout();
	left->addWidget(new QLabel(QStringLiteral("Macros"), this));
	list_ = new QListWidget(this);
	list_->setObjectName(QStringLiteral("MacroList"));
	list_->setFixedWidth(240);
	connect(list_, &QListWidget::currentRowChanged, this, [this](int) {
		if (!building_)
			rebuildEditor();
	});
	// 두 번 누르면 실행
	connect(list_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *item) {
		studio_.macros().run(item->data(Qt::UserRole).toInt());
	});
	left->addWidget(list_, 1);
	auto *listButtons = new QHBoxLayout();
	auto *add = new QPushButton(theme::icon(QStringLiteral("plus")), QStringLiteral("New Macro"), this);
	connect(add, &QPushButton::clicked, this, [this]() {
		const int id = studio_.macros().add(
			QStringLiteral("Macro %1").arg(studio_.macros().macros().size() + 1).toStdString());
		selectMacro(id);
		emit edited();
		name_->setFocus();
		name_->selectAll();
	});
	auto *remove = new QPushButton(theme::icon(QStringLiteral("trash")), QString(), this);
	remove->setToolTip(QStringLiteral("Delete Macro"));
	connect(remove, &QPushButton::clicked, this, [this]() {
		const int id = selectedId();
		if (id) {
			studio_.macros().remove(id);
			emit edited();
		}
	});
	auto *up = new QPushButton(QStringLiteral("▲"), this);
	auto *down = new QPushButton(QStringLiteral("▼"), this);
	auto moveBy = [this](int delta) {
		const int row = list_->currentRow();
		const int to = row + delta;
		if (row < 0 || to < 0 || to >= list_->count())
			return;
		const int id = selectedId();
		studio_.macros().move(row, to);
		selectMacro(id);
		emit edited();
	};
	connect(up, &QPushButton::clicked, this, [moveBy]() { moveBy(-1); });
	connect(down, &QPushButton::clicked, this, [moveBy]() { moveBy(1); });
	listButtons->addWidget(add, 1);
	listButtons->addWidget(remove);
	listButtons->addWidget(up);
	listButtons->addWidget(down);
	left->addLayout(listButtons);
	root->addLayout(left);

	// ---- 오른쪽: 선택한 매크로 편집 ----
	editor_ = new QWidget(this);
	auto *right = new QVBoxLayout(editor_);
	right->setContentsMargins(0, 0, 0, 0);
	right->setSpacing(8);
	auto *form = new QFormLayout();
	name_ = new QLineEdit(editor_);
	connect(name_, &QLineEdit::textEdited, this, [this](const QString &text) {
		const Macros::Macro *m = studio_.macros().macro(selectedId());
		if (!m)
			return;
		Macros::Macro copy = *m;
		copy.name = text.toStdString();
		studio_.macros().update(copy);
		emit edited();
	});
	form->addRow(QStringLiteral("Name"), name_);
	auto *keyRow = new QHBoxLayout();
	shortcut_ = new QKeySequenceEdit(editor_);
	shortcut_->setMaximumSequenceLength(1);
	shortcut_->setToolTip(QStringLiteral("Press the keys to use as the shortcut (works in the main window)"));
	auto saveShortcut = [this]() {
		const Macros::Macro *m = studio_.macros().macro(selectedId());
		if (!m || building_)
			return;
		Macros::Macro copy = *m;
		copy.shortcut = shortcut_->keySequence().toString(QKeySequence::PortableText).toStdString();
		if (copy.shortcut == m->shortcut)
			return;
		studio_.macros().update(copy);
		checkShortcut();
		emit edited();
	};
	connect(shortcut_, &QKeySequenceEdit::editingFinished, this, saveShortcut);
	auto *clearKey = new QPushButton(QStringLiteral("Clear"), editor_);
	connect(clearKey, &QPushButton::clicked, this, [this, saveShortcut]() {
		shortcut_->clear();
		saveShortcut();
	});
	keyRow->addWidget(shortcut_, 1);
	keyRow->addWidget(clearKey);
	form->addRow(QStringLiteral("Shortcut"), keyRow);
	shortcutNote_ = new QLabel(editor_);
	shortcutNote_->setObjectName(QStringLiteral("MacroNote"));
	form->addRow(QString(), shortcutNote_);
	right->addLayout(form);

	steps_ = new QTableWidget(0, ColCount, editor_);
	steps_->setObjectName(QStringLiteral("PlaylistTable")); // 플레이리스트 표와 같은 모양
	steps_->setHorizontalHeaderLabels(
		{QStringLiteral("#"), QStringLiteral("Function"), QStringLiteral("Input"), QStringLiteral("Value"), QStringLiteral("Mix")});
	steps_->verticalHeader()->hide();
	steps_->verticalHeader()->setDefaultSectionSize(32);
	steps_->setSelectionBehavior(QAbstractItemView::SelectRows);
	steps_->setSelectionMode(QAbstractItemView::SingleSelection);
	steps_->setEditTriggers(QAbstractItemView::NoEditTriggers);
	steps_->setColumnWidth(ColNumber, 36);
	steps_->setColumnWidth(ColAction, 220);
	steps_->horizontalHeader()->setSectionResizeMode(ColInput, QHeaderView::Stretch);
	steps_->setColumnWidth(ColValue, 120);
	steps_->setColumnWidth(ColMix, 100);
	right->addWidget(steps_, 1);

	// 단계 편집 버튼
	auto *stepRow = new QHBoxLayout();
	auto *addStep = new QPushButton(theme::icon(QStringLiteral("plus")), QStringLiteral("Add Step"), editor_);
	auto *addMenu = new QMenu(addStep);
	for (const Macros::ActionInfo &ai : Macros::actions()) {
		const Macros::Action action = ai.action;
		addMenu->addAction(QString::fromUtf8(ai.label), this, [this, action]() {
			const Macros::Macro *m = studio_.macros().macro(selectedId());
			if (!m)
				return;
			const Macros::ActionInfo &info = Macros::info(action);
			Macros::Macro copy = *m;
			Macros::Step s;
			s.action = action;
			s.value = info.defaultValue;
			if (info.needsInput) {
				// 프리뷰 입력, 없으면 첫 입력
				s.input = studio_.switcher().preview();
				if (!s.input && !studio_.inputs().empty())
					s.input = studio_.inputs().front().get();
			}
			int row = steps_->currentRow();
			row = row < 0 ? int(copy.steps.size()) : row + 1; // 선택한 단계 다음에
			copy.steps.insert(copy.steps.begin() + row, s);
			studio_.macros().update(copy);
			rebuildSteps();
			steps_->selectRow(row);
			emit edited();
		});
		if (action == Macros::Action::FadeToBlack || action == Macros::Action::OverlayToggle ||
		    action == Macros::Action::StreamStop || action == Macros::Action::PlaylistNext ||
		    action == Macros::Action::MediaRestart || action == Macros::Action::Volume)
			addMenu->addSeparator();
	}
	addStep->setMenu(addMenu);
	auto *removeStep = new QPushButton(theme::icon(QStringLiteral("trash")), QStringLiteral("Delete"), editor_);
	connect(removeStep, &QPushButton::clicked, this, [this]() {
		const Macros::Macro *m = studio_.macros().macro(selectedId());
		const int row = steps_->currentRow();
		if (!m || row < 0 || row >= int(m->steps.size()))
			return;
		Macros::Macro copy = *m;
		copy.steps.erase(copy.steps.begin() + row);
		studio_.macros().update(copy);
		rebuildSteps();
		steps_->selectRow(std::min(row, steps_->rowCount() - 1));
		emit edited();
	});
	auto moveStep = [this](int delta) {
		const Macros::Macro *m = studio_.macros().macro(selectedId());
		const int row = steps_->currentRow();
		const int to = row + delta;
		if (!m || row < 0 || to < 0 || to >= int(m->steps.size()))
			return;
		Macros::Macro copy = *m;
		std::swap(copy.steps[size_t(row)], copy.steps[size_t(to)]);
		studio_.macros().update(copy);
		rebuildSteps();
		steps_->selectRow(to);
		emit edited();
	};
	auto *stepUp = new QPushButton(QStringLiteral("▲ Up"), editor_);
	connect(stepUp, &QPushButton::clicked, this, [moveStep]() { moveStep(-1); });
	auto *stepDown = new QPushButton(QStringLiteral("▼ Down"), editor_);
	connect(stepDown, &QPushButton::clicked, this, [moveStep]() { moveStep(1); });
	stepRow->addWidget(addStep);
	stepRow->addWidget(removeStep);
	stepRow->addWidget(stepUp);
	stepRow->addWidget(stepDown);
	stepRow->addStretch(1);
	right->addLayout(stepRow);

	// 실행
	auto *runRow = new QHBoxLayout();
	run_ = new QPushButton(editor_);
	run_->setObjectName(QStringLiteral("PlaylistStart")); // 실행 중 초록 (플레이리스트 시작 버튼과 같은 모양)
	run_->setMinimumWidth(160);
	connect(run_, &QPushButton::clicked, this, [this]() {
		const int id = selectedId();
		if (studio_.macros().isRunning(id))
			studio_.macros().stop(id);
		else
			studio_.macros().run(id);
	});
	auto *close = new QPushButton(QStringLiteral("Close"), this);
	connect(close, &QPushButton::clicked, this, &QDialog::hide);
	runRow->addWidget(run_);
	runRow->addStretch(1);
	runRow->addWidget(close);
	right->addLayout(runRow);
	root->addWidget(editor_, 1);

	refresh();
}

int MacroWindow::selectedId() const
{
	const QListWidgetItem *item = list_->currentItem();
	return item ? item->data(Qt::UserRole).toInt() : 0;
}

void MacroWindow::selectMacro(int id)
{
	refresh();
	for (int i = 0; i < list_->count(); ++i)
		if (list_->item(i)->data(Qt::UserRole).toInt() == id)
			list_->setCurrentRow(i);
}

void MacroWindow::refreshInputs()
{
	if (!building_)
		rebuildSteps();
}

void MacroWindow::refresh()
{
	rebuildList();
	// 다른 매크로가 골라졌거나 단계가 밖에서 바뀌었을 때만 편집 칸을 다시 만든다 (편집 중 포커스 유지)
	if (selectedId() != shownId_ || signature() != shownSignature_)
		rebuildEditor();
	updateRunButton();
}

void MacroWindow::rebuildList()
{
	building_ = true;
	const int keep = selectedId();
	const auto &macros = studio_.macros().macros();
	while (list_->count() > int(macros.size()))
		delete list_->takeItem(list_->count() - 1);
	int select = macros.empty() ? -1 : 0;
	for (int i = 0; i < int(macros.size()); ++i) {
		const Macros::Macro &m = macros[size_t(i)];
		QListWidgetItem *item = i < list_->count() ? list_->item(i) : new QListWidgetItem(list_);
		const QString key = QKeySequence::fromString(QString::fromStdString(m.shortcut), QKeySequence::PortableText)
					    .toString(QKeySequence::NativeText);
		const bool running = studio_.macros().isRunning(m.id);
		item->setText(QStringLiteral("%1%2%3")
				      .arg(running ? QStringLiteral("▶ ") : QString(), QString::fromStdString(m.name),
					   key.isEmpty() ? QString() : QStringLiteral("    [%1]").arg(key)));
		item->setForeground(running ? QColor(0x3f, 0xcf, 0x5a) : QColor(0xc9, 0xcc, 0xd6));
		item->setData(Qt::UserRole, m.id);
		if (m.id == keep)
			select = i;
	}
	list_->setCurrentRow(select);
	building_ = false;
}

QString MacroWindow::signature() const
{
	const Macros::Macro *m = studio_.macros().macro(selectedId());
	return m ? macroSignature(*m) : QString();
}

void MacroWindow::rebuildEditor()
{
	const Macros::Macro *m = studio_.macros().macro(selectedId());
	editor_->setEnabled(m != nullptr);
	building_ = true;
	name_->setText(m ? QString::fromStdString(m->name) : QString());
	shortcut_->setKeySequence(
		m ? QKeySequence::fromString(QString::fromStdString(m->shortcut), QKeySequence::PortableText) : QKeySequence());
	building_ = false;
	checkShortcut();
	rebuildSteps();
	updateRunButton();
}

void MacroWindow::rebuildSteps()
{
	const Macros::Macro *m = studio_.macros().macro(selectedId());
	shownId_ = m ? m->id : 0;
	shownSignature_ = m ? macroSignature(*m) : QString();
	building_ = true;
	steps_->clearContents();
	steps_->setRowCount(m ? int(m->steps.size()) : 0);
	if (!m) {
		building_ = false;
		return;
	}
	const int id = m->id;
	// 한 단계를 고쳐 저장 (구조가 바뀌면 rebuild)
	auto edit = [this, id](int row, const std::function<void(Macros::Step &)> &change, bool rebuild) {
		const Macros::Macro *cur = studio_.macros().macro(id);
		if (building_ || !cur || row >= int(cur->steps.size()))
			return;
		Macros::Macro copy = *cur;
		change(copy.steps[size_t(row)]);
		shownSignature_ = macroSignature(copy); // 이 창이 고친 것은 다시 그리지 않음
		studio_.macros().update(copy);
		if (rebuild) {
			// 이 시그널을 보낸 콤보 상자를 지우게 되므로 이벤트 루프로 미룬다
			QTimer::singleShot(0, this, [this, row]() {
				rebuildSteps();
				steps_->selectRow(row);
			});
		}
		emit edited();
	};

	for (int r = 0; r < int(m->steps.size()); ++r) {
		const Macros::Step &s = m->steps[size_t(r)];
		const Macros::ActionInfo &info = Macros::info(s.action);
		auto *num = new QTableWidgetItem(QString::number(r + 1));
		num->setTextAlignment(Qt::AlignCenter);
		steps_->setItem(r, ColNumber, num);

		auto *action = new QComboBox(steps_);
		for (const Macros::ActionInfo &ai : Macros::actions())
			action->addItem(QString::fromUtf8(ai.label), int(ai.action));
		action->setCurrentIndex(std::max(0, action->findData(int(s.action))));
		connect(action, &QComboBox::currentIndexChanged, this, [edit, r, action](int) {
			const auto a = Macros::Action(action->currentData().toInt());
			edit(
				r,
				[a](Macros::Step &st) {
					const Macros::ActionInfo &ni = Macros::info(a);
					if (Macros::info(st.action).value != ni.value)
						st.value = ni.defaultValue;
					st.action = a;
					if (!ni.mix) {
						st.onMix = false;
						st.mix = nullptr;
					}
				},
				true);
		});
		steps_->setCellWidget(r, ColAction, action);

		if (info.needsInput) {
			auto *input = new QComboBox(steps_);
			input->addItem(inputLabel(nullptr), quintptr(0));
			for (const auto &in : studio_.inputs())
				input->addItem(inputLabel(in.get()), quintptr(in.get()));
			input->setCurrentIndex(std::max(0, input->findData(quintptr(s.input))));
			connect(input, &QComboBox::currentIndexChanged, this, [edit, r, input](int) {
				auto *ptr = reinterpret_cast<core::Input *>(input->currentData().value<quintptr>());
				edit(r, [ptr](Macros::Step &st) { st.input = ptr; }, false);
			});
			steps_->setCellWidget(r, ColInput, input);
		} else {
			auto *dash = new QTableWidgetItem(QStringLiteral("—"));
			dash->setForeground(QColor(0x5c, 0x60, 0x6c));
			steps_->setItem(r, ColInput, dash);
		}

		if (info.mix) {
			auto *mix = new QComboBox(steps_);
			fillMixes(mix, studio_, s);
			connect(mix, &QComboBox::currentIndexChanged, this, [edit, r, mix](int) {
				edit(r, [mix](Macros::Step &st) { readMix(mix, true, st); }, false);
			});
			steps_->setCellWidget(r, ColMix, mix);
		}

		switch (info.value) {
		case Macros::Value::None:
			break;
		case Macros::Value::Effect: {
			auto *effect = new QComboBox(steps_);
			fillEffects(effect, core::transitions::fromInt(s.value), true, true);
			connect(effect, &QComboBox::currentIndexChanged, this, [edit, r, effect](int) {
				const int v = effect->currentData().toInt();
				edit(r, [v](Macros::Step &st) { st.value = v; }, false);
			});
			steps_->setCellWidget(r, ColValue, effect);
			break;
		}
		case Macros::Value::Channel: {
			auto *channel = new QComboBox(steps_);
			for (int c = 0; c < core::Overlays::kCount; ++c)
				channel->addItem(QStringLiteral("Overlay %1").arg(c + 1), c);
			channel->setCurrentIndex(std::clamp(s.value, 0, core::Overlays::kCount - 1));
			connect(channel, &QComboBox::currentIndexChanged, this, [edit, r](int c) {
				edit(r, [c](Macros::Step &st) { st.value = c; }, false);
			});
			steps_->setCellWidget(r, ColValue, channel);
			break;
		}
		case Macros::Value::Ms: {
			auto *sec = new QDoubleSpinBox(steps_);
			sec->setRange(0.0, 3600.0);
			sec->setDecimals(1);
			sec->setButtonSymbols(QAbstractSpinBox::NoButtons);
			sec->setSuffix(QStringLiteral(" seconds"));
			sec->setValue(double(s.value) / 1000.0);
			connect(sec, &QDoubleSpinBox::valueChanged, this, [edit, r](double v) {
				const int ms = int(v * 1000.0 + 0.5);
				edit(r, [ms](Macros::Step &st) { st.value = ms; }, false);
			});
			steps_->setCellWidget(r, ColValue, sec);
			break;
		}
		case Macros::Value::Percent:
		case Macros::Value::Number: {
			auto *pct = new QSpinBox(steps_);
			const bool percent = info.value == Macros::Value::Percent;
			pct->setRange(percent ? 0 : 1, percent ? 100 : 9999);
			pct->setButtonSymbols(QAbstractSpinBox::NoButtons);
			pct->setSuffix(percent ? QStringLiteral(" %") : QString());
			pct->setValue(s.value);
			connect(pct, &QSpinBox::valueChanged, this, [edit, r](int v) {
				edit(r, [v](Macros::Step &st) { st.value = v; }, false);
			});
			steps_->setCellWidget(r, ColValue, pct);
			break;
		}
		}
	}
	building_ = false;
}

void MacroWindow::updateRunButton()
{
	const int id = selectedId();
	const bool running = id && studio_.macros().isRunning(id);
	run_->setText(running ? QStringLiteral("■ Stop") : QStringLiteral("▶ Run"));
	run_->setProperty("tone", running ? QStringLiteral("live") : QString());
	run_->style()->unpolish(run_);
	run_->style()->polish(run_);
}

void MacroWindow::checkShortcut()
{
	const Macros::Macro *m = studio_.macros().macro(selectedId());
	QString note;
	if (m && !m->shortcut.empty()) {
		const QKeySequence seq = QKeySequence::fromString(QString::fromStdString(m->shortcut), QKeySequence::PortableText);
		if (isReserved(seq))
			note = QStringLiteral("This key is used by the File menu and will not work");
		for (const Macros::Macro &o : studio_.macros().macros())
			if (o.id != m->id && o.shortcut == m->shortcut)
				note = QStringLiteral("Same shortcut as '%1': neither will work").arg(QString::fromStdString(o.name));
	}
	shortcutNote_->setText(note.isEmpty() ? QStringLiteral("Press in the main window to run (except while typing in a text box)")
					      : QStringLiteral("⚠ %1").arg(note));
	shortcutNote_->setProperty("tone", note.isEmpty() ? QString() : QStringLiteral("warn"));
	shortcutNote_->style()->unpolish(shortcutNote_);
	shortcutNote_->style()->polish(shortcutNote_);
}

} // namespace goyo::ui
