// SPDX-License-Identifier: GPL-2.0-or-later
// 메인 창 (docs/design.png 레이아웃)
#pragma once

#include "ui/AddInputDialog.h"
#include <functional>

#include "ui/ProjectorWindow.h"
#include "ui/SoakRunner.h"

#include <QList>
#include <QMainWindow>
#include <QPointer>

#include <deque>
#include <map>
#include <memory>
#include <string>
#include <vector>

class QFrame;
class QHBoxLayout;
class QLabel;
class QMenu;
class QScreen;
class QShortcut;
class QTimer;

namespace goyo::core {
class Updater;
class ChatFeeds;
class WebController;
class Performance;
class Input;
class Studio;
} // namespace goyo::core

namespace goyo::ui {

class SlideImporter;
class StatisticsDialog;
class AudioBusManager;
class InputSettingsDialog;
class SlideshowDialog;
class SocialWindow;
class VerticalWindow;

class AudioMixerPanel;
class AudioSettingsDialog;
class StreamDialog;
class StreamStatusDialog;
class BottomToolbar;
class SoakRunner;
class StatusBar;
class InputPanel;
class MonitorPanel;
class MacroWindow;
class PlaylistWindow;
class TopBar;
class TransitionPanel;

class MainWindow : public QMainWindow {
	Q_OBJECT

public:
	struct Options {
		QString projectPath; // 시작할 때 열 프로젝트 (없으면 빈 프로젝트)
		SoakOptions soak;    // 장시간 테스트 모드 (--soak)
		bool test = false;   // 자동 시험: 자동 저장 · 시작할 때 할 일을 하지 않는다
	};

	explicit MainWindow(const Options &options, QWidget *parent = nullptr);
	~MainWindow() override;

	// 시험용 (--record-for): 녹화를 seconds초 한 뒤 멈추고 앱을 종료한다
	void startRecordingForTest(int seconds);
	// 시험용: 목적지를 모두 송출하고 정한 시간 뒤 멈추고 종료. showDialogs면 송출 창·상태 창도 띄운다 (D-056)
	void startStreamingForTest(int seconds, bool showDialogs);
	// 시험용: 개별 녹화를 seconds초 하고 파일이 마무리되면 종료 (--iso-for, D-048)
	// 시험용: 소리가 있는 첫 입력의 오디오 설정 창을 정한 탭으로 연다
	void openAudioSettingsForTest(int tab);
	void runPluginEditorTest(int seconds);
	void startIsoForTest(int seconds);
	// --update-test: dialog = 창을 열어 확인, install = 새 버전을 바로 내려받아 설치, rollback = 이전 버전으로
	void runUpdateTest(const QString &mode);
	// 시험용 (--external-test): 외부 출력을 켜고 seconds초 뒤 끄고 앱을 종료한다
	void startExternalForTest(int seconds);
	// 시험용 (--title-editor-test): 첫 자막 입력의 편집 창을 열어 글자를 바꾸고 seconds초 뒤 취소하고 종료
	void openTitleEditorForTest(int seconds);
	// 시험용 (--playlist-test): 입력 1~3으로 플레이리스트를 만들어 녹화하며 진행하고 seconds초 뒤 종료
	void runPlaylistForTest(int seconds);
	// 시험용 (--macro-test): 매크로 창을 띄우고 첫 단축키 매크로를 키 입력으로 실행, seconds초 뒤 종료
	void runMacroForTest(int seconds);
	// 시험용 (--bus-test): BUS A가 켜진 첫 입력만 남기고, 단계마다 seconds초씩 트랙 1(MASTER)·2(BUS A) 최고 레벨을 잰다
	void runBusTest(int seconds);
	// 시험용 (--bus-out-test): BUS A를 기본 출력 장치로 -50 dB로 내보내 seconds초 동안 재생량·피크·끊김을 잰다 (앱 설정은 바꾸지 않음)
	void runBusOutputTest(int seconds);
	void openBusOutputs(int seconds);
	// 시험용 (--bus-fade-test): BUS A가 켜진 첫 입력을 AFV로 두고 페이드 전환·FTB·오버레이를 durationMs로 실행하며
	// MASTER·BUS A 레벨을 0.1초마다 잰다 (둘이 같은 곡선으로 페이드되는지)
	void runBusFadeTest(int durationMs);
	// 시험용 (--headphone-test): 헤드폰 믹스를 기본 출력으로 -50 dB 이하로 내보내며 단계마다 seconds초씩
	// 카메라 설정·오디오 장치·화면 일시정지 시험 (D-062, --camera-test)
	void runCameraTest();
	void fillAddMenu();
	void showForTest(const QString &what);
	core::Studio &studioForTest() { return *studio_; }
	// 입력 선택 창·PowerPoint·사진 입력 시험 (D-061, --add-input-test)
	void runAddInputTest(const QString &presentation);
	// MASTER 트랙과 헤드폰으로 나간 소리의 최고 레벨을 잰다 (앱 설정은 바꾸지 않음)
	void runHeadphoneTest(int seconds);

protected:
	// Space · Enter = 다음 슬라이드 (D-061)
	bool eventFilter(QObject *watched, QEvent *event) override;
	void closeEvent(QCloseEvent *event) override;

private:
	void onSwitcherChanged();
	SlideImporter *slideImporter_ = nullptr;

