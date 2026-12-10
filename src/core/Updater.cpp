// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/Updater.h"

#include "core/Logging.h"

#include <obs.h>

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QOperatingSystemVersion>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>
#include <QSysInfo>
#include <QVersionNumber>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>

#include <vector>
#endif

#ifndef GOYO_VERSION
#define GOYO_VERSION "0.0.0"
#endif
#ifndef GOYO_UPDATE_FEED
#define GOYO_UPDATE_FEED ""
#endif

namespace goyo::core {

namespace {

constexpr const char *kBundleId = "studio.goyo.live";
constexpr const char *kAppName = "GoyoLiveStudio.app";

const QString kFeedKey = QStringLiteral("update/feedUrl");
const QString kAutoKey = QStringLiteral("update/autoCheck");
const QString kSkipKey = QStringLiteral("update/skipVersion");
const QString kLastKey = QStringLiteral("update/lastCheck");
const QString kFromKey = QStringLiteral("update/pendingFrom");
const QString kToKey = QStringLiteral("update/pendingTo");

QString cacheDir()
{
	return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/updates");
}

// 이전 버전 보관 위치 (앱 데이터 폴더. 되돌리기에 씀)
QString backupApp()
{
	return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/backup/") +
	       QLatin1String(kAppName);
}

// .app 번들의 Info.plist 값
QString plistValue(const QString &app, const QString &key)
{
	const QString plist = app + QStringLiteral("/Contents/Info.plist");
	if (!QFileInfo::exists(plist))
		return {};
	QSettings s(plist, QSettings::NativeFormat);
	return s.value(key).toString();
}

QString normalizeVersion(QString v)
{
	v = v.trimmed();
	if (v.startsWith(QLatin1Char('v')) || v.startsWith(QLatin1Char('V')))
		v.remove(0, 1);
	return v;
}

// 외부 명령 실행 (끝날 때까지 기다림). 실패하면 출력을 error에
bool run(const QString &program, const QStringList &args, QString *error, int timeoutMs = 120000)
{
	QProcess p;
	p.setProcessChannelMode(QProcess::MergedChannels);
	p.start(program, args);
	if (!p.waitForFinished(timeoutMs) || p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0) {
		if (error)
			*error = QStringLiteral("%1 failed: %2").arg(QFileInfo(program).fileName(),
								  QString::fromUtf8(p.readAll()).trimmed());
		return false;
	}
	return true;
}

// 앱이 끝나기를 기다렸다가 번들을 맞바꾸고 다시 실행하는 도우미 (macOS)
// 새 앱 → 현재 위치, 현재 앱 → 백업 위치. 되돌리기는 "새 앱"으로 백업을 주면 둘이 맞바뀐다
// 어느 단계든 실패하면 원래 앱을 제자리에 두고 다시 실행한다
constexpr const char *kSwapScript = R"SH(#!/bin/bash
# GOYO LIVE STUDIO 업데이트 도우미 (앱이 만든 임시 파일)
PID="$1"; CUR="$2"; NEW="$3"; BACKUP="$4"; LOG="$5"; REOPEN="$6"
exec >>"$LOG" 2>&1
echo "[$(date '+%F %T')] 업데이트 도우미 시작: $NEW -> $CUR (이전 버전 보관: $BACKUP)"
relaunch() {
  if [ -n "$REOPEN" ] && [ -f "$REOPEN" ]; then open -n "$CUR" --args "$REOPEN"; else open -n "$CUR"; fi
}
for i in $(seq 1 300); do kill -0 "$PID" 2>/dev/null || break; sleep 0.2; done
if kill -0 "$PID" 2>/dev/null; then echo "앱이 60초 안에 끝나지 않아 멈춤"; exit 1; fi
TMP="$BACKUP.swap"
rm -rf "$TMP"
mkdir -p "$(dirname "$BACKUP")"
if ! mv "$CUR" "$TMP"; then echo "현재 앱을 옮기지 못함 (바꾸지 않음)"; relaunch; exit 1; fi
if ! mv "$NEW" "$CUR"; then echo "새 앱을 넣지 못함, 원래대로 되돌림"; mv "$TMP" "$CUR"; relaunch; exit 1; fi
rm -rf "$BACKUP"
mv "$TMP" "$BACKUP" || echo "이전 버전 보관 실패 (업데이트는 됨)"
xattr -dr com.apple.quarantine "$CUR" 2>/dev/null
echo "[$(date '+%F %T')] 바꿔 끼움 완료, 다시 실행"
relaunch
)SH";

} // namespace

