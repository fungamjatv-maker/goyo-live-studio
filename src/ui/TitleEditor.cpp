// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/TitleEditor.h"

#include "core/Input.h"
#include "core/Studio.h"
#include "core/TitleDesign.h"
#include "ui/DisplayWidget.h"
#include "ui/Theme.h"
#include "ui/TitleDesigner.h"

#include <QColorDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

namespace goyo::ui {

namespace {

namespace titles = core::titles;

// OBS 색(0xAABBGGRR) ↔ QColor
QColor toQColor(uint32_t abgr)
{
	return QColor(int(abgr & 0xFF), int((abgr >> 8) & 0xFF), int((abgr >> 16) & 0xFF), int((abgr >> 24) & 0xFF));
}

uint32_t fromQColor(const QColor &c)
{
	return (uint32_t(c.alpha()) << 24) | (uint32_t(c.blue()) << 16) | (uint32_t(c.green()) << 8) | uint32_t(c.red());
}

} // namespace

TitleEditor::TitleEditor(core::Studio &studio, core::Input *input, QWidget *parent)
	: QDialog(parent), studio_(studio), input_(input)
{
	setWindowTitle(QStringLiteral("Title Editor - %1").arg(QString::fromStdString(input->name())));
	resize(980, 560);
	original_ = input_->settings();
	working_ = obs_data_create();
	obs_data_apply(working_, original_);

	auto *root = new QHBoxLayout(this);
	root->setContentsMargins(14, 14, 14, 12);
	root->setSpacing(14);

	// ---- 왼쪽: 템플릿 목록 ----
	auto *left = new QVBoxLayout();
	left->addWidget(new QLabel(QStringLiteral("Template"), this));
	list_ = new QListWidget(this);
	list_->setObjectName(QStringLiteral("TitleList"));
	list_->setMinimumWidth(230);
	const QString current = QString::fromUtf8(obs_data_get_string(working_, "template"));
	int row = 0;
	if (titles::isCustom(working_))
		addChoice(QStringLiteral("Current Design"), original_); // 직접 만든 자막: 다른 것을 골라 보다 돌아올 수 있게
	for (const titles::TemplateInfo &t : titles::templates()) {
		if (current == QString::fromStdString(t.id))
			row = list_->count();
		OBSDataAutoRelease s = titles::defaultSettings(t.id);
		addChoice(QStringLiteral("%1\n%2").arg(QString::fromStdString(t.name), QString::fromStdString(t.description)), s);
	}
	{
		OBSDataAutoRelease s = titles::designSettings(titles::plainText("Text"));
		addChoice(QStringLiteral("Text only\nText without a background"), s);
	}
	for (const titles::UserTitle &t : titles::userTitles()) {
		OBSDataAutoRelease s = titles::designSettings(t.design);
		addChoice(QStringLiteral("%1\nMy Titles").arg(QString::fromStdString(t.design.name)), s);
	}
	list_->setCurrentRow(row);
	left->addWidget(list_, 1);
	root->addLayout(left, 1);

	// ---- 오른쪽: 미리보기 + 필드 + 색 ----
	auto *right = new QVBoxLayout();
	right->setSpacing(10);
	preview_ = new DisplayWidget(core::VideoMonitor::Mode::Source, this);
	preview_->setFixedSize(640, 360);
	preview_->monitor().setInput(input_);
	right->addWidget(preview_, 0, Qt::AlignLeft);

	auto *fieldsBox = new QGroupBox(QStringLiteral("Text"), this);
	fieldsForm_ = new QFormLayout(fieldsBox);
	fieldsForm_->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	right->addWidget(fieldsBox);

	auto *colorsBox = new QGroupBox(QStringLiteral("Colour"), this);
	colorsBox_ = colorsBox;
	auto *colors = new QHBoxLayout(colorsBox);
	auto swatch = [this, colorsBox, colors](const QString &label, const char *key) {
		auto *b = new QPushButton(label, colorsBox);
		b->setProperty("colorKey", QString::fromLatin1(key));
		connect(b, &QPushButton::clicked, this, [this, b, key]() { pickColor(key, b); });
		colors->addWidget(b);
		return b;
	};
	accent_ = swatch(QStringLiteral("Accent"), "accent");
	accentText_ = swatch(QStringLiteral("Text on Accent"), "accent_text");
	bar_ = swatch(QStringLiteral("Bar"), "bar");
	barText_ = swatch(QStringLiteral("Text on Bar"), "bar_text");
	colors->addStretch(1);
	right->addWidget(colorsBox);

	auto *buttons = new QDialogButtonBox(this);
	QPushButton *design = buttons->addButton(QStringLiteral("Edit Design..."), QDialogButtonBox::ResetRole);
	design->setAutoDefault(false);
	design->setToolTip(QStringLiteral("Move, add and change text, rectangles and images"));
	connect(design, &QPushButton::clicked, this, &TitleEditor::editDesign);
	buttons->addButton(QStringLiteral("OK"), QDialogButtonBox::AcceptRole);
	buttons->addButton(QStringLiteral("Cancel"), QDialogButtonBox::RejectRole);
	connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	right->addStretch(1);
	right->addWidget(buttons);
	root->addLayout(right);

	connect(list_, &QListWidget::currentRowChanged, this, &TitleEditor::selectChoice);
	buildFields();
}

TitleEditor::~TitleEditor()
{
	preview_->monitor().setInput(nullptr);
}

void TitleEditor::addChoice(const QString &text, obs_data_t *settings)
{
	auto *item = new QListWidgetItem(text, list_);
	item->setSizeHint(QSize(220, 52));
	choices_.emplace_back(settings);
}

void TitleEditor::selectChoice(int row)
{
	if (row < 0)
		return;
	// 고른 것의 처음 설정에서 시작한다. 기본 템플릿끼리는 같은 키의 글자를 옮긴다 (직접 만든 자막의 키는 디자인마다 뜻이 다르다)
	OBSDataAutoRelease next = obs_data_create();
	obs_data_apply(next, choices_[size_t(row)]);
	const bool custom = titles::isCustom(next);
	for (const titles::Field &f : titles::fieldsOf(next))
		if (!custom && !titles::isCustom(working_) && obs_data_has_user_value(working_, ("f_" + f.key).c_str()))
			titles::setFieldText(next, f.key, titles::fieldText(working_, f.key));
	working_ = obs_data_create();
	obs_data_apply(working_, next);
	buildFields();
	apply();
}

void TitleEditor::editDesign()
{
	TitleDesigner dlg(titles::designOf(working_), TitleDesigner::Mode::Input, this);
	if (dlg.exec() != QDialog::Accepted)
		return;
	working_ = titles::designSettings(dlg.design());
	{
		const QSignalBlocker block(list_); // 이제 목록의 어느 것과도 다르다
		list_->setCurrentRow(-1);
	}
	buildFields();
	apply();
}

void TitleEditor::buildFields()
{
	building_ = true;
	while (fieldsForm_->rowCount() > 0)
		fieldsForm_->removeRow(0);
	fieldEdits_.clear();
	const bool custom = titles::isCustom(working_);
	colorsBox_->setVisible(!custom); // 직접 만든 자막의 색은 Edit Design에서
	for (const titles::Field &f : titles::fieldsOf(working_)) {
		QWidget *edit = titleFieldEdit(
			custom, QString::fromStdString(titles::fieldText(working_, f.key)),
			[this, key = f.key](const QString &text) {
				if (building_)
					return;
				titles::setFieldText(working_, key, text.toStdString());
				apply();
			},
			this);
		if (auto *line = qobject_cast<QLineEdit *>(edit))
			line->setPlaceholderText(QString::fromStdString(f.defaultText));
		fieldsForm_->addRow(QString::fromStdString(f.label), edit);
		fieldEdits_ << edit;
	}
	refreshSwatch(accent_, uint32_t(obs_data_get_int(working_, "accent")));
	refreshSwatch(accentText_, uint32_t(obs_data_get_int(working_, "accent_text")));
	refreshSwatch(bar_, uint32_t(obs_data_get_int(working_, "bar")));
	refreshSwatch(barText_, uint32_t(obs_data_get_int(working_, "bar_text")));
	if (!fieldEdits_.isEmpty())
		fieldEdits_.front()->setFocus();
	building_ = false;
}

void TitleEditor::refreshSwatch(QPushButton *button, uint32_t abgr)
{
	const QColor c = toQColor(abgr);
	const QColor fg = qGray(c.rgb()) > 150 ? QColor(20, 20, 26) : QColor(255, 255, 255);
	button->setStyleSheet(QStringLiteral("QPushButton { background-color: %1; color: %2; border: 1px solid #607081;"
					     " border-radius: 2px; padding: 5px 12px; }")
				      .arg(c.name(QColor::HexRgb), fg.name()));
}

void TitleEditor::pickColor(const char *key, QPushButton *button)
{
	const uint32_t before = uint32_t(obs_data_get_int(working_, key));
	const QColor chosen = QColorDialog::getColor(toQColor(before), this, button->text(),
						     QColorDialog::ShowAlphaChannel);
	if (!chosen.isValid())
		return;
	obs_data_set_int(working_, key, fromQColor(chosen));
	refreshSwatch(button, fromQColor(chosen));
	apply();
}

void TitleEditor::apply()
{
	input_->updateSettings(working_);
}

void TitleEditor::accept()
{
	apply();
	QDialog::accept();
}

void TitleEditor::reject()
{
	// 취소: 열기 전 설정으로 되돌린다 (템플릿이 바뀌었으면 장면도 다시 만들어짐)
	input_->resetSettings(original_);
	QDialog::reject();
}

} // namespace goyo::ui