	// ---- 입력 ----
	void addInput(int kind);
	// 파일로 입력 만들기 (영상·음악 → 미디어, 그림 → 이미지, .goyo → 프로젝트 열기). 만든 입력 목록
	std::vector<core::Input *> addFiles(const QStringList &paths);
	// 입력 선택 창 (vMix Input Select, D-061)
	void openAddInput();
	void createFromDialog(const AddInputDialog::Request &request);
	// 설정이 더 필요한 종류(자막·텍스트·화면 캡처)의 편집 창. 취소하면 입력을 지우고 false
	bool finishNewInput(core::Input *input);
	// PowerPoint: 슬라이드를 가져온 뒤 입력을 만든다 (number 0 = 맨 뒤)
	void addPresentation(const QString &path, int number);
	void reloadSlides(core::Input *input);
	void openSlideshowDialog(core::Input *input);
	void runSlideshowTest(core::Input *input); // --add-input-test의 뒷부분
	// Space · Enter로 넘길 입력: 출력 중인 슬라이드쇼, 없으면 프리뷰의 슬라이드쇼
	core::Input *slideshowForKeys() const;
	// 프로젝트를 연 뒤: 슬라이드 그림이 없는 PowerPoint 입력은 발표 파일에서 다시 만든다
	void restoreMissingSlides();
	void editInput(core::Input *input);
	void changeInput(core::Input *input); // 종류별 설정 창 (Input Settings > Change)
	// 송출 창 (vMix Streaming, 모달 아님, 한 번에 하나). channelId: 채널 ID / "new" / 빈 문자열(1번)
	void openStreamDialog(const QString &channelId);
	void openStreamStatus();
	// 목적지 하나만 시작·정지 (방송 송출 옆 번호 단추)
	void toggleStreamDestination(int slot);
	// 입력 오디오 설정 창 (모달 아님, 한 번에 하나)
	void editInputAudio(core::Input *input);
	void editBusAudio(int bus); // 0 = MASTER, 1 = BUS A … (D-072)
	// ---- 자막 템플릿 (8단계, D-030) ----
	void editTitle(core::Input *input);
	void fillTitleMenu(QMenu *menu);
	// ---- vMix 하단 · 상단 단추 (D-067) ----
	void editOverlays(int channel);
	void showStatistics();
	void showBusManager();
	void showTriggersManager();
	void showSettings(int tab);
	void applyVideoSettings(); // 저장된 출력 크기 · 프레임 속도로 바꾼다 (D-086)
	void fillFormatMenu();
	void startWeb();
	void applyExternalSettings();
	void fillToolsMenu(QMenu *menu);
	void setBasic(bool on);
	void saveLast();
	void openLast();
	void updateAlerts();
	void applyPrefs();
	// ---- 플레이리스트 (9단계, D-031) ----
	void togglePlaylist();
	void showPlaylistWindow();
	void refreshPlaylist();
	// ---- 매크로 (10단계, D-032) ----
	void showMacroWindow();
	void fillMacroMenu(QMenu *menu);
	void refreshMacros();
	void rebuildMacroShortcuts();
	void removeInput(core::Input *input);
	void renameInput(core::Input *input);

