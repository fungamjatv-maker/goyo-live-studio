// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/AddInputDialog.h"

#include "core/Devices.h"
#include "core/TitleTemplate.h"
#include "ui/CameraForm.h"
#include "ui/Theme.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QSettings>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QUrl>
#include <QVBoxLayout>

namespace goyo::ui {

namespace {

using Kind = core::Input::Kind;

constexpr int kMaxRecentFiles = 30;

QLabel *headerLabel(const QString &text, QWidget *parent)
{
	auto *l = new QLabel(text, parent);
	l->setObjectName(QStringLiteral("InputSelectHeader"));
	l->setWordWrap(true);
	return l;
}

// 고른 항목에서도 흰색 그대로 (Qt는 선택된 아이콘을 강조색으로 물들인다)
QIcon plainIcon(const QString &name)
{
	const QIcon base = theme::icon(name, Qt::white);
	QIcon out;
	for (int size : {20, 40}) {
		const QPixmap pm = base.pixmap(QSize(size, size), 1.0);
		out.addPixmap(pm, QIcon::Normal);
		out.addPixmap(pm, QIcon::Selected);
	}
	return out;
}

QFormLayout *formLayout()
{
	auto *f = new QFormLayout();
	f->setContentsMargins(0, 6, 0, 0);
	f->setHorizontalSpacing(14);
	f->setVerticalSpacing(10);
	f->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
	f->setFormAlignment(Qt::AlignLeft | Qt::AlignTop); // macOS 기본은 가운데 정렬
	f->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
	return f;
}

QVBoxLayout *pageLayout(QWidget *page)
{
	auto *l = new QVBoxLayout(page);
	l->setContentsMargins(14, 14, 14, 10);
	l->setSpacing(8);
	return l;
}

} // namespace

AddInputDialog::AddInputDialog(int nextNumber, QWidget *parent) : QDialog(parent)
{
	setObjectName(QStringLiteral("InputSelect"));
	setWindowTitle(QStringLiteral("Input Select"));
	resize(880, 600);

	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(0, 0, 0, 0);
	root->setSpacing(0);
	auto *body = new QHBoxLayout();
	body->setSpacing(0);
	list_ = new QListWidget(this);
	list_->setObjectName(QStringLiteral("InputSelectList"));
	list_->setFixedWidth(210);
	list_->setIconSize(QSize(20, 20));
	list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	body->addWidget(list_);
	pages_ = new QStackedWidget(this);
	body->addWidget(pages_, 1);
	root->addLayout(body, 1);

	// 순서는 vMix와 같다 (만들지 않은 종류는 뺐다)
	addFilePage(QStringLiteral("film"), QStringLiteral("Video"),
		    {Kind::Media, "video", QStringLiteral("Select the Video file to open."),
		     QStringLiteral("Video (*.mp4 *.m4v *.mov *.mkv *.ts *.mts *.m2ts *.flv *.webm *.avi *.wmv *.mpg *.mpeg "
				    "*.mxf *.gif);;All Files (*)"),
		     QStandardPaths::MoviesLocation});
	addCameraPage();
	addScreenPage();
	addStreamPage();
	addFilePage(QStringLiteral("image"), QStringLiteral("Image"),
		    {Kind::Image, "image", QStringLiteral("This input is for single images such as JPEG, PNG and BMP files."),
		     QStringLiteral("Image (*.png *.jpg *.jpeg *.gif *.bmp *.webp *.tga *.psd *.tif *.tiff *.heic);;All Files (*)"),
		     QStandardPaths::PicturesLocation});
	addFilePage(QStringLiteral("photos"), QStringLiteral("Photos"),
		    {Kind::Photos, "photos", QStringLiteral("Select a folder of photos to display as a slideshow."), QString(),
		     QStandardPaths::PicturesLocation});
	addFilePage(QStringLiteral("slides"), QStringLiteral("PowerPoint"),
		    {Kind::PowerPoint, "powerpoint",
		     QStringLiteral("Please save and close any open copy of PowerPoint before selecting this option.\n"
				    "Microsoft PowerPoint must be installed on this computer. Animations are shown in their final state."),
		     QStringLiteral("PowerPoint (*.pptx *.ppt *.pptm *.ppsx *.pps)"), QStandardPaths::DocumentsLocation});
	addColorPage();
	addFilePage(QStringLiteral("speaker"), QStringLiteral("Audio"),
		    {Kind::Media, "audio", QStringLiteral("Select an Audio file such as MP3 or WAV."),
		     QStringLiteral("Audio (*.mp3 *.wav *.aac *.m4a *.flac *.ogg *.opus *.aif *.aiff);;All Files (*)"),
		     QStandardPaths::MusicLocation});
	addAudioInputPage();
	addTitlePage();
	addBrowserPage();

	// ---- 아래 줄 (vMix): 번호 | 확인 · 취소 ----
	auto *bar = new QWidget(this);
	bar->setObjectName(QStringLiteral("InputSelectBar"));
	bar->setAttribute(Qt::WA_StyledBackground);
	auto *bl = new QHBoxLayout(bar);
	bl->setContentsMargins(14, 10, 14, 10);
	bl->addWidget(new QLabel(QStringLiteral("Number"), bar));
	number_ = new QComboBox(bar);
	number_->setMinimumWidth(80);
	number_->setToolTip(QStringLiteral("Position of the new input. Inputs after it move along by one"));
	for (int i = 1; i <= nextNumber; ++i)
		number_->addItem(QString::number(i), i);
	number_->setCurrentIndex(number_->count() - 1);
	bl->addWidget(number_);
	bl->addStretch(1);
	auto *ok = new QPushButton(QStringLiteral("OK"), bar);
	ok->setObjectName(QStringLiteral("InputSelectOk"));
	ok->setMinimumWidth(100);
	ok->setDefault(true);
	auto *cancel = new QPushButton(QStringLiteral("Cancel"), bar);
	cancel->setMinimumWidth(100);
	cancel->setAutoDefault(false);
	bl->addWidget(ok);
	bl->addWidget(cancel);
	root->addWidget(bar);
	connect(ok, &QPushButton::clicked, this, &AddInputDialog::accept);
	connect(cancel, &QPushButton::clicked, this, &QDialog::reject);

	connect(list_, &QListWidget::currentRowChanged, pages_, &QStackedWidget::setCurrentIndex);
	list_->setCurrentRow(0);
	list_->setFocus();
}

void AddInputDialog::accept()
{
	Request r;
	const QString problem = collect_[size_t(pages_->currentIndex())](r);
	if (!problem.isEmpty()) {
		QMessageBox::information(this, windowTitle(), problem);
		return;
	}
	r.number = number_->currentData().toInt();
	request_ = r;
	QDialog::accept();
}

void AddInputDialog::addPage(const QString &icon, const QString &label, QWidget *page, Collect collect)
{
	list_->addItem(new QListWidgetItem(plainIcon(icon), label));
	pages_->addWidget(page);
	collect_.push_back(std::move(collect));
}

// 파일·폴더를 고르는 종류 (vMix: 안내 · 경로 + Browse · 최근 파일 목록 · Clear)
void AddInputDialog::addFilePage(const QString &icon, const QString &label, const FileSpec &spec)
{
	const bool folder = spec.filter.isEmpty();
	const QString recentKey = QStringLiteral("inputSelect/recent/") + QLatin1String(spec.key);

	auto *page = new QWidget(pages_);
	auto *l = pageLayout(page);
	l->addWidget(headerLabel(spec.header, page));
	auto *row = new QHBoxLayout();
	auto *path = new QLineEdit(page);
	path->setPlaceholderText(folder ? QStringLiteral("Folder path") : QStringLiteral("File path"));
	auto *browse = new QPushButton(QStringLiteral("Browse"), page);
	browse->setAutoDefault(false);
	row->addWidget(path, 1);
	row->addWidget(browse);
	l->addLayout(row);
	auto *recent = new QListWidget(page);
	recent->setObjectName(QStringLiteral("InputSelectFiles"));
	recent->setSelectionMode(QAbstractItemView::ExtendedSelection);
	recent->setTextElideMode(Qt::ElideMiddle);
	recent->setToolTip(QStringLiteral("Recent items. Hold ⌘ or ⇧ to select several, double click to add immediately"));
	recent->addItems(QSettings().value(recentKey).toStringList());
	l->addWidget(recent, 1);
	auto *bottom = new QHBoxLayout();
	bottom->addStretch(1);
	auto *clear = new QPushButton(QStringLiteral("Clear"), page);
	clear->setAutoDefault(false);
	bottom->addWidget(clear);
	l->addLayout(bottom);

	// 고른 파일을 목록 맨 위에 올리고 선택한다
	auto choose = [recent, path](const QStringList &files) {
		if (files.isEmpty())
			return;
		for (const QString &f : files)
			for (QListWidgetItem *old : recent->findItems(f, Qt::MatchExactly))
				delete old;
		recent->clearSelection();
		for (int i = int(files.size()) - 1; i >= 0; --i)
			recent->insertItem(0, files[i]);
		for (int i = 0; i < files.size(); ++i)
			recent->item(i)->setSelected(true);
		path->setText(files.first());
	};
	connect(browse, &QPushButton::clicked, this, [this, choose, path, folder, label, spec]() {
		QString dir = QFileInfo(path->text()).absolutePath();
		if (path->text().isEmpty() || !QFileInfo::exists(dir))
			dir = QStandardPaths::writableLocation(QStandardPaths::StandardLocation(spec.location));
		if (folder) {
			const QString d = QFileDialog::getExistingDirectory(this, label, dir);
			if (!d.isEmpty())
				choose({d});
		} else {
			choose(QFileDialog::getOpenFileNames(this, label, dir, spec.filter));
		}
	});
	connect(recent, &QListWidget::itemSelectionChanged, this, [recent, path]() {
		const auto sel = recent->selectedItems();
		if (!sel.isEmpty())
			path->setText(sel.first()->text());
	});
	// 경로를 직접 고치면 목록 선택은 푼다 (경로 칸이 우선)
	connect(path, &QLineEdit::textEdited, recent, &QListWidget::clearSelection);
	connect(recent, &QListWidget::itemDoubleClicked, this, [this]() { accept(); });
	connect(clear, &QPushButton::clicked, this, [recent, path, recentKey]() {
		recent->clear();
		path->clear();
		QSettings().remove(recentKey);
	});

	addPage(icon, label, page, [recent, path, folder, recentKey, spec](Request &r) -> QString {
		QStringList files;
		for (int i = 0; i < recent->count(); ++i) // 고른 순서가 아니라 목록 순서
			if (recent->item(i)->isSelected())
				files << recent->item(i)->text();
		if (files.isEmpty() && !path->text().trimmed().isEmpty())
			files << path->text().trimmed();
		if (files.isEmpty())
			return folder ? QStringLiteral("Please select a folder.") : QStringLiteral("Please select a file.");
		for (const QString &f : files) {
			const QFileInfo info(f);
			if (!info.exists() || info.isDir() != folder)
				return QStringLiteral("Not found:\n%1").arg(f);
		}
		QStringList saved = files;
		for (int i = 0; i < recent->count(); ++i)
			if (!saved.contains(recent->item(i)->text()))
				saved << recent->item(i)->text();
		QSettings().setValue(recentKey, saved.mid(0, kMaxRecentFiles));
		r.kind = spec.kind;
		r.files = files;
		return {};
	});
}

void AddInputDialog::addCameraPage()
{
	auto *page = new QWidget(pages_);
	auto *l = pageLayout(page);
	auto *form = new CameraForm(nullptr, page);
	l->addWidget(form);
	l->addStretch(1);
	addPage(QStringLiteral("camera"), QStringLiteral("Camera"), page, [form](Request &r) -> QString {
		r.kind = Kind::Camera;
		OBSDataAutoRelease s = core::Input::defaultSettings(r.kind);
		const QString problem = form->collect(s);
		if (!problem.isEmpty())
			return problem;
		r.settings = s.Get();
		r.name = form->cameraName();
		return {};
	});
}

void AddInputDialog::addScreenPage()
{
	auto *page = new QWidget(pages_);
	auto *l = pageLayout(page);
	l->addWidget(headerLabel(QStringLiteral("Use a display or window of this computer as an input. Click OK to choose which one."), page));
	auto *group = new QButtonGroup(page);
	// screen_capture "type": 0 디스플레이, 1 창, 2 앱
	const QString types[] = {QStringLiteral("Display"), QStringLiteral("Window"), QStringLiteral("Application")};
	for (int i = 0; i < 3; ++i) {
		auto *b = new QRadioButton(types[i], page);
		group->addButton(b, i);
		l->addWidget(b);
	}
	group->button(0)->setChecked(true);
	auto *cursor = new QCheckBox(QStringLiteral("Show Mouse Cursor"), page);
	cursor->setChecked(true);
	l->addSpacing(8);
	l->addWidget(cursor);
	l->addStretch(1);
	addPage(QStringLiteral("monitor"), QStringLiteral("Desktop Capture"), page, [group, cursor](Request &r) -> QString {
		r.kind = Kind::Screen;
		OBSDataAutoRelease s = core::Input::defaultSettings(r.kind);
		obs_data_set_int(s, "type", group->checkedId());
		obs_data_set_bool(s, "show_cursor", cursor->isChecked());
		r.settings = s.Get();
		return {};
	});
}

void AddInputDialog::addStreamPage()
{
	auto *page = new QWidget(pages_);
	auto *l = pageLayout(page);
	auto *form = formLayout();
	auto *type = new QComboBox(page);
	type->addItem(QStringLiteral("SRT (Listener)"), QStringLiteral("srt://0.0.0.0:9000?mode=listener"));
	type->addItem(QStringLiteral("SRT (Caller)"), QStringLiteral("srt://"));
	type->addItem(QStringLiteral("RTSP over TCP/UDP"), QStringLiteral("rtsp://"));
	type->addItem(QStringLiteral("RTMP"), QStringLiteral("rtmp://"));
	type->addItem(QStringLiteral("HTTP · HLS"), QStringLiteral("https://"));
	type->addItem(QStringLiteral("UDP · RTP (MPEG-TS)"), QStringLiteral("udp://"));
	auto *url = new QLineEdit(type->itemData(0).toString(), page);
	form->addRow(QStringLiteral("Stream Type"), type);
	form->addRow(QStringLiteral("URL"), url);
	l->addLayout(form);
	l->addStretch(1);
	connect(type, &QComboBox::currentIndexChanged, this, [type, url](int i) { url->setText(type->itemData(i).toString()); });
	addPage(QStringLiteral("srt"), QStringLiteral("Stream / SRT"), page, [type, url](Request &r) -> QString {
		const QString u = url->text().trimmed();
		const QUrl parsed(u);
		if (!parsed.isValid() || parsed.scheme().isEmpty() || parsed.host().isEmpty())
			return QStringLiteral("Please enter the URL of the stream.");
		r.kind = Kind::Srt;
		OBSDataAutoRelease s = core::Input::defaultSettings(r.kind);
		obs_data_set_string(s, "input", u.toUtf8().constData());
		// SRT·UDP·RTP는 MPEG-TS, 나머지는 FFmpeg가 주소로 형식을 알아낸다
		const QString scheme = parsed.scheme().toLower();
		const bool ts = scheme == QLatin1String("srt") || scheme == QLatin1String("udp");
		obs_data_set_string(s, "input_format", ts ? "mpegts" : "");
		r.settings = s.Get();
		if (type->currentIndex() != 0)
			r.name = parsed.host();
		return {};
	});
}

void AddInputDialog::addColorPage()
{
	auto *page = new QWidget(pages_);
	auto *l = pageLayout(page);
	auto *group = new QButtonGroup(page);
	auto *solid = new QRadioButton(QStringLiteral("Colour"), page);
	auto *bars = new QRadioButton(QStringLiteral("Colour Bars"), page);
	auto *clear = new QRadioButton(QStringLiteral("Transparent"), page);
	group->addButton(solid, 0);
	group->addButton(bars, 1);
	group->addButton(clear, 2);
	solid->setChecked(true);
	auto *swatch = new QPushButton(page);
	swatch->setFixedSize(120, 28);
	swatch->setAutoDefault(false);
	auto paint = [this, swatch]() {
		swatch->setText(color_.name().toUpper());
		swatch->setStyleSheet(QStringLiteral("background:%1; color:%2;")
					      .arg(color_.name(), color_.lightness() > 140 ? QStringLiteral("#111")
											   : QStringLiteral("#fff")));
	};
	paint();
	connect(swatch, &QPushButton::clicked, this, [this, solid, paint]() {
		const QColor c = QColorDialog::getColor(color_, this, QStringLiteral("Select Colour"));
		if (!c.isValid())
			return;
		color_ = c;
		solid->setChecked(true);
		paint();
	});
	auto *row = new QHBoxLayout();
	row->addWidget(solid);
	row->addWidget(swatch);
	row->addStretch(1);
	l->addLayout(row);
	l->addWidget(bars);
	l->addWidget(clear);
	l->addStretch(1);
	addPage(QStringLiteral("palette"), QStringLiteral("Colour"), page, [this, group](Request &r) -> QString {
		if (group->checkedId() == 1) {
			r.kind = Kind::SyncTest;
			return {};
		}
		r.kind = Kind::Color;
		OBSDataAutoRelease s = core::Input::defaultSettings(r.kind);
		const bool transparent = group->checkedId() == 2;
		// 0xAABBGGRR
		const uint32_t v = transparent ? 0u
					       : 0xFF000000u | uint32_t(color_.blue()) << 16 | uint32_t(color_.green()) << 8 |
							 uint32_t(color_.red());
		obs_data_set_int(s, "color", v);
		r.settings = s.Get();
		r.name = transparent ? QStringLiteral("Transparent") : QString();
		return {};
	});
}

void AddInputDialog::addAudioInputPage()
{
	auto *page = new QWidget(pages_);
	auto *l = pageLayout(page);
	auto *form = formLayout();
	auto *device = new QComboBox(page);
	for (const core::devices::Device &d : core::devices::audioInputs())
		device->addItem(QString::fromStdString(d.name), QString::fromStdString(d.id));
	if (device->count() == 0) {
		device->addItem(QStringLiteral("No audio input devices"));
		device->setEnabled(false);
	}
	form->addRow(QStringLiteral("Audio Device"), device);
	l->addLayout(form);
	l->addStretch(1);
	addPage(QStringLiteral("mic"), QStringLiteral("Audio Input"), page, [device](Request &r) -> QString {
		if (!device->isEnabled())
			return QStringLiteral("There are no audio input devices. Connect a microphone and open this window again.");
		r.kind = Kind::Audio;
		OBSDataAutoRelease s = core::Input::defaultSettings(r.kind);
		obs_data_set_string(s, "device_id", device->currentData().toString().toUtf8().constData());
		r.settings = s.Get();
		if (device->currentData().toString() != QLatin1String("default"))
			r.name = device->currentText();
		return {};
	});
}

void AddInputDialog::addTitlePage()
{
	auto *page = new QWidget(pages_);
	auto *l = pageLayout(page);
	l->addWidget(headerLabel(QStringLiteral("Select a title. Click OK to enter the text."), page));
	auto *grid = new QListWidget(page);
	grid->setObjectName(QStringLiteral("InputSelectFiles"));
	for (const core::titles::TemplateInfo &t : core::titles::templates()) {
		auto *item = new QListWidgetItem(plainIcon(QStringLiteral("text")),
						 QStringLiteral("%1\n%2").arg(QString::fromStdString(t.name),
									       QString::fromStdString(t.description)),
						 grid);
		item->setData(Qt::UserRole, QString::fromStdString(t.id));
	}
	new QListWidgetItem(plainIcon(QStringLiteral("text")),
			    QStringLiteral("Text\nText only with no background (font, colour, outline)"), grid);
	grid->setCurrentRow(0);
	l->addWidget(grid, 1);
	connect(grid, &QListWidget::itemDoubleClicked, this, [this]() { accept(); });
	addPage(QStringLiteral("text"), QStringLiteral("Title"), page, [grid](Request &r) -> QString {
		if (!grid->currentItem())
			return QStringLiteral("Please select a title.");
		const QString id = grid->currentItem()->data(Qt::UserRole).toString();
		if (id.isEmpty()) {
			r.kind = Kind::Title;
			return {};
		}
		r.kind = Kind::Template;
		OBSDataAutoRelease s = core::titles::defaultSettings(id.toStdString());
		r.settings = s.Get();
		return {};
	});
}

void AddInputDialog::addBrowserPage()
{
	auto *page = new QWidget(pages_);
	auto *l = pageLayout(page);
	auto *form = formLayout();
	OBSDataAutoRelease defaults = core::Input::defaultSettings(Kind::Browser);
	auto *url = new QLineEdit(page);
	url->setPlaceholderText(QStringLiteral("https://"));
	auto spin = [page](int v) {
		auto *s = new QSpinBox(page);
		s->setRange(16, 8192);
		s->setValue(v);
		s->setMaximumWidth(120);
		return s;
	};
	auto *width = spin(int(obs_data_get_int(defaults, "width")));
	auto *height = spin(int(obs_data_get_int(defaults, "height")));
	form->addRow(QStringLiteral("URL"), url);
	form->addRow(QStringLiteral("Width"), width);
	form->addRow(QStringLiteral("Height"), height);
	l->addLayout(form);
	l->addStretch(1);
	addPage(QStringLiteral("globe"), QStringLiteral("Web Browser"), page, [url, width, height](Request &r) -> QString {
		const QUrl u = QUrl::fromUserInput(url->text().trimmed());
		if (!u.isValid() || u.isEmpty())
			return QStringLiteral("Please enter the URL of the web page.");
		r.kind = Kind::Browser;
		OBSDataAutoRelease s = core::Input::defaultSettings(r.kind);
		obs_data_set_string(s, "url", u.toString(QUrl::FullyEncoded).toUtf8().constData());
		obs_data_set_int(s, "width", width->value());
		obs_data_set_int(s, "height", height->value());
		r.settings = s.Get();
		r.name = u.host();
		return {};
	});
}

} // namespace goyo::ui
