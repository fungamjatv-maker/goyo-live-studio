// SPDX-License-Identifier: GPL-2.0-or-later
// 장시간 테스트 모드 (6단계, D-026). 실행 인자 --soak 으로 켠다:
//   입력 8개 + 송출 채널 2개 + 녹화를 정해진 시간 동안 돌리고, 일정 간격(기본 1분)마다
//   드롭 프레임·렌더 지연·메모리 등을 CSV로 기록한 뒤 스스로 멈추고 종료한다.
// - 입력: 싱크 테스트(플래시·비프) 2, 단색 2, 타이틀 2, 미디어 2(--soak-media 파일, 없으면 단색)
// - 10초마다 다음 입력으로 CUT/FADE를 번갈아 전환, 오버레이 1에 타이틀
// - 송출: --soak-rtmp 주소 2개(기본 rtmp://127.0.0.1:1935/live, :1936/live), 테스트 키는 키체인에 넣고 끝나면 지움
// - 녹화: <설정 폴더>/soak/rec 에 MP4, 디스크를 채우지 않도록 --soak-segment-min(기본 10분)마다 끊고
//   테스트가 만든 이전 조각은 지운다 (마지막 조각만 남음)
// - --soak-format 폭:높이:분자:분모 : 이 크기·프레임 속도로 (저장된 설정은 그대로), --soak-project 파일 : 위 입력 대신 이 프로젝트,
//   --soak-no-stream : 녹화만. 스피커로는 소리를 내지 않는다 (녹화에는 들어간다)
// - 결과: <설정 폴더>/soak/soak-yyyy-MM-dd HH-mm-ss.csv (또는 --soak-csv)
#pragma once

#include "core/ObsCore.h"

#include <QDateTime>
#include <QFile>
#include <QObject>
#include <QString>
#include <QStringList>

#include <memory>
#include <optional>

class QTimer;

namespace goyo::core {
class Performance;
class Studio;
} // namespace goyo::core

namespace goyo::ui {

struct SoakOptions {
	bool enabled = false;
	int durationSec = 3600;
	int intervalSec = 60;
	int segmentMin = 10;
	QString csvPath;
	QString mediaPath;
	QStringList servers;
	QString projectPath;
	std::optional<core::VideoSettings> format;
	// 실행 인자에서 읽기. 오류가 있으면 error에 설명
	static SoakOptions fromArguments(const QStringList &args, QString &error);
};

class SoakRunner : public QObject {
	Q_OBJECT

public:
	SoakRunner(core::Studio &studio, core::Performance &perf, const SoakOptions &options, QObject *parent = nullptr);
	~SoakRunner() override;

	// 입력·채널을 만들고 송출·녹화를 시작한다
	bool start(QString &error);
	bool isRunning() const { return running_; }

signals:
	// 시간이 다 되어 출력을 모두 멈춤 (앱 종료 신호)
	void finished(int exitCode);

private:
	void buildInputs();
	void switchNext();
	void writeRow();
	void rotateRecording();
	void finish(int exitCode, const QString &reason);
	void waitForStopThenExit(int exitCode, int triesLeft);

	core::Studio &studio_;
	core::Performance &perf_;
	SoakOptions options_;
	bool running_ = false;
	QDateTime startedAt_;
	qint64 startedMs_ = 0;
	QTimer *tick_ = nullptr;
	QTimer *switch_ = nullptr;
	QTimer *rotate_ = nullptr;
	QFile csv_;
	int switchIndex_ = 0;
	int rows_ = 0;
	QString lastSegment_;
	QStringList channelIds_;
	uint64_t maxDropped_ = 0;
};

} // namespace goyo::ui
