// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/MainWindow.h"

#include "core/Studio.h"
#include "ui/AudioMixerPanel.h"
#include "ui/BottomToolbar.h"
#include "ui/InputPanel.h"
#include "ui/MonitorPanel.h"
#include "ui/PropertiesDialog.h"
#include "ui/TopBar.h"
#include "ui/TransitionPanel.h"

#include <QAction>
#include <QCloseEvent>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>

namespace goyo::ui {

namespace {

using Kind = core::Input::Kind;

constexpr int kMaxRecent = 8;
const char *const kRecentKey = "recentProjects";

QString projectFilter()
{
	return QStringLiteral("GOYO 프로젝트 (*.%1)").arg(QLatin1String(core::Studio::kProjectExtension));
}

const QStringList kImageSuffixes = {QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"),
				    QStringLiteral("gif"), QStringLiteral("bmp"), QStringLiteral("webp"),
				    QStringLiteral("tga"), QStringLiteral("psd"), QStringLiteral("tif"),
				    QStringLiteral("tiff"), QStringLiteral("heic")};
const QStringList kMediaSuffixes = {QStringLiteral("mp4"),  QStringLiteral("m4v"),  QStringLiteral("mov"),
				    QStringLiteral("mkv"),  QStringLiteral("ts"),   QStringLiteral("mts"),
				    QStringLiteral("m2ts"), QStringLiteral("flv"),  QStringLiteral("webm"),
				    QStringLiteral("avi"),  QStringLiteral("wmv"),  QStringLiteral("mpg"),
				    QStringLiteral("mpeg"), QStringLiteral("mxf"),  QStringLiteral("gif"),
				    QStringLiteral("mp3"),  QStringLiteral("aac"),  QStringLiteral("m4a"),
				    QStringLiteral("wav"),  QStringLiteral("flac"), QStringLiteral("ogg"),
				    QStringLiteral("opus"), QStringLiteral("aif"),  QStringLiteral("aiff")};

QString suffixFilter(const QStringList &suffixes)
{
	QStringList patterns;
	for (const QString &s : suffixes)
		patterns << QStringLiteral("*.") + s;
	return patterns.join(QLatin1Char(' '));
}

QString defaultName(Kind kind)
{
	switch (kind) {
	case Kind::Camera:
		return QStringLiteral("카메라");
	case Kind::Screen:
		return QStringLiteral("화면 캡처");
	case Kind::Media:
		return QStringLiteral("미디어");
	case Kind::Image:
		return QStringLiteral("이미지");
	case Kind::Title:
		return QStringLiteral("타이틀");
	case Kind::Srt:
		return QStringLiteral("SRT 수신");
	case Kind::Color:
		return QStringLiteral("단색");
	case Kind::Audio:
		return QStringLiteral("마이크");
	}
	return QStringLiteral("입력");
}

} // namespace

MainWindow::MainWindow(const Options &options, QWidget *parent) : QMainWindow(parent)
{
	resize(1672, 941); // design.png 기준 크기
	setMinimumSize(1280, 720);

	// libobs 시그널(다른 스레드)을 이 창의 이벤트 루프로 넘기는 함수
	core::MainThreadPoster post = [this](std::function<void()> fn) {
		QMetaObject::invokeMethod(this, std::move(fn), Qt::QueuedConnection);
	};
	studio_ = std::make_unique<core::Studio>(post);

	// ---- 화면 구성 ----
	auto *central = new QWidget(this);
	central->setObjectName(QStringLiteral("Central"));
	auto *root = new QVBoxLayout(central);
	root->setContentsMargins(0, 0, 0, 0);
	root->setSpacing(0);

	topBar_ = new TopBar(central);
	root->addWidget(topBar_);

	auto *content = new QWidget(central);
	auto *cl = new QVBoxLayout(content);
	cl->setContentsMargins(10, 8, 10, 6);
	cl->setSpacing(10);

	// 상단 모니터 영역: PREVIEW | 전환 패널 | PROGRAM
	auto *monitors = new QHBoxLayout();
	monitors->setSpacing(14);
	preview_ = new MonitorPanel(*studio_, MonitorPanel::Kind::Preview, content);
	program_ = new MonitorPanel(*studio_, MonitorPanel::Kind::Program, content);
	transitions_ = new TransitionPanel(*studio_, content);
	transitions_->setFixedWidth(150);
	monitors->addWidget(preview_, 1);
	monitors->addWidget(transitions_);
	monitors->addWidget(program_, 1);
	cl->addLayout(monitors, 37);

	// 아래 영역: 입력 | 오른쪽 패널(이후 단계)
	auto *lower = new QHBoxLayout();
	lower->setSpacing(10);
	inputs_ = new InputPanel(*studio_, content);
	lower->addWidget(inputs_, 1);
	mixer_ = new AudioMixerPanel(*studio_, content);
	mixer_->setFixedWidth(512);
	lower->addWidget(mixer_);
	cl->addLayout(lower, 42);

	auto *toolbar = new BottomToolbar(content);
	toolbar->setFixedHeight(40);
	cl->addWidget(toolbar);

	root->addWidget(content, 1);

	auto *status = buildPlaceholder(QStringLiteral("상태바: 해상도 · 렌더 시간 · CPU · GPU · 드롭 · 녹화 여유  (6단계)"));
	status->setFixedHeight(28);
	root->addWidget(status);

	setCentralWidget(central);

	// ---- core → UI 알림 (모두 메인 스레드에서 호출됨) ----
	studio_->switcher().onChanged = [this]() { onSwitcherChanged(); };
	studio_->overlays().onChanged = [this]() { inputs_->refreshStates(); };
	studio_->onInputRemoving = [this](core::Input *in) {
		inputs_->dropInput(in);
		mixer_->dropInput(in);
	};
	studio_->onAudioChanged = [this]() {
		mixer_->refresh();
		inputs_->refreshStates();
		preview_->refreshAudio();
		program_->refreshAudio();
		if (!loading_)
			setModified(true);
	};
	studio_->onInputsChanged = [this]() {
		inputs_->syncInputs();
		mixer_->syncInputs();
		preview_->refreshTitle();
		program_->refreshTitle();
		transitions_->refresh();
		if (!loading_)
			setModified(true);
	};

	// ---- 동작 연결 ----
	connect(toolbar, &BottomToolbar::addInputRequested, this, &MainWindow::addInput);
	connect(inputs_, &InputPanel::settingsRequested, this, &MainWindow::editInput);
	connect(inputs_, &InputPanel::addRequested, this, &MainWindow::showAddMenu);
	connect(inputs_, &InputPanel::filesDropped, this, [this](const QStringList &paths) { addFiles(paths); });
	// 입력 타일·파일을 모니터에 끌어다 놓기: PREVIEW = 프리뷰로, PROGRAM = 바로 CUT
	connect(preview_, &MonitorPanel::inputDropped, this, [this](int number) {
		if (core::Input *in = studio_->inputByNumber(number))
			studio_->switcher().setPreview(in);
	});
	connect(program_, &MonitorPanel::inputDropped, this, [this](int number) {
		if (core::Input *in = studio_->inputByNumber(number))
			studio_->switcher().sendToProgram(in, core::Switcher::Effect::Cut);
	});
	connect(preview_, &MonitorPanel::filesDropped, this, [this](const QStringList &paths) {
		const auto added = addFiles(paths);
		if (!added.empty())
			studio_->switcher().setPreview(added.back());
	});
	connect(program_, &MonitorPanel::filesDropped, this, [this](const QStringList &paths) {
		const auto added = addFiles(paths);
		if (!added.empty())
			studio_->switcher().sendToProgram(added.front(), core::Switcher::Effect::Cut);
	});
	connect(inputs_, &InputPanel::removeRequested, this, &MainWindow::removeInput);
	connect(inputs_, &InputPanel::renameRequested, this, &MainWindow::renameInput);
	connect(topBar_, &TopBar::newRequested, this, &MainWindow::newProject);
	connect(topBar_, &TopBar::openRequested, this, &MainWindow::openProject);
	connect(topBar_, &TopBar::saveRequested, this, &MainWindow::saveProject);
	connect(topBar_, &TopBar::saveAsRequested, this, &MainWindow::saveProjectAs);
	connect(topBar_, &TopBar::recentRequested, this, [this](const QString &path) {
		if (maybeSave())
			openProjectFile(path);
	});

	// ---- 메뉴 막대 (macOS는 화면 맨 위 시스템 메뉴 막대에 표시됨) ----
	QMenu *fileMenu = menuBar()->addMenu(QStringLiteral("파일"));
	fileMenu->addAction(QStringLiteral("새로 만들기"), QKeySequence::New, this, &MainWindow::newProject);
	fileMenu->addAction(QStringLiteral("열기…"), QKeySequence::Open, this, &MainWindow::openProject);
	fileMenu->addSeparator();
	fileMenu->addAction(QStringLiteral("저장"), QKeySequence::Save, this, [this]() { saveProject(); });
	fileMenu->addAction(QStringLiteral("다른 이름으로 저장…"), QKeySequence::SaveAs, this,
			    [this]() { saveProjectAs(); });
	QMenu *inputMenu = menuBar()->addMenu(QStringLiteral("입력"));
	QMenu *addMenu = inputMenu->addMenu(QStringLiteral("입력 추가"));
	BottomToolbar::fillAddInputMenu(addMenu, this, [this](int kind) { addInput(kind); });
	// 입력 창 색 탭을 오른쪽 클릭한 것과 같음
	inputMenu->addAction(QStringLiteral("입력 분류 이름…"), this, [this]() { inputs_->editCategories(0); });
	// 오디오: 헤드폰(모니터) 장치 (믹서의 헤드폰 버튼과 같음)
	QMenu *audioMenu = menuBar()->addMenu(QStringLiteral("오디오"));
	QMenu *hpMenu = audioMenu->addMenu(QStringLiteral("헤드폰 장치"));
	connect(hpMenu, &QMenu::aboutToShow, this, [this, hpMenu]() { mixer_->fillHeadphonesMenu(hpMenu); });
	mixer_->fillHeadphonesMenu(hpMenu); // 메뉴 막대는 열기 전에도 항목이 있어야 한다
#ifndef Q_OS_MACOS
	menuBar()->hide(); // 다른 OS는 design.png처럼 상단 바의 파일 버튼과 단축키만 사용
#endif

	// 미터·타임코드 갱신 (메인 스레드에서 core가 모은 값을 읽기만 함)
	meterTimer_ = new QTimer(this);
	meterTimer_->setInterval(33);
	connect(meterTimer_, &QTimer::timeout, this, [this]() {
		preview_->tick();
		program_->tick();
		inputs_->tick();
		mixer_->tick();
	});
	meterTimer_->start();

	QSettings settings;
	topBar_->setRecentProjects(settings.value(QLatin1String(kRecentKey)).toStringList());

	// ---- 시작 상태 ----
	mixer_->restoreHeadphones();
	if (!options.projectPath.isEmpty())
		openProjectFile(options.projectPath);
	onSwitcherChanged();
	setModified(false);
}

MainWindow::~MainWindow()
{
	// 화면 위젯(obs_display, 볼륨미터)을 먼저 없애고, 그다음 입력·전환(libobs 소스)을 해제한다
	meterTimer_->stop();
	studio_->switcher().onChanged = nullptr;
	studio_->overlays().onChanged = nullptr;
	studio_->onInputRemoving = nullptr;
	studio_->onInputsChanged = nullptr;
	studio_->onAudioChanged = nullptr;
	delete takeCentralWidget();
	studio_.reset();
}

void MainWindow::closeEvent(QCloseEvent *event)
{
	if (maybeSave())
		event->accept();
	else
		event->ignore();
}

void MainWindow::onSwitcherChanged()
{
	if (!preview_ || !program_ || !transitions_)
		return;
	core::Switcher &sw = studio_->switcher();
	preview_->setInput(sw.preview());
	program_->setInput(sw.program());
	transitions_->refresh();
	inputs_->refreshStates();
	mixer_->refresh(); // AFV 채널의 "소리 나감" 표시
}

QWidget *MainWindow::buildPlaceholder(const QString &text)
{
	auto *frame = new QFrame(this);
	frame->setProperty("role", "placeholder");
	auto *l = new QVBoxLayout(frame);
	auto *label = new QLabel(text, frame);
	label->setProperty("role", "placeholder");
	label->setAlignment(Qt::AlignCenter);
	l->addWidget(label);
	return frame;
}

// ---------------------------------------------------------------- 입력

void MainWindow::addInput(int kindValue)
{
	const Kind kind = Kind(kindValue);

	// 파일 입력은 파일부터 고른다 (취소하면 만들지 않음). 여러 개를 고르면 각각 입력이 된다
	if (kind == Kind::Media || kind == Kind::Image) {
		const bool media = kind == Kind::Media;
		const QString dir = QStandardPaths::writableLocation(media ? QStandardPaths::MoviesLocation
									    : QStandardPaths::PicturesLocation);
		const QString filter = media ? QStringLiteral("미디어 파일 (%1);;모든 파일 (*)").arg(suffixFilter(kMediaSuffixes))
					     : QStringLiteral("이미지 (%1);;모든 파일 (*)").arg(suffixFilter(kImageSuffixes));
		const QStringList paths = QFileDialog::getOpenFileNames(this, defaultName(kind), dir, filter);
		if (!paths.isEmpty())
			addFiles(paths);
		return;
	}

	const QString name = QStringLiteral("%1 %2").arg(defaultName(kind)).arg(studio_->nextInputNumber());
	OBSDataAutoRelease settings = core::Input::defaultSettings(kind);
	core::Input *in = studio_->createInput(kind, name.toStdString(), settings);
	if (!in) {
		QMessageBox::warning(this, QStringLiteral("입력 추가"),
				     QStringLiteral("%1 입력을 만들 수 없습니다. 필요한 OBS 모듈이 로드되었는지 확인하세요.")
					     .arg(defaultName(kind)));
		return;
	}
	if (!studio_->switcher().preview())
		studio_->switcher().setPreview(in);

	// 장치·주소 등을 정해야 하는 입력은 바로 설정 창을 연다. 취소하면 입력을 만들지 않은 것으로 처리 (OBS와 동일)
	PropertiesDialog dlg(*studio_, in, this);
	if (dlg.exec() != QDialog::Accepted)
		studio_->removeInput(in);
}

std::vector<core::Input *> MainWindow::addFiles(const QStringList &paths)
{
	std::vector<core::Input *> added;
	QStringList skipped;
	for (const QString &path : paths) {
		const QFileInfo info(path);
		const QString suffix = info.suffix().toLower();

		if (suffix == QLatin1String(core::Studio::kProjectExtension)) {
			// 프로젝트 파일은 입력이 아니라 프로젝트로 연다
			if (paths.size() == 1 && maybeSave())
				openProjectFile(path);
			else
				skipped << info.fileName();
			continue;
		}

		Kind kind;
		if (kImageSuffixes.contains(suffix) && suffix != QLatin1String("gif"))
			kind = Kind::Image;
		else if (kMediaSuffixes.contains(suffix))
			kind = Kind::Media;
		else {
			skipped << info.fileName();
			continue;
		}

		OBSDataAutoRelease settings = core::Input::defaultSettings(kind);
		obs_data_set_string(settings, kind == Kind::Media ? "local_file" : "file",
				    QDir::toNativeSeparators(info.absoluteFilePath()).toUtf8().constData());
		if (core::Input *in = studio_->createInput(kind, info.completeBaseName().toStdString(), settings))
			added.push_back(in);
		else
			skipped << info.fileName();
	}

	if (!added.empty() && !studio_->switcher().preview())
		studio_->switcher().setPreview(added.front());
	if (!skipped.isEmpty())
		QMessageBox::information(this, QStringLiteral("입력 추가"),
					 QStringLiteral("다음 파일은 입력으로 만들 수 없습니다 (지원하지 않는 형식):\n%1")
						 .arg(skipped.join(QLatin1Char('\n'))));
	return added;
}

void MainWindow::showAddMenu(const QPoint &globalPos)
{
	QMenu menu(this);
	BottomToolbar::fillAddInputMenu(&menu, this, [this](int kind) {
		// 메뉴가 닫힌 뒤 처리 (설정 창·파일 대화 상자를 메뉴 안에서 열지 않음)
		QMetaObject::invokeMethod(this, [this, kind]() { addInput(kind); }, Qt::QueuedConnection);
	});
	menu.exec(globalPos);
}

void MainWindow::editInput(core::Input *input)
{
	if (!input)
		return;
	PropertiesDialog dlg(*studio_, input, this);
	if (dlg.exec() == QDialog::Accepted)
		setModified(true);
}

void MainWindow::removeInput(core::Input *input)
{
	if (!input)
		return;
	QMessageBox box(QMessageBox::Question, QStringLiteral("입력 삭제"),
			QStringLiteral("%1번 입력 '%2'을(를) 삭제할까요?")
				.arg(input->number())
				.arg(QString::fromStdString(input->name())),
			QMessageBox::NoButton, this);
	QPushButton *del = box.addButton(QStringLiteral("삭제"), QMessageBox::DestructiveRole);
	box.addButton(QStringLiteral("취소"), QMessageBox::RejectRole);
	box.exec();
	if (box.clickedButton() == del)
		studio_->removeInput(input);
}

void MainWindow::renameInput(core::Input *input)
{
	if (!input)
		return;
	bool ok = false;
	const QString name = QInputDialog::getText(this, QStringLiteral("이름 바꾸기"), QStringLiteral("입력 이름"),
						   QLineEdit::Normal, QString::fromStdString(input->name()), &ok)
				     .trimmed();
	if (ok && !name.isEmpty())
		studio_->renameInput(input, name.toStdString());
}

// ---------------------------------------------------------------- 프로젝트 파일

void MainWindow::newProject()
{
	if (!maybeSave())
		return;
	loading_ = true;
	studio_->clear();
	loading_ = false;
	projectPath_.clear();
	setModified(false);
}

void MainWindow::openProject()
{
	if (!maybeSave())
		return;
	const QString dir = projectPath_.isEmpty()
				    ? QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)
				    : QFileInfo(projectPath_).absolutePath();
	const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("프로젝트 열기"), dir, projectFilter());
	if (!path.isEmpty())
		openProjectFile(path);
}

