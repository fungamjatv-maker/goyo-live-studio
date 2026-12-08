// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/PlaylistWindow.h"

#include "core/Input.h"
#include "core/Overlays.h"
#include "core/Studio.h"
#include "ui/VmixWidgets.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QSpinBox>
#include <QStyle>
#include <QTableWidget>
#include <QTimeEdit>
#include <QVBoxLayout>

namespace goyo::ui {

namespace {

using Playlist = core::Playlist;

QString clock(int64_t ms)
{
	const int64_t s = std::max<int64_t>(0, ms) / 1000;
	return QStringLiteral("%1:%2:%3")
		.arg(s / 3600, 2, 10, QLatin1Char('0'))
		.arg(s / 60 % 60, 2, 10, QLatin1Char('0'))
		.arg(s % 60, 2, 10, QLatin1Char('0'));
}

QString inputLabel(const core::Input *in)
{
	return in ? QStringLiteral("%1 %2").arg(in->number()).arg(QString::fromStdString(in->name())) : QString();
}

QTimeEdit *timeEdit(int ms, QWidget *parent)
{
	auto *t = new QTimeEdit(QTime::fromMSecsSinceStartOfDay(std::clamp(ms, 0, 86399999)), parent);
	t->setDisplayFormat(QStringLiteral("HH:mm:ss.zzz"));
	t->setCurrentSection(QDateTimeEdit::SecondSection);
	return t;
}

// 항목 설정 (vMix: 항목을 두 번 누르면 나오는 창)
class EntryDialog : public QDialog {
public:
	EntryDialog(const Playlist::Entry &e, QWidget *parent) : QDialog(parent), entry_(e)
	{
		setWindowTitle(QStringLiteral("PlayList Item - %1").arg(inputLabel(e.input)));
		setProperty("light", true);
		setMinimumWidth(440);
		const bool media = e.input && e.input->isMedia();
		auto *root = new QVBoxLayout(this);
		auto *form = new QFormLayout();
		form->setLabelAlignment(Qt::AlignRight);
		form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);

		auto *startRow = new QHBoxLayout();
		useStart_ = new QCheckBox(this);
		useStart_->setChecked(media && e.startMs >= 0);
		useStart_->setEnabled(media);
		useStart_->setToolTip(QStringLiteral("Off: play from the current position"));
		start_ = timeEdit(e.startMs, this);
		start_->setEnabled(useStart_->isChecked());
		connect(useStart_, &QCheckBox::toggled, start_, &QWidget::setEnabled);
		startRow->addWidget(useStart_);
		startRow->addWidget(start_, 1);
		form->addRow(QStringLiteral("Starting Position"), startRow);

		duration_ = timeEdit(Playlist::playsToEnd(e) ? 0 : e.durationMs, this);
		form->addRow(QStringLiteral("Duration"), duration_);
		auto *note = new QLabel(media ? QStringLiteral("0 plays to the end of the video.") : QStringLiteral("0 waits until Next is clicked."),
					this);
		form->addRow(QString(), note);
		effect_ = new QComboBox(this);
		fillEffects(effect_, e.effect, true, true);
		form->addRow(QStringLiteral("Transition"), effect_);
		ms_ = new QSpinBox(this);
		ms_->setRange(0, 60000);
		ms_->setSingleStep(100);
		ms_->setSuffix(QStringLiteral(" ms"));
		ms_->setValue(e.transitionMs);
		form->addRow(QStringLiteral("Transition Duration"), ms_);
		display_ = new QComboBox(this);
		display_->addItem(QStringLiteral("Default (Output)"), -1);
		for (int i = 0; i < core::Overlays::kCount; ++i)
			display_->addItem(QStringLiteral("Overlay %1").arg(i + 1), i);
		display_->setCurrentIndex(e.overlay + 1);
		form->addRow(QStringLiteral("Display Type"), display_);
		// 오버레이는 Overlay Settings의 효과를 쓴다
		const auto enable = [this]() {
			const bool output = display_->currentIndex() == 0;
			effect_->setEnabled(output);
			ms_->setEnabled(output);
		};
		enable();
		connect(display_, &QComboBox::currentIndexChanged, this, enable);
		root->addLayout(form);
		auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
		connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
		connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
		root->addWidget(buttons);
	}

