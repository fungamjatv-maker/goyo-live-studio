// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/CategoriesDialog.h"

#include "ui/InputTile.h"

#include <QDialogButtonBox>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace goyo::ui {

CategoriesDialog::CategoriesDialog(const Labels &labels, core::Input::ColorTag focus, QWidget *parent)
	: QDialog(parent)
{
	setWindowTitle(QStringLiteral("Input Categories"));
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(16, 14, 16, 12);
	root->setSpacing(10);

	auto *help = new QLabel(QStringLiteral("Names are shown on the colour tabs above the inputs.\n"
					       "Leave a name blank to show the colour only."),
				this);
	help->setObjectName(QStringLiteral("DialogHelp"));
	root->addWidget(help);

	auto *grid = new QGridLayout();
	grid->setHorizontalSpacing(10);
	grid->setVerticalSpacing(6);
	for (int i = 1; i < core::Input::kColorTagCount; ++i) {
		const auto tag = core::Input::ColorTag(i);
		auto *swatch = new QLabel(this);
		swatch->setFixedSize(28, 20);
		swatch->setStyleSheet(QStringLiteral("background-color: %1; border-radius: 3px;")
					      .arg(colorTagColor(tag).name()));
		auto *edit = new QLineEdit(QString::fromStdString(labels[i]), this);
		edit->setPlaceholderText(QStringLiteral("%1 (no name)").arg(colorTagLabel(tag)));
		edit->setMaxLength(24);
		edit->setMinimumWidth(220);
		grid->addWidget(swatch, i - 1, 0);
		grid->addWidget(edit, i - 1, 1);
		edits_[i] = edit;
	}
	root->addLayout(grid);

	auto *buttons = new QDialogButtonBox(this);
	buttons->addButton(QStringLiteral("Cancel"), QDialogButtonBox::RejectRole);
	QPushButton *ok = buttons->addButton(QStringLiteral("OK"), QDialogButtonBox::AcceptRole);
	ok->setDefault(true);
	connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	root->addWidget(buttons);

	const int f = int(focus) > 0 ? int(focus) : 1;
	edits_[f]->setFocus();
	edits_[f]->selectAll();
}

CategoriesDialog::Labels CategoriesDialog::labels() const
{
	Labels out;
	for (int i = 1; i < core::Input::kColorTagCount; ++i)
		out[i] = edits_[i]->text().trimmed().toStdString();
	return out;
}

} // namespace goyo::ui
