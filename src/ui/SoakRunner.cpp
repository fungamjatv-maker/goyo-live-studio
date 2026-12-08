// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/SoakRunner.h"

#include "core/Logging.h"
#include "core/Performance.h"
#include "core/Studio.h"

#include <QDir>
#include <QFileInfo>
#include <QTimer>

#include <obs.h>

namespace goyo::ui {

namespace {

using Kind = core::Input::Kind;
using State = core::Outputs::State;

QString soakDir()
{
	return QString::fromStdString(core::logging::configDir()) + QStringLiteral("/soak");
}

// "90", "90s", "30m", "2h" → 초
int parseDuration(const QString &text, bool &ok)
{
	QString t = text.trimmed().toLower();
	int mul = 1;
	if (t.endsWith(QLatin1Char('h')))
		mul = 3600, t.chop(1);
	else if (t.endsWith(QLatin1Char('m')))
		mul = 60, t.chop(1);
	else if (t.endsWith(QLatin1Char('s')))
		t.chop(1);
	const double v = t.toDouble(&ok);
	ok = ok && v > 0;
	return int(v * mul);
}

} // namespace

SoakOptions SoakOptions::fromArguments(const QStringList &args, QString &error)
{
	SoakOptions o;
	o.servers = {QStringLiteral("rtmp://127.0.0.1:1935/live"), QStringLiteral("rtmp://127.0.0.1:1936/live")};
	for (int i = 1; i < args.size(); ++i) {
		const QString &a = args[i];
		auto value = [&]() -> QString { return i + 1 < args.size() ? args[++i] : QString(); };
		bool ok = true;
		if (a == QLatin1String("--soak")) {
			o.enabled = true;
		} else if (a == QLatin1String("--soak-duration")) {
			o.durationSec = parseDuration(value(), ok);
		} else if (a == QLatin1String("--soak-interval")) {
			o.intervalSec = parseDuration(value(), ok);
		} else if (a == QLatin1String("--soak-segment-min")) {
			o.segmentMin = value().toInt(&ok);
			ok = ok && o.segmentMin > 0;
		} else if (a == QLatin1String("--soak-csv")) {
			o.csvPath = value();
		} else if (a == QLatin1String("--soak-media")) {
			o.mediaPath = value();
		} else if (a == QLatin1String("--soak-rtmp")) {
			o.servers = value().split(QLatin1Char(','), Qt::SkipEmptyParts);
			ok = !o.servers.isEmpty();
		} else if (a == QLatin1String("--soak-no-stream")) {
			o.servers.clear();
		} else if (a == QLatin1String("--soak-project")) {
			o.projectPath = value();
			ok = QFileInfo::exists(o.projectPath);
		} else if (a == QLatin1String("--soak-format")) {
			const QStringList p = value().split(QLatin1Char(':'));
			uint32_t n[4] = {};
			ok = p.size() == 4;
			for (int k = 0; ok && k < 4; ++k)
				n[k] = p[k].toUInt(&ok), ok = ok && n[k] > 0;
			if (ok)
				o.format = core::VideoSettings{n[0], n[1], n[0], n[1], n[2], n[3], false};
		} else {
			continue;
		}
		if (!ok)
			error = QStringLiteral("잘못된 값: %1").arg(a);
	}
	return o;
}

SoakRunner::SoakRunner(core::Studio &studio, core::Performance &perf, const SoakOptions &options, QObject *parent)
	: QObject(parent), studio_(studio), perf_(perf), options_(options)
{
}

SoakRunner::~SoakRunner()
{
	// 테스트가 만든 채널과 키체인의 테스트 키를 지운다
	for (const QString &id : channelIds_)
		studio_.outputs().removeChannel(id.toStdString());
}

void SoakRunner::buildInputs()
{
	studio_.clear();
	auto color = [&](const char *name, uint32_t abgr) {
		OBSDataAutoRelease s = core::Input::defaultSettings(Kind::Color);
		obs_data_set_int(s, "color", abgr);
		studio_.createInput(Kind::Color, name, s);
	};
	auto title = [&](const char *name, const char *text) {
		OBSDataAutoRelease s = core::Input::defaultSettings(Kind::Title);
		obs_data_set_string(s, "text", text);
		studio_.createInput(Kind::Title, name, s);
	};
	auto media = [&](const char *name, uint32_t fallback) {
		if (options_.mediaPath.isEmpty() || !QFileInfo::exists(options_.mediaPath)) {
			color(name, fallback);
			return;
		}
		OBSDataAutoRelease s = core::Input::defaultSettings(Kind::Media);
		obs_data_set_string(s, "local_file", options_.mediaPath.toUtf8().constData());
		studio_.createInput(Kind::Media, name, s);
	};
	studio_.createInput(Kind::SyncTest, "싱크 테스트 1");
	color("단색 빨강", 0xFF3030C0);
	media("미디어 1", 0xFF30A030);
	title("타이틀 1", "장시간 테스트");
	studio_.createInput(Kind::SyncTest, "싱크 테스트 2");
	color("단색 파랑", 0xFFC06030);
	media("미디어 2", 0xFF30C0C0);
	title("타이틀 2", "GOYO LIVE STUDIO");

	const auto &inputs = studio_.inputs();
	studio_.switcher().restore(inputs[0].get(), inputs[1].get());
	studio_.overlays().show(0, inputs[3].get(), false);
}

bool SoakRunner::start(QString &error)
{
	core::Outputs &out = studio_.outputs();
	if (out.isStreaming() || out.isRecording()) {
		error = QStringLiteral("이미 송출·녹화 중입니다");
		return false;
	}
	std::string failure;
	studio_.clear(); // 크기를 바꾸기 전에 비워, 입력이 새 크기로 만들어지게
	if (options_.format && !core::ObsCore::applyVideo(*options_.format, failure)) {
		error = QString::fromStdString(failure);
		return false;
	}
	studio_.frameRateChanged();
	if (options_.projectPath.isEmpty()) {
		buildInputs();
	} else if (!studio_.loadProject(options_.projectPath.toStdString(), failure)) {
		error = QString::fromStdString(failure);
		return false;
	}
	studio_.audio().setHeadphoneVolume(0.0f);

	// ---- 송출 채널 (테스트 키는 키체인에 넣고 소멸자에서 지움) ----
	out.setChannels({});
	int n = 0;
	for (const QString &server : options_.servers) {
		core::Outputs::Channel c;
		c.name = QStringLiteral("부하 테스트 %1").arg(++n).toStdString();
		c.preset = "custom";
		c.server = server.toStdString();
		const std::string id = out.addChannel(c);
		channelIds_ << QString::fromStdString(id);
		std::string keyError;
		if (!out.setStreamKey(id, "soak", keyError)) {
			error = QStringLiteral("테스트 키 저장 실패: %1").arg(QString::fromStdString(keyError));
			return false;
		}
	}

	// ---- 녹화: 테스트 전용 폴더, MP4 ----
	const QString recDir = soakDir() + QStringLiteral("/rec");
	QDir().mkpath(recDir);
	core::Outputs::RecordSettings rs = out.recordSettings();
	rs.folder = recDir.toStdString();
	if (options_.projectPath.isEmpty())
		rs.format = "mp4";
	out.setRecordSettings(rs);

	// ---- CSV ----
	startedAt_ = QDateTime::currentDateTime();
	if (options_.csvPath.isEmpty())
		options_.csvPath = soakDir() + QStringLiteral("/soak-%1.csv").arg(startedAt_.toString(QStringLiteral("yyyy-MM-dd HH-mm-ss")));
	QDir().mkpath(QFileInfo(options_.csvPath).absolutePath());
	csv_.setFileName(options_.csvPath);
	if (!csv_.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
		error = QStringLiteral("CSV 파일을 열 수 없습니다: %1").arg(options_.csvPath);
		return false;
	}
	QStringList header = {QStringLiteral("time"),          QStringLiteral("elapsed_sec"),    QStringLiteral("fps"),
			      QStringLiteral("render_ms"),     QStringLiteral("cpu_percent"),    QStringLiteral("gpu_percent"),
			      QStringLiteral("memory_mb"),     QStringLiteral("rendered_frames"), QStringLiteral("lagged_frames"),
			      QStringLiteral("encoded_frames"), QStringLiteral("skipped_frames"), QStringLiteral("record_state"),
			      QStringLiteral("free_disk_gb")};
	for (int i = 1; i <= options_.servers.size(); ++i)
		header << QStringLiteral("ch%1_state").arg(i) << QStringLiteral("ch%1_frames").arg(i)
		       << QStringLiteral("ch%1_dropped").arg(i) << QStringLiteral("ch%1_mbytes").arg(i);
	csv_.write(header.join(QLatin1Char(',')).toUtf8() + "\n");
	csv_.flush();

	// ---- 시작 ----
	std::string e;
	if (!options_.servers.isEmpty() && !out.startStreaming(e))
		blog(LOG_WARNING, "[soak] 송출 시작 실패: %s", e.c_str());
	if (!out.startRecording(e)) {
		error = QStringLiteral("녹화를 시작할 수 없습니다: %1").arg(QString::fromStdString(e));
		return false;
	}
	lastSegment_ = QString::fromStdString(out.recordingPath());
	perf_.reset();
	startedMs_ = QDateTime::currentMSecsSinceEpoch();
	running_ = true;
	blog(LOG_INFO, "[soak] 시작: %d초, 기록 간격 %d초, CSV %s", options_.durationSec, options_.intervalSec,
	     options_.csvPath.toUtf8().constData());

	tick_ = new QTimer(this);
	tick_->setInterval(options_.intervalSec * 1000);
	connect(tick_, &QTimer::timeout, this, &SoakRunner::writeRow);
	QTimer::singleShot(qint64(options_.durationSec) * 1000, this, [this]() { finish(0, QStringLiteral("시간 종료")); });
	tick_->start();
	switch_ = new QTimer(this);
	switch_->setInterval(10000);
	connect(switch_, &QTimer::timeout, this, &SoakRunner::switchNext);
	switch_->start();
	rotate_ = new QTimer(this);
	rotate_->setInterval(options_.segmentMin * 60 * 1000);
	connect(rotate_, &QTimer::timeout, this, &SoakRunner::rotateRecording);
	rotate_->start();
	// 시작 직후 한 줄 (기준값)
	QTimer::singleShot(5000, this, &SoakRunner::writeRow);
	return true;
}

void SoakRunner::switchNext()
{
	const auto &inputs = studio_.inputs();
	if (inputs.empty())
		return;
	switchIndex_ = (switchIndex_ + 1) % int(inputs.size());
	core::Input *next = inputs[size_t(switchIndex_)].get();
	if (next == studio_.switcher().program())
		return;
	studio_.switcher().sendToProgram(next, switchIndex_ % 2 ? core::Switcher::Effect::Fade : core::Switcher::Effect::Cut);
}

void SoakRunner::rotateRecording()
{
	core::Outputs &out = studio_.outputs();
	if (out.recordingState() != State::Live)
		return;
	const QString previous = lastSegment_;
	out.stopRecording();
	// 녹화가 완전히 멈춘 뒤 새 조각을 시작하고, 이전 조각(테스트가 만든 파일)을 지운다
	auto retry = std::make_shared<std::function<void(int)>>();
	*retry = [this, previous, retry](int left) {
		core::Outputs &o = studio_.outputs();
		// stopRecording 직후에는 아직 Live일 수 있다 (정지 시그널이 메인 스레드로 넘어오기 전): 준비됨이 될 때까지 기다린다
		const State st = o.recordingState();
		if ((st == State::Live || st == State::Stopping || st == State::Starting) && left > 0) {
			QTimer::singleShot(250, this, [retry, left]() { (*retry)(left - 1); });
			return;
		}
		std::string e;
		if (!o.startRecording(e))
			blog(LOG_WARNING, "[soak] 녹화 다시 시작 실패: %s", e.c_str());
		lastSegment_ = QString::fromStdString(o.recordingPath());
		if (!previous.isEmpty() && previous != lastSegment_ && QFileInfo(previous).absolutePath() == QFileInfo(lastSegment_).absolutePath()) {
			QFile::remove(previous);
			blog(LOG_INFO, "[soak] 이전 녹화 조각 삭제: %s", previous.toUtf8().constData());
		}
	};
	(*retry)(80);
}

void SoakRunner::writeRow()
{
	if (!running_)
		return;
	const core::PerfSample s = perf_.sample();
	core::Outputs &out = studio_.outputs();
	const qint64 elapsed = (QDateTime::currentMSecsSinceEpoch() - startedMs_) / 1000;
	QStringList row = {QDateTime::currentDateTime().toString(Qt::ISODate),
			   QString::number(elapsed),
			   QString::number(s.activeFps, 'f', 2),
			   QString::number(s.renderMs, 'f', 2),
			   QString::number(s.cpuPercent, 'f', 1),
			   QString::number(s.gpuPercent, 'f', 0),
			   QString::number(double(s.memoryBytes) / (1024.0 * 1024.0), 'f', 1),
			   QString::number(s.renderedFrames),
			   QString::number(s.laggedFrames),
			   QString::number(s.encodedFrames),
			   QString::number(s.skippedFrames),
			   out.recordingState() == State::Live ? QStringLiteral("녹화 중")
							       : QString::fromUtf8(core::Outputs::stateText(out.recordingState())),
			   QString::number(double(s.freeDiskBytes) / (1024.0 * 1024.0 * 1024.0), 'f', 2)};
	const auto stats = out.channelStats();
	for (const QString &id : channelIds_) {
		auto it = std::find_if(stats.begin(), stats.end(), [&](const auto &c) { return c.id == id.toStdString(); });
		if (it == stats.end()) {
			row << QString() << QString() << QString() << QString();
			continue;
		}
		row << QString::fromUtf8(core::Outputs::stateText(it->state)) << QString::number(it->totalFrames)
		    << QString::number(it->droppedFrames) << QString::number(double(it->totalBytes) / (1024.0 * 1024.0), 'f', 1);
	}
	csv_.write(row.join(QLatin1Char(',')).toUtf8() + "\n");
	csv_.flush();
	++rows_;
	maxDropped_ = std::max<uint64_t>(maxDropped_, s.totalDropped());
	blog(LOG_INFO, "[soak] %llds fps %.2f 렌더 %.2fms 메모리 %.0fMB 드롭 %llu", (long long)elapsed, s.activeFps,
	     s.renderMs, double(s.memoryBytes) / (1024.0 * 1024.0), (unsigned long long)s.totalDropped());

	// 디스크가 1 GB 아래로 떨어지면 녹화를 끊어 조각을 새로 시작 (이전 조각 삭제)
	if (s.freeDiskBytes >= 0 && s.freeDiskBytes < int64_t(1024) * 1024 * 1024)
		rotateRecording();
}

void SoakRunner::finish(int exitCode, const QString &reason)
{
	if (!running_)
		return;
	writeRow();
	running_ = false;
	tick_->stop();
	switch_->stop();
	rotate_->stop();
	blog(LOG_INFO, "[soak] 끝 (%s): 기록 %d줄, CSV %s", reason.toUtf8().constData(), rows_,
	     options_.csvPath.toUtf8().constData());
	csv_.close();
	studio_.outputs().stopStreaming();
	studio_.outputs().stopRecording();
	waitForStopThenExit(exitCode, 120);
}

void SoakRunner::waitForStopThenExit(int exitCode, int triesLeft)
{
	core::Outputs &out = studio_.outputs();
	const bool busy = out.isStreaming() || out.isRecording() || out.recordingState() == State::Stopping;
	if (busy && triesLeft > 0) {
		QTimer::singleShot(250, this, [this, exitCode, triesLeft]() { waitForStopThenExit(exitCode, triesLeft - 1); });
		return;
	}
	emit finished(exitCode);
}

} // namespace goyo::ui
