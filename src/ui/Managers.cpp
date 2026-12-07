// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/Managers.h"

#include "core/Input.h"
#include "core/Outputs.h"
#include "core/Performance.h"
#include "core/Picture.h"
#include "core/Studio.h"
#include "ui/InputTile.h"
#include "ui/Theme.h"

#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace goyo::ui {

namespace {

QTableWidget *makeTable(const QStringList &columns, QWidget *parent)
{
	auto *t = new QTableWidget(0, int(columns.size()), parent);
	t->setHorizontalHeaderLabels(columns);
	t->verticalHeader()->hide();
	t->setEditTriggers(QAbstractItemView::NoEditTriggers);
	t->setSelectionBehavior(QAbstractItemView::SelectRows);
	t->setSelectionMode(QAbstractItemView::SingleSelection);
	t->horizontalHeader()->setHighlightSections(false);
	t->verticalHeader()->setDefaultSectionSize(24);
	return t;
}

void setCell(QTableWidget *t, int row, int col, const QString &text)
{
	if (QTableWidgetItem *it = t->item(row, col)) {
		if (it->text() != text)
			it->setText(text);
	} else {
		t->setItem(row, col, new QTableWidgetItem(text));
	}
}

QString inputText(const core::Input *in)
{
	return in ? QStringLiteral("%1 %2").arg(in->number()).arg(QString::fromStdString(in->name())) : QString();
}

QString valueText(const core::Macros::Step &s)
{
	switch (core::Macros::info(s.action).value) {
	case core::Macros::Value::Effect:
		return QString::fromUtf8(core::transitions::label(core::transitions::fromInt(s.value)));
	case core::Macros::Value::Channel:
		return QString::number(s.value + 1);
	case core::Macros::Value::Ms:
		return QStringLiteral("%1 ms").arg(s.value);
	case core::Macros::Value::Percent:
		return QStringLiteral("%1%").arg(s.value);
	case core::Macros::Value::None:
		break;
	}
	return {};
}

} // namespace

// ---------------------------------------------------------------- Triggers Manager

TriggersManager::TriggersManager(core::Studio &studio, QWidget *parent) : QDialog(parent)
{
	setWindowTitle(QStringLiteral("Triggers Manager"));
	resize(820, 420);
	auto *v = new QVBoxLayout(this);
	auto *table = makeTable({QStringLiteral("Source Input"), QStringLiteral("Trigger"), QStringLiteral("Function"),
				 QStringLiteral("Input"), QStringLiteral("Value"), QStringLiteral("Delay")},
				this);
	table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
	for (const auto &in : studio.inputs())
		for (const core::Triggers::Trigger &t : studio.triggers().of(in.get())) {
			const int r = table->rowCount();
			table->insertRow(r);
			setCell(table, r, 0, inputText(in.get()));
			table->item(r, 0)->setData(Qt::UserRole, in->number());
			QString event = QString::fromUtf8(core::Triggers::eventLabel(t.event));
			if (core::Triggers::needsTime(t.event))
				event += QStringLiteral(" (%1 s)").arg(t.timeMs / 1000.0);
			setCell(table, r, 1, event);
			setCell(table, r, 2, QString::fromUtf8(core::Macros::info(t.step.action).label));
			setCell(table, r, 3, inputText(t.step.input));
			setCell(table, r, 4, valueText(t.step));
			setCell(table, r, 5, t.delayMs ? QStringLiteral("%1 ms").arg(t.delayMs) : QString());
		}
	v->addWidget(table, 1);
	if (table->rowCount() == 0)
		v->addWidget(new QLabel(QStringLiteral("There are no triggers. Add them in Input Settings > Triggers."), this));
	auto *h = new QHBoxLayout();
	auto *go = new QPushButton(QStringLiteral("Go To Input Settings"), this);
	go->setEnabled(false);
	auto *close = new QPushButton(QStringLiteral("Close"), this);
	h->addWidget(go);
	h->addStretch(1);
	h->addWidget(close);
	v->addLayout(h);
	const auto open = [this, table, &studio]() {
		const int r = table->currentRow();
		if (r < 0)
			return;
		core::Input *in = studio.inputByNumber(table->item(r, 0)->data(Qt::UserRole).toInt());
		QDialog::accept();
		if (in)
			emit inputRequested(in);
	};
	connect(table, &QTableWidget::itemSelectionChanged, this, [go, table]() { go->setEnabled(table->currentRow() >= 0); });
	connect(table, &QTableWidget::cellDoubleClicked, this, open);
	connect(go, &QPushButton::clicked, this, open);
	connect(close, &QPushButton::clicked, this, &QDialog::reject);
}

// ---------------------------------------------------------------- Audio Bus Manager

