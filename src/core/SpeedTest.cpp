// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/SpeedTest.h"

#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>
#include <algorithm>
#include <cmath>

namespace goyo::core {

namespace {
constexpr int kStreams = 4;               // 갈래 수 (한 갈래로는 빠른 회선을 다 못 채운다)
constexpr qint64 kBodyBytes = 64ll << 20; // 갈래마다 64 MB (시간이 되면 끊는다)
constexpr int kWarmMs = 2000;             // 처음 2초는 버퍼가 차는 시간이라 뺀다
constexpr int kTotalMs = 10000;           // 전체 10초
const char *kUploadUrl = "https://speed.cloudflare.com/__up";
const char *kPingUrl = "https://speed.cloudflare.com/__down?bytes=0";
} // namespace

SpeedTest::SpeedTest(QObject *parent) : QObject(parent), net_(new QNetworkAccessManager(this))
{
	timer_.setInterval(250);
	connect(&timer_, &QTimer::timeout, this, &SpeedTest::tick);
}

SpeedTest::~SpeedTest()
{
	cancel();
}

void SpeedTest::start()
{
	if (running_)
		return;
	running_ = true;
	result_ = {};
	latency_ = -1;
	pings_ = 0;
	measureLatency();
}

void SpeedTest::cancel()
{
	timer_.stop();
	for (QNetworkReply *r : uploads_) {
		r->disconnect(this);
		r->abort();
		r->deleteLater();
	}
	uploads_.clear();
	running_ = false;
}

// 지연: 빈 응답을 세 번 받아 가장 짧은 값
void SpeedTest::measureLatency()
{
	QElapsedTimer *t = new QElapsedTimer();
	t->start();
	QNetworkRequest req{QUrl(QString::fromLatin1(kPingUrl))};
	req.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
	QNetworkReply *r = net_->get(req);
	connect(r, &QNetworkReply::finished, this, [this, r, t]() {
		const int ms = int(t->elapsed());
		delete t;
		r->deleteLater();
		if (!running_)
			return;
		if (r->error() != QNetworkReply::NoError) {
			finish(QStringLiteral("Could not reach the speed test server (%1).").arg(r->errorString()));
			return;
		}
		// 첫 번째는 연결을 맺는 시간이 들어가므로 뺀다
		if (pings_ > 0 && (latency_ < 0 || ms < latency_))
			latency_ = ms;
		if (++pings_ < 4)
			measureLatency();
		else
			startUpload();
	});
}

void SpeedTest::startUpload()
{
	const QByteArray body(int(kBodyBytes), 'g');
	sent_.assign(kStreams, 0);
	warmBytes_ = -1;
	clock_.start();
	for (int i = 0; i < kStreams; ++i) {
		QNetworkRequest req{QUrl(QString::fromLatin1(kUploadUrl))};
		req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/octet-stream"));
		QNetworkReply *r = net_->post(req, body);
		connect(r, &QNetworkReply::uploadProgress, this, [this, i](qint64 bytes, qint64) {
			if (i < int(sent_.size()))
				sent_[size_t(i)] = bytes;
		});
		uploads_.push_back(r);
	}
	timer_.start();
}

void SpeedTest::tick()
{
	qint64 total = 0;
	for (qint64 b : sent_)
		total += b;
	const qint64 ms = clock_.elapsed();
	// 모든 갈래가 오류로 끝났으면 멈춘다
	const bool allFailed = std::all_of(uploads_.begin(), uploads_.end(), [](QNetworkReply *r) {
		return r->isFinished() && r->error() != QNetworkReply::NoError && r->error() != QNetworkReply::OperationCanceledError;
	});
	if (allFailed && !uploads_.empty()) {
		finish(QStringLiteral("The upload test failed (%1).").arg(uploads_.front()->errorString()));
		return;
	}
	if (warmBytes_ < 0 && ms >= kWarmMs) {
		warmBytes_ = total;
		warmMs_ = ms;
	}
	double kbps = 0;
	if (warmBytes_ >= 0 && ms > warmMs_)
		kbps = double(total - warmBytes_) * 8.0 / double(ms - warmMs_); // 바이트/ms × 8 = kbit/s
	else if (ms > 0)
		kbps = double(total) * 8.0 / double(ms);
	result_.uploadKbps = kbps;
	if (onProgress)
		onProgress(int(std::min<qint64>(100, ms * 100 / kTotalMs)), kbps);
	if (ms >= kTotalMs)
		finish();
}

void SpeedTest::finish(const QString &error)
{
	const double kbps = result_.uploadKbps;
	cancel();
	result_.latencyMs = latency_;
	result_.error = error;
	result_.ok = error.isEmpty() && kbps > 0;
	if (error.isEmpty() && kbps <= 0)
		result_.error = QStringLiteral("No data could be sent. Check the internet connection.");
	if (onFinished)
		onFinished(result_);
}

SpeedTest::Plan SpeedTest::recommend(double uploadKbps, int landscapeCount, int verticalCount, int audioKbps)
{
	Plan p;
	landscapeCount = std::max(0, landscapeCount);
	verticalCount = std::max(0, verticalCount);
	if (landscapeCount + verticalCount == 0)
		landscapeCount = 1;
	// 여유 25% (YouTube 권장: 회선의 70~80%만 쓴다), 목적지마다 오디오 몫과 전송 겉봉(약 5%)을 뺀다
	const double usable = uploadKbps * 0.75 - double(landscapeCount + verticalCount) * (audioKbps * 1.05);
	const double shares = 1.5 * landscapeCount + 1.0 * verticalCount;
	const double unit = std::max(0.0, usable / shares / 1.05);
	const auto round100 = [](double v) { return int(std::floor(v / 100.0)) * 100; };
	p.landscapeKbps = std::clamp(round100(unit * 1.5), 800, 6000);
	p.verticalKbps = std::clamp(round100(unit), 800, 4500);
	p.tooSlow = (landscapeCount > 0 && unit * 1.5 < 2500) || (verticalCount > 0 && unit < 1800);
	return p;
}

} // namespace goyo::core