	Playlist::Entry entry() const
	{
		Playlist::Entry e = entry_;
		const bool media = e.input && e.input->isMedia();
		if (media)
			e.startMs = useStart_->isChecked() ? start_->time().msecsSinceStartOfDay() : -1;
		const int ms = duration_->time().msecsSinceStartOfDay();
		e.untilEnd = media && ms == 0;
		if (!e.untilEnd)
			e.durationMs = ms;
		e.effect = core::Switcher::Effect(effect_->currentData().toInt());
		e.transitionMs = ms_->value();
		e.overlay = display_->currentData().toInt();
		return e;
	}

private:
	Playlist::Entry entry_;
	QCheckBox *useStart_;
	QTimeEdit *start_, *duration_;
	QComboBox *effect_, *display_;
	QSpinBox *ms_;
};

} // namespace

PlaylistWindow::PlaylistWindow(core::Studio &studio, QWidget *parent) : QDialog(parent), studio_(studio)
{
	setWindowTitle(QStringLiteral("PlayList"));
	setProperty("vmixDark", true); // vMix: 어두운 바탕에 흰 목록 (Theme.cpp)
	resize(820, 520);
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(14, 12, 14, 12);
	root->setSpacing(8);
	const auto button = [this](const QString &text) {
		auto *b = new QPushButton(text, this);
		b->setAutoDefault(false);
		return b;
	};

	// ---- 플레이리스트 고르기 ----
	auto *top = new QHBoxLayout();
	auto *create = button(QStringLiteral("New PlayList"));
	auto *erase = button(QStringLiteral("Delete PlayList"));
	for (QPushButton *b : {create, erase}) {
		b->setMinimumSize(120, 28);
		top->addWidget(b);
	}
	top->addStretch(1);
	lists_ = new QComboBox(this);
	lists_->setMinimumWidth(190);
	top->addWidget(lists_);
	root->addLayout(top);
	connect(lists_, &QComboBox::activated, this, [this](int i) {
		studio_.playlist().selectList(i);
		emit edited();
	});
	connect(create, &QPushButton::clicked, this, [this]() {
		bool ok = false;
		const QString name = QInputDialog::getText(this, QStringLiteral("New Playlist"), QStringLiteral("Name"), QLineEdit::Normal,
							   QStringLiteral("Playlist %1").arg(studio_.playlist().lists().size() + 1), &ok)
					     .trimmed();
		if (!ok || name.isEmpty())
			return;
		studio_.playlist().addList(name.toStdString());
		emit edited();
	});
	connect(erase, &QPushButton::clicked, this, [this]() {
		if (QMessageBox::question(this, windowTitle(), QStringLiteral("Delete %1?").arg(lists_->currentText())) != QMessageBox::Yes)
			return;
		studio_.playlist().removeList();
		emit edited();
	});

	// ---- Available Inputs | > < | Playlist | ▲ ▼ ----
	auto *grid = new QGridLayout();
	grid->addWidget(new QLabel(QStringLiteral("Available Inputs"), this), 0, 0);
	grid->addWidget(new QLabel(QStringLiteral("Playlist"), this), 0, 2);
	available_ = new QListWidget(this);
	available_->setSelectionMode(QAbstractItemView::ExtendedSelection);
	grid->addWidget(available_, 1, 0);
	table_ = new QTableWidget(0, 4, this);
	table_->setHorizontalHeaderLabels(
		{QStringLiteral("Input"), QStringLiteral("Duration"), QStringLiteral("Transition"), QStringLiteral("Display")});
	table_->verticalHeader()->hide();
	table_->setShowGrid(false);
	table_->setSelectionBehavior(QAbstractItemView::SelectRows);
	table_->setSelectionMode(QAbstractItemView::SingleSelection);
	table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
	table_->verticalHeader()->setDefaultSectionSize(26);
	table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
	table_->setColumnWidth(1, 80);
	table_->setColumnWidth(2, 120);
	table_->setColumnWidth(3, 80);
	table_->setToolTip(QStringLiteral("Double click an item to change its settings"));
	grid->addWidget(table_, 1, 2);
	const auto column = [&](const QString &a, const QString &b, int col) {
		auto *v = new QVBoxLayout();
		auto *one = button(a), *two = button(b);
		v->addStretch(1);
		for (QPushButton *p : {one, two}) {
			p->setFixedSize(34, 34);
			p->setStyleSheet(QStringLiteral("padding: 0;"));
			v->addWidget(p);
		}
		v->addStretch(1);
		grid->addLayout(v, 1, col);
		return std::pair(one, two);
	};
	const auto [add, remove] = column(QStringLiteral(">"), QStringLiteral("<"), 1);
	const auto [up, down] = column(QStringLiteral("▲"), QStringLiteral("▼"), 3);
	grid->setColumnStretch(0, 2);
	grid->setColumnStretch(2, 4);
	root->addLayout(grid, 1);
	connect(add, &QPushButton::clicked, this, &PlaylistWindow::addSelected);
	connect(available_, &QListWidget::itemDoubleClicked, this, &PlaylistWindow::addSelected);
	connect(remove, &QPushButton::clicked, this, [this]() {
		if (const int row = selectedRow(); row >= 0) {
			studio_.playlist().remove(row);
			emit edited();
		}
	});
	const auto move = [this](int by) {
		const int row = selectedRow(), to = row + by;
		if (row < 0 || to < 0 || to >= table_->rowCount())
			return;
		studio_.playlist().move(row, to);
		table_->selectRow(to);
		emit edited();
	};
	connect(up, &QPushButton::clicked, this, [move]() { move(-1); });
	connect(down, &QPushButton::clicked, this, [move]() { move(1); });
	connect(table_, &QTableWidget::cellDoubleClicked, this, [this](int row, int) { editEntry(row); });
	connect(table_, &QTableWidget::itemSelectionChanged, this, [this]() {
		if (!building_)
			studio_.playlist().setSelected(selectedRow());
	});

	// ---- 옵션 ----
	auto *opts = new QHBoxLayout();
	opts->setSpacing(18);
	const auto option = [&](const QString &text, const QString &tip) {
		auto *c = new QCheckBox(text, this);
		c->setToolTip(tip);
		opts->addWidget(c);
		connect(c, &QCheckBox::toggled, this, [this]() {
			if (building_)
				return;
			studio_.playlist().setOptions(loop_->isChecked(), fromSelected_->isChecked(), clearOverlays_->isChecked(),
						      manual_->isChecked());
			emit edited();
		});
		return c;
	};
	loop_ = option(QStringLiteral("Loop"), QStringLiteral("Start again from the beginning when completed"));
	fromSelected_ = option(QStringLiteral("Begin from selected item"), QStringLiteral("Start from the item selected in the list"));
	clearOverlays_ = option(QStringLiteral("Clear Overlays"), QStringLiteral("Turn off all overlays before starting"));
	manual_ = option(QStringLiteral("Manual Mode"), QStringLiteral("Only Next moves to the next item"));
	opts->insertStretch(0, 1);
	root->addLayout(opts);

	// ---- 진행 ----
	status_ = new QLabel(this);
	progress_ = new QProgressBar(this);
	progress_->setTextVisible(false);
	progress_->setFixedHeight(6);
	progress_->setRange(0, 1000);
	root->addWidget(progress_);

	auto *play = new QHBoxLayout();
	startStop_ = button(QStringLiteral("Start"));
	startStop_->setObjectName(QStringLiteral("PlaylistStart"));
	auto *prev = button(QStringLiteral("Previous"));
	auto *next = button(QStringLiteral("Next"));
	auto *close = button(QStringLiteral("Close"));
	for (QPushButton *b : {startStop_, prev, next, close})
		b->setMinimumSize(96, 32);
	connect(startStop_, &QPushButton::clicked, this, [this]() {
		Playlist &p = studio_.playlist();
		if (p.isRunning())
			p.stop();
		else
			p.start();
	});
	connect(prev, &QPushButton::clicked, this, [this]() { studio_.playlist().previous(); });
	connect(next, &QPushButton::clicked, this, [this]() { studio_.playlist().next(); });
	connect(close, &QPushButton::clicked, this, &QDialog::hide);
	close->setToolTip(QStringLiteral("The PlayList continues after this window is closed"));
	play->addWidget(status_, 1);
	play->addWidget(startStop_);
	play->addWidget(prev);
	play->addWidget(next);
	play->addWidget(close);
	root->addLayout(play);

	refresh();
}