Updater::Updater() : net_(new QNetworkAccessManager()) {}

Updater::~Updater()
{
	cancel();
	delete net_;
}

void Updater::emitChecked(bool ok, bool available, const QString &error)
{
	if (onChecked)
		onChecked(ok, available, error);
}

void Updater::emitDownloaded(bool ok, const QString &error)
{
	if (onDownloaded)
		onDownloaded(ok, error);
}

// ---------------------------------------------------------------- 정보

QString Updater::currentVersion()
{
	// macOS는 Qt가 Info.plist(CFBundleVersion)에서 읽는다. 없으면 빌드할 때 넣은 버전
	// 윈도우는 실행 파일의 버전 정보(0.8.2.0처럼 네 자리)를 읽으므로 세 자리로 맞춘다
	QString v = QCoreApplication::applicationVersion();
	if (v.isEmpty())
		v = QStringLiteral(GOYO_VERSION);
	const QStringList parts = v.split(QLatin1Char('.'));
	return parts.size() > 3 ? parts.mid(0, 3).join(QLatin1Char('.')) : v;
}

QString Updater::engineVersion()
{
	return QString::fromUtf8(obs_get_version_string());
}

QString Updater::platformKey()
{
#if defined(Q_OS_MACOS)
	const QString arch = QSysInfo::currentCpuArchitecture();
	return QStringLiteral("macos-") + (arch == QLatin1String("arm64") ? QStringLiteral("arm64") : QStringLiteral("x86_64"));
#elif defined(Q_OS_WIN)
	return QStringLiteral("windows-x64");
#else
	return QStringLiteral("unknown");
#endif
}

int Updater::compareVersions(const QString &a, const QString &b)
{
	return QVersionNumber::compare(QVersionNumber::fromString(normalizeVersion(a)),
				       QVersionNumber::fromString(normalizeVersion(b)));
}

QString Updater::bundlePath()
{
#if defined(Q_OS_MACOS)
	// .../GoyoLiveStudio.app/Contents/MacOS/실행 파일
	QDir dir(QCoreApplication::applicationDirPath());
	if (dir.cdUp() && dir.cdUp() && dir.absolutePath().endsWith(QStringLiteral(".app")))
		return dir.absolutePath();
#endif
	return {};
}

// ---------------------------------------------------------------- 설정

QUrl Updater::feedUrl()
{
	// 사용자가 정한 주소가 없으면 빌드에 넣은 기본 주소 (GitHub 릴리스)
	const QString v = QSettings().value(kFeedKey).toString();
	return QUrl(v.isEmpty() ? QStringLiteral(GOYO_UPDATE_FEED) : v);
}

void Updater::setFeedUrl(const QUrl &url)
{
	QSettings().setValue(kFeedKey, url.toString());
}

bool Updater::autoCheck()
{
	return QSettings().value(kAutoKey, true).toBool();
}

void Updater::setAutoCheck(bool on)
{
	QSettings().setValue(kAutoKey, on);
}

QString Updater::skippedVersion()
{
	return QSettings().value(kSkipKey).toString();
}

void Updater::setSkippedVersion(const QString &version)
{
	QSettings().setValue(kSkipKey, version);
}

bool Updater::autoCheckDue()
{
	if (!autoCheck() || !feedUrl().isValid() || feedUrl().isEmpty())
		return false;
	const QDateTime last = QSettings().value(kLastKey).toDateTime();
	return !last.isValid() || last.secsTo(QDateTime::currentDateTimeUtc()) >= 24 * 3600;
}

// ---------------------------------------------------------------- 확인

void Updater::check()
{
	cancel();
	available_ = false;
	const QUrl url = feedUrl();
	if (url.isEmpty() || !url.isValid()) {
		emitChecked(false, false, QStringLiteral("No update address has been set"));
		return;
	}
	QNetworkRequest request(url);
	request.setTransferTimeout(15000);
	request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
	request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("GOYO-LIVE-STUDIO/%1").arg(currentVersion()));
	reply_ = net_->get(request);
	QObject::connect(reply_, &QNetworkReply::finished, net_, [this]() { finishCheck(); });
}