	// ---- 녹화·송출 (D-025) ----
	void toggleRecording();
	void toggleStreaming();
	void editRecordSettings();
	void toggleIso();
	void editIsoSettings();
	void fillStreamMenu(QMenu *menu);
	void refreshOutputs();

	// ---- 외부 출력 (7단계, D-028) ----
	bool externalActive() const;
	void toggleExternal();
	void startExternal();
	void stopExternal();
	void editExternalSettings();
	void fillExternalMenu(QMenu *menu);
	void refreshExternal();
	// 설정의 화면 (없으면 주 화면이 아닌 첫 화면, 그것도 없으면 nullptr = 창)
	QScreen *externalScreen() const;
	ProjectorWindow::Kind externalKind() const;
	void tickMultiViews();
	ProjectorWindow *openProjector(ProjectorWindow::Kind kind, QScreen *screen, core::Input *input = nullptr);
	core::Input *externalInput() const;
	void addMixProjectors(QMenu *menu, const QString &prefix); // Mix 입력마다 하위 메뉴
	// 화면 목록 + 창으로 (모니터 패널 버튼, 메뉴)
	void fillProjectorMenu(QMenu *menu, ProjectorWindow::Kind kind, core::Input *input = nullptr);
	void closeAllProjectors();

	// ---- 프로젝트 파일 ----
	void newProject();
	void openProject();
	bool openProjectFile(const QString &path);
	bool saveProject();
	bool saveProjectAs();
	bool writeProject(const QString &path);
	// 저장하지 않은 변경이 있으면 물어본다. 계속해도 되면 true
	bool maybeSave();
	void setModified(bool modified);
	void updateTitle();
	// 오디오 믹서 떼어 내기·제자리로 (remember: 다음 실행에도 그대로)
	void setMixerDetached(bool detach, bool remember = true);
	void setInputsDetached(bool detach, bool remember = true);
	// 업데이트 (D-046): 창 열기, 설치·되돌리기 (출력·저장 확인 뒤 도우미 실행하고 종료)
	void showUpdateDialog(bool checkNow, bool autoInstall = false);
	void installUpdate(bool rollback);
	bool readyToQuitForUpdate();
	// 패널(입력·믹서)을 따로 된 창으로 옮기기 / 아래 줄로 되돌리기 (공통)
	void undockPanel(QWidget *panel, QWidget *&window, const QString &title, const QString &geometryKey,
			 const QSize &size, std::function<void(bool)> onDock);
	void dockPanel(QWidget *panel, QWidget *window, const QString &geometryKey, int index, int stretch);
	// 입력 창이 떼어졌으면 믹서가 아래 줄을 채운다
	void updateLowerRow();
	// 모니터 줄·아래 영역 높이 다시 계산 (창 크기·막대·떼어 내기)
	void updateRowHeights();
	// 막대 끌기 → 모니터 높이 · 믹서 폭
	void dragMonitors(int globalY);
	void dragMixer(int globalX);
	void addRecent(const QString &path);

	// 소멸자에서 화면 위젯을 먼저 지운 뒤 해제한다 (libobs 객체 해제 순서)
	std::unique_ptr<core::Studio> studio_;

