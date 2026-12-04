// SPDX-License-Identifier: GPL-2.0-or-later
// 앱 업데이트 (D-046). UI와 분리된 core 계층.
//
// 흐름: 확인(check) → 내려받기(download, 크기·SHA-256 검사) → 준비(stage: 압축 풀기·번들 id·버전·서명 검사)
//       → 설치(launchInstaller: 앱이 끝난 뒤 도우미 스크립트가 바꿔 끼우고 다시 실행)
// 이전 버전은 백업해 두고 rollback으로 되돌린다 (현재 ↔ 백업 맞바꾸기).
//
// 업데이트 정보 파일(goyo-update.json) 형식:
// {
//   "app": "GOYO LIVE STUDIO", "version": "0.2.0", "date": "2026-12-04",
//   "engine": "33.0.1",                 // 이 버전에 들어 있는 libobs 버전
//   "minimum_os": { "macos": "13.0" },
//   "notes": "바뀐 내용 (여러 줄)",
//   "assets": { "macos-arm64": { "url": "GoyoLiveStudio-0.2.0-macos-arm64.zip", "sha256": "…", "size": 123 } }
// }
// url은 정보 파일 위치 기준 상대 경로도 된다. 정보 파일 주소는 https:// · http:// · 로컬 파일 모두 된다.
#pragma once

#include <QByteArray>
#include <QPointer>
#include <QString>
#include <QUrl>

#include <functional>

class QCryptographicHash;
class QFile;
class QNetworkAccessManager;
class QNetworkReply;

namespace goyo::core {

struct UpdateInfo {
	QString version;   // 새 앱 버전
	QString engine;    // 새 버전의 libobs 버전 (모르면 빈 값)
	QString date;
	QString notes;
	QString minimumOs; // 이 플랫폼 최소 OS (모르면 빈 값)
	QUrl url;          // 내려받을 파일 (절대 주소)
	QByteArray sha256; // 소문자 16진수
	qint64 size = 0;
};

// core 계층은 moc를 쓰지 않으므로 알림은 콜백 (메인 스레드에서 불림)
class Updater {
public:
	Updater();
	~Updater();
	Updater(const Updater &) = delete;
	Updater &operator=(const Updater &) = delete;

	std::function<void(bool ok, bool available, const QString &error)> onChecked;
	std::function<void(qint64 received, qint64 total)> onProgress;
	std::function<void(bool ok, const QString &error)> onDownloaded;

	// ---- 정보 ----
	static QString currentVersion();
	static QString engineVersion();
	// 이 플랫폼의 assets 키 (macos-arm64, macos-x86_64, windows-x64)
	static QString platformKey();
	// a < b 이면 음수, 같으면 0, 크면 양수 (숫자 마디별 비교: 0.10.0 > 0.9.3)
	static int compareVersions(const QString &a, const QString &b);
	// 지금 실행 중인 앱 번들 경로 (macOS .app). 없으면 빈 값
	static QString bundlePath();

	// ---- 설정 (앱 설정에 저장) ----
	static QUrl feedUrl();
	static void setFeedUrl(const QUrl &url);
	static bool autoCheck();
	static void setAutoCheck(bool on);
	static QString skippedVersion();
	static void setSkippedVersion(const QString &version);
	// 자동 확인할 때가 됐는지 (하루 한 번)
	static bool autoCheckDue();

	// ---- 확인·내려받기 ----
	void check();
	void download(const UpdateInfo &info);
	void cancel();
	bool busy() const { return reply_ != nullptr; }
	const UpdateInfo &lastInfo() const { return info_; }
	bool hasAvailable() const { return available_; }

	// ---- 설치 ----
	// 내려받은 파일을 풀고 검사한다. 성공하면 설치 준비 완료
	bool stage(QString *error);
	// 바꿔 끼울 수 있는지 (번들 위치에 쓸 수 있는지 등). 안 되면 이유
	static bool canInstall(QString *reason);
	// 도우미를 띄운다. true면 호출한 쪽이 앱을 바로 끝내야 한다. reopen: 다시 실행할 때 열 프로젝트 (빈 값 가능)
	bool launchInstaller(const QString &reopen, QString *error);

	// ---- 되돌리기 ----
	static bool hasBackup();
	static QString backupVersion();
	static bool launchRollback(const QString &reopen, QString *error);

	// 지난 실행에서 업데이트를 설치했다면 결과 (시작할 때 한 번). from이 비면 없음
	static void takeInstallResult(QString *from, QString *to, bool *ok);

private:
	void finishCheck();
	void emitChecked(bool ok, bool available, const QString &error);
	void emitDownloaded(bool ok, const QString &error);
	void finishDownload();
	static bool launchSwap(const QString &newApp, const QString &reopen, QString *error);

	QNetworkAccessManager *net_ = nullptr;
	QPointer<QNetworkReply> reply_;
	QFile *file_ = nullptr;
	QCryptographicHash *hash_ = nullptr;
	UpdateInfo info_;
	bool available_ = false;
	QString downloadPath_; // 내려받은 파일
	QString stagedApp_;    // 풀어서 검사를 마친 새 앱
};

} // namespace goyo::core