void Updater::finishCheck()
{
	QNetworkReply *reply = reply_;
	reply_ = nullptr;
	if (!reply)
		return;
	reply->deleteLater();
	if (reply->error() != QNetworkReply::NoError) {
		emitChecked(false, false, QStringLiteral("Unable to read the update information: %1").arg(reply->errorString()));
		return;
	}
	QJsonParseError parseError;
	const QJsonDocument doc = QJsonDocument::fromJson(reply->readAll(), &parseError);
	if (!doc.isObject()) {
		emitChecked(false, false, QStringLiteral("Invalid update information: %1").arg(parseError.errorString()));
		return;
	}
	const QJsonObject root = doc.object();
	UpdateInfo info;
	info.version = normalizeVersion(root.value(QStringLiteral("version")).toString());
	info.engine = root.value(QStringLiteral("engine")).toString();
	info.date = root.value(QStringLiteral("date")).toString();
	info.notes = root.value(QStringLiteral("notes")).toString();
	if (QVersionNumber::fromString(info.version).isNull()) {
		emitChecked(false, false, QStringLiteral("The update information has no version"));
		return;
	}
	const QJsonObject asset = root.value(QStringLiteral("assets")).toObject().value(platformKey()).toObject();
	if (asset.isEmpty()) {
		emitChecked(false, false,
			     QStringLiteral("No update file for this computer (%1). New version: %2").arg(platformKey(), info.version));
		return;
	}
	// 상대 주소는 "요청한" 정보 파일 주소 기준으로 푼다. GitHub releases/latest/download/… 는 다른 서버로
	// 넘겨지므로(redirect) 넘겨진 주소 기준으로 풀면 틀린 주소가 된다
	info.url = reply->request().url().resolved(QUrl(asset.value(QStringLiteral("url")).toString()));
	info.sha256 = asset.value(QStringLiteral("sha256")).toString().trimmed().toLower().toLatin1();
	info.size = qint64(asset.value(QStringLiteral("size")).toDouble());
	if (info.sha256.size() != 64 || !info.url.isValid()) {
		emitChecked(false, false, QStringLiteral("The update information has no file address or SHA-256"));
		return;
	}
#if defined(Q_OS_MACOS)
	info.minimumOs = root.value(QStringLiteral("minimum_os")).toObject().value(QStringLiteral("macos")).toString();
#elif defined(Q_OS_WIN)
	info.minimumOs = root.value(QStringLiteral("minimum_os")).toObject().value(QStringLiteral("windows")).toString();
#endif
	info_ = info;
	QSettings().setValue(kLastKey, QDateTime::currentDateTimeUtc());

	available_ = compareVersions(info.version, currentVersion()) > 0;
	if (available_ && !info.minimumOs.isEmpty()) {
		const QVersionNumber need = QVersionNumber::fromString(info.minimumOs);
		if (QOperatingSystemVersion::current().version() < need) {
			available_ = false;
			emitChecked(false, false,
				     QStringLiteral("Version %1 requires OS %2 or later").arg(info.version, info.minimumOs));
			return;
		}
	}
	blog(LOG_INFO, "[update] 확인: 현재 %s, 최신 %s (엔진 %s)", qUtf8Printable(currentVersion()),
	     qUtf8Printable(info.version), qUtf8Printable(info.engine));
	emitChecked(true, available_, QString());
}

// ---------------------------------------------------------------- 내려받기

void Updater::download(const UpdateInfo &info)
{
	cancel();
	info_ = info;
	stagedApp_.clear();
	QDir().mkpath(cacheDir());
	QString name = QFileInfo(info.url.path()).fileName();
	if (name.isEmpty())
		name = QStringLiteral("update.zip");
	downloadPath_ = cacheDir() + QLatin1Char('/') + name;
	QFile::remove(downloadPath_);
	file_ = new QFile(downloadPath_);
	if (!file_->open(QIODevice::WriteOnly)) {
		const QString err = file_->errorString();
		delete file_;
		file_ = nullptr;
		emitDownloaded(false, QStringLiteral("Unable to create a temporary file: %1").arg(err));
		return;
	}
	hash_ = new QCryptographicHash(QCryptographicHash::Sha256);
	QNetworkRequest request(info.url);
	request.setTransferTimeout(30000); // 30초 동안 아무것도 안 오면 끊음
	request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("GOYO-LIVE-STUDIO/%1").arg(currentVersion()));
	reply_ = net_->get(request);
	QObject::connect(reply_, &QNetworkReply::readyRead, net_, [this]() {
		if (!reply_ || !file_)
			return;
		const QByteArray chunk = reply_->readAll();
		file_->write(chunk);
		hash_->addData(chunk);
	});
	QObject::connect(reply_, &QNetworkReply::downloadProgress, net_, [this](qint64 received, qint64 total) {
		if (onProgress)
			onProgress(received, total > 0 ? total : info_.size);
	});
	QObject::connect(reply_, &QNetworkReply::finished, net_, [this]() { finishDownload(); });
}