	TopBar *topBar_ = nullptr;
	MonitorPanel *preview_ = nullptr;
	MonitorPanel *program_ = nullptr;
	TransitionPanel *transitions_ = nullptr;
	InputPanel *inputs_ = nullptr;
	AudioMixerPanel *mixer_ = nullptr;
	QHBoxLayout *lower_ = nullptr;   // 아래 영역 (입력 | 믹서)
	QWidget *lowerBox_ = nullptr;    // 아래 영역 위젯 (모니터가 쓰고 남은 높이)
	QWidget *divider_ = nullptr;      // 모니터와 아래 영역 사이 막대 (끌면 모니터 높이)
	QWidget *mixerDivider_ = nullptr; // 입력과 믹서 사이 막대 (끌면 믹서 폭)
	QWidget *inputsGap_ = nullptr; // 입력 창을 떼어 냈을 때 그 자리를 비워 두는 빈칸
	QWidget *monitorRow_ = nullptr;
	QWidget *content_ = nullptr;
	double monitorShare_ = 0; // 모니터 줄이 쓰는 높이의 비율 (0 = 자동: 폭에 맞춘 16:9)
	std::unique_ptr<core::Updater> updater_;
	std::unique_ptr<core::WebController> web_;
	bool updateQuit_ = false; // 업데이트 설치로 종료 중 (다시 묻지 않음)
	QWidget *mixerWindow_ = nullptr; // 떼어 낸 오디오 믹서 창 (D-042)
	QWidget *inputsWindow_ = nullptr; // 떼어 낸 입력 창 (D-043)
	BottomToolbar *toolbar_ = nullptr;
	StatusBar *statusBar_ = nullptr;
	SoakRunner *soak_ = nullptr;
	std::unique_ptr<core::Performance> perf_; // studio_의 출력을 읽으므로 먼저 해제
	QTimer *meterTimer_ = nullptr;
	QTimer *outputsTimer_ = nullptr;
	SocialWindow *socialWindow_ = nullptr; // 소셜 창 (D-107)
	VerticalWindow *verticalWindow_ = nullptr; // 세로 화면 창 (D-113)
	void showVerticalWindow();
	void refreshVertical();
	core::ChatFeeds *chatFeeds_ = nullptr; // 유튜브 채팅 오버레이에 채팅 넣기 (D-106)
	QTimer *playlistTimer_ = nullptr; // 플레이리스트 진행 판단 (100 ms)
	PlaylistWindow *playlistWindow_ = nullptr;
	MacroWindow *macroWindow_ = nullptr;
	QList<QShortcut *> macroShortcuts_;
	QString macroShortcutKeys_; // 지금 등록된 단축키 (바뀌었을 때만 다시 등록)
	int lastRecordState_ = 0;
	int lastIsoState_ = 0;
	// 방송 상태 경고 막대 (D-116): 인터넷이 정한 화질을 못 따라가면 화면 위에 크게
	void updateHealth();
	void openSpeedTest(double observedKbps);
	QFrame *health_ = nullptr;
	QLabel *healthText_ = nullptr;
	int64_t healthBadSince_ = 0, healthOkSince_ = 0;
	bool healthDismissed_ = false;
	std::map<std::string, std::deque<int>> healthAvg_; // 목적지별 최근 60초 실제 전송 (kbps, 영상+오디오)
	double healthObservedKbps() const;          // 최근 60초 평균의 합
	QPointer<AudioSettingsDialog> audioDialog_;
	QPointer<SlideshowDialog> slideshowDialog_;
	QPointer<InputSettingsDialog> inputDialog_;
	QMenu *addMenu_ = nullptr;
	QPointer<StreamDialog> streamDialog_;
	QPointer<StreamStatusDialog> streamStatus_;
	QPointer<ProjectorWindow> externalProjector_; // 외부 출력 버튼이 띄운 프로그램 창
	QList<QPointer<ProjectorWindow>> projectors_;  // 모든 외부 모니터 창

	QString projectPath_;
	bool modified_ = false;
	bool locked_ = false;
	bool basic_ = false;
	bool testMode_ = false;
	int quietSeconds_ = 0;
	int lastSaveSeconds_ = 0;
	QPointer<StatisticsDialog> statistics_;
	QPointer<AudioBusManager> busManager_;
	bool loading_ = false;
};

} // namespace goyo::ui
