// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/MainWindow.h"

#include "core/Studio.h"
#include "ui/AudioMixerPanel.h"
#include "core/ChatOverlay.h"
#include "core/Devices.h"
#include "core/LiveInput.h"
#include "ui/CameraForm.h"
#include "ui/AudioSettingsDialog.h"
#include "ui/PluginWidgets.h"
#include "ui/DisplayWidget.h"
#include "ui/SlideImporter.h"
#include "ui/SlideshowDialog.h"
#include "ui/SocialWindow.h"
#include "ui/SpeedTestDialog.h"
#include "ui/VerticalWindow.h"
#include "ui/StreamDialogs.h"
#include "core/Slides.h"
#include "core/Logging.h"
#include "core/Performance.h"
#include "ui/BottomToolbar.h"
#include "ui/StatusBar.h"
#include "ui/VideoFormats.h"
#include "core/ObsCore.h"
#include <util/platform.h>
#include <QUrl>
#include <QApplication>
#include <QDesktopServices>
#include "ui/ChannelList.h"
#include "ui/MultiViewEdit.h"
#include "ui/OutputDialogs.h"
#include "ui/InputPanel.h"
#include "ui/InputSettingsDialog.h"
#include "ui/Managers.h"
#include "ui/MonitorPanel.h"
#include "ui/OverlaySettingsDialog.h"
#include "ui/Prefs.h"
#include "ui/SettingsDialog.h"
#include "ui/ShortcutDialog.h"
#include "core/WebController.h"
#include "ui/Theme.h"
#include "ui/PropertiesDialog.h"
#include "ui/MacroWindow.h"
#include "ui/PlaylistWindow.h"
#include "ui/TitleDesigner.h"
#include "ui/TitleEditor.h"
#include "ui/TopBar.h"
#include "ui/TransitionPanel.h"
#include "ui/UpdateDialog.h"
#include "core/TitleTemplate.h"
#include "core/Updater.h"

#include <obs.h>

#include <atomic>
#include <cmath>
#include <functional>
#include <memory>

#include <QAction>
#include <QResizeEvent>
#include <QCloseEvent>
#include <QDir>
#include <QEventLoop>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGuiApplication>
#include <QScreen>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMouseEvent>
#include <QPainter>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QShortcut>
#include <QTextEdit>
#include <QPlainTextEdit>
#include <QKeyEvent>
#include <QCheckBox>
#include <QComboBox>
#include <QAbstractItemView>
#include <QAbstractSlider>
#include <QAbstractSpinBox>
#include <QStackedWidget>
#include <QTimer>
#include <QElapsedTimer>
#include <qpa/qwindowsysteminterface.h>
#include <QVBoxLayout>

namespace goyo::ui {

namespace {
// 크기가 바뀌면 onResize를 부르는 빈 위젯 (모니터 영역 높이를 폭에 맞추는 데 씀)
class ResizeWatcher : public QWidget {
public:
	using QWidget::QWidget;
	std::function<void()> onResize;

protected:
	void resizeEvent(QResizeEvent *event) override
	{
		QWidget::resizeEvent(event);
		if (onResize)
			onResize();
	}
};

// 화면을 나누는 막대 (vMix "dividing line"). 끌면 크기가 바뀌고, 두 번 누르면 처음 크기로 (D-090)
class Divider : public QWidget {
public:
	// line: 막대가 놓인 방향. 가로 막대는 위아래로, 세로 막대는 좌우로 끈다
	Divider(Qt::Orientation line, const QString &tip, QWidget *parent) : QWidget(parent), horizontal_(line == Qt::Horizontal)
	{
		horizontal_ ? setFixedHeight(kThick) : setFixedWidth(kThick);
		setCursor(horizontal_ ? Qt::SizeVerCursor : Qt::SizeHorCursor);
		setToolTip(tip);
	}
	std::function<void(int global)> onDrag; // 막대의 위(왼쪽) 끝이 갈 화면 좌표
	std::function<void()> onDone;
	std::function<void()> onReset;

protected:
	void mousePressEvent(QMouseEvent *event) override
	{
		if (event->button() != Qt::LeftButton)
			return;
		dragging_ = true;
		moved_ = false;
		grip_ = along(event->position().toPoint());
		update();
	}
	void mouseMoveEvent(QMouseEvent *event) override
	{
		const int to = along(event->globalPosition().toPoint()) - grip_;
		moved_ = moved_ || to != along(mapToGlobal(QPoint(0, 0)));
		if (dragging_ && moved_ && onDrag)
			onDrag(to);
	}
	void mouseReleaseEvent(QMouseEvent *event) override
	{
		if (event->button() != Qt::LeftButton || !dragging_)
			return;
		dragging_ = false;
		update();
		if (moved_ && onDone)
			onDone();
	}
	void mouseDoubleClickEvent(QMouseEvent *event) override
	{
		if (event->button() == Qt::LeftButton && onReset)
			onReset();
	}
	void paintEvent(QPaintEvent *) override
	{
		QPainter p(this);
		const bool hot = dragging_ || underMouse();
		const QColor line = dragging_ ? QColor(0x3d, 0x8b, 0xfd) : hot ? QColor(0x60, 0x70, 0x81) : QColor(0x29, 0x30, 0x38);
		const QColor grip = hot ? QColor(0xd0, 0xd8, 0xe0) : QColor(0x60, 0x70, 0x81);
		const int mid = kThick / 2 - 1;
		constexpr int kGrip = 36; // 가운데 손잡이
		if (horizontal_) {
			p.fillRect(QRect(0, mid, width(), 2), line);
			p.fillRect(QRect((width() - kGrip) / 2, mid - 1, kGrip, 4), grip);
		} else {
			p.fillRect(QRect(mid, 0, 2, height()), line);
			p.fillRect(QRect(mid - 1, (height() - kGrip) / 2, 4, kGrip), grip);
		}
	}
	void enterEvent(QEnterEvent *) override { update(); }
	void leaveEvent(QEvent *) override { update(); }

private:
	static constexpr int kThick = 8;
	int along(const QPoint &p) const { return horizontal_ ? p.y() : p.x(); }
	bool horizontal_;
	bool dragging_ = false, moved_ = false;
	int grip_ = 0;
};

constexpr auto kMonitorShareKey = "ui/monitorShare";
constexpr auto kMixerWidthKey = "ui/mixerWidth";

// 떼어 낸 패널 창 (오디오 믹서·입력. vMix: 핀으로 떼어 내고, 최소화하거나 닫으면 제자리로)
class DetachedWindow : public QWidget {
public:
	using QWidget::QWidget;
	// remember: 사용자가 되돌림 (다음 실행에도 붙여 둠)
	std::function<void(bool remember)> onDock;

protected:
	void closeEvent(QCloseEvent *event) override
	{
		// 믹서를 메인 창으로 되돌리고 창은 닫힘(숨김)을 받아들인다.
		// 무시하면 앱 종료(⌘Q)가 이 창 때문에 취소된다.
		// 앱 종료로 닫힐 때(spontaneous 아님)는 떼어 둔 상태를 기억해 다음 실행에 다시 떼어 낸다
		if (onDock)
			onDock(event->spontaneous());
		event->accept();
	}
	void changeEvent(QEvent *event) override
	{
		QWidget::changeEvent(event);
		if (event->type() == QEvent::WindowStateChange && isMinimized() && onDock)
			QTimer::singleShot(0, this, [this]() {
				// 최소화 상태 그대로 숨긴다 (먼저 되살리면 macOS가 빈 창을 다시 띄움)
				if (onDock)
					onDock(true);
			});
	}
};
} // namespace


namespace {

using Kind = core::Input::Kind;

constexpr int kMaxRecent = 8;
const char *const kRecentKey = "recentProjects";

QString projectFilter()
{
	return QStringLiteral("GOYO Preset (*.%1)").arg(QLatin1String(core::Studio::kProjectExtension));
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

QString defaultName(Kind kind)
{
	switch (kind) {
	case Kind::Virtual:
		return QStringLiteral("Virtual");
	case Kind::Mix:
		return QStringLiteral("Mix");
	case Kind::List:
		return QStringLiteral("List");
	case Kind::Camera:
		return QStringLiteral("Camera");
	case Kind::Ndi:
		return QStringLiteral("NDI");
	case Kind::Screen:
		return QStringLiteral("Desktop Capture");
	case Kind::Media:
		return QStringLiteral("Video");
	case Kind::Image:
		return QStringLiteral("Image");
	case Kind::Title:
		return QStringLiteral("Title");
	case Kind::Srt:
		return QStringLiteral("SRT");
	case Kind::Color:
		return QStringLiteral("Colour");
	case Kind::Audio:
		return QStringLiteral("Microphone");
	case Kind::SyncTest:
		return QStringLiteral("Colour Bars");
	case Kind::Template:
		return QStringLiteral("Title");
	case Kind::Browser:
		return QStringLiteral("Browser");
	case Kind::PowerPoint:
		return QStringLiteral("PowerPoint");
	case Kind::Photos:
		return QStringLiteral("Photos");
	}
	return QStringLiteral("Input");
}

} // namespace

MainWindow::MainWindow(const Options &options, QWidget *parent) : QMainWindow(parent), testMode_(options.test)
{
	resize(1672, 941); // design.png 기준 크기
	setMinimumSize(1280, 720);
	if (prefs::flag(prefs::kRememberWindow))
		restoreGeometry(QSettings().value(QStringLiteral("ui/windowGeometry")).toByteArray());

	// libobs 시그널(다른 스레드)을 이 창의 이벤트 루프로 넘기는 함수
	core::MainThreadPoster post = [this](std::function<void()> fn) {
		QMetaObject::invokeMethod(this, std::move(fn), Qt::QueuedConnection);
	};
	studio_ = std::make_unique<core::Studio>(post);
	// 송출 목적지는 앱 전체 설정: 프로젝트보다 먼저 읽는다 (D-110).
	// 자동 시험은 프로젝트의 목적지만 쓴다 (실제 방송 주소로 시험 송출이 나가지 않게)
	if (!testMode_)
		studio_->loadStreamConfig();

	// ---- 화면 구성 ----
	auto *central = new QWidget(this);
	central->setObjectName(QStringLiteral("Central"));
	auto *root = new QVBoxLayout(central);
	root->setContentsMargins(0, 0, 0, 0);
	root->setSpacing(0);

	topBar_ = new TopBar(central);
	root->addWidget(topBar_);

	auto *content = new ResizeWatcher(central);
	auto *cl = new QVBoxLayout(content);
	cl->setContentsMargins(6, 6, 6, 6);
	cl->setSpacing(6);

	// 상단 모니터 영역 (vMix): PREVIEW | 전환 버튼 열 | OUTPUT
	// 높이는 vMix처럼 화면 폭에 맞춘 16:9 (좌우 검은 띠 없이). 아래 영역은 입력 줄 수만큼 (D-041, D-044)
	auto *monitorRow = new QWidget(content);
	auto *monitors = new QHBoxLayout(monitorRow);
	monitors->setContentsMargins(0, 0, 0, 0);
	monitors->setSpacing(6);
	preview_ = new MonitorPanel(*studio_, MonitorPanel::Kind::Preview, monitorRow);
	program_ = new MonitorPanel(*studio_, MonitorPanel::Kind::Program, monitorRow);
	transitions_ = new TransitionPanel(*studio_, monitorRow);
	transitions_->setFixedWidth(124);
	connect(transitions_, &TransitionPanel::edited, this, [this]() { setModified(true); });
	monitors->addWidget(preview_, 1);
	monitors->addWidget(transitions_);
	monitors->addWidget(program_, 1);
	cl->addWidget(monitorRow);
	monitorRow_ = monitorRow;
	content_ = content;
	content->onResize = [this]() { updateRowHeights(); };

	// 아래 영역 (vMix): 입력 | 오디오 믹서. 두 막대를 끌어 모니터 높이와 믹서 폭을 정한다 (D-090)
	auto *divider = new Divider(Qt::Horizontal, QStringLiteral("Drag to change the height of Preview and Output\nDouble-click to reset"), content);
	divider->onDrag = [this](int globalY) { dragMonitors(globalY); };
	divider->onDone = [this]() {
		if (!testMode_)
			QSettings().setValue(QLatin1String(kMonitorShareKey), monitorShare_);
	};
	divider->onReset = [this]() {
		monitorShare_ = 0;
		if (!testMode_)
			QSettings().remove(QLatin1String(kMonitorShareKey));
		updateRowHeights();
	};
	divider_ = divider;
	cl->addWidget(divider_);
	lowerBox_ = new QWidget(content);
	auto *lower = new QHBoxLayout(lowerBox_);
	lower_ = lower;
	lower->setContentsMargins(0, 0, 0, 0);
	lower->setSpacing(0);
	// 입력 창을 떼어 냈을 때 그 자리를 비워 두는 빈칸 (믹서가 왼쪽으로 당겨지지 않고 제자리에 남게)
	inputsGap_ = new QWidget(lowerBox_);
	inputsGap_->hide();
	lower->addWidget(inputsGap_, 1);
	inputs_ = new InputPanel(*studio_, lowerBox_);
	lower->insertWidget(0, inputs_, 1);
	mixer_ = new AudioMixerPanel(*studio_, lowerBox_);
	auto *mixerDivider = new Divider(Qt::Vertical, QStringLiteral("Drag to change the width of the Audio Mixer\nDouble-click to reset"), lowerBox_);
	mixerDivider->onDrag = [this](int globalX) { dragMixer(globalX); };
	mixerDivider->onDone = [this]() {
		if (!testMode_)
			QSettings().setValue(QLatin1String(kMixerWidthKey), mixer_->width());
	};
	mixerDivider->onReset = [this]() {
		if (!testMode_)
			QSettings().remove(QLatin1String(kMixerWidthKey));
		mixer_->setUserWidth(0);
	};
	mixerDivider_ = mixerDivider;
	lower->addWidget(mixerDivider_);
	lower->addWidget(mixer_);
	// 아래 영역은 남는 높이를 모두 쓴다. 입력 타일과 믹서 스트립은 크기가 정해져 있어 줄이 더 보인다
	cl->addWidget(lowerBox_, 1);
	mixer_->setUserWidth(std::max(0, QSettings().value(QLatin1String(kMixerWidthKey), 0).toInt()));
	monitorShare_ = std::clamp(QSettings().value(QLatin1String(kMonitorShareKey), 0.0).toDouble(), 0.0, 1.0);

	root->addWidget(content, 1);

	// 하단 툴바: 창 폭 전체를 쓰는 검은 줄 (vMix)
	auto *toolbar = new BottomToolbar(central);
	toolbar->setFixedHeight(40);
	root->addWidget(toolbar);
	toolbar_ = toolbar;

	statusBar_ = new StatusBar(central);
	statusBar_->setFixedHeight(22);
	root->addWidget(statusBar_);
	connect(statusBar_->formatMenu(), &QMenu::aboutToShow, this, &MainWindow::fillFormatMenu);
	perf_ = std::make_unique<core::Performance>(studio_->outputs());

	setCentralWidget(central);

	// ---- core → UI 알림 (모두 메인 스레드에서 호출됨) ----
	studio_->switcher().onChanged = [this]() { onSwitcherChanged(); };
	connect(inputs_, &InputPanel::filterChanged, this, [this]() {
		if (prefs::flag(prefs::kMixerCategory))
			mixer_->relayout();
	});
	studio_->overlays().onChanged = [this]() {
		inputs_->refreshStates();
		transitions_->refresh();
	};
	studio_->onInputRemoving = [this](core::Input *in) {
		for (const auto &p : projectors_)
			if (p && p->multiView())
				p->multiView()->dropInput(in);
			else if (p)
				p->dropInput(in);
		inputs_->dropInput(in);
		mixer_->dropInput(in);
		if (audioDialog_ && audioDialog_->input() == in)
			delete audioDialog_.data();
		if (slideshowDialog_ && slideshowDialog_->input() == in)
			delete slideshowDialog_.data();
		if (inputDialog_ && inputDialog_->input() == in)
			delete inputDialog_.data();
	};
	studio_->onInputEdited = [this]() { setModified(true); };
	studio_->onMixChanged = [this]() {
		if (!loading_)
			inputs_->refreshStates();
	};
	studio_->onAudioChanged = [this]() {
		mixer_->refresh();
		if (audioDialog_)
			audioDialog_->refresh();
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
		if (playlistWindow_)
			playlistWindow_->refresh(); // 입력 이름·번호
		if (macroWindow_)
			macroWindow_->refreshInputs();
		if (inputDialog_)
			inputDialog_->refresh();
		if (!loading_)
			setModified(true);
	};

	// 녹화·송출 상태 (출력 스레드 시그널 → core가 메인 스레드로 넘겨 호출)
	studio_->outputs().onChanged = [this]() {
		refreshOutputs();
		if (streamDialog_)
			streamDialog_->refreshStatus();
	};
	studio_->external().onStateChanged = [this]() { refreshExternal(); };
	studio_->playlist().onChanged = [this]() { refreshPlaylist(); };
	studio_->macros().onChanged = [this]() { refreshMacros(); };
	// 매크로 실행 중 실패: 매크로 실행(타이머) 안에서 모달 창을 띄우지 않게 미뤄서 비모달로 알린다
	studio_->macros().onError = [this](const std::string &name, const std::string &error) {
		if (testMode_)
			return; // 자동 시험은 일부러 실패시킨다: 로그에만 남기고 화면에 창을 띄우지 않는다
		const QString text = QStringLiteral("Macro '%1'\n\n%2").arg(QString::fromStdString(name), QString::fromStdString(error));
		QTimer::singleShot(0, this, [this, text]() {
			auto *box = new QMessageBox(QMessageBox::Warning, QStringLiteral("Macros"), text, QMessageBox::Ok, this);
			box->setAttribute(Qt::WA_DeleteOnClose);
			box->setModal(false);
			box->show();
		});
	};

	// ---- 동작 연결 ----
	connect(toolbar, &BottomToolbar::addInputRequested, this, &MainWindow::addInput);
	connect(toolbar, &BottomToolbar::recordClicked, this, &MainWindow::toggleRecording);
	connect(toolbar, &BottomToolbar::recordSettingsRequested, this, &MainWindow::editRecordSettings);
	connect(toolbar, &BottomToolbar::isoClicked, this, &MainWindow::toggleIso);
	connect(toolbar, &BottomToolbar::isoSettingsRequested, this, &MainWindow::editIsoSettings);
	connect(toolbar, &BottomToolbar::streamClicked, this, &MainWindow::toggleStreaming);
	connect(toolbar, &BottomToolbar::streamSettingsRequested, this, [this]() { openStreamDialog(QString()); });
	connect(toolbar, &BottomToolbar::streamDestinationClicked, this, &MainWindow::toggleStreamDestination);
	connect(mixer_->channelList(), &ChannelList::streamDialogRequested, this, &MainWindow::openStreamDialog);
	connect(toolbar->streamMenu(), &QMenu::aboutToShow, this, [this]() { fillStreamMenu(toolbar_->streamMenu()); });
	connect(toolbar, &BottomToolbar::externalClicked, this, &MainWindow::toggleExternal);
	connect(toolbar, &BottomToolbar::externalSettingsRequested, this, &MainWindow::editExternalSettings);
	connect(toolbar, &BottomToolbar::overlaySettingsRequested, this, [this]() { editOverlays(0); });
	connect(toolbar->toolsMenu(), &QMenu::aboutToShow, this, [this]() { fillToolsMenu(toolbar_->toolsMenu()); });
	connect(toolbar, &BottomToolbar::statisticsRequested, this, &MainWindow::showStatistics);
	connect(toolbar, &BottomToolbar::snapshotRequested, this,
		[this]() { saveSnapshot(grabOutput(), QStringLiteral("Output"), this); });
	connect(toolbar, &BottomToolbar::lockToggled, this, [this](bool on) { locked_ = on; });
	connect(toolbar, &BottomToolbar::playlistClicked, this, &MainWindow::togglePlaylist);
	connect(toolbar, &BottomToolbar::playlistSettingsRequested, this, &MainWindow::showPlaylistWindow);
	connect(toolbar, &BottomToolbar::speedTestRequested, this, [this]() {
		// 방송 중이면 이번 방송의 실제 전송으로, 아니면 바로 잰다
		openSpeedTest(studio_->outputs().isStreaming() ? healthObservedKbps() : 0);
	});
	connect(toolbar, &BottomToolbar::socialRequested, this, [this]() {
		if (!socialWindow_)
			socialWindow_ = new SocialWindow(*studio_, this);
		socialWindow_->show();
		socialWindow_->raise();
		socialWindow_->activateWindow();
	});
	connect(toolbar, &BottomToolbar::verticalRequested, this, &MainWindow::showVerticalWindow);
	connect(toolbar, &BottomToolbar::verticalClicked, this, [this]() {
		// 세로 목적지만 시작 · 정지 (하나라도 송출 중이면 모두 정지). 세로 목적지가 없으면 세로 화면 창
		core::Outputs &out = studio_->outputs();
		std::vector<std::string> ids;
		bool any = false;
		for (const auto &c : out.channels())
			if (c.canvas == "vertical") {
				ids.push_back(c.id);
				const auto st = out.status(c.id).state;
				any = any || (st != core::Outputs::State::Idle && st != core::Outputs::State::Error);
			}
		if (ids.empty()) {
			showVerticalWindow();
			return;
		}
		using Group = core::Outputs::Group;
		if (any) {
			if (!prefs::flag(prefs::kConfirmStream) ||
			    askConfirm(this, QStringLiteral("9:16 Shorts"), QStringLiteral("Stop the Shorts (9:16) streams?\nThe 16:9 streams keep running."),
				       QStringLiteral("Stop Shorts")))
				out.stopStreaming(Group::Vertical);
		} else {
			studio_->vertical().setEnabled(true);
			std::string error;
			const bool started = out.startStreaming(error, Group::Vertical);
			if (!error.empty())
				QMessageBox::warning(this, QStringLiteral("9:16 Shorts"),
						     started ? QStringLiteral("Some destinations could not be started.\n\n%1").arg(QString::fromStdString(error))
							     : QString::fromStdString(error));
		}
		refreshOutputs();
		refreshVertical();
	});
	connect(toolbar, &BottomToolbar::macroClicked, this, [this](const QPoint &pos) {
		QMenu menu(this);
		fillMacroMenu(&menu);
		menu.exec(pos - QPoint(0, menu.sizeHint().height())); // 툴바가 아래쪽이므로 버튼 위로
	});
	connect(toolbar->externalMenu(), &QMenu::aboutToShow, this, [this]() { fillExternalMenu(toolbar_->externalMenu()); });
	// 모니터 패널의 외부 모니터 버튼: 화면을 골라 그 모니터의 화면을 띄운다
	for (MonitorPanel *panel : {preview_, program_}) {
		const auto kind = panel == program_ ? ProjectorWindow::Kind::Program : ProjectorWindow::Kind::Preview;
		connect(panel, &MonitorPanel::projectorRequested, this, [this, kind](const QPoint &pos) {
			QMenu menu(this);
			fillProjectorMenu(&menu, kind);
			menu.exec(pos);
		});
	}
	connect(mixer_, &AudioMixerPanel::outputsEdited, this, [this]() {
		if (!loading_)
			setModified(true);
	});
	connect(inputs_, &InputPanel::settingsRequested, this, &MainWindow::editInput);
	connect(preview_, &MonitorPanel::settingsRequested, this, &MainWindow::editInput);
	connect(program_, &MonitorPanel::settingsRequested, this, &MainWindow::editInput);
	connect(inputs_, &InputPanel::changeRequested, this, &MainWindow::changeInput);
	connect(preview_, &MonitorPanel::changeRequested, this, &MainWindow::changeInput);
	connect(program_, &MonitorPanel::changeRequested, this, &MainWindow::changeInput);
	connect(mixer_, &AudioMixerPanel::inputSettingsRequested, this, &MainWindow::editInput);
	connect(mixer_, &AudioMixerPanel::inputAudioRequested, this, &MainWindow::editInputAudio);
	connect(mixer_, &AudioMixerPanel::detachRequested, this, [this](bool on) { setMixerDetached(on); });
	connect(inputs_, &InputPanel::detachRequested, this, [this](bool on) { setInputsDetached(on); });
	connect(mixer_, &AudioMixerPanel::busAudioRequested, this, &MainWindow::editBusAudio);
	connect(toolbar, &BottomToolbar::addInputDialogRequested, this, &MainWindow::openAddInput);
	addMenu_ = toolbar->addMenu();
	connect(addMenu_, &QMenu::aboutToShow, this, &MainWindow::fillAddMenu);
	slideImporter_ = new SlideImporter(this);
	qApp->installEventFilter(this);
	connect(inputs_, &InputPanel::reloadSlidesRequested, this, &MainWindow::reloadSlides);
	// 창은 마우스 이벤트 처리가 끝난 뒤 연다
	connect(inputs_, &InputPanel::addRequested, this, &MainWindow::openAddInput, Qt::QueuedConnection);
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
	connect(topBar_, &TopBar::lastRequested, this, &MainWindow::openLast);
	connect(topBar_, &TopBar::clearRecentRequested, this, [this]() {
		QSettings().remove(QLatin1String(kRecentKey));
		QMetaObject::invokeMethod(this, [this]() { topBar_->setRecentProjects({}); }, Qt::QueuedConnection);
	});
	connect(topBar_, &TopBar::pauseInputsRequested, this, [this]() {
		// 재생 중인 영상만 멈춘다 (카메라 같은 실시간 입력은 그대로)
		for (const auto &in : studio_->inputs())
			if (in->isMedia() && !in->isPaused())
				in->setPaused(true);
	});
	connect(topBar_, &TopBar::basicToggled, this, &MainWindow::setBasic);
	connect(topBar_, &TopBar::settingsRequested, this, [this]() { showSettings(0); });
	connect(preview_, &MonitorPanel::clicked, this, [this]() {
		if (prefs::flag(prefs::kPreviewQuickPlay) && studio_->switcher().preview())
			studio_->switcher().quickPlay();
	});
	// 상단 바 오른쪽 메뉴 (vMix: Fullscreen ▼ / Settings ▼ / ?)
	connect(topBar_->fullscreenMenu(), &QMenu::aboutToShow, this, [this]() {
		QMenu *m = topBar_->fullscreenMenu();
		m->clear();
		using Kind = ProjectorWindow::Kind;
		for (Kind kind : {Kind::Program, Kind::Preview, Kind::MultiView, Kind::MultiView2})
			fillProjectorMenu(m->addMenu(ProjectorWindow::kindName(kind)), kind);
		addMixProjectors(m, QString());
		m->addSeparator();
		QAction *close = m->addAction(QStringLiteral("Close All Windows"), this, &MainWindow::closeAllProjectors);
		close->setEnabled(!projectors_.isEmpty());
	});
	connect(topBar_->settingsMenu(), &QMenu::aboutToShow, this, [this]() {
		QMenu *m = topBar_->settingsMenu();
		m->clear();
		m->addAction(QStringLiteral("Settings"), this, [this]() { showSettings(0); });
		m->addSeparator();
		m->addAction(QStringLiteral("Recording Setup"), this, &MainWindow::editRecordSettings);
		m->addAction(QStringLiteral("Streaming Settings"), this, [this]() { openStreamDialog(QString()); });
		m->addAction(QStringLiteral("External Output"), this, &MainWindow::editExternalSettings);
		m->addSeparator();
		QMenu *hp = m->addMenu(QStringLiteral("Headphones Device"));
		mixer_->fillHeadphonesMenu(hp);
		m->addAction(QStringLiteral("Audio Delay"), this, [this]() { showSettings(4); });
		m->addSeparator();
		m->addAction(QStringLiteral("Input Categories"), this, [this]() { inputs_->editCategories(0); });
		m->addAction(QStringLiteral("PlayList"), this, &MainWindow::showPlaylistWindow);
		m->addAction(QStringLiteral("Macros"), this, &MainWindow::showMacroWindow);
		m->addSeparator();
		const QString label = updater_->hasAvailable()
					      ? QStringLiteral("Update (new version %1)").arg(updater_->lastInfo().version)
					      : QStringLiteral("Update");
		m->addAction(label, this, [this]() { showUpdateDialog(false); });
	});
	connect(topBar_->helpMenu(), &QMenu::aboutToShow, this, [this]() {
		QMenu *m = topBar_->helpMenu();
		m->clear();
		m->addAction(QStringLiteral("Open Log Folder"), this, []() {
			QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdString(core::logging::logDir())));
		});
		m->addAction(QStringLiteral("Open Crash Log Folder"), this, []() {
			QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdString(core::logging::crashDir())));
		});
	});
	connect(topBar_, &TopBar::recentRequested, this, [this](const QString &path) {
		if (maybeSave())
			openProjectFile(path);
	});

	// ---- 메뉴 막대 (macOS는 화면 맨 위 시스템 메뉴 막대에 표시됨) ----
	QMenu *fileMenu = menuBar()->addMenu(QStringLiteral("File"));
	fileMenu->addAction(QStringLiteral("New"), QKeySequence::New, this, &MainWindow::newProject);
	fileMenu->addAction(QStringLiteral("Open"), QKeySequence::Open, this, &MainWindow::openProject);
	fileMenu->addSeparator();
	fileMenu->addAction(QStringLiteral("Save"), QKeySequence::Save, this, [this]() { saveProject(); });
	fileMenu->addAction(QStringLiteral("Save As"), QKeySequence::SaveAs, this,
			    [this]() { saveProjectAs(); });
	QMenu *inputMenu = menuBar()->addMenu(QStringLiteral("Input"));
	inputMenu->addAction(QStringLiteral("Add Input"), this, &MainWindow::openAddInput);
	// 입력 창 색 탭을 오른쪽 클릭한 것과 같음
	inputMenu->addAction(QStringLiteral("Input Categories"), this, [this]() { inputs_->editCategories(0); });
	// 오디오: 헤드폰(모니터) 장치 (믹서의 헤드폰 버튼과 같음)
	QMenu *audioMenu = menuBar()->addMenu(QStringLiteral("Audio"));
	QMenu *hpMenu = audioMenu->addMenu(QStringLiteral("Headphones Device"));
	connect(hpMenu, &QMenu::aboutToShow, this, [this, hpMenu]() { mixer_->fillHeadphonesMenu(hpMenu); });
	mixer_->fillHeadphonesMenu(hpMenu); // 메뉴 막대는 열기 전에도 항목이 있어야 한다
	// 싱크 보정: 영상이 늦게 나오는 만큼 소리를 늦춘다 (D-027, 싱크 테스트 입력과 scripts/sync-check.py로 측정)
	audioMenu->addAction(QStringLiteral("Audio Delay"), this, [this]() { showSettings(4); });
	// 방송: 녹화·송출 (툴바 버튼과 같음)
	QMenu *liveMenu = menuBar()->addMenu(QStringLiteral("Output"));
	connect(liveMenu, &QMenu::aboutToShow, this, [this, liveMenu]() { fillStreamMenu(liveMenu); });
	fillStreamMenu(liveMenu);
	// 외부 출력 (툴바 외부 출력 버튼과 같음)
	QMenu *externalMenu = menuBar()->addMenu(QStringLiteral("External"));
	connect(externalMenu, &QMenu::aboutToShow, this, [this, externalMenu]() { fillExternalMenu(externalMenu); });
	fillExternalMenu(externalMenu);
	// 플레이리스트 (툴바 플레이리스트 버튼과 같음)
	QMenu *playlistMenu = menuBar()->addMenu(QStringLiteral("PlayList"));
	QAction *playlistToggle = playlistMenu->addAction(QString(), this, &MainWindow::togglePlaylist);
	playlistMenu->addAction(QStringLiteral("Next"), this, [this]() { studio_->playlist().next(); });
	playlistMenu->addAction(QStringLiteral("Previous"), this, [this]() { studio_->playlist().previous(); });
	playlistMenu->addSeparator();
	playlistMenu->addAction(QStringLiteral("PlayList Window"), this, &MainWindow::showPlaylistWindow);
	// 매크로 (툴바 매크로 버튼과 같음)
	QMenu *macroMenu = menuBar()->addMenu(QStringLiteral("Macros"));
	connect(macroMenu, &QMenu::aboutToShow, this, [this, macroMenu]() { fillMacroMenu(macroMenu); });
	fillMacroMenu(macroMenu);
	connect(playlistMenu, &QMenu::aboutToShow, this, [this, playlistToggle]() {
		playlistToggle->setText(studio_->playlist().isRunning() ? QStringLiteral("Stop PlayList")
								      : QStringLiteral("Start PlayList"));
	});
	// 도움말: 로그 폴더 (문제가 생기면 이 파일을 보내 달라고 할 수 있게)
	QMenu *helpMenu = menuBar()->addMenu(QStringLiteral("Help"));
	helpMenu->addAction(QStringLiteral("Open Log Folder"), this, []() {
		QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdString(core::logging::logDir())));
	});
	helpMenu->addAction(QStringLiteral("Open Crash Log Folder"), this, []() {
		QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdString(core::logging::crashDir())));
	});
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
		tickMultiViews();
	});
	meterTimer_->start();
	// 송출·녹화 경과 시간 표시
	chatFeeds_ = new core::ChatFeeds(this);
	outputsTimer_ = new QTimer(this);
	outputsTimer_->setInterval(1000);
	connect(outputsTimer_, &QTimer::timeout, this, [this]() {
		studio_->outputs().logStreamHealth();
		refreshOutputs();
		statusBar_->update(perf_->sample());
		// 유튜브 재생 페이지에 출력 상태 알리기 (페이지가 늦게 열린 경우 처음 상태 맞추기, D-052)
		for (const auto &in : studio_->inputs())
			in->syncPlayerActive();
		// 세로 화면 (D-113): 입력이 바뀌었으면 다시 잇고, 세로 채팅에도 댓글을 보낸다
		studio_->vertical().refresh();
		{
			std::string chatUrl;
			obs_source_t *vchat = studio_->vertical().chatSource(chatUrl);
			std::vector<std::pair<std::string, obs_source_t *>> extra;
			if (vchat)
				extra.emplace_back(chatUrl, vchat);
			chatFeeds_->sync(studio_->inputs(), extra);
		}
		refreshVertical();
		updateHealth();
		if (!testMode_)
			studio_->saveStreamConfig(); // 바뀐 때만 쓴다
		updateAlerts();
		if (++lastSaveSeconds_ >= 60) {
			lastSaveSeconds_ = 0;
			if (modified_)
				saveLast();
		}
	});
	outputsTimer_->start();
	// 플레이리스트 진행 (항목 시간·미디어 끝 판단)과 매크로 기다리기는 메인 스레드에서
	playlistTimer_ = new QTimer(this);
	playlistTimer_->setInterval(50);
	connect(playlistTimer_, &QTimer::timeout, this, [this]() {
		studio_->playlist().tick();
		studio_->setScreensShown(!projectors_.isEmpty());
		studio_->tick();
		studio_->outputs().tick();
		if (playlistWindow_ && playlistWindow_->isVisible())
			playlistWindow_->tickProgress();
	});
	playlistTimer_->start();

	QSettings settings;
	topBar_->setRecentProjects(settings.value(QLatin1String(kRecentKey)).toStringList());

	// ---- 업데이트 (D-046) ----
	updater_ = std::make_unique<core::Updater>();
	updater_->onChecked = [this](bool ok, bool available, const QString &) {
		const QString v = ok && available ? updater_->lastInfo().version : QString();
		topBar_->setUpdateBadge(v == core::Updater::skippedVersion() ? QString() : v);
	};
	{
		// 지난 실행에서 업데이트·되돌리기를 설치했으면 결과를 한 번 알린다
		QString from, to;
		bool ok = false;
		core::Updater::takeInstallResult(&from, &to, &ok);
		if (!from.isEmpty()) {
			blog(ok ? LOG_INFO : LOG_WARNING, "[update] 설치 결과: %s → %s (%s)", qUtf8Printable(from),
			     qUtf8Printable(to), ok ? "성공" : "실패");
			QTimer::singleShot(800, this, [this, from, to, ok]() {
				if (ok)
					QMessageBox::information(this, QStringLiteral("Update"),
								 QStringLiteral("Update complete: %1 → %2").arg(from, to));
				else
					QMessageBox::warning(this, QStringLiteral("Update"),
							     QStringLiteral("Unable to change to %1. Version %2 is still installed.\n"
									    "Log: Help > Open Log Folder > update.log")
								     .arg(to, core::Updater::currentVersion()));
			});
		}
	}
	if (core::Updater::autoCheckDue())
		QTimer::singleShot(5000, this, [this]() {
			if (!updater_->busy())
				updater_->check();
		});

	web_ = std::make_unique<core::WebController>(*studio_);

	// ---- 시작 상태 ----
	mixer_->restoreHeadphones();
	// 떼어 낸 믹서 창은 메인 창이 화면에 뜬 뒤에 (위치를 메인 창 기준으로 정함)
	if (settings.value(QStringLiteral("ui/mixerDetached")).toBool())
		QTimer::singleShot(0, this, [this]() { setMixerDetached(true, false); });
	if (settings.value(QStringLiteral("ui/inputsDetached")).toBool())
		QTimer::singleShot(0, this, [this]() { setInputsDetached(true, false); });
	if (!options.projectPath.isEmpty())
		openProjectFile(options.projectPath);
	onSwitcherChanged();
	refreshOutputs();
	refreshExternal();
	refreshPlaylist();
	refreshMacros();
	setModified(false);

	// Settings > Options: 시작할 때 할 일 (창이 뜬 뒤)
	QTimer::singleShot(0, this, [this]() {
		applyPrefs();
		if (testMode_)
			return;
		startWeb();
		if (prefs::flag(prefs::kStartMaximised))
			showMaximized();
		if (prefs::flag(prefs::kStartFullscreen) && !externalProjector_) {
			externalProjector_ = openProjector(externalKind(), externalScreen(), externalInput());
			refreshExternal();
		}
		if (prefs::flag(prefs::kStartExternal) && !externalActive())
			startExternal();
	});

	// ---- 장시간 테스트 모드: 창이 뜬 뒤 시작, 끝나면 앱 종료 ----
	if (options.soak.enabled) {
		soak_ = new SoakRunner(*studio_, *perf_, options.soak, this);
		connect(soak_, &SoakRunner::finished, this, [this](int code) {
			setModified(false);
			QApplication::exit(code);
		});
		QTimer::singleShot(1500, this, [this]() {
			QString error;
			if (!soak_->start(error)) {
				blog(LOG_ERROR, "[soak] 시작 실패: %s", error.toUtf8().constData());
				QApplication::exit(2);
				return;
			}
			setModified(false);
		});
	}
}