bool MainWindow::openProjectFile(const QString &path)
{
	std::string error;
	loading_ = true;
	const bool ok = studio_->loadProject(QDir::toNativeSeparators(path).toStdString(), error);
	loading_ = false;
	if (!ok) {
		QMessageBox::warning(this, QStringLiteral("프로젝트 열기"), QString::fromStdString(error));
		return false;
	}
	if (!error.empty())
		QMessageBox::information(this, QStringLiteral("프로젝트 열기"), QString::fromStdString(error));
	projectPath_ = path;
	addRecent(path);
	setModified(false);
	return true;
}

bool MainWindow::saveProject()
{
	if (projectPath_.isEmpty())
		return saveProjectAs();
	return writeProject(projectPath_);
}

bool MainWindow::saveProjectAs()
{
	QString dir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
	QString suggested = dir + QStringLiteral("/새 프로젝트.%1").arg(QLatin1String(core::Studio::kProjectExtension));
	if (!projectPath_.isEmpty())
		suggested = projectPath_;
	QString path = QFileDialog::getSaveFileName(this, QStringLiteral("다른 이름으로 저장"), suggested,
						    projectFilter());
	if (path.isEmpty())
		return false;
	const QString ext = QStringLiteral(".") + QLatin1String(core::Studio::kProjectExtension);
	if (!path.endsWith(ext, Qt::CaseInsensitive))
		path += ext;
	if (!writeProject(path))
		return false;
	projectPath_ = path;
	addRecent(path);
	updateTitle();
	return true;
}

