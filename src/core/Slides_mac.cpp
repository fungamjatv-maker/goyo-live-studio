// SPDX-License-Identifier: GPL-2.0-or-later
// macOS 슬라이드 내보내기 (D-061)
// 1) Microsoft PowerPoint에 AppleScript로 "PDF로 저장"을 시킨다.
//    PowerPoint는 샌드박스 앱이라 AppleScript로 넘긴 경로가 이미 있는 파일이어야 쓸 수 있다 → 빈 PDF 파일을 먼저 만든다.
//    PowerPoint가 꺼져 있었으면 끝난 뒤 다시 끈다.
// 2) CoreGraphics로 PDF 쪽마다 width×height를 덮는 크기의 그림을 그려(비율 유지, 여백 없음) PNG로 저장한다.
#include "core/Slides.h"

#include <obs.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QString>
#include <QTemporaryDir>

#include <ApplicationServices/ApplicationServices.h>
#include <ImageIO/ImageIO.h>

#include <algorithm>
#include <cmath>

namespace goyo::core::slides {

namespace {

// argv 1 = 발표 파일 복사본, 2 = PDF 경로, 3 = 복사본 파일 이름.
// 열기에 실패하면 "active presentation"이 사용자의 다른 파일일 수 있으므로, 이름이 같은 것만 저장하고 닫는다.
// 파일 참조는 tell 밖에서 만든다. tell 안에서 만들면 경로 글자만 전달되어 샌드박스 권한이 따라가지 않고,
// PowerPoint가 "파일 액세스 부여" 창을 띄운다. 저장할 곳은 alias로 넘기면 아무것도 쓰지 않으므로 파일 URL로 넘긴다
const char *kScript = R"(on run argv
	set presFile to (POSIX file (item 1 of argv)) as alias
	set pdfFile to POSIX file (item 2 of argv)
	set copyName to item 3 of argv
	set wasRunning to application "Microsoft PowerPoint" is running
	with timeout of 600 seconds
		tell application "Microsoft PowerPoint"
			open presFile
			set pres to active presentation
			if (name of pres) is not copyName then error "opened another presentation" number 9001
			save pres in pdfFile as save as PDF
			close pres saving no
			if not wasRunning and (count of presentations) is 0 then quit
		end tell
	end timeout
end run)";

bool appInstalled()
{
	return QFile::exists(QStringLiteral("/Applications/Microsoft PowerPoint.app"));
}

bool renderPdf(const QString &pdfPath, const QString &folder, uint32_t width, uint32_t height,
	       const std::atomic<bool> &cancel, std::string &error)
{
	const QByteArray path = pdfPath.toUtf8();
	CFURLRef url = CFURLCreateFromFileSystemRepresentation(nullptr, reinterpret_cast<const UInt8 *>(path.constData()),
							       path.size(), false);
	CGPDFDocumentRef doc = url ? CGPDFDocumentCreateWithURL(url) : nullptr;
	if (url)
		CFRelease(url);
	if (!doc) {
		error = "Unable to open the PDF created by PowerPoint.";
		return false;
	}
	const size_t pages = CGPDFDocumentGetNumberOfPages(doc);
	CGColorSpaceRef rgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	bool ok = pages > 0;
	for (size_t i = 1; ok && i <= pages; ++i) {
		if (cancel) {
			ok = false;
			break;
		}
		CGPDFPageRef page = CGPDFDocumentGetPage(doc, i); // 빌린 참조
		const CGRect box = page ? CGPDFPageGetBoxRect(page, kCGPDFCropBox) : CGRectZero;
		if (box.size.width <= 0 || box.size.height <= 0) {
			ok = false;
			break;
		}
		const double scale = std::max(double(width) / box.size.width, double(height) / box.size.height);
		const size_t w = size_t(std::lround(box.size.width * scale)), h = size_t(std::lround(box.size.height * scale));
		CGContextRef ctx = CGBitmapContextCreate(nullptr, w, h, 8, 0, rgb,
							 kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
		if (!ctx) {
			ok = false;
			break;
		}
		CGContextSetRGBFillColor(ctx, 1, 1, 1, 1);
		CGContextFillRect(ctx, CGRectMake(0, 0, double(w), double(h)));
		CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
		CGContextScaleCTM(ctx, double(w) / box.size.width, double(h) / box.size.height);
		CGContextTranslateCTM(ctx, -box.origin.x, -box.origin.y);
		CGContextDrawPDFPage(ctx, page);

		CGImageRef image = CGBitmapContextCreateImage(ctx);
		CGContextRelease(ctx);
		const QByteArray out =
			QDir(folder).filePath(QStringLiteral("slide_%1.png").arg(int(i), 3, 10, QLatin1Char('0'))).toUtf8();
		CFURLRef outUrl = CFURLCreateFromFileSystemRepresentation(
			nullptr, reinterpret_cast<const UInt8 *>(out.constData()), out.size(), false);
		CGImageDestinationRef dest =
			outUrl ? CGImageDestinationCreateWithURL(outUrl, CFSTR("public.png"), 1, nullptr) : nullptr;
		if (dest && image) {
			CGImageDestinationAddImage(dest, image, nullptr);
			ok = CGImageDestinationFinalize(dest);
		} else {
			ok = false;
		}
		if (dest)
			CFRelease(dest);
		if (outUrl)
			CFRelease(outUrl);
		if (image)
			CGImageRelease(image);
	}
	CGColorSpaceRelease(rgb);
	CGPDFDocumentRelease(doc);
	if (!ok)
		error = "Unable to save the slide images.";
	return ok;
}

} // namespace

bool exportImpl(const QString &presentation, const QString &folder, uint32_t width, uint32_t height,
		const std::atomic<bool> &cancel, std::string &error)
{
	if (!appInstalled()) {
		error = "Microsoft PowerPoint must be installed.";
		return false;
	}
	// PowerPoint에 넘기는 파일은 임시 폴더에 둔다 (끝나면 폴더째 지워짐).
	QTemporaryDir work(QStringLiteral("/private/tmp/goyo-slides-XXXXXX"));
	if (!work.isValid()) {
		error = "Unable to create a temporary folder.";
		return false;
	}
	const QString copyName = QStringLiteral("goyo-%1.%2").arg(QFileInfo(folder).fileName(), QFileInfo(presentation).suffix().toLower());
	const QString copy = work.filePath(copyName);
	if (!QFile::copy(presentation, copy)) {
		error = "Unable to read the presentation file.";
		return false;
	}
	const QString pdf = work.filePath(QStringLiteral("presentation.pdf"));
	{
		QFile f(pdf); // PowerPoint 샌드박스: 이미 있는 파일에만 쓸 수 있다
		if (!f.open(QIODevice::WriteOnly)) {
			error = "Unable to create a temporary PDF file.";
			return false;
		}
	}
	QProcess p;
	p.start(QStringLiteral("/usr/bin/osascript"),
		{QStringLiteral("-e"), QString::fromUtf8(kScript), copy, pdf, copyName});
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
	const QString err = QString::fromUtf8(p.readAllStandardError()).trimmed();
	if (p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0) {
		blog(LOG_WARNING, "[slides] osascript: %s", err.toUtf8().constData());
		if (err.contains(QStringLiteral("-1743")))
			error = "GOYO Live Studio is not allowed to control PowerPoint. Enable Microsoft PowerPoint for GOYO Live Studio in "
				"System Settings > Privacy & Security > Automation.";
		else
			error = "PowerPoint was unable to open or save the file. Please save and close any open copy of PowerPoint "
				"and try again.";
		return false;
	}
	if (QFileInfo(pdf).size() == 0) {
		error = "PowerPoint was unable to save the PDF.";
		return false;
	}
	return renderPdf(pdf, folder, width, height, cancel, error);
}

} // namespace goyo::core::slides
