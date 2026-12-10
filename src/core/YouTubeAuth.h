// SPDX-License-Identifier: GPL-2.0-or-later
// 유튜브 계정 로그인 (vMix Social처럼 "Google로 로그인", D-107).
// 데스크톱 앱용 OAuth 2.0: 기본 브라우저에서 로그인 → 127.0.0.1의 임시 주소로 코드를 받음(PKCE) → 토큰.
// 새로 고침 토큰은 비밀값 저장소(자격 증명 관리자 · 키체인)에만 둔다. 접근 토큰은 메모리에만.
// 앱 등록 값(클라이언트 ID · 비밀)은 빌드할 때 넣는다 (CMake GOYO_YT_CLIENT_ID · GOYO_YT_CLIENT_SECRET, 저장소에 넣지 않음).
// UI 스레드에서만 쓴다.
#pragma once

#include <QObject>
#include <QString>

#include <functional>
#include <string>
#include <vector>

class QNetworkAccessManager;
class QTcpServer;

namespace goyo::core {

class YouTubeAuth : public QObject {
public:
	explicit YouTubeAuth(QObject *parent = nullptr);
	~YouTubeAuth() override;

	// 이 빌드에 앱 등록 값이 들어 있는지 (없으면 로그인할 수 없다)
	static bool configured();
	bool signedIn() const;
	// 로그인 시작. openUrl로 브라우저를 열고, 끝나면 done(성공, 오류)
	void signIn(const std::function<void(const QString &url)> &openUrl, const std::function<void(bool, const QString &)> &done);
	void cancelSignIn();
	void signOut();
	// 쓸 수 있는 접근 토큰 (필요하면 새로 받는다). 실패하면 빈 글
	void accessToken(const std::function<void(const std::string &token, const QString &error)> &done);

private:
	void finishSignIn(bool ok, const QString &error);
	void exchange(const QString &code);

	QNetworkAccessManager *net_;
	QTcpServer *server_ = nullptr;
	QString verifier_, state_, redirect_;
	std::function<void(bool, const QString &)> signInDone_;
	std::string token_;
	qint64 expiresAt_ = 0; // ms since epoch
	std::vector<std::function<void(const std::string &, const QString &)>> waiting_;
};

} // namespace goyo::core
