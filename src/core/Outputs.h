// SPDX-License-Identifier: GPL-2.0-or-later
// 녹화와 동시 송출 (설계: DECISIONS.md D-025). OBS Studio 프론트엔드(SimpleOutput, BasicOutputHandler)와 같은 방식:
// - 송출 채널 여러 개가 영상·오디오 인코더 한 벌을 함께 쓴다 (채널마다 출력 + 서비스만 따로)
// - 출력 종류는 서비스 프로토콜로 고른다: RTMP/RTMPS → rtmp_output, SRT/RIST → ffmpeg_mpegts_muxer
// - 끊기면 바로 다시 붙는다 (D-110, vMix · PRISM처럼): libobs 재접속을 기다림 없이 몇 번, 그래도 안 되면 앱이 1~2초마다 멈출 때까지 계속
//   → "reconnect"/"reconnect_success"/"stop" 시그널로 상태 표시
// - 전송이 밀리면(프레임 빠짐 · 혼잡) "신호 약함"으로 표시 (빨강 → 주황)
// - 녹화는 따로 품질 기준 인코더: MP4 = mp4_output(하이브리드 MP4), MKV = ffmpeg_muxer
// - 하드웨어 영상 인코더 자동 선택 (Mac VideoToolbox, Windows NVENC/AMF/QSV, 없으면 x264)
// - 오디오는 MASTER 버스 = 트랙 1 (믹서 0)
// - 스트림 키는 SecretStore(키체인/자격 증명 관리자)에만 저장
// - 개별 녹화(ISO, D-048): 고른 입력마다 libobs 뷰(obs_view_add2)로 따로 그려 파일 하나씩.
//   OBS 프론트엔드의 가상 카메라 "소스 출력"과 같은 방식 (뷰 만들기 → 인코더 → 출력, 끝나면 반대 순서로 해제)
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

	// 송출 품질 (vMix Streaming Quality, D-056·D-057). 1번 목적지 품질이 기본이고, 다른 목적지는 따로 정할 수 있다
	struct StreamSettings {
		std::string preset = "1080p6"; // qualityPresets()의 key, 프리셋과 다르면 "custom" (vMix 기본은 720p 2.5Mbps, 사용자 지시로 1080p: D-096)
		int videoBitrate = 6000;       // kbps
		int audioBitrate = 128;        // kbps
		int width = 1920, height = 1080; // 인코딩 크기. 0 = 출력 크기 그대로
		int fps = 0;                   // 0 = 출력 그대로. 30이면 60 출력에서 절반으로 (나누기만 됨)
		std::string codec = "h264";    // "h264", "hevc", "av1"
		int keyframeSec = 2;
		std::string profile = "baseline"; // H.264: baseline/main/high, HEVC: main (vMix 기본 프리셋 = Baseline)
		std::string speed;             // 인코더 속도 프리셋 (인코더의 "preset" 값). 비어 있으면 기본
		bool cbr = true;               // 고정 비트레이트
		bool strictCbr = false;        // 비트레이트 위로 넘지 않게 (VideoToolbox max_bitrate)
		bool autoBitrate = true;       // 자동 비트레이트 (D-112): 인터넷이 밀리면 영상 비트레이트를 낮췄다가 나아지면 되돌린다 (OBS Dynamic Bitrate)
		int delaySec = 0;              // 송출 지연 (초)
		int audioTrack = 0;            // 오디오 채널 (vMix "Channels"): 0 MASTER, 1 BUS A … (= 믹서 트랙)
		std::string aspect = "original"; // 비율/자르기 (vMix Aspect Ratio / Crop): original, square(1:1), vertical(9:16) — 가운데를 자른다
		int sourceInput = 0;           // 영상 소스 (vMix Source): 0 = 프로그램, N = N번 입력만
		// 키프레임 · 송출 지연 · CBR · 엄격한 CBR · 자동 비트레이트는 vMix처럼 "모든 목적지 공통" (1번 품질 값을 쓴다)
	};

	// 송출 목적지 (프로젝트 파일에 저장. 스트림 키는 저장하지 않음)
	struct Channel {
		std::string id;     // 키체인 키로도 쓰는 고유 ID
		std::string name;   // 표시 이름 (예: YouTube)
		std::string preset; // "youtube", "chzzk", "soop", "twitch", "facebook", "srt", "custom",
				    // "mb1" = 1번 다중 비트레이트 (vMix Stream 1 Multi-Bitrate: 1번 서버로 다른 품질을 다른 이름으로)
		std::string server; // rtmp://, rtmps://, srt:// 주소
		bool enabled = true; // "방송 송출"을 누르면 함께 시작
		int slot = 0;        // 목적지 번호 - 1 (0~3). 빈 번호가 있어도 된다
		bool useMainQuality = true; // vMix "Use Stream 1 Quality". 1번 목적지는 항상 true
		StreamSettings quality;     // useMainQuality가 false일 때 이 목적지만의 품질
		std::string username;       // vMix "Advanced" RTMP 인증 사용자 이름 (비밀번호는 키체인)
		std::string canvas = "main"; // 보낼 화면 (D-113): "main" = 가로 프로그램, "vertical" = 세로 화면(9:16, 쇼츠)
	};

	struct ChannelStatus {
		State state = State::Idle;
		std::string error;     // 마지막 오류 (Error 상태)
		int retrySeconds = 0;  // 재접속 대기 (Reconnecting 상태)
		int64_t startedNs = 0; // 송출 시작 시각 (os_gettime_ns)
		int reconnects = 0;    // 이번 송출에서 재접속한 횟수
		bool weak = false;     // 송출 중인데 전송이 밀림 (최근 몇 초 프레임 빠짐 · 혼잡). 화면에서 주황
		float congestion = 0;  // 0~1 (libobs obs_output_get_congestion)
		bool autoBitrate = false; // 이 송출에 자동 비트레이트가 켜져 있음
		int videoKbps = 0;     // 지금 영상 비트레이트 (자동 비트레이트가 낮췄으면 정한 값보다 작다)
		int targetKbps = 0;    // 정한 영상 비트레이트
	};

	// vMix 품질 목록과 같은 프리셋 (D-058)
	struct QualityPreset {
		const char *key;
		const char *label;
		int width, height, fps, videoBitrate, audioBitrate;
		const char *profile;
		const char *aspect;
	};
	static const std::vector<QualityPreset> &qualityPresets();
	// 프리셋 값을 품질에 적용 (공통 설정·코덱·오디오 채널은 그대로)
	static void applyPreset(StreamSettings &s, const QualityPreset &p);
	// 값이 같은 프리셋의 key (없으면 "custom")
	static std::string matchPreset(const StreamSettings &s);
	// 이 컴퓨터에서 쓸 수 있는 송출 코덱 (h264는 항상 첫 번째)
	static std::vector<std::string> availableCodecs();
	static std::string codecLabel(const std::string &codec);
	// 화면 표시용 요약 (예: "1080p · 6 Mbps · H.264")
	static std::string qualitySummary(const StreamSettings &s);
	static constexpr int kMaxChannels = 4; // 목적지 1~4 (사용자 지시, D-057)
	// 코덱에 맞는 인코더의 속도 프리셋 목록 (값, 표시 이름). 없으면 빈 목록 (VideoToolbox 등)
	static std::vector<std::pair<std::string, std::string>> speedOptions(const std::string &codec);
	// 그 코덱을 송출할 때 쓸 인코더 이름 (표시용)
	static std::string encoderNameFor(const std::string &codec);

	// 송출 프로필: 목적지 묶음 + 품질 (vMix Streaming "Profile"). 하나만 쓰인다
	struct Profile {
		std::string name;
		std::vector<Channel> channels;
		StreamSettings settings;
	};

	struct RecordSettings {
		std::string folder;          // 비어 있으면 기본 폴더(동영상)
		std::string format = "mp4";  // "mp4" · "mov" (하이브리드), "mkv"
		int quality = 50;            // 하드웨어 인코더 품질 (OBS 단순 모드 "높은 품질" = 50). bitrate가 0일 때
		// vMix Recording Setup (D-069)
		std::string name = "GOYO";   // 파일 이름 앞부분 (뒤에 날짜 · 시각)
		std::string codec = "h264";  // "h264" · "hevc"
		int bitrate = 0;             // kbps, 0 = 품질 기준
		bool hardware = true;        // 끄면 x264 (h264만)
		int audioTrack = 0;          // 0 MASTER, 1 BUS A …
		int audioBitrate = 192;
		int splitMinutes = 0;        // 이 시간마다 새 파일 (0 = 끔)
		bool wav = false;            // 소리를 WAV 파일로도 저장 (vMix WAV File Record, D-080)
		// 녹화할 화면 (D-118): "master" 본 출력, "clean" 오버레이 1~8(자막 · 채팅)을 뺀 화면,
		// "both" 두 파일을 함께 (클린 파일 이름에는 CLEAN)
		std::string feed = "master";
		bool operator==(const RecordSettings &) const = default;
	};
	// 개별 녹화 설정 (vMix MultiCorder 창, D-080). 파일 이름 앞부분 · 코덱 · 품질 · 오디오 비트레이트는 RecordSettings와 함께 쓴다
	struct IsoSettings {
		static constexpr int kInputAudio = -1;
		std::string format = "mp4";
		int audio = kInputAudio;  // 입력마다 자기 소리, 또는 버스 번호 (0 = MASTER, 1 = A …)
		int splitMinutes = 0;
		std::string folder;       // 비어 있으면 녹화 폴더
		bool wav = false;
		bool output = false;      // Output도 녹화 (소리는 늘 MASTER)
		std::string outputFolder; // 비어 있으면 folder
		bool operator==(const IsoSettings &) const = default;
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
	const Channel *channelAt(int slot) const;
	// 이 목적지가 실제로 쓰는 품질 (1번 품질 같이 쓰기면 1번 품질)
	StreamSettings effectiveQuality(const Channel &channel) const;
	ChannelStatus status(const std::string &id) const;
	// 새 목적지 (ID는 자동, channel.slot 자리에). 반환값 = ID. 그 자리가 차 있거나 범위 밖이면 빈 문자열
	std::string addChannel(const Channel &channel);
	// 송출 중인 채널은 바꿀 수 없다 (false)
	bool updateChannel(const Channel &channel);
	void removeChannel(const std::string &id);
	void setChannels(const std::vector<Channel> &channels); // 프로젝트 열기 (송출 중이 아닐 때만)
	bool hasStreamKey(const std::string &id) const;
	// 키체인에 저장된 키 (송출 설정 창이 vMix처럼 ●●●로 채워 보여 준다)
	bool streamKey(const std::string &id, std::string &key) const;
	bool setStreamKey(const std::string &id, const std::string &key, std::string &error);
	// RTMP 인증 비밀번호 (vMix Advanced). 키체인에만 저장. 빈 값이면 지운다
	bool hasStreamPassword(const std::string &id) const;
	bool setStreamPassword(const std::string &id, const std::string &password, std::string &error);

	// ---- 프로필 ----
	int activeProfile() const { return activeProfile_; }
	std::vector<std::string> profileNames() const;
	// 송출 중이면 바꾸지 않는다 (false)
	bool selectProfile(int index);
	// 지금 프로필을 복사해 새 프로필로 (스트림 키도 복사). 새 프로필이 쓰인다. 반환값 = 번호, 실패 -1
	int addProfile(const std::string &name, std::string &error);
	bool renameProfile(int index, const std::string &name);
	// 마지막 하나는 지울 수 없다. 그 프로필 목적지의 스트림 키도 지운다
	bool removeProfile(int index);
	// 프로젝트 저장·열기
	std::vector<Profile> profilesSnapshot() const;
	void setProfiles(const std::vector<Profile> &profiles, int active);

	// ---- 송출 ----
	// 사용(enabled) 채널을 모두 시작. 하나라도 시작하면 true. 실패 내용은 error에 모음
	// 화면 묶음 (D-115): Stream 단추 = 가로(16:9), 9:16 단추 = 세로(쇼츠), 따로 시작 · 정지
	enum class Group { All, Landscape, Vertical };
	static bool inGroup(const Channel &c, Group g)
	{
		return g == Group::All || (g == Group::Vertical) == (c.canvas == "vertical");
	}
	bool startStreaming(std::string &error, Group group = Group::All);
	void stopStreaming(Group group = Group::All);
	bool isStreaming(Group group) const;
	bool startChannel(const std::string &id, std::string &error);
	void stopChannel(const std::string &id);
	bool isStreaming() const { return isStreaming(Group::All); } // 한 채널이라도 Starting/Live/Reconnecting/Stopping
	const StreamSettings &streamSettings() const { return streamSettings_; }
	// 1번 품질. 이 품질을 쓰는 목적지가 송출 중이면 false
	bool setStreamSettings(const StreamSettings &settings);
	bool mainQualityInUse() const;

	// ---- 녹화 ----
	bool startRecording(std::string &error);
	void tick(); // 주기적으로 (UI 스레드): New File Every 시간이 되면 파일을 나눈다
	void stopRecording();
	State recordingState() const { return recordState_; }
	bool isRecording() const { return recordState_ == State::Live || recordState_ == State::Starting; }
	const std::string &recordingPath() const { return recordPath_; }
	const std::string &cleanRecordingPath() const { return cleanPath_; } // "both"일 때 클린 파일 (D-118)
	const std::string &recordingError() const { return recordError_; }
	int64_t recordingStartedNs() const { return recordStartedNs_; }
	const RecordSettings &recordSettings() const { return recordSettings_; }
	bool setRecordSettings(const RecordSettings &settings);
	// 지금 출력 크기 · 프레임 속도에서는 고른 코덱과 상관없이 속도 우선 HEVC로 녹화한다 (4K 50 이상, D-092)
	static bool recordsFastHevc(); // 녹화 중이면 false
	std::string recordFolder() const; // 실제 쓰는 폴더 (기본값 반영)

	// ---- 개별 녹화 (ISO, D-048) ----
	// 녹화할 입력 하나 (source = 입력의 장면 소스, 빌린 포인터: 시작할 때 참조를 하나 잡는다)
	struct IsoTarget {
		int number = 0;
		std::string name;
		obs_source_t *source = nullptr; // nullptr = Output
		obs_source_t *content = nullptr; // 소리를 내는 소스 (없으면 무음)
		std::string folder;              // 비어 있으면 IsoSettings::folder
	};
	struct IsoStatus {
		int number = 0; // 0 = Output
		std::string name;
		std::string path;
		State state = State::Idle;
		std::string error;
		uint32_t dropped = 0; // 인코더가 따라가지 못해 빠진 프레임
	};
	const IsoSettings &isoSettings() const { return isoSettings_; }
	bool setIsoSettings(const IsoSettings &settings); // 개별 녹화 중이면 false
	std::string isoFolder(const std::string &own = {}) const; // 실제 쓰는 폴더
	// 고른 입력을 모두 같은 순간에 시작. 하나라도 시작하면 true
	bool startIso(const std::vector<IsoTarget> &targets, std::string &error);
	void stopIso();
	// 입력을 지울 때: 그 입력의 개별 녹화만 멈추고 뷰를 정리 (파일은 거기까지 남는다)
	void stopIsoFor(obs_source_t *source);
	// 전체 상태: 하나라도 녹화 중이면 Live, 시작 중이면 Starting, 멈추는 중이면 Stopping, 모두 끝났으면 Idle(오류가 있으면 Error)
	State isoState() const;
	bool isIsoRecording() const;
	std::vector<IsoStatus> isoStatus() const;
	int64_t isoStartedNs() const { return isoStartedNs_; }
	const std::string &isoError() const { return isoError_; }

	// ---- 쇼츠 클립 (D-117): 세로 화면 최근 N초를 메모리에 두고, 사용자가 누를 때만 mp4로 저장 ----
	struct ClipStatus {
		bool active = false;   // 클립 버퍼가 돌고 있음
		bool saving = false;   // 저장 중
		int seconds = 0;       // 버퍼 길이
		int64_t startedNs = 0; // 버퍼 시작 (os_gettime_ns): 아직 seconds보다 짧으면 그만큼만 저장된다
		int saved = 0;         // 이번 실행에서 저장한 클립 수 (늘면 새 파일)
		std::string lastPath;  // 마지막으로 저장한 파일
		std::string error;
	};
	bool startClipBuffer(int seconds, std::string &error);
	int clipSeconds() const { return clipSeconds_; } // 마지막으로 고른 길이 (웹 컨트롤도 이 값)
	void setClipSeconds(int seconds) { clipSeconds_ = seconds; }
	void stopClipBuffer();
	bool saveClip(std::string &error);
	ClipStatus clipStatus() const;
	std::string clipFolder() const; // 녹화 폴더/Shorts Clips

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
	// 송출 전송 상태를 기록에 남긴다 (D-097). 화면 타이머가 1초마다 부른다 (메인 스레드).
	// 프레임이 빠진 10초마다 개수와 속도를, 괜찮아도 1분마다 한 줄
	void logStreamHealth();
	// 송출 기록 (vMix Streaming Status 창): "[시:분:초] 2 치지직: 송출 중" 같은 줄, 최근 200줄
	const std::vector<std::string> &streamLog() const { return streamLog_; }

	// 사용 중인 인코더 (화면 표시용)
	std::string videoEncoderName() const;
	// 출력 영상 형식 요약 (예: "1080p30")
	static std::string videoSummary();

	// 상태가 바뀔 때 (메인 스레드)
	std::function<void()> onChanged;
	// 영상 소스로 고를 입력 (Studio가 채운다). 번호 → 장면 소스(빌린 포인터), 목록 = (번호, 이름)
	std::function<obs_source_t *(int number)> inputSource;
	// 세로 화면 소스 (D-113, Studio의 VerticalCanvas). 세로 목적지가 쓴다
	std::function<obs_source_t *()> verticalSource;
	std::function<std::vector<std::pair<int, std::string>>()> inputList;

private:
	struct Live;     // 채널별 libobs 출력·서비스·시그널
	struct Recorder; // 녹화 출력·시그널
	struct Iso;      // 개별 녹화 하나 (뷰·인코더·출력·시그널)

	struct EncoderSet; // 품질 하나의 영상·오디오 인코더 (같은 품질 목적지끼리 함께 쓴다)
	EncoderSet *ensureStreamEncoders(const StreamSettings &q, std::string &error);
	bool ensureRecordEncoders(std::string &error);
	// 녹화 파일 확장자 · 출력 종류 · 공통 설정 (녹화와 개별 녹화가 함께 쓴다)
	const char *recordEncoderId() const;
	std::string recordVideoId_; // recordVideo_를 만든 인코더
	static const char *recordOutputType(const std::string &format);
	static obs_data_t *recordOutputSettings(const std::string &path, const std::string &folder, const std::string &name,
						const std::string &format, bool split); // 호출자가 해제
	Live *liveOf(const std::string &id) const;
	void addStreamLog(const Channel *channel, const std::string &id, const std::string &text); // 상태 창 한 줄
	void setChannelState(const std::string &id, State state, const std::string &error = {}, int retry = 0);
	// 출력이 멈췄을 때 (메인 스레드). 사용자가 멈춘 게 아니고 한 번이라도 송출됐으면 다시 붙인다 (D-110)
	void onChannelStopped(const std::string &id, long long code, const std::string &error);
	void retryChannel(const std::string &id);
	void notify();

	MainThreadPoster post_;
	std::shared_ptr<bool> alive_;
	OBSSignal sigChannel_; // 프로그램 채널이 바뀌면 자르기 뷰의 장면을 다시 채운다
	static void onChannelChange(void *param, calldata_t *cd); // 시그널 → 메인 스레드 람다가 파괴 뒤에 실행되지 않도록

	std::vector<Channel> channels_;
	std::vector<std::unique_ptr<Live>> lives_;
	StreamSettings streamSettings_;
	std::vector<Profile> profiles_ = {Profile{"Default", {}, {}}}; // 쓰는 프로필의 목적지·품질은 channels_·streamSettings_가 최신
	int activeProfile_ = 0;
	std::vector<std::unique_ptr<EncoderSet>> encoderSets_;
	std::vector<std::string> streamLog_;

	RecordSettings recordSettings_;
	IsoSettings isoSettings_;
	std::unique_ptr<Recorder> recorder_;
	OBSEncoderAutoRelease recordVideo_;
	OBSEncoderAutoRelease recordAudio_;
	State recordState_ = State::Idle;
	std::string recordPath_;
	// 클린 화면 (D-118): 출력 채널 0만 그리는 뷰. 녹화에 쓰는 동안만 둔다
	struct CleanFeed;
	struct CleanRecorder;
	std::unique_ptr<CleanFeed> clean_;
	std::unique_ptr<CleanRecorder> cleanRec_; // "both"의 두 번째 파일
	bool recordOnClean_ = false;              // recordVideo_가 클린 화면을 받음
	std::string cleanPath_;
	video_t *cleanVideo(std::string &error);
	bool startCleanRecorder(const std::string &folder, const std::string &name, const std::string &stamp, std::string &error);
	void releaseCleanIfIdle();
	std::string recordError_;
	int64_t recordStartedNs_ = 0;
	int64_t recordParts_ = 0, isoParts_ = 0; // 지금까지 나눈 횟수

	std::vector<std::unique_ptr<Iso>> isos_;
	int64_t isoStartedNs_ = 0;
	std::string isoError_;
	struct Clipper;
	std::unique_ptr<Clipper> clip_;
	int clipSeconds_ = 30;
	void onIsoState(Iso *iso, State state, const std::string &error);
	void reapIsos(); // 끝난 개별 녹화의 출력·인코더·뷰 해제
};

} // namespace goyo::core