int PlaylistWindow::selectedRow() const
{
	const auto rows = table_->selectionModel()->selectedRows();
	return rows.isEmpty() ? -1 : rows.front().row();
}

void PlaylistWindow::addSelected()
{
	bool any = false;
	for (int r = 0; r < available_->count(); ++r)
		if (available_->item(r)->isSelected())
			if (core::Input *in = studio_.inputByNumber(available_->item(r)->data(Qt::UserRole).toInt())) {
				studio_.playlist().add(in);
				any = true;
			}
	if (any) {
		table_->selectRow(table_->rowCount() - 1);
		emit edited();
	}
}

void PlaylistWindow::editEntry(int row)
{
	const auto &entries = studio_.playlist().entries();
	if (row < 0 || row >= int(entries.size()))
		return;
	auto *dlg = new EntryDialog(entries[size_t(row)], this);
	dlg->setAttribute(Qt::WA_DeleteOnClose);
	dlg->setWindowModality(Qt::ApplicationModal);
	connect(dlg, &QDialog::accepted, this, [this, dlg, row]() {
		// 창이 떠 있는 동안 (매크로 · 웹으로) 목록이 바뀌었으면 엉뚱한 항목을 고치지 않는다
		const auto &now = studio_.playlist().entries();
		const Playlist::Entry e = dlg->entry();
		if (row >= int(now.size()) || now[size_t(row)].input != e.input)
			return;
		studio_.playlist().update(row, e);
		emit edited();
	});
	dlg->show();
}