void MainWindow::undockPanel(QWidget *panel, QWidget *&window, const QString &title, const QString &geometryKey,
			     const QSize &size, std::function<void(bool)> onDock)
{
	if (!window) {
		auto *win = new DetachedWindow(this, Qt::Window);
		win->setWindowTitle(title);
		win->setObjectName(QStringLiteral("DetachedWindow"));
		win->setAttribute(Qt::WA_StyledBackground);
		auto *layout = new QVBoxLayout(win);
		layout->setContentsMargins(0, 0, 0, 0);
		win->onDock = std::move(onDock);
		window = win;
	}
	lower_->removeWidget(panel);
	panel->setParent(window);
	window->layout()->addWidget(panel);
	panel->show();
	// 크기·위치는 창을 띄운 뒤에 정한다 (macOS에서는 띄우기 전에 정한 크기가 무시됨)
	window->setWindowState(window->windowState() & ~Qt::WindowMinimized);
	window->show();
	const QByteArray geometry = QSettings().value(geometryKey).toByteArray();
	if (geometry.isEmpty() || !window->restoreGeometry(geometry)) {
		window->resize(size);
		// 처음에는 메인 창 안, 원래 패널이 있던 자리 근처에
		window->move(panel == mixer_ ? mapToGlobal(rect().bottomRight()) - QPoint(size.width() + 20, size.height() + 60)
					     : mapToGlobal(rect().bottomLeft()) + QPoint(20, -(size.height() + 60)));
	}
	window->raise();
}

void MainWindow::dockPanel(QWidget *panel, QWidget *window, const QString &geometryKey, int index, int stretch)
{
	if (window) {
		QSettings().setValue(geometryKey, window->saveGeometry());
		window->layout()->removeWidget(panel);
		window->hide();
	}
	panel->setParent(lowerBox_);
	lower_->insertWidget(index, panel, stretch);
	panel->show();
}

void MainWindow::updateLowerRow()
{
	// 입력 창을 떼어 내도 믹서는 원래 자리 · 원래 폭 그대로 (입력 자리는 빈칸). 믹서도 떼어 내면 아래 줄은 빈다
	mixer_->setFillWidth(false);
	if (!mixer_->isDetached())
		lower_->setStretchFactor(mixer_, 0);
	inputsGap_->setVisible(inputs_->isDetached() && !mixer_->isDetached());
	// 둘 다 떼어 내면 아래 영역을 숨기고 모니터가 그만큼 쓴다
	const bool empty = inputs_->isDetached() && mixer_->isDetached();
	lowerBox_->setVisible(!empty);
	divider_->setVisible(!empty);
	mixerDivider_->setVisible(!inputs_->isDetached() && !mixer_->isDetached());
	updateRowHeights();
}

void MainWindow::updateRowHeights()
{
	if (!content_ || !monitorRow_)
		return;
	constexpr int kMonitorChrome = 24 + 28; // 모니터 머리줄 + 아래 조작줄 (MonitorPanel)
	constexpr int kMinMonitor = 265; // 전환 단추 열이 잘리지 않는 높이
	const int spacing = 6;
	const int other = 6 + 6 + spacing * 2; // 위아래 여백 + 간격 (하단 툴바는 바깥)
	const int avail = content_->height() - other;
	mixer_->setRowPanelHeight(inputs_->mixerHeight());
	if (!mixer_->isDetached())
		mixer_->fitWidth();
	if (inputs_->isDetached() && mixer_->isDetached()) { // 아래 영역이 없다
		const int videoW = (content_->width() - 12 - 124 - 12) / 2;
		monitorRow_->setFixedHeight(std::clamp(videoW * 9 / 16 + kMonitorChrome, kMinMonitor, std::max(kMinMonitor, avail)));
		return;
	}
	constexpr int kMinInputs = 150;
	const int room = avail - divider_->height();
	const int least = std::max(inputs_->isDetached() ? 0 : kMinInputs, mixer_->isDetached() ? 0 : mixer_->lowestHeight());
	int wanted;
	if (monitorShare_ > 0) {
		wanted = int(std::lround(monitorShare_ * room));
	} else {
		// 자동: 폭에 맞춘 16:9. 아래에 입력 한 줄은 보이게
		const int videoW = (content_->width() - 12 - 124 - 12) / 2;
		const int lower = std::max(inputs_->heightForRows(1), mixer_->isDetached() ? 0 : inputs_->mixerHeight());
		wanted = std::min(videoW * 9 / 16 + kMonitorChrome, room - lower);
	}
	monitorRow_->setFixedHeight(std::clamp(wanted, kMinMonitor, std::max(kMinMonitor, room - least)));
}

void MainWindow::dragMonitors(int globalY)
{
	const int spacing = 6;
	const int room = content_->height() - 6 - 6 - spacing * 2 - divider_->height();
	const int wanted = globalY - spacing - monitorRow_->mapToGlobal(QPoint(0, 0)).y();
	monitorShare_ = std::clamp(double(wanted) / std::max(1, room), 0.01, 1.0);
	updateRowHeights();
	monitorShare_ = double(monitorRow_->height()) / std::max(1, room); // 끝까지 끌었으면 실제 높이로
}

void MainWindow::dragMixer(int globalX)
{
	const int right = lowerBox_->mapToGlobal(QPoint(lowerBox_->width(), 0)).x();
	mixer_->setUserWidth(std::max(1, right - globalX - mixerDivider_->width()));
}

void MainWindow::setMixerDetached(bool detach, bool remember)
{
	if (detach == mixer_->isDetached())
		return;
	if (remember)
		QSettings().setValue(QStringLiteral("ui/mixerDetached"), detach);
	if (detach) {
		const QSize size(mixer_->fittedWidth(), std::max(mixer_->height(), 300));
		mixer_->setDetached(true);
		undockPanel(mixer_, mixerWindow_, QStringLiteral("Audio Mixer"), QStringLiteral("ui/mixerWindowGeometry"), size,
			    [this](bool remember) { setMixerDetached(false, remember); });
	} else {
		mixer_->setDetached(false);
		dockPanel(mixer_, mixerWindow_, QStringLiteral("ui/mixerWindowGeometry"), lower_->count(), 0);
	}
	updateLowerRow();
}

void MainWindow::setInputsDetached(bool detach, bool remember)
{
	if (detach == inputs_->isDetached())
		return;
	if (remember)
		QSettings().setValue(QStringLiteral("ui/inputsDetached"), detach);
	if (detach) {
		const QSize size(std::max(inputs_->width(), 600), std::max(inputs_->height(), 300));
		inputs_->setDetached(true);
		undockPanel(inputs_, inputsWindow_, QStringLiteral("Input"), QStringLiteral("ui/inputsWindowGeometry"), size,
			    [this](bool remember) { setInputsDetached(false, remember); });
	} else {
		inputs_->setDetached(false);
		dockPanel(inputs_, inputsWindow_, QStringLiteral("ui/inputsWindowGeometry"), 0, 1);
	}
	updateLowerRow();
}

void MainWindow::runUpdateTest(const QString &mode)
{
	blog(LOG_INFO, "[update-test] %s: 현재 %s, 주소 %s, 이전 버전 %s", qUtf8Printable(mode),
	     qUtf8Printable(core::Updater::currentVersion()), qUtf8Printable(core::Updater::feedUrl().toString()),
	     qUtf8Printable(core::Updater::backupVersion()));
	if (mode == QLatin1String("rollback"))
		installUpdate(true);
	else
		showUpdateDialog(true, mode == QLatin1String("install"));
}

void MainWindow::showUpdateDialog(bool checkNow, bool autoInstall)
{
	UpdateDialog dialog(*updater_, this);
	dialog.setAutoInstall(autoInstall);
	connect(&dialog, &UpdateDialog::installRequested, this, [this, &dialog]() {
		dialog.accept();
		QMetaObject::invokeMethod(this, [this]() { installUpdate(false); }, Qt::QueuedConnection);
	});
	connect(&dialog, &UpdateDialog::rollbackRequested, this, [this, &dialog]() {
		const QString to = core::Updater::backupVersion();
		if (!askConfirm(&dialog, QStringLiteral("Restore Previous Version"),
				QStringLiteral("Version %1 will be restored. The app closes, is replaced and starts again.\n"
					       "(The current version is kept so you can switch back)")
					.arg(to),
				QStringLiteral("Restore")))
			return;
		dialog.accept();
		QMetaObject::invokeMethod(this, [this]() { installUpdate(true); }, Qt::QueuedConnection);
	});
	if (checkNow)
		QTimer::singleShot(0, &dialog, [&dialog]() { dialog.checkNow(); });
	dialog.exec();
}

bool MainWindow::readyToQuitForUpdate()
{
	// 방송·녹화 중에는 설치하지 않는다 (앱이 다시 시작되므로 끊김)
	core::Outputs &out = studio_->outputs();
	if (out.isStreaming() || out.isRecording() || out.isIsoRecording()) {
		QMessageBox::warning(this, QStringLiteral("Update"),
				     QStringLiteral("Updates cannot be installed while streaming or recording.\nStop first and try again."));
		return false;
	}
	// 저장하지 않은 프로젝트는 먼저 묻는다 (취소하면 설치 안 함)
	return maybeSave();
}

void MainWindow::installUpdate(bool rollback)
{
	blog(LOG_INFO, "[update] 설치 시작 (%s)", rollback ? "되돌리기" : "새 버전");
	if (!readyToQuitForUpdate()) {
		blog(LOG_INFO, "[update] 설치 취소 (방송 · 녹화 중이거나 저장을 취소함)");
		return;
	}
	QString error;
	const bool ok = rollback ? core::Updater::launchRollback(projectPath_, &error)
				 : updater_->launchInstaller(projectPath_, &error);
	if (!ok) {
		blog(LOG_WARNING, "[update] 설치 실행 실패: %s", qUtf8Printable(error));
		QMessageBox::warning(this, QStringLiteral("Update"), QStringLiteral("Unable to install: %1").arg(error));
		return;
	}
	// 도우미가 앱이 끝나기를 기다렸다가 바꿔 끼우고 다시 실행한다
	updateQuit_ = true;
	close();
}

MainWindow::~MainWindow()
{
	qApp->removeEventFilter(this);
	delete slideshowDialog_.data(); // 입력 포인터를 들고 있으므로 studio_보다 먼저
	delete slideImporter_; // 슬라이드 가져오기를 멈추고 기다린다 (studio_를 쓰는 콜백이 남지 않게)
	slideImporter_ = nullptr;
	// 화면 위젯(obs_display, 볼륨미터)을 먼저 없애고, 그다음 입력·전환(libobs 소스)을 해제한다
	meterTimer_->stop();
	outputsTimer_->stop();
	playlistTimer_->stop();
	studio_->playlist().onChanged = nullptr;
	studio_->macros().onChanged = nullptr;
	studio_->macros().onError = nullptr;
	delete playlistWindow_; // 표가 입력 포인터를 들고 있으므로 studio_보다 먼저
	playlistWindow_ = nullptr;
	delete macroWindow_;
	macroWindow_ = nullptr;
	studio_->outputs().onChanged = nullptr;
	studio_->external().onStateChanged = nullptr;
	studio_->switcher().onChanged = nullptr;
	studio_->overlays().onChanged = nullptr;
	delete inputDialog_.data();
	studio_->onInputRemoving = nullptr;
	studio_->onInputEdited = nullptr;
	studio_->onMixChanged = nullptr;
	studio_->onInputsChanged = nullptr;
	studio_->onAudioChanged = nullptr;
	closeAllProjectors(); // 외부 모니터 창의 obs_display와 입력 참조를 먼저 해제
	if (mixerWindow_ && mixer_->isDetached())
		QSettings().setValue(QStringLiteral("ui/mixerWindowGeometry"), mixerWindow_->saveGeometry());
	if (inputsWindow_ && inputs_->isDetached())
		QSettings().setValue(QStringLiteral("ui/inputsWindowGeometry"), inputsWindow_->saveGeometry());
	delete mixerWindow_; // 떼어 낸 믹서(볼륨미터)·입력 창(obs_display)도 studio_보다 먼저
	mixerWindow_ = nullptr;
	delete inputsWindow_;
	inputsWindow_ = nullptr;
	delete takeCentralWidget();
	delete soak_; // 테스트 채널·키 정리 (studio_보다 먼저)
	soak_ = nullptr;
	web_.reset();
	perf_.reset();
	studio_.reset();
}

void MainWindow::closeEvent(QCloseEvent *event)
{
	if (!testMode_)
		studio_->saveStreamConfig(); // 마지막 1초 안의 바뀐 송출 설정도 남긴다
	// 업데이트 설치로 종료할 때는 이미 확인했으므로 묻지 않는다
	if (updateQuit_) {
		event->accept();
		return;
	}
	// 장시간 테스트 모드는 묻지 않고 닫는다 (출력은 종료하면서 멈춤)
	if (soak_) {
		event->accept();
		return;
	}
	// OBS 프론트엔드처럼 출력이 동작 중이면 먼저 확인한다 (종료하면 모두 멈춤)
	core::Outputs &out = studio_->outputs();
	const bool anyRecording = out.isRecording() || out.isIsoRecording();
	if (out.isStreaming() || anyRecording) {
		const QString what = out.isStreaming() && anyRecording ? QStringLiteral("Streaming and recording are")
				     : out.isStreaming()		       ? QStringLiteral("Streaming is")
									       : QStringLiteral("Recording is");
		if (!askConfirm(this, QStringLiteral("Exit"),
				QStringLiteral("%1 in progress.\nEverything stops if you exit. Exit now?").arg(what),
				QStringLiteral("Exit"))) {
			event->ignore();
			return;
		}
	}
	if (maybeSave()) {
		saveLast();
		if (prefs::flag(prefs::kRememberWindow))
			QSettings().setValue(QStringLiteral("ui/windowGeometry"), saveGeometry());
		event->accept();
	}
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
	for (const auto &p : projectors_)
		if (p && p->kind() == ProjectorWindow::Kind::Preview)
			p->setInput(sw.preview());
	transitions_->refresh();
	inputs_->refreshStates();
	mixer_->refresh(); // AFV 채널의 "소리 나감" 표시
	studio_->audio().setBlack(sw.isBlack() && prefs::flag(prefs::kFtbAudio), sw.fadeToBlackMs());
}

// ---------------------------------------------------------------- 입력

void MainWindow::addInput(int kindValue)
{
	AddInputDialog::Request r;
	r.kind = Kind(kindValue);
	r.number = studio_->nextInputNumber();
	createFromDialog(r);
}