bool MainWindow::writeProject(const QString &path)
{
	std::string error;
	if (!studio_->saveProject(QDir::toNativeSeparators(path).toStdString(), error)) {
		QMessageBox::warning(this, QStringLiteral("저장"), QString::fromStdString(error));
		return false;
	}
	setModified(false);
	return true;
}

bool MainWindow::maybeSave()
{
	if (!modified_ || studio_->inputs().empty())
		return true;
	QMessageBox box(QMessageBox::Question, QStringLiteral("GOYO LIVE STUDIO"),
			QStringLiteral("현재 프로젝트의 변경 내용을 저장할까요?"), QMessageBox::NoButton, this);
	QPushButton *save = box.addButton(QStringLiteral("저장"), QMessageBox::AcceptRole);
	QPushButton *discard = box.addButton(QStringLiteral("저장 안 함"), QMessageBox::DestructiveRole);
	box.addButton(QStringLiteral("취소"), QMessageBox::RejectRole);
	box.setDefaultButton(save);
	box.exec();
	if (box.clickedButton() == save)
		return saveProject();
	return box.clickedButton() == discard;
}

void MainWindow::setModified(bool modified)
{
	modified_ = modified;
	updateTitle();
}

void MainWindow::updateTitle()
{
	const QString name = projectPath_.isEmpty() ? QStringLiteral("새 프로젝트")
						    : QFileInfo(projectPath_).completeBaseName();
	topBar_->setProjectName(name, modified_);
	setWindowTitle(QStringLiteral("%1%2 — GOYO LIVE STUDIO").arg(name, modified_ ? QStringLiteral(" •") : QString()));
	setWindowFilePath(projectPath_);
	setWindowModified(false);
}

void MainWindow::addRecent(const QString &path)
{
	QSettings settings;
	QStringList recent = settings.value(QLatin1String(kRecentKey)).toStringList();
	const QString abs = QFileInfo(path).absoluteFilePath();
	recent.removeAll(abs);
	recent.prepend(abs);
	while (recent.size() > kMaxRecent)
		recent.removeLast();
	settings.setValue(QLatin1String(kRecentKey), recent);
	topBar_->setRecentProjects(recent);
}

} // namespace goyo::ui
