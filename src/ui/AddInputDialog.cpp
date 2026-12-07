// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/AddInputDialog.h"

#include "core/Devices.h"
#include "core/TitleTemplate.h"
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
	setWindowTitle(QStringLiteral("입력 선택"));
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
	addFilePage(QStringLiteral("film"), QStringLiteral("비디오"),
		    {Kind::Media, "video", QStringLiteral("열 비디오 파일을 고르세요."),
		     QStringLiteral("비디오 (*.mp4 *.m4v *.mov *.mkv *.ts *.mts *.m2ts *.flv *.webm *.avi *.wmv *.mpg *.mpeg "
				    "*.mxf *.gif);;모든 파일 (*)"),
		     QStandardPaths::MoviesLocation});
	addCameraPage();
	addScreenPage();
	addStreamPage();
	addFilePage(QStringLiteral("image"), QStringLiteral("이미지"),
		    {Kind::Image, "image", QStringLiteral("JPEG, PNG, BMP 같은 그림 한 장을 쓰는 입력입니다."),
		     QStringLiteral("이미지 (*.png *.jpg *.jpeg *.gif *.bmp *.webp *.tga *.psd *.tif *.tiff *.heic);;모든 파일 (*)"),
		     QStandardPaths::PicturesLocation});
	addFilePage(QStringLiteral("photos"), QStringLiteral("사진"),
		    {Kind::Photos, "photos", QStringLiteral("사진 폴더를 통째로 골라 슬라이드쇼로 보여 줍니다."), QString(),
		     QStandardPaths::PicturesLocation});
	addFilePage(QStringLiteral("slides"), QStringLiteral("PowerPoint"),
		    {Kind::PowerPoint, "powerpoint",
		     QStringLiteral("PowerPoint 발표 파일을 슬라이드쇼로 보여 줍니다. ◀ ▶ 단추로 한 장씩 넘깁니다.\n"
				    "컴퓨터에 Microsoft PowerPoint가 설치되어 있어야 합니다. 애니메이션은 마지막 모습으로 나옵니다."),
		     QStringLiteral("PowerPoint (*.pptx *.ppt *.pptm *.ppsx *.pps)"), QStandardPaths::DocumentsLocation});
	addColorPage();
	addFilePage(QStringLiteral("speaker"), QStringLiteral("오디오"),
		    {Kind::Media, "audio", QStringLiteral("MP3, WAV 같은 오디오 파일을 고르세요."),
		     QStringLiteral("오디오 (*.mp3 *.wav *.aac *.m4a *.flac *.ogg *.opus *.aif *.aiff);;모든 파일 (*)"),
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
	bl->addWidget(new QLabel(QStringLiteral("번호"), bar));
	number_ = new QComboBox(bar);
	number_->setMinimumWidth(80);
	number_->setToolTip(QStringLiteral("새 입력을 넣을 자리. 뒤에 있던 입력은 한 칸씩 밀립니다"));
	for (int i = 1; i <= nextNumber; ++i)
		number_->addItem(QString::number(i), i);
	number_->setCurrentIndex(number_->count() - 1);
	bl->addWidget(number_);
	bl->addStretch(1);
	auto *ok = new QPushButton(QStringLiteral("확인"), bar);
	ok->setObjectName(QStringLiteral("InputSelectOk"));
	ok->setMinimumWidth(100);
	ok->setDefault(true);
	auto *cancel = new QPushButton(QStringLiteral("취소"), bar);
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
	path->setPlaceholderText(folder ? QStringLiteral("폴더 경로") : QStringLiteral("파일 경로"));
	auto *browse = new QPushButton(QStringLiteral("찾아보기…"), page);
	browse->setAutoDefault(false);
	row->addWidget(path, 1);
	row->addWidget(browse);
	l->addLayout(row);
	auto *recent = new QListWidget(page);
	recent->setObjectName(QStringLiteral("InputSelectFiles"));
	recent->setSelectionMode(QAbstractItemView::ExtendedSelection);
	recent->setTextElideMode(Qt::ElideMiddle);
	recent->setToolTip(QStringLiteral("최근에 쓴 항목. ⌘·⇧을 누르고 누르면 여러 개를 고릅니다 (두 번 누르면 바로 추가)"));
	recent->addItems(QSettings().value(recentKey).toStringList());
	l->addWidget(recent, 1);
	auto *bottom = new QHBoxLayout();
	bottom->addStretch(1);
	auto *clear = new QPushButton(QStringLiteral("목록 지우기"), page);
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
			return folder ? QStringLiteral("폴더를 고르세요.") : QStringLiteral("파일을 고르세요.");
		for (const QString &f : files) {
			const QFileInfo info(f);
			if (!info.exists() || info.isDir() != folder)
				return QStringLiteral("찾을 수 없습니다:\n%1").arg(f);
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
	auto *form = formLayout();
	auto *device = new QComboBox(page);
	for (const core::devices::Device &d : core::devices::cameras())
		device->addItem(QString::fromStdString(d.name), QString::fromStdString(d.id));
	if (device->count() == 0) {
		device->addItem(QStringLiteral("연결된 카메라가 없습니다"));
		device->setEnabled(false);
	}
	auto *size = new QComboBox(page);
	// macos-avcapture "preset" 값 (AVCaptureSessionPreset…)
	size->addItem(QStringLiteral("자동 (카메라의 높은 화질)"), QStringLiteral("AVCaptureSessionPresetHigh"));
	size->addItem(QStringLiteral("1920 x 1080"), QStringLiteral("AVCaptureSessionPreset1920x1080"));
	size->addItem(QStringLiteral("1280 x 720"), QStringLiteral("AVCaptureSessionPreset1280x720"));
	size->addItem(QStringLiteral("640 x 480"), QStringLiteral("AVCaptureSessionPreset640x480"));
	form->addRow(QStringLiteral("카메라"), device);
	form->addRow(QStringLiteral("해상도"), size);
	l->addLayout(form);
	auto *audio = new QCheckBox(QStringLiteral("카메라(캡처 장치)의 소리도 받기"), page);
	audio->setChecked(true);
	l->addWidget(audio);
	l->addStretch(1);
	addPage(QStringLiteral("camera"), QStringLiteral("카메라"), page, [device, size, audio](Request &r) -> QString {
		if (!device->isEnabled())
			return QStringLiteral("연결된 카메라가 없습니다. 카메라를 연결하고 이 창을 다시 여세요.");
		r.kind = Kind::Camera;
		OBSDataAutoRelease s = core::Input::defaultSettings(r.kind);
		obs_data_set_string(s, "device", device->currentData().toString().toUtf8().constData());
		obs_data_set_bool(s, "use_preset", true);
		obs_data_set_string(s, "preset", size->currentData().toString().toUtf8().constData());
		obs_data_set_bool(s, "enable_audio", audio->isChecked());
		r.settings = s.Get();
		r.name = device->currentText();
		return {};
	});
}

void AddInputDialog::addScreenPage()
{
	auto *page = new QWidget(pages_);
	auto *l = pageLayout(page);
	l->addWidget(headerLabel(QStringLiteral("이 컴퓨터의 화면을 입력으로 씁니다. 확인을 누르면 어느 화면·창인지 고르는 창이 열립니다."), page));
	auto *group = new QButtonGroup(page);
	// screen_capture "type": 0 디스플레이, 1 창, 2 앱
	const QString types[] = {QStringLiteral("화면 전체"), QStringLiteral("창 하나"), QStringLiteral("앱 하나")};
	for (int i = 0; i < 3; ++i) {
		auto *b = new QRadioButton(types[i], page);
		group->addButton(b, i);
		l->addWidget(b);
	}
	group->button(0)->setChecked(true);
	auto *cursor = new QCheckBox(QStringLiteral("마우스 포인터 보이기"), page);
	cursor->setChecked(true);
	l->addSpacing(8);
	l->addWidget(cursor);
	l->addStretch(1);
	addPage(QStringLiteral("monitor"), QStringLiteral("화면 캡처"), page, [group, cursor](Request &r) -> QString {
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
	type->addItem(QStringLiteral("SRT (Listener) · 휴대폰·원격 송출 받기"), QStringLiteral("srt://0.0.0.0:9000?mode=listener"));
	type->addItem(QStringLiteral("SRT (Caller) · 상대에게 연결"), QStringLiteral("srt://"));
	type->addItem(QStringLiteral("RTSP over TCP/UDP"), QStringLiteral("rtsp://"));
	type->addItem(QStringLiteral("RTMP"), QStringLiteral("rtmp://"));
	type->addItem(QStringLiteral("HTTP · HLS"), QStringLiteral("https://"));
	type->addItem(QStringLiteral("UDP · RTP (MPEG-TS)"), QStringLiteral("udp://"));
	auto *url = new QLineEdit(type->itemData(0).toString(), page);
	form->addRow(QStringLiteral("스트림 종류"), type);
	form->addRow(QStringLiteral("URL"), url);
	l->addLayout(form);
	l->addStretch(1);
	connect(type, &QComboBox::currentIndexChanged, this, [type, url](int i) { url->setText(type->itemData(i).toString()); });
	addPage(QStringLiteral("srt"), QStringLiteral("스트림 / SRT"), page, [type, url](Request &r) -> QString {
		const QString u = url->text().trimmed();
		const QUrl parsed(u);
		if (!parsed.isValid() || parsed.scheme().isEmpty() || parsed.host().isEmpty())
			return QStringLiteral("스트림 주소(URL)를 넣으세요.");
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
	auto *solid = new QRadioButton(QStringLiteral("단색"), page);
	auto *bars = new QRadioButton(QStringLiteral("싱크 테스트 (컬러 바 · 플래시 · 비프)"), page);
	auto *clear = new QRadioButton(QStringLiteral("투명"), page);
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
		const QColor c = QColorDialog::getColor(color_, this, QStringLiteral("색 고르기"));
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
	addPage(QStringLiteral("palette"), QStringLiteral("색"), page, [this, group](Request &r) -> QString {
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
		r.name = transparent ? QStringLiteral("투명") : QString();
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
		device->addItem(QStringLiteral("오디오 입력 장치가 없습니다"));
		device->setEnabled(false);
	}
	form->addRow(QStringLiteral("오디오 장치"), device);
	l->addLayout(form);
	l->addStretch(1);
	addPage(QStringLiteral("mic"), QStringLiteral("오디오 입력"), page, [device](Request &r) -> QString {
		if (!device->isEnabled())
			return QStringLiteral("오디오 입력 장치가 없습니다. 마이크를 연결하고 이 창을 다시 여세요.");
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
	l->addWidget(headerLabel(QStringLiteral("타이틀 모양을 고르세요. 확인을 누르면 글자를 넣는 창이 열립니다."), page));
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
			    QStringLiteral("텍스트\n배경 없이 글자만 (글꼴·색·외곽선 설정)"), grid);
	grid->setCurrentRow(0);
	l->addWidget(grid, 1);
	connect(grid, &QListWidget::itemDoubleClicked, this, [this]() { accept(); });
	addPage(QStringLiteral("text"), QStringLiteral("타이틀"), page, [grid](Request &r) -> QString {
		if (!grid->currentItem())
			return QStringLiteral("타이틀 모양을 고르세요.");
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
	form->addRow(QStringLiteral("가로"), width);
	form->addRow(QStringLiteral("세로"), height);
	l->addLayout(form);
	l->addStretch(1);
	addPage(QStringLiteral("globe"), QStringLiteral("웹 브라우저"), page, [url, width, height](Request &r) -> QString {
		const QUrl u = QUrl::fromUserInput(url->text().trimmed());
		if (!u.isValid() || u.isEmpty())
			return QStringLiteral("웹페이지 주소(URL)를 넣으세요.");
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