AudioBusManager::AudioBusManager(core::Studio &studio, QWidget *parent) : QDialog(parent), studio_(studio)
{
	setWindowTitle(QStringLiteral("Audio Bus Manager"));
	resize(520, 460);
	auto *v = new QVBoxLayout(this);
	filter_ = new QComboBox(this);
	filter_->addItem(QStringLiteral("All Inputs"), -1);
	filter_->addItem(QStringLiteral("Camera"), int(core::Input::Kind::Camera));
	filter_->addItem(QStringLiteral("Video"), int(core::Input::Kind::Media));
	filter_->addItem(QStringLiteral("List"), int(core::Input::Kind::List));
	filter_->addItem(QStringLiteral("Audio"), int(core::Input::Kind::Audio));
	filter_->addItem(QStringLiteral("Stream / SRT"), int(core::Input::Kind::Srt));
	filter_->addItem(QStringLiteral("Web Browser"), int(core::Input::Kind::Browser));
	v->addWidget(filter_);
	table_ = makeTable({QStringLiteral("Input"), QStringLiteral("M"), QStringLiteral("A"), QStringLiteral("B"), QString()}, this);
	table_->setSelectionMode(QAbstractItemView::NoSelection);
	table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Fixed);
	table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
	for (int c = 1; c < 5; ++c)
		table_->setColumnWidth(c, 44);
	v->addWidget(table_, 1);
	auto *close = new QPushButton(QStringLiteral("Close"), this);
	v->addWidget(close, 0, Qt::AlignRight);
	connect(close, &QPushButton::clicked, this, &QDialog::close);
	connect(filter_, &QComboBox::currentIndexChanged, this, &AudioBusManager::refresh);
	connect(table_, &QTableWidget::cellClicked, this, [this](int row, int col) {
		core::Input *in = studio_.inputByNumber(table_->item(row, 0)->data(Qt::UserRole).toInt());
		if (!in || col == 0)
			return;
		if (col == 4) {
			emit audioRequested(in);
			return;
		}
		const uint32_t bus = 1u << (col - 1);
		studio_.setInputBus(in, bus, !(in->buses() & bus));
		refresh();
	});
	refresh();
}

void AudioBusManager::refresh()
{
	const int kind = filter_->currentData().toInt();
	std::vector<core::Input *> list;
	for (const auto &in : studio_.inputs())
		if (in->hasAudio() && (kind < 0 || int(in->kind()) == kind))
			list.push_back(in.get());
	table_->setRowCount(int(list.size()));
	for (int r = 0; r < int(list.size()); ++r) {
		setCell(table_, r, 0, inputText(list[size_t(r)]));
		table_->item(r, 0)->setData(Qt::UserRole, list[size_t(r)]->number());
		for (int b = 0; b < 3; ++b) {
			const bool on = list[size_t(r)]->buses() & (1u << b);
			setCell(table_, r, 1 + b, on ? QStringLiteral("MAB").mid(b, 1) : QString());
			table_->item(r, 1 + b)->setTextAlignment(Qt::AlignCenter);
			table_->item(r, 1 + b)->setBackground(on ? QColor(0x1e9c3b) : QColor(0x2a2a2a));
			table_->item(r, 1 + b)->setForeground(Qt::white);
		}
		setCell(table_, r, 4, QString());
		table_->item(r, 4)->setIcon(theme::icon(QStringLiteral("gear"), Qt::white));
		table_->item(r, 4)->setToolTip(QStringLiteral("Audio Settings"));
	}
}

// ---------------------------------------------------------------- Statistics

StatisticsDialog::StatisticsDialog(core::Studio &studio, QWidget *parent)
	: QDialog(parent),
	  studio_(studio),
	  perf_(std::make_unique<core::Performance>(studio.outputs()))
{
	setWindowTitle(QStringLiteral("Statistics"));
	resize(760, 420);
	auto *v = new QVBoxLayout(this);
	auto *tabs = new QTabWidget(this);
	inputs_ = makeTable({QStringLiteral("Input"), QStringLiteral("Type"), QStringLiteral("Video"), QStringLiteral("Audio"),
			     QStringLiteral("Position")},
			    tabs);
	inputs_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
	outputs_ = makeTable({QStringLiteral("Output"), QStringLiteral("Status"), QStringLiteral("Frames"),
			      QStringLiteral("Dropped"), QStringLiteral("Data")},
			     tabs);
	outputs_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
	tabs->addTab(outputs_, QStringLiteral("Outputs"));
	tabs->addTab(inputs_, QStringLiteral("Inputs"));
	v->addWidget(tabs, 1);
	auto *h = new QHBoxLayout();
	auto *refreshButton = new QPushButton(QStringLiteral("Refresh"), this);
	auto *reset = new QPushButton(QStringLiteral("Reset"), this);
	auto *close = new QPushButton(QStringLiteral("Close"), this);
	h->addWidget(refreshButton);
	h->addWidget(reset);
	h->addStretch(1);
	h->addWidget(close);
	v->addLayout(h);
	connect(refreshButton, &QPushButton::clicked, this, &StatisticsDialog::refresh);
	connect(reset, &QPushButton::clicked, this, [this]() {
		perf_->reset();
		refresh();
	});
	connect(close, &QPushButton::clicked, this, &QDialog::close);
	auto *timer = new QTimer(this);
	timer->setInterval(1000);
	connect(timer, &QTimer::timeout, this, &StatisticsDialog::refresh);
	timer->start();
	refresh();
}

StatisticsDialog::~StatisticsDialog() = default;

