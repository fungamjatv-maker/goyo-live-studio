// SPDX-License-Identifier: GPL-2.0-or-later
// Windows 슬라이드 내보내기 (D-061): PowerShell에서 PowerPoint COM 개체로 Presentation.Export(폴더, "PNG", 가로, 세로).
// PowerPoint는 Slide1.PNG, Slide2.PNG … 로 저장하므로 slide_001.png … 로 이름을 바꾼다.
// (Windows에서는 아직 실행 확인 전)
#include "core/Slides.h"

#include <obs.h>

#include <QDir>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QString>

namespace goyo::core::slides {

bool exportImpl(const QString &presentation, const QString &folder, uint32_t width, uint32_t height,
		const std::atomic<bool> &cancel, std::string &error)
{
	const QString script = QStringLiteral(
		"$ErrorActionPreference = 'Stop'\n"
		"$app = New-Object -ComObject PowerPoint.Application\n"
		"$p = $app.Presentations.Open($env:GOYO_PRES, $true, $false, $false)\n"
		// 슬라이드 비율을 지키며 화면을 덮는 크기로
		"$w = $p.PageSetup.SlideWidth; $h = $p.PageSetup.SlideHeight\n"
		"$s = [Math]::Max([int]$env:GOYO_W / $w, [int]$env:GOYO_H / $h)\n"
		"$p.Export($env:GOYO_OUT, 'PNG', [int][Math]::Round($w * $s), [int][Math]::Round($h * $s))\n"
		"$p.Close()\n"
		"if ($app.Presentations.Count -eq 0) { $app.Quit() }\n");
	QProcess p;
	// 경로는 환경 변수로 넘긴다 (-Command 뒤의 인수는 명령으로 다시 해석되어 공백·특수문자에서 깨진다)
	QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
	env.insert(QStringLiteral("GOYO_PRES"), QDir::toNativeSeparators(presentation));
	env.insert(QStringLiteral("GOYO_OUT"), QDir::toNativeSeparators(folder));
	env.insert(QStringLiteral("GOYO_W"), QString::number(width));
	env.insert(QStringLiteral("GOYO_H"), QString::number(height));
	p.setProcessEnvironment(env);
	p.start(QStringLiteral("powershell.exe"), {QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"),
						   QStringLiteral("-Command"), script});
	for (int waited = 0; !p.waitForFinished(200); waited += 200) {
		if (p.state() == QProcess::NotRunning)
			break;
		if (cancel || waited > 10 * 60 * 1000) {
			p.kill();
			p.waitForFinished();
			error = "PowerPoint is not responding (10 minutes).";
			return false;
		}
	}
	if (p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0) {
		blog(LOG_WARNING, "[slides] powershell: %s", p.readAllStandardError().constData());
		error = "PowerPoint was unable to open or export the file. Please check that PowerPoint is installed, save and close any open "
			"copy of PowerPoint and try again.";
		return false;
	}
	const QRegularExpression re(QStringLiteral("^slide(\\d+)\\.png$"), QRegularExpression::CaseInsensitiveOption);
	QDir dir(folder);
	for (const QString &name : dir.entryList(QDir::Files)) {
		const auto m = re.match(name);
		if (m.hasMatch())
			dir.rename(name, QStringLiteral("slide_%1.png").arg(m.captured(1).toInt(), 3, 10, QLatin1Char('0')));
	}
	return true;
}

} // namespace goyo::core::slides
