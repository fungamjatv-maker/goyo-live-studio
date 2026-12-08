// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/CategoriesDialog.h"

#include "ui/VmixWidgets.h"

#include <QCheckBox>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QTimer>
#include <QVBoxLayout>

namespace goyo::ui {

namespace {
// 탭과 같은 색 (Theme.cpp CategoryTab)
constexpr const char *kTabColours[core::Input::kBuiltInTags] = {"#4a5663", "#8b0000", "#006400", "#ff8c00",
								"#800080", "#0087ff", "#191970"};
} // namespace

CategoriesDialog::CategoriesDialog(const core::Studio::Categories &categories, int focus, QWidget *parent) : QDialog(parent)
{
	setObjectName(QStringLiteral("Categories"));
	setWindowTitle(QStringLiteral("Input Categories"));
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(0, 0, 0, 0);
	root->setSpacing(0);

	auto *scroll = new QScrollArea(this);
	scroll->setFrameShape(QFrame::NoFrame);
	scroll->setWidgetResizable(true);
	scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
	auto *body = new QWidget();
	body->setObjectName(QStringLiteral("CategoriesBody"));
	auto *g = new QGridLayout(body);
	g->setContentsMargins(16, 14, 40, 14);
	g->setHorizontalSpacing(3);
	g->setVerticalSpacing(3);
	g->setColumnMinimumWidth(0, 22);
	g->setColumnStretch(2, 1);
	const auto head = [&](const QString &text, int row) {
		auto *l = new QLabel(text, body);
		l->setObjectName(QStringLiteral("CategoriesHead"));
		g->addWidget(l, row, 0, 1, 3);
	};
	head(QStringLiteral("Built-in Categories"), 0);
	head(QStringLiteral("Custom Categories (click square to change colours)"), core::Input::kBuiltInTags + 1);
	for (int i = 0; i < core::Input::kColorTagCount; ++i) {
		const auto &c = categories[size_t(i)];
		const bool custom = i >= core::Input::kBuiltInTags;
		const int row = custom ? i + 2 : i + 1;
		edits_[size_t(i)] = new QLineEdit(QString::fromStdString(c.label), body);
		edits_[size_t(i)]->setMaxLength(24);
		g->addWidget(edits_[size_t(i)], row, 2);
		if (!custom) {
			auto *swatch = new QLabel(body);
			swatch->setFixedSize(24, 24);
			swatch->setStyleSheet(QStringLiteral("background-color: %1;").arg(QLatin1String(kTabColours[i])));
			g->addWidget(swatch, row, 1);
			continue;
		}
		auto *on = new QCheckBox(body);
		on->setChecked(c.on);
		g->addWidget(on, row, 0);
		auto *colour = new ColourButton(body);
		colour->setFixedSize(24, 24);
		colour->setColour(QColor::fromRgb(QRgb(c.colour)));
		g->addWidget(colour, row, 1);
		checks_[size_t(i)] = on;
		colours_[size_t(i)] = colour;
		// 이름을 쓰거나 색을 고르면 그 분류를 쓰려는 것이다
		connect(edits_[size_t(i)], &QLineEdit::textEdited, on, [on](const QString &t) {
			if (!t.isEmpty())
				on->setChecked(true);
		});
		connect(colour, &ColourButton::edited, on, [on]() { on->setChecked(true); });
	}
	g->setRowStretch(core::Input::kColorTagCount + 2, 1);
	scroll->setWidget(body);
	root->addWidget(scroll, 1);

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
	ok->setDefault(true);
	for (QPushButton *b : {ok, cancel}) {
		b->setObjectName(QStringLiteral("AudioClose"));
		fl->addWidget(b);
	}
	root->addWidget(foot);
	connect(ok, &QPushButton::clicked, this, &QDialog::accept);
	connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
	setFixedSize(470, 500);

	QLineEdit *first = edits_[size_t(focus)];
	first->setFocus();
	first->selectAll();
	QTimer::singleShot(0, this, [scroll, first]() { scroll->ensureWidgetVisible(first); });
}

core::Studio::Categories CategoriesDialog::categories() const
{
	core::Studio::Categories out;
	for (size_t i = 0; i < out.size(); ++i) {
		out[i].label = edits_[i]->text().trimmed().toStdString();
		if (checks_[i]) {
			out[i].on = checks_[i]->isChecked();
			out[i].colour = uint32_t(colours_[i]->colour().rgb()) & 0xffffff;
		}
	}
	return out;
}

} // namespace goyo::ui
