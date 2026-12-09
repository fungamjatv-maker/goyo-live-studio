// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/Managers.h"

#include "core/Input.h"
#include "core/Outputs.h"
#include "core/Performance.h"
#include "core/Picture.h"
#include "core/Studio.h"
#include "ui/InputTile.h"
#include "ui/ShortcutDialog.h"
#include "ui/Theme.h"
#include "ui/VmixWidgets.h"

#include <graphics/srgb.h>
#include <algorithm>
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
#include <QTableWidget>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace goyo::ui {

namespace {

constexpr int kBusCell = 32; // Audio Bus Manager 칸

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

// vMix 창 모양: 흰 본문 + 어두운 아래 줄. 돌려준 레이아웃에 아래 단추를 넣는다
QHBoxLayout *vmixFrame(QDialog *dialog, QWidget *body)
{
	auto *root = new QVBoxLayout(dialog);
	root->setContentsMargins(0, 0, 0, 0);
	root->setSpacing(0);
	root->addWidget(body, 1);
	auto *foot = new QWidget(dialog);
	foot->setObjectName(QStringLiteral("AudioFoot"));
	foot->setAttribute(Qt::WA_StyledBackground);
	auto *h = new QHBoxLayout(foot);
	h->setContentsMargins(8, 8, 8, 8);
	root->addWidget(foot);
	return h;
}

QWidget *lightBody(QDialog *dialog)
{
	auto *w = new QWidget(dialog);
	w->setProperty("light", true);
	w->setAttribute(Qt::WA_StyledBackground);
	return w;
}

// Input Select 창과 같은 이름
QString kindName(core::Input::Kind kind)
{
	using K = core::Input::Kind;
	switch (kind) {
	case K::Camera: return QStringLiteral("Camera");
	case K::Screen: return QStringLiteral("Desktop Capture");
	case K::Media: return QStringLiteral("Video");
	case K::Image: return QStringLiteral("Image");
	case K::Title:
	case K::Template: return QStringLiteral("Title");
	case K::Srt: return QStringLiteral("Stream / SRT");
	case K::Color: return QStringLiteral("Colour");
	case K::Audio: return QStringLiteral("Audio Input");
	case K::Browser: return QStringLiteral("Web Browser");
	case K::PowerPoint: return QStringLiteral("PowerPoint");
	case K::Photos: return QStringLiteral("Photos");
	case K::Virtual: return QStringLiteral("Virtual");
	case K::List: return QStringLiteral("List");
	case K::Mix: return QStringLiteral("Mix");
	case K::Ndi: return QStringLiteral("NDI");
	case K::SyncTest: return QStringLiteral("Colour Bars");
	default: return QString::fromUtf8(core::Input::kindKey(kind));
	}
}

QPushButton *footButton(const QString &text, QWidget *parent)
{
	auto *b = new QPushButton(text, parent);
	b->setObjectName(QStringLiteral("AudioClose"));
	b->setAutoDefault(false);
	b->setMinimumHeight(32);
	return b;
}

} // namespace

// ---------------------------------------------------------------- Triggers Manager

