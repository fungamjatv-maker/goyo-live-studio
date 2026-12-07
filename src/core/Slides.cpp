// SPDX-License-Identifier: GPL-2.0-or-later
// 슬라이드 준비 공통 부분 (D-061). 운영체제별 내보내기는 Slides_mac.cpp / Slides_win.cpp
#include "core/Slides.h"

#include "core/Logging.h"

#include <graphics/graphics.h>
#include <obs.h>

#include <QCollator>
#include <QColorSpace>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QStringList>

#include <algorithm>

namespace goyo::core::slides {

// Slides_mac.cpp / Slides_win.cpp: width×height를 덮는 크기로, 슬라이드 비율을 지켜 folder 안에 slide_001.png … 를 만든다. 실패하면 error에 이유
bool exportImpl(const QString &presentation, const QString &folder, uint32_t width, uint32_t height,
		const std::atomic<bool> &cancel, std::string &error);

namespace {

const QStringList kImageSuffixes = {QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"),
				    QStringLiteral("bmp"), QStringLiteral("tga"), QStringLiteral("gif"),
				    QStringLiteral("webp")};

// 같은 파일이면 같은 폴더: 경로 + 크기 + 수정 시각 + 화면 크기
QString folderFor(const QString &presentation, uint32_t width, uint32_t height)
{
	const QFileInfo info(presentation);
	const QString key = info.absoluteFilePath() + QLatin1Char('|') + QString::number(info.size()) +
			    QLatin1Char('|') + QString::number(info.lastModified().toMSecsSinceEpoch()) +
			    QStringLiteral("|v2|%1x%2").arg(width).arg(height);
	const QString hash = QString::fromLatin1(
		QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha1).toHex().left(16));
	return QDir(QString::fromStdString(logging::configDir())).filePath(QStringLiteral("slides/") + hash);
}

// 내보내기가 끝까지 되었다는 표시 (중간에 실패한 폴더를 다시 쓰지 않게)
const char *kDoneMark = ".done";

} // namespace

bool isPresentationFile(const std::string &path)
{
	const QString suffix = QFileInfo(QString::fromStdString(path)).suffix().toLower();
	return suffix == QLatin1String("pptx") || suffix == QLatin1String("ppt") || suffix == QLatin1String("pptm") ||
	       suffix == QLatin1String("ppsx") || suffix == QLatin1String("pps");
}

ExportResult exportPresentation(const std::string &presentation, const std::atomic<bool> &cancel)
{
	ExportResult r;
	const QString pres = QString::fromStdString(presentation);
	if (!QFileInfo::exists(pres)) {
		r.error = "Presentation file not found.";
		return r;
	}
	obs_video_info ovi = {};
	uint32_t width = 1920, height = 1080;
	if (obs_get_video_info(&ovi)) {
		width = ovi.base_width;
		height = ovi.base_height;
	}
	const QString folder = folderFor(pres, width, height);
	if (QFile::exists(QDir(folder).filePath(QString::fromLatin1(kDoneMark)))) {
		r.count = int(imagesInFolder(folder.toStdString()).size());
		if (r.count > 0) {
			r.ok = true;
			r.folder = folder.toStdString();
			return r;
		}
	}
	QDir(folder).removeRecursively();
	if (!QDir().mkpath(folder)) {
		r.error = "Unable to create the slide folder.";
		return r;
	}
	blog(LOG_INFO, "[slides] 내보내기 시작: %s → %s (%ux%u)", presentation.c_str(), folder.toUtf8().constData(),
	     width, height);
	if (!exportImpl(pres, folder, width, height, cancel, r.error)) {
		blog(LOG_WARNING, "[slides] 내보내기 실패: %s", cancel ? "취소" : r.error.c_str());
		if (cancel)
			r.error.clear();
		QDir(folder).removeRecursively();
		return r;
	}
	const std::vector<std::string> files = imagesInFolder(folder.toStdString());
	if (files.empty()) {
		r.error = "No slide images were created.";
		QDir(folder).removeRecursively();
		return r;
	}
	QFile mark(QDir(folder).filePath(QString::fromLatin1(kDoneMark)));
	if (!mark.open(QIODevice::WriteOnly))
		blog(LOG_WARNING, "[slides] 완료 표시를 쓰지 못함 (다음에 다시 내보냄)");
	mark.close();
	r.ok = true;
	r.folder = folder.toStdString();
	r.count = int(files.size());
	blog(LOG_INFO, "[slides] 내보내기 끝: 슬라이드 %d장", r.count);
	return r;
}

std::vector<std::string> imagesInFolder(const std::string &folder)
{
	QDir dir(QString::fromStdString(folder));
	if (folder.empty() || !dir.exists())
		return {};
	QStringList names;
	for (const QFileInfo &info : dir.entryInfoList(QDir::Files | QDir::NoDotAndDotDot))
		if (kImageSuffixes.contains(info.suffix().toLower()))
			names << info.fileName();
	QCollator collator;
	collator.setNumericMode(true);
	collator.setCaseSensitivity(Qt::CaseInsensitive);
	std::sort(names.begin(), names.end(),
		  [&collator](const QString &a, const QString &b) { return collator.compare(a, b) < 0; });
	std::vector<std::string> out;
	out.reserve(size_t(names.size()));
	for (const QString &n : names)
		out.push_back(dir.filePath(n).toStdString());
	return out;
}

namespace {
// Qt가 못 읽는 형식(webp, tga 등)은 libobs로 읽는다
QImage loadWithObs(const std::string &path)
{
	gs_color_format format = GS_UNKNOWN;
	uint32_t cx = 0, cy = 0;
	uint8_t *data = gs_create_texture_file_data(path.c_str(), &format, &cx, &cy);
	if (!data)
		return {};
	QImage::Format qf = QImage::Format_Invalid;
	if (format == GS_RGBA)
		qf = QImage::Format_RGBA8888;
	else if (format == GS_BGRA)
		qf = QImage::Format_ARGB32;
	else if (format == GS_BGRX)
		qf = QImage::Format_RGB32;
	QImage image;
	if (qf != QImage::Format_Invalid)
		image = QImage(data, int(cx), int(cy), int(cx) * 4, qf).copy();
	bfree(data);
	return image;
}
} // namespace

QImage loadImage(const std::string &path, int maxWidth, int maxHeight)
{
	QImageReader reader(QString::fromStdString(path));
	reader.setAutoTransform(true);
	reader.setDecideFormatFromContent(true);
	QImage image = reader.read();
	if (image.isNull())
		image = loadWithObs(path);
	if (image.isNull())
		return image;
	if (image.width() > maxWidth || image.height() > maxHeight)
		image = image.scaled(maxWidth, maxHeight, Qt::KeepAspectRatio, Qt::SmoothTransformation);
	if (image.colorSpace().isValid() && image.colorSpace() != QColorSpace(QColorSpace::SRgb))
		image.convertToColorSpace(QColorSpace(QColorSpace::SRgb), QImage::Format_RGBA8888);
	return image;
}

bool isNear43(int width, int height)
{
	return double(width) / double(std::max(1, height)) < (4.0 / 3.0 + 16.0 / 9.0) / 2.0;
}

std::string naturalAspect(const std::string &path)
{
	const QSize size = QImageReader(QString::fromStdString(path)).size();
	return size.isValid() && isNear43(size.width(), size.height()) ? "4:3" : "16:9";
}

} // namespace goyo::core::slides
