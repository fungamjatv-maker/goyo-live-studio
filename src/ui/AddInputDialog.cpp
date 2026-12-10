// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/TitleDesigner.h"
#include "ui/AddInputDialog.h"

#include "core/ChatOverlay.h"
#include "core/Devices.h"
#include "core/SecretStore.h"
#include "ui/ChatBoxEditor.h"
#include "ui/ChatDesignPicker.h"
#include "core/NdiInput.h"
#include "core/NdiOutput.h"
#include "core/TitleDesign.h"
#include "ui/CameraForm.h"
#include "ui/Theme.h"
#include "ui/VmixWidgets.h"

#include <QSignalBlocker>
#include <QScrollArea>
#include <QScreen>
#include <QGuiApplication>
#include <QClipboard>
#include <QPointer>
#include <QButtonGroup>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDir>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSettings>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>
#include <QShortcut>
#include <QKeySequence>
#include <functional>

#include <algorithm>
#include <memory>

namespace goyo::ui {

namespace {

using Kind = core::Input::Kind;

constexpr int kMaxRecentFiles = 30;

// 최근 목록의 Clear: 고른 항목이 있으면 그것만, 없으면 전부 지운다. Delete 키로도 고른 항목을 지운다.
// stored = 목록 항목이 설정에 저장된 글 (파일 경로 · 주소 · "종류|주소")
void wireRecentClear(QPushButton *clear, QListWidget *recent, const QString &key,
		     const std::function<QString(QListWidgetItem *)> &stored, const std::function<void()> &cleared = {})
{
	clear->setToolTip(QStringLiteral("Removes the selected items (Delete key). With nothing selected, removes all"));
	const auto run = [recent, key, stored, cleared](bool all) {
		const QList<QListWidgetItem *> sel = recent->selectedItems();
		if (sel.isEmpty() && !all)
			return;
		if (sel.isEmpty()) {
			recent->clear();
			QSettings().remove(key);
		} else {
			QStringList saved = QSettings().value(key).toStringList();
			for (QListWidgetItem *item : sel) {
				saved.removeAll(stored(item));
				delete item;
			}
			QSettings().setValue(key, saved);
		}
		if (cleared)
			cleared();
	};
	QObject::connect(clear, &QPushButton::clicked, recent, [run]() { run(true); });
	auto *del = new QShortcut(QKeySequence::Delete, recent, nullptr, nullptr, Qt::WidgetShortcut);
	QObject::connect(del, &QShortcut::activated, recent, [run]() { run(false); });
}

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

// 투명한 곳이 보이게 바둑판 위에 얹은 그림 (vMix 제목 목록)
QIcon checkerIcon(const QImage &image)
{
	QPixmap pm(352, 198);
	pm.setDevicePixelRatio(1);
	QPainter p(&pm);
	for (int y = 0; y < 198; y += 18)
		for (int x = 0; x < 352; x += 18)
			p.fillRect(x, y, 18, 18, ((x + y) / 18) % 2 ? QColor(0xcccccc) : QColor(0x9a9a9a));
	if (!image.isNull())
		p.drawImage(0, 0, image);
	p.end();
	QIcon icon;
	icon.addPixmap(pm, QIcon::Normal);
	icon.addPixmap(pm, QIcon::Selected);
	return icon;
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
	list_->setFixedWidth(232);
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
	addListPage();
	addCameraPage();
	addScreenPage();
	addStreamPage();
	addSequencePage();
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
	addChatPage();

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
	page->setObjectName(QStringLiteral("VPage"));
	page->setProperty("light", true);
	page->setAttribute(Qt::WA_StyledBackground);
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
	for (const QString &f : QSettings().value(recentKey).toStringList()) // 지워졌거나 옮긴 파일 · 폴더는 보이지 않는다
		if (QFileInfo::exists(f))
			recent->addItem(f);
	l->addWidget(recent, 1);
	auto *bottom = new QHBoxLayout();
	QCheckBox *interlaced = nullptr;
	if (QLatin1String(spec.key) == QLatin1String("video")) {
		interlaced = new QCheckBox(QStringLiteral("Video is Interlaced"), page);
		interlaced->setToolTip(QStringLiteral("Interlaced files are detected automatically. Tick this if you still see lines in moving parts"));
		bottom->addWidget(interlaced);
	}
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
	wireRecentClear(clear, recent, recentKey, [](QListWidgetItem *item) { return item->text(); }, [path]() { path->clear(); });

	addPage(icon, label, page, [recent, path, folder, recentKey, spec, interlaced](Request &r) -> QString {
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
		r.interlaced = interlaced && interlaced->isChecked();
		return {};
	});
}

void AddInputDialog::addCameraPage()
{
	// 카메라 목록 · 형식을 읽는 데 2초쯤 걸린다: 창을 열 때가 아니라 Camera를 처음 고를 때 만든다 (D-111)
	auto *page = new QWidget(pages_);
	auto *l = pageLayout(page);
	auto *wait = new QLabel(QStringLiteral("Searching for cameras..."), page);
	l->addWidget(wait);
	l->addStretch(1);
	auto form = std::make_shared<QPointer<CameraForm>>();
	const int row = pages_->count();
	connect(list_, &QListWidget::currentRowChanged, this, [this, row, page, l, wait, form](int now) {
		if (now != row || *form)
			return;
		// 안내 글이 먼저 그려지게 한 박자 뒤에 만든다
		QTimer::singleShot(30, this, [page, l, wait, form]() {
			if (*form)
				return;
			*form = new CameraForm(nullptr, page);
			l->insertWidget(0, form->data());
			wait->hide();
		});
	});
	addPage(QStringLiteral("camera"), QStringLiteral("Camera"), page, [form](Request &r) -> QString {
		if (!*form)
			return QStringLiteral("Searching for cameras. Please wait a moment.");
		r.kind = Kind::Camera;
		OBSDataAutoRelease s = core::Input::defaultSettings(r.kind);
		const QString problem = (*form)->collect(s);
		if (!problem.isEmpty())
			return problem;
		r.settings = s.Get();
		r.name = (*form)->cameraName();
		return {};
	});
}

// 네트워크의 NDI 화면을 작은 그림으로 늘어놓는다 (vMix Network)
AddInputDialog::Collect AddInputDialog::ndiPage(QStackedWidget *stack)
{
	auto *page = new QWidget(stack);
	auto *l = new QVBoxLayout(page);
	l->setContentsMargins(0, 0, 0, 0);
	l->setSpacing(8);
	stack->addWidget(page);
	auto *note = headerLabel(QStringLiteral("Searching for NDI® sources on the network...  <a href=\"https://ndi.video\">ndi.video</a>"), page);
	note->setOpenExternalLinks(true);
	l->addWidget(note);
	auto *list = new QListWidget(page);
	list->setObjectName(QStringLiteral("InputSelectFiles"));
	list->setViewMode(QListView::IconMode);
	list->setIconSize(QSize(176, 99));
	list->setGridSize(QSize(200, 152));
	list->setResizeMode(QListView::Adjust);
	list->setMovement(QListView::Static);
	list->setWordWrap(true);
	l->addWidget(list, 1);
	connect(list, &QListWidget::itemDoubleClicked, this, [this]() { accept(); });
	auto *row = new QHBoxLayout();
	auto *low = new QCheckBox(QStringLiteral("Low Bandwidth Mode"), page);
	low->setToolTip(QStringLiteral("Receive a smaller picture. For Wi-Fi or slow networks"));
	auto *audio = new QCheckBox(QStringLiteral("Audio Only"), page);
	row->addWidget(low);
	row->addSpacing(16);
	row->addWidget(audio);
	row->addStretch(1);
	l->addLayout(row);

	// 이 화면을 볼 때만 네트워크를 찾는다
	struct State {
		std::unique_ptr<core::ndi::Browser> browser;
		std::map<std::string, core::ndi::Browser::Picture> sources;
		uint64_t version = 0;
		bool failed = false;
	};
	auto state = std::make_shared<State>();
	auto *timer = new QTimer(page);
	timer->setInterval(300);
	connect(timer, &QTimer::timeout, page, [state, page, list, note]() {
		if (!page->isVisible() || state->failed)
			return;
		if (!state->browser) {
			std::string error;
			if (!core::ndi::loadRuntime(error)) {
				state->failed = true;
				note->setText(QStringLiteral("%1<br>Install the free NDI runtime from <a href=\"https://ndi.video\">ndi.video</a>, "
							     "then start the program again.")
						      .arg(QString::fromStdString(error).toHtmlEscaped()));
				return;
			}
			state->browser = std::make_unique<core::ndi::Browser>();
			note->setText(QStringLiteral("Searching for NDI® sources on the network...  "
						     "<a href=\"https://ndi.video\">ndi.video</a>"));
		}
		if (!state->browser->take(state->sources, state->version))
			return;
		const QListWidgetItem *current = list->currentItem();
		const QString chosen = current ? current->data(Qt::UserRole).toString() : QString();
		const QSignalBlocker block(list);
		list->clear();
		for (const auto &[name, pic] : state->sources) {
			const QString full = QString::fromStdString(name); // "컴퓨터 (화면)"
			const int open = int(full.indexOf(QLatin1String(" (")));
			const QString title = open > 0 && full.endsWith(QLatin1Char(')')) ? full.mid(open + 2, full.size() - open - 3) : full;
			QPixmap pm(176, 99);
			pm.fill(Qt::black);
			if (pic.width > 0) {
				const QImage img(pic.bgrx.data(), pic.width, pic.height, pic.width * 4, QImage::Format_RGB32);
				const QImage small = img.scaled(pm.size(), Qt::KeepAspectRatio, Qt::SmoothTransformation);
				QPainter(&pm).drawImage((pm.width() - small.width()) / 2, (pm.height() - small.height()) / 2, small);
			}
			QIcon icon;
			icon.addPixmap(pm, QIcon::Normal);
			icon.addPixmap(pm, QIcon::Selected);
			auto *item = new QListWidgetItem(icon, open > 0 ? title + QLatin1Char('\n') + full.left(open) : full, list);
			item->setData(Qt::UserRole, full);
			item->setData(Qt::UserRole + 1, title);
			item->setToolTip(full);
			if (full == chosen)
				list->setCurrentItem(item);
		}
		note->setText(state->sources.empty()
				      ? QStringLiteral("Searching for NDI® sources on the network...  <a href=\"https://ndi.video\">ndi.video</a>")
				      : QStringLiteral("Select an NDI® source on the network.  <a href=\"https://ndi.video\">ndi.video</a>"));
	});
	timer->start();
	return [list, low, audio](Request &r) -> QString {
		const QListWidgetItem *item = list->currentItem();
		if (!item)
			return QStringLiteral("Please select an NDI source.");
		r.kind = Kind::Ndi;
		OBSDataAutoRelease s = core::Input::defaultSettings(r.kind);
		obs_data_set_string(s, core::ndi::kSourceName, item->data(Qt::UserRole).toString().toUtf8().constData());
		obs_data_set_bool(s, core::ndi::kLowBandwidth, low->isChecked());
		obs_data_set_bool(s, core::ndi::kAudioOnly, audio->isChecked());
		r.settings = s.Get();
		r.name = item->data(Qt::UserRole + 1).toString();
		return {};
	};
}

void AddInputDialog::addScreenPage()
{
	// vMix처럼 위에서 Network(NDI) · Local Desktop Capture를 고른다 (D-098)
	auto *both = new QWidget(pages_);
	auto *outer = pageLayout(both);
	auto *where = new QButtonGroup(both);
	auto *top = new QHBoxLayout();
	const QString places[] = {QStringLiteral("Network"), QStringLiteral("Local Desktop Capture")};
	for (int i = 0; i < 2; ++i) {
		auto *b = new QPushButton(places[i], both);
		b->setCheckable(true);
		b->setAutoDefault(false);
		b->setMinimumWidth(150);
		where->addButton(b, i);
		top->addWidget(b);
	}
	top->addStretch(1);
	outer->addLayout(top);
	auto *stack = new QStackedWidget(both);
	outer->addWidget(stack, 1);
	connect(where, &QButtonGroup::idClicked, stack, &QStackedWidget::setCurrentIndex);
	where->button(0)->setChecked(true);
	const Collect network = ndiPage(stack);

	auto *page = new QWidget(stack);
	auto *l = new QVBoxLayout(page);
	l->setContentsMargins(0, 0, 0, 0);
	l->setSpacing(8);
	stack->addWidget(page);
	l->addWidget(headerLabel(QStringLiteral("Select a display, window or application of this computer."), page));
	auto *row = new QHBoxLayout();
	auto *group = new QButtonGroup(page);
	auto *targets = new QListWidget(page);
	targets->setObjectName(QStringLiteral("InputSelectFiles"));
	// screen_capture "type": 0 디스플레이, 1 창, 2 앱 (Windows: monitor_capture · window_capture, Input.cpp)
	const QString types[] = {QStringLiteral("Display"), QStringLiteral("Window"), QStringLiteral("Application")};
#ifdef _WIN32
	const int typeCount = 2; // Windows에는 앱 단위 캡처가 없다 (창 캡처를 쓴다)
#else
	const int typeCount = 3;
#endif
	for (int i = 0; i < typeCount; ++i) {
		auto *b = new QPushButton(types[i], page);
		b->setCheckable(true);
		b->setAutoDefault(false);
		group->addButton(b, i);
		row->addWidget(b);
	}
	row->addStretch(1);
	auto *refresh = new QPushButton(QStringLiteral("Refresh"), page);
	refresh->setAutoDefault(false);
	row->addWidget(refresh);
	l->addLayout(row);
	l->addWidget(targets, 1);
	const auto fill = [group, targets]() {
		targets->clear();
		const int type = group->checkedId();
		for (const core::devices::Device &d : type == 0   ? core::devices::displays()
						      : type == 1 ? core::devices::windows()
								  : core::devices::applications()) {
			auto *item = new QListWidgetItem(QString::fromStdString(d.name), targets);
			item->setData(Qt::UserRole, QString::fromStdString(d.id));
		}
		targets->setCurrentRow(0);
	};
	group->button(0)->setChecked(true);
	fill();
	connect(group, &QButtonGroup::idClicked, page, fill);
	connect(refresh, &QPushButton::clicked, page, fill);
	connect(targets, &QListWidget::itemDoubleClicked, this, [this]() { accept(); });
	auto *cursor = new QCheckBox(QStringLiteral("Show Mouse Cursor"), page);
	cursor->setChecked(true);
	l->addWidget(cursor);
	addPage(QStringLiteral("monitor"), QStringLiteral("NDI / Desktop Capture"), both, [=](Request &r) -> QString {
		if (where->checkedId() == 0)
			return network(r);
		r.kind = Kind::Screen;
		OBSDataAutoRelease s = core::Input::defaultSettings(r.kind);
		const int type = group->checkedId();
		obs_data_set_int(s, "type", type);
		obs_data_set_bool(s, "show_cursor", cursor->isChecked());
		if (const QListWidgetItem *item = targets->currentItem()) {
			const QByteArray id = item->data(Qt::UserRole).toString().toUtf8();
#ifdef _WIN32
			if (type == 1) // window_capture "window": "제목:클래스:실행 파일" 문자열
				obs_data_set_string(s, "window", id.constData());
#else
			if (type == 1)
				obs_data_set_int(s, "window", id.toLongLong());
#endif
			else
				obs_data_set_string(s, type == 0 ? "display_uuid" : "application", id.constData());
			// 앱 캡처는 어느 디스플레이에서 잡을지도 필요하다
			if (type == 2 && !core::devices::displays().empty())
				obs_data_set_string(s, "display_uuid", core::devices::displays().front().id.c_str());
			r.name = item->text();
		}
		r.settings = s.Get();
		return {};
	});
}

namespace {

// 파일 목록 + Add · Remove · Clear · ▲ ▼ (List 입력과 그 설정 창이 함께 쓴다)
struct ListEditor {
	QListWidget *files;
	QCheckBox *shuffle;
};

ListEditor listEditor(QWidget *page, QVBoxLayout *l)
{
	auto *row = new QHBoxLayout();
	auto *files = new QListWidget(page);
	files->setObjectName(QStringLiteral("InputSelectFiles"));
	files->setSelectionMode(QAbstractItemView::ExtendedSelection);
	files->setDragDropMode(QAbstractItemView::InternalMove);
	files->setTextElideMode(Qt::ElideMiddle);
	row->addWidget(files, 1);
	auto *side = new QVBoxLayout();
	const auto make = [page, side](const QString &text) {
		auto *b = new QPushButton(text, page);
		b->setAutoDefault(false);
		side->addWidget(b);
		return b;
	};
	auto *add = make(QStringLiteral("Add..."));
	auto *remove = make(QStringLiteral("Remove"));
	auto *up = make(QStringLiteral("▲"));
	auto *down = make(QStringLiteral("▼"));
	side->addStretch(1);
	auto *clear = make(QStringLiteral("Clear"));
	row->addLayout(side);
	l->addLayout(row, 1);
	auto *shuffle = new QCheckBox(QStringLiteral("Shuffle"), page);
	shuffle->setToolTip(QStringLiteral("Put the files in a random order when OK is clicked"));
	l->addWidget(shuffle);

	QObject::connect(add, &QPushButton::clicked, page, [page, files]() {
		const QStringList list = QFileDialog::getOpenFileNames(
			page, QStringLiteral("List"), QStandardPaths::writableLocation(QStandardPaths::MoviesLocation),
			QStringLiteral("Video, Audio and PlayList (*.mp4 *.m4v *.mov *.mkv *.ts *.mts *.m2ts *.flv *.webm *.avi *.wmv *.mpg "
				       "*.mpeg *.mxf *.mp3 *.wav *.aac *.m4a *.flac *.ogg *.opus *.aif *.aiff *.m3u *.m3u8);;All Files (*)"));
		for (const QString &f : list) {
			if (!QFileInfo(f).suffix().startsWith(QLatin1String("m3u"), Qt::CaseInsensitive)) {
				files->addItem(f);
				continue;
			}
			// 재생 목록 파일: 줄마다 파일 하나 (#은 설명), 상대 경로는 목록 파일 기준
			QFile m3u(f);
			if (!m3u.open(QIODevice::ReadOnly | QIODevice::Text))
				continue;
			for (const QString &line : QString::fromUtf8(m3u.readAll()).split(QLatin1Char('\n')))
				if (!line.trimmed().isEmpty() && !line.startsWith(QLatin1Char('#')))
					files->addItem(QDir::cleanPath(QFileInfo(f).dir().absoluteFilePath(line.trimmed())));
		}
	});
	QObject::connect(remove, &QPushButton::clicked, page, [files]() { qDeleteAll(files->selectedItems()); });
	QObject::connect(clear, &QPushButton::clicked, files, &QListWidget::clear);
	const auto move = [files](int delta) {
		const int i = files->currentRow(), j = i + delta;
		if (i < 0 || j < 0 || j >= files->count())
			return;
		files->insertItem(j, files->takeItem(i));
		files->setCurrentRow(j);
	};
	QObject::connect(up, &QPushButton::clicked, page, [move]() { move(-1); });
	QObject::connect(down, &QPushButton::clicked, page, [move]() { move(1); });
	return {files, shuffle};
}

QStringList listOf(const ListEditor &e)
{
	QStringList out;
	for (int i = 0; i < e.files->count(); ++i)
		out << e.files->item(i)->text();
	if (e.shuffle->isChecked())
		std::shuffle(out.begin(), out.end(), *QRandomGenerator::global());
	return out;
}

} // namespace

bool AddInputDialog::editList(QStringList &files, bool &loop, QWidget *parent)
{
	QDialog dlg(parent);
	dlg.setWindowTitle(QStringLiteral("List"));
	dlg.setProperty("light", true);
	dlg.resize(680, 460);
	auto *l = pageLayout(&dlg);
	const ListEditor e = listEditor(&dlg, l);
	e.files->addItems(files);
	auto *again = new QCheckBox(QStringLiteral("Loop"), &dlg);
	again->setChecked(loop);
	l->addWidget(again);
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
	l->addWidget(buttons);
	connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
	if (dlg.exec() != QDialog::Accepted)
		return false;
	files = listOf(e);
	loop = again->isChecked();
	return true;
}

QStringList AddInputDialog::recentFiles(const QString &key)
{
	return QSettings().value(QStringLiteral("inputSelect/recent/") + key).toStringList();
}

void AddInputDialog::addListPage()
{
	auto *page = new QWidget(pages_);
	auto *l = pageLayout(page);
	l->addWidget(headerLabel(QStringLiteral("List supports Video, Audio and PlayList (M3U) files. They play one after another as a "
						"single input."),
				 page));
	const ListEditor e = listEditor(page, l);
	addPage(QStringLiteral("playlist"), QStringLiteral("List"), page, [e](Request &r) -> QString {
		const QStringList files = listOf(e);
		if (files.isEmpty())
			return QStringLiteral("Please add at least one file.");
		r.kind = Kind::List;
		OBSDataAutoRelease s = core::Input::defaultSettings(r.kind);
		OBSDataArrayAutoRelease list = obs_data_array_create();
		for (const QString &f : files) {
			OBSDataAutoRelease d = obs_data_create();
			obs_data_set_string(d, "file", f.toUtf8().constData());
			obs_data_array_push_back(list, d);
		}
		obs_data_set_array(s, "goyo_list", list);
		obs_data_set_string(s, "local_file", files.first().toUtf8().constData());
		r.settings = s.Get();
		r.name = QStringLiteral("List");
		return {};
	});
}

void AddInputDialog::addSequencePage()
{
	auto *page = new QWidget(pages_);
	auto *l = pageLayout(page);
	l->addWidget(headerLabel(QStringLiteral("Select the first image of a numbered sequence (for example Stinger_0001.png). PNG files with "
						"transparency can be used as a Stinger."),
				 page));
	auto *row = new QHBoxLayout();
	auto *path = new QLineEdit(page);
	auto *browse = new QPushButton(QStringLiteral("Browse"), page);
	browse->setAutoDefault(false);
	row->addWidget(path, 1);
	row->addWidget(browse);
	l->addLayout(row);
	auto *form = formLayout();
	auto *fps = new QSpinBox(page);
	fps->setRange(1, 120);
	fps->setValue(30);
	form->addRow(QStringLiteral("Frame Rate"), fps);
	l->addLayout(form);
	l->addStretch(1);
	connect(browse, &QPushButton::clicked, this, [this, path]() {
		const QString f = QFileDialog::getOpenFileName(this, QStringLiteral("Image Sequence"),
							       QStandardPaths::writableLocation(QStandardPaths::PicturesLocation),
							       QStringLiteral("Image (*.png *.jpg *.jpeg *.tga *.bmp *.tif *.tiff)"));
		if (!f.isEmpty())
			path->setText(f);
	});
	addPage(QStringLiteral("photos"), QStringLiteral("Image Sequence / Stinger"), page, [path, fps](Request &r) -> QString {
		const QFileInfo info(path->text().trimmed());
		static const QRegularExpression digits(QStringLiteral("^(.*?)(\\d+)$"));
		const auto m = digits.match(info.completeBaseName());
		if (!info.exists() || !m.hasMatch())
			return QStringLiteral("Please select an image whose file name ends with a number.");
		// FFmpeg의 그림 묶음 읽기: 이름%04d.png
		QString prefix = m.captured(1);
		prefix.replace(QLatin1Char('%'), QLatin1String("%%"));
		const QString pattern = QStringLiteral("%1/%2%%0%3d.%4")
						.arg(info.absolutePath(), prefix)
						.arg(m.captured(2).size())
						.arg(info.suffix());
		r.kind = Kind::Media;
		OBSDataAutoRelease s = core::Input::defaultSettings(r.kind);
		obs_data_set_string(s, "local_file", pattern.toUtf8().constData());
		obs_data_set_bool(s, "looping", false);
		obs_data_set_string(s, "ffmpeg_options",
				    QStringLiteral("framerate=%1 start_number=%2").arg(fps->value()).arg(m.captured(2).toInt()).toUtf8().constData());
		r.settings = s.Get();
		r.name = m.captured(1).isEmpty() ? info.dir().dirName() : m.captured(1);
		return {};
	});
}

void AddInputDialog::addStreamPage()
{
	auto *page = new QWidget(pages_);
	auto *l = pageLayout(page);
	auto *form = formLayout();
	auto *type = new QComboBox(page);
	// 이름은 vMix와 같다. 주소 보기 · FFmpeg 옵션
	const struct {
		const char *name, *url;
	} types[] = {{"SRT Caller", "srt://hostname:9000"},
		     {"SRT Listener", "srt://0.0.0.0:9000"},
		     {"SRT Rendezvous", "srt://hostname:9000"},
		     {"RTSP over UDP", "rtsp://"},
		     {"RTSP over TCP", "rtsp://"},
		     {"Transport Stream over UDP", "udp://@:5000"},
		     {"Transport Stream over TCP", "tcp://0.0.0.0:5000"},
		     {"Transport Stream over TCP Pull", "tcp://hostname:5000"},
		     {"RTMP / HTTP / HLS", "https://"}};
	enum { Caller, Listener, Rendezvous, RtspUdp, RtspTcp, TsUdp, TsTcp, TsPull, Other };
	for (const auto &t : types)
		type->addItem(QString::fromUtf8(t.name), QString::fromUtf8(t.url));
	auto *url = new QLineEdit(type->itemData(0).toString(), page);
	auto *buffer = new ValueRow(0, 5000, 300, 0, false, page);
	buffer->setToolTip(QStringLiteral("Milliseconds. A larger buffer is more reliable on poor networks"));
	auto *low = new QCheckBox(QStringLiteral("Low Latency Mode"), page);
	form->addRow(QStringLiteral("Stream Type"), type);
	form->addRow(QStringLiteral("URL"), url);
	form->addRow(QStringLiteral("Buffer"), buffer);
	form->addRow(QString(), low);
	l->addLayout(form);
	const QString recentKey = QStringLiteral("inputSelect/recent/stream");
	auto *recent = new QListWidget(page);
	recent->setObjectName(QStringLiteral("InputSelectFiles"));
	for (const QString &line : QSettings().value(recentKey).toStringList()) { // "종류|주소"
		auto *item = new QListWidgetItem(line.section(QLatin1Char('|'), 1), recent);
		item->setData(Qt::UserRole, line.section(QLatin1Char('|'), 0, 0).toInt());
	}
	l->addWidget(recent, 1);
	auto *bottom = new QHBoxLayout();
	bottom->addStretch(1);
	auto *clear = new QPushButton(QStringLiteral("Clear"), page);
	clear->setAutoDefault(false);
	bottom->addWidget(clear);
	l->addLayout(bottom);
	wireRecentClear(clear, recent, recentKey, [](QListWidgetItem *item) {
		return QStringLiteral("%1|%2").arg(item->data(Qt::UserRole).toInt()).arg(item->text());
	});
	connect(type,&QComboBox::currentIndexChanged, this, [type, url](int i) { url->setText(type->itemData(i).toString()); });
	connect(recent, &QListWidget::itemClicked, page, [type, url](QListWidgetItem *item) {
		type->setCurrentIndex(std::clamp(item->data(Qt::UserRole).toInt(), 0, type->count() - 1));
		url->setText(item->text());
	});
	connect(recent, &QListWidget::itemDoubleClicked, this, [this]() { accept(); });
	addPage(QStringLiteral("srt"), QStringLiteral("Stream / SRT"), page, [=](Request &r) -> QString {
		const QString u = url->text().trimmed();
		QUrl parsed(u);
		const int t = type->currentIndex();
		const bool multicast = u.startsWith(QLatin1String("udp://@"));
		if (parsed.scheme().isEmpty() || (parsed.host().isEmpty() && !multicast))
			return QStringLiteral("Please enter the URL of the stream.");
		QUrlQuery q(parsed);
		QString options;
		const int ms = int(buffer->value());
		if (t <= Rendezvous) {
			if (!q.hasQueryItem(QStringLiteral("mode")))
				q.addQueryItem(QStringLiteral("mode"), t == Listener     ? QStringLiteral("listener")
								       : t == Rendezvous ? QStringLiteral("rendezvous")
											 : QStringLiteral("caller"));
			if (!q.hasQueryItem(QStringLiteral("latency"))) // FFmpeg는 마이크로초
				q.addQueryItem(QStringLiteral("latency"), QString::number(qint64(ms) * 1000));
		} else if (t == TsTcp && !q.hasQueryItem(QStringLiteral("listen"))) {
			q.addQueryItem(QStringLiteral("listen"), QStringLiteral("1"));
		} else if (t == RtspUdp || t == RtspTcp) {
			options = QStringLiteral("rtsp_transport=%1 max_delay=%2")
					  .arg(t == RtspTcp ? QStringLiteral("tcp") : QStringLiteral("udp"))
					  .arg(qint64(ms) * 1000);
		}
		if (low->isChecked())
			options += QStringLiteral(" fflags=nobuffer flags=low_delay");
		parsed.setQuery(q);
		r.kind = Kind::Srt;
		OBSDataAutoRelease s = core::Input::defaultSettings(r.kind);
		obs_data_set_string(s, "input", (q.isEmpty() ? u : parsed.toString(QUrl::FullyEncoded)).toUtf8().constData());
		obs_data_set_string(s, "input_format", t <= Rendezvous || (t >= TsUdp && t <= TsPull) ? "mpegts" : "");
		obs_data_set_string(s, "ffmpeg_options", options.trimmed().toUtf8().constData());
		obs_data_set_int(s, "buffering_mb", low->isChecked() ? 0 : 2);
		r.settings = s.Get();
		r.name = t == Listener || t == TsTcp || multicast ? type->currentText() : parsed.host();
		// 비밀번호가 든 주소는 최근 목록(평문 설정 파일)에 남기지 않는다
		if (parsed.password().isEmpty() && !q.hasQueryItem(QStringLiteral("passphrase"))) {
			QStringList saved = QSettings().value(recentKey).toStringList();
			const QString line = QStringLiteral("%1|%2").arg(t).arg(u);
			saved.removeAll(line);
			saved.prepend(line);
			QSettings().setValue(recentKey, saved.mid(0, kMaxRecentFiles));
		}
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

// 자막: 고르고 글자를 바로 넣는다. My Titles = 직접 만든 자막 (D-075)
void AddInputDialog::addTitlePage()
{
	namespace titles = core::titles;
	struct Choice {
		OBSData settings;
		QString name;   // 입력 이름 (비어 있으면 글자에서 정한다)
		std::string id; // My Titles만
	};
	struct State {
		std::vector<Choice> choices;
		std::function<void(const std::string &)> fill; // 고를 My Titles의 id
	};
	auto state = std::make_shared<State>();
	auto *page = new QWidget(pages_);
	page->setProperty("light", true); // 글자 칸을 addPage()보다 먼저 만들므로 여기서도 정한다
	auto *l = pageLayout(page);
	l->addWidget(headerLabel(QStringLiteral("Select a title and enter the text, or create your own with New Title."), page));
	auto *grid = new QListWidget(page);
	grid->setObjectName(QStringLiteral("InputSelectFiles"));
	grid->setViewMode(QListView::IconMode);
	grid->setIconSize(QSize(176, 99));
	grid->setGridSize(QSize(192, 130));
	grid->setMovement(QListView::Static);
	grid->setResizeMode(QListView::Adjust);
	grid->setWordWrap(true);
	l->addWidget(grid, 1);

	auto *tools = new QHBoxLayout();
	const auto button = [&](const QString &text, const QString &tip) {
		auto *b = new QPushButton(text, page);
		b->setAutoDefault(false);
		b->setToolTip(tip);
		tools->addWidget(b);
		return b;
	};
	auto *create = button(QStringLiteral("New Title..."), QStringLiteral("Create your own title"));
	auto *edit = button(QStringLiteral("Edit..."), QStringLiteral("Change the design. Built-in titles are saved as a copy in My Titles"));
	auto *erase = button(QStringLiteral("Remove"), QStringLiteral("Delete this title from My Titles"));
	tools->addStretch(1);
	l->addLayout(tools);

	// ---- 아래: 글자 칸 | 미리보기 ----
	auto *bottom = new QHBoxLayout();
	auto *scroll = new QScrollArea(page);
	scroll->setWidgetResizable(true);
	scroll->setFixedHeight(144);
	bottom->addWidget(scroll, 1);
	auto *preview = new QLabel(page);
	preview->setFixedSize(256, 144);
	bottom->addWidget(preview);
	l->addLayout(bottom);

	const auto icon = [](const titles::Design &d) {
		const QPixmap pm = titlePixmap(d, QSize(352, 198));
		QIcon i;
		i.addPixmap(pm, QIcon::Normal);
		i.addPixmap(pm, QIcon::Selected);
		return i;
	};
	const auto show = [preview](obs_data_t *s) {
		QPixmap pm = titlePixmap(titles::designOf(s), QSize(512, 288));
		pm.setDevicePixelRatio(2);
		preview->setPixmap(pm);
	};
	// state는 맨 아래의 collect 함수가 창이 닫힐 때까지 가지고 있다 (fill 안에서 다시 잡으면 서로 물려 지워지지 않는다)
	const auto select = [=, raw = state.get()](int row) {
		const bool have = row >= 0 && row < int(raw->choices.size());
		edit->setEnabled(have);
		erase->setEnabled(have && !raw->choices[size_t(row)].id.empty());
		auto *body = new QWidget(scroll);
		body->setObjectName(QStringLiteral("VScrollBody"));
		auto *form = formLayout();
		form->setContentsMargins(0, 0, 8, 0);
		auto *v = new QVBoxLayout(body);
		v->setContentsMargins(0, 0, 0, 0);
		v->addLayout(form);
		v->addStretch(1);
		if (have) {
			const OBSData s = raw->choices[size_t(row)].settings;
			const bool custom = titles::isCustom(s);
			for (const titles::Field &f : titles::fieldsOf(s)) {
				QWidget *w = titleFieldEdit(
					custom, QString::fromStdString(titles::fieldText(s, f.key)),
					[s, show, key = f.key](const QString &t) {
						titles::setFieldText(s, key, t.toStdString());
						show(s);
					},
					body);
				if (auto *line = qobject_cast<QLineEdit *>(w))
					line->selectAll();
				else if (auto *area = qobject_cast<QPlainTextEdit *>(w))
					area->selectAll(); // 치면 예시 글자가 바로 바뀐다
				form->addRow(QString::fromStdString(f.label), w);
			}
			show(s);
		}
		scroll->setWidget(body); // 앞의 칸은 여기서 지워진다
	};
	state->fill = [=, raw = state.get()](const std::string &want) {
		const QSignalBlocker block(grid);
		grid->clear();
		raw->choices.clear();
		int row = 0;
		const auto add = [&](obs_data_t *s, const QString &label, const QString &tip, const QString &name, const std::string &id) {
			auto *item = new QListWidgetItem(icon(titles::designOf(s)), label, grid);
			item->setToolTip(tip);
			if (!want.empty() && id == want)
				row = int(raw->choices.size());
			raw->choices.push_back({s, name, id});
		};
		const auto addPreset = [&](const titles::Preset &p) {
			OBSDataAutoRelease s = titles::designSettings(p.design);
			add(s, QString::fromStdString(p.design.name), QString::fromStdString(p.description), {}, {});
		};
		const std::vector<titles::Preset> presets = titles::presets();
		addPreset(presets.front()); // Text only
		for (const titles::TemplateInfo &t : titles::templates()) {
			OBSDataAutoRelease s = titles::defaultSettings(t.id);
			add(s, QString::fromStdString(t.name), QString::fromStdString(t.description), {}, {});
		}
		for (size_t i = 1; i < presets.size(); ++i)
			addPreset(presets[i]);
		for (const titles::UserTitle &t : titles::userTitles()) {
			OBSDataAutoRelease s = titles::designSettings(t.design);
			const QString name = QString::fromStdString(t.design.name);
			add(s, name, QStringLiteral("My Titles"), name, t.id);
		}
		grid->setCurrentRow(row);
		grid->scrollToItem(grid->item(row));
		select(row);
	};
	connect(grid, &QListWidget::currentRowChanged, page, select);
	connect(grid, &QListWidget::itemDoubleClicked, this, [this]() { accept(); });

	const auto design = [this, state](const titles::Design &from, const std::string &id) {
		TitleDesigner dlg(from, TitleDesigner::Mode::Library, this);
		if (dlg.exec() != QDialog::Accepted)
			return;
		const std::string saved = titles::saveUserTitle(id, dlg.design());
		if (saved.empty())
			QMessageBox::warning(this, windowTitle(), QStringLiteral("Unable to save the title."));
		else
			state->fill(saved);
	};
	connect(create, &QPushButton::clicked, page, [design]() {
		titles::Design d = titles::plainText("Text");
		d.name = "My Title";
		design(d, {});
	});
	connect(edit, &QPushButton::clicked, page, [state, grid, design]() {
		const int row = grid->currentRow();
		if (row < 0)
			return;
		const Choice c = state->choices[size_t(row)];
		titles::Design d = titles::designOf(c.settings);
		if (c.id.empty())
			d.name += " Copy";
		design(d, c.id);
	});
	connect(erase, &QPushButton::clicked, page, [this, state, grid]() {
		const int row = grid->currentRow();
		if (row < 0 || state->choices[size_t(row)].id.empty())
			return;
		const Choice c = state->choices[size_t(row)];
		if (QMessageBox::question(this, windowTitle(),
					  QStringLiteral("Remove %1 from My Titles?\nTitles already added as inputs are not changed.").arg(c.name)) !=
		    QMessageBox::Yes)
			return;
		if (!titles::removeUserTitle(c.id))
			QMessageBox::warning(this, windowTitle(), QStringLiteral("Unable to remove the title."));
		state->fill({});
	});
	state->fill({});
	addPage(QStringLiteral("text"), QStringLiteral("Title"), page, [grid, state](Request &r) -> QString {
		const int row = grid->currentRow();
		if (row < 0)
			return QStringLiteral("Please select a title.");
		const Choice &c = state->choices[size_t(row)];
		r.kind = Kind::Template;
		r.settings = c.settings;
		r.ready = true;
		r.name = c.name;
		if (row == 0) { // Text only: 첫 줄을 입력 이름으로
			const std::vector<titles::Field> fields = titles::fieldsOf(c.settings);
			const QString text = fields.empty() ? QString() : QString::fromStdString(titles::fieldText(c.settings, fields[0].key)).trimmed();
			if (text.isEmpty())
				return QStringLiteral("Please enter the text.");
			r.name = text.section(QLatin1Char('\n'), 0, 0).left(24);
		}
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
	auto *css = new QPlainTextEdit(QString::fromUtf8(obs_data_get_string(defaults, "css")), page);
	css->setFixedHeight(72);
	form->addRow(QStringLiteral("CSS"), css);
	l->addLayout(form);
	const QString recentKey = QStringLiteral("inputSelect/recent/browser");
	auto *recent = new QListWidget(page);
	recent->setObjectName(QStringLiteral("InputSelectFiles"));
	recent->addItems(QSettings().value(recentKey).toStringList());
	l->addWidget(recent, 1);
	auto *bottom = new QHBoxLayout();
	bottom->addStretch(1);
	auto *clear = new QPushButton(QStringLiteral("Clear"), page);
	clear->setAutoDefault(false);
	bottom->addWidget(clear);
	l->addLayout(bottom);
	wireRecentClear(clear, recent, recentKey, [](QListWidgetItem *item) { return item->text(); });
	connect(recent, &QListWidget::itemClicked, page, [url](QListWidgetItem *item) { url->setText(item->text()); });
	connect(recent, &QListWidget::itemDoubleClicked, this, [this]() { accept(); });
	addPage(QStringLiteral("globe"), QStringLiteral("Web Browser"), page, [url, width, height, css, recentKey](Request &r) -> QString {
		const QUrl u = QUrl::fromUserInput(url->text().trimmed());
		if (!u.isValid() || u.isEmpty())
			return QStringLiteral("Please enter the URL of the web page.");
		r.kind = Kind::Browser;
		OBSDataAutoRelease s = core::Input::defaultSettings(r.kind);
		obs_data_set_string(s, "url", u.toString(QUrl::FullyEncoded).toUtf8().constData());
		obs_data_set_int(s, "width", width->value());
		obs_data_set_int(s, "height", height->value());
		obs_data_set_string(s, "css", css->toPlainText().toUtf8().constData());
		if (u.userInfo().isEmpty()) {
			QStringList saved = QSettings().value(recentKey).toStringList();
			saved.removeAll(url->text().trimmed());
			saved.prepend(url->text().trimmed());
			QSettings().setValue(recentKey, saved.mid(0, kMaxRecentFiles));
		}
		r.settings = s.Get();
		r.name = u.host();
		return {};
	});
}

// 유튜브 채팅 오버레이 (D-106): 웹 브라우저 입력 + 앱이 만든 오버레이 페이지. 채팅은 앱이 YouTube Data API로 받는다
void AddInputDialog::addChatPage()
{
	auto *page = new QWidget(pages_);
	// 채팅 페이지는 어두운 바탕 (흰 바탕에 흐린 글자가 잘 안 보였다). addPage의 밝은 규칙은 아래에서 끈다
	page->setObjectName(QStringLiteral("ChatPage"));
	page->setAttribute(Qt::WA_StyledBackground);
	page->setStyleSheet(QStringLiteral("QWidget#ChatPage{background:#161b21;} QLabel,QCheckBox{color:#e6e6e6;}"));
	auto *l = pageLayout(page);
	auto *form = formLayout();
	// 주소 칸은 알맞은 길이 + 붙여넣기 단추 (긴 안내 글은 아래 설명으로)
	auto *video = new QLineEdit(page);
	video->setPlaceholderText(QStringLiteral("youtube.com/live/…  or  youtube.com/watch?v=…"));
	video->setClearButtonEnabled(true);
	video->setMaximumWidth(460);
	auto *paste = new QPushButton(QStringLiteral("Paste"), page);
	paste->setAutoDefault(false);
	paste->setToolTip(QStringLiteral("Paste the live stream URL from the clipboard"));
	connect(paste, &QPushButton::clicked, video, [video]() {
		video->setText(QGuiApplication::clipboard()->text().trimmed());
		video->setFocus();
	});
	auto *urlRow = new QHBoxLayout();
	urlRow->setSpacing(6);
	urlRow->addWidget(video, 1);
	urlRow->addWidget(paste);
	urlRow->addStretch(0);
	form->addRow(QStringLiteral("Live URL"), urlRow);
	auto *style = new ChatDesignPicker(page); // PRISM처럼 견본을 보고 고른다
	form->addRow(QStringLiteral("Design"), style);
	auto spin = [page](int lo, int hi, int v, const QString &suffix) {
		auto *s = new QSpinBox(page);
		s->setRange(lo, hi);
		s->setValue(v);
		s->setSuffix(suffix);
		s->setFixedWidth(96);
		return s;
	};
	auto *size = spin(12, 96, 28, QStringLiteral(" px"));
	auto *max = spin(1, 30, 8, QString());
	auto *hold = spin(0, 600, 0, QStringLiteral(" s"));
	hold->setSpecialValueText(QStringLiteral("Always"));
	// 작은 값들은 한 줄에 (페이지가 덜 길어진다)
	const auto labelled = [page](const QString &text, QWidget *w) {
		auto *box = new QHBoxLayout();
		box->setSpacing(6);
		box->addWidget(new QLabel(text, page));
		box->addWidget(w);
		return box;
	};
	auto *numbers = new QHBoxLayout();
	numbers->setSpacing(18);
	numbers->addLayout(labelled(QStringLiteral("Size"), size));
	numbers->addLayout(labelled(QStringLiteral("Max Messages"), max));
	numbers->addLayout(labelled(QStringLiteral("Show For"), hold));
	numbers->addStretch(1);
	form->addRow(QStringLiteral("Text"), numbers);
	auto *align = new QComboBox(page);
	align->addItem(QStringLiteral("Left"), QStringLiteral("left"));
	align->addItem(QStringLiteral("Right"), QStringLiteral("right"));
	align->setFixedWidth(96);
	auto *avatar = new QCheckBox(QStringLiteral("Show profile pictures"), page);
	avatar->setChecked(true);
	auto *alignRow = new QHBoxLayout();
	alignRow->setSpacing(18);
	alignRow->addWidget(align);
	alignRow->addWidget(avatar);
	alignRow->addStretch(1);
	form->addRow(QStringLiteral("Align"), alignRow);
	// 채팅 상자 위치 · 크기: 화면 모양 위에서 끌어 옮기고 가장자리로 크기 (나중에 입력 설정 General에서도)
	auto *boxEditor = new ChatBoxEditor(page);
	boxEditor->setFixedSize(384, 216); // 16:9 화면 모양 그대로 (늘어나면 위에 빈 칸이 생겼다)
	form->addRow(QStringLiteral("Position"), boxEditor);
	// 기본은 키 없는 방식 (유튜브 공식 채팅 창 + 템플릿). API 키는 고급 선택일 때만
	auto *useApi = new QCheckBox(QStringLiteral("Advanced: read chat with my own YouTube Data API key"), page);
	form->addRow(QString(), useApi);
	// API 키는 자격 증명 관리자 · 키체인에만 저장 (CLAUDE.md: 비밀값 평문 저장 금지)
	auto *key = new QLineEdit(page);
	key->setEchoMode(QLineEdit::Password);
	key->setPlaceholderText(core::secret::exists(core::chat_overlay::kApiKeySecret)
					? QStringLiteral("Saved (type a new key to replace it)")
					: QStringLiteral("YouTube Data API v3 key"));
	form->addRow(QStringLiteral("API Key"), key);
	l->addLayout(form);
	auto *info = new QLabel(QStringLiteral(
		"Just paste the live stream URL: no key or sign-in needed. GOYO reads the public live chat and shows it in the "
		"chosen design (Original shows YouTube's own chat window). Leave the URL empty to preview the design with sample messages."), page);
	info->setWordWrap(true);
	l->addWidget(info);
	auto *help = new QLabel(QStringLiteral(
		"Create a key once: Google Cloud Console › APIs & Services › enable <b>YouTube Data API v3</b> › "
		"Credentials › Create credentials › API key. The key is kept in the system credential store, not in the project file."), page);
	help->setWordWrap(true);
	help->setTextFormat(Qt::RichText);
	l->addWidget(help);
	l->addStretch(1);
	const auto showKey = [form, key, help](bool on) {
		form->setRowVisible(key, on);
		help->setVisible(on);
	};
	showKey(false);
	connect(useApi, &QCheckBox::toggled, page, showKey);
	// 디자인 견본 · 위치 편집기로 길어진 페이지: 창이 화면보다 커지지 않게 스크롤 (OK 단추가 화면 밖으로 나가던 문제)
	auto *scroll = new QScrollArea(pages_);
	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	// 스크롤 영역 바탕이 흰색이라 글자가 안 보이던 문제: 창 바탕 그대로
	scroll->setStyleSheet(QStringLiteral("QScrollArea{background:transparent;}"));
	scroll->viewport()->setAutoFillBackground(false);
	page->setAutoFillBackground(false);
	scroll->setWidget(page);
	// 채팅 페이지는 내용이 많아 창을 키운다 (화면보다 크지 않게)
	connect(pages_, &QStackedWidget::currentChanged, this, [this, scroll](int) {
		if (pages_->currentWidget() != scroll)
			return;
		const QRect avail = screen() ? screen()->availableGeometry() : QRect(0, 0, 1280, 800);
		const QSize want(std::min(1060, avail.width() - 40), std::min(860, avail.height() - 40));
		if (width() < want.width() || height() < want.height()) {
			resize(std::max(width(), want.width()), std::max(height(), want.height()));
			move(avail.center() - rect().center());
		}
	});
	addPage(QStringLiteral("chat"), QStringLiteral("YouTube Chat"), scroll,
		[video, style, size, max, hold, align, avatar, useApi, key, boxEditor](Request &r) -> QString {
			const std::string id = core::chat_overlay::videoIdFrom(video->text().toStdString());
			if (!video->text().trimmed().isEmpty() && id.empty())
				return QStringLiteral("Please enter the URL of the live stream (youtube.com/live/… or youtube.com/watch?v=…).");
			const bool api = useApi->isChecked();
			if (api && !key->text().trimmed().isEmpty()) {
				std::string error;
				if (!core::secret::store(core::chat_overlay::kApiKeySecret, key->text().trimmed().toStdString(), error))
					return QStringLiteral("Could not save the API key: %1").arg(QString::fromStdString(error));
				key->clear();
			}
			if (api && !id.empty() && !core::secret::exists(core::chat_overlay::kApiKeySecret))
				return QStringLiteral("Please enter the YouTube Data API key.");
			QUrlQuery q;
			if (!id.empty())
				q.addQueryItem(QStringLiteral("v"), QString::fromStdString(id));
			// 기본은 키 · 로그인 없이 공개 채팅을 앱이 읽어 넣는다 (D-108)
			q.addQueryItem(QStringLiteral("src"), api ? QStringLiteral("api") : QStringLiteral("public"));
			q.addQueryItem(QStringLiteral("style"), style->current());
			q.addQueryItem(QStringLiteral("size"), QString::number(size->value()));
			q.addQueryItem(QStringLiteral("max"), QString::number(max->value()));
			q.addQueryItem(QStringLiteral("hold"), QString::number(hold->value()));
			q.addQueryItem(QStringLiteral("align"), align->currentData().toString());
			q.addQueryItem(QStringLiteral("avatar"), avatar->isChecked() ? QStringLiteral("1") : QStringLiteral("0"));
			const QRectF b = boxEditor->box();
			q.addQueryItem(QStringLiteral("x"), QString::number(b.x()));
			q.addQueryItem(QStringLiteral("y"), QString::number(b.y()));
			q.addQueryItem(QStringLiteral("w"), QString::number(b.width()));
			q.addQueryItem(QStringLiteral("h"), QString::number(b.height()));
			const QString url = QString::fromLatin1(core::chat_overlay::kScheme) + QLatin1Char('?') + q.toString(QUrl::FullyEncoded);
			r.kind = Kind::Browser;
			OBSDataAutoRelease s = core::Input::defaultSettings(r.kind);
			obs_data_set_string(s, "url", url.toUtf8().constData());
			r.settings = s.Get();
			r.name = id.empty() ? QStringLiteral("Chat Preview") : QStringLiteral("YouTube Chat");
			return {};
		});
	scroll->setProperty("light", false); // 어두운 바탕 (흰 바탕이 잘 안 보였다)
	scroll->setStyleSheet(QStringLiteral("QScrollArea{background:#161b21;}"));
}

} // namespace goyo::ui