void MainWindow::runAddInputTest(const QString &presentation)
{
	const QString dir = QDir::tempPath() + QStringLiteral("/goyo-add-input-test");
	QDir().mkpath(dir);
	AddInputDialog::Request request;
	{
		AddInputDialog dlg(studio_->nextInputNumber(), this);
		dlg.show();
		auto *list = dlg.findChild<QListWidget *>(QStringLiteral("InputSelectList"));
		int ppt = -1;
		for (int i = 0; i < list->count(); ++i) {
			list->setCurrentRow(i);
			QApplication::processEvents();
			dlg.grab().save(QStringLiteral("%1/page_%2.png").arg(dir).arg(i, 2, 10, QLatin1Char('0')));
			if (list->item(i)->text() == QLatin1String("PowerPoint"))
				ppt = i;
		}
		list->setCurrentRow(ppt);
		dlg.findChild<QStackedWidget *>()->currentWidget()->findChild<QLineEdit *>()->setText(presentation);
		dlg.findChild<QPushButton *>(QStringLiteral("InputSelectOk"))->click();
		if (dlg.result() != QDialog::Accepted) {
			blog(LOG_WARNING, "[add-input-test] 입력 선택 창이 닫히지 않음");
			return;
		}
		request = dlg.request();
	}
	createFromDialog(request);

	auto *timer = new QTimer(this);
	auto step = std::make_shared<int>(0);
	connect(timer, &QTimer::timeout, this, [this, timer, step]() {
		core::Input *in = nullptr;
		for (const auto &i : studio_->inputs())
			if (i->kind() == Kind::PowerPoint)
				in = i.get();
		if (!in)
			return; // 아직 가져오는 중
		blog(LOG_INFO, "[add-input-test] %d단계: %d / %d", *step, in->slideIndex() + 1, in->slideCount());
		if (*step == 0) {
			in->previousSlide(); // 첫 장에서 이전: 그대로여야 한다
			studio_->switcher().sendToProgram(in, core::Switcher::Effect::Cut);
		} else if (*step <= in->slideCount() + 1) {
			in->nextSlide(); // 마지막 장을 지나 두 번 더: 마지막 장에 머물러야 한다
		} else if (*step == in->slideCount() + 2) {
			in->previousSlide();
			OBSDataAutoRelease s = in->settings();
			AddInputDialog::Request photos;
			photos.kind = Kind::Photos;
			photos.files = QStringList{QString::fromUtf8(obs_data_get_string(s, "folder"))};
			photos.number = 1; // 맨 앞에 넣기
			createFromDialog(photos);
		} else {
			for (const auto &i : studio_->inputs())
				blog(LOG_INFO, "[add-input-test] %d번 %s: %d / %d", i->number(), i->name().c_str(),
				     i->slideIndex() + 1, i->slideCount());
			timer->deleteLater();
			timer->stop();
			std::string error; // 다시 열기 시험용
			studio_->saveProject((QDir::tempPath() + QStringLiteral("/goyo-add-input-test/test.goyo")).toStdString(), error);
			blog(LOG_INFO, "[add-input-test] 프로젝트 저장: %s", error.empty() ? "됨" : error.c_str());
			runSlideshowTest(in);
		}
		++*step;
	});
	timer->start(300);
}

void MainWindow::runCameraTest()
{
	using core::Input;
	auto check = [](const char *what, bool ok, const QString &detail = QString()) {
		blog(ok ? LOG_INFO : LOG_WARNING, "[camera-test] %s: %s %s", what, ok ? "통과" : "틀림", detail.toUtf8().constData());
	};
	auto wait = [](int ms) {
		QEventLoop loop;
		QTimer::singleShot(ms, &loop, &QEventLoop::quit);
		loop.exec();
	};
	const QString dir = QDir::tempPath() + QStringLiteral("/goyo-camera-test");
	QDir().mkpath(dir);
	core::devices::enableTestCamera();

	// ---- 입력 선택 창의 카메라 ----
	AddInputDialog::Request request;
	{
		AddInputDialog dlg(studio_->nextInputNumber(), this);
		dlg.show();
		dlg.findChild<QListWidget *>(QStringLiteral("InputSelectList"))->setCurrentRow(2);
		auto combo = [&dlg](const char *name) { return dlg.findChild<QComboBox *>(QString::fromLatin1(name)); };
		combo("Camera")->setCurrentIndex(combo("Camera")->count() - 1);
		check("처음 해상도", combo("CameraSize")->currentText() == QLatin1String("1920x1080"), combo("CameraSize")->currentText());
		check("처음 프레임 수", combo("CameraRate")->currentText().contains(QLatin1String("30")) ||
						combo("CameraRate")->currentText().contains(QLatin1String("29.97")) ||
						combo("CameraRate")->currentText().contains(QLatin1String("60")),
		      combo("CameraRate")->currentText());
		combo("CameraSize")->setCurrentText(QStringLiteral("3840x2160"));
		check("4K에서는 30p만", combo("CameraRate")->count() == 1 && combo("CameraRate")->currentText() == QLatin1String("NTSC 30p"),
		      combo("CameraRate")->currentText());
		check("4K에서는 NV12만", combo("CameraPixel")->count() == 2);
		combo("CameraSize")->setCurrentText(QStringLiteral("1280x720"));
		combo("CameraRate")->setCurrentText(QStringLiteral("NTSC 59.94p"));
		combo("CameraPixel")->setCurrentText(QStringLiteral("YUY2"));
		QApplication::processEvents();
		dlg.grab().save(dir + QStringLiteral("/select.png"));
		dlg.findChild<QPushButton *>(QStringLiteral("InputSelectOk"))->click();
		check("입력 선택 창 닫힘", dlg.result() == QDialog::Accepted);
		request = dlg.request();
	}
	createFromDialog(request);
	Input *cam = studio_->inputs().back().get();
	{
		OBSDataAutoRelease s = cam->settings();
		media_frames_per_second fps = {};
		obs_data_get_frames_per_second(s, "frame_rate", &fps, nullptr);
		check("설정 저장", !obs_data_get_bool(s, "use_preset") && fps.numerator == 60000 && fps.denominator == 1001 &&
					   !strcmp(obs_data_get_string(s, "supported_format"), "test-YUY21280"),
		      QStringLiteral("%1/%2 %3").arg(fps.numerator).arg(fps.denominator).arg(QString::fromUtf8(obs_data_get_string(s, "supported_format"))));
	}

	// ---- 오디오 장치 ----
	auto peak = [cam, wait]() {
		float l, r;
		cam->takeInputPeaks(l, r);
		wait(2500); // 시험 신호의 삑 소리는 가끔 난다
		cam->takeInputPeaks(l, r);
		return std::max(l, r);
	};
	float db = peak();
	check("Built in Audio", db > -60.0f, QStringLiteral("%1 dB").arg(db));
	{
		// 카메라 설정 창이 저장한 값을 그대로 보여 주는지, 오디오를 없음으로 바꾸면 조용해지는지
		CameraDialog dlg(*studio_, cam, this);
		dlg.show();
		auto combo = [&dlg](const char *name) { return dlg.findChild<QComboBox *>(QString::fromLatin1(name)); };
		check("설정 창이 저장한 값을 보여 줌", combo("CameraSize")->currentText() == QLatin1String("1280x720") &&
							     combo("CameraRate")->currentText() == QLatin1String("NTSC 59.94p") &&
							     combo("CameraPixel")->currentText() == QLatin1String("YUY2"));
		combo("CameraAudio")->setCurrentText(QStringLiteral("None"));
		dlg.findChild<QCheckBox *>()->setChecked(true);
		QApplication::processEvents();
		dlg.grab().save(dir + QStringLiteral("/settings.png"));
		for (QPushButton *b : dlg.findChildren<QPushButton *>())
			if (b->isDefault())
				b->click();
	}
	check("Interlaced", obs_source_get_deinterlace_mode(cam->content()) == OBS_DEINTERLACE_MODE_YADIF);
	wait(300);
	db = peak();
	check("오디오 없음", db <= -99.0f, QStringLiteral("%1 dB").arg(db));

	// ---- 화면 일시정지 (움직이는 시험 신호로) ----
	addInput(int(Kind::SyncTest));
	Input *sync = studio_->inputs().back().get();
	studio_->switcher().sendToProgram(sync, core::Switcher::Effect::Cut);
	wait(500);
	// 2초 동안 화면이 몇 번 바뀌는지
	auto changes = [wait](obs_source_t *source) {
		int n = 0;
		uint64_t last = core::live::frameHash(source);
		for (int i = 0; i < 20; ++i) {
			wait(100);
			const uint64_t now = core::live::frameHash(source);
			n += now != last;
			last = now;
		}
		return last ? n : -1;
	};
	int n = changes(sync->source());
	check("평소에는 움직임", n > 0, QString::number(n));
	sync->setPaused(true);
	wait(200);
	n = changes(sync->source());
	check("일시정지하면 멈춤", n == 0 && sync->isPaused(), QString::number(n));
	n = changes(sync->isoSource());
	check("개별 녹화 화면은 계속", n > 0, QString::number(n));
	float l, r;
	sync->takeInputPeaks(l, r);
	wait(2500);
	sync->takeInputPeaks(l, r);
	check("소리는 계속", l > -60.0f, QStringLiteral("%1 dB").arg(l));
	sync->setPaused(false);
	wait(200);
	n = changes(sync->source());
	check("다시 시작", n > 0 && !sync->isPaused(), QString::number(n));
	sync->setPaused(true);
	std::string error;
	studio_->saveProject((dir + QStringLiteral("/test.goyo")).toStdString(), error);
	check("프로젝트 저장", error.empty());
	blog(LOG_INFO, "[camera-test] 끝");
}

void MainWindow::runSlideshowTest(core::Input *in)
{
	auto check = [](const char *what, bool ok, core::Input *i) {
		blog(ok ? LOG_INFO : LOG_WARNING, "[slideshow-test] %s: %s (%d / %d)", what, ok ? "통과" : "틀림", i->slideIndex() + 1,
		     i->slideCount());
	};
	auto key = [this](int k) {
		QWidget *window = slideshowDialog_ ? static_cast<QWidget *>(slideshowDialog_.data()) : this;
		QWidget *w = window->focusWidget() ? window->focusWidget() : window;
		blog(LOG_INFO, "[slideshow-test] 글쇠 받는 곳: %s", w->metaObject()->className());
		QKeyEvent press(QEvent::KeyPress, k, Qt::NoModifier, k == Qt::Key_Space ? QStringLiteral(" ") : QStringLiteral("\r"));
		QApplication::sendEvent(w, &press);
	};
	const QString dir = QDir::tempPath() + QStringLiteral("/goyo-add-input-test");
	auto set = [in](const std::function<void(obs_data_t *)> &f) {
		OBSDataAutoRelease s = in->settings();
		f(s);
		in->updateSettings(s);
	};
	activateWindow();
	studio_->switcher().sendToProgram(in, core::Switcher::Effect::Cut);
	in->goToSlide(4);
	check("다섯째 장으로 바로 가기", in->slideIndex() == 4, in);
	key(Qt::Key_Space);
	check("Space", in->slideIndex() == 5, in);
	key(Qt::Key_Return);
	check("Enter", in->slideIndex() == 6, in);
	openSlideshowDialog(in);
	key(Qt::Key_Space);
	check("설정 창에서 Space", in->slideIndex() == 7, in);
	slideshowDialog_->findChild<QAbstractSpinBox *>()->setFocus();
	key(Qt::Key_Return);
	check("숫자 칸에서 Enter는 안 넘김", in->slideIndex() == 7, in);
	slideshowDialog_->findChild<QAbstractSpinBox *>()->setFocus();
	key(Qt::Key_Space);
	check("숫자 칸에서 Space", in->slideIndex() == 8, in);
	in->goToSlide(7);
	set([](obs_data_t *s) {
		obs_data_set_int(s, "interval_ms", 1000);
		obs_data_set_string(s, "effect", "slide");
	});
	QTimer::singleShot(1500, this, [=, this]() {
		check("설정을 바꿔도 같은 장, 손 넘김은 저절로 안 넘어감", in->slideIndex() == 7, in);
		slideshowDialog_->grab().save(dir + QStringLiteral("/slideshow.png"));
		in->goToSlide(7);
		in->setSlideAuto(true);
		QTimer::singleShot(3500, this, [=, this]() {
			check("자동 넘김 1초 간격으로 3.5초 뒤 세 장", in->slideIndex() == 10, in);
			in->setSlideAuto(false);
			in->goToSlide(in->slideCount() - 2);
			in->setSlideAuto(true);
			QTimer::singleShot(3200, this, [=, this]() {
				check("반복 끔: 마지막 장에서 자동 넘김이 멈춤",
				      in->slideIndex() == in->slideCount() - 1 && !in->isSlideAuto(), in);
				in->setLooping(true);
				QTimer::singleShot(200, this, [=, this]() {
					in->nextSlide();
					check("반복 켬: 첫 장으로", in->slideIndex() == 0, in);
					in->setLooping(false);
					set([](obs_data_t *s) {
						obs_data_set_int(s, "interval_ms", 2000);
						obs_data_set_string(s, "effect", "fade");
					});
					// 화면 비율 메뉴를 16:9로: 출력 화면이 바로 꽉 차야 한다 (눈으로 확인)
					if (auto *aspect = slideshowDialog_->findChild<QComboBox *>(QStringLiteral("SlideAspect")))
						aspect->setCurrentText(QStringLiteral("16:9"));
					OBSDataAutoRelease after = in->settings();
					check("화면 비율 16:9로 바꿈", !strcmp(obs_data_get_string(after, "aspect"), "16:9"), in);
					slideshowDialog_->close();
				});
			});
		});
	});
}

void MainWindow::openAddInput()
{
	AddInputDialog dlg(studio_->nextInputNumber(), this);
	if (dlg.exec() == QDialog::Accepted)
		createFromDialog(dlg.request());
}

void MainWindow::createFromDialog(const AddInputDialog::Request &r)
{
	int index = r.number - 1;
	if (r.kind == Kind::PowerPoint) {
		for (const QString &path : r.files)
			addPresentation(path, ++index);
		return;
	}
	if (r.kind == Kind::Photos) {
		for (const QString &folder : r.files) {
			OBSDataAutoRelease settings = core::Input::defaultSettings(Kind::Photos);
			obs_data_set_string(settings, "folder", folder.toUtf8().constData());
			core::Input *in = studio_->createInput(Kind::Photos, QFileInfo(folder).fileName().toStdString(), settings);
			if (!in)
				continue;
			studio_->moveInput(in, index++);
			if (!studio_->switcher().preview())
				studio_->switcher().setPreview(in);
			// slideCount()는 소스가 다음 프레임에 설정을 읽은 뒤에야 맞으므로 폴더를 직접 센다
			if (core::slides::imagesInFolder(folder.toStdString()).empty())
				QMessageBox::information(this, QStringLiteral("Photos"),
							 QStringLiteral("There are no images in this folder:\n%1").arg(folder));
		}
		return;
	}
	if (!r.files.isEmpty()) {
		for (core::Input *in : addFiles(r.files)) {
			studio_->moveInput(in, index++);
			if (r.interlaced)
				in->setScan("i"); // 자동으로 못 알아내는 파일을 사람이 정함
		}
		return;
	}

	const QString name = !r.name.isEmpty()
				     ? r.name
				     : QStringLiteral("%1 %2").arg(defaultName(r.kind)).arg(studio_->nextInputNumber());
	OBSDataAutoRelease defaults = core::Input::defaultSettings(r.kind);
	core::Input *in = studio_->createInput(r.kind, name.toStdString(), r.settings ? r.settings.Get() : defaults.Get());
	if (!in) {
		QMessageBox::warning(this, QStringLiteral("Add Input"),
				     QStringLiteral("Unable to create the %1 input. Check that the required module is loaded.")
					     .arg(defaultName(r.kind)));
		return;
	}
	studio_->moveInput(in, index);
	if (!studio_->switcher().preview())
		studio_->switcher().setPreview(in);
	if (r.ready)
		setModified(true);
	else
		finishNewInput(in);
	// 권한이 꺼져 있으면 검은 화면 · 무음만 나오므로 켜는 곳을 알려 준다 (D-094)
	using core::devices::Capture;
	const bool camera = r.kind == Kind::Camera && core::devices::accessDenied(Capture::Video);
	const bool microphone = (r.kind == Kind::Camera || r.kind == Kind::Audio) && core::devices::accessDenied(Capture::Audio);
	if (camera || microphone) {
		const QString what = camera && microphone ? QStringLiteral("Camera and Microphone")
				     : camera		  ? QStringLiteral("Camera")
							  : QStringLiteral("Microphone");
		QMessageBox::warning(this, QStringLiteral("Add Input"),
				     QStringLiteral("%1 access is turned off for GOYO LIVE STUDIO.\n"
						    "Turn it on in System Settings > Privacy & Security, then start the program again.")
					     .arg(what));
	}
}

bool MainWindow::finishNewInput(core::Input *in)
{
	// 취소하면 입력을 만들지 않은 것으로 처리 (OBS와 동일)
	bool ok = true;
	if (in->kind() == Kind::Template)
		ok = TitleEditor(*studio_, in, this).exec() == QDialog::Accepted;
	else if (in->kind() == Kind::Title || (in->kind() == Kind::Screen && core::devices::displays().empty()))
		ok = PropertiesDialog(*studio_, in, this).exec() == QDialog::Accepted;
	if (!ok)
		studio_->removeInput(in);
	else
		setModified(true);
	return ok;
}

void MainWindow::addPresentation(const QString &path, int number)
{
	slideImporter_->start(path, [this, path, number](const core::slides::ExportResult &result) {
		OBSDataAutoRelease settings = core::Input::defaultSettings(Kind::PowerPoint);
		obs_data_set_string(settings, "presentation", path.toUtf8().constData());
		obs_data_set_string(settings, "folder", result.folder.c_str());
		if (const auto files = core::slides::imagesInFolder(result.folder); !files.empty())
			obs_data_set_string(settings, "aspect", core::slides::naturalAspect(files.front()).c_str());
		core::Input *in = studio_->createInput(Kind::PowerPoint, QFileInfo(path).completeBaseName().toStdString(),
						       settings);
		if (!in)
			return;
		if (number > 0)
			studio_->moveInput(in, number - 1);
		if (!studio_->switcher().preview())
			studio_->switcher().setPreview(in);
	});
}

void MainWindow::reloadSlides(core::Input *input)
{
	if (!input || input->kind() != Kind::PowerPoint)
		return;
	OBSDataAutoRelease settings = input->settings();
	const QString path = QString::fromUtf8(obs_data_get_string(settings, "presentation"));
	slideImporter_->start(path, [this, input](const core::slides::ExportResult &result) {
		// 가져오는 동안 입력이 지워졌을 수 있다
		for (const auto &in : studio_->inputs())
			if (in.get() == input) {
				OBSDataAutoRelease s = input->settings();
				const bool changed = result.folder != obs_data_get_string(s, "folder");
				obs_data_set_string(s, "folder", result.folder.c_str());
				input->updateSettings(s);
				input->refreshSlides();
				if (changed)
					setModified(true);
			}
	});
}

