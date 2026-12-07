// SPDX-License-Identifier: GPL-2.0-or-later
// vMix Web Controller (D-068): 같은 네트워크의 휴대폰 · 컴퓨터 브라우저로 조작하는 작은 웹 서버
// - /            조작 화면,  /tally/N  N번 입력의 탈리 등 (출력 빨강, 프리뷰 초록)
// - /api/?Function=Cut&Input=1&Value=…  vMix HTTP API와 같은 모양. Function이 없으면 지금 상태(XML)
// 기본은 꺼짐. 비밀번호(HTTP Basic)는 키체인 / 자격 증명 관리자에만 저장한다
// 메인 스레드 이벤트 루프에서만 돈다
#pragma once

#include <QByteArray>
#include <QObject>
#include <QStringList>
#include <QUrlQuery>

#include <string>

class QTcpServer;
class QTcpSocket;

namespace goyo::core {

class Input;
class Studio;

class WebController : public QObject { // 시그널이 없어 moc 없이 쓴다
public:
	static constexpr const char *kSecretKey = "web-controller";

	explicit WebController(Studio &studio, QObject *parent = nullptr);

	// 이미 켜져 있으면 다시 연다. 실패하면 false, error에 까닭
	bool start(int port, const QString &user, QString &error);
	// 비밀번호를 직접 준다 (자동 시험)
	bool listen(int port, const QString &user, const std::string &password, QString &error);
	void stop();
	bool isRunning() const;
	// 이 컴퓨터의 주소 목록
	static QStringList addresses(int port);

	// 함수 하나 실행. 모르는 함수면 false (시험에서도 쓴다)
	bool run(const QUrlQuery &query, QString &error);
	QByteArray stateXml() const;

private:
	struct Reply {
		int status = 200;
		QByteArray type = "text/html; charset=utf-8";
		QByteArray body;
	};
	void accept();
	void read(QTcpSocket *socket);
	Reply handle(const QByteArray &target);

	Studio &studio_;
	QTcpServer *server_;
	QByteArray authorization_; // "Basic …" (비밀번호가 없으면 빈 값)
};

} // namespace goyo::core
