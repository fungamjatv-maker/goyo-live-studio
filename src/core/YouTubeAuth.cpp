// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/YouTubeAuth.h"

#include "core/SecretStore.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRandomGenerator>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>
#include <QUrlQuery>

#include <util/base.h>

#ifndef GOYO_YT_CLIENT_ID
#define GOYO_YT_CLIENT_ID ""
#endif
#ifndef GOYO_YT_CLIENT_SECRET
#define GOYO_YT_CLIENT_SECRET ""
#endif

namespace goyo::core {

namespace {

constexpr const char *kRefreshSecret = "youtube-oauth-refresh";
constexpr const char *kScope = "https://www.googleapis.com/auth/youtube.readonly";

QString randomText(int n)
{
	static const char *chars = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~";
	QString s;
	for (int i = 0; i < n; ++i)
		s += QLatin1Char(chars[QRandomGenerator::system()->bounded(66)]);
	return s;
}

QString oauthError(const QByteArray &body, QNetworkReply *r)
{
	const QJsonObject o = QJsonDocument::fromJson(body).object();
	QString e = o.value(QStringLiteral("error_description")).toString();
	if (e.isEmpty())
		e = o.value(QStringLiteral("error")).toString();
	if (e.isEmpty())
		e = QStringLiteral("HTTP %1").arg(r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt());
	return e;
}

} // namespace

YouTubeAuth::YouTubeAuth(QObject *parent) : QObject(parent), net_(new QNetworkAccessManager(this)) {}

YouTubeAuth::~YouTubeAuth() = default;

bool YouTubeAuth::configured()
{
	return *GOYO_YT_CLIENT_ID != '\0';
}

bool YouTubeAuth::signedIn() const
{
	return secret::exists(kRefreshSecret);
}

void YouTubeAuth::signIn(const std::function<void(const QString &)> &openUrl, const std::function<void(bool, const QString &)> &done)
{
	cancelSignIn();
	signInDone_ = done;
	if (!configured()) {
		finishSignIn(false, QStringLiteral("This build has no Google app registration (GOYO_YT_CLIENT_ID)."));
		return;
	}
	server_ = new QTcpServer(this);
	if (!server_->listen(QHostAddress::LocalHost, 0)) {
		finishSignIn(false, server_->errorString());
		return;
	}
	redirect_ = QStringLiteral("http://127.0.0.1:%1").arg(server_->serverPort());
	verifier_ = randomText(64);
	state_ = randomText(24);
	const QByteArray challenge =
		QCryptographicHash::hash(verifier_.toLatin1(), QCryptographicHash::Sha256).toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
	QUrl url(QStringLiteral("https://accounts.google.com/o/oauth2/v2/auth"));
	QUrlQuery q;
	q.addQueryItem(QStringLiteral("client_id"), QString::fromLatin1(GOYO_YT_CLIENT_ID));
	q.addQueryItem(QStringLiteral("redirect_uri"), redirect_);
	q.addQueryItem(QStringLiteral("response_type"), QStringLiteral("code"));
	q.addQueryItem(QStringLiteral("scope"), QString::fromLatin1(kScope));
	q.addQueryItem(QStringLiteral("code_challenge"), QString::fromLatin1(challenge));
	q.addQueryItem(QStringLiteral("code_challenge_method"), QStringLiteral("S256"));
	q.addQueryItem(QStringLiteral("state"), state_);
	q.addQueryItem(QStringLiteral("access_type"), QStringLiteral("offline"));
	q.addQueryItem(QStringLiteral("prompt"), QStringLiteral("consent"));
	url.setQuery(q);
	connect(server_, &QTcpServer::newConnection, this, [this]() {
		while (QTcpSocket *s = server_ ? server_->nextPendingConnection() : nullptr) {
			connect(s, &QTcpSocket::readyRead, this, [this, s]() {
				const QByteArray head = s->readAll();
				const QByteArray line = head.left(head.indexOf('\r'));                  // GET /?code=…&state=… HTTP/1.1
				const QUrlQuery q(QUrl(QString::fromLatin1(line.split(' ').value(1))).query());
				const QString code = q.queryItemValue(QStringLiteral("code"));
				const bool ok = !code.isEmpty() && q.queryItemValue(QStringLiteral("state")) == state_;
				const QByteArray page = ok ? "<h2>GOYO LIVE STUDIO</h2><p>Signed in. You can close this window.</p>"
							   : "<h2>GOYO LIVE STUDIO</h2><p>Sign-in was cancelled or failed.</p>";
				s->write("HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nConnection: close\r\n\r\n<!DOCTYPE html><html><body style=\"font-family:sans-serif;padding:40px\">" +
					 page + "</body></html>");
				s->disconnectFromHost();
				connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
				if (ok)
					exchange(code);
				else if (!q.queryItemValue(QStringLiteral("error")).isEmpty())
					finishSignIn(false, q.queryItemValue(QStringLiteral("error")));
			});
		}
	});
	openUrl(url.toString(QUrl::FullyEncoded));
}

void YouTubeAuth::cancelSignIn()
{
	if (server_) {
		server_->close();
		server_->deleteLater();
		server_ = nullptr;
	}
	signInDone_ = nullptr;
}

void YouTubeAuth::finishSignIn(bool ok, const QString &error)
{
	auto done = std::move(signInDone_);
	cancelSignIn();
	blog(ok ? LOG_INFO : LOG_WARNING, "[유튜브] 로그인 %s%s", ok ? "성공" : "실패: ", ok ? "" : qUtf8Printable(error));
	if (done)
		done(ok, error);
}

void YouTubeAuth::exchange(const QString &code)
{
	if (server_)
		server_->close();
	QUrlQuery body;
	body.addQueryItem(QStringLiteral("code"), code);
	body.addQueryItem(QStringLiteral("client_id"), QString::fromLatin1(GOYO_YT_CLIENT_ID));
	body.addQueryItem(QStringLiteral("client_secret"), QString::fromLatin1(GOYO_YT_CLIENT_SECRET));
	body.addQueryItem(QStringLiteral("redirect_uri"), redirect_);
	body.addQueryItem(QStringLiteral("grant_type"), QStringLiteral("authorization_code"));
	body.addQueryItem(QStringLiteral("code_verifier"), verifier_);
	QNetworkRequest req(QUrl(QStringLiteral("https://oauth2.googleapis.com/token")));
	req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/x-www-form-urlencoded"));
	QNetworkReply *r = net_->post(req, body.toString(QUrl::FullyEncoded).toLatin1());
	connect(r, &QNetworkReply::finished, this, [this, r]() {
		r->deleteLater();
		const QByteArray data = r->readAll();
		if (r->error() != QNetworkReply::NoError) {
			finishSignIn(false, oauthError(data, r));
			return;
		}
		const QJsonObject o = QJsonDocument::fromJson(data).object();
		const std::string refresh = o.value(QStringLiteral("refresh_token")).toString().toStdString();
		std::string error;
		if (refresh.empty() || !secret::store(kRefreshSecret, refresh, error)) {
			finishSignIn(false, refresh.empty() ? QStringLiteral("No refresh token") : QString::fromStdString(error));
			return;
		}
		token_ = o.value(QStringLiteral("access_token")).toString().toStdString();
		expiresAt_ = QDateTime::currentMSecsSinceEpoch() + qint64(o.value(QStringLiteral("expires_in")).toInt(3600) - 60) * 1000;
		finishSignIn(true, {});
	});
}

void YouTubeAuth::signOut()
{
	std::string error;
	secret::remove(kRefreshSecret, error);
	token_.clear();
	expiresAt_ = 0;
	blog(LOG_INFO, "[유튜브] 로그아웃");
}

void YouTubeAuth::accessToken(const std::function<void(const std::string &, const QString &)> &done)
{
	if (!token_.empty() && QDateTime::currentMSecsSinceEpoch() < expiresAt_) {
		done(token_, {});
		return;
	}
	waiting_.push_back(done);
	if (waiting_.size() > 1)
		return; // 이미 받는 중
	const auto finish = [this](const std::string &token, const QString &error) {
		auto list = std::move(waiting_);
		waiting_.clear();
		for (auto &f : list)
			f(token, error);
	};
	std::string refresh, error;
	if (!secret::load(kRefreshSecret, refresh, error) || refresh.empty()) {
		finish({}, QStringLiteral("Not signed in"));
		return;
	}
	QUrlQuery body;
	body.addQueryItem(QStringLiteral("client_id"), QString::fromLatin1(GOYO_YT_CLIENT_ID));
	body.addQueryItem(QStringLiteral("client_secret"), QString::fromLatin1(GOYO_YT_CLIENT_SECRET));
	body.addQueryItem(QStringLiteral("refresh_token"), QString::fromStdString(refresh));
	body.addQueryItem(QStringLiteral("grant_type"), QStringLiteral("refresh_token"));
	QNetworkRequest req(QUrl(QStringLiteral("https://oauth2.googleapis.com/token")));
	req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/x-www-form-urlencoded"));
	QNetworkReply *r = net_->post(req, body.toString(QUrl::FullyEncoded).toLatin1());
	connect(r, &QNetworkReply::finished, this, [this, r, finish]() {
		r->deleteLater();
		const QByteArray data = r->readAll();
		if (r->error() != QNetworkReply::NoError) {
			const QString e = oauthError(data, r);
			if (e == QLatin1String("invalid_grant") || e.contains(QLatin1String("revoked")))
				signOut(); // 권한을 거둔 경우: 다시 로그인해야 한다
			blog(LOG_WARNING, "[유튜브] 토큰 새로 받기 실패: %s", qUtf8Printable(e));
			finish({}, e);
			return;
		}
		const QJsonObject o = QJsonDocument::fromJson(data).object();
		token_ = o.value(QStringLiteral("access_token")).toString().toStdString();
		expiresAt_ = QDateTime::currentMSecsSinceEpoch() + qint64(o.value(QStringLiteral("expires_in")).toInt(3600) - 60) * 1000;
		finish(token_, {});
	});
}

} // namespace goyo::core
