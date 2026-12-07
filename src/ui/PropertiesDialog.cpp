// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/PropertiesDialog.h"

#include "core/Input.h"
#include "core/Studio.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFontDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>

#include <cstring>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

namespace goyo::ui {

namespace {

// libobs 색상 0xAABBGGRR <-> QColor
QColor toQColor(long long v)
{
	const auto c = uint32_t(v);
	return QColor(int(c & 0xFF), int((c >> 8) & 0xFF), int((c >> 16) & 0xFF), int((c >> 24) & 0xFF));
}

long long fromQColor(const QColor &c)
{
	return (long long)(uint32_t(c.red()) | (uint32_t(c.green()) << 8) | (uint32_t(c.blue()) << 16) |
			   (uint32_t(c.alpha()) << 24));
}

QString qs(const char *s)
{
	return QString::fromUtf8(s ? s : "");
}

void styleColorButton(QPushButton *b, const QColor &c)
{
	b->setText(c.name(QColor::HexArgb).toUpper());
	const QString fg = c.lightness() > 140 ? QStringLiteral("#111") : QStringLiteral("#fff");
	b->setStyleSheet(QStringLiteral("background:%1; color:%2;").arg(c.name(QColor::HexRgb), fg));
}

QString fontLabel(obs_data_t *font)
{
	if (!font)
		return QStringLiteral("(no font)");
	return QStringLiteral("%1 %2 · %3")
		.arg(qs(obs_data_get_string(font, "face")), qs(obs_data_get_string(font, "style")))
		.arg(obs_data_get_int(font, "size"));
}

// 플러그인 속성 중 우리 앱에서 뜻이 없는 것은 숨기고, 화면 글자를 우리 말로 바꾼다 (D-050).
// 플러그인 코드·번역 파일은 고치지 않고 표시할 때만 바꾼다.
struct PropertyOverride {
	const char *sourceId;
	const char *name;
	const char *label; // nullptr = 숨김
};
constexpr PropertyOverride kOverrides[] = {
	// 웹 브라우저: 페이지가 방송 프로그램을 조작하는 권한(obsstudio 자바스크립트)은 이 앱에 없으므로 숨김
	{"browser_source", "webpage_control_level", nullptr},
	{"browser_source", "reroute_audio", "Send audio to the Audio Mixer (off = directly to the speakers)"},
	{"browser_source", "shutdown", "Close the page when not visible (reloads when shown again)"},
	{"browser_source", "restart_when_active", "Reload every time it goes to Output"},
	{"browser_source", "fps_custom", "Custom Frame Rate"},
	{"browser_source", "refreshnocache", "Reload Page (ignore cache)"},
};

const PropertyOverride *overrideFor(const char *sourceId, const char *name)
{
	if (!sourceId || !name)
		return nullptr;
	for (const PropertyOverride &o : kOverrides)
		if (std::strcmp(o.sourceId, sourceId) == 0 && std::strcmp(o.name, name) == 0)
			return &o;
	return nullptr;
}

} // namespace

QString PropertiesDialog::labelOf(obs_property_t *p) const
{
	if (const PropertyOverride *o = overrideFor(sourceId_, obs_property_name(p)))
		if (o->label)
			return QString::fromUtf8(o->label);
	return qs(obs_property_description(p));
}

bool PropertiesDialog::hidden(obs_property_t *p) const
{
	const PropertyOverride *o = overrideFor(sourceId_, obs_property_name(p));
	return o && !o->label;
}

PropertiesDialog::PropertiesDialog(core::Studio &studio, core::Input *input, QWidget *parent)
	: QDialog(parent),
	  studio_(studio),
	  input_(input),
	  settings_(input->settings())
{
	setWindowTitle(QStringLiteral("Input Settings - %1").arg(QString::fromStdString(input->name())));
	sourceId_ = obs_source_get_id(input->content());
	resize(560, 620);

	original_ = obs_data_create();
	obs_data_apply(original_, settings_);

	auto *layout = new QVBoxLayout(this);

	auto *head = new QFormLayout();
	name_ = new QLineEdit(QString::fromStdString(input->name()), this);
	head->addRow(QStringLiteral("Name"), name_);
	head->addRow(QStringLiteral("Number"), new QLabel(QString::number(input->number()), this));
	layout->addLayout(head);

	scroll_ = new QScrollArea(this);
	scroll_->setObjectName(QStringLiteral("PropsScroll"));
	scroll_->setWidgetResizable(true);
	scroll_->setFrameShape(QFrame::NoFrame);
	layout->addWidget(scroll_, 1);

	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
	buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("OK"));
	buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("Cancel"));
	connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	layout->addWidget(buttons);

	props_ = input->properties();
	if (props_)
		obs_properties_apply_settings(props_, settings_); // 처음 표시 전에 의존 항목 갱신 (OBS와 동일)
	rebuild();
}

