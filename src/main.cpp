// SPDX-License-Identifier: GPL-2.0-or-later
// GOYO LIVE STUDIO 진입점
#include "core/Logging.h"
#include "core/ObsCore.h"
#include "ui/MainWindow.h"
#include "ui/PictureTest.h"
#include "ui/Theme.h"

#include <QApplication>
#include <QMessageBox>
#include <QTimer>

#include <algorithm>
#include <cstdio>

#include <util/base.h>

namespace {

// Qt 경고·오류도 로그 파일에 남긴다
void qtMessageHandler(QtMsgType type, const QMessageLogContext &, const QString &msg)
{
	const int level = type == QtDebugMsg || type == QtInfoMsg ? LOG_INFO : type == QtWarningMsg ? LOG_WARNING : LOG_ERROR;
	goyo::core::logging::write(level, ("[Qt] " + msg.toStdString()).c_str());
}

} // namespace

int main(int argc, char *argv[])
{
	QApplication app(argc, argv);
	QApplication::setApplicationName(QStringLiteral("GOYO LIVE STUDIO"));
	QApplication::setOrganizationName(QStringLiteral("GOYO"));
	goyo::ui::theme::install();
	qInstallMessageHandler(qtMessageHandler);

	goyo::core::ObsCore core;
	const auto startup = core.startup(goyo::core::VideoSettings::load(), goyo::core::AudioSettings{});
	if (!startup.ok) {
		QMessageBox::critical(nullptr, QStringLiteral("GOYO LIVE STUDIO"),
				      QString::fromStdString(startup.error));
		return 1;
	}

	std::fprintf(stderr, "[goyo] libobs 버전: %s\n", goyo::core::ObsCore::libobsVersion().c_str());
	const auto modules = goyo::core::ObsCore::loadedModules();
	std::fprintf(stderr, "[goyo] 로드된 모듈 %zu개:\n", modules.size());
	for (const auto &name : modules)
		std::fprintf(stderr, "[goyo]   %s\n", name.c_str());

	int exitCode = 0;
	{
		// UI가 가진 libobs 객체는 obs_shutdown 전에 모두 해제되어야 하므로 창을 먼저 파괴한다
		goyo::ui::MainWindow::Options options;
		// 인자: 프로젝트 파일 경로 (없으면 빈 프로젝트로 시작)
		// --soak… : 장시간 테스트 모드 (ui/SoakRunner.h)
		const QStringList args = QApplication::arguments();
		QString soakError;
		options.soak = goyo::ui::SoakOptions::fromArguments(args, soakError);
		if (!soakError.isEmpty()) {
			std::fprintf(stderr, "[goyo] %s\n", soakError.toUtf8().constData());
			core.shutdown();
			return 2;
		}
		for (int i = 1; i < args.size(); ++i) {
			if (args[i].startsWith(QLatin1String("--soak-")) || args[i] == QLatin1String("--record-for") ||
			    args[i] == QLatin1String("--external-test") || args[i] == QLatin1String("--title-editor-test") ||
			    args[i] == QLatin1String("--playlist-test") || args[i] == QLatin1String("--add-input-test") || args[i] == QLatin1String("--picture-test") || args[i] == QLatin1String("--show") || args[i] == QLatin1String("--macro-test") ||
			    args[i] == QLatin1String("--bus-test") || args[i] == QLatin1String("--bus-out-test") ||
			    args[i] == QLatin1String("--bus-fade-test") || args[i] == QLatin1String("--headphone-test") ||
			    args[i] == QLatin1String("--window-rect") || args[i] == QLatin1String("--update-test") ||
			    args[i] == QLatin1String("--iso-for") || args[i] == QLatin1String("--audio-settings-test") || args[i] == QLatin1String("--plugin-editor-test") || args[i] == QLatin1String("--stream-for") ||
			    args[i] == QLatin1String("--stream-ui-for")) {
				++i; // 값 건너뛰기
				continue;
			}
			if (!args[i].startsWith(QLatin1Char('-')) && !options.soak.enabled)
				options.projectPath = args[i];
		}
		// 자동 시험(--…-test, --…-for)은 사용자의 자동 저장·시작 설정을 건드리지 않는다
		for (const QString &arg : args)
			options.test = options.test || arg.endsWith(QLatin1String("-test")) || arg.endsWith(QLatin1String("-for")) ||
				       arg == QLatin1String("--show") || arg == QLatin1String("--soak");
		goyo::ui::MainWindow window(options);
		// --window-rect x,y,w,h: 창 위치·크기 고정 (화면 비교용 캡처)
		if (const int idx = args.indexOf(QStringLiteral("--window-rect")); idx > 0 && idx + 1 < args.size()) {
			const QStringList v = args[idx + 1].split(QLatin1Char(','));
			if (v.size() == 4)
				window.setGeometry(v[0].toInt(), v[1].toInt(), v[2].toInt(), v[3].toInt());
		}
		window.show();
		// --update-test <dialog|install|rollback>: 업데이트 창을 열어 바로 확인. install이면 새 버전을 내려받아 설치까지,
		// rollback이면 보관된 이전 버전으로 되돌리기 (D-046 시험)
		if (const int idx = args.indexOf(QStringLiteral("--update-test")); idx > 0 && idx + 1 < args.size()) {
			const QString mode = args[idx + 1];
			QTimer::singleShot(1500, &window, [&window, mode]() { window.runUpdateTest(mode); });
		}
		// --iso-for <초>: 창이 뜨고 2초 뒤 개별 녹화를 시작해 정한 시간 뒤 멈추고 종료 (D-048 시험)
		if (const int idx = args.indexOf(QStringLiteral("--iso-for")); idx > 0 && idx + 1 < args.size()) {
			const int seconds = std::max(1, args[idx + 1].toInt());
			QTimer::singleShot(2000, &window, [&window, seconds]() { window.startIsoForTest(seconds); });
		}
		// --audio-settings-test <탭>: 소리가 있는 첫 입력의 오디오 설정 창을 그 탭(0 일반, 1 플러그인, 2 EQ, 3 컴프레서, 4 노이즈 게이트, 5 노이즈 제거, 6 덕킹, 7 채널 믹서, 8 버스 믹서)으로 연다. 버스 창에는 노이즈 제거 · 덕킹이 없어 5 채널 믹서. 10·20·30을 더하면 MASTER·BUS A·BUS B 창 (D-055 화면 확인)
		if (const int idx = args.indexOf(QStringLiteral("--audio-settings-test")); idx > 0 && idx + 1 < args.size()) {
			const int tab = args[idx + 1].toInt();
			QTimer::singleShot(1500, &window, [&window, tab]() { window.openAudioSettingsForTest(tab); });
		}
		// --plugin-editor-test <초>: MASTER와 입력의 플러그인 편집 창을 열고 닫고 빼 본 뒤 종료 (D-073 시험)
		if (const int idx = args.indexOf(QStringLiteral("--plugin-editor-test")); idx > 0 && idx + 1 < args.size()) {
			const int seconds = std::max(1, args[idx + 1].toInt());
			QTimer::singleShot(2000, &window, [&window, seconds]() { window.runPluginEditorTest(seconds); });
		}
		// --stream-for <초> / --stream-ui-for <초>: 프로젝트의 목적지를 모두 송출하고 정한 시간 뒤 멈추고 종료 (D-056 시험).
		// ui면 송출 창과 상태 창도 띄운다. 127.0.0.1 목적지에 키가 없으면 시험 키 "test"를 잠깐 쓴다
		for (const QString flag : {QStringLiteral("--stream-for"), QStringLiteral("--stream-ui-for")}) {
			if (const int idx = args.indexOf(flag); idx > 0 && idx + 1 < args.size()) {
				const int seconds = std::max(2, args[idx + 1].toInt());
				const bool ui = flag == QLatin1String("--stream-ui-for");
				QTimer::singleShot(2000, &window, [&window, seconds, ui]() { window.startStreamingForTest(seconds, ui); });
			}
		}
		// --record-for <초>: 창이 뜨고 2초 뒤 녹화를 시작해 정한 시간 뒤 멈추고 종료 (싱크 측정 등 자동 시험용)
		if (const int idx = args.indexOf(QStringLiteral("--record-for")); idx > 0 && idx + 1 < args.size()) {
			const int seconds = std::max(1, args[idx + 1].toInt());
			QTimer::singleShot(2000, &window, [&window, seconds]() {
				window.startRecordingForTest(seconds);
			});
		}
		// --external-test <초>: 외부 출력(프로그램)과 프리뷰 출력 창을 띄우고 DeckLink 시작을 시도한 뒤 정한 시간 뒤 종료
		if (const int idx = args.indexOf(QStringLiteral("--external-test")); idx > 0 && idx + 1 < args.size()) {
			const int seconds = std::max(1, args[idx + 1].toInt());
			QTimer::singleShot(2000, &window, [&window, seconds]() { window.startExternalForTest(seconds); });
		}
		// --title-editor-test <초>: 첫 자막 입력의 편집 창을 열고 글자를 바꿔 본 뒤 정한 시간 뒤 종료
		if (const int idx = args.indexOf(QStringLiteral("--title-editor-test")); idx > 0 && idx + 1 < args.size()) {
			const int seconds = std::max(2, args[idx + 1].toInt());
			QTimer::singleShot(1500, &window, [&window, seconds]() { window.openTitleEditorForTest(seconds); });
		}
		// --camera-test: 가짜 카메라로 카메라 설정 칸·오디오 장치·화면 일시정지를 시험한다. 결과는 로그와 임시 폴더 goyo-camera-test
		if (args.contains(QStringLiteral("--camera-test")))
			QTimer::singleShot(2000, &window, [&window]() { window.runCameraTest(); });
		// --picture-test <폴더>: 색·키·효과·위치·레이어·전환·오버레이를 픽셀로 시험하고 종료 (실패하면 종료 코드 1)
		if (const int idx = args.indexOf(QStringLiteral("--picture-test")); idx > 0 && idx + 1 < args.size())
			QTimer::singleShot(2000, &window, [&window, path = args[idx + 1]]() { goyo::ui::runPictureTest(window.studioForTest(), path); });
		// --show <창>: 화면 확인용으로 창을 연다 (예: input:1:3 = 1번 입력 설정의 네 번째 탭)
		if (const int idx = args.indexOf(QStringLiteral("--show")); idx > 0 && idx + 1 < args.size())
			QTimer::singleShot(2500, &window, [&window, what = args[idx + 1]]() { window.showForTest(what); });
		// --add-input-test <발표 파일>: 입력 선택 창의 모든 항목을 그림으로 저장(임시 폴더 goyo-add-input-test)하고, PowerPoint·사진 입력을
		// 만들어 슬라이드를 넘겨 본다. 결과는 로그에 남기고 앱은 켜 둔다
		if (const int idx = args.indexOf(QStringLiteral("--add-input-test")); idx > 0 && idx + 1 < args.size())
			QTimer::singleShot(2000, &window, [&window, path = args[idx + 1]]() { window.runAddInputTest(path); });
		// --playlist-test <초>: 프로젝트의 입력 전부로 플레이리스트(반복)를 만들어 녹화하며 진행하고 정한 시간 뒤 종료
		if (const int idx = args.indexOf(QStringLiteral("--playlist-test")); idx > 0 && idx + 1 < args.size()) {
			const int seconds = std::max(3, args[idx + 1].toInt());
			QTimer::singleShot(2000, &window, [&window, seconds]() { window.runPlaylistForTest(seconds); });
		}
		// --macro-test <초>: 매크로 창을 띄우고 단축키가 있는 첫 매크로를 키 입력으로 실행, 정한 시간 뒤 종료
		if (const int idx = args.indexOf(QStringLiteral("--macro-test")); idx > 0 && idx + 1 < args.size()) {
			const int seconds = std::max(3, args[idx + 1].toInt());
			QTimer::singleShot(2000, &window, [&window, seconds]() { window.runMacroForTest(seconds); });
		}
		// --bus-test <초>: BUS A 볼륨·마스터 음소거·입력 음소거를 단계별로 바꾸며 트랙 1·2 레벨을 로그에 남기고 종료
		if (const int idx = args.indexOf(QStringLiteral("--bus-test")); idx > 0 && idx + 1 < args.size()) {
			const int seconds = std::max(2, args[idx + 1].toInt());
			QTimer::singleShot(3000, &window, [&window, seconds]() { window.runBusTest(seconds); });
		}
		// --bus-out-test <초>: BUS A를 시스템 기본 출력으로 아주 작게(-50 dB) 내보내고, 장치가 받아 간 양·크기를 로그에 남기고 종료
		if (const int idx = args.indexOf(QStringLiteral("--bus-out-test")); idx > 0 && idx + 1 < args.size()) {
			const int seconds = std::max(2, args[idx + 1].toInt());
			QTimer::singleShot(3000, &window, [&window, seconds]() { window.runBusOutputTest(seconds); });
		}
		// --bus-fade-test <ms>: AFV 입력을 페이드·FTB·오버레이로 올리고 내리며 MASTER·BUS A 레벨을 0.1초마다 로그에 남기고 종료
		if (const int idx = args.indexOf(QStringLiteral("--bus-fade-test")); idx > 0 && idx + 1 < args.size()) {
			const int ms = std::max(500, args[idx + 1].toInt());
			QTimer::singleShot(3000, &window, [&window, ms]() { window.runBusFadeTest(ms); });
		}
		// --headphone-test <초>: 헤드폰을 시스템 기본 출력으로 아주 작게 내보내며 볼륨·솔로·음소거 단계마다 레벨을 로그에 남기고 종료
		if (const int idx = args.indexOf(QStringLiteral("--headphone-test")); idx > 0 && idx + 1 < args.size()) {
			const int seconds = std::max(2, args[idx + 1].toInt());
			QTimer::singleShot(3000, &window, [&window, seconds]() { window.runHeadphoneTest(seconds); });
		}
		// --crash-test: 크래시 로그가 남는지 확인하는 시험용 (3초 뒤 잘못된 메모리 접근)
		if (args.contains(QStringLiteral("--crash-test")))
			QTimer::singleShot(3000, []() {
				blog(LOG_WARNING, "[goyo] --crash-test: 일부러 크래시를 냅니다");
				volatile int *bad = nullptr;
				*bad = 1;
			});
		exitCode = QApplication::exec();
	}

	core.shutdown();
	return exitCode;
}