void MainWindow::restoreMissingSlides()
{
	for (const auto &in : studio_->inputs()) {
		if (in->kind() != Kind::PowerPoint)
			continue;
		OBSDataAutoRelease s = in->settings();
		if (core::slides::imagesInFolder(obs_data_get_string(s, "folder")).empty())
			reloadSlides(in.get());
	}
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

		if (core::slides::isPresentationFile(path.toStdString())) {
			addPresentation(info.absoluteFilePath(), 0); // 슬라이드를 가져온 뒤 입력이 생긴다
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
		QMessageBox::information(this, QStringLiteral("Add Input"),
					 QStringLiteral("These files are not supported:\n%1")
						 .arg(skipped.join(QLatin1Char('\n'))));
	return added;
}

void MainWindow::editInput(core::Input *input)
{
	if (!input)
		return;
	if (inputDialog_ && inputDialog_->input() != input)
		delete inputDialog_.data();
	if (!inputDialog_) {
		inputDialog_ = new InputSettingsDialog(*studio_, input, this);
		connect(inputDialog_, &InputSettingsDialog::changeRequested, this, &MainWindow::changeInput);
		connect(inputDialog_, &InputSettingsDialog::audioRequested, this, &MainWindow::editInputAudio);
	}
	inputDialog_->show();
	inputDialog_->raise();
	inputDialog_->activateWindow();
}

void MainWindow::fillAddMenu()
{
	QMenu *m = addMenu_;
	m->clear();
	using Request = AddInputDialog::Request;
	const auto add = [this](Kind kind, const QString &name, const std::function<void(obs_data_t *)> &setup) {
		Request r;
		r.kind = kind;
		r.name = name;
		OBSDataAutoRelease s = core::Input::defaultSettings(kind);
		if (setup)
			setup(s);
		r.settings = s.Get();
		r.number = studio_->nextInputNumber();
		createFromDialog(r);
	};
	m->addAction(QStringLiteral("Blank"), this, [add]() {
		add(Kind::Color, QStringLiteral("Blank"), [](obs_data_t *s) { obs_data_set_int(s, "color", 0xFF000000); });
	});
	m->addAction(QStringLiteral("Colour Bars"), this, [add]() { add(Kind::SyncTest, QStringLiteral("Colour Bars"), nullptr); });
	// 최근 파일
	const struct {
		const char *label, *key;
		Kind kind;
	} files[] = {{"Video", "video", Kind::Media},
		     {"Image", "image", Kind::Image},
		     {"Photos", "photos", Kind::Photos},
		     {"PowerPoint", "powerpoint", Kind::PowerPoint},
		     {"Audio", "audio", Kind::Media}};
	for (const auto &f : files) {
		QMenu *sub = m->addMenu(QString::fromUtf8(f.label));
		const QStringList recent = AddInputDialog::recentFiles(QString::fromUtf8(f.key));
		for (const QString &path : recent.mid(0, 15)) {
			QAction *a = sub->addAction(QFileInfo(path).fileName(), this, [this, path, kind = f.kind]() {
				Request r;
				r.kind = kind;
				r.files = {path};
				r.number = studio_->nextInputNumber();
				createFromDialog(r);
			});
			a->setToolTip(path);
			a->setEnabled(QFileInfo::exists(path));
		}
		if (recent.isEmpty())
			sub->addAction(QStringLiteral("No recent files"))->setEnabled(false);
	}
	QMenu *titles = m->addMenu(QStringLiteral("Title"));
	const auto addTitle = [this, titles](const std::string &name, obs_data_t *settings) {
		titles->addAction(QString::fromStdString(name), this, [this, s = OBSData(settings)]() {
			Request r;
			r.kind = Kind::Template;
			r.settings = s;
			r.number = studio_->nextInputNumber();
			createFromDialog(r);
		});
	};
	const std::vector<core::titles::Preset> presets = core::titles::presets();
	const auto addPreset = [&addTitle](const core::titles::Preset &p) {
		OBSDataAutoRelease s = core::titles::designSettings(p.design);
		addTitle(p.design.name, s);
	};
	addPreset(presets.front()); // Text only
	for (const core::titles::TemplateInfo &t : core::titles::templates()) {
		OBSDataAutoRelease s = core::titles::defaultSettings(t.id);
		addTitle(t.name, s);
	}
	for (size_t i = 1; i < presets.size(); ++i)
		addPreset(presets[i]);
	if (const auto mine = core::titles::userTitles(); !mine.empty()) {
		titles->addSeparator();
		for (const core::titles::UserTitle &t : mine) {
			OBSDataAutoRelease s = core::titles::designSettings(t.design);
			addTitle(t.design.name, s);
		}
	}
	m->addSeparator();
	m->addAction(QStringLiteral("Output"), this, [add]() {
		add(Kind::Virtual, QStringLiteral("Output"), [](obs_data_t *s) { obs_data_set_string(s, "mode", "output"); });
	});
	m->addAction(QStringLiteral("Preview"), this, [add]() {
		add(Kind::Virtual, QStringLiteral("Preview"), [](obs_data_t *s) { obs_data_set_string(s, "mode", "preview"); });
	});
	QAction *mix = m->addAction(QStringLiteral("Mix"), this, [this, add]() {
		// vMix: 본 출력이 1번 Mix이므로 첫 이름은 Mix2
		int n = 2;
		const auto used = [&](int k) {
			return std::any_of(studio_->inputs().begin(), studio_->inputs().end(),
					   [&](const auto &in) { return in->mixer() && in->name() == "Mix" + std::to_string(k); });
		};
		while (used(n))
			++n;
		add(Kind::Mix, QStringLiteral("Mix%1").arg(n), nullptr);
	});
	mix->setEnabled(studio_->mixCount() < core::Input::kMaxMixes);
	m->addSeparator();
	m->addAction(QStringLiteral("More..."), this, &MainWindow::openAddInput);
}

void MainWindow::showForTest(const QString &what)
{
	const QStringList p = what.split(QLatin1Char(':'));
	const auto number = [&](int i) { return i < p.size() ? p[i].toInt() : 0; };
	// 최종 검수용: 환경 변수 GOYO_TEST_GRAB=파일 앞부분이면 4초 뒤 떠 있는 창(메인 창 빼고)을 그림으로 저장하고 끝낸다
	if (const QString grab = qEnvironmentVariable("GOYO_TEST_GRAB"); !grab.isEmpty())
		QTimer::singleShot(4000, this, [this, grab]() {
			int n = 0;
			for (QWidget *w : QApplication::topLevelWidgets())
				if (w != this && w->isVisible() && w->width() > 80 && w->height() > 60) {
					const QString file = QStringLiteral("%1_%2.png").arg(grab).arg(n++);
					blog(LOG_INFO, "[test] grab %s %dx%d %s", w->metaObject()->className(), w->width(), w->height(),
					     w->grab().save(file) ? "저장" : "실패");
				}
			QApplication::exit(0);
		});
	if (p[0] == QLatin1String("web")) { // web:포트[:시험 비밀번호]
		QString error;
		if (!web_->listen(number(1), QStringLiteral("admin"), p.value(2).toStdString(), error))
			blog(LOG_WARNING, "[test] 웹 컨트롤러: %s", error.toUtf8().constData());
	} else if (p[0] == QLatin1String("devices")) { // devices: 카메라 · 디스플레이 · 창 목록을 로그에 (윈도우 이식 확인)
		const auto dump = [](const char *what, const std::vector<core::devices::Device> &list) {
			blog(LOG_INFO, "[test] %s %zu개", what, list.size());
			for (const core::devices::Device &d : list)
				blog(LOG_INFO, "[test]   %s = %s", d.name.c_str(), d.id.c_str());
		};
		dump("카메라", core::devices::cameras());
		dump("디스플레이", core::devices::displays());
		dump("창", core::devices::windows());
		for (const core::devices::Device &d : core::devices::cameras())
			blog(LOG_INFO, "[test] %s 형식 %zu개", d.name.c_str(), core::devices::cameraFormats(d.id).size());
	} else if (p[0] == QLatin1String("snapshot")) { // snapshot:파일
		blog(LOG_INFO, "[test] 스냅샷 %s", grabOutput().save(p.value(1)) ? "저장" : "실패");
	} else if (p[0] == QLatin1String("add")) {
		QElapsedTimer tm;
		tm.start();
		auto *dlg = new AddInputDialog(studio_->nextInputNumber(), this);
		blog(LOG_INFO, "[timing] AddInputDialog 전체 %lld ms", (long long)tm.elapsed());
		dlg->setAttribute(Qt::WA_DeleteOnClose);
		auto *pageList = dlg->findChild<QListWidget *>(QStringLiteral("InputSelectList"));
		pageList->setCurrentRow(number(1));
		// add:chat → 이름으로 고르기
		for (int i = 0; i < pageList->count(); ++i)
			if (p.value(1) == QLatin1String("chat") && pageList->item(i)->text() == QLatin1String("YouTube Chat"))
				pageList->setCurrentRow(i);
		dlg->show();
		// add:줄:파일 → 창 모습을 그림으로 저장 (화면 확인용)
		if (!p.value(2).isEmpty())
			QTimer::singleShot(2500, dlg, [dlg, file = p.mid(2).join(QLatin1Char(':'))]() { dlg->grab().save(file); });
	} else if (p[0] == QLatin1String("layout")) { // layout:믹서 막대를 왼쪽으로:모니터 막대를 아래로 (픽셀, 저장하지 않음)
		const auto drag = [](QWidget *bar, QPoint by) {
			const QPointF at(bar->width() / 2, bar->height() / 2);
			const auto send = [&](QEvent::Type type, QPointF global, Qt::MouseButtons held) {
				QMouseEvent e(type, bar->mapFromGlobal(global), global, type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, held, Qt::NoModifier);
				QApplication::sendEvent(bar, &e);
				QApplication::processEvents();
			};
			const QPointF from = bar->mapToGlobal(at);
			send(QEvent::MouseButtonPress, from, Qt::LeftButton);
			for (int i = 1; i <= 10; ++i)
				send(QEvent::MouseMove, from + QPointF(by) * i / 10.0, Qt::LeftButton);
			send(QEvent::MouseButtonRelease, from + by, Qt::NoButton);
		};
		const auto report = [this](const char *when) {
			blog(LOG_INFO, "[test] 배치 %s: 모니터 높이 %d, 아래 %d, 믹서 폭 %d, 믹서 높이 %d (최소 %d)", when, monitorRow_->height(), lowerBox_->height(),
			     mixer_->width(), mixer_->height(), mixer_->lowestHeight());
		};
		report("처음");
		drag(divider_, QPoint(0, number(2)));
		drag(mixerDivider_, QPoint(-number(1), 0));
		report("끈 뒤");
		if (p.value(3) == QLatin1String("reset")) {
			for (QWidget *bar : {divider_, mixerDivider_}) {
				QMouseEvent e(QEvent::MouseButtonDblClick, QPointF(2, 2), bar->mapToGlobal(QPointF(2, 2)), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
				QApplication::sendEvent(bar, &e);
			}
			QApplication::processEvents();
			report("두 번 누른 뒤");
		} else if (p.value(3) == QLatin1String("detach") || p.value(3) == QLatin1String("dock")) {
			setMixerDetached(true, false);
			QApplication::processEvents();
			report("떼어 낸 뒤");
			if (p[3] == QLatin1String("dock")) {
				setMixerDetached(false, false);
				QApplication::processEvents();
				report("되돌린 뒤");
			}
		}
	} else if (p[0] == QLatin1String("overlay")) {
		editOverlays(number(1));
	} else if (p[0] == QLatin1String("camera")) { // 카메라가 실제로 주는 프레임을 1초마다 로그에 남긴다
		auto *timer = new QTimer(this);
		connect(timer, &QTimer::timeout, this, [this]() {
			for (const auto &in : studio_->inputs()) {
				if (in->kind() != Kind::Camera)
					continue;
				obs_source_frame *f = obs_source_get_frame(in->content());
				if (!f) {
					blog(LOG_INFO, "[camera-test] %s: 프레임 없음 (소스 크기 %ux%u)", in->name().c_str(),
					     obs_source_get_width(in->content()), obs_source_get_height(in->content()));
					continue;
				}
				uint8_t low = 255, high = 0; // 첫 평면의 바이트 (YUY2는 색 값도 섞인다)
				uint64_t hash = 1469598103934665603ull;
				for (uint32_t y = 0; y < f->height; y += 4)
					for (uint32_t x = 0; x < f->width; x += 4) { // 4의 배수 바이트 = YUY2의 밝기
						const uint8_t v = f->data[0][y * f->linesize[0] + x];
						low = std::min(low, v), high = std::max(high, v);
						hash = (hash ^ v) * 1099511628211ull;
					}
				blog(LOG_INFO, "[camera-test] %s: %ux%u %s 밝기 %u ~ %u, 시각 %llu ms, 그림 %08x", in->name().c_str(), f->width, f->height,
				     get_video_format_name(f->format), low, high, (unsigned long long)(f->timestamp / 1000000), unsigned(hash));
				obs_source_release_frame(in->content(), f);
			}
		});
		timer->start(1000);
	} else if (p[0] == QLatin1String("settings")) {
		showSettings(number(1));
	} else if (p[0] == QLatin1String("format") && p.size() > 4) { // format:폭:높이:분자:분모 (저장된 설정은 되돌려 둔다)
		const core::VideoSettings before = core::VideoSettings::load();
		core::VideoSettings v;
		v.baseWidth = v.outputWidth = uint32_t(number(1));
		v.baseHeight = v.outputHeight = uint32_t(number(2));
		v.fpsNum = uint32_t(number(3));
		v.fpsDen = uint32_t(number(4));
		v.interlaced = p.value(5) == QLatin1String("i");
		v.save();
		applyVideoSettings();
		before.save();
		QTimer::singleShot(4000, this, [this]() { perf_->reset(); });
		QTimer::singleShot(12000, this, [this]() {
			const core::PerfSample s = perf_->sample();
			blog(LOG_INFO, "[test] %ux%u %.2f: 실제 %.2f fps, 렌더 %.1f ms, GPU %.0f%%, 놓침 %u / %u", s.outputWidth, s.outputHeight, s.targetFps,
			     s.activeFps, s.renderMs, s.gpuPercent, unsigned(s.laggedFrames), unsigned(s.renderedFrames));
		});
	} else if (p[0] == QLatin1String("formats")) {
		QMenu *menu = statusBar_->formatMenu();
		fillFormatMenu();
		if (p.size() > 1) // formats:번째 → 그 크기의 프레임 속도 메뉴
			menu = menu->actions().value(number(1))->menu();
		menu->popup(statusBar_->mapToGlobal(QPoint(20, -menu->sizeHint().height())));
	} else if (p[0] == QLatin1String("stats")) {
		showStatistics();
	} else if (p[0] == QLatin1String("playlist")) {
		showPlaylistWindow();
		if (p.size() > 1)
			playlistWindow_->editEntry(number(1));
	} else if (p[0] == QLatin1String("iso")) {
		QTimer::singleShot(0, this, &MainWindow::editIsoSettings);
	} else if (p[0] == QLatin1String("busmenu")) { // 첫 소리 입력의 버스 단추 메뉴
		for (const auto &in : studio_->inputs())
			if (in->hasAudio()) {
				auto *menu = new QMenu(mixer_);
				mixer_->fillBusMenu(menu, in.get());
				menu->popup(mixer_->mapToGlobal(QPoint(mixer_->width() / 2, mixer_->height() / 2)));
				break;
			}
	} else if (p[0] == QLatin1String("buses")) {
		showBusManager();
	} else if (p[0] == QLatin1String("triggers")) {
		showTriggersManager();
	} else if (p[0] == QLatin1String("shortcut")) {
		QTimer::singleShot(0, this, [this]() { ShortcutDialog(*studio_, {}, true, this).exec(); });
	} else if (p[0] == QLatin1String("macros")) {
		showMacroWindow();
	} else if (p[0] == QLatin1String("categories")) {
		QTimer::singleShot(0, this, [this]() { inputs_->editCategories(0); });
	} else if (p[0] == QLatin1String("record")) { // record[:폭:높이:분자:분모]
		std::string error;
		if (p.size() > 4)
			core::ObsCore::applyVideo({uint32_t(number(1)), uint32_t(number(2)), uint32_t(number(1)), uint32_t(number(2)), uint32_t(number(3)), uint32_t(number(4)), false}, error);
		QTimer::singleShot(0, this, &MainWindow::editRecordSettings);
	} else if (p[0] == QLatin1String("multiview")) { // multiview:1|2[:배치[:bottom]]
		const int i = std::clamp(number(1) - 1, 0, 1);
		core::multiview::Settings s = studio_->multiView(i);
		if (p.size() > 2)
			s.layout = core::multiview::Layout(std::clamp(number(2), 0, core::multiview::kLayoutCount - 1));
		s.titleTop = p.value(3) != QLatin1String("bottom");
		studio_->setMultiView(i, s);
		openProjector(i ? ProjectorWindow::Kind::MultiView2 : ProjectorWindow::Kind::MultiView, nullptr);
	} else if (p[0] == QLatin1String("customise")) {
		(new MultiViewDialog(*studio_, studio_->multiView(0), this))->show();
	} else if (p[0] == QLatin1String("external")) {
		QTimer::singleShot(0, this, &MainWindow::editExternalSettings);
	} else if (p[0] == QLatin1String("stream")) {
		QTimer::singleShot(0, this, [this]() { openStreamDialog(QString()); });
	} else if (p[0] == QLatin1String("status")) {
		openStreamStatus();
	} else if (p[0] == QLatin1String("delay")) {
		showSettings(4);
	} else if (p[0] == QLatin1String("designer")) { // designer[:템플릿]
		QTimer::singleShot(0, this, [this, id = p.value(1).toStdString()]() {
			OBSDataAutoRelease s = core::titles::defaultSettings(id);
			TitleDesigner(id.empty() ? core::titles::plainText("Text") : core::titles::designOf(s), TitleDesigner::Mode::Library, this).exec();
		});
	} else if (p[0] == QLatin1String("titleedit")) { // titleedit:입력[:countdown] 자막 편집 창, 카운트다운 설정 창까지
		if (p.value(2) == QLatin1String("countdown"))
			QTimer::singleShot(800, this, []() {
				QWidget *w = QApplication::activeModalWidget();
				for (QPushButton *b : w ? w->findChildren<QPushButton *>() : QList<QPushButton *>())
					if (b->text() == QLatin1String("Settings"))
						b->click();
			});
		QTimer::singleShot(0, this, [this, in = studio_->inputByNumber(number(1))]() { editTitle(in); });
	} else if (p[0] == QLatin1String("title")) {
		QTimer::singleShot(0, this, [this]() { addInput(int(core::Input::Kind::Template)); });
	} else if (p[0] == QLatin1String("duck")) { // duck:폴더 → voice.wav(3초 소리 · 3초 조용)와 music.wav로 자동 덕킹 · 노이즈 제거 (D-119 시험)
		const QString dir = p.mid(1).join(QLatin1Char(':'));
		QTimer::singleShot(1000, this, [this, dir]() {
			core::Input *voice = nullptr, *music = nullptr;
			for (const char *name : {"voice", "music"}) {
				OBSDataAutoRelease s = obs_data_create();
				obs_data_set_string(s, "local_file", (dir + QStringLiteral("/%1.wav").arg(QLatin1String(name))).toUtf8().constData());
				obs_data_set_bool(s, "looping", true);
				core::Input *in = studio_->createInput(core::Input::Kind::Media, name, s);
				(std::strcmp(name, "voice") == 0 ? voice : music) = in;
			}
			if (!voice || !music) {
				blog(LOG_WARNING, "[test] duck 입력을 못 만듦");
				QApplication::exit(1);
				return;
			}
			core::AudioOptions v = voice->audioOptions();
			v.duckVoice = true;
			v.denoise = 1;
			studio_->setInputAudioOptions(voice, v);
			core::AudioOptions m = music->audioOptions();
			m.duckMusic = true;
			m.duckAmountDb = -15.0f;
			studio_->setInputAudioOptions(music, m);
			// 새 영상이 첫 화면에서 멈추지 않게 자동 재생을 끄고 직접 재생 (vMix 첫 화면 대기를 건너뜀)
			for (core::Input *in : {voice, music}) {
				core::InputOptions io = in->options();
				io.autoPlay = false;
				studio_->setInputOptions(in, io);
				in->setPaused(false);
				in->restart();
			}
			// 파일을 여는 중에 재시작하면 멈춰 있을 수 있어 한 번 더
			QTimer::singleShot(1000, this, [voice, music]() {
				for (core::Input *in : {voice, music}) {
					in->setPaused(false);
					in->restart();
				}
			});
			auto *poll = new QTimer(this);
			poll->setInterval(500);
			connect(poll, &QTimer::timeout, this, [voice, music]() {
				float l = 0, r = 0;
				music->takeOutputPeaks(l, r);
				blog(LOG_INFO, "[test] duck 목소리 %s, 음악 덕킹 %.1f dB, 음악 미터 %.1f dB (목소리 %s %lld ms, 음악 %s %lld ms)",
				     voice->isSpeaking() ? "말함" : "조용", double(music->duckingDb()), double(l), voice->isPaused() ? "멈춤" : "재생",
				     (long long)voice->mediaTimeMs(), music->isPaused() ? "멈춤" : "재생", (long long)music->mediaTimeMs());
			});
			poll->start();
			// 설정 창 화면: 음악의 Ducking 쪽(말하는 중), 목소리의 Noise Removal 쪽
			QTimer::singleShot(4000, this, [this, music, dir]() {
				editInputAudio(music);
				if (audioDialog_) {
					audioDialog_->showTab(6);
					QTimer::singleShot(400, this, [this, dir]() {
						if (audioDialog_)
							audioDialog_->grab().save(dir + QStringLiteral("/ducking.png"));
					});
				}
			});
			QTimer::singleShot(5500, this, [this, voice, dir]() {
				editInputAudio(voice);
				if (audioDialog_) {
					audioDialog_->showTab(5);
					QTimer::singleShot(400, this, [this, dir]() {
						if (audioDialog_)
							audioDialog_->grab().save(dir + QStringLiteral("/noise.png"));
					});
				}
			});
			// 목소리를 음소거하면 말해도 줄이지 않는다
			QTimer::singleShot(13000, this, [this, voice]() {
				studio_->setInputMuted(voice, true);
				blog(LOG_INFO, "[test] duck 목소리 음소거");
			});
		});
		QTimer::singleShot(21000, this, []() { QApplication::exit(0); });
	} else if (p[0] == QLatin1String("mainshot")) { // mainshot:파일 → 8초 뒤 메인 창을 화면 그대로 저장하고 끝 (최종 검수)
		showMaximized();
		QTimer::singleShot(8000, this, [this, file = p.mid(1).join(QLatin1Char(':'))]() {
			const QRect r = frameGeometry();
			const QRect sg = screen()->geometry();
			const bool ok = screen()->grabWindow(0, r.x() - sg.x(), r.y() - sg.y(), r.width(), r.height()).save(file);
			blog(LOG_INFO, "[test] 메인 창 %s", ok ? "저장" : "실패");
			QApplication::exit(0);
		});
	} else if (p[0] == QLatin1String("chatlook")) { // chatlook:폴더 → 채팅 디자인 9개를 오버레이 1에 차례로 올려 출력 화면 저장 (채팅 다듬기 시험)
		const QString dir = p.mid(1).join(QLatin1Char(':'));
		const QStringList styles = {QStringLiteral("bubble"), QStringLiteral("card"), QStringLiteral("neon"),  QStringLiteral("glass"),
					    QStringLiteral("tag"),    QStringLiteral("line"), QStringLiteral("pop"),   QStringLiteral("plain"),
					    QStringLiteral("bubble-right")};
		auto inputs = std::make_shared<std::vector<core::Input *>>();
		for (const QString &st : styles) {
			const bool right = st.endsWith(QLatin1String("-right"));
			const QString style = right ? st.left(st.indexOf(QLatin1Char('-'))) : st;
			// 상자를 낮게 잡아 넘치게: 맨 위가 반쯤 잘려 보이지 않는지
			const QString url = QStringLiteral("goyo-chat://youtube?src=public&style=%1&size=34&max=12&hold=0&align=%2&avatar=1&x=%3&y=8&w=46&h=34")
						    .arg(style, right ? QStringLiteral("right") : QStringLiteral("left"), right ? QStringLiteral("50") : QStringLiteral("3"));
			OBSDataAutoRelease s = core::Input::defaultSettings(core::Input::Kind::Browser);
			obs_data_set_string(s, "url", url.toUtf8().constData());
			if (core::Input *in = studio_->createInput(core::Input::Kind::Browser, ("chat " + st).toStdString(), s))
				inputs->push_back(in);
		}
		for (size_t i = 0; i < inputs->size(); ++i) {
			QTimer::singleShot(3000 + int(i) * 8000, this, [this, inputs, i]() { studio_->overlays().show(0, (*inputs)[i], false); });
			QTimer::singleShot(3000 + int(i) * 8000 + 7500, this, [this, dir, i, st = styles[int(i)]]() {
				blog(LOG_INFO, "[test] chatlook %s %s", qUtf8Printable(st),
				     grabOutput().save(dir + QStringLiteral("/chat_%1_%2.png").arg(i).arg(st)) ? "저장" : "실패");
			});
		}
		QTimer::singleShot(3000 + int(inputs->size()) * 8000 + 500, this, []() { QApplication::exit(0); });
	} else if (p[0] == QLatin1String("cleandlg")) { // cleandlg:폴더 → 녹화 설정 · 외부 출력 설정 창 그림 (D-118 시험)
		const QString dir = p.mid(1).join(QLatin1Char(':'));
		QTimer::singleShot(1500, this, [this, dir]() {
			auto *rec = new RecordSettingsDialog(studio_->outputs(), this);
			rec->show();
			auto *ext = new ExternalOutputDialog(*studio_, this);
			ext->show();
			QTimer::singleShot(800, this, [rec, ext, dir]() {
				rec->grab().save(dir + QStringLiteral("/record.png"));
				ext->grab().save(dir + QStringLiteral("/external.png"));
				QApplication::exit(0);
			});
		});
	} else if (p[0] == QLatin1String("dlclean")) { // dlclean → DeckLink 장치 목록, 1 = 마스터 · 2 = 클린으로 5초 (D-118 시험)
		QTimer::singleShot(1500, this, [this]() {
			core::ExternalOutputs &ext = studio_->external();
			const auto devices = core::ExternalOutputs::deckLinkDevices();
			blog(LOG_INFO, "[test] dlclean 드라이버 %d, 장치 %d개", core::ExternalOutputs::deckLinkAvailable(), int(devices.size()));
			for (const auto &d : devices)
				blog(LOG_INFO, "[test] dlclean 장치 '%s' 모드 %d개 (첫 모드 %s)", d.name.c_str(), int(d.modes.size()),
				     d.modes.empty() ? "-" : d.modes.front().name.c_str());
			if (devices.empty() || devices.front().modes.empty()) {
				QApplication::exit(0);
				return;
			}
			core::ExternalOutputs::Settings s = ext.settings();
			s.deckLinkEnabled = true;
			s.deckLinkFrom = {};
			s.deviceHash = devices[0].hash;
			s.deviceName = devices[0].name;
			s.modeId = devices[0].modes.front().id;
			s.modeName = devices[0].modes.front().name;
			s.keyer = 0;
			if (devices.size() > 1 && !devices[1].modes.empty()) {
				s.deckLink2 = {true, {false, nullptr, true}, devices[1].hash, devices[1].name, devices[1].modes.front().id,
					       devices[1].modes.front().name, 0};
			} else {
				s.deckLink2 = {};
				s.deckLinkFrom = {false, nullptr, true}; // 장치가 하나면 클린으로
			}
			ext.setSettings(s);
			std::string error;
			const bool ok = ext.startDeckLink(error);
			blog(LOG_INFO, "[test] dlclean 시작 %d (1: %d, 2: %d) %s", ok, ext.deckLinkActive(0), ext.deckLinkActive(1), error.c_str());
		});
		QTimer::singleShot(7000, this, [this]() {
			core::ExternalOutputs &ext = studio_->external();
			blog(LOG_INFO, "[test] dlclean 5초 뒤 (1: %d, 2: %d) 오류 '%s'", ext.deckLinkActive(0), ext.deckLinkActive(1), ext.deckLinkError().c_str());
			ext.stopDeckLink();
		});
		QTimer::singleShot(8500, this, []() { QApplication::exit(0); });
	} else if (p[0] == QLatin1String("cleanrec")) { // cleanrec:폴더 → 채팅을 오버레이 1에 올리고 마스터+클린, 이어서 클린만 녹화 (D-118 시험)
		const QString dir = p.mid(1).join(QLatin1Char(':'));
		auto before = std::make_shared<core::Outputs::RecordSettings>(studio_->outputs().recordSettings());
		const auto record = [this, dir](const char *feed) {
			core::Outputs::RecordSettings rs = studio_->outputs().recordSettings();
			rs.folder = dir.toStdString();
			rs.feed = feed;
			rs.splitMinutes = 0;
			rs.wav = false;
			blog(LOG_INFO, "[test] cleanrec 설정 %s: %d", feed, studio_->outputs().setRecordSettings(rs));
			std::string error;
			blog(LOG_INFO, "[test] cleanrec 시작 %s: %d %s", feed, studio_->outputs().startRecording(error), error.c_str());
		};
		QTimer::singleShot(1500, this, [this]() {
			for (const auto &in : studio_->inputs())
				if (in->number() == 2)
					studio_->overlays().show(0, in.get(), false);
		});
		QTimer::singleShot(3000, this, [record]() { record("both"); });
		QTimer::singleShot(9000, this, [this]() {
			blog(LOG_INFO, "[test] cleanrec 파일: %s / %s", studio_->outputs().recordingPath().c_str(),
			     studio_->outputs().cleanRecordingPath().c_str());
			studio_->outputs().stopRecording();
		});
		QTimer::singleShot(13000, this, [record]() { record("clean"); });
		QTimer::singleShot(18000, this, [this]() {
			blog(LOG_INFO, "[test] cleanrec 클린만 파일: %s", studio_->outputs().recordingPath().c_str());
			studio_->outputs().stopRecording();
		});
		QTimer::singleShot(22000, this, [this, before]() {
			blog(LOG_INFO, "[test] cleanrec 끝: 녹화 중 %d", studio_->outputs().isRecording());
			studio_->outputs().setRecordSettings(*before);
			QApplication::exit(0);
		});
	} else if (p[0] == QLatin1String("clip")) { // clip:폴더 → 쇼츠 클립 버퍼 켜고 8초 뒤 저장 (D-117 시험). 파일은 폴더로 옮긴다
		const QString dir = p.mid(1).join(QLatin1Char(':'));
		QTimer::singleShot(500, this, [this]() {
			studio_->vertical().setEnabled(true);
			showVerticalWindow();
			std::string error;
			if (!studio_->outputs().startClipBuffer(15, error))
				blog(LOG_WARNING, "[test] clip 시작 실패: %s", error.c_str());
		});
		QTimer::singleShot(4000, this, [this, dir]() {
			verticalWindow_->refresh();
			verticalWindow_->snapshot().save(dir + QStringLiteral("/clip-filling.png"));
		});
		QTimer::singleShot(9000, this, [this]() {
			std::string error;
			blog(LOG_INFO, "[test] clip 저장 요청 %s %s", studio_->outputs().saveClip(error) ? "됨" : "실패", error.c_str());
			std::string again;
			blog(LOG_INFO, "[test] clip 겹친 저장 막힘: %s", studio_->outputs().saveClip(again) ? "아니오" : again.c_str());
		});
		QTimer::singleShot(13000, this, [this, dir]() {
			const auto st = studio_->outputs().clipStatus();
			verticalWindow_->refresh();
			verticalWindow_->snapshot().save(dir + QStringLiteral("/clip-saved.png"));
			blog(LOG_INFO, "[test] clip 저장 %d개, 저장 중 %d, 파일 %s", st.saved, st.saving, st.lastPath.c_str());
			if (!st.lastPath.empty())
				QFile::rename(QString::fromStdString(st.lastPath), dir + QStringLiteral("/clip.mp4"));
			studio_->outputs().stopClipBuffer();
			blog(LOG_INFO, "[test] clip 정지 후 켜짐 %d", studio_->outputs().clipStatus().active);
		});
		QTimer::singleShot(14000, this, []() { QApplication::exit(0); });
	} else if (p[0] == QLatin1String("updatedlg")) { // updatedlg:파일 → 업데이트 창의 단추를 모두 보이게 하고 그림 저장 (글자 잘림 시험)
		const QString file = p.mid(1).join(QLatin1Char(':'));
		auto *d = new UpdateDialog(*updater_, this);
		d->setAttribute(Qt::WA_DeleteOnClose);
		for (QPushButton *b : d->findChildren<QPushButton *>())
			b->setVisible(true);
		d->show();
		d->resize(d->minimumSizeHint());
		QTimer::singleShot(1500, this, [d, file]() {
			blog(LOG_INFO, "[test] updatedlg %s (%dx%d)", d->grab().save(file) ? "저장" : "실패", d->width(), d->height());
			QApplication::quit();
		});
	} else if (p[0] == QLatin1String("speed")) { // speed:폴더 → 속도 측정 창 (D-116 시험)
		const QString dir = p.mid(1).join(QLatin1Char(':'));
		openSpeedTest(0);
		QTimer::singleShot(16000, this, [this, dir]() {
			for (QWidget *w : QApplication::topLevelWidgets())
				if (auto *d = qobject_cast<SpeedTestDialog *>(w)) {
					blog(LOG_INFO, "[test] speed %s", d->grab().save(dir + QStringLiteral("/speed.png")) ? "저장" : "실패");
					// 적용 단추 (시험 모드라 streaming.json에는 안 쓴다)
					if (auto *apply = d->findChild<QPushButton *>(QStringLiteral("STApply")))
						apply->click();
					for (const auto &c : studio_->outputs().channels())
						blog(LOG_INFO, "[test] speed 적용 후 %s (%s): %d kbps", c.name.c_str(), c.canvas.c_str(),
						     studio_->outputs().effectiveQuality(c).videoBitrate);
					d->grab().save(dir + QStringLiteral("/speed-applied.png"));
				}
			QApplication::exit(0);
		});
	} else if (p[0] == QLatin1String("health")) { // health:폴더 → 느린 서버로 송출해 경고 막대 (D-116 시험)
		const QString dir = p.mid(1).join(QLatin1Char(':'));
		auto keys = std::make_shared<std::vector<std::string>>();
		QTimer::singleShot(500, this, [this, keys]() {
			core::Outputs &out = studio_->outputs();
			for (const auto &c : out.channels()) {
				std::string e;
				if (c.server.find("127.0.0.1") != std::string::npos && !out.hasStreamKey(c.id) && out.setStreamKey(c.id, "test", e))
					keys->push_back(c.id);
			}
			std::string error;
			out.startStreaming(error);
		});
		QTimer::singleShot(22000, this, [this, dir]() {
			blog(LOG_INFO, "[test] health 막대 %s, 저장 %s", health_ && health_->isVisible() ? "보임" : "안 보임",
			     grab().save(dir + QStringLiteral("/health-main.png")) ? "됨" : "실패");
			const double sum = healthObservedKbps();
			blog(LOG_INFO, "[test] health 평균 합 %.0f kbps", sum);
			openSpeedTest(sum);
		});
		QTimer::singleShot(24000, this, [dir]() {
			for (QWidget *w : QApplication::topLevelWidgets())
				if (auto *d = qobject_cast<SpeedTestDialog *>(w))
					d->grab().save(dir + QStringLiteral("/health-fix.png"));
		});
		QTimer::singleShot(25000, this, [this, keys]() {
			studio_->outputs().stopStreaming();
			for (const std::string &id : *keys) {
				std::string e;
				studio_->outputs().setStreamKey(id, "", e);
			}
		});
		QTimer::singleShot(27000, this, []() { QApplication::exit(0); });
	} else if (p[0] == QLatin1String("sepstream")) { // sepstream:폴더 → Stream(16:9)과 9:16 단추가 따로 송출하는지 (D-115 시험)
		const QString dir = p.mid(1).join(QLatin1Char(':'));
		using Group = core::Outputs::Group;
		auto keys = std::make_shared<std::vector<std::string>>();
		const auto report = [this](const char *step) {
			for (const auto &c : studio_->outputs().channels())
				blog(LOG_INFO, "[test] sep %s: %s (%s) %s", step, c.name.c_str(), c.canvas.c_str(),
				     core::Outputs::stateText(studio_->outputs().status(c.id).state));
		};
		const auto bar = [this, dir](const QString &name) {
			blog(LOG_INFO, "[test] sep %s %s", qUtf8Printable(name),
			     toolbar_->grab().save(dir + QLatin1Char('/') + name) ? "저장" : "실패");
		};
		QTimer::singleShot(500, this, [this, keys]() {
			core::Outputs &out = studio_->outputs();
			for (const auto &c : out.channels()) {
				std::string e;
				if (c.server.find("127.0.0.1") != std::string::npos && !out.hasStreamKey(c.id) && out.setStreamKey(c.id, "test", e))
					keys->push_back(c.id);
			}
			toggleStreaming(); // Stream 단추
		});
		QTimer::singleShot(6000, this, [report, bar]() {
			report("1 Stream 단추");
			bar(QStringLiteral("sep-1-stream.png"));
		});
		QTimer::singleShot(6500, this, [this]() { emit toolbar_->verticalClicked(); }); // 9:16 단추
		QTimer::singleShot(12000, this, [report, bar]() {
			report("2 9:16 단추");
			bar(QStringLiteral("sep-2-both.png"));
		});
		QTimer::singleShot(12500, this, [this]() { studio_->outputs().stopStreaming(Group::Landscape); });
		QTimer::singleShot(15000, this, [report, bar]() {
			report("3 가로만 정지");
			bar(QStringLiteral("sep-3-shorts-only.png"));
		});
		QTimer::singleShot(15500, this, [this]() { studio_->outputs().stopStreaming(); });
		// 같은 서버 · 같은 키 막기: 쇼츠 목적지를 가로와 같은 서버로 바꾸고 둘 다 시작
		QTimer::singleShot(18000, this, [this, report]() {
			core::Outputs &out = studio_->outputs();
			const core::Outputs::Channel *v = out.channelAt(1);
			const core::Outputs::Channel *m = out.channelAt(0);
			if (!v || !m)
				return;
			core::Outputs::Channel c = *v;
			c.server = m->server;
			out.updateChannel(c);
			std::string e1, e2;
			out.startChannel(m->id, e1);
			const bool ok = out.startChannel(c.id, e2);
			blog(LOG_INFO, "[test] sep 4 같은 키: %s / %s", ok ? "시작됨(잘못)" : "막힘(정상)", e2.c_str());
			report("4 같은 키");
		});
		QTimer::singleShot(20000, this, [this, keys]() {
			studio_->outputs().stopStreaming();
			for (const std::string &id : *keys) {
				std::string e;
				studio_->outputs().setStreamKey(id, "", e);
			}
			blog(LOG_INFO, "[test] sep 끝");
		});
		QTimer::singleShot(23000, this, []() { QApplication::exit(0); });
	} else if (p[0] == QLatin1String("vtour")) { // vtour:폴더 → 세로 화면의 여러 모습을 차례로 저장 (D-113 시험)
		const QString dir = p.mid(1).join(QLatin1Char(':'));
		// 창을 직접 그림으로 (화면 캡처가 아니어서 다른 창에 가려도 된다). 세로 창은 미리보기까지
		const auto shot = [this](QWidget *w, const QString &file) {
			if (!w)
				return;
			const QImage img = w == verticalWindow_ ? verticalWindow_->snapshot() : w->grab().toImage();
			blog(LOG_INFO, "[test] vtour %s %s", qUtf8Printable(QFileInfo(file).fileName()), img.save(file) ? "저장" : "실패");
		};
		const auto bar = [this, shot, dir](const QString &name) { shot(toolbar_, dir + QLatin1Char('/') + name); };
		const auto layout = [this](const char *style, float chatScale) {
			core::VerticalLayout l = core::VerticalLayout::preset(style);
			l.chatInput = 2;
			l.splitInput = 1;
			l.chatScale = chatScale;
			studio_->vertical().setLayout(l);
			if (verticalWindow_)
				verticalWindow_->refresh();
		};
		auto keys = std::make_shared<std::vector<std::string>>();
		struct Step {
			int ms;
			std::function<void()> run;
		};
		const std::vector<Step> steps = {
			{500, [this, bar]() {
				 bar(QStringLiteral("tb-1-off.png"));
				 studio_->vertical().setEnabled(true);
				 showVerticalWindow();
			 }},
			{1000, [layout]() { layout("blur", 1.3f); }},
			{6000, [this, shot, dir, bar]() {
				 shot(verticalWindow_, dir + QStringLiteral("/v-1-blur.png"));
				 bar(QStringLiteral("tb-2-on.png"));
			 }},
			{6500, [layout]() { layout("crop", 1.3f); }},
			{9500, [this, shot, dir]() { shot(verticalWindow_, dir + QStringLiteral("/v-2-crop.png")); }},
			{10000, [layout]() { layout("split", 1.3f); }},
			{13000, [this, shot, dir]() { shot(verticalWindow_, dir + QStringLiteral("/v-3-split.png")); }},
			{13500, [layout]() { layout("card", 1.3f); }},
			{16500, [this, shot, dir]() { shot(verticalWindow_, dir + QStringLiteral("/v-4-card.png")); }},
			{17000, [layout]() { layout("card", 2.0f); }},
			{20000, [this, shot, dir]() { shot(verticalWindow_, dir + QStringLiteral("/v-5-card-bigchat.png")); }},
			// 쇼츠 목적지 추가 단추 → 송출 설정 창
			{20500, [this]() {
				 for (QPushButton *b : verticalWindow_->findChildren<QPushButton *>())
					 if (b->objectName() == QLatin1String("VShorts"))
						 b->click();
			 }},
			{22500, [this, shot, dir]() {
				 shot(streamDialog_, dir + QStringLiteral("/s-1-add-shorts.png"));
				 if (streamDialog_)
					 streamDialog_->hide();
			 }},
			// 가로 목적지를 9:16으로 → 경고 창
			{23500, [this]() {
				 verticalWindow_->raise();
				 for (QPushButton *b : verticalWindow_->findChildren<QPushButton *>())
					 if (b->objectName() == QLatin1String("VSeg") && b->text().startsWith(QLatin1String("9:16")) && !b->isChecked()) {
						 QTimer::singleShot(0, b, &QPushButton::click);
						 break;
					 }
			 }},
			{25500, [shot, dir]() {
				 QWidget *m = QApplication::activeModalWidget();
				 shot(m, dir + QStringLiteral("/w-1-warning.png"));
				 if (auto *box = qobject_cast<QMessageBox *>(m))
					 box->reject();
			 }},
			// 하단 세로 단추: 세로 목적지만 시작
			{27000, [this, keys]() {
				 // 로컬 서버 목적지에 키가 없으면 시험 키를 잠깐 (끝나면 지움)
				 core::Outputs &out = studio_->outputs();
				 for (const auto &c : out.channels()) {
					 std::string e;
					 if (c.server.find("127.0.0.1") != std::string::npos && !out.hasStreamKey(c.id) && out.setStreamKey(c.id, "test", e))
						 keys->push_back(c.id);
				 }
				 emit toolbar_->verticalClicked();
			 }},
			{35000, [this, shot, dir, bar]() {
				 bar(QStringLiteral("tb-3-live.png"));
				 shot(verticalWindow_, dir + QStringLiteral("/v-6-live.png"));
				 for (const auto &c : studio_->outputs().channels())
					 blog(LOG_INFO, "[test] vtour 목적지 %s (%s): %s", c.name.c_str(), c.canvas.c_str(),
					      core::Outputs::stateText(studio_->outputs().status(c.id).state));
			 }},
			{36000, [this]() { emit toolbar_->verticalClicked(); }},
			{40000, [this, bar, keys]() {
				 bar(QStringLiteral("tb-4-stopped.png"));
				 for (const std::string &id : *keys) {
					 std::string e;
					 studio_->outputs().setStreamKey(id, "", e);
				 }
				 blog(LOG_INFO, "[test] vtour 끝");
			 }},
		};
		for (const Step &st : steps)
			QTimer::singleShot(st.ms, this, st.run);
	} else if (p[0] == QLatin1String("vertical")) { // vertical:꾸밈:채팅입력:아래입력:파일 → 세로 화면 창 (D-113)
		core::VerticalLayout l = core::VerticalLayout::preset(p.value(1, QStringLiteral("blur")).toStdString());
		l.chatInput = number(2);
		l.splitInput = number(3);
		studio_->vertical().setLayout(l);
		studio_->vertical().setEnabled(true);
		QTimer::singleShot(0, this, &MainWindow::showVerticalWindow);
		if (!p.value(4).isEmpty())
			QTimer::singleShot(9000, this, [this, file = p.mid(4).join(QLatin1Char(':'))]() {
				QWidget *w = verticalWindow_;
				const QRect r = w->frameGeometry();
				const bool ok = w->screen()->grabWindow(0, r.x() - w->screen()->geometry().x(), r.y() - w->screen()->geometry().y(), r.width(), r.height()).save(file);
				blog(LOG_INFO, "[test] 세로 화면 창 %s", ok ? "저장" : "실패");
			});
	} else if (p[0] == QLatin1String("input")) {
		editInput(studio_->inputByNumber(number(1)));
		if (inputDialog_) {
			inputDialog_->showTab(number(2));
			// input:번호:탭:파일 → 창 모습을 그림으로 저장 (화면 확인용)
			if (!p.value(3).isEmpty())
				QTimer::singleShot(1500, inputDialog_, [d = inputDialog_.data(), file = p.mid(3).join(QLatin1Char(':'))]() {
					blog(LOG_INFO, "[test] 입력 설정 창 %dx%d %s", d->width(), d->height(), d->grab().save(file) ? "저장" : "실패");
				});
		}
	}
}

// ---------------------------------------------------------------- vMix 하단 · 상단 단추의 창 (D-067)

void MainWindow::editOverlays(int channel)
{
	auto *dlg = new OverlaySettingsDialog(*studio_, channel, this);
	dlg->setAttribute(Qt::WA_DeleteOnClose);
	connect(dlg, &QDialog::accepted, this, [this]() {
		transitions_->refresh();
		setModified(true);
	});
	dlg->setWindowModality(Qt::ApplicationModal); // open()은 맥에서 제목 없는 시트가 된다
	dlg->show();
}

void MainWindow::showStatistics()
{
	if (!statistics_) {
		statistics_ = new StatisticsDialog(*studio_, this);
		statistics_->setAttribute(Qt::WA_DeleteOnClose);
	}
	statistics_->show();
	statistics_->raise();
}

void MainWindow::showBusManager()
{
	if (!busManager_) {
		busManager_ = new AudioBusManager(*studio_, this);
		busManager_->setAttribute(Qt::WA_DeleteOnClose);
		connect(busManager_, &AudioBusManager::audioRequested, this, [this](core::Input *in) {
			editInputAudio(in);
			if (audioDialog_)
				audioDialog_->showTab(6); // Bus Mixer
		});
	}
	busManager_->show();
	busManager_->raise();
}

void MainWindow::showTriggersManager()
{
	auto *dlg = new TriggersManager(*studio_, this);
	dlg->setAttribute(Qt::WA_DeleteOnClose);
	connect(dlg, &TriggersManager::inputRequested, this, [this](core::Input *in) {
		editInput(in);
		if (inputDialog_)
			inputDialog_->showTab(7);
	});
	dlg->setWindowModality(Qt::ApplicationModal); // open()은 맥에서 제목 없는 시트가 된다
	dlg->show();
}

void MainWindow::fillToolsMenu(QMenu *menu)
{
	menu->clear();
	menu->addAction(QStringLiteral("Triggers Manager"), this, &MainWindow::showTriggersManager);
	menu->addAction(QStringLiteral("Audio Bus Manager"), this, &MainWindow::showBusManager);
	menu->addAction(QStringLiteral("Shortcuts Window"), this, &MainWindow::showMacroWindow);
	menu->addAction(QStringLiteral("Input Categories"), this, [this]() { inputs_->editCategories(0); });
	fillTitleMenu(menu->addMenu(QStringLiteral("Title Editor")));
	menu->addSeparator();
	menu->addAction(QStringLiteral("Open Web Controller in Browser"), this, [this]() {
		if (web_->isRunning())
			QDesktopServices::openUrl(QUrl(QStringLiteral("http://127.0.0.1:%1").arg(prefs::value("web/port", 8088).toInt())));
		else
			showSettings(6); // 꺼져 있으면 켜는 곳을 보여 준다
	});
	menu->addAction(QStringLiteral("Open Recording Folder"), this, [this]() {
		const QString folder = QString::fromStdString(studio_->outputs().recordFolder());
		QDir().mkpath(folder);
		QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
	});
	menu->addAction(QStringLiteral("Open Log Folder"), this, []() {
		QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdString(core::logging::logDir())));
	});
}