void Updater::finishDownload()
{
	QNetworkReply *reply = reply_;
	reply_ = nullptr;
	if (!reply)
		return;
	reply->deleteLater();
	if (file_ && reply->bytesAvailable() > 0) {
		const QByteArray rest = reply->readAll();
		file_->write(rest);
		hash_->addData(rest);
	}
	const qint64 written = file_ ? file_->size() : 0;
	if (file_)
		file_->close();
	delete file_;
	file_ = nullptr;
	const QByteArray digest = hash_ ? hash_->result().toHex() : QByteArray();
	delete hash_;
	hash_ = nullptr;

	QString error;
	if (reply->error() != QNetworkReply::NoError)
		error = QStringLiteral("Download failed: %1").arg(reply->errorString());
	else if (info_.size > 0 && written != info_.size)
		error = QStringLiteral("File size mismatch (received %1, expected %2 bytes)").arg(written).arg(info_.size);
	else if (digest != info_.sha256)
		error = QStringLiteral("The file check (SHA-256) failed. The file is damaged or has been changed");
	if (!error.isEmpty()) {
		QFile::remove(downloadPath_);
		blog(LOG_WARNING, "[update] %s", qUtf8Printable(error));
		emitDownloaded(false, error);
		return;
	}
	blog(LOG_INFO, "[update] 내려받기 완료: %s (%lld 바이트, SHA-256 맞음)", qUtf8Printable(downloadPath_),
	     (long long)written);
	emitDownloaded(true, QString());
}

void Updater::cancel()
{
	if (reply_) {
		QNetworkReply *reply = reply_;
		reply_ = nullptr;
		reply->disconnect(net_);
		reply->abort();
		reply->deleteLater();
	}
	if (file_) {
		file_->close();
		delete file_;
		file_ = nullptr;
		QFile::remove(downloadPath_);
	}
	delete hash_;
	hash_ = nullptr;
}

// ---------------------------------------------------------------- 설치