void PlaylistWindow::refresh()
{
	building_ = true;
	const Playlist &p = studio_.playlist();
	lists_->clear();
	for (const Playlist::List &l : p.lists())
		lists_->addItem(QString::fromStdString(l.name));
	lists_->setCurrentIndex(p.activeList());

	// 입력 목록 (고른 것을 그대로 둔다)
	QStringList names;
	for (const auto &in : studio_.inputs())
		names << inputLabel(in.get());
	QStringList shown;
	for (int r = 0; r < available_->count(); ++r)
		shown << available_->item(r)->text();
	if (names != shown) {
		available_->clear();
		for (const auto &in : studio_.inputs()) {
			auto *item = new QListWidgetItem(inputLabel(in.get()), available_);
			item->setData(Qt::UserRole, in->number());
		}
	}

	const int keep = selectedRow();
	const int current = p.currentIndex();
	const auto &entries = p.entries();
	table_->setRowCount(int(entries.size()));
	for (int r = 0; r < int(entries.size()); ++r) {
		const Playlist::Entry &e = entries[size_t(r)];
		const QString length = Playlist::playsToEnd(e) ? QStringLiteral("To End")
				       : e.durationMs > 0      ? clock(e.durationMs)
							       : QStringLiteral("Until Next");
		const QString effect = e.overlay >= 0 ? QString()
				       : e.effect == core::Switcher::Effect::Cut
					       ? QStringLiteral("Cut")
					       : QStringLiteral("%1 %2 ms").arg(QString::fromUtf8(core::transitions::label(e.effect))).arg(e.transitionMs);
		const QString texts[] = {(r == current ? QStringLiteral("▶ ") : QString()) + inputLabel(e.input), length, effect,
					 e.overlay >= 0 ? QStringLiteral("Overlay %1").arg(e.overlay + 1) : QStringLiteral("Output")};
		for (int c = 0; c < 4; ++c) {
			QTableWidgetItem *item = table_->item(r, c);
			if (!item)
				table_->setItem(r, c, item = new QTableWidgetItem());
			item->setText(texts[c]);
			QFont f = item->font();
			f.setBold(r == current);
			item->setFont(f);
		}
	}
	if (keep >= table_->rowCount())
		table_->clearSelection();
	loop_->setChecked(p.list().loop);
	fromSelected_->setChecked(p.list().fromSelected);
	clearOverlays_->setChecked(p.list().clearOverlays);
	manual_->setChecked(p.list().manual);
	building_ = false;
	studio_.playlist().setSelected(selectedRow());
	const QString tone = p.isRunning() ? QStringLiteral("live") : QString();
	startStop_->setText(p.isRunning() ? QStringLiteral("Stop") : QStringLiteral("Start"));
	if (startStop_->property("tone").toString() != tone) {
		startStop_->setProperty("tone", tone);
		startStop_->style()->unpolish(startStop_);
		startStop_->style()->polish(startStop_);
	}
	tickProgress();
}

void PlaylistWindow::tickProgress()
{
	const Playlist &p = studio_.playlist();
	if (!p.isRunning()) {
		status_->setText(p.entries().empty() ? QStringLiteral("Select an input and click > to add it to the Playlist.")
						     : QStringLiteral("Stopped"));
		progress_->setValue(0);
		return;
	}
	const int i = p.currentIndex();
	const int64_t elapsed = p.elapsedMs(), length = p.lengthMs(i);
	status_->setText(QStringLiteral("%1 of %2   %3   %4 / %5")
				 .arg(i + 1)
				 .arg(p.entries().size())
				 .arg(inputLabel(p.entries()[size_t(i)].input), clock(elapsed),
				      length > 0 ? clock(length) : QStringLiteral("--:--:--")));
	progress_->setValue(length > 0 ? int(std::min<int64_t>(1000, elapsed * 1000 / length)) : 0);
}

} // namespace goyo::ui