TriggersManager::TriggersManager(core::Studio &studio, QWidget *parent) : QDialog(parent)
{
	setWindowTitle(QStringLiteral("Triggers Manager"));
	resize(820, 420);
	QWidget *body = lightBody(this);
	QHBoxLayout *h = vmixFrame(this, body);
	auto *v = new QVBoxLayout(body);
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
			setCell(table, r, 4, stepValueText(t.step));
			setCell(table, r, 5, t.delayMs ? QStringLiteral("%1 ms").arg(t.delayMs) : QString());
		}
	v->addWidget(table, 1);
	if (table->rowCount() == 0)
		v->addWidget(new QLabel(QStringLiteral("There are no triggers. Add them in Input Settings > Triggers."), this));
	auto *go = footButton(QStringLiteral("Go To Input Settings"), this);
	go->setEnabled(false);
	auto *close = footButton(QStringLiteral("Close"), this);
	h->addWidget(go);
	h->addStretch(1);
	h->addWidget(close);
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
	setObjectName(QStringLiteral("BusManager"));
	setWindowTitle(QStringLiteral("Audio Bus Manager"));
	resize(560, 400);
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(0, 0, 0, 0);
	root->setSpacing(0);
	// 위: 입력 종류 + 버스 이름
	auto *bar = new QWidget(this);
	bar->setObjectName(QStringLiteral("AudioFoot"));
	bar->setAttribute(Qt::WA_StyledBackground);
	auto *bl = new QHBoxLayout(bar);
	bl->setContentsMargins(12, 10, 12, 10);
	bl->setSpacing(0);
	filter_ = new QComboBox(bar);
	filter_->setMinimumWidth(230);
	filter_->addItem(QStringLiteral("All"), -1);
	filter_->addItem(QStringLiteral("Camera"), int(core::Input::Kind::Camera));
	filter_->addItem(QStringLiteral("Video"), int(core::Input::Kind::Media));
	filter_->addItem(QStringLiteral("List"), int(core::Input::Kind::List));
	filter_->addItem(QStringLiteral("Audio"), int(core::Input::Kind::Audio));
	filter_->addItem(QStringLiteral("NDI"), int(core::Input::Kind::Ndi));
	filter_->addItem(QStringLiteral("Stream / SRT"), int(core::Input::Kind::Srt));
	filter_->addItem(QStringLiteral("Web Browser"), int(core::Input::Kind::Browser));
	bl->addWidget(filter_);
	bl->addStretch(1);
	for (int b = 0; b < core::AudioMixer::kBusCount; ++b) {
		auto *l = new QLabel(QString(QLatin1Char(core::AudioMixer::busLetter(b))), bar);
		l->setObjectName(QStringLiteral("BusHead"));
		l->setAlignment(Qt::AlignCenter);
		l->setFixedWidth(kBusCell);
		bl->addWidget(l);
	}
	root->addWidget(bar);
	table_ = makeTable(QStringList(2 + core::AudioMixer::kBusCount), this);
	table_->setObjectName(QStringLiteral("BusTable"));
	table_->setFrameShape(QFrame::NoFrame);
	table_->setShowGrid(false);
	table_->setFocusPolicy(Qt::NoFocus);
	table_->setSelectionMode(QAbstractItemView::NoSelection);
	table_->horizontalHeader()->hide();
	table_->verticalHeader()->setDefaultSectionSize(32);
	table_->horizontalHeader()->setMinimumSectionSize(kBusCell);
	table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Fixed);
	table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
	for (int c = 1; c < table_->columnCount(); ++c)
		table_->setColumnWidth(c, kBusCell);
	auto *tl = new QHBoxLayout();
	tl->setContentsMargins(12, 8, 12, 8);
	tl->addWidget(table_);
	root->addLayout(tl, 1);
	connect(filter_, &QComboBox::currentIndexChanged, this, &AudioBusManager::refresh);
	refresh();
}

void AudioBusManager::refresh()
{
	const int kind = filter_->currentData().toInt();
	std::vector<core::Input *> list;
	for (const auto &in : studio_.inputs())
		if (in->hasAudio() && (kind < 0 || int(in->kind()) == kind))
			list.push_back(in.get());
	QString shape; // 줄이 그대로면 단추 상태만 바꾼다
	for (const core::Input *in : list)
		shape += inputText(in) + QLatin1Char('\n');
	if (shape != shape_) {
		shape_ = shape;
		table_->setRowCount(0);
		table_->setRowCount(int(list.size()));
		for (int r = 0; r < int(list.size()); ++r) {
			const int number = list[size_t(r)]->number();
			setCell(table_, r, 0, inputText(list[size_t(r)]));
			auto *gear = new QToolButton(table_);
			gear->setObjectName(QStringLiteral("BusGear"));
			gear->setIcon(theme::icon(QStringLiteral("gear"), Qt::white));
			gear->setToolTip(QStringLiteral("Bus Mixer"));
			connect(gear, &QToolButton::clicked, this, [this, number]() {
				if (core::Input *in = studio_.inputByNumber(number))
					emit audioRequested(in);
			});
			table_->setCellWidget(r, 1, gear);
			for (int b = 0; b < core::AudioMixer::kBusCount; ++b) {
				auto *cell = new QToolButton(table_);
				cell->setObjectName(QStringLiteral("BusCell"));
				cell->setCheckable(true);
				cell->setAccessibleName(QStringLiteral("Input %1 bus %2").arg(number).arg(QLatin1Char(core::AudioMixer::busLetter(b))));
				connect(cell, &QToolButton::clicked, this, [this, number, b](bool on) {
					if (core::Input *in = studio_.inputByNumber(number))
						studio_.setInputBus(in, 1u << b, on);
				});
				table_->setCellWidget(r, 2 + b, cell);
			}
		}
	}
	for (int r = 0; r < int(list.size()); ++r)
		for (int b = 0; b < core::AudioMixer::kBusCount; ++b)
			static_cast<QToolButton *>(table_->cellWidget(r, 2 + b))->setChecked(list[size_t(r)]->buses() & (1u << b));
}

// ---------------------------------------------------------------- Statistics

