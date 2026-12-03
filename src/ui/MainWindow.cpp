// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/MainWindow.h"

#include "core/Studio.h"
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
	preview_ = new MonitorPanel(MonitorPanel::Kind::Preview, content);
	program_ = new MonitorPanel(MonitorPanel::Kind::Program, content);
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
	auto *right = buildPlaceholder(QStringLiteral("오디오 믹서 · 송출 채널  (4·5단계)"));
	right->setFixedWidth(512);
	lower->addWidget(right);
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
	studio_->onInputRemoving = [this](core::Input *in) { inputs_->dropInput(in); };
	studio_->onInputsChanged = [this]() {
		inputs_->syncInputs();
		transitions_->refresh();
		if (!loading_)
			setModified(true);
	};

	// ---- 동작 연결 ----
	connect(toolbar, &BottomToolbar::addInputRequested, this, &MainWindow::addInput);
	connect(inputs_, &InputPanel::settingsRequested, this, &MainWindow::editInput);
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
	});
	meterTimer_->start();

	QSettings settings;
	topBar_->setRecentProjects(settings.value(QLatin1String(kRecentKey)).toStringList());

	// ---- 시작 상태 ----
	if (!options.projectPath.isEmpty()) {
		openProjectFile(options.projectPath);
	} else if (options.demo) {
		loading_ = true;
		studio_->createTestInputs(options.testMediaPath);
		loading_ = false;
	}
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
	const int number = studio_->nextInputNumber();
	QString name = QStringLiteral("%1 %2").arg(defaultName(kind)).arg(number);
	OBSDataAutoRelease settings = core::Input::defaultSettings(kind);

	// 파일 입력은 파일부터 고른다 (취소하면 만들지 않음)
	const bool fileInput = kind == Kind::Media || kind == Kind::Image;
	if (fileInput) {
		const QString dir = QStandardPaths::writableLocation(kind == Kind::Media ? QStandardPaths::MoviesLocation
											  : QStandardPaths::PicturesLocation);
		const QString filter =
			kind == Kind::Media
				? QStringLiteral("미디어 파일 (*.mp4 *.m4v *.mov *.mkv *.ts *.flv *.webm *.avi *.mp3 *.aac "
						 "*.m4a *.wav *.flac *.ogg);;모든 파일 (*)")
				: QStringLiteral("이미지 (*.png *.jpg *.jpeg *.gif *.bmp *.webp *.tga *.psd);;모든 파일 (*)");
		const QString path = QFileDialog::getOpenFileName(this, defaultName(kind), dir, filter);
		if (path.isEmpty())
			return;
		obs_data_set_string(settings, kind == Kind::Media ? "local_file" : "file", path.toUtf8().constData());
		name = QFileInfo(path).completeBaseName();
	}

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
	if (!fileInput) {
		PropertiesDialog dlg(*studio_, in, this);
		if (dlg.exec() != QDialog::Accepted)
			studio_->removeInput(in);
	}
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