PropertiesDialog::~PropertiesDialog()
{
	obs_properties_destroy(props_);
}

void PropertiesDialog::accept()
{
	const std::string name = name_->text().trimmed().toStdString();
	if (!name.empty())
		studio_.renameInput(input_, name);
	QDialog::accept();
}

void PropertiesDialog::reject()
{
	input_->resetSettings(original_);
	QDialog::reject();
}

void PropertiesDialog::scheduleRebuild()
{
	// 편집 위젯의 시그널 처리 도중에 그 위젯을 지우지 않도록 다음 이벤트 루프에서 다시 그린다
	if (rebuildPending_)
		return;
	rebuildPending_ = true;
	QTimer::singleShot(0, this, [this]() {
		rebuildPending_ = false;
		rebuild();
	});
}

void PropertiesDialog::rebuild()
{
	auto *page = new QWidget();
	page->setObjectName(QStringLiteral("PropsPage"));
	auto *form = new QFormLayout(page);
	form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
	if (props_)
		addProperties(props_, form);
	else
		form->addRow(new QLabel(QStringLiteral("There is nothing to set."), page));
	scroll_->setWidget(page); // 이전 페이지는 QScrollArea가 지운다
}

void PropertiesDialog::addProperties(obs_properties_t *props, QFormLayout *form)
{
	for (obs_property_t *p = obs_properties_first(props); p; obs_property_next(&p)) {
		if (!obs_property_visible(p) || hidden(p))
			continue;
		const obs_property_type type = obs_property_get_type(p);
		const QString desc = labelOf(p);

		if (type == OBS_PROPERTY_GROUP) {
			auto *box = new QGroupBox(desc);
			const char *name = obs_property_name(p);
			if (obs_property_group_type(p) == OBS_GROUP_CHECKABLE) {
				box->setCheckable(true);
				box->setChecked(obs_data_get_bool(settings_, name));
				connect(box, &QGroupBox::toggled, this, [this, p, name](bool on) {
					obs_data_set_bool(settings_, name, on);
					changed(p);
				});
			}
			auto *inner = new QFormLayout(box);
			addProperties(obs_property_group_content(p), inner);
			box->setEnabled(obs_property_enabled(p));
			form->addRow(box);
			continue;
		}

		QWidget *editor = createEditor(p);
		if (!editor)
			continue;
		editor->setEnabled(obs_property_enabled(p));
		const QString tip = qs(obs_property_long_description(p));
		if (!tip.isEmpty())
			editor->setToolTip(tip);
		// 체크박스·버튼은 자기 글자를 쓰므로 왼쪽 이름을 비운다
		if (type == OBS_PROPERTY_BOOL || type == OBS_PROPERTY_BUTTON)
			form->addRow(QString(), editor);
		else if (type == OBS_PROPERTY_TEXT && obs_property_text_type(p) == OBS_TEXT_INFO)
			form->addRow(editor);
		else
			form->addRow(desc, editor);
	}
}