void StatisticsDialog::refresh()
{
	const core::PerfSample s = perf_->sample();
	core::Outputs &out = studio_.outputs();
	const auto stats = out.channelStats();
	outputs_->setRowCount(2 + int(stats.size()));
	const auto row = [this](int r, const QString &name, const QString &state, qint64 frames, qint64 dropped, const QString &data) {
		setCell(outputs_, r, 0, name);
		setCell(outputs_, r, 1, state);
		setCell(outputs_, r, 2, QString::number(frames));
		setCell(outputs_, r, 3, QString::number(dropped));
		setCell(outputs_, r, 4, data);
	};
	row(0, QStringLiteral("Renderer"), QStringLiteral("%1 fps, %2 ms").arg(s.activeFps, 0, 'f', 2).arg(s.renderMs, 0, 'f', 1),
	    s.renderedFrames, s.laggedFrames, {});
	row(1, QStringLiteral("Encoders"), s.encodedFrames ? QStringLiteral("Active") : QStringLiteral("Idle"), s.encodedFrames,
	    s.skippedFrames, {});
	for (size_t i = 0; i < stats.size(); ++i)
		row(2 + int(i), QStringLiteral("Stream %1 %2").arg(i + 1).arg(QString::fromStdString(stats[i].name)),
		    QString::fromUtf8(core::Outputs::stateText(stats[i].state)), stats[i].totalFrames, stats[i].droppedFrames,
		    QStringLiteral("%1 MB").arg(double(stats[i].totalBytes) / 1048576.0, 0, 'f', 1));

	inputs_->setRowCount(int(studio_.inputs().size()));
	int r = 0;
	for (const auto &in : studio_.inputs()) {
		obs_source_t *src = in->content();
		const uint32_t w = src ? obs_source_get_width(src) : 0, h = src ? obs_source_get_height(src) : 0;
		setCell(inputs_, r, 0, inputText(in.get()));
		setCell(inputs_, r, 1, QString::fromUtf8(core::Input::kindKey(in->kind())));
		setCell(inputs_, r, 2, w && h ? QStringLiteral("%1 x %2").arg(w).arg(h) : QStringLiteral("None"));
		setCell(inputs_, r, 3, !in->hasAudio() ? QStringLiteral("None") : in->isMuted() ? QStringLiteral("Off") : QStringLiteral("On"));
		setCell(inputs_, r, 4,
			in->isMedia() ? QStringLiteral("%1 / %2 s").arg(in->mediaTimeMs() / 1000).arg(in->mediaDurationMs() / 1000)
				      : QString());
		++r;
	}
}

// ---------------------------------------------------------------- Snapshot

QImage grabOutput()
{
	obs_video_info ovi = {};
	if (!obs_get_video_info(&ovi))
		return {};
	const int w = int(ovi.base_width), h = int(ovi.base_height);
	QImage out(w, h, QImage::Format_ARGB32_Premultiplied);
	out.fill(Qt::black);
	QPainter p(&out);
	// 채널을 아래에서 위로 겹친다 (0 = 프로그램, 1~8 = 오버레이)
	for (uint32_t ch = 0; ch <= core::Overlays::kCount; ++ch) {
		OBSSourceAutoRelease s = obs_get_output_source(ch);
		const auto px = s ? core::picture::grab(s, uint32_t(w), uint32_t(h)) : std::vector<uint8_t>();
		if (!px.empty())
			p.drawImage(0, 0, QImage(px.data(), w, h, w * 4, QImage::Format_RGBA8888_Premultiplied));
	}
	return out;
}

QImage grabInput(core::Input *input)
{
	obs_source_t *s = input ? input->source() : nullptr;
	const int w = s ? int(obs_source_get_width(s)) : 0, h = s ? int(obs_source_get_height(s)) : 0;
	const auto px = w && h ? core::picture::grab(s, uint32_t(w), uint32_t(h)) : std::vector<uint8_t>();
	return px.empty() ? QImage() : QImage(px.data(), w, h, w * 4, QImage::Format_RGBA8888_Premultiplied).copy();
}

void saveSnapshot(const QImage &image, const QString &name, QWidget *parent)
{
	if (image.isNull()) {
		QMessageBox::warning(parent, QStringLiteral("Snapshot"), QStringLiteral("There is no picture to save."));
		return;
	}
	QString safe = name;
	safe.replace(QLatin1Char('/'), QLatin1Char('-')).replace(QLatin1Char(':'), QLatin1Char('-'));
	const QString path = QFileDialog::getSaveFileName(
		parent, QStringLiteral("Create Snapshot"),
		QDir(QStandardPaths::writableLocation(QStandardPaths::PicturesLocation))
			.filePath(QStringLiteral("%1 %2.png").arg(safe, QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH-mm-ss")))),
		QStringLiteral("PNG (*.png);;JPEG (*.jpg *.jpeg);;BMP (*.bmp)"));
	if (path.isEmpty())
		return;
	if (!image.save(path))
		QMessageBox::warning(parent, QStringLiteral("Snapshot"), QStringLiteral("Unable to save %1").arg(QDir::toNativeSeparators(path)));
}

} // namespace goyo::ui