StatisticsDialog::StatisticsDialog(core::Studio &studio, QWidget *parent)
	: QDialog(parent),
	  studio_(studio),
	  perf_(std::make_unique<core::Performance>(studio.outputs()))
{
	setWindowTitle(QStringLiteral("Statistics"));
	resize(820, 420);
	auto *tabs = new TabPages(this);
	QHBoxLayout *h = vmixFrame(this, tabs);
	const auto page = [tabs](const QString &title, QTableWidget *table) {
		auto *l = new QVBoxLayout(tabs->addPage(title));
		l->setContentsMargins(8, 8, 8, 8);
		l->addWidget(table);
	};
	inputs_ = makeTable({QStringLiteral("Input"), QStringLiteral("Type"), QStringLiteral("Video"), QStringLiteral("Audio"),
			     QStringLiteral("Position")},
			    tabs);
	inputs_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
	outputs_ = makeTable({QStringLiteral("Output"), QStringLiteral("Status"), QStringLiteral("Frames"),
			      QStringLiteral("Dropped"), QStringLiteral("Data")},
			     tabs);
	outputs_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
	page(QStringLiteral("Inputs"), inputs_);
	page(QStringLiteral("Outputs"), outputs_);
	tabs->setCurrent(0);
	auto *refreshButton = footButton(QStringLiteral("Refresh"), this);
	auto *reset = footButton(QStringLiteral("Reset"), this);
	auto *close = footButton(QStringLiteral("Close"), this);
	h->addWidget(refreshButton);
	h->addWidget(reset);
	h->addStretch(1);
	h->addWidget(close);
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
		setCell(inputs_, r, 1, kindName(in->kind()));
		setCell(inputs_, r, 2, w && h ? QStringLiteral("%1 x %2").arg(w).arg(h) : QStringLiteral("None"));
		setCell(inputs_, r, 3, !in->hasAudio() ? QStringLiteral("None") : in->isMuted() ? QStringLiteral("Off") : QStringLiteral("On"));
		setCell(inputs_, r, 4,
			in->isMedia() ? QStringLiteral("%1 / %2 s").arg(in->mediaTimeMs() / 1000).arg(in->mediaDurationMs() / 1000)
				      : QString());
		++r;
	}
}

// ---------------------------------------------------------------- Snapshot

// libobs 화면의 점은 선형 공간에서 알파를 곱한 값이다. Qt의 Premultiplied 형식으로 읽으면 반투명한 곳의 색이 넘쳐 틀어지므로 직접 계산한다
namespace {
float linear(uint8_t c)
{
	return gs_srgb_nonlinear_to_linear(float(c) / 255.0f);
}

uint8_t encoded(float v)
{
	return uint8_t(gs_srgb_linear_to_nonlinear(std::clamp(v, 0.0f, 1.0f)) * 255.0f + 0.5f);
}
} // namespace

QImage grabOutput()
{
	obs_video_info ovi = {};
	if (!obs_get_video_info(&ovi))
		return {};
	const int w = int(ovi.base_width), h = int(ovi.base_height);
	QImage out(w, h, QImage::Format_RGBX8888);
	out.fill(Qt::black);
	// 채널을 아래에서 위로 겹친다 (0 = 프로그램, 1~8 = 오버레이)
	for (uint32_t ch = 0; ch <= core::Overlays::kCount; ++ch) {
		OBSSourceAutoRelease src = obs_get_output_source(ch);
		const auto px = src ? core::picture::grab(src, uint32_t(w), uint32_t(h)) : std::vector<uint8_t>();
		if (px.empty())
			continue;
		const uint8_t *from = px.data();
		for (int y = 0; y < h; ++y) {
			uint8_t *to = out.scanLine(y);
			for (int x = 0; x < w; ++x, from += 4, to += 4) {
				if (from[3] == 0)
					continue;
				const float rest = 1.0f - float(from[3]) / 255.0f;
				for (int c = 0; c < 3; ++c)
					to[c] = from[3] == 255 ? from[c] : encoded(linear(from[c]) + linear(to[c]) * rest);
			}
		}
	}
	return out;
}

QImage grabInput(core::Input *input)
{
	obs_source_t *s = input ? input->source() : nullptr;
	const int w = s ? int(obs_source_get_width(s)) : 0, h = s ? int(obs_source_get_height(s)) : 0;
	auto px = w && h ? core::picture::grab(s, uint32_t(w), uint32_t(h)) : std::vector<uint8_t>();
	for (size_t i = 0; i < px.size(); i += 4)
		if (px[i + 3] != 0 && px[i + 3] != 255)
			for (size_t c = 0; c < 3; ++c)
				px[i + c] = encoded(linear(px[i + c]) * 255.0f / float(px[i + 3]));
	return px.empty() ? QImage() : QImage(px.data(), w, h, w * 4, QImage::Format_RGBA8888).copy();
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
