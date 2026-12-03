// SPDX-License-Identifier: GPL-2.0-or-later
// GOYO LIVE STUDIO 진입점
#include "core/ObsCore.h"
#include "ui/MainWindow.h"
#include "ui/Theme.h"

#include <QApplication>
#include <QMessageBox>

#include <cstdio>

int main(int argc, char *argv[])
{
	QApplication app(argc, argv);
	QApplication::setApplicationName(QStringLiteral("GOYO LIVE STUDIO"));
	QApplication::setOrganizationName(QStringLiteral("GOYO"));
	app.setStyleSheet(goyo::ui::theme::styleSheet());

	goyo::core::ObsCore core;
	const auto startup = core.startup(goyo::core::VideoSettings{}, goyo::core::AudioSettings{});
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
#ifdef GOYO_TEST_MEDIA_PATH
		options.testMediaPath = GOYO_TEST_MEDIA_PATH;
#endif
		// 인자: --demo (테스트 입력으로 시작), 또는 프로젝트 파일 경로
		const QStringList args = QApplication::arguments();
		for (int i = 1; i < args.size(); ++i) {
			if (args[i] == QLatin1String("--demo"))
				options.demo = true;
			else if (!args[i].startsWith(QLatin1Char('-')))
				options.projectPath = args[i];
		}
		goyo::ui::MainWindow window(options);
		window.show();
		exitCode = QApplication::exec();
	}

	core.shutdown();
	return exitCode;
}
