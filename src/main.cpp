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
#ifdef GOYO_TEST_MEDIA_PATH
		const std::string testMedia = GOYO_TEST_MEDIA_PATH;
#else
		const std::string testMedia;
#endif
		goyo::ui::MainWindow window(testMedia);
		window.show();
		exitCode = QApplication::exec();
	}

	core.shutdown();
	return exitCode;
}
