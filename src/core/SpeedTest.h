// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// 인터넷 올리기 속도 측정 (D-116).
// Cloudflare 공개 속도 측정 서버(speed.cloudflare.com)에 의미 없는 바이트를 여러 갈래로 올려 보내고
// 처음 몇 초(버퍼가 차는 시간)를 뺀 구간의 평균으로 올리기 속도를 잰다. 사용자 정보는 보내지 않는다.
// 송출 목적지별 권장 비트레이트도 여기서 계산한다 (UI는 보여 주고 적용만).

#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QTimer>
#include <functional>
#include <string>
#include <vector>

class QNetworkAccessManager;
class QNetworkReply;

namespace goyo::core {

// core는 moc를 쓰지 않으므로 신호 대신 콜백
class SpeedTest : public QObject {
public:
	struct Result {
		bool ok = false;
		double uploadKbps = 0; // 올리기 속도
		int latencyMs = -1;    // 왕복 지연 (가장 짧은 값)
		QString error;
	};

	explicit SpeedTest(QObject *parent = nullptr);
	~SpeedTest() override;

	void start();
	void cancel();
	bool running() const { return running_; }

	// 권장 비트레이트 (kbps). 목적지마다 따로 올려 보내므로 나눠 쓴다.
	// 가로는 세로보다 1.5배 몫 (1080p 가로가 더 많은 데이터가 필요). 여유 25%, 오디오 몫은 뺀다
	struct Plan {
		int landscapeKbps = 0; // 16:9 목적지 하나의 영상 비트레이트
		int verticalKbps = 0;  // 9:16 목적지 하나의 영상 비트레이트
		bool tooSlow = false;  // 1080p에 모자람 (720p를 권함)
	};
	static Plan recommend(double uploadKbps, int landscapeCount, int verticalCount, int audioKbps = 128);

	std::function<void(int percent, double kbps)> onProgress; // 측정 중 (지금까지 평균)
	std::function<void(const Result &result)> onFinished;

private:
	void measureLatency();
	void startUpload();
	void tick();
	void finish(const QString &error = QString());

	QNetworkAccessManager *net_ = nullptr;
	std::vector<QNetworkReply *> uploads_;
	std::vector<qint64> sent_; // 갈래마다 보낸 바이트
	QTimer timer_;
	QElapsedTimer clock_;
	qint64 warmBytes_ = -1; // 측정 시작 시점까지 보낸 바이트
	qint64 warmMs_ = 0;
	int pings_ = 0;
	int latency_ = -1;
	bool running_ = false;
	Result result_;
};

} // namespace goyo::core
