// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/PlaylistWindow.h"

#include "core/Input.h"
#include "core/Studio.h"
#include "ui/Theme.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QProgressBar>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

namespace goyo::ui {

namespace {

using Playlist = core::Playlist;
using Effect = core::Switcher::Effect;

QString clock(int64_t ms)
{
	if (ms < 0)
		ms = 0;
	const int64_t s = ms / 1000;
	return QStringLiteral("%1:%2").arg(s / 60, 2, 10, QLatin1Char('0')).arg(s % 60, 2, 10, QLatin1Char('0'));
}

QString inputLabel(const core::Input *in)
{
	return in ? QStringLiteral("%1  %2").arg(in->number()).arg(QString::fromStdString(in->name())) : QString();
}

enum Column { ColNumber, ColInput, ColLength, ColUntilEnd, ColEffect, ColCount };

} // namespace

PlaylistWindow::PlaylistWindow(core::Studio &studio, QWidget *parent) : QDialog(parent), studio_(studio)
{
	setWindowTitle(QStringLiteral("PlayList"));
	resize(720, 460);
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(14, 12, 14, 12);
	root->setSpacing(8);

	// ---- 상태 + 진행 ----
	status_ = new QLabel(this);
	status_->setObjectName(QStringLiteral("PlaylistStatus"));
	root->addWidget(status_);
	progress_ = new QProgressBar(this);
	progress_->setTextVisible(false);
	progress_->setFixedHeight(6);
	progress_->setRange(0, 1000);
	root->addWidget(progress_);

	// ---- 항목 표 ----
	table_ = new QTableWidget(0, ColCount, this);
	table_->setObjectName(QStringLiteral("PlaylistTable"));
	table_->setHorizontalHeaderLabels({QStringLiteral("#"), QStringLiteral("Input"), QStringLiteral("Duration"),
					   QStringLiteral("To End"), QStringLiteral("Transition")});
	table_->verticalHeader()->hide();
	// macOS 기본 스타일이 표 머리글을 흰색으로 그려서 머리글 위젯에 직접 지정한다
	table_->horizontalHeader()->setStyleSheet(QStringLiteral(
		"QHeaderView { background-color: #1c1d25; border: none; }"
		"QHeaderView::section { background-color: #1c1d25; color: #9ea3b0; border: none;"
		" border-bottom: 1px solid #2a2d38; border-right: 1px solid #22242c; padding: 4px 6px; font-weight: 600; }"));
	table_->setSelectionBehavior(QAbstractItemView::SelectRows);
	table_->setSelectionMode(QAbstractItemView::SingleSelection);
	table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
	table_->horizontalHeader()->setSectionResizeMode(ColInput, QHeaderView::Stretch);
	table_->setColumnWidth(ColNumber, 36);
	table_->setColumnWidth(ColLength, 110);
	table_->setColumnWidth(ColUntilEnd, 64);
	table_->setColumnWidth(ColEffect, 104);
	table_->verticalHeader()->setDefaultSectionSize(32);
	// 두 번 누르면 그 항목부터 재생
	connect(table_, &QTableWidget::cellDoubleClicked, this, [this](int row, int) { studio_.playlist().start(row); });
	root->addWidget(table_, 1);

	// ---- 편집 버튼 ----
	auto *editRow = new QHBoxLayout();
	add_ = new QPushButton(theme::icon(QStringLiteral("plus")), QStringLiteral("Add Input"), this);
	connect(add_, &QPushButton::clicked, this, &PlaylistWindow::showAddMenu);
	auto *remove = new QPushButton(theme::icon(QStringLiteral("trash")), QStringLiteral("Delete"), this);
	connect(remove, &QPushButton::clicked, this, [this]() {
		const int row = selectedRow();
		if (row >= 0) {
			studio_.playlist().remove(row);
			emit edited();
		}
	});
	auto *up = new QPushButton(QStringLiteral("▲ Up"), this);
	connect(up, &QPushButton::clicked, this, [this]() {
		const int row = selectedRow();
		if (row > 0) {
			studio_.playlist().move(row, row - 1);
			table_->selectRow(row - 1);
			emit edited();
		}
	});
	auto *down = new QPushButton(QStringLiteral("▼ Down"), this);
	connect(down, &QPushButton::clicked, this, [this]() {
		const int row = selectedRow();
		if (row >= 0 && row + 1 < table_->rowCount()) {
			studio_.playlist().move(row, row + 1);
			table_->selectRow(row + 1);
			emit edited();
		}
	});
	loop_ = new QCheckBox(QStringLiteral("Loop"), this);
	loop_->setToolTip(QStringLiteral("Return to the first entry after the last"));
	connect(loop_, &QCheckBox::toggled, this, [this](bool on) {
		if (building_)
			return;
		studio_.playlist().setLoop(on);
		emit edited();
	});
	editRow->addWidget(add_);
	editRow->addWidget(remove);
	editRow->addWidget(up);
	editRow->addWidget(down);
	editRow->addStretch(1);
	editRow->addWidget(loop_);
	root->addLayout(editRow);

	// ---- 재생 버튼 ----
	auto *playRow = new QHBoxLayout();
	auto *prev = new QPushButton(QStringLiteral("◀◀ Previous"), this);
	connect(prev, &QPushButton::clicked, this, [this]() { studio_.playlist().previous(); });
	startStop_ = new QPushButton(this);
	startStop_->setObjectName(QStringLiteral("PlaylistStart"));
	startStop_->setMinimumWidth(160);
	connect(startStop_, &QPushButton::clicked, this, [this]() {
		Playlist &p = studio_.playlist();
		if (p.isRunning())
			p.stop();
		else
			p.start(std::max(0, selectedRow()));
	});
	auto *next = new QPushButton(QStringLiteral("Next ▶▶"), this);
	connect(next, &QPushButton::clicked, this, [this]() { studio_.playlist().next(); });
	auto *close = new QPushButton(QStringLiteral("Close"), this);
	close->setToolTip(QStringLiteral("The PlayList continues after this window is closed"));
	connect(close, &QPushButton::clicked, this, &QDialog::hide);
	playRow->addWidget(prev);
	playRow->addWidget(startStop_);
	playRow->addWidget(next);
	playRow->addStretch(1);
	playRow->addWidget(close);
	root->addLayout(playRow);

	refresh();
}

int PlaylistWindow::selectedRow() const
{
	const auto rows = table_->selectionModel()->selectedRows();
	return rows.isEmpty() ? -1 : rows.front().row();
}

void PlaylistWindow::showAddMenu()
{
	QMenu menu(this);
	for (const auto &in : studio_.inputs()) {
		core::Input *input = in.get();
		menu.addAction(inputLabel(input), this, [this, input]() {
			studio_.playlist().add(input);
			table_->selectRow(int(studio_.playlist().entries().size()) - 1);
			emit edited();
		});
	}
	if (menu.isEmpty())
		menu.addAction(QStringLiteral("Input not found"))->setEnabled(false);
	menu.exec(add_->mapToGlobal(QPoint(0, add_->height())));
}

void PlaylistWindow::refresh()
{
	// 표 구조(항목 입력 순서)가 바뀌었을 때만 다시 만든다: 길이 칸을 고치는 중에 포커스를 잃지 않게
	QList<const core::Input *> now;
	for (const Playlist::Entry &e : studio_.playlist().entries())
		now << e.input;
	if (now != shownInputs_)
		rebuildTable();
	else
		for (int r = 0; r < table_->rowCount(); ++r)
			if (auto *item = table_->item(r, ColInput))
				item->setText(inputLabel(now[r])); // 입력 이름·번호 변경
	building_ = true;
	loop_->setChecked(studio_.playlist().loop());
	building_ = false;
	updateHighlight();
	tickProgress();
}

void PlaylistWindow::rebuildTable()
{
	building_ = true;
	const int keep = selectedRow();
	const auto &entries = studio_.playlist().entries();
	shownInputs_.clear();
	table_->setRowCount(int(entries.size()));
	for (int r = 0; r < int(entries.size()); ++r) {
		const Playlist::Entry &e = entries[size_t(r)];
		shownInputs_ << e.input;
		auto *num = new QTableWidgetItem(QString::number(r + 1));
		num->setTextAlignment(Qt::AlignCenter);
		table_->setItem(r, ColNumber, num);
		table_->setItem(r, ColInput, new QTableWidgetItem(inputLabel(e.input)));

		const bool media = e.input && e.input->isMedia();
		auto *length = new QDoubleSpinBox(table_);
		length->setRange(0.5, 3600.0);
		length->setDecimals(1);
		length->setButtonSymbols(QAbstractSpinBox::NoButtons);
		length->setSuffix(QStringLiteral(" seconds"));
		length->setSingleStep(1.0);
		length->setValue(double(e.durationMs) / 1000.0);
		length->setEnabled(!(media && e.untilEnd));
		length->setToolTip(media && e.untilEnd ? QStringLiteral("Play to the end of the video") : QStringLiteral("Time to display"));
		connect(length, &QDoubleSpinBox::valueChanged, this, [this, r](double sec) {
			if (building_)
				return;
			Playlist::Entry entry = studio_.playlist().entries()[size_t(r)];
			entry.durationMs = int(sec * 1000.0);
			studio_.playlist().update(r, entry);
			emit edited();
		});
		table_->setCellWidget(r, ColLength, length);

		auto *untilEnd = new QCheckBox(table_);
		untilEnd->setChecked(media && e.untilEnd);
		untilEnd->setEnabled(media);
		untilEnd->setToolTip(media ? QStringLiteral("Next when the video ends") : QStringLiteral("Video inputs only"));
		connect(untilEnd, &QCheckBox::toggled, this, [this, r, length](bool on) {
			if (building_)
				return;
			Playlist::Entry entry = studio_.playlist().entries()[size_t(r)];
			entry.untilEnd = on;
			studio_.playlist().update(r, entry);
			length->setEnabled(!on);
			emit edited();
		});
		auto *cell = new QWidget(table_);
		auto *cl = new QHBoxLayout(cell);
		cl->setContentsMargins(0, 0, 0, 0);
		cl->addWidget(untilEnd, 0, Qt::AlignCenter);
		table_->setCellWidget(r, ColUntilEnd, cell);

		auto *effect = new QComboBox(table_);
		effect->addItem(QStringLiteral("CUT"), int(Effect::Cut));
		effect->addItem(QStringLiteral("FADE"), int(Effect::Fade));
		if (core::Switcher::isEffectAvailable(Effect::Merge))
			effect->addItem(QStringLiteral("MERGE"), int(Effect::Merge));
		effect->addItem(QStringLiteral("WIPE"), int(Effect::Wipe));
		effect->setCurrentIndex(std::max(0, effect->findData(int(e.effect))));
		connect(effect, &QComboBox::currentIndexChanged, this, [this, r, effect](int) {
			if (building_)
				return;
			Playlist::Entry entry = studio_.playlist().entries()[size_t(r)];
			entry.effect = Effect(effect->currentData().toInt());
			studio_.playlist().update(r, entry);
			emit edited();
		});
		table_->setCellWidget(r, ColEffect, effect);
	}
	if (keep >= 0 && keep < table_->rowCount())
		table_->selectRow(keep);
	building_ = false;
}

void PlaylistWindow::updateHighlight()
{
	const int current = studio_.playlist().currentIndex();
	for (int r = 0; r < table_->rowCount(); ++r) {
		for (int c : {int(ColNumber), int(ColInput)}) {
			if (QTableWidgetItem *item = table_->item(r, c)) {
				QFont f = item->font();
				f.setBold(r == current);
				item->setFont(f);
				item->setForeground(r == current ? QColor(0x3f, 0xcf, 0x5a) : QColor(0xe6, 0xe8, 0xee));
			}
		}
		if (QTableWidgetItem *num = table_->item(r, ColNumber))
			num->setText(r == current ? QStringLiteral("▶") : QString::number(r + 1));
	}
}

void PlaylistWindow::tickProgress()
{
	const Playlist &p = studio_.playlist();
	const bool running = p.isRunning();
	startStop_->setText(running ? QStringLiteral("■ Stop") : QStringLiteral("▶ Start"));
	startStop_->setProperty("tone", running ? QStringLiteral("live") : QString());
	startStop_->style()->unpolish(startStop_);
	startStop_->style()->polish(startStop_);
	const int n = int(p.entries().size());
	if (!running) {
		status_->setText(n == 0 ? QStringLiteral("The PlayList is empty. Add inputs to it.")
					: QStringLiteral("Stopped, %1 entries%2. Double click an entry to start from it")
						  .arg(n)
						  .arg(p.loop() ? QStringLiteral(", Loop") : QString()));
		progress_->setValue(0);
		return;
	}
	const int i = p.currentIndex();
	const int64_t elapsed = p.elapsedMs();
	const int64_t length = p.lengthMs(i);
	const core::Input *in = p.entries()[size_t(i)].input;
	status_->setText(QStringLiteral("Playing %1/%2, %3, %4 / %5")
				 .arg(i + 1)
				 .arg(n)
				 .arg(inputLabel(in))
				 .arg(clock(elapsed))
				 .arg(length > 0 ? clock(length) : QStringLiteral("--:--")));
	progress_->setValue(length > 0 ? int(std::min<int64_t>(1000, elapsed * 1000 / length)) : 0);
}

} // namespace goyo::ui