void MainWindow::showSettings(int tab)
{
	SettingsDialog::Hooks hooks;
	hooks.busEnabled = [this](int bus) { return mixer_->isBusEnabled(bus); };
	hooks.setAudioDevice = [this](int bus, const QString &name, const QString &id) { mixer_->chooseDevice(bus, name, id); };
	hooks.showUpdate = [this]() { QTimer::singleShot(0, this, [this]() { showUpdateDialog(true); }); };
	hooks.showShortcuts = [this]() { QTimer::singleShot(0, this, &MainWindow::showMacroWindow); };
	hooks.updateStatus = [this]() {
		if (updater_->hasAvailable())
			return QStringLiteral("<span style='color:#e8912d'>새 버전 %1 있음</span>").arg(updater_->lastInfo().version);
		if (!updater_->lastInfo().version.isEmpty())
			return QStringLiteral("<span style='color:#2da44e'>✓ 최신 버전입니다</span>");
		return QStringLiteral("<span style='color:#8a93a4'>아직 확인하지 않았습니다</span>");
	};
	auto *dlg = new SettingsDialog(*studio_, std::move(hooks), this);
	dlg->setAttribute(Qt::WA_DeleteOnClose);
	dlg->showTab(tab);
	const auto changed = [this]() {
		applyPrefs();
		applyExternalSettings();
		startWeb();
		QTimer::singleShot(0, this, &MainWindow::applyVideoSettings); // 창이 닫힌 뒤
	};
	connect(dlg, &SettingsDialog::replaced, this, changed);
	connect(dlg, &QDialog::accepted, this, [this, changed]() {
		changed();
		setModified(true);
	});
	dlg->setWindowModality(Qt::ApplicationModal); // open()은 맥에서 제목 없는 시트가 된다
	dlg->show();
}

void MainWindow::fillFormatMenu()
{
	QMenu *menu = statusBar_->formatMenu();
	menu->clear();
	const core::VideoSettings now = core::VideoSettings::current();
	const bool busy = studio_->videoInUse();
	if (busy) {
		menu->addAction(QStringLiteral("Stop Recording, Streaming, MultiCorder, DeckLink and NDI to change"))->setEnabled(false);
		menu->addSeparator();
	}
	for (const auto &[w, h] : formats::kSizes) {
		const bool same = w == now.baseWidth && h == now.baseHeight;
		QMenu *sub = menu->addMenu(formats::sizeText(w, h));
		sub->setEnabled(!busy);
		sub->menuAction()->setCheckable(true);
		sub->menuAction()->setChecked(same);
		bool split = false;
		for (const formats::Rate &f : formats::kRates) {
			core::VideoSettings v;
			if (!formats::make(w, h, f, v))
				continue;
			if (f.interlaced && !std::exchange(split, true))
				sub->addSeparator();
			QAction *a = sub->addAction(QString::fromLatin1(f.label), this, [this, v]() {
				v.save();
				applyVideoSettings();
			});
			a->setCheckable(true);
			a->setChecked(v == now);
		}
	}
	menu->addSeparator();
	menu->addAction(QStringLiteral("Display Settings"), this, [this]() { showSettings(0); });
}

// 프레임 속도만 바뀌면 영상 엔진만 다시 켠다. 크기가 바뀌면 입력의 배치 · 자막 · 슬라이드가 모두 새 크기로
// 다시 만들어지도록 지금 상태를 임시 파일에 담았다가 다시 연다 (프로젝트 파일은 건드리지 않는다)
void MainWindow::applyVideoSettings()
{
	const core::VideoSettings want = core::VideoSettings::load(), now = core::VideoSettings::current();
	if (want == now)
		return;
	const QString title = QStringLiteral("Display Settings");
	if (studio_->videoInUse()) {
		QMessageBox::information(this, title,
					 QStringLiteral("Stop Recording, Streaming, MultiCorder, DeckLink and NDI to change the Master Frame Rate and Output Size.\n"
							"The new values are used the next time the program is started."));
		return;
	}
	const bool reload = (want.baseWidth != now.baseWidth || want.baseHeight != now.baseHeight) && !studio_->inputs().empty();
	const QString copy = QDir(QString::fromStdString(core::logging::configDir())).filePath(QStringLiteral("resize.goyo"));
	const std::string file = QDir::toNativeSeparators(copy).toStdString();
	std::string error;
	if (reload && !studio_->saveProject(file, error)) {
		now.save();
		QMessageBox::warning(this, title, QString::fromStdString(error));
		return;
	}
	if (!core::ObsCore::applyVideo(want, error)) {
		now.save();
		QFile::remove(copy);
		QMessageBox::warning(this, title, QStringLiteral("Unable to change the Output Size and Master Frame Rate.\n%1").arg(QString::fromStdString(error)));
		return;
	}
	if (reload) {
		const bool modified = modified_;
		loading_ = true;
		const bool ok = studio_->loadProject(file, error);
		loading_ = false;
		setModified(modified);
		restoreMissingSlides();
		if (!ok) { // 파일은 지우지 않고 남겨 둔다
			QMessageBox::warning(this, title, QString::fromStdString(error));
			return;
		}
		QFile::remove(copy);
		QFile::remove(copy + QStringLiteral(".bak"));
	}
	studio_->frameRateChanged();
	for (const auto &in : studio_->inputs())
		in->applyDeinterlace(); // 50 이상이면 필드마다 한 장
	perf_->reset();
	statusBar_->update(perf_->sample());
	blog(LOG_INFO, "[display] %ux%u %s 로 바꿈", want.baseWidth, want.baseHeight, want.label().c_str());
}

// 웹 컨트롤러를 설정대로 켜거나 끈다 (자동 시험 중에는 켜지 않음)
void MainWindow::startWeb()
{
	if (!prefs::flag(prefs::kWebEnabled) || testMode_) {
		web_->stop();
		return;
	}
	QString error;
	if (!web_->start(prefs::value("web/port", 8088).toInt(), prefs::value("web/user", QStringLiteral("admin")).toString(), error))
		QMessageBox::warning(this, QStringLiteral("Web Controller"), QStringLiteral("Unable to start the Web Controller.\n%1").arg(error));
}

void MainWindow::setBasic(bool on)
{
	basic_ = on;
	preview_->setVisible(!on);
	transitions_->setVisible(!on);
	studio_->setDirectMode(on);
	updateRowHeights();
}

namespace {
QString lastPresetPath()
{
	return QDir(QString::fromStdString(core::logging::configDir()))
		.filePath(QStringLiteral("last.") + QLatin1String(core::Studio::kProjectExtension));
}
} // namespace

// vMix Last: 지금 프로젝트를 따로 1분마다, 그리고 끝낼 때 저장해 둔다
void MainWindow::saveLast()
{
	if (studio_->inputs().empty() || loading_ || soak_ || testMode_)
		return;
	std::string error;
	if (!studio_->saveProject(QDir::toNativeSeparators(lastPresetPath()).toStdString(), error))
		blog(LOG_WARNING, "[last] 자동 저장 실패: %s", error.c_str());
}

void MainWindow::openLast()
{
	const QString path = lastPresetPath();
	if (!QFileInfo::exists(path)) {
		QMessageBox::information(this, QStringLiteral("Last"), QStringLiteral("There is no automatically saved preset yet."));
		return;
	}
	// 열려 있는 것이 저장되지 않았으면 먼저 묻는다. 그 사이 자동 저장이 덮지 않게 복사본을 연다
	const QString copy = path + QStringLiteral(".open");
	QFile::remove(copy);
	if (!QFile::copy(path, copy) || !maybeSave())
		return;
	const QString before = projectPath_;
	if (openProjectFile(copy)) {
		// 저장 파일이 아니므로 새 프로젝트로 다룬다
		QStringList recent = QSettings().value(QLatin1String(kRecentKey)).toStringList();
		recent.removeAll(QFileInfo(copy).absoluteFilePath());
		QSettings().setValue(QLatin1String(kRecentKey), recent);
		topBar_->setRecentProjects(recent);
		projectPath_.clear();
		setModified(true);
	} else {
		projectPath_ = before;
	}
	QFile::remove(copy);
}

void MainWindow::updateAlerts()
{
	// vMix Alerts: 하나만 보인다 (소리 → FTB → 녹화 안 함)
	core::Outputs &out = studio_->outputs();
	QString text;
	const bool loud = studio_->audio().takeAlertPeak() >= float(prefs::value("alerts/volumeDb", -20).toInt());
	quietSeconds_ = loud ? 0 : quietSeconds_ + 1;
	if (prefs::flag(prefs::kAlertVolume) && quietSeconds_ >= prefs::value("alerts/volumeSeconds", 5).toInt())
		text = QStringLiteral("LOW VOLUME");
	else if (prefs::flag(prefs::kAlertFtb) && studio_->switcher().isBlack())
		text = QStringLiteral("FADE TO BLACK");
	else if (prefs::flag(prefs::kAlertRecording) && !out.isRecording())
		text = QStringLiteral("NO RECORDING");
	program_->setAlert(text);
}

// 앱 설정이 바뀐 뒤 화면에 반영
void MainWindow::applyPrefs()
{
	qApp->setStyleSheet(theme::styleSheet() + prefs::colourStyle());
	transitions_->applyPrefs();
	inputs_->applyPrefs();
	mixer_->setFilter(prefs::flag(prefs::kMixerCategory)
				  ? std::function<bool(const core::Input *)>([this](const core::Input *in) { return inputs_->matchesFilter(in); })
				  : nullptr);
	core::Studio::InputDefaults d;
	d.buses = uint32_t(prefs::value("options/defaultBus", core::Input::BusMaster).toInt());
	d.autoMix = prefs::flag(prefs::kAutoMix);
	d.soloPfl = prefs::flag(prefs::kSoloPfl);
	d.delayMs = std::clamp(prefs::value("options/inputDelay", 0).toInt(), 0, 1000);
	studio_->setInputDefaults(d);
	onSwitcherChanged();
	updateRowHeights();
}

void MainWindow::changeInput(core::Input *input)
{
	if (!input)
		return;
	if (input->kind() == core::Input::Kind::Template) {
		editTitle(input);
		return;
	}
	if (input->isSlideshow()) {
		openSlideshowDialog(input);
		return;
	}
	if (input->kind() == core::Input::Kind::Camera) {
		CameraDialog dlg(*studio_, input, this);
		if (dlg.exec() == QDialog::Accepted)
			setModified(true);
		return;
	}
	if (input->isList()) {
		QStringList files;
		for (const std::string &f : input->listFiles())
			files << QString::fromStdString(f);
		bool loop = input->isLooping();
		if (!AddInputDialog::editList(files, loop, this))
			return;
		std::vector<std::string> list;
		for (const QString &f : files)
			list.push_back(f.toStdString());
		input->setListFiles(list);
		input->setLooping(loop);
		setModified(true);
		return;
	}
	PropertiesDialog dlg(*studio_, input, this);
	if (dlg.exec() == QDialog::Accepted) {
		studio_->syncStingers(); // 영상 파일이 바뀌었을 수 있다
		setModified(true);
	}
}

void MainWindow::openSlideshowDialog(core::Input *input)
{
	if (slideshowDialog_ && slideshowDialog_->input() != input)
		delete slideshowDialog_.data();
	if (!slideshowDialog_) {
		slideshowDialog_ = new SlideshowDialog(input, this);
		connect(slideshowDialog_, &SlideshowDialog::edited, this, [this]() {
			inputs_->refreshStates(); // 타일의 Loop 단추
			setModified(true);
		});
	}
	slideshowDialog_->show();
	slideshowDialog_->raise();
	slideshowDialog_->activateWindow();
}

core::Input *MainWindow::slideshowForKeys() const
{
	const core::Switcher &sw = studio_->switcher();
	for (core::Input *in : {sw.program(), sw.preview()})
		if (in && in->isSlideshow())
			return in;
	// 기본배경 위에 PPT를 레이어로 올린 경우: 그 레이어의 발표·사진을 넘긴다
	for (core::Input *in : {sw.program(), sw.preview()})
		if (in)
			for (int i = 0; i < core::picture::kLayerCount; ++i)
				if (const core::Layer &l = in->layer(i); l.input && l.on && l.input->isSlideshow())
					return l.input;
	return nullptr;
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
	// vMix 자물쇠: 이 창의 마우스 · 글쇠를 막는다 (자물쇠 단추만 동작)
	if (locked_ && watched->isWidgetType()) {
		switch (event->type()) {
		case QEvent::MouseButtonPress:
		case QEvent::MouseButtonRelease:
		case QEvent::MouseButtonDblClick:
		case QEvent::Wheel:
		case QEvent::ContextMenu:
		case QEvent::KeyPress:
		case QEvent::ShortcutOverride:
		case QEvent::DragEnter: {
			QWidget *top = static_cast<QWidget *>(watched)->window();
			if ((top == this || top == inputsWindow_ || top == mixerWindow_) && watched != toolbar_->lockButton())
				return true;
			break;
		}
		default:
			break;
		}
	}
	if (event->type() != QEvent::KeyPress || !watched->isWidgetType())
		return QMainWindow::eventFilter(watched, event);
	auto *ke = static_cast<QKeyEvent *>(event);
	const bool plain = !(ke->modifiers() & ~Qt::KeypadModifier);
	// 다음 장: Space · Enter · → · ↓ · Page Down, 앞 장: ← · ↑ · Page Up (PowerPoint 슬라이드 쇼와 같게)
	const int key = ke->key();
	const bool back = key == Qt::Key_Left || key == Qt::Key_Up || key == Qt::Key_PageUp;
	const bool advance = back || key == Qt::Key_Space || key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Right ||
			     key == Qt::Key_Down || key == Qt::Key_PageDown;
	if (!plain || !advance || !studio_ || QApplication::activeModalWidget() || QApplication::activePopupWidget())
		return QMainWindow::eventFilter(watched, event);
	// 칸이 쓰지 않은 글쇠는 부모 위젯으로 다시 오므로, 받은 위젯이 아니라 포커스가 있는 위젯으로 판단한다
	auto *w = static_cast<QWidget *>(watched);
	if (QWidget *focus = w->window()->focusWidget())
		w = focus;
	// 값을 넣는 칸과, 키보드를 웹페이지로 보내는 중인 화면에서는 원래 글쇠대로
	// (슬라이드쇼 설정의 숫자 칸에는 빈칸을 넣을 일이 없으므로 Space는 거기서도 넘긴다)
	const bool numberSpace = ke->key() == Qt::Key_Space && slideshowDialog_ && w->window() == slideshowDialog_.data() &&
				 (qobject_cast<QLineEdit *>(w) || qobject_cast<QAbstractSpinBox *>(w));
	const bool editing = !numberSpace && (qobject_cast<QLineEdit *>(w) || qobject_cast<QAbstractSpinBox *>(w) || qobject_cast<QComboBox *>(w) ||
			     qobject_cast<QTextEdit *>(w) || qobject_cast<QPlainTextEdit *>(w) || qobject_cast<DisplayWidget *>(w) ||
			     // 화살표는 슬라이더 · 목록이 쓰는 글쇠라 거기에 포커스가 있으면 원래대로
			     (key != Qt::Key_Space && key != Qt::Key_Return && key != Qt::Key_Enter &&
			      (qobject_cast<QAbstractSlider *>(w) || qobject_cast<QAbstractItemView *>(w))));
	const bool ours = w->window() == this || w->window() == slideshowDialog_.data() || w->window() == inputsWindow_ ||
			  qobject_cast<ProjectorWindow *>(w->window());
	if (editing || !ours)
		return QMainWindow::eventFilter(watched, event);
	// 설정 창에서는 그 창의 입력을 넘긴다
	core::Input *in = slideshowDialog_ && w->window() == slideshowDialog_.data() ? slideshowDialog_->input() : slideshowForKeys();
	if (!in)
		return QMainWindow::eventFilter(watched, event);
	if (!ke->isAutoRepeat()) {
		if (back)
			in->previousSlide();
		else
			in->nextSlide();
	}
	return true;
}