bool Updater::stage(QString *error)
{
#if defined(Q_OS_MACOS)
	if (downloadPath_.isEmpty() || !QFileInfo::exists(downloadPath_)) {
		*error = QStringLiteral("The downloaded file is missing");
		return false;
	}
	const QString staging = cacheDir() + QStringLiteral("/staging");
	QDir(staging).removeRecursively();
	QDir().mkpath(staging);
	// ditto: 확장 속성·심볼릭 링크(프레임워크)를 그대로 푼다
	if (!run(QStringLiteral("/usr/bin/ditto"), {QStringLiteral("-x"), QStringLiteral("-k"), downloadPath_, staging}, error))
		return false;
	QString app;
	for (const QFileInfo &fi : QDir(staging).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
		if (fi.fileName().endsWith(QStringLiteral(".app"))) {
			app = fi.absoluteFilePath();
			break;
		}
	if (app.isEmpty()) {
		*error = QStringLiteral("The archive does not contain an app (.app)");
		return false;
	}
	if (plistValue(app, QStringLiteral("CFBundleIdentifier")) != QLatin1String(kBundleId)) {
		*error = QStringLiteral("The file belongs to another program (different bundle id)");
		return false;
	}
	const QString version = plistValue(app, QStringLiteral("CFBundleShortVersionString"));
	if (compareVersions(version, info_.version) != 0) {
		*error = QStringLiteral("The version in the file (%1) does not match the update information (%2)").arg(version, info_.version);
		return false;
	}
	// 서명이 깨지지 않았는지 (지금은 ad-hoc 서명. 배포 서명을 쓰면 서명자도 확인하게 바꿀 것)
	if (!run(QStringLiteral("/usr/bin/codesign"),
		 {QStringLiteral("--verify"), QStringLiteral("--deep"), QStringLiteral("--strict"), app}, error)) {
		*error = QStringLiteral("App signature check failed: ") + *error;
		return false;
	}
	run(QStringLiteral("/usr/bin/xattr"), {QStringLiteral("-dr"), QStringLiteral("com.apple.quarantine"), app}, nullptr);
	stagedApp_ = app;
	blog(LOG_INFO, "[update] 설치 준비 완료: %s (%s)", qUtf8Printable(app), qUtf8Printable(version));
	return true;
#elif defined(Q_OS_WIN)
	// 윈도우: 내려받은 파일은 Inno Setup 설치 파일(.exe). 크기·SHA-256은 내려받을 때 확인했다.
	// 파일 안의 제품 이름과 버전이 업데이트 정보와 같은지 한 번 더 본다
	if (downloadPath_.isEmpty() || !QFileInfo::exists(downloadPath_) ||
	    !downloadPath_.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive)) {
		*error = QStringLiteral("The downloaded installer is missing");
		return false;
	}
	const std::wstring path = downloadPath_.toStdWString();
	DWORD handle = 0;
	const DWORD size = GetFileVersionInfoSizeW(path.c_str(), &handle);
	std::vector<char> data(size);
	VS_FIXEDFILEINFO *fixed = nullptr;
	UINT len = 0;
	if (!size || !GetFileVersionInfoW(path.c_str(), 0, size, data.data()) ||
	    !VerQueryValueW(data.data(), L"\\", reinterpret_cast<void **>(&fixed), &len) || !fixed) {
		*error = QStringLiteral("The installer has no version information");
		return false;
	}
	const QString version = QStringLiteral("%1.%2.%3")
					.arg(HIWORD(fixed->dwFileVersionMS))
					.arg(LOWORD(fixed->dwFileVersionMS))
					.arg(HIWORD(fixed->dwFileVersionLS));
	if (compareVersions(version, info_.version) != 0) {
		*error = QStringLiteral("The version in the file (%1) does not match the update information (%2)").arg(version, info_.version);
		return false;
	}
	QString product;
	struct Translation {
		WORD language, codepage;
	} *tr = nullptr;
	if (VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void **>(&tr), &len) && tr &&
	    len >= sizeof(Translation)) {
		wchar_t key[64];
		swprintf(key, 64, L"\\StringFileInfo\\%04x%04x\\ProductName", tr->language, tr->codepage);
		wchar_t *value = nullptr;
		if (VerQueryValueW(data.data(), key, reinterpret_cast<void **>(&value), &len) && value)
			product = QString::fromWCharArray(value).trimmed();
	}
	if (product != QLatin1String("GOYO LIVE STUDIO")) {
		*error = QStringLiteral("The file belongs to another program (%1)").arg(product);
		return false;
	}
	stagedApp_ = downloadPath_;
	blog(LOG_INFO, "[update] 설치 준비 완료: %s (%s)", qUtf8Printable(downloadPath_), qUtf8Printable(version));
	return true;
#else
	Q_UNUSED(error)
	*error = QStringLiteral("Installing updates is not yet supported on this platform");
	return false;
#endif
}

bool Updater::canInstall(QString *reason)
{
#if defined(Q_OS_MACOS)
	const QString app = bundlePath();
	if (app.isEmpty()) {
		*reason = QStringLiteral("Unable to find the app bundle");
		return false;
	}
	if (app.contains(QStringLiteral("/AppTranslocation/"))) {
		*reason = QStringLiteral("The app is running from a temporary location. Move it to the Applications folder and start it again");
		return false;
	}
	const QFileInfo parent(QFileInfo(app).absolutePath());
	if (!parent.isWritable() || !QFileInfo(app).isWritable()) {
		*reason = QStringLiteral("No permission to write to the folder containing the app (%1)").arg(parent.absoluteFilePath());
		return false;
	}
	return true;
#elif defined(Q_OS_WIN)
	Q_UNUSED(reason)
	return true; // 설치 파일이 관리자 권한을 직접 묻는다
#else
	*reason = QStringLiteral("Installing updates is not yet supported on this platform");
	return false;
#endif
}

