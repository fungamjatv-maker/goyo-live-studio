// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/MultiViewEdit.h"

#include "core/Studio.h"

#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

namespace goyo::ui {

namespace mv = core::multiview;

namespace {

// 배치 그림: 검은 화면 위의 흰 칸
QIcon layoutIcon(mv::Layout layout)
{
	constexpr int W = 64, H = 36;
	QPixmap pm(W * 2, H * 2);
	pm.setDevicePixelRatio(2);
	pm.fill(QColor(0x1e, 0x23, 0x28));
	QPainter p(&pm);
	for (const mv::Cell &c : mv::cells(layout, false))
		p.fillRect(QRectF(c.rect.x() * W, c.rect.y() * H, c.rect.width() * W, c.rect.height() * H).adjusted(1, 1, -1, -1), Qt::white);
	return QIcon(pm);
}

} // namespace

MultiViewEdit::MultiViewEdit(core::Studio &studio, QWidget *parent) : QWidget(parent), studio_(studio)
{
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(0, 0, 0, 0);
	root->setSpacing(6);
	auto *top = new QHBoxLayout();
	top->setSpacing(6);
	for (int i = 0; i < mv::kCount; ++i) {
		settings_[size_t(i)] = studio.multiView(i);
		auto *b = new QPushButton(QStringLiteral("MultiView %1").arg(i + 1), this);
		b->setCheckable(true);
		b->setAutoDefault(false);
		b->setFixedSize(130, 26);
		connect(b, &QPushButton::clicked, this, [this, i]() {
			current_ = i;
			refresh();
		});
		views_[size_t(i)] = b;
		top->addWidget(b);
	}
	top->addStretch(1);
	root->addLayout(top);

	auto *row = new QHBoxLayout();
	row->setSpacing(6);
	const char *tips[mv::kLayoutCount] = {"Preview / Output + 8 Inputs", "Preview / Output + 14 Inputs", "Preview / Output + 2 Inputs", "1 Input",
					      "Preview / Output + 8 Inputs without titles and audio meters"};
	for (int i = 0; i < mv::kLayoutCount; ++i) {
		auto *b = new QPushButton(this);
		b->setCheckable(true);
		b->setAutoDefault(false);
		b->setFixedHeight(50);
		b->setToolTip(QString::fromUtf8(tips[i]));
		if (mv::Layout(i) == mv::Layout::Legacy) {
			b->setText(QStringLiteral("Legacy"));
		} else {
			b->setIcon(layoutIcon(mv::Layout(i)));
			b->setIconSize(QSize(64, 36));
		}
		connect(b, &QPushButton::clicked, this, [this, i]() {
			settings_[size_t(current_)].layout = mv::Layout(i);
			refresh();
		});
		layouts_[size_t(i)] = b;
		row->addWidget(b, 1);
	}
	root->addLayout(row);

	auto *customise = new QPushButton(QStringLiteral("Customise Layout"), this);
	customise->setAutoDefault(false);
	connect(customise, &QPushButton::clicked, this, [this]() {
		MultiViewDialog dlg(studio_, settings_[size_t(current_)], this);
		if (dlg.exec() == QDialog::Accepted)
			settings_[size_t(current_)] = dlg.settings();
	});
	root->addWidget(customise);
	refresh();
}

void MultiViewEdit::refresh()
{
	for (int i = 0; i < mv::kCount; ++i)
		views_[size_t(i)]->setChecked(i == current_);
	for (int i = 0; i < mv::kLayoutCount; ++i)
		layouts_[size_t(i)]->setChecked(int(settings_[size_t(current_)].layout) == i);
}

void MultiViewEdit::apply()
{
	for (int i = 0; i < mv::kCount; ++i)
		studio_.setMultiView(i, settings_[size_t(i)]);
}

// ---------------------------------------------------------------- Customise Layout

MultiViewDialog::MultiViewDialog(core::Studio &studio, const mv::Settings &settings, QWidget *parent)
	: QDialog(parent), studio_(studio), base_(settings)
{
	setWindowTitle(QStringLiteral("Customise Layout"));
	setProperty("vmixDark", true);
	setFixedWidth(430);
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(0, 0, 0, 0);
	root->setSpacing(0);

	auto *head = new QWidget(this);
	head->setObjectName(QStringLiteral("DarkHead"));
	head->setAttribute(Qt::WA_StyledBackground);
	auto *g = new QGridLayout(head);
	g->setContentsMargins(12, 12, 12, 12);
	g->setVerticalSpacing(6);
	g->setHorizontalSpacing(10);
	g->setColumnMinimumWidth(0, 170);
	g->setColumnStretch(2, 1);
	const auto combo = [&](const char *name, const QStringList &items) {
		auto *c = new QComboBox(head);
		c->addItems(items);
		c->setFixedWidth(150);
		const int r = g->rowCount();
		g->addWidget(new QLabel(QString::fromUtf8(name), head), r, 0, Qt::AlignRight | Qt::AlignVCenter);
		g->addWidget(c, r, 1);
		return c;
	};
	title_ = combo("Title Location", {QStringLiteral("Top"), QStringLiteral("Bottom")});
	headings_ = combo("Preview/Output Headings", {QStringLiteral("Preview / Output"), QStringLiteral("Input Title")});
	meters_ = combo("Output Audio Meters", []() {
		QStringList names{QStringLiteral("Master")};
		for (int bus = 1; bus < core::AudioMixer::kBusCount; ++bus)
			names << QString(QLatin1Char(core::AudioMixer::busLetter(bus)));
		return names;
	}());
	mix_ = combo("Preview/Output Mix", {});
	inputsOnly_ = new QCheckBox(QStringLiteral("Show Inputs Only"), head);
	g->addWidget(inputsOnly_, g->rowCount(), 1, 1, 2);
	click_ = new QCheckBox(QStringLiteral("Enable Click to select Input"), head);
	g->addWidget(click_, g->rowCount(), 1, 1, 2);
	root->addWidget(head);
	// 이름과 미터가 없는 배치에서는 쓰지 않는 항목
	const bool legacy = base_.layout == mv::Layout::Legacy, single = base_.layout == mv::Layout::Single;
	title_->setEnabled(!legacy);
	headings_->setEnabled(!legacy && !single);
	meters_->setEnabled(!legacy && !single);
	mix_->setEnabled(!single);
	inputsOnly_->setEnabled(!single);

	auto *body = new QWidget(this);
	auto *bg = new QGridLayout(body);
	bg->setContentsMargins(12, 12, 12, 12);
	bg->setSpacing(4);
	bg->setColumnStretch(2, 1);
	for (int i = 0; i < mv::kMaxSlots; ++i) {
		Row &r = rows_[size_t(i)];
		auto *n = new QLabel(QString::number(i + 1), body);
		n->setAlignment(Qt::AlignCenter);
		n->setFixedWidth(26);
		r.number = n;
		r.type = new QComboBox(body);
		r.type->setFixedWidth(130);
		for (const auto &[key, name] : mv::slotTypes())
			r.type->addItem(QString::fromUtf8(name), QString::fromUtf8(key));
		r.input = new QComboBox(body);
		r.input->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
		bg->addWidget(r.number, i, 0);
		bg->addWidget(r.type, i, 1);
		bg->addWidget(r.input, i, 2);
		connect(r.type, &QComboBox::currentIndexChanged, this, [this, i]() {
			Row &row = rows_[size_t(i)];
			fillInputs(row, row.input->currentData().toInt());
		});
	}
	root->addWidget(body);
	root->addStretch(1);

	auto *foot = new QWidget(this);
	foot->setObjectName(QStringLiteral("DarkHead"));
	foot->setAttribute(Qt::WA_StyledBackground);
	auto *fl = new QHBoxLayout(foot);
	fl->setContentsMargins(12, 10, 12, 10);
	const auto button = [&](const char *text) {
		auto *b = new QPushButton(QString::fromUtf8(text), foot);
		b->setFixedSize(96, 30);
		b->setAutoDefault(false);
		fl->addWidget(b);
		return b;
	};
	connect(button("Reset"), &QPushButton::clicked, this, [this]() { load(mv::Settings()); });
	fl->addStretch(1);
	QPushButton *ok = button("OK");
	ok->setDefault(true);
	connect(ok, &QPushButton::clicked, this, &QDialog::accept);
	connect(button("Cancel"), &QPushButton::clicked, this, &QDialog::reject);
	root->addWidget(foot);

	connect(inputsOnly_, &QCheckBox::toggled, this, &MultiViewDialog::showRows);
	load(settings);
}

void MultiViewDialog::load(const mv::Settings &s)
{
	title_->setCurrentIndex(s.titleTop ? 0 : 1);
	headings_->setCurrentIndex(s.inputTitles ? 1 : 0);
	meters_->setCurrentIndex(s.meterBus);
	fillMixes(s.mix);
	inputsOnly_->setChecked(s.inputsOnly);
	click_->setChecked(s.clickSelect);
	for (int i = 0; i < mv::kMaxSlots; ++i) {
		Row &r = rows_[size_t(i)];
		const mv::Slot &slot = s.places[size_t(i)];
		r.type->setCurrentIndex(std::max(0, r.type->findData(QString::fromStdString(slot.type))));
		fillInputs(r, slot.number);
	}
	showRows();
}

// 본 출력과 지금 있는 Mix 입력. 고른 Mix가 지워졌으면 그 번호를 남겨 둔다
void MultiViewDialog::fillMixes(int number)
{
	mix_->clear();
	mix_->addItem(QStringLiteral("1 Output"), 1);
	for (const auto &in : studio_.inputs())
		if (in->mixer())
			mix_->addItem(QStringLiteral("%1 %2").arg(studio_.mixNumber(in.get())).arg(QString::fromStdString(in->name())),
				      studio_.mixNumber(in.get()));
	if (mix_->findData(number) < 0)
		mix_->addItem(QStringLiteral("%1 (not found)").arg(number), number);
	mix_->setCurrentIndex(mix_->findData(number));
}

// 번호와 지금 그 자리에 있는 입력 이름. 아직 없는 번호도 고를 수 있다
void MultiViewDialog::fillInputs(Row &r, int number)
{
	number = std::max(1, number);
	const std::string type = r.type->currentData().toString().toStdString();
	r.input->clear();
	const int count = std::max({mv::kMaxSlots, number, int(studio_.inputs().size())});
	for (int n = 1; n <= count; ++n) {
		const core::Input *in = mv::inputFor({type, n}, studio_.inputs());
		r.input->addItem(in ? QStringLiteral("%1 %2").arg(n).arg(QString::fromStdString(in->name())) : QString::number(n), n);
	}
	r.input->setCurrentIndex(number - 1);
}

void MultiViewDialog::showRows()
{
	mv::Settings s = base_;
	s.inputsOnly = inputsOnly_->isChecked();
	const int count = mv::slotCount(s);
	for (int i = 0; i < mv::kMaxSlots; ++i) {
		const Row &r = rows_[size_t(i)];
		for (QWidget *w : {r.number, static_cast<QWidget *>(r.type), static_cast<QWidget *>(r.input)})
			w->setVisible(i < count);
	}
	adjustSize();
}

mv::Settings MultiViewDialog::settings() const
{
	mv::Settings s = base_;
	s.titleTop = title_->currentIndex() == 0;
	s.inputTitles = headings_->currentIndex() == 1;
	s.meterBus = meters_->currentIndex();
	s.mix = mix_->currentData().toInt();
	s.inputsOnly = inputsOnly_->isChecked();
	s.clickSelect = click_->isChecked();
	for (int i = 0; i < mv::kMaxSlots; ++i) {
		const Row &r = rows_[size_t(i)];
		s.places[size_t(i)] = {r.type->currentData().toString().toStdString(), r.input->currentData().toInt()};
	}
	return s;
}

} // namespace goyo::ui