void MainWindow::openStreamDialog(const QString &channelId)
{
	if (!streamDialog_) {
		streamDialog_ = new StreamDialog(studio_->outputs(), channelId.toStdString(), this);
		connect(streamDialog_, &StreamDialog::edited, this, [this]() {
			mixer_->channelList()->refresh();
			setModified(true);
		});
		connect(streamDialog_, &StreamDialog::statusRequested, this, &MainWindow::openStreamStatus);
	} else {
		streamDialog_->selectChannel(channelId.toStdString());
	}
	streamDialog_->show();
	streamDialog_->raise();
	streamDialog_->activateWindow();
}

void MainWindow::openStreamStatus()
{
	if (!streamStatus_)
		streamStatus_ = new StreamStatusDialog(studio_->outputs(), this);
	streamStatus_->show();
	streamStatus_->raise();
	streamStatus_->activateWindow();
}

void MainWindow::editInputAudio(core::Input *input)
{
	if (!input || !input->hasAudio())
		return;
	// 다른 입력·버스의 창이 열려 있으면 닫고 새로 연다
	if (audioDialog_ && audioDialog_->input() != input)
		delete audioDialog_.data();
	if (!audioDialog_)
		audioDialog_ = new AudioSettingsDialog(*studio_, input, this);
	audioDialog_->show();
	audioDialog_->raise();
	audioDialog_->activateWindow();
}

void MainWindow::editBusAudio(int bus)
{
	if (audioDialog_ && audioDialog_->bus() != bus)
		delete audioDialog_.data();
	if (!audioDialog_)
		audioDialog_ = new AudioSettingsDialog(*studio_, bus, this);
	audioDialog_->show();
	audioDialog_->raise();
	audioDialog_->activateWindow();
}

void MainWindow::openAudioSettingsForTest(int tab)
{
	if (tab >= 10) { // 10 = MASTER, 20 = BUS A … 50 = BUS D, + 탭
		editBusAudio(tab / 10 - 1);
		audioDialog_->showTab(tab % 10);
		return;
	}
	for (const auto &in : studio_->inputs()) {
		if (!in->hasAudio())
			continue;
		editInputAudio(in.get());
		if (audioDialog_)
			audioDialog_->showTab(tab);
		return;
	}
}

// 편집 창을 모두 열고 → 닫았다 다시 열고 → 창을 연 채 순서 바꾸기·빼기·입력 지우기·프로젝트 다시 열기 → 종료 (D-073 시험)
void MainWindow::runPluginEditorTest(int seconds)
{
	const auto openAll = [this]() {
		const auto open = [this](core::PluginChain &chain, const QString &title) {
			for (const auto &item : chain.items())
				if (item->plugin)
					blog(LOG_INFO, "[plugin-test] %s: %s", item->info.name.c_str(),
					     PluginEditor::open(item, title, [this]() { studio_->pluginsChanged(); }, this) ? "열림" : "편집 화면 없음");
		};
		open(studio_->audio().busPlugins(0), QStringLiteral("Master"));
		for (const auto &in : studio_->inputs())
			if (in->plugins())
				open(*in->plugins(), QString::fromStdString(in->name()));
	};
	const auto count = [this](const char *when) {
		blog(LOG_INFO, "[plugin-test] %s: 편집 창 %d개", when, int(findChildren<PluginEditor *>().size()));
	};
	openAll();
	count("열기");
	QTimer::singleShot(seconds * 1000, this, [this, openAll, count]() {
		for (PluginEditor *e : findChildren<PluginEditor *>())
			e->close();
		QTimer::singleShot(500, this, [this, openAll, count]() {
			count("모두 닫은 뒤");
			openAll();
			count("다시 열기");
			core::PluginChain &chain = studio_->audio().busPlugins(0);
			chain.move(0, 1);
			chain.remove(0);
			count("순서 바꾸고 하나 뺀 뒤");
			for (const auto &in : studio_->inputs())
				if (in->plugins() && !in->plugins()->items().empty()) {
					studio_->removeInput(in.get());
					break;
				}
			count("플러그인 있는 입력을 지운 뒤");
			QTimer::singleShot(500, this, [this, openAll, count]() {
				std::string error;
				const bool ok = studio_->loadProject(projectPath_.toStdString(), error);
				count(ok ? "프로젝트 다시 연 뒤" : "프로젝트 열기 실패");
				openAll();
				count("종료 직전");
				updateQuit_ = true; // 저장할지 묻지 않고 닫는다
				QTimer::singleShot(1000, this, [this]() {
					std::string e; // 편집 창에서 바꾼 플러그인 상태가 저장되는지 비교용
					studio_->saveProject((projectPath_ + QStringLiteral(".saved")).toStdString(), e);
					qApp->quit();
				});
			});
		});
	});
}

void MainWindow::removeInput(core::Input *input)
{
	if (!input)
		return;
	if (!prefs::flag(prefs::kConfirmClose)) {
		studio_->removeInput(input);
		return;
	}
	QMessageBox box(QMessageBox::Question, QStringLiteral("Close Input"),
			QStringLiteral("Close input %1 '%2'?")
				.arg(input->number())
				.arg(QString::fromStdString(input->name())),
			QMessageBox::NoButton, this);
	QPushButton *del = box.addButton(QStringLiteral("Delete"), QMessageBox::DestructiveRole);
	box.addButton(QStringLiteral("Cancel"), QMessageBox::RejectRole);
	box.exec();
	if (box.clickedButton() == del)
		studio_->removeInput(input);
}

void MainWindow::renameInput(core::Input *input)
{
	if (!input)
		return;
	bool ok = false;
	const QString name = QInputDialog::getText(this, QStringLiteral("Rename"), QStringLiteral("Input Name"),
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
	const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("Open Preset"), dir, projectFilter());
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
		QMessageBox::warning(this, QStringLiteral("Open Preset"), QString::fromStdString(error));
		return false;
	}
	if (!error.empty())
		QMessageBox::information(this, QStringLiteral("Open Preset"), QString::fromStdString(error));
	projectPath_ = path;
	addRecent(path);
	setModified(false);
	restoreMissingSlides();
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
	QString suggested = dir + QStringLiteral("/New Preset.%1").arg(QLatin1String(core::Studio::kProjectExtension));
	if (!projectPath_.isEmpty())
		suggested = projectPath_;
	QString path = QFileDialog::getSaveFileName(this, QStringLiteral("Save As"), suggested,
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
		QMessageBox::warning(this, QStringLiteral("Save"), QString::fromStdString(error));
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
			QStringLiteral("Save changes to the current preset?"), QMessageBox::NoButton, this);
	QPushButton *save = box.addButton(QStringLiteral("Save"), QMessageBox::AcceptRole);
	QPushButton *discard = box.addButton(QStringLiteral("Don't Save"), QMessageBox::DestructiveRole);
	box.addButton(QStringLiteral("Cancel"), QMessageBox::RejectRole);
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
	const QString name = projectPath_.isEmpty() ? QStringLiteral("New Preset")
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

// ---------------------------------------------------------------- 녹화·송출

namespace {

QString clockText(int64_t startedNs)
{
	if (startedNs <= 0)
		return QStringLiteral("00:00:00");
	const int64_t sec = (int64_t(os_gettime_ns()) - startedNs) / 1000000000;
	return QStringLiteral("%1:%2:%3")
		.arg(sec / 3600, 2, 10, QLatin1Char('0'))
		.arg((sec / 60) % 60, 2, 10, QLatin1Char('0'))
		.arg(sec % 60, 2, 10, QLatin1Char('0'));
}

} // namespace

void MainWindow::openTitleEditorForTest(int seconds)
{
	core::Input *target = nullptr;
	for (const auto &in : studio_->inputs())
		if (!target && in->kind() == Kind::Template)
			target = in.get();
	if (!target) {
		blog(LOG_WARNING, "[test] 자막 입력이 없습니다");
		QApplication::exit(2);
		return;
	}
	auto *editor = new TitleEditor(*studio_, target, this);
	editor->setAttribute(Qt::WA_DeleteOnClose);
	editor->show();
	// 첫 필드 글자를 바꿔 실시간 반영을 확인 (프로그램 오버레이에도 바로 나와야 함)
	QTimer::singleShot(1000, editor, [editor]() {
		const auto edits = editor->findChildren<QLineEdit *>();
		const auto areas = editor->findChildren<QPlainTextEdit *>(); // 직접 만든 자막은 여러 줄 칸
		if (!edits.isEmpty())
			edits.front()->setText(QStringLiteral("실시간으로 바뀐 글자"));
		else if (!areas.isEmpty())
			areas.front()->setPlainText(QStringLiteral("실시간으로\n바뀐 글자"));
		blog(LOG_INFO, "[test] 자막 글자 변경");
	});
	// 템플릿 바꾸기 (장면 다시 만들기) → 스코어
	QTimer::singleShot(2500, editor, [editor]() {
		if (auto *list = editor->findChild<QListWidget *>())
			list->setCurrentRow(3);
		blog(LOG_INFO, "[test] 자막 템플릿 변경");
	});
	QTimer::singleShot(seconds * 1000, this, [this, editor]() {
		editor->reject(); // 취소: 원래 글자로 되돌림
		setModified(false);
		blog(LOG_INFO, "[test] 자막 편집 취소, 종료");
		QApplication::exit(0);
	});
}

void MainWindow::startExternalForTest(int seconds)
{
	core::ExternalOutputs::Settings s = studio_->external().settings();
	s.fullscreenEnabled = true;
	studio_->external().setSettings(s);
	startExternal();
	openProjector(ProjectorWindow::Kind::Preview, nullptr)->move(40, 40);
	std::string error;
	const bool deckLink = studio_->external().startDeckLink(error);
	blog(LOG_INFO, "[test] DeckLink 시작: %s %s", deckLink ? "성공" : "실패", error.c_str());
	error.clear();
	const bool ndiOk = studio_->external().startNdi(error);
	blog(LOG_INFO, "[test] NDI 시작: %s %s", ndiOk ? "성공" : "실패", error.c_str());
	QTimer::singleShot(seconds * 1000, this, [this]() {
		blog(LOG_INFO, "[test] 외부 출력 창 %lld개, 외부 출력 %s", qlonglong(projectors_.size()),
		     externalActive() ? "켜짐" : "꺼짐");
		stopExternal();
		closeAllProjectors();
		blog(LOG_INFO, "[test] 외부 출력 끔: %s", externalActive() ? "켜짐" : "꺼짐");
		setModified(false);
		QApplication::exit(0);
	});
}

void MainWindow::startRecordingForTest(int seconds)
{
	std::string error;
	if (!studio_->outputs().startRecording(error)) {
		blog(LOG_ERROR, "[test] 녹화 시작 실패: %s", error.c_str());
		QApplication::exit(2);
		return;
	}
	QTimer::singleShot(seconds * 1000, this, [this]() {
		studio_->outputs().stopRecording();
		// 녹화 파일이 마무리될 때까지 기다린 뒤 종료
		auto *wait = new QTimer(this);
		wait->setInterval(200);
		connect(wait, &QTimer::timeout, this, [this, wait]() {
			const auto st = studio_->outputs().recordingState();
			if (st == core::Outputs::State::Idle || st == core::Outputs::State::Error) {
				wait->stop();
				setModified(false);
				blog(LOG_INFO, "[test] 녹화 끝: %s", studio_->outputs().recordingPath().c_str());
				QApplication::exit(st == core::Outputs::State::Idle ? 0 : 3);
			}
		});
		wait->start();
	});
}

void MainWindow::startStreamingForTest(int seconds, bool showDialogs)
{
	core::Outputs &out = studio_->outputs();
	// 로컬 서버(127.0.0.1)로 가는 목적지에 키가 없으면 시험 키 "test"를 잠깐 넣고 끝나면 지운다
	auto testIds = std::make_shared<std::vector<std::string>>();
	for (const core::Outputs::Channel &c : out.channels()) {
		if ((c.server.find("127.0.0.1") == std::string::npos && c.preset != "mb1") || out.hasStreamKey(c.id))
			continue;
		std::string e;
		if (out.setStreamKey(c.id, "test", e))
			testIds->push_back(c.id);
	}
	std::string error;
	if (!out.startStreaming(error))
		blog(LOG_ERROR, "[test] 송출 시작 실패: %s", error.c_str());
	if (showDialogs) {
		openStreamDialog(QString());
		openStreamStatus();
		auto *quality = new QualityDialog(out.streamSettings(), QStringLiteral("Streaming Quality - 1"), true,
						  out.inputList ? out.inputList() : std::vector<std::pair<int, std::string>>{}, this);
		quality->setAttribute(Qt::WA_DeleteOnClose);
		quality->show();
		// GOYO_TEST_SHOTS 폴더가 있으면 송출 설정 창을 그림으로 저장 (키 칸 ●●● 확인)
		const QString shots = qEnvironmentVariable("GOYO_TEST_SHOTS");
		if (!shots.isEmpty())
			QTimer::singleShot(3000, this, [this, shots]() {
				if (streamDialog_)
					streamDialog_->grab().save(shots + QStringLiteral("/stream-dialog.png"));
			});
	}
	QTimer::singleShot(seconds * 1000, this, [this, testIds]() {
		core::Outputs &o = studio_->outputs();
		for (const core::Outputs::ChannelStats &cs : o.channelStats())
			blog(LOG_INFO, "[test] 송출 %s: %s, 프레임 %lld, 버림 %lld, %llu 바이트, 재접속 %d", cs.name.c_str(),
			     core::Outputs::stateText(cs.state), (long long)cs.totalFrames, (long long)cs.droppedFrames,
			     (unsigned long long)cs.totalBytes, o.status(cs.id).reconnects);
		o.stopStreaming();
		auto *wait = new QTimer(this);
		wait->setInterval(200);
		connect(wait, &QTimer::timeout, this, [this, wait, testIds]() {
			core::Outputs &o = studio_->outputs();
			if (o.isStreaming())
				return;
			wait->stop();
			for (const std::string &id : *testIds) {
				std::string e;
				o.setStreamKey(id, std::string(), e);
			}
			setModified(false);
			QApplication::exit(0);
		});
		wait->start();
	});
}

void MainWindow::toggleRecording()
{
	core::Outputs &out = studio_->outputs();
	const auto st = out.recordingState();
	if (st == core::Outputs::State::Live || st == core::Outputs::State::Starting ||
	    st == core::Outputs::State::Stopping) {
		if (!prefs::flag(prefs::kConfirmRecord) ||
		    askConfirm(this, QStringLiteral("Record"), QStringLiteral("Stop recording?"), QStringLiteral("Stop Recording")))
			out.stopRecording();
		return;
	}
	std::string error;
	// 출력이 시작하다 실패하면(Error 상태) refreshOutputs가 알리므로 여기서는 그 전 단계의 실패만 알린다
	if (!out.startRecording(error) && out.recordingState() != core::Outputs::State::Error)
		QMessageBox::warning(this, QStringLiteral("Record"), QString::fromStdString(error));
}

void MainWindow::toggleIso()
{
	core::Outputs &out = studio_->outputs();
	const auto st = out.isoState();
	if (st == core::Outputs::State::Live || st == core::Outputs::State::Starting ||
	    st == core::Outputs::State::Stopping) {
		if (!prefs::flag(prefs::kConfirmMultiCorder) ||
		    askConfirm(this, QStringLiteral("MultiCorder"), QStringLiteral("Stop MultiCorder?"), QStringLiteral("Stop")))
			out.stopIso();
		return;
	}
	std::string error;
	const bool started = studio_->startIsoRecording(error);
	if (!started && error.find("MultiCorder settings") != std::string::npos) {
		// 고른 입력이 없으면 바로 고르는 창
		editIsoSettings();
		return;
	}
	if (!error.empty())
		QMessageBox::warning(this, QStringLiteral("MultiCorder"),
				     started ? QStringLiteral("Some inputs could not be recorded.\n\n%1").arg(QString::fromStdString(error))
					     : QString::fromStdString(error));
}

void MainWindow::editIsoSettings()
{
	IsoDialog dialog(*studio_, this);
	connect(&dialog, &IsoDialog::recordSettingsRequested, this, &MainWindow::editRecordSettings);
	if (dialog.exec() == QDialog::Accepted)
		setModified(true);
}

void MainWindow::startIsoForTest(int seconds)
{
	std::string error;
	if (!studio_->startIsoRecording(error)) {
		blog(LOG_ERROR, "[test] 개별 녹화 시작 실패: %s", error.c_str());
		QApplication::exit(2);
		return;
	}
	QTimer::singleShot(seconds * 1000, this, [this]() {
		studio_->outputs().stopIso();
		auto *wait = new QTimer(this);
		wait->setInterval(200);
		connect(wait, &QTimer::timeout, this, [this, wait]() {
			const auto st = studio_->outputs().isoState();
			if (st == core::Outputs::State::Idle || st == core::Outputs::State::Error) {
				wait->stop();
				setModified(false);
				for (const auto &f : studio_->outputs().isoStatus())
					blog(LOG_INFO, "[test] 개별 녹화 끝: %d %s (%s)", f.number, f.path.c_str(),
					     core::Outputs::stateText(f.state));
				QApplication::exit(st == core::Outputs::State::Idle ? 0 : 3);
			}
		});
		wait->start();
	});
}

void MainWindow::toggleStreaming()
{
	// Stream 단추 = 16:9 가로 목적지만 (D-115). 쇼츠(9:16)는 9:16 단추가 따로 켜고 끈다
	core::Outputs &out = studio_->outputs();
	using Group = core::Outputs::Group;
	if (out.isStreaming(Group::Landscape)) {
		if (!prefs::flag(prefs::kConfirmStream) ||
		    askConfirm(this, QStringLiteral("Stream"), QStringLiteral("Stop the 16:9 streams?\nShorts (9:16) keep running; stop them with the 9:16 button."),
			       QStringLiteral("Stop Streaming")))
			out.stopStreaming(Group::Landscape);
		return;
	}
	bool anyLandscape = false;
	for (const auto &c : out.channels())
		anyLandscape = anyLandscape || core::Outputs::inGroup(c, Group::Landscape);
	if (!anyLandscape) {
		openStreamDialog(QStringLiteral("new"));
		return;
	}
	std::string error;
	const bool started = out.startStreaming(error, Group::Landscape);
	if (!error.empty())
		QMessageBox::warning(this, QStringLiteral("Stream"),
				     started ? QStringLiteral("Some destinations could not be started.\n\n%1").arg(QString::fromStdString(error))
					     : QString::fromStdString(error));
}

void MainWindow::editRecordSettings()
{
	RecordSettingsDialog dialog(studio_->outputs(), this);
	if (dialog.exec() == QDialog::Accepted)
		setModified(true);
}

void MainWindow::fillStreamMenu(QMenu *menu)
{
	menu->clear();
	core::Outputs &out = studio_->outputs();
	using State = core::Outputs::State;

	const bool recording = out.isRecording() || out.recordingState() == State::Stopping;
	// vMix 방송 송출 ▾: 모두 시작 / 모두 정지 / 목적지별 시작·정지 / 상태 보기 (D-056)
	// D-115: 가로 · 쇼츠 · 둘 다
	using Group = core::Outputs::Group;
	bool hasL = false, hasV = false;
	for (const auto &c : out.channels()) {
		hasL = hasL || core::Outputs::inGroup(c, Group::Landscape);
		hasV = hasV || core::Outputs::inGroup(c, Group::Vertical);
	}
	const auto starter = [this](Group g) {
		return [this, g]() {
			std::string error;
			const bool started = studio_->outputs().startStreaming(error, g);
			if (g != Group::Landscape)
				studio_->vertical().setEnabled(true);
			if (!error.empty())
				QMessageBox::warning(this, QStringLiteral("Stream"),
						     started ? QStringLiteral("Some destinations could not be started.\n\n%1")
								       .arg(QString::fromStdString(error))
							     : QString::fromStdString(error));
		};
	};
	menu->addAction(QStringLiteral("Start Landscape (16:9)"), this, starter(Group::Landscape))->setEnabled(hasL);
	menu->addAction(QStringLiteral("Start Shorts (9:16)"), this, starter(Group::Vertical))->setEnabled(hasV);
	menu->addAction(QStringLiteral("Start Landscape + Shorts Together"), this, starter(Group::All))->setEnabled(hasL && hasV);
	QAction *stopAll = menu->addAction(QStringLiteral("Stop All Streams (16:9 + 9:16)"), this, [this]() { studio_->outputs().stopStreaming(); });
	stopAll->setEnabled(out.isStreaming());
	menu->addSeparator();
	for (const core::Outputs::Channel &c : out.channels()) {
		const int number = c.slot + 1;
		const core::Outputs::ChannelStatus st = out.status(c.id);
		const bool busy = st.state != State::Idle && st.state != State::Error;
		QAction *a = menu->addAction(QStringLiteral("%1  %2%3 — %4  →  %5")
						     .arg(number)
						     .arg(QString::fromStdString(c.name),
							  c.canvas == "vertical" ? QStringLiteral("  [9:16]") : QString(),
							  QString::fromUtf8(core::Outputs::stateText(st.state)),
							  busy ? QStringLiteral("Stop") : QStringLiteral("Start")));
		a->setCheckable(true);
		a->setChecked(busy);
		const std::string id = c.id;
		connect(a, &QAction::triggered, this, [this, id, busy]() {
			core::Outputs &o = studio_->outputs();
			if (busy) {
				o.stopChannel(id);
				return;
			}
			std::string error;
			if (!o.startChannel(id, error) && !error.empty())
				QMessageBox::warning(this, QStringLiteral("Stream"), QString::fromStdString(error));
		});
	}
	if (!out.channels().empty())
		menu->addSeparator();
	menu->addAction(QStringLiteral("View Status"), this, &MainWindow::openStreamStatus);
	menu->addAction(QStringLiteral("Test Internet Speed…"), this, [this]() { openSpeedTest(0); });
	menu->addAction(QStringLiteral("Streaming Settings"), this, [this]() { openStreamDialog(QString()); });
	menu->addAction(QStringLiteral("View Destinations"), this, [this]() { mixer_->showChannelsTab(); });
	menu->addSeparator();
	menu->addAction(recording ? QStringLiteral("Stop Recording") : QStringLiteral("Start Recording"), this,
			&MainWindow::toggleRecording);
	menu->addAction(out.isIsoRecording() || out.isoState() == State::Stopping ? QStringLiteral("Stop MultiCorder")
										   : QStringLiteral("Start MultiCorder"),
			this, &MainWindow::toggleIso);
	menu->addAction(QStringLiteral("Recording Setup"), this, &MainWindow::editRecordSettings);
	menu->addAction(QStringLiteral("MultiCorder Settings"), this, &MainWindow::editIsoSettings);
	menu->addAction(QStringLiteral("Open Recording Folder"), this, [this]() {
		const QString folder = QString::fromStdString(studio_->outputs().recordFolder());
		QDir().mkpath(folder);
		QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
	});
}

void MainWindow::showVerticalWindow()
{
	if (!verticalWindow_) {
		verticalWindow_ = new VerticalWindow(*studio_, this);
		connect(verticalWindow_, &VerticalWindow::changed, this, [this]() {
			setModified(true);
			refreshVertical();
		});
		connect(verticalWindow_, &VerticalWindow::streamSettingsRequested, this, [this]() { openStreamDialog(QString()); });
		connect(verticalWindow_, &VerticalWindow::addShortsRequested, this, [this]() {
			openStreamDialog(QString());
			if (streamDialog_)
				streamDialog_->selectChannel("newshorts");
		});
		connect(verticalWindow_, &VerticalWindow::destinationsChanged, this, [this]() {
			refreshOutputs();
			refreshVertical();
		});
	}
	verticalWindow_->show();
	verticalWindow_->raise();
	verticalWindow_->activateWindow();
	verticalWindow_->refresh();
}

// 하단 세로 화면 단추와 열린 세로 창 (1초마다 · 바뀐 뒤)
void MainWindow::refreshVertical()
{
	if (!toolbar_)
		return;
	core::Outputs &out = studio_->outputs();
	int live = 0, total = 0;
	bool weak = false;
	int64_t started = 0;
	for (const auto &c : out.channels()) {
		if (c.canvas != "vertical")
			continue;
		++total;
		const auto st = out.status(c.id);
		if (st.state != core::Outputs::State::Idle && st.state != core::Outputs::State::Error) {
			++live;
			weak = weak || st.weak || st.state == core::Outputs::State::Reconnecting;
			if (st.startedNs && (!started || st.startedNs < started))
				started = st.startedNs;
		}
	}
	const bool on = studio_->vertical().enabled();
	QString text = QStringLiteral("9:16  Vertical"), tone;
	QString tip = total ? QStringLiteral("Click to start the vertical (9:16) destinations: %1\nGear: Vertical Canvas settings").arg(total)
			    : QStringLiteral("No 9:16 destination yet. Click (or the gear) to design the vertical screen and add a Shorts destination");
	if (live > 0) {
		tone = weak ? QStringLiteral("weak") : QStringLiteral("live");
		text = QStringLiteral("9:16  %1").arg(started ? clockText(started) : QStringLiteral("LIVE"));
		tip = QStringLiteral("Streaming the vertical screen to %1 destination(s). Click to stop them").arg(live);
	} else if (on) {
		tone = QStringLiteral("on");
		text = QStringLiteral("9:16  Vertical");
	}
	toolbar_->setVerticalState(text, tone, tip);
	if (verticalWindow_ && verticalWindow_->isVisible())
		verticalWindow_->refresh();
}