bool Updater::launchSwap(const QString &newApp, const QString &reopen, QString *error)
{
	if (!canInstall(error))
		return false;
	QDir().mkpath(cacheDir());
	const QString script = cacheDir() + QStringLiteral("/goyo-update.sh");
	QFile f(script);
	if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		*error = QStringLiteral("Unable to create the update helper: %1").arg(f.errorString());
		return false;
	}
	f.write(kSwapScript);
	f.close();
	const QString log = QString::fromStdString(logging::logDir()) + QStringLiteral("/update.log");
	const QStringList args = {script,
				  QString::number(QCoreApplication::applicationPid()),
				  bundlePath(),
				  newApp,
				  backupApp(),
				  log,
				  reopen};
	if (!QProcess::startDetached(QStringLiteral("/bin/bash"), args)) {
		*error = QStringLiteral("Unable to start the update helper");
		return false;
	}
	blog(LOG_INFO, "[update] 도우미 실행: %s → %s (기록 %s)", qUtf8Printable(newApp), qUtf8Printable(bundlePath()),
	     qUtf8Printable(log));
	return true;
}

bool Updater::launchInstaller(const QString &reopen, QString *error)
{
	if (stagedApp_.isEmpty() || !QFileInfo::exists(stagedApp_)) {
		*error = QStringLiteral("The update is not ready to install");
		return false;
	}
#ifdef Q_OS_WIN
	// 설치 파일을 창 없이 조용히 실행한다 (관리자 확인만 뜸, D-105). /UPDATE=1이면 설치가 끝난 뒤 앱을 다시 띄운다(goyo.iss).
	// 관리자 권한 확인(UAC)이 필요할 수 있어 CreateProcess 대신 ShellExecuteEx로 연다
	Q_UNUSED(reopen)
	const std::wstring exe = QDir::toNativeSeparators(stagedApp_).toStdWString();
	const std::wstring params = L"/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /CLOSEAPPLICATIONS /UPDATE=1";
	SHELLEXECUTEINFOW sei = {};
	sei.cbSize = sizeof(sei);
	sei.fMask = SEE_MASK_NOASYNC;
	sei.lpVerb = L"open";
	sei.lpFile = exe.c_str();
	sei.lpParameters = params.c_str();
	sei.nShow = SW_SHOWNORMAL;
	if (!ShellExecuteExW(&sei)) {
		*error = QStringLiteral("Unable to start the installer (error %1)").arg(GetLastError());
		return false;
	}
	blog(LOG_INFO, "[update] 설치 파일 실행: %s", qUtf8Printable(stagedApp_));
#else
	if (!launchSwap(stagedApp_, reopen, error))
		return false;
#endif
	QSettings s;
	s.setValue(kFromKey, currentVersion());
	s.setValue(kToKey, info_.version);
	return true;
}

// ---------------------------------------------------------------- 되돌리기

bool Updater::hasBackup()
{
	return QFileInfo::exists(backupApp() + QStringLiteral("/Contents/Info.plist"));
}

QString Updater::backupVersion()
{
	return plistValue(backupApp(), QStringLiteral("CFBundleShortVersionString"));
}

bool Updater::launchRollback(const QString &reopen, QString *error)
{
	if (!hasBackup()) {
		*error = QStringLiteral("There is no previous version to restore");
		return false;
	}
	const QString to = backupVersion();
	// 백업을 "새 앱"으로 주면 현재 ↔ 백업이 맞바뀐다 (되돌린 뒤 다시 되돌리기 가능)
	if (!launchSwap(backupApp(), reopen, error))
		return false;
	QSettings s;
	s.setValue(kFromKey, currentVersion());
	s.setValue(kToKey, to);
	return true;
}

void Updater::takeInstallResult(QString *from, QString *to, bool *ok)
{
	QSettings s;
	*from = s.value(kFromKey).toString();
	*to = s.value(kToKey).toString();
	*ok = !from->isEmpty() && compareVersions(currentVersion(), *to) == 0;
	s.remove(kFromKey);
	s.remove(kToKey);
	// 내려받은 파일·풀어 둔 폴더 정리 (설치가 끝났으므로 필요 없음)
	if (!from->isEmpty())
		QDir(cacheDir()).removeRecursively();
}

} // namespace goyo::core