QWidget *PropertiesDialog::createEditor(obs_property_t *p)
{
	const char *name = obs_property_name(p);
	const QString desc = labelOf(p);

	switch (obs_property_get_type(p)) {
	case OBS_PROPERTY_BOOL: {
		auto *w = new QCheckBox(desc);
		w->setChecked(obs_data_get_bool(settings_, name));
		connect(w, &QCheckBox::toggled, this, [this, p, name](bool on) {
			obs_data_set_bool(settings_, name, on);
			changed(p);
		});
		return w;
	}
	case OBS_PROPERTY_INT: {
		auto *w = new QSpinBox();
		w->setRange(obs_property_int_min(p), obs_property_int_max(p));
		w->setSingleStep(std::max(1, obs_property_int_step(p)));
		w->setSuffix(qs(obs_property_int_suffix(p)));
		w->setValue(int(obs_data_get_int(settings_, name)));
		w->setKeyboardTracking(false);
		connect(w, &QSpinBox::valueChanged, this, [this, p, name](int v) {
			obs_data_set_int(settings_, name, v);
			changed(p);
		});
		return w;
	}
	case OBS_PROPERTY_FLOAT: {
		auto *w = new QDoubleSpinBox();
		w->setRange(obs_property_float_min(p), obs_property_float_max(p));
		const double step = obs_property_float_step(p);
		w->setSingleStep(step > 0 ? step : 0.1);
		w->setDecimals(step > 0 && step < 0.01 ? 4 : 2);
		w->setSuffix(qs(obs_property_float_suffix(p)));
		w->setValue(obs_data_get_double(settings_, name));
		w->setKeyboardTracking(false);
		connect(w, &QDoubleSpinBox::valueChanged, this, [this, p, name](double v) {
			obs_data_set_double(settings_, name, v);
			changed(p);
		});
		return w;
	}
	case OBS_PROPERTY_TEXT: {
		const obs_text_type tt = obs_property_text_type(p);
		if (tt == OBS_TEXT_INFO) {
			auto *w = new QLabel(desc);
			w->setWordWrap(obs_property_text_info_word_wrap(p));
			if (obs_property_text_info_type(p) != OBS_TEXT_INFO_NORMAL)
				w->setStyleSheet(QStringLiteral("color:#f0a020;"));
			return w;
		}
		if (tt == OBS_TEXT_MULTILINE) {
			auto *w = new QPlainTextEdit(qs(obs_data_get_string(settings_, name)));
			w->setMinimumHeight(90);
			connect(w, &QPlainTextEdit::textChanged, this, [this, p, name, w]() {
				obs_data_set_string(settings_, name, w->toPlainText().toUtf8().constData());
				changed(p);
			});
			return w;
		}
		auto *w = new QLineEdit(qs(obs_data_get_string(settings_, name)));
		if (tt == OBS_TEXT_PASSWORD)
			w->setEchoMode(QLineEdit::Password);
		connect(w, &QLineEdit::editingFinished, this, [this, p, name, w]() {
			obs_data_set_string(settings_, name, w->text().toUtf8().constData());
			changed(p);
		});
		return w;
	}
	case OBS_PROPERTY_PATH: {
		auto *box = new QWidget();
		auto *l = new QHBoxLayout(box);
		l->setContentsMargins(0, 0, 0, 0);
		auto *edit = new QLineEdit(qs(obs_data_get_string(settings_, name)), box);
		auto *browse = new QPushButton(QStringLiteral("Browse"), box);
		l->addWidget(edit, 1);
		l->addWidget(browse);
		connect(edit, &QLineEdit::editingFinished, this, [this, p, name, edit]() {
			obs_data_set_string(settings_, name, edit->text().toUtf8().constData());
			changed(p);
		});
		connect(browse, &QPushButton::clicked, this, [this, p, name, edit, desc]() {
			const QString filter = qs(obs_property_path_filter(p));
			QString start = edit->text();
			if (start.isEmpty())
				start = qs(obs_property_path_default_path(p));
			QString path;
			switch (obs_property_path_type(p)) {
			case OBS_PATH_FILE:
				path = QFileDialog::getOpenFileName(this, desc, start, filter);
				break;
			case OBS_PATH_FILE_SAVE:
				path = QFileDialog::getSaveFileName(this, desc, start, filter);
				break;
			case OBS_PATH_DIRECTORY:
				path = QFileDialog::getExistingDirectory(this, desc, start);
				break;
			}
			if (path.isEmpty())
				return;
			edit->setText(path);
			obs_data_set_string(settings_, name, path.toUtf8().constData());
			changed(p);
		});
		return box;
	}
	case OBS_PROPERTY_LIST: {
		auto *w = new QComboBox();
		const obs_combo_format fmt = obs_property_list_format(p);
		const bool editable = obs_property_list_type(p) == OBS_COMBO_TYPE_EDITABLE;
		w->setEditable(editable);
		const size_t count = obs_property_list_item_count(p);
		int current = -1;
		for (size_t i = 0; i < count; ++i) {
			const QString label = qs(obs_property_list_item_name(p, i));
			QVariant value;
			bool match = false;
			switch (fmt) {
			case OBS_COMBO_FORMAT_INT: {
				const long long v = obs_property_list_item_int(p, i);
				value = v;
				match = v == obs_data_get_int(settings_, name);
				break;
			}
			case OBS_COMBO_FORMAT_FLOAT: {
				const double v = obs_property_list_item_float(p, i);
				value = v;
				match = v == obs_data_get_double(settings_, name);
				break;
			}
			case OBS_COMBO_FORMAT_BOOL: {
				const bool v = obs_property_list_item_bool(p, i);
				value = v;
				match = v == obs_data_get_bool(settings_, name);
				break;
			}
			default: {
				const QString v = qs(obs_property_list_item_string(p, i));
				value = v;
				match = v == qs(obs_data_get_string(settings_, name));
				break;
			}
			}
			w->addItem(label, value);
			if (obs_property_list_item_disabled(p, i))
				if (auto *model = qobject_cast<QStandardItemModel *>(w->model()))
					model->item(int(i))->setEnabled(false);
			if (match && current < 0)
				current = int(i);
		}
		if (editable && fmt == OBS_COMBO_FORMAT_STRING)
			w->setEditText(qs(obs_data_get_string(settings_, name)));
		else
			w->setCurrentIndex(current);

		auto apply = [this, p, name, fmt, w](const QVariant &v) {
			switch (fmt) {
			case OBS_COMBO_FORMAT_INT:
				obs_data_set_int(settings_, name, v.toLongLong());
				break;
			case OBS_COMBO_FORMAT_FLOAT:
				obs_data_set_double(settings_, name, v.toDouble());
				break;
			case OBS_COMBO_FORMAT_BOOL:
				obs_data_set_bool(settings_, name, v.toBool());
				break;
			default:
				obs_data_set_string(settings_, name, v.toString().toUtf8().constData());
				break;
			}
			changed(p);
			(void)w;
		};
		connect(w, &QComboBox::activated, this, [w, apply](int idx) { apply(w->itemData(idx)); });
		if (editable)
			connect(w->lineEdit(), &QLineEdit::editingFinished, this,
				[w, apply]() { apply(QVariant(w->currentText())); });
		return w;
	}
	case OBS_PROPERTY_COLOR:
	case OBS_PROPERTY_COLOR_ALPHA: {
		const bool alpha = obs_property_get_type(p) == OBS_PROPERTY_COLOR_ALPHA;
		auto *w = new QPushButton();
		QColor c = toQColor(obs_data_get_int(settings_, name));
		if (!alpha)
			c.setAlpha(255);
		styleColorButton(w, c);
		connect(w, &QPushButton::clicked, this, [this, p, name, w, alpha, desc]() {
			QColor cur = toQColor(obs_data_get_int(settings_, name));
			QColorDialog::ColorDialogOptions opts;
			if (alpha)
				opts |= QColorDialog::ShowAlphaChannel;
			QColor picked = QColorDialog::getColor(cur, this, desc, opts);
			if (!picked.isValid())
				return;
			if (!alpha)
				picked.setAlpha(255);
			styleColorButton(w, picked);
			obs_data_set_int(settings_, name, fromQColor(picked));
			changed(p);
		});
		return w;
	}
	case OBS_PROPERTY_BUTTON: {
		auto *w = new QPushButton(desc);
		connect(w, &QPushButton::clicked, this, [this, p]() {
			if (obs_property_button_type(p) == OBS_BUTTON_URL) {
				QDesktopServices::openUrl(QUrl(qs(obs_property_button_url(p))));
				return;
			}
			if (obs_property_button_clicked(p, input_->content()))
				scheduleRebuild();
		});
		return w;
	}
	case OBS_PROPERTY_FONT: {
		auto *w = new QPushButton();
		{
			OBSDataAutoRelease font = obs_data_get_obj(settings_, name);
			w->setText(fontLabel(font));
		}
		connect(w, &QPushButton::clicked, this, [this, p, name, w, desc]() {
			OBSDataAutoRelease font = obs_data_get_obj(settings_, name);
			QFont initial;
			if (font) {
				initial.setFamily(qs(obs_data_get_string(font, "face")));
				initial.setStyleName(qs(obs_data_get_string(font, "style")));
				initial.setPointSize(std::max(1, int(obs_data_get_int(font, "size"))));
				const long long flags = obs_data_get_int(font, "flags");
				initial.setBold(flags & OBS_FONT_BOLD);
				initial.setItalic(flags & OBS_FONT_ITALIC);
				initial.setUnderline(flags & OBS_FONT_UNDERLINE);
				initial.setStrikeOut(flags & OBS_FONT_STRIKEOUT);
			}
			bool ok = false;
			const QFont f = QFontDialog::getFont(&ok, initial, this, desc);
			if (!ok)
				return;
			OBSDataAutoRelease out = obs_data_create();
			obs_data_set_string(out, "face", f.family().toUtf8().constData());
			obs_data_set_string(out, "style", f.styleName().toUtf8().constData());
			obs_data_set_int(out, "size", f.pointSize());
			int flags = 0;
			if (f.bold())
				flags |= OBS_FONT_BOLD;
			if (f.italic())
				flags |= OBS_FONT_ITALIC;
			if (f.underline())
				flags |= OBS_FONT_UNDERLINE;
			if (f.strikeOut())
				flags |= OBS_FONT_STRIKEOUT;
			obs_data_set_int(out, "flags", flags);
			obs_data_set_obj(settings_, name, out);
			w->setText(fontLabel(out));
			changed(p);
		});
		return w;
	}
	case OBS_PROPERTY_EDITABLE_LIST:
	case OBS_PROPERTY_FRAME_RATE:
	default: {
		auto *w = new QLabel(QStringLiteral("(this item cannot be edited yet)"));
		w->setStyleSheet(QStringLiteral("color:#646a78;"));
		return w;
	}
	case OBS_PROPERTY_INVALID:
	case OBS_PROPERTY_GROUP:
		return nullptr;
	}
}

void PropertiesDialog::changed(obs_property_t *p)
{
	// OBS 속성 보기와 같이: 수정 콜백(의존 항목 갱신) → 소스에 반영
	const bool refresh = obs_property_modified(p, settings_);
	input_->updateSettings(settings_);
	if (refresh)
		scheduleRebuild();
}

} // namespace goyo::ui