// 방송 상태 경고 막대 (D-116): 자동 비트레이트가 정한 값보다 15% 넘게 낮추거나, 전송이 밀리거나, 재접속 중이면
// 4초 뒤 모니터 위에 크게 띄운다. 10초 동안 괜찮으면 내린다. 목적지별 실제 전송 평균은 "다음 방송 화질 맞추기"에 쓴다
void MainWindow::updateHealth()
{
	core::Outputs &out = studio_->outputs();
	using State = core::Outputs::State;
	if (!health_) {
		health_ = new QFrame(monitorRow_);
		health_->setObjectName(QStringLiteral("HealthBar"));
		health_->setAttribute(Qt::WA_StyledBackground);
		auto *hl = new QHBoxLayout(health_);
		hl->setContentsMargins(14, 6, 8, 6);
		hl->setSpacing(10);
		healthText_ = new QLabel(health_);
		healthText_->setWordWrap(true);
		hl->addWidget(healthText_, 1);
		auto *fix = new QPushButton(QStringLiteral("Fix Quality for Next Stream"), health_);
		fix->setCursor(Qt::PointingHandCursor);
		fix->setFocusPolicy(Qt::NoFocus);
		connect(fix, &QPushButton::clicked, this, [this]() { openSpeedTest(healthObservedKbps()); });
		hl->addWidget(fix);
		auto *close = new QPushButton(QStringLiteral("Hide"), health_);
		close->setFocusPolicy(Qt::NoFocus);
		close->setToolTip(QStringLiteral("Hide until the connection recovers"));
		connect(close, &QPushButton::clicked, this, [this]() {
			healthDismissed_ = true;
			health_->hide();
		});
		hl->addWidget(close);
		health_->hide();
	}

	const int64_t now = int64_t(os_gettime_ns() / 1000000);
	QStringList parts;
	bool bad = false, lost = false;
	for (const core::Outputs::Channel &c : out.channels()) {
		const core::Outputs::ChannelStatus st = out.status(c.id);
		if (st.state != State::Live && st.state != State::Reconnecting) {
			healthAvg_.erase(c.id);
			continue;
		}
		const QString name = QString::fromStdString(c.name);
		if (st.state == State::Reconnecting) {
			bad = lost = true;
			parts << QStringLiteral("%1 reconnecting").arg(name);
			continue;
		}
		const int audio = out.effectiveQuality(c).audioBitrate;
		const int video = st.videoKbps > 0 ? st.videoKbps : st.targetKbps;
		// 최근 60초 (처음 높은 값이 오래 남지 않게)
		std::deque<int> &recent = healthAvg_[c.id];
		recent.push_back(video + audio);
		if (recent.size() > 60)
			recent.pop_front();
		const bool lowered = st.autoBitrate && st.targetKbps > 0 && st.videoKbps > 0 && st.videoKbps * 100 < st.targetKbps * 85;
		if (lowered || st.weak) {
			bad = true;
			if (lowered)
				parts << QStringLiteral("%1  <b>%2</b> of %3 Mbps")
						 .arg(name)
						 .arg(st.videoKbps / 1000.0, 0, 'f', 1)
						 .arg(st.targetKbps / 1000.0, 0, 'f', 1);
			else
				parts << QStringLiteral("%1 dropping frames").arg(name);
		}
	}

	if (bad) {
		healthOkSince_ = 0;
		if (!healthBadSince_)
			healthBadSince_ = now;
		if (now - healthBadSince_ >= 4000 && !healthDismissed_) {
			const QString tone = lost ? QStringLiteral("#7a1616") : QStringLiteral("#7a4a00");
			const QString edge = lost ? QStringLiteral("#ff5a5a") : QStringLiteral("#ffb454");
			health_->setStyleSheet(QStringLiteral("QFrame#HealthBar{background:%1;border:2px solid %2;border-radius:6px;}"
							      "QLabel{color:#ffffff;font-size:13px;background:transparent;}"
							      "QPushButton{background:rgba(0,0,0,90);color:#ffffff;border:1px solid %2;"
							      "border-radius:4px;padding:5px 12px;font-weight:700;}"
							      "QPushButton:hover{background:rgba(0,0,0,140);}")
						       .arg(tone, edge));
			healthText_->setText((lost ? QStringLiteral("<b>⚠ Connection lost</b> — ")
						   : QStringLiteral("<b>⚠ Internet too slow for the set quality</b> — ")) +
					     parts.join(QStringLiteral("  ·  ")) +
					     (lost ? QString() : QStringLiteral("<br>The stream continues with a softer picture.")));
			health_->setGeometry(0, 0, monitorRow_->width(), 58);
			health_->show();
			health_->raise();
		}
	} else {
		healthBadSince_ = 0;
		if (!healthOkSince_)
			healthOkSince_ = now;
		if (now - healthOkSince_ >= 10000) {
			health_->hide();
			healthDismissed_ = false;
		}
	}
	if (health_->isVisible())
		health_->setGeometry(0, 0, monitorRow_->width(), 58);
	// 하단 Speed Test 단추도 같은 상태 (막대를 숨겨도 남는다)
	if (toolbar_) {
		const bool showBad = bad && healthBadSince_ && now - healthBadSince_ >= 4000;
		if (showBad)
			toolbar_->setSpeedState(lost ? QStringLiteral("Connection Lost") : QStringLiteral("Weak Internet"),
						lost ? QStringLiteral("bad") : QStringLiteral("warn"),
						QStringLiteral("The internet cannot keep up with the set quality. Click to see the recommended quality."));
		else
			toolbar_->setSpeedState(QStringLiteral("Speed Test"), QString(),
						QStringLiteral("Test the upload speed and get the recommended quality for each destination"));
	}
}

double MainWindow::healthObservedKbps() const
{
	double sum = 0;
	for (const auto &[id, recent] : healthAvg_) {
		if (recent.empty())
			continue;
		double s = 0;
		for (int v : recent)
			s += v;
		sum += s / double(recent.size());
	}
	return sum;
}

void MainWindow::openSpeedTest(double observedKbps)
{
	auto *dlg = new SpeedTestDialog(studio_->outputs(), observedKbps, this);
	dlg->setAttribute(Qt::WA_DeleteOnClose);
	connect(dlg, &SpeedTestDialog::applied, this, [this]() {
		refreshOutputs();
		refreshVertical();
	});
	dlg->show();
	// 바로 잰다 (방송 중 관찰값으로 열었거나 송출 중이면 기다린다)
	if (observedKbps <= 0 && !studio_->outputs().isStreaming())
		dlg->startTest();
}

void MainWindow::refreshOutputs()
{
	if (!toolbar_ || !mixer_)
		return;
	core::Outputs &out = studio_->outputs();
	using State = core::Outputs::State;
	mixer_->refreshOutputs();

	// ---- 녹화 버튼 ----
	const State rs = out.recordingState();
	const QString path = QString::fromStdString(out.recordingPath());
	switch (rs) {
	case State::Live:
		toolbar_->setRecordState(QStringLiteral("Recording  %1").arg(clockText(out.recordingStartedNs())),
					 QStringLiteral("live"), QStringLiteral("Click to stop recording\n%1").arg(path));
		break;
	case State::Starting:
		toolbar_->setRecordState(QStringLiteral("Starting"), QStringLiteral("warn"), path);
		break;
	case State::Stopping:
		toolbar_->setRecordState(QStringLiteral("Finishing"), QStringLiteral("warn"), path);
		break;
	default:
		toolbar_->setRecordState(QStringLiteral("Record"), QString(),
					 rs == State::Error ? QStringLiteral("Last recording error: %1")
								      .arg(QString::fromStdString(out.recordingError()))
							    : QStringLiteral("Click to start recording (%1)")
								      .arg(QString::fromStdString(out.recordFolder())));
		break;
	}
	if (rs == State::Error && lastRecordState_ != int(State::Error))
		QTimer::singleShot(0, this, [this]() {
			QMessageBox::warning(this, QStringLiteral("Record"),
					     QStringLiteral("Recording stopped.\n%1")
						     .arg(QString::fromStdString(studio_->outputs().recordingError())));
		});
	if (rs == State::Idle && lastRecordState_ == int(State::Stopping) && !path.isEmpty())
		blog(LOG_INFO, "[record] 저장됨: %s", out.recordingPath().c_str());
	lastRecordState_ = int(rs);

	// ---- 개별 녹화 버튼 (D-048): 녹화 중인 입력 수와 시간 ----
	{
		const State is = out.isoState();
		const auto files = out.isoStatus();
		int recording = 0;
		QStringList names;
		for (const auto &f : files)
			if (f.state == State::Live) {
				++recording;
				names << (f.number ? QStringLiteral("%1 ").arg(f.number) : QString()) + QString::fromStdString(f.name);
			}
		int chosen = out.isoSettings().output ? 1 : 0;
		for (const auto &in : studio_->inputs())
			if (in->isIso())
				++chosen;
		switch (is) {
		case State::Live:
			toolbar_->setIsoState(QStringLiteral("MultiCorder %1  %2").arg(recording).arg(clockText(out.isoStartedNs())),
					      QStringLiteral("live"),
					      QStringLiteral("Click to stop MultiCorder\n%1").arg(names.join(QLatin1Char('\n'))));
			break;
		case State::Starting:
			toolbar_->setIsoState(QStringLiteral("Starting"), QStringLiteral("warn"), QString());
			break;
		case State::Stopping:
			toolbar_->setIsoState(QStringLiteral("Finishing"), QStringLiteral("warn"), QString());
			break;
		default:
			toolbar_->setIsoState(QStringLiteral("MultiCorder"), QString(),
					      is == State::Error ? QStringLiteral("Last MultiCorder error:\n%1")
									   .arg(QString::fromStdString(out.isoError()))
					      : chosen ? QStringLiteral("Click to record the %1 selected input(s) separately (%2)")
								 .arg(chosen)
								 .arg(QString::fromStdString(out.isoFolder()))
						       : QStringLiteral("Select the inputs to record with the gear button"));
			break;
		}
		// 녹화 도중 오류로 멈춘 입력이 생기면 알린다 (시작 전 실패는 toggleIso가 알림)
		if (is == State::Error && lastIsoState_ == int(State::Live))
			QTimer::singleShot(0, this, [this]() {
				QMessageBox::warning(this, QStringLiteral("MultiCorder"),
						     QStringLiteral("MultiCorder stopped.\n%1")
							     .arg(QString::fromStdString(studio_->outputs().isoError())));
			});
		lastIsoState_ = int(is);
	}

	// ---- 방송 송출 버튼: 16:9 목적지만 센다 (D-115, 쇼츠는 9:16 단추). 재접속 중이면 주황 ----
	int live = 0, busy = 0, reconnecting = 0, weak = 0, lowKbps = 0, landscapeCount = 0;
	int64_t since = 0, anySince = 0;
	for (const core::Outputs::Channel &c : out.channels()) {
		const core::Outputs::ChannelStatus st = out.status(c.id);
		if (st.state == State::Live && (!anySince || (st.startedNs && st.startedNs < anySince)))
			anySince = st.startedNs;
		if (c.canvas == "vertical")
			continue;
		++landscapeCount;
		if (st.state == State::Live) {
			++live;
			if (st.weak)
				++weak;
			if (st.autoBitrate && st.videoKbps < st.targetKbps * 95 / 100 && (!lowKbps || st.videoKbps < lowKbps))
				lowKbps = st.videoKbps; // 자동 비트레이트가 낮춘 값 (D-112)
			if (!since || (st.startedNs && st.startedNs < since))
				since = st.startedNs;
		}
		if (st.state == State::Reconnecting)
			++reconnecting;
		if (st.state != State::Idle && st.state != State::Error)
			++busy;
	}
	// 전환 패널 아래 ON AIR 송출 시간 (D-053). 재접속 중에도 송출은 이어지는 중으로 본다
	transitions_->setOnAir(out.isStreaming() && anySince, anySince);
	if (busy == 0) {
		toolbar_->setStreamState(QStringLiteral("Stream"), QString(),
					 !landscapeCount ? QStringLiteral("Click to add a 16:9 streaming destination")
							 : QStringLiteral("Click to start the 16:9 (landscape) destinations.\nShorts (9:16) start with the 9:16 button."));
	} else if (reconnecting > 0) {
		toolbar_->setStreamState(QStringLiteral("Reconnecting (%1/%2)").arg(live).arg(busy), QStringLiteral("warn"),
					 QStringLiteral("Reconnecting dropped destinations"));
	} else if (live > 0 && weak > 0) {
		// 신호 약함 (D-110): 송출은 되지만 인터넷 전송이 밀린다 → 빨강 대신 주황
		toolbar_->setStreamState(lowKbps ? QStringLiteral("Weak Signal  %1  %2 Mbps").arg(clockText(since)).arg(lowKbps / 1000.0, 0, 'f', 1)
						 : QStringLiteral("Weak Signal  %1  (%2)").arg(clockText(since)).arg(live),
					 QStringLiteral("weak"),
					 QStringLiteral("Streaming, but the connection is slow: frames are being dropped.\nLower the bitrate or check the network.\nClick to stop the 16:9 streams"));
	} else if (live > 0) {
		toolbar_->setStreamState(QStringLiteral("Streaming  %1  (%2)").arg(clockText(since)).arg(live),
					 QStringLiteral("live"), QStringLiteral("Click to stop the 16:9 streams (Shorts keep running)"));
	} else {
		toolbar_->setStreamState(QStringLiteral("Connecting"), QStringLiteral("warn"), QString());
	}
	// 목적지 1~4 단추 (D-057): 채워진 자리만 보이고, 색 = 상태
	QStringList states, tips;
	for (int i = 0; i < core::Outputs::kMaxChannels; ++i) {
		const core::Outputs::Channel *c = out.channelAt(i);
		if (!c || c->canvas == "vertical") { // 쇼츠 목적지는 9:16 단추 쪽
			states << QString();
			tips << QString();
			continue;
		}
		const core::Outputs::ChannelStatus st = out.status(c->id);
		const bool on = st.state != State::Idle && st.state != State::Error;
		states << (st.state == State::Live && st.weak ? QStringLiteral("weak")
			   : st.state == State::Live           ? QStringLiteral("live")
			   : st.state == State::Error         ? QStringLiteral("error")
			   : on                               ? QStringLiteral("warn")
							      : QStringLiteral("idle"));
		tips << QStringLiteral("%1 %2 - %3\nClick to %4 this destination only")
				.arg(i + 1)
				.arg(QString::fromStdString(c->name), QString::fromUtf8(core::Outputs::stateText(st.state)),
				     on ? QStringLiteral("Stop") : QStringLiteral("Start"));
	}
	toolbar_->setStreamDestinations(states, tips);
}

void MainWindow::toggleStreamDestination(int slot)
{
	core::Outputs &out = studio_->outputs();
	const core::Outputs::Channel *c = out.channelAt(slot);
	if (!c) {
		openStreamDialog(QStringLiteral("new"));
		return;
	}
	const auto st = out.status(c->id).state;
	if (st != core::Outputs::State::Idle && st != core::Outputs::State::Error) {
		out.stopChannel(c->id);
		return;
	}
	std::string error;
	if (!out.startChannel(c->id, error) && !error.empty())
		QMessageBox::warning(this, QStringLiteral("Stream"), QString::fromStdString(error));
}

// ---------------------------------------------------------------- 외부 출력 (7단계, D-028)

bool MainWindow::externalActive() const
{
	return externalProjector_ || studio_->external().deckLinkActive() || studio_->external().ndiActive();
}

QScreen *MainWindow::externalScreen() const
{
	const QString name = QString::fromStdString(studio_->external().settings().screenName);
	const QList<QScreen *> screens = QGuiApplication::screens();
	if (!name.isEmpty()) {
		for (QScreen *s : screens)
			if (s->name() == name)
				return s;
	}
	// 자동: 이 창이 있는 화면이 아닌 첫 화면 (운영 화면을 덮지 않게)
	QScreen *mine = screen();
	for (QScreen *s : screens)
		if (s != mine)
			return s;
	return nullptr;
}

// Fullscreen 출력에 보여 줄 화면 (설정)
ProjectorWindow::Kind MainWindow::externalKind() const
{
	using Source = core::ExternalOutputs::Source;
	switch (studio_->external().settings().fullscreenSource) {
	case Source::Preview:
		return ProjectorWindow::Kind::Preview;
	case Source::MultiView:
		return ProjectorWindow::Kind::MultiView;
	case Source::MultiView2:
		return ProjectorWindow::Kind::MultiView2;
	case Source::Input:
		return ProjectorWindow::Kind::Input;
	case Source::Output:
		break;
	}
	return ProjectorWindow::Kind::Program;
}

core::Input *MainWindow::externalInput() const
{
	return externalKind() == ProjectorWindow::Kind::Input ? studio_->external().settings().fullscreenInput : nullptr;
}

void MainWindow::tickMultiViews()
{
	// 버스 최대값은 읽으면 지워지므로 한 번만 읽어 모든 창에 나눠 준다
	core::MultiView::Buses buses;
	bool read = false;
	for (const auto &p : projectors_) {
		if (!p || !p->multiView())
			continue;
		for (int i = 0; !read && i < core::AudioMixer::kBusCount; ++i)
			studio_->audio().takeBusPeaks(i, buses[size_t(i)].left, buses[size_t(i)].right, 2);
		read = true;
		p->multiView()->update(buses, prefs::previewColour().rgb() & 0xFFFFFF, prefs::outputColour().rgb() & 0xFFFFFF);
	}
}

ProjectorWindow *MainWindow::openProjector(ProjectorWindow::Kind kind, QScreen *screen, core::Input *input)
{
	// 같은 화면에 이미 전체화면 창이 있으면 그 창을 닫고 새로 띄운다 (한 화면 = 창 하나)
	if (screen) {
		for (const auto &p : projectors_)
			if (p && p->targetScreen() == screen)
				p->close();
	}
	auto *w = new ProjectorWindow(*studio_, kind, screen, input);
	projectors_.append(w);
	connect(w, &ProjectorWindow::closed, this, [this, w]() {
		projectors_.removeAll(w);
		if (externalProjector_ == w)
			externalProjector_ = nullptr;
		refreshExternal();
	});
	blog(LOG_INFO, "[external] 외부 모니터 창: %s, %s", ProjectorWindow::kindName(kind).toUtf8().constData(),
	     screen ? ProjectorWindow::screenLabel(screen).toUtf8().constData() : "창");
	return w;
}

void MainWindow::closeAllProjectors()
{
	const auto list = projectors_;
	projectors_.clear();
	externalProjector_ = nullptr;
	for (const auto &p : list)
		delete p.data();
}

void MainWindow::addMixProjectors(QMenu *menu, const QString &prefix)
{
	for (const auto &in : studio_->inputs()) {
		if (!in->mixer())
			continue;
		QString name = QString::fromStdString(in->name());
		name.replace(QLatin1Char('&'), QLatin1String("&&"));
		fillProjectorMenu(menu->addMenu(prefix + name), ProjectorWindow::Kind::Input, in.get());
	}
}

void MainWindow::fillProjectorMenu(QMenu *menu, ProjectorWindow::Kind kind, core::Input *input)
{
	const QList<QScreen *> screens = QGuiApplication::screens();
	for (QScreen *s : screens) {
		QString label = QStringLiteral("Fullscreen: %1").arg(ProjectorWindow::screenLabel(s));
		if (s == screen())
			label += QStringLiteral(" - display of this window");
		menu->addAction(label, this, [this, kind, s, input]() { openProjector(kind, s, input); });
	}
	menu->addAction(QStringLiteral("Open in Window"), this, [this, kind, input]() { openProjector(kind, nullptr, input); });
	bool any = false;
	for (const auto &p : projectors_)
		any = any || (p && p->kind() == kind && p->input() == input);
	if (any) {
		menu->addSeparator();
		menu->addAction(QStringLiteral("Close All %1 Windows")
					.arg(input ? QString::fromStdString(input->name()) : ProjectorWindow::kindName(kind)),
				this, [this, kind, input]() {
					const auto list = projectors_;
					for (const auto &p : list)
						if (p && p->kind() == kind && p->input() == input)
							p->close();
				});
	}
}

void MainWindow::toggleExternal()
{
	if (!externalActive())
		startExternal();
	else if (!prefs::flag(prefs::kConfirmExternal) ||
		 askConfirm(this, QStringLiteral("External"), QStringLiteral("Stop External Output?"), QStringLiteral("Stop")))
		stopExternal();
}

void MainWindow::startExternal()
{
	const core::ExternalOutputs::Settings &s = studio_->external().settings();
	if (!s.fullscreenEnabled && !s.deckLinkEnabled && !s.deckLink2.enabled && !s.ndiEnabled) {
		QMessageBox::information(this, QStringLiteral("External"),
					 QStringLiteral("No external outputs are enabled. Select them in the External Output settings."));
		editExternalSettings();
		return;
	}
	if (s.fullscreenEnabled && !externalProjector_)
		externalProjector_ = openProjector(externalKind(), externalScreen(), externalInput());
	if ((s.deckLinkEnabled || s.deckLink2.enabled) && !studio_->external().deckLinkActive()) {
		std::string error;
		if (!studio_->external().startDeckLink(error))
			QMessageBox::warning(this, QStringLiteral("External"),
					     QStringLiteral("Unable to start the DeckLink output.\n%1").arg(QString::fromStdString(error)));
	}
	if (s.ndiEnabled && !studio_->external().ndiActive()) {
		std::string error;
		if (!studio_->external().startNdi(error))
			QMessageBox::warning(this, QStringLiteral("External"),
					     QStringLiteral("Unable to start the NDI output.\n%1").arg(QString::fromStdString(error)));
	}
	// 전체화면 창이 앞으로 나와도 조작은 이 창에서 계속하게
	activateWindow();
	refreshExternal();
}

void MainWindow::stopExternal()
{
	if (externalProjector_)
		externalProjector_->close();
	studio_->external().stopDeckLink();
	studio_->external().stopNdi();
	refreshExternal();
}

void MainWindow::editExternalSettings()
{
	ExternalOutputDialog dialog(*studio_, this);
	if (dialog.exec() == QDialog::Accepted) {
		setModified(true);
		applyExternalSettings();
	}
}

void MainWindow::applyExternalSettings()
{
	for (const auto &p : projectors_)
		if (p)
			p->setKind(p->kind(), p->input());
	// 켜져 있는 전체화면 출력은 바뀐 화면으로 옮긴다
	const core::ExternalOutputs::Settings &s = studio_->external().settings();
	if (externalProjector_) {
		externalProjector_->setKind(externalKind(), externalInput());
		if (!s.fullscreenEnabled) {
			externalProjector_->close();
		} else if (QScreen *target = externalScreen(); target && target != externalProjector_->targetScreen()) {
			externalProjector_->showOnScreen(target);
		}
	}
	refreshExternal();
}

void MainWindow::fillExternalMenu(QMenu *menu)
{
	menu->clear();
	core::ExternalOutputs &ext = studio_->external();
	const core::ExternalOutputs::Settings &s = ext.settings();
	menu->addAction(externalActive() ? QStringLiteral("Stop External") : QStringLiteral("Start External"), this,
			&MainWindow::toggleExternal);
	menu->addSeparator();

	// 출력별 켜기·끄기
	QScreen *target = externalScreen();
	QAction *fs = menu->addAction(
		QStringLiteral("Fullscreen - %1 - %2")
			.arg(ProjectorWindow::kindName(externalKind()), target ? ProjectorWindow::screenLabel(target) : QStringLiteral("no second display (window)")),
		this, [this]() {
			if (externalProjector_)
				externalProjector_->close();
			else
				externalProjector_ = openProjector(externalKind(), externalScreen(), externalInput());
			refreshExternal();
		});
	fs->setCheckable(true);
	fs->setChecked(externalProjector_ != nullptr);

	const bool deckLinkReady = core::ExternalOutputs::deckLinkAvailable() && (!s.deviceHash.empty() || !s.deckLink2.deviceHash.empty());
	// 무엇을 내보내는지 함께 (D-118): "DeckLink - 장치 (Master) + 장치 (Clean)"
	const auto fromText = [](const core::ExternalOutputs::From &f) {
		return f.clean ? QStringLiteral("Clean") : f.onInput ? QStringLiteral("Input") : QStringLiteral("Master");
	};
	QString dlText;
	if (s.deckLinkEnabled || !s.deckLink2.enabled)
		dlText = QStringLiteral("%1 (%2)").arg(QString::fromStdString(s.deviceName), fromText(s.deckLinkFrom));
	if (s.deckLink2.enabled)
		dlText += (dlText.isEmpty() ? QString() : QStringLiteral(" + ")) +
			  QStringLiteral("%1 (%2)").arg(QString::fromStdString(s.deckLink2.deviceName), fromText(s.deckLink2.from));
	QAction *dl = menu->addAction(
		deckLinkReady ? QStringLiteral("DeckLink - %1").arg(dlText)
			      : QStringLiteral("DeckLink (setup required)"),
		this, [this]() {
			core::ExternalOutputs &e = studio_->external();
			if (e.deckLinkActive()) {
				e.stopDeckLink();
				return;
			}
			std::string error;
			if (!e.startDeckLink(error))
				QMessageBox::warning(this, QStringLiteral("External"),
						     QStringLiteral("Unable to start the DeckLink output.\n%1")
							     .arg(QString::fromStdString(error)));
		});
	dl->setCheckable(true);
	dl->setChecked(ext.deckLinkActive());
	dl->setEnabled(deckLinkReady || ext.deckLinkActive());

	const bool ndiReady = core::ExternalOutputs::ndiAvailable();
	QAction *nd = menu->addAction(ndiReady ? QStringLiteral("NDI - %1").arg(QString::fromStdString(s.ndiName))
					       : QStringLiteral("NDI (NDI runtime required)"),
				      this, [this]() {
					      core::ExternalOutputs &e = studio_->external();
					      if (e.ndiActive()) {
						      e.stopNdi();
						      return;
					      }
					      std::string error;
					      if (!e.startNdi(error))
						      QMessageBox::warning(this, QStringLiteral("External"),
									   QStringLiteral("Unable to start the NDI output.\n%1")
										   .arg(QString::fromStdString(error)));
				      });
	nd->setCheckable(true);
	nd->setChecked(ext.ndiActive());
	nd->setEnabled(ndiReady || ext.ndiActive());

	menu->addSeparator();
	using Kind = ProjectorWindow::Kind;
	for (Kind kind : {Kind::Program, Kind::Preview, Kind::MultiView, Kind::MultiView2})
		fillProjectorMenu(menu->addMenu(QStringLiteral("Show %1").arg(ProjectorWindow::kindName(kind))), kind);
	addMixProjectors(menu, QStringLiteral("Show "));
	menu->addSeparator();
	menu->addAction(QStringLiteral("External Output"), this, &MainWindow::editExternalSettings);
}

void MainWindow::refreshExternal()
{
	if (!toolbar_)
		return;
	core::ExternalOutputs &ext = studio_->external();
	QStringList parts;
	if (externalProjector_)
		parts << (externalProjector_->targetScreen()
				  ? QStringLiteral("Fullscreen %1").arg(ProjectorWindow::screenLabel(externalProjector_->targetScreen()))
				  : QStringLiteral("Window"));
	if (ext.deckLinkActive(0))
		parts << QStringLiteral("DeckLink %1").arg(QString::fromStdString(ext.settings().deviceName));
	if (ext.deckLinkActive(1))
		parts << QStringLiteral("DeckLink %1").arg(QString::fromStdString(ext.settings().deckLink2.deviceName));
	if (ext.ndiActive())
		parts << QStringLiteral("NDI %1").arg(QString::fromStdString(ext.settings().ndiName));
	if (parts.isEmpty()) {
		QString tip = QStringLiteral("Click to start External Output");
		if (!ext.deckLinkError().empty())
			tip += QStringLiteral("\nLast DeckLink error: %1").arg(QString::fromStdString(ext.deckLinkError()));
		if (!ext.ndiError().empty())
			tip += QStringLiteral("\nLast NDI error: %1").arg(QString::fromStdString(ext.ndiError()));
		toolbar_->setExternalState(QStringLiteral("External"), QString(), tip);
	} else {
		toolbar_->setExternalState(QStringLiteral("External"), QStringLiteral("live"),
					   QStringLiteral("Click to stop\n%1").arg(parts.join(QStringLiteral("\n"))));
	}
}

