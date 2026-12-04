// SPDX-License-Identifier: GPL-2.0-or-later
// 녹화와 동시 송출 (설계: DECISIONS.md D-025). OBS Studio 프론트엔드(SimpleOutput, BasicOutputHandler)와 같은 방식:
// - 송출 채널 여러 개가 영상·오디오 인코더 한 벌을 함께 쓴다 (채널마다 출력 + 서비스만 따로)
// - 출력 종류는 서비스 프로토콜로 고른다: RTMP/RTMPS → rtmp_output, SRT/RIST → ffmpeg_mpegts_muxer
// - 끊기면 libobs 재접속 (기본 2초 간격, 25회) → "reconnect"/"reconnect_success"/"stop" 시그널로 상태 표시
// - 녹화는 따로 품질 기준 인코더: MP4 = mp4_output(하이브리드 MP4), MKV = ffmpeg_muxer
// - 하드웨어 영상 인코더 자동 선택 (Mac VideoToolbox, Windows NVENC/AMF/QSV, 없으면 x264)
// - 오디오는 MASTER 버스 = 트랙 1 (믹서 0)
// - 스트림 키는 SecretStore(키체인/자격 증명 관리자)에만 저장
// libobs 시그널은 출력 스레드에서 오므로 MainThreadPoster로 메인 스레드에 넘겨 상태를 바꾼다.
// 모든 공개 함수는 메인 스레드에서 호출한다.
#pragma once

#include "core/MainThread.h"

#include <obs.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace goyo::core {

class Outputs {
public:
	enum class State { Idle, Starting, Live, Reconnecting, Stopping, Error };

	// 송출 채널 설정 (프로젝트 파일에 저장. 스트림 키는 저장하지 않음)
	struct Channel {
		std::string id;     // 키체인 키로도 쓰는 고유 ID
		std::string name;   // 표시 이름 (예: YouTube)
		std::string preset; // "youtube", "chzzk", "custom"
		std::string server; // rtmp://, rtmps://, srt:// 주소
		bool enabled = true; // "방송 송출"을 누르면 함께 시작
	};

	struct ChannelStatus {
		State state = State::Idle;
		std::string error;     // 마지막 오류 (Error 상태)
		int retrySeconds = 0;  // 재접속 대기 (Reconnecting 상태)
		int64_t startedNs = 0; // 송출 시작 시각 (os_gettime_ns)
	};

	struct StreamSettings {
		int videoBitrate = 6000; // kbps (CBR)
		int audioBitrate = 160;  // kbps
	};

	struct RecordSettings {
		std::string folder;          // 비어 있으면 기본 폴더(동영상)
		std::string format = "mp4";  // "mp4"(하이브리드) 또는 "mkv"
		int quality = 50;            // 하드웨어 인코더 품질 (OBS 단순 모드 "높은 품질" = 50)
	};

	// 프리셋 주소 (rtmp-services/data/services.json 기준)
	static std::string presetServer(const std::string &preset);
	static const char *stateText(State state);

	explicit Outputs(MainThreadPoster post);
	~Outputs();
	Outputs(const Outputs &) = delete;
	Outputs &operator=(const Outputs &) = delete;

	// ---- 채널 ----
	const std::vector<Channel> &channels() const { return channels_; }
	const Channel *channel(const std::string &id) const;
	ChannelStatus status(const std::string &id) const;
	// 새 채널 (ID는 자동). 반환값 = ID
	std::string addChannel(const Channel &channel);
	// 송출 중인 채널은 바꿀 수 없다 (false)
	bool updateChannel(const Channel &channel);
	void removeChannel(const std::string &id);
	void setChannels(const std::vector<Channel> &channels); // 프로젝트 열기 (송출 중이 아닐 때만)
	bool hasStreamKey(const std::string &id) const;
	bool setStreamKey(const std::string &id, const std::string &key, std::string &error);

	// ---- 송출 ----
	// 사용(enabled) 채널을 모두 시작. 하나라도 시작하면 true. 실패 내용은 error에 모음
	bool startStreaming(std::string &error);
	void stopStreaming();
	bool startChannel(const std::string &id, std::string &error);
	void stopChannel(const std::string &id);
	bool isStreaming() const; // 한 채널이라도 Starting/Live/Reconnecting/Stopping
	const StreamSettings &streamSettings() const { return streamSettings_; }
	bool setStreamSettings(const StreamSettings &settings); // 송출 중이면 false

	// ---- 녹화 ----
	bool startRecording(std::string &error);
	void stopRecording();
	State recordingState() const { return recordState_; }
	bool isRecording() const { return recordState_ == State::Live || recordState_ == State::Starting; }
	const std::string &recordingPath() const { return recordPath_; }
	const std::string &recordingError() const { return recordError_; }
	int64_t recordingStartedNs() const { return recordStartedNs_; }
	const RecordSettings &recordSettings() const { return recordSettings_; }
	bool setRecordSettings(const RecordSettings &settings); // 녹화 중이면 false
	std::string recordFolder() const; // 실제 쓰는 폴더 (기본값 반영)

	// 앱 종료: 모든 출력을 바로 멈춘다 (OBS 프론트엔드 종료와 같이 force stop)
	void shutdown();

	// 송출 채널별 통계 (상태바·장시간 테스트). 출력이 없는 채널은 0
	struct ChannelStats {
		std::string id;
		std::string name;
		State state = State::Idle;
		int64_t totalFrames = 0;
		int64_t droppedFrames = 0; // 네트워크 혼잡으로 버린 프레임
		uint64_t totalBytes = 0;
	};
	std::vector<ChannelStats> channelStats() const;

	// 사용 중인 인코더 (화면 표시용)
	std::string videoEncoderName() const;
	// 출력 영상 형식 요약 (예: "1080p30")
	static std::string videoSummary();

	// 상태가 바뀔 때 (메인 스레드)
	std::function<void()> onChanged;

private:
	struct Live;     // 채널별 libobs 출력·서비스·시그널
	struct Recorder; // 녹화 출력·시그널

	bool ensureStreamEncoders(std::string &error);
	bool ensureRecordEncoders(std::string &error);
	Live *liveOf(const std::string &id) const;
	void setChannelState(const std::string &id, State state, const std::string &error = {}, int retry = 0);
	void notify();

	MainThreadPoster post_;
	std::shared_ptr<bool> alive_; // 시그널 → 메인 스레드 람다가 파괴 뒤에 실행되지 않도록

	std::vector<Channel> channels_;
	std::vector<std::unique_ptr<Live>> lives_;
	StreamSettings streamSettings_;
	OBSEncoderAutoRelease streamVideo_;
	OBSEncoderAutoRelease streamAudio_;

	RecordSettings recordSettings_;
	std::unique_ptr<Recorder> recorder_;
	OBSEncoderAutoRelease recordVideo_;
	OBSEncoderAutoRelease recordAudio_;
	State recordState_ = State::Idle;
	std::string recordPath_;
	std::string recordError_;
	int64_t recordStartedNs_ = 0;
};

} // namespace goyo::core