// ---------------------------------------------------------------- 자막 템플릿 (8단계, D-030)

void MainWindow::editTitle(core::Input *input)
{
	if (!input)
		return;
	TitleEditor editor(*studio_, input, this);
	if (editor.exec() == QDialog::Accepted)
		setModified(true);
}

void MainWindow::fillTitleMenu(QMenu *menu)
{
	menu->clear();
	bool any = false;
	for (const auto &in : studio_->inputs()) {
		if (in->kind() != Kind::Template)
			continue;
		any = true;
		core::Input *input = in.get();
		menu->addAction(QStringLiteral("Edit %1  %2").arg(input->number()).arg(QString::fromStdString(input->name())),
				this, [this, input]() { editTitle(input); });
	}
	if (any)
		menu->addSeparator();
	menu->addAction(QStringLiteral("New Title"), this, [this]() { addInput(int(Kind::Template)); });
}

// ---- 플레이리스트 (9단계, D-031) ----

void MainWindow::togglePlaylist()
{
	core::Playlist &p = studio_->playlist();
	if (p.isRunning()) {
		p.stop();
		return;
	}
	if (p.entries().empty()) {
		showPlaylistWindow(); // 항목이 없으면 창에서 먼저 항목을 넣게
		return;
	}
	p.start();
}

void MainWindow::showPlaylistWindow()
{
	if (!playlistWindow_) {
		playlistWindow_ = new PlaylistWindow(*studio_, this);
		playlistWindow_->setModal(false);
		connect(playlistWindow_, &PlaylistWindow::edited, this, [this]() {
			if (!loading_)
				setModified(true);
		});
	}
	playlistWindow_->refresh();
	playlistWindow_->show();
	playlistWindow_->raise();
	playlistWindow_->activateWindow();
}

void MainWindow::refreshPlaylist()
{
	const core::Playlist &p = studio_->playlist();
	const bool running = p.isRunning();
	if (running) {
		const int i = p.currentIndex();
		toolbar_->setPlaylistState(QStringLiteral("PlayList %1/%2").arg(i + 1).arg(p.entries().size()),
					   QStringLiteral("live"), QStringLiteral("Click to stop. Gear: PlayList window"));
	} else {
		toolbar_->setPlaylistState(QStringLiteral("PlayList"), QString(),
					   p.entries().empty() ? QStringLiteral("The PlayList is empty. Gear: PlayList window")
							       : QStringLiteral("Click to start from the beginning. Gear: PlayList window"));
	}
	if (playlistWindow_)
		playlistWindow_->refresh();
}

void MainWindow::runPlaylistForTest(int seconds)
{
	// 프로젝트에 플레이리스트가 없으면 입력을 순서대로 넣는다: 미디어는 끝까지, 나머지는 3초, 효과는 FADE·CUT 번갈아
	if (studio_->playlist().entries().empty()) {
		std::vector<core::Playlist::Entry> entries;
		int k = 0;
		for (const auto &in : studio_->inputs()) {
			core::Playlist::Entry e;
			e.input = in.get();
			e.durationMs = 3000;
			e.effect = (k++ % 2 == 0) ? core::Switcher::Effect::Fade : core::Switcher::Effect::Cut;
			entries.push_back(e);
		}
		studio_->playlist().setEntries(std::move(entries));
		studio_->playlist().setLoop(true);
	}
	blog(LOG_INFO, "[test] 플레이리스트 항목 %zu개%s", studio_->playlist().entries().size(),
	     studio_->playlist().loop() ? " (반복)" : "");
	showPlaylistWindow();
	playlistWindow_->move(60, 60);
	std::string error;
	if (!studio_->outputs().startRecording(error))
		blog(LOG_WARNING, "[test] 녹화 시작 실패: %s", error.c_str());
	studio_->playlist().start(0);
	QTimer::singleShot(seconds * 1000, this, [this]() {
		blog(LOG_INFO, "[test] 플레이리스트 %s, 지금 항목 %d", studio_->playlist().isRunning() ? "진행 중" : "정지",
		     studio_->playlist().currentIndex() + 1);
		studio_->playlist().stop();
		studio_->outputs().stopRecording();
		auto *wait = new QTimer(this);
		wait->setInterval(200);
		connect(wait, &QTimer::timeout, this, [this, wait]() {
			const auto st = studio_->outputs().recordingState();
			if (st == core::Outputs::State::Idle || st == core::Outputs::State::Error) {
				wait->stop();
				blog(LOG_INFO, "[test] 녹화 끝: %s", studio_->outputs().recordingPath().c_str());
				setModified(false);
				QApplication::exit(0);
			}
		});
		wait->start();
	});
}

// ---- 매크로 (10단계, D-032) ----

void MainWindow::showMacroWindow()
{
	if (!macroWindow_) {
		macroWindow_ = new MacroWindow(*studio_, this);
		macroWindow_->setModal(false);
		connect(macroWindow_, &MacroWindow::edited, this, [this]() {
			if (!loading_)
				setModified(true);
		});
	}
	macroWindow_->refresh();
	macroWindow_->show();
	macroWindow_->raise();
	macroWindow_->activateWindow();
}

void MainWindow::fillMacroMenu(QMenu *menu)
{
	menu->clear();
	core::Macros &macros = studio_->macros();
	for (const core::Macros::Macro &m : macros.macros()) {
		const int id = m.id;
		const bool running = macros.isRunning(id);
		QAction *a = menu->addAction(
			(running ? QStringLiteral("■ %1 (stop)") : QStringLiteral("▶ %1")).arg(QString::fromStdString(m.name)), this,
			[this, id, running]() {
				if (running)
					studio_->macros().stop(id);
				else
					studio_->macros().run(id);
			});
		// 메뉴에 단축키를 보여 주기만 한다 (실제 단축키는 QShortcut: 메뉴 막대가 없는 OS에서도 동작)
		const QKeySequence key = QKeySequence::fromString(QString::fromStdString(m.shortcut), QKeySequence::PortableText);
		if (!key.isEmpty())
			a->setText(a->text() + QStringLiteral("\t") + key.toString(QKeySequence::NativeText));
	}
	if (macros.macros().empty())
		menu->addAction(QStringLiteral("No macros"))->setEnabled(false);
	menu->addSeparator();
	QAction *stopAll = menu->addAction(QStringLiteral("Stop All Macros"), this, [this]() { studio_->macros().stopAll(); });
	stopAll->setEnabled(macros.anyRunning());
	menu->addAction(QStringLiteral("Macros Window"), this, &MainWindow::showMacroWindow);
}

void MainWindow::refreshMacros()
{
	const core::Macros &macros = studio_->macros();
	int running = 0;
	for (const core::Macros::Macro &m : macros.macros())
		running += macros.isRunning(m.id) ? 1 : 0;
	toolbar_->setMacroState(running ? QStringLiteral("live") : QString(),
				running ? QStringLiteral("Shortcuts (running)") : QStringLiteral("Shortcuts"));
	rebuildMacroShortcuts();
	if (macroWindow_)
		macroWindow_->refresh();
}

void MainWindow::rebuildMacroShortcuts()
{
	QString keys;
	for (const core::Macros::Macro &m : studio_->macros().macros())
		keys += QStringLiteral("%1=%2;").arg(m.id).arg(QString::fromStdString(m.shortcut));
	if (keys == macroShortcutKeys_)
		return;
	macroShortcutKeys_ = keys;
	qDeleteAll(macroShortcuts_);
	macroShortcuts_.clear();
	for (const core::Macros::Macro &m : studio_->macros().macros()) {
		const QKeySequence key = QKeySequence::fromString(QString::fromStdString(m.shortcut), QKeySequence::PortableText);
		if (key.isEmpty())
			continue;
		// 메인 창에서만 (매크로 창에서 단축키를 정할 때나 다른 창에서 글을 쓸 때 실행되지 않게)
		auto *sc = new QShortcut(key, this);
		sc->setContext(Qt::WindowShortcut);
		sc->setAutoRepeat(false);
		const int id = m.id;
		connect(sc, &QShortcut::activated, this, [this, id]() {
			blog(LOG_INFO, "[macro] 단축키로 실행: 매크로 %d", id);
			studio_->macros().run(id);
		});
		macroShortcuts_ << sc;
	}
}

void MainWindow::runMacroForTest(int seconds)
{
	core::Macros &macros = studio_->macros();
	blog(LOG_INFO, "[test] 매크로 %zu개, 단축키 %lld개", macros.macros().size(), qlonglong(macroShortcuts_.size()));
	showMacroWindow();
	macroWindow_->move(60, 60);
	// 매크로 창을 띄운 뒤 메인 창을 앞으로: 단축키는 메인 창에서만 동작
	QTimer::singleShot(1500, this, [this]() {
		const core::Macros::Macro *target = nullptr;
		for (const core::Macros::Macro &m : studio_->macros().macros())
			if (!m.shortcut.empty()) {
				target = &m;
				break;
			}
		if (!target) {
			blog(LOG_WARNING, "[test] 단축키가 있는 매크로가 없습니다");
			return;
		}
		const QKeySequence key = QKeySequence::fromString(QString::fromStdString(target->shortcut), QKeySequence::PortableText);
		activateWindow();
		raise();
		QApplication::processEvents();
		blog(LOG_INFO, "[test] '%s' 단축키 %s 누름 (활성 창: %s)", target->name.c_str(),
		     key.toString(QKeySequence::PortableText).toUtf8().constData(),
		     QApplication::activeWindow() == this ? "메인" : "다른 창");
		// 실제 키보드와 같은 경로: macOS 플랫폼 플러그인처럼 단축키 이벤트를 먼저 보내고, 처리되지 않으면 키 이벤트
		const QKeyCombination combo = key[0];
		auto press = [this, combo]() {
			if (QWindowSystemInterface::handleShortcutEvent(windowHandle(), 0, int(combo.key()), combo.keyboardModifiers(),
									 0, 0, 0))
				return true;
			QWindowSystemInterface::handleKeyEvent<QWindowSystemInterface::SynchronousDelivery>(
				windowHandle(), QEvent::KeyPress, int(combo.key()), combo.keyboardModifiers());
			QWindowSystemInterface::handleKeyEvent<QWindowSystemInterface::SynchronousDelivery>(
				windowHandle(), QEvent::KeyRelease, int(combo.key()), combo.keyboardModifiers());
			return false;
		};
		const bool handled = press();
		blog(LOG_INFO, "[test] 단축키 처리: %s, 실행 중: %s", handled ? "예" : "아니오",
		     studio_->macros().anyRunning() ? "예" : "아니오");
		// 같은 매크로를 실행 중에 다시 누르면 무시되는지 (로그에 '실행'이 한 번만 남아야 함)
		press();
		macroWindow_->selectMacro(target->id);
		macroWindow_->show();
	});
	QTimer::singleShot(seconds * 1000, this, [this]() {
		blog(LOG_INFO, "[test] 끝: 매크로 실행 중 %s, 녹화 %s", studio_->macros().anyRunning() ? "예" : "아니오",
		     studio_->outputs().isRecording() ? "중" : "아님");
		studio_->macros().stopAll();
		// 저장 확인: 프로젝트 옆에 .saved.goyo로 저장 (매크로가 그대로 나가는지 비교용)
		if (!projectPath_.isEmpty()) {
			std::string error;
			const std::string saved = (projectPath_ + QStringLiteral(".saved.goyo")).toStdString();
			blog(LOG_INFO, "[test] 저장 %s: %s %s", saved.c_str(), studio_->saveProject(saved, error) ? "성공" : "실패",
			     error.c_str());
		}
		if (studio_->outputs().isRecording())
			studio_->outputs().stopRecording();
		auto *wait = new QTimer(this);
		wait->setInterval(200);
		connect(wait, &QTimer::timeout, this, [this, wait]() {
			const auto st = studio_->outputs().recordingState();
			if (st == core::Outputs::State::Idle || st == core::Outputs::State::Error) {
				wait->stop();
				blog(LOG_INFO, "[test] 녹화 파일: %s", studio_->outputs().recordingPath().c_str());
				setModified(false);
				QApplication::exit(0);
			}
		});
		wait->start();
	});
}

// ---- 시험: BUS A 볼륨 (D-037) ----
namespace {
struct BusTestPeaks {
	std::array<std::atomic<float>, MAX_AUDIO_MIXES> peak{};
};
void busTestAudio(void *param, size_t mix, struct audio_data *data)
{
	auto *p = static_cast<BusTestPeaks *>(param);
	if (mix >= MAX_AUDIO_MIXES || !data)
		return;
	float m = 0.0f;
	for (size_t c = 0; c < 2 && data->data[c]; ++c) {
		const auto *s = reinterpret_cast<const float *>(data->data[c]);
		for (uint32_t i = 0; i < data->frames; ++i)
			m = std::max(m, std::fabs(s[i]));
	}
	float cur = p->peak[mix].load();
	while (m > cur && !p->peak[mix].compare_exchange_weak(cur, m)) {
	}
}
} // namespace

void MainWindow::runBusTest(int seconds)
{
	core::Input *target = nullptr;
	for (const auto &in : studio_->inputs())
		if (in->hasAudio() && (in->buses() & core::Input::BusA) && !target)
			target = in.get();
	if (!target) {
		blog(LOG_WARNING, "[test] BUS A가 켜진 입력이 없습니다");
		QApplication::exit(1);
		return;
	}
	// 다른 입력은 음소거: 두 트랙에 같은 소리만 남긴다
	for (const auto &in : studio_->inputs())
		if (in.get() != target && in->hasAudio())
			studio_->setInputMuted(in.get(), true);
	studio_->setInputMuted(target, false);
	studio_->setInputBus(target, core::Input::BusMaster, true);
	blog(LOG_INFO, "[test] 버스 시험 입력: %d '%s' (AFV %s)", target->number(), target->name().c_str(),
	     target->isAfv() ? "켬" : "끔");

	auto *peaks = new BusTestPeaks;
	audio_output_connect(core::BusAudio::audio(), 0, nullptr, busTestAudio, peaks);
	audio_output_connect(core::BusAudio::audio(), 1, nullptr, busTestAudio, peaks);

	struct Step {
		const char *name;
		std::function<void()> apply;
	};
	auto steps = std::make_shared<std::vector<Step>>(std::vector<Step>{
		{"기준 (BUS A 0 dB)", [this]() { studio_->setBusVolume(1, 1.0f); }},
		{"BUS A -6 dB", [this]() { studio_->setBusVolume(1, 0.5f); }},
		{"BUS A -6 dB + MASTER 음소거", [this]() { studio_->setMasterMuted(true); }},
		{"BUS A 0 (끔) + MASTER 켬", [this]() {
			 studio_->setMasterMuted(false);
			 studio_->setBusVolume(1, 0.0f);
		 }},
		{"BUS A 0 dB + 입력 음소거", [this, target]() {
			 studio_->setBusVolume(1, 1.0f);
			 studio_->setInputMuted(target, true);
		 }},
		{"입력 켬 + 입력 페이더 -6 dB", [this, target]() {
			 studio_->setInputMuted(target, false);
			 studio_->setInputVolume(target, target->volume() * 0.5f);
		 }},
		{"AFV 켬 (프로그램에 없음)", [this, target]() { studio_->setInputAfv(target, true); }},
		{"AFV 끔 + A 버튼 끔", [this, target]() {
			 studio_->setInputAfv(target, false);
			 studio_->setInputBus(target, core::Input::BusA, false);
		 }},
	});
	auto index = std::make_shared<size_t>(0);
	auto run = std::make_shared<std::function<void()>>();
	*run = [this, steps, index, peaks, seconds, run]() {
		auto db = [](float v) { return v > 0.0f ? 20.0f * std::log10(v) : -100.0f; };
		if (*index > 0) {
			const float m = peaks->peak[0].exchange(0.0f), a = peaks->peak[1].exchange(0.0f);
			blog(LOG_INFO, "[test] %-32s MASTER %7.1f dB | BUS A %7.1f dB | 차이 %6.1f dB", (*steps)[*index - 1].name, db(m),
			     db(a), (m > 0.0f && a > 0.0f) ? db(a) - db(m) : 0.0f);
		}
		if (*index >= steps->size()) {
			audio_output_disconnect(core::BusAudio::audio(), 0, busTestAudio, peaks);
			audio_output_disconnect(core::BusAudio::audio(), 1, busTestAudio, peaks);
			delete peaks;
			QApplication::exit(0);
			return;
		}
		(*steps)[*index].apply();
		++*index;
		// 바뀐 값이 믹스에 반영될 시간(0.5초)을 두고 잰다
		QTimer::singleShot(500, this, [peaks, seconds, run, this]() {
			peaks->peak[0] = 0.0f;
			peaks->peak[1] = 0.0f;
			QTimer::singleShot(seconds * 1000, this, [run]() { (*run)(); });
		});
	};
	(*run)();
}

void MainWindow::runBusOutputTest(int seconds)
{
	for (const auto &d : core::BusOutput::devices())
		blog(LOG_INFO, "[test] 출력 장치: %s", d.name.c_str());
	studio_->setMasterVolume(0.00316f);
	studio_->setBusVolume(1, 0.00316f); // -50 dB: 들리지 않을 만큼 작게
	QTimer::singleShot(500, this, [this, seconds]() { openBusOutputs(seconds); }); // 볼륨이 반영된 뒤 장치를 연다
}

void MainWindow::openBusOutputs(int seconds)
{
	for (const int bus : {0, 1}) {
		std::string error;
		if (!studio_->audio().busOutput(bus).setDevice("System Default Output", "default", error)) {
			blog(LOG_WARNING, "[test] 장치 열기 실패: %s", error.c_str());
			QApplication::exit(1);
			return;
		}
		studio_->audio().busOutput(bus).takeOutputPeak();
	}
	QTimer::singleShot(seconds * 1000, this, [this, seconds]() {
		for (const int bus : {0, 1}) {
			core::BusOutput &o = studio_->audio().busOutput(bus);
			const float peak = o.takeOutputPeak();
			blog(LOG_INFO, "[test] %s: %d초 동안 장치 재생 %lld ms, 끊김 %zu번, 장치로 보낸 피크 %.1f dBFS (버스 -50 dB)",
			     bus == 0 ? "MASTER" : "BUS A", seconds, o.playedMs(), o.underruns(),
			     peak > 0.0f ? 20.0 * std::log10(double(peak)) : -100.0);
			std::string e;
			o.setDevice(std::string(), std::string(), e);
		}
		QApplication::exit(0);
	});
}

void MainWindow::runBusFadeTest(int durationMs)
{
	core::Input *target = nullptr, *other = nullptr;
	for (const auto &in : studio_->inputs()) {
		if (in->hasAudio() && (in->buses() & core::Input::BusA) && !target)
			target = in.get();
	}
	for (const auto &in : studio_->inputs())
		if (in.get() != target && !other)
			other = in.get();
	if (!target || !other) {
		blog(LOG_WARNING, "[test] BUS A가 켜진 입력과 다른 입력 하나가 필요합니다");
		QApplication::exit(1);
		return;
	}
	for (const auto &in : studio_->inputs())
		if (in.get() != target && in->hasAudio())
			studio_->setInputMuted(in.get(), true);
	studio_->setInputMuted(target, false);
	studio_->setInputBus(target, core::Input::BusMaster, true);
	studio_->setInputAfv(target, true);
	studio_->setBusVolume(1, 1.0f);
	core::Switcher &sw = studio_->switcher();
	sw.restore(other, target);
	sw.setDurationMs(durationMs);
	sw.setFadeToBlackMs(durationMs);
	studio_->overlays().setDurationMs(durationMs);
	blog(LOG_INFO, "[test] 페이드 시험: 입력 %d '%s' (AFV 켬), 전환 %d ms", target->number(), target->name().c_str(), durationMs);

	auto *peaks = new BusTestPeaks;
	audio_output_connect(core::BusAudio::audio(), 0, nullptr, busTestAudio, peaks);
	audio_output_connect(core::BusAudio::audio(), 1, nullptr, busTestAudio, peaks);

	// 단계: 이름, 할 일, 잴 시간(ms)
	struct Step {
		const char *name;
		std::function<void()> apply;
		int measureMs;
	};
	const int span = durationMs + 600;
	auto steps = std::make_shared<std::vector<Step>>(std::vector<Step>{
		{"대기 (프로그램에 없음)", []() {}, 600},
		{"페이드 전환으로 프로그램에 올림", [this]() { studio_->switcher().autoTransition(core::Switcher::Effect::Fade); }, span},
		{"FTB (검은 화면으로)", [this]() { studio_->switcher().toggleFadeToBlack(); }, span},
		{"FTB 해제", [this]() { studio_->switcher().toggleFadeToBlack(); }, span},
		{"컷으로 다른 입력", [this]() { studio_->switcher().cut(); }, 600},
		{"오버레이 1에 올림", [this, target]() { studio_->overlays().show(0, target); }, span},
		{"오버레이 1 내림", [this]() { studio_->overlays().hide(0); }, span},
		{"AFV 끔 + 컷으로 프로그램에도 올림 (두 번 섞이지 않아야 함)", [this, target]() {
			 studio_->setInputAfv(target, false);
			 studio_->switcher().cut();
		 }, 600},
	});
	auto index = std::make_shared<size_t>(0);
	auto elapsed = std::make_shared<int>(0);
	auto *timer = new QTimer(this);
	timer->setInterval(100);
	connect(timer, &QTimer::timeout, this, [=]() {
		auto db = [](float v) { return v > 0.0f ? 20.0f * std::log10(v) : -100.0f; };
		if (*elapsed > 0) {
			const float m = peaks->peak[0].exchange(0.0f), a = peaks->peak[1].exchange(0.0f);
			blog(LOG_INFO, "[test]   %5d ms  MASTER %6.1f | BUS A %6.1f | 차이 %5.1f", *elapsed, db(m), db(a),
			     (m > 0.0f && a > 0.0f) ? db(a) - db(m) : 0.0f);
		}
		if (*elapsed == 0 || *elapsed >= (*steps)[*index - 1].measureMs) {
			if (*index >= steps->size()) {
				timer->stop();
				audio_output_disconnect(core::BusAudio::audio(), 0, busTestAudio, peaks);
				audio_output_disconnect(core::BusAudio::audio(), 1, busTestAudio, peaks);
				delete peaks;
				QApplication::exit(0);
				return;
			}
			blog(LOG_INFO, "[test] ---- %s", (*steps)[*index].name);
			(*steps)[*index].apply();
			++*index;
			*elapsed = 0;
			peaks->peak[0] = 0.0f;
			peaks->peak[1] = 0.0f;
		}
		*elapsed += 100;
	});
	timer->start();
}

void MainWindow::runHeadphoneTest(int seconds)
{
	core::Input *bgm = nullptr, *solo = nullptr;
	for (const auto &in : studio_->inputs())
		if (in->hasAudio() && (in->buses() & core::Input::BusA) && !bgm)
			bgm = in.get();
	for (const auto &in : studio_->inputs())
		if (in->hasAudio() && in.get() != bgm && !solo)
			solo = in.get();
	if (!bgm || !solo) {
		blog(LOG_WARNING, "[test] 오디오 입력이 둘 필요합니다 (하나는 BUS A 켜짐)");
		QApplication::exit(1);
		return;
	}
	// 준비: BGM만 MASTER로 들리게, 솔로 후보는 음소거 + AFV 켬 + 프로그램에 없음
	for (const auto &in : studio_->inputs())
		if (in->hasAudio())
			studio_->setInputMuted(in.get(), in.get() != bgm);
	studio_->setInputAfv(bgm, false);
	studio_->setInputAfv(solo, true);
	studio_->setMasterVolume(1.0f);
	studio_->setMasterMuted(false);
	core::AudioMixer &audio = studio_->audio();
	audio.setHeadphoneVolume(0.00316f); // -50 dB: 들리지 않을 만큼
	std::string error;
	if (!audio.setMonitoringDevice("System Default Output", "default", error)) {
		blog(LOG_WARNING, "[test] 헤드폰 장치 열기 실패: %s", error.c_str());
		QApplication::exit(1);
		return;
	}
	blog(LOG_INFO, "[test] 헤드폰 시험: MASTER 입력 %d '%s', 솔로 입력 %d '%s' (음소거·AFV·프로그램에 없음)", bgm->number(),
	     bgm->name().c_str(), solo->number(), solo->name().c_str());

	auto *peaks = new BusTestPeaks;
	audio_output_connect(core::BusAudio::audio(), 0, nullptr, busTestAudio, peaks);
	audio_output_connect(core::BusAudio::audio(), core::AudioMixer::kHeadphoneMix, nullptr, busTestAudio, peaks);

	struct Step {
		const char *name;
		std::function<void()> apply;
	};
	auto steps = std::make_shared<std::vector<Step>>(std::vector<Step>{
		{"헤드폰 -50 dB (솔로 없음)", []() {}},
		{"헤드폰 -56 dB", [&audio]() { audio.setHeadphoneVolume(0.00158f); }},
		{"마스터 페이더 -6 dB", [this]() { studio_->setMasterVolume(0.5f); }},
		{"마스터 음소거", [this]() { studio_->setMasterMuted(true); }},
		{"마스터 켬 + 음소거된 입력 솔로 (AFL)", [this, solo]() {
			 studio_->setMasterMuted(false);
			 studio_->setInputSolo(solo, true);
		 }},
		{"솔로 해제", [this, solo]() { studio_->setInputSolo(solo, false); }},
	});
	auto index = std::make_shared<size_t>(0);
	auto run = std::make_shared<std::function<void()>>();
	*run = [this, steps, index, peaks, seconds, run]() {
		auto db = [](float v) { return v > 0.0f ? 20.0f * std::log10(v) : -100.0f; };
		core::BusOutput &hp = studio_->audio().headphoneOutput();
		if (*index > 0) {
			const float m = peaks->peak[0].exchange(0.0f), h = peaks->peak[core::AudioMixer::kHeadphoneMix].exchange(0.0f);
			const float dev = hp.takeOutputPeak();
			blog(LOG_INFO, "[test] %-34s MASTER %6.1f | 헤드폰 트랙 %6.1f | 헤드폰 장치로 %6.1f dBFS",
			     (*steps)[*index - 1].name, db(m), db(h), db(dev));
		}
		if (*index >= steps->size()) {
			blog(LOG_INFO, "[test] 헤드폰 장치 재생 %lld ms, 끊김 %zu번", hp.playedMs(), hp.underruns());
			audio_output_disconnect(core::BusAudio::audio(), 0, busTestAudio, peaks);
			audio_output_disconnect(core::BusAudio::audio(), core::AudioMixer::kHeadphoneMix, busTestAudio, peaks);
			delete peaks;
			std::string e;
			studio_->audio().setMonitoringDevice(std::string(), std::string(), e);
			QApplication::exit(0);
			return;
		}
		(*steps)[*index].apply();
		++*index;
		QTimer::singleShot(500, this, [this, peaks, seconds, run]() {
			for (auto &p : peaks->peak)
				p = 0.0f;
			studio_->audio().headphoneOutput().takeOutputPeak();
			QTimer::singleShot(seconds * 1000, this, [run]() { (*run)(); });
		});
	};
	(*run)();
}

} // namespace goyo::ui
