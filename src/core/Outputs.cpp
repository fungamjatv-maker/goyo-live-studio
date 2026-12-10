// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/Outputs.h"
#include "core/FastHevc.h"
#include "core/ObsCore.h"
#include "core/AudioMixer.h"
#include "core/BusAudio.h"
#include "core/IsoAudio.h"

#include "core/SecretStore.h"
#include "core/WavWriter.h"

#include <graphics/vec2.h>
#include <util/platform.h>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <iterator>
#include <mutex>
#include <random>

namespace goyo::core {

namespace {

// 재접속 (D-110). OBS 프론트엔드 기본은 2초 기다림 · 25회지만, vMix · PRISM처럼 끊기면 바로 다시 붙인다:
// 1) libobs 재접속을 1초 간격으로 몇 번 (송출 지연 버퍼도 유지). 0초는 안 된다: 앞 연결의 정리(end_data_capture)가
//    끝나기 전에 다시 시작하면 libobs 재접속 스레드가 실패를 모른 채 멈춘다 (2026-12-10 시험에서 확인)
// 2) 그래도 안 되면 앱이 출력을 다시 시작: 처음엔 바로, 그다음 1초, 이후 2초마다 — 사용자가 멈출 때까지
constexpr int kRetryDelaySec = 1;
// 감시: 이 시간 넘게 libobs 재접속 중이면 출력을 강제로 끄고 앱이 새로 시작한다
constexpr int64_t kReconnectWatchdogNs = 12000000000LL;
constexpr int kMaxRetries = 3;
int outerRetryMs(int attempt)
{
	return attempt <= 1 ? 0 : attempt <= 3 ? 1000 : 2000;
}
// 신호 약함: 최근 이 시간 안에 프레임이 빠졌거나 혼잡이 이 값보다 크면. 깜빡이지 않게 몇 초 유지
constexpr float kWeakCongestion = 0.30f;
constexpr int64_t kWeakHoldNs = 4000000000LL;

constexpr const char *kAppleH264 = "com.apple.videotoolbox.videoencoder.ave.avc";
constexpr const char *kAppleHevc = "com.apple.videotoolbox.videoencoder.ave.hevc";
constexpr const char *kX264 = "obs_x264";

bool encoderAvailable(const char *id)
{
	const char *type = nullptr;
	for (size_t i = 0; obs_enum_encoder_types(i, &type); ++i)
		if (type && std::strcmp(type, id) == 0)
			return true;
	return false;
}

// 코덱별 하드웨어 인코더 우선 (OBS 단순 모드의 인코더 ID와 같음). 없으면 그 코덱의 아무 영상 인코더, H.264는 x264
const char *pickVideoEncoder(const std::string &codec = "h264")
{
	static const char *h264[] = {
#ifdef __APPLE__
		kAppleH264,
#else
		"obs_nvenc_h264_tex", "ffmpeg_nvenc", "h264_texture_amf", "obs_qsv11_v2",
#endif
		kX264,
	};
	static const char *hevc[] = {
#ifdef __APPLE__
		kAppleHevc,
#else
		"obs_nvenc_hevc_tex", "ffmpeg_hevc_nvenc", "h265_texture_amf", "obs_qsv11_hevc",
#endif
	};
	static const char *av1[] = {
#ifndef __APPLE__
		"obs_nvenc_av1_tex", "av1_texture_amf", "obs_qsv11_av1",
#endif
		nullptr,
	};
	auto first = [](const char *const *list, size_t n) -> const char * {
		for (size_t i = 0; i < n; ++i)
			if (list[i] && encoderAvailable(list[i]))
				return list[i];
		return nullptr;
	};
	const char *id = nullptr;
	if (codec == "hevc")
		id = first(hevc, std::size(hevc));
	else if (codec == "av1")
		id = first(av1, std::size(av1));
	else
		return first(h264, std::size(h264));
	if (id)
		return id;
	// 목록에 없는 인코더라도 그 코덱이면 쓴다 (예: 다른 하드웨어)
	const char *type = nullptr;
	for (size_t i = 0; obs_enum_encoder_types(i, &type); ++i) {
		if (!type || obs_get_encoder_type(type) != OBS_ENCODER_VIDEO)
			continue;
		const char *c = obs_get_encoder_codec(type);
		if (c && codec == c && !(obs_get_encoder_caps(type) & OBS_ENCODER_CAP_DEPRECATED))
			return type;
	}
	return nullptr;
}

const char *pickAudioEncoder()
{
#ifdef __APPLE__
	if (encoderAvailable("CoreAudio_AAC"))
		return "CoreAudio_AAC";
#endif
	return encoderAvailable("ffmpeg_aac") ? "ffmpeg_aac" : nullptr;
}

void applyStreamVideoSettings(obs_encoder_t *enc, const Outputs::StreamSettings &q, bool ownView)
{
	const char *id = obs_encoder_get_id(enc);
	const bool apple = std::strncmp(id, "com.apple.videotoolbox", 22) == 0;
	OBSDataAutoRelease s = obs_data_create();
	// 고정 비트레이트가 아니면 평균 비트레이트 (VideoToolbox는 ABR, 그 밖은 VBR)
	obs_data_set_string(s, "rate_control", q.cbr ? "CBR" : (apple ? "ABR" : "VBR"));
	obs_data_set_int(s, "bitrate", q.videoBitrate);
	obs_data_set_int(s, "keyint_sec", q.keyframeSec);
	obs_data_set_string(s, "profile", q.codec == "h264" ? q.profile.c_str() : "main");
	// baseline은 B-프레임이 없다. NVENC 기본값(bf=2)을 두면 자동 비트레이트가 비트레이트를 바꿀 때
	// nvEncReconfigureEncoder가 "Reconfiguration of number of B-frames not supported"로 실패해 값이 안 바뀐다
	if (q.codec == "h264" && q.profile == "baseline")
		obs_data_set_int(s, "bf", 0);
	if (!q.speed.empty())
		obs_data_set_string(s, "preset", q.speed.c_str());
	else if (std::strcmp(id, kX264) == 0)
		obs_data_set_string(s, "preset", "veryfast");
	if (apple) {
		// 엄격한 CBR: 최대 비트레이트를 목표와 같게
		obs_data_set_bool(s, "limit_bitrate", q.strictCbr);
		if (q.strictCbr)
			obs_data_set_int(s, "max_bitrate", q.videoBitrate);
	}
	obs_encoder_update(enc, s);

	// 인코딩 크기: 출력과 다르면 GPU에서 줄인다 (OBS 고급 출력의 "출력 크기 조정"과 같음)
	obs_video_info ovi = {};
	obs_get_video_info(&ovi);
	// 자기 뷰(자르기·입력 소스)는 뷰가 이미 인코딩 크기로 그린다
	const bool scale = !ownView && q.width > 0 && q.height > 0 &&
			   (uint32_t(q.width) != ovi.output_width || uint32_t(q.height) != ovi.output_height);
	obs_encoder_set_scaled_size(enc, scale ? uint32_t(q.width) : 0, scale ? uint32_t(q.height) : 0);
	obs_encoder_set_gpu_scale_type(enc, scale ? OBS_SCALE_BICUBIC : OBS_SCALE_DISABLE);

	// 프레임 수: 출력보다 낮게만 (나누기). 예: 60 출력 + 30 → 2
	uint32_t divisor = 1;
	if (q.fps > 0 && ovi.fps_den > 0) {
		const double out = double(ovi.fps_num) / ovi.fps_den;
		divisor = uint32_t(std::max(1.0, std::round(out / q.fps)));
	}
	obs_encoder_set_frame_rate_divisor(enc, divisor);
}

// 품질이 같으면 인코더를 함께 쓴다 (송출 지연은 출력마다라 빼고 비교)
std::string qualityKey(const Outputs::StreamSettings &q)
{
	return q.codec + "|" + std::to_string(q.videoBitrate) + "|" + std::to_string(q.audioBitrate) + "|" +
	       std::to_string(q.width) + "x" + std::to_string(q.height) + "|" + std::to_string(q.fps) + "|" +
	       std::to_string(q.keyframeSec) + "|" + q.profile + "|" + q.speed + "|" + (q.cbr ? "c" : "v") +
	       (q.strictCbr ? "s" : "") + "|a" + std::to_string(q.audioTrack) + "|" + q.aspect + "|i" +
	       std::to_string(q.sourceInput);
}

void applyRecordVideoSettings(obs_encoder_t *enc, const Outputs::RecordSettings &r, int streamBitrate)
{
	const char *id = obs_encoder_get_id(enc);
	const bool apple = std::strncmp(id, "com.apple.videotoolbox", 22) == 0 || std::strcmp(id, fasthevc::kId) == 0;
	OBSDataAutoRelease s = obs_data_create();
	obs_data_set_string(s, "profile", r.codec == "hevc" ? "main" : "high");
	if (std::strcmp(id, kX264) == 0)
		obs_data_set_string(s, "preset", "veryfast");
	if (r.bitrate > 0) {
		// vMix Bit Rate: 평균 비트레이트
		obs_data_set_string(s, "rate_control", apple ? "ABR" : "VBR");
		obs_data_set_int(s, "bitrate", r.bitrate);
	} else if (apple) {
		// SimpleOutput::UpdateRecordingSettings_apple과 같음
		obs_data_set_string(s, "rate_control", "CRF");
		obs_data_set_int(s, "quality", r.quality);
	} else if (std::strcmp(id, kX264) == 0) {
		obs_data_set_string(s, "rate_control", "CRF");
		obs_data_set_int(s, "crf", r.quality >= 70 ? 16 : 20);
	} else {
		// Windows 하드웨어 인코더: 송출 비트레이트의 2.5배 CBR (Windows 단계에서 품질 기준으로 다듬을 예정)
		obs_data_set_string(s, "rate_control", "CBR");
		obs_data_set_int(s, "bitrate", streamBitrate * 5 / 2);
	}
	obs_data_set_int(s, "keyint_sec", 2);
	obs_encoder_update(enc, s);
}

void applyAudioSettings(obs_encoder_t *enc, int bitrate)
{
	OBSDataAutoRelease s = obs_data_create();
	obs_data_set_int(s, "bitrate", bitrate);
	obs_encoder_update(enc, s);
}

// BasicOutputHandler.cpp GetStreamOutputType과 같은 규칙
const char *outputTypeFor(obs_service_t *service)
{
	const char *protocol = obs_service_get_protocol(service);
	if (!protocol || !obs_is_output_protocol_registered(protocol))
		return nullptr;
	if (std::strcmp(protocol, "RTMP") == 0 || std::strcmp(protocol, "RTMPS") == 0)
		return "rtmp_output";
	if (std::strcmp(protocol, "SRT") == 0 || std::strcmp(protocol, "RIST") == 0)
		return "ffmpeg_mpegts_muxer";
	return nullptr;
}

std::string stopCodeText(long long code)
{
	switch (code) {
	case OBS_OUTPUT_BAD_PATH:
		return "Invalid address";
	case OBS_OUTPUT_CONNECT_FAILED:
		return "Unable to connect to the server";
	case OBS_OUTPUT_INVALID_STREAM:
		return "The server rejected the stream key or address";
	case OBS_OUTPUT_DISCONNECTED:
		return "Disconnected and unable to reconnect";
	case OBS_OUTPUT_UNSUPPORTED:
		return "Format not supported by this server";
	case OBS_OUTPUT_NO_SPACE:
		return "Not enough disk space";
	case OBS_OUTPUT_ENCODE_ERROR:
		return "Encoding error";
	default:
		return "Output error (" + std::to_string(code) + ")";
	}
}

std::string newId()
{
	static const char hex[] = "0123456789abcdef";
	std::random_device rd;
	std::string id = "ch-";
	for (int i = 0; i < 16; ++i)
		id += hex[rd() % 16];
	return id;
}

std::string secretKey(const std::string &channelId)
{
	return "stream-key/" + channelId;
}

std::string secretAuth(const std::string &channelId)
{
	return "stream-auth/" + channelId;
}

std::string defaultRecordFolder()
{
#ifdef _WIN32
	const char *home = std::getenv("USERPROFILE");
	return std::string(home ? home : "C:") + "\\Videos";
#else
	const char *home = std::getenv("HOME");
	return std::string(home ? home : "") + "/Movies";
#endif
}

} // namespace

// ---------------------------------------------------------------- 출력별 시그널 묶음

struct Outputs::Live {
	Outputs *owner = nullptr;
	std::string id;
	ChannelStatus status;
	OBSServiceAutoRelease service;
	OBSOutputAutoRelease output;
	std::string outputType;
	struct Mark { // 전송 상태를 마지막으로 적은 때의 누적값
		int64_t ns = 0, total = 0, dropped = 0;
		uint64_t bytes = 0;
	} drops, minute, recent;
	bool wanted = false;   // 사용자가 송출을 원함 (멈춤을 누르면 false)
	bool everLive = false; // 이번 송출에서 한 번이라도 붙었음 → 끊기면 계속 다시 붙인다
	int outerAttempts = 0; // 앱이 다시 시작한 횟수 (붙으면 0)
	bool dbr = false;      // 자동 비트레이트를 켜고 시작함 (D-112)
	int64_t reconnectingSinceNs = 0; // 재접속 중이 된 때 (감시용)
	bool watchdogStop = false;       // 감시가 강제로 끔 → 멈춤 신호가 와도 다시 붙인다
	int targetKbps = 0;    // 정한 영상 비트레이트
	int lastKbps = 0;      // 마지막으로 기록한 영상 비트레이트
	int64_t weakUntilNs = 0;
	// 출력보다 나중에 선언 → 먼저 파괴되어 시그널부터 끊긴다
	OBSSignal sigStart, sigStop, sigStopping, sigReconnect, sigReconnectOk;

	void connect()
	{
		signal_handler_t *sh = obs_output_get_signal_handler(output);
		sigStart.Connect(sh, "start", &Live::onStart, this);
		sigStop.Connect(sh, "stop", &Live::onStop, this);
		sigStopping.Connect(sh, "stopping", &Live::onStopping, this);
		sigReconnect.Connect(sh, "reconnect", &Live::onReconnect, this);
		sigReconnectOk.Connect(sh, "reconnect_success", &Live::onReconnectOk, this);
	}

	// 아래 콜백은 출력 스레드에서 온다: 값만 복사해 메인 스레드로 넘긴다
	void postState(State state, std::string error = {}, int retry = 0)
	{
		Outputs *o = owner;
		std::weak_ptr<bool> alive = o->alive_;
		const std::string channelId = id;
		o->post_([o, alive, channelId, state, error = std::move(error), retry]() {
			if (alive.expired())
				return;
			o->setChannelState(channelId, state, error, retry);
		});
	}
	static void onStart(void *p, calldata_t *) { static_cast<Live *>(p)->postState(State::Live); }
	static void onStopping(void *p, calldata_t *) { static_cast<Live *>(p)->postState(State::Stopping); }
	static void onReconnect(void *p, calldata_t *cd)
	{
		static_cast<Live *>(p)->postState(State::Reconnecting, {}, int(calldata_int(cd, "timeout_sec")));
	}
	static void onReconnectOk(void *p, calldata_t *) { static_cast<Live *>(p)->postState(State::Live); }
	static void onStop(void *p, calldata_t *cd)
	{
		auto *self = static_cast<Live *>(p);
		const long long code = calldata_int(cd, "code");
		if (code == OBS_OUTPUT_SUCCESS) {
			self->postState(State::Idle);
			return;
		}
		auto *out = static_cast<obs_output_t *>(calldata_ptr(cd, "output"));
		const char *last = out ? obs_output_get_last_error(out) : nullptr;
		std::string error = stopCodeText(code);
		if (last && *last)
			error += " — " + std::string(last);
		Outputs *o = self->owner;
		std::weak_ptr<bool> alive = o->alive_;
		o->post_([o, alive, channelId = self->id, code, error = std::move(error)]() {
			if (!alive.expired())
				o->onChannelStopped(channelId, code, error);
		});
	}
};

// 품질 하나의 인코더. 자르기(세로·정사각형)나 입력 소스를 쓰면 자기 뷰에서 그린다:
// 비공개 장면에 프로그램 채널(0번 + 오버레이 채널)이나 고른 입력을 넣고 가운데를 보이도록 왼쪽으로 민다.
// 뷰의 기준 크기 = 자른 크기, 출력 크기 = 인코딩 크기 (libobs가 GPU에서 맞춘다)
struct Outputs::EncoderSet {
	std::string key;
	OBSEncoderAutoRelease video;
	OBSEncoderAutoRelease audio;
	obs_view_t *view = nullptr;
	OBSSceneAutoRelease scene;
	bool program = false; // 프로그램 채널을 따라감
	int offsetX = 0;

	~EncoderSet()
	{
		// 인코더 참조를 먼저 놓고(멈춘 출력이 남은 참조를 가질 수 있음) 뷰를 정리
		video = nullptr;
		audio = nullptr;
		if (view) {
			obs_view_remove(view);
			obs_view_set_source(view, 0, nullptr);
			obs_view_destroy(view);
			view = nullptr;
		}
		scene = nullptr;
	}

	void addItem(obs_source_t *src)
	{
		if (!src || !(obs_source_get_output_flags(src) & OBS_SOURCE_VIDEO))
			return;
		obs_sceneitem_t *item = obs_scene_add(scene, src);
		if (!item)
			return;
		vec2 pos;
		vec2_set(&pos, float(-offsetX), 0.0f);
		obs_sceneitem_set_pos(item, &pos);
	}

	// 프로그램 채널을 아래(0번)부터 다시 쌓는다
	void rebuildProgram()
	{
		if (!scene || !program)
			return;
		obs_scene_enum_items(
			scene,
			[](obs_scene_t *, obs_sceneitem_t *item, void *) {
				obs_sceneitem_remove(item);
				return true;
			},
			nullptr);
		for (uint32_t ch = 0; ch < MAX_CHANNELS; ++ch) {
			OBSSourceAutoRelease src = obs_get_output_source(ch);
			addItem(src);
		}
	}
};

struct Outputs::Recorder {
	Outputs *owner = nullptr;
	OBSOutputAutoRelease output;
	std::string type;
	std::unique_ptr<WavWriter> wav;
	OBSSignal sigStart, sigStop, sigStopping;

	void connect()
	{
		signal_handler_t *sh = obs_output_get_signal_handler(output);
		sigStart.Connect(sh, "start", &Recorder::onStart, this);
		sigStop.Connect(sh, "stop", &Recorder::onStop, this);
		sigStopping.Connect(sh, "stopping", &Recorder::onStopping, this);
	}
	void postState(State state, std::string error = {})
	{
		Outputs *o = owner;
		std::weak_ptr<bool> alive = o->alive_;
		o->post_([o, alive, state, error = std::move(error)]() {
			if (alive.expired())
				return;
			o->recordState_ = state;
			o->recordError_ = error;
			if (state == State::Live)
				o->recordStartedNs_ = int64_t(os_gettime_ns());
			if ((state == State::Idle || state == State::Error) && o->recorder_)
				o->recorder_->wav = nullptr;
			if (state == State::Idle || state == State::Error)
				o->releaseCleanIfIdle();
			blog(state == State::Error ? LOG_WARNING : LOG_INFO, "[record] %s %s",
			     state == State::Live ? "녹화 중" : stateText(state), error.c_str());
			o->notify();
		});
	}
	static void onStart(void *p, calldata_t *) { static_cast<Recorder *>(p)->postState(State::Live); }
	static void onStopping(void *p, calldata_t *) { static_cast<Recorder *>(p)->postState(State::Stopping); }
	static void onStop(void *p, calldata_t *cd)
	{
		auto *self = static_cast<Recorder *>(p);
		const long long code = calldata_int(cd, "code");
		if (code == OBS_OUTPUT_SUCCESS) {
			self->postState(State::Idle);
			return;
		}
		auto *out = static_cast<obs_output_t *>(calldata_ptr(cd, "output"));
		const char *last = out ? obs_output_get_last_error(out) : nullptr;
		std::string error = stopCodeText(code);
		if (last && *last)
			error += " — " + std::string(last);
		self->postState(State::Error, error);
	}
};

// 클린 화면 (D-118): 출력 채널 0(프로그램 전환)만 그리는 뷰 = 오버레이 1~8이 없는 본 출력
struct Outputs::CleanFeed {
	obs_view_t *view = nullptr;
	video_t *video = nullptr;

	bool create(std::string &error)
	{
		obs_video_info ovi = {};
		if (!obs_get_video_info(&ovi)) {
			error = "Video is not ready";
			return false;
		}
		view = obs_view_create();
		follow();
		video = obs_view_add2(view, &ovi);
		if (!video) {
			error = "Unable to create the clean picture";
			return false;
		}
		blog(LOG_INFO, "[record] 클린 화면 시작 %ux%u", ovi.output_width, ovi.output_height);
		return true;
	}
	// 출력 채널 0이 바뀌면 따라간다
	void follow()
	{
		if (!view)
			return;
		OBSSourceAutoRelease program = obs_get_output_source(0);
		obs_view_set_source(view, 0, program);
	}
	~CleanFeed()
	{
		if (view) {
			obs_view_remove(view);
			obs_view_set_source(view, 0, nullptr);
			obs_view_destroy(view);
			blog(LOG_INFO, "[record] 클린 화면 끝");
		}
	}
};

// 마스터 + 클린을 함께 녹화할 때 클린 파일 (D-118)
struct Outputs::CleanRecorder {
	Outputs *owner = nullptr;
	OBSOutputAutoRelease output;
	OBSEncoderAutoRelease video;
	OBSEncoderAutoRelease audio;
	OBSSignal sigStop;

	static void onStop(void *p, calldata_t *cd)
	{
		auto *self = static_cast<CleanRecorder *>(p);
		Outputs *o = self->owner;
		const long long code = calldata_int(cd, "code");
		std::weak_ptr<bool> alive = o->alive_;
		o->post_([o, alive, code]() {
			if (alive.expired())
				return;
			blog(code == OBS_OUTPUT_SUCCESS ? LOG_INFO : LOG_WARNING, "[record] 클린 녹화 멈춤 (code %lld)", code);
			if (code != OBS_OUTPUT_SUCCESS && o->recordState_ == State::Live)
				o->recordError_ = "Clean recording stopped: " + stopCodeText(code);
			o->releaseCleanIfIdle();
			o->notify();
		});
	}
	~CleanRecorder()
	{
		sigStop.Disconnect();
		if (output && obs_output_active(output))
			obs_output_force_stop(output);
		output = nullptr; // 출력 → 인코더 순서
		video = nullptr;
		audio = nullptr;
	}
};

// 개별 녹화 하나 (D-048). 해제 순서는 OBS 프론트엔드 DestroyVirtualCamView와 같다:
// 출력 → 인코더 → obs_view_remove → 소스 비우기 → obs_view_destroy (영상 믹스는 그래픽 스레드가 나중에 해제)
struct Outputs::Iso {
	Outputs *owner = nullptr;
	uint64_t id = 0;
	int number = 0;
	std::string name;
	std::string path;
	OBSSourceAutoRelease source; // 시작할 때 잡은 참조 1개
	obs_view_t *view = nullptr; // Output이면 없다
	video_t *frames = nullptr;  // 인코더가 받는 영상 (빠진 프레임 세기)
	uint32_t skippedBefore = 0, dropped = 0;
	std::unique_ptr<IsoAudio> inputAudio; // 입력 소리를 쓸 때. 인코더보다 나중에 없앤다
	std::unique_ptr<WavWriter> wav;
	audio_t *wavAudio = nullptr;
	size_t wavMix = 0;
	std::string wavPath;
	std::string wavBase; // 나눈 파일: 폴더 + 이름 (날짜 앞까지)
	OBSEncoderAutoRelease video;
	OBSEncoderAutoRelease audio;
	OBSOutputAutoRelease output;
	OBSSignal sigStart, sigStop, sigStopping;
	State state = State::Idle;
	std::string error;

	~Iso() { destroy(); }
	std::string label() const { return number > 0 ? std::to_string(number) + " " + name : name; }

	void destroy()
	{
		sigStart.Disconnect();
		sigStop.Disconnect();
		sigStopping.Disconnect();
		countDropped();
		frames = nullptr;
		wav = nullptr;
		if (output && obs_output_active(output))
			obs_output_force_stop(output);
		output = nullptr;
		video = nullptr;
		audio = nullptr;
		inputAudio = nullptr;
		if (view) {
			obs_view_remove(view);
			obs_view_set_source(view, 0, nullptr);
			obs_view_destroy(view);
			view = nullptr;
		}
		source = nullptr;
	}

	void countDropped()
	{
		if (frames)
			dropped = video_output_get_skipped_frames(frames) - skippedBefore;
	}

	void connect()
	{
		signal_handler_t *sh = obs_output_get_signal_handler(output);
		sigStart.Connect(sh, "start", &Iso::onStart, this);
		sigStop.Connect(sh, "stop", &Iso::onStop, this);
		sigStopping.Connect(sh, "stopping", &Iso::onStopping, this);
	}
	// 출력 스레드 → 메인 스레드 (id로 찾으므로 그 사이 지워졌으면 무시)
	void post(State next, std::string err = {})
	{
		Outputs *o = owner;
		std::weak_ptr<bool> alive = o->alive_;
		const uint64_t key = id;
		o->post_([o, alive, key, next, err = std::move(err)]() {
			if (alive.expired())
				return;
			for (auto &iso : o->isos_)
				if (iso->id == key) {
					o->onIsoState(iso.get(), next, err);
					return;
				}
		});
	}
	static void onStart(void *p, calldata_t *) { static_cast<Iso *>(p)->post(State::Live); }
	static void onStopping(void *p, calldata_t *) { static_cast<Iso *>(p)->post(State::Stopping); }
	static void onStop(void *p, calldata_t *cd)
	{
		auto *self = static_cast<Iso *>(p);
		const long long code = calldata_int(cd, "code");
		if (code == OBS_OUTPUT_SUCCESS) {
			self->post(State::Idle);
			return;
		}
		auto *out = static_cast<obs_output_t *>(calldata_ptr(cd, "output"));
		const char *last = out ? obs_output_get_last_error(out) : nullptr;
		std::string error = stopCodeText(code);
		if (last && *last)
			error += " — " + std::string(last);
		self->post(State::Error, error);
	}
};

// ---------------------------------------------------------------- 공통

std::string Outputs::presetServer(const std::string &preset)
{
	// plugins/rtmp-services/data/services.json 의 주소 (Twitch는 Asia Pacific (Seoul))
	if (preset == "youtube" || preset == "ytshorts")
		return "rtmps://a.rtmps.youtube.com:443/live2";
	if (preset == "chzzk")
		return "rtmp://global-rtmp.lip2.navercorp.com:8080/relay";
	if (preset == "soop")
		return "rtmp://stream.soop.live/app/";
	if (preset == "twitch")
		return "rtmp://apn20.contribute.live-video.net/app/";
	if (preset == "facebook")
		return "rtmps://rtmp-api.facebook.com:443/rtmp/";
	return {};
}

// vMix 29 "Quality" 목록과 같은 순서·값 (Parallels의 vMix에서 직접 확인, D-058).
// 크기 0 = 출력 크기 그대로가 아니라 vMix처럼 정해진 인코딩 크기. fps 0 = 출력 그대로.
// 이름에 프로필이 없는 프리셋은 vMix 기본값 Baseline, Twitch는 High.
// 세로(Vertical) 프리셋은 프로그램 가운데를 9:16으로 잘라 보낸다 (D-059).
const std::vector<Outputs::QualityPreset> &Outputs::qualityPresets()
{
	static const std::vector<QualityPreset> list = {
		{"720p25", "H264 720p 2.5Mbps · AAC 128kbps", 1280, 720, 0, 2500, 128, "baseline", "original"},
		{"720p15", "H264 720p 1.5Mbps · AAC 96kbps", 1280, 720, 0, 1500, 96, "baseline", "original"},
		{"fb720p15", "Facebook H264 720p 1.5Mbps · AAC 128kbps", 1280, 720, 0, 1500, 128, "baseline", "original"},
		{"fb720p25", "Facebook H264 720p 2.5Mbps · AAC 128kbps", 1280, 720, 0, 2500, 128, "baseline", "original"},
		{"fb720p35", "Facebook H264 720p 3.5Mbps · AAC 128kbps", 1280, 720, 0, 3500, 128, "baseline", "original"},
		{"fb1080p45", "Facebook H264 1080p 4.5Mbps · AAC 128kbps", 1920, 1080, 0, 4500, 128, "baseline", "original"},
		{"fb1080p6", "Facebook H264 1080p 6Mbps · AAC 128kbps", 1920, 1080, 0, 6000, 128, "baseline", "original"},
		{"480p1", "H264 480p 1Mbps · AAC 96kbps", 854, 480, 0, 1000, 96, "baseline", "original"},
		{"480p05", "H264 480p 500kbps · AAC 96kbps", 854, 480, 0, 500, 96, "baseline", "original"},
		{"360p075", "H264 360p 750kbps · AAC 96kbps", 640, 360, 0, 750, 96, "baseline", "original"},
		{"360p04", "H264 360p 400kbps · AAC 96kbps", 640, 360, 0, 400, 96, "baseline", "original"},
		{"240p04", "H264 240p 400kbps · AAC 96kbps", 426, 240, 0, 400, 96, "baseline", "original"},
		{"240p03", "H264 240p 300kbps · AAC 96kbps", 426, 240, 0, 300, 96, "baseline", "original"},
		{"1080p6", "H264 1080p 6Mbps · AAC 128kbps", 1920, 1080, 0, 6000, 128, "baseline", "original"},
		{"1080p45", "H264 1080p 4.5Mbps · AAC 128kbps", 1920, 1080, 0, 4500, 128, "baseline", "original"},
		{"1080p3", "H264 1080p 3Mbps · AAC 128kbps", 1920, 1080, 0, 3000, 128, "baseline", "original"},
		{"tw1080p60", "Twitch H264 1080p60 6Mbps High · AAC 128kbps", 1920, 1080, 60, 6000, 128, "high", "original"},
		{"tw1080p30", "Twitch H264 1080p30 4.5Mbps High · AAC 128kbps", 1920, 1080, 30, 4500, 128, "high", "original"},
		{"tw720p60", "Twitch H264 720p60 4.5Mbps High · AAC 128kbps", 1280, 720, 60, 4500, 128, "high", "original"},
		{"tw720p30", "Twitch H264 720p30 3.5Mbps High · AAC 128kbps", 1280, 720, 30, 3500, 128, "high", "original"},
		{"2160p8", "H264 2160p 8Mbps · AAC 128kbps", 3840, 2160, 0, 8000, 128, "baseline", "original"},
		{"2160p13", "H264 2160p 13Mbps · AAC 128kbps", 3840, 2160, 0, 13000, 128, "baseline", "original"},
		{"2160p20", "H264 2160p 20Mbps · AAC 128kbps", 3840, 2160, 0, 20000, 128, "baseline", "original"},
		{"2160p30", "H264 2160p 30Mbps · AAC 128kbps", 3840, 2160, 0, 30000, 128, "baseline", "original"},
		{"x720p09", "Twitter Low H264 720p 900kbps · AAC 96kbps", 1280, 720, 0, 900, 96, "baseline", "original"},
		{"x720p25", "Twitter Recommended H264 720p 2.5Mbps · AAC 128kbps", 1280, 720, 0, 2500, 128, "baseline", "original"},
		{"x720p4", "Twitter Max H264 720p 4Mbps · AAC 128kbps", 1280, 720, 0, 4000, 128, "baseline", "original"},
		{"v1280p25", "Vertical H264 1280p 2.5Mbps Main · AAC 128kbps", 720, 1280, 0, 2500, 128, "main", "vertical"},
		{"v1280p35", "Vertical H264 1280p 3.5Mbps Main · AAC 128kbps", 720, 1280, 0, 3500, 128, "main", "vertical"},
		{"v1920p45", "Vertical H264 1920p 4.5Mbps Main · AAC 128kbps", 1080, 1920, 0, 4500, 128, "main", "vertical"},
		{"v1920p6", "Vertical H264 1920p 6Mbps Main · AAC 128kbps", 1080, 1920, 0, 6000, 128, "main", "vertical"},
	};
	return list;
}

void Outputs::applyPreset(StreamSettings &s, const QualityPreset &p)
{
	s.preset = p.key;
	s.width = p.width;
	s.height = p.height;
	s.fps = p.fps;
	s.videoBitrate = p.videoBitrate;
	s.audioBitrate = p.audioBitrate;
	s.codec = "h264";
	s.profile = p.profile;
	s.aspect = p.aspect;
}

std::string Outputs::matchPreset(const StreamSettings &s)
{
	// 값이 같은 프리셋이 여럿(예: 1080p 6Mbps와 Facebook용)이면 고른 이름을 지킨다
	std::string found;
	for (const QualityPreset &p : qualityPresets())
		if (s.codec == "h264" && s.width == p.width && s.height == p.height && s.fps == p.fps &&
		    s.videoBitrate == p.videoBitrate && s.audioBitrate == p.audioBitrate && s.profile == p.profile &&
		    s.aspect == p.aspect) {
			if (s.preset == p.key)
				return p.key;
			if (found.empty())
				found = p.key;
		}
	return found.empty() ? "custom" : found;
}

std::vector<std::pair<std::string, std::string>> Outputs::speedOptions(const std::string &codec)
{
	std::vector<std::pair<std::string, std::string>> out;
	const char *id = pickVideoEncoder(codec);
	if (!id)
		return out;
	obs_properties_t *props = obs_get_encoder_properties(id);
	if (!props)
		return out;
	obs_property_t *p = obs_properties_get(props, "preset");
	if (p && obs_property_get_type(p) == OBS_PROPERTY_LIST &&
	    obs_property_list_format(p) == OBS_COMBO_FORMAT_STRING) {
		for (size_t i = 0; i < obs_property_list_item_count(p); ++i) {
			const char *value = obs_property_list_item_string(p, i);
			const char *name = obs_property_list_item_name(p, i);
			if (value && *value && !obs_property_list_item_disabled(p, i))
				out.emplace_back(value, name && *name ? name : value);
		}
	}
	obs_properties_destroy(props);
	return out;
}

std::string Outputs::encoderNameFor(const std::string &codec)
{
	const char *id = pickVideoEncoder(codec);
	if (!id)
		return "None";
	const char *name = obs_encoder_get_display_name(id);
	return name ? name : id;
}

std::vector<std::string> Outputs::availableCodecs()
{
	std::vector<std::string> out;
	for (const char *c : {"h264", "hevc", "av1"})
		if (pickVideoEncoder(c))
			out.push_back(c);
	if (out.empty() || out.front() != "h264")
		out.insert(out.begin(), "h264");
	return out;
}

std::string Outputs::codecLabel(const std::string &codec)
{
	if (codec == "hevc")
		return "HEVC (H.265)";
	if (codec == "av1")
		return "AV1";
	return "H.264";
}

std::string Outputs::qualitySummary(const StreamSettings &s)
{
	obs_video_info ovi = {};
	const bool have = obs_get_video_info(&ovi) && ovi.fps_den > 0;
	std::string size = s.aspect == "vcanvas" && s.width > 0 ? "9:16 " + std::to_string(s.width) + "x" + std::to_string(s.height) + " "
			   : s.height > 0 ? std::to_string(s.height) + "p"
					: (have ? std::to_string(ovi.output_height) + "p" : "Output Size");
	if (have) {
		const double out = double(ovi.fps_num) / ovi.fps_den;
		const double div = s.fps > 0 ? std::max(1.0, std::round(out / s.fps)) : 1.0;
		size += std::to_string(int(std::lround(out / div)));
	}
	char mbps[16];
	std::snprintf(mbps, sizeof(mbps), "%g", s.videoBitrate / 1000.0);
	if (s.aspect == "vertical")
		size = "Vertical " + size;
	else if (s.aspect == "square")
		size = "Square " + size;
	if (s.sourceInput > 0)
		size = "Input " + std::to_string(s.sourceInput) + " · " + size;
	return size + " · " + mbps + " Mbps · " + (s.codec == "hevc" ? "HEVC" : s.codec == "av1" ? "AV1" : "H.264");
}

const char *Outputs::stateText(State state)
{
	switch (state) {
	case State::Idle:
		return "Ready";
	case State::Starting:
		return "Connecting";
	case State::Live:
		return "Streaming";
	case State::Reconnecting:
		return "Reconnecting";
	case State::Stopping:
		return "Stopping";
	case State::Error:
		return "Error";
	}
	return "";
}

Outputs::Outputs(MainThreadPoster post) : post_(std::move(post)), alive_(std::make_shared<bool>(true))
{
	sigChannel_.Connect(obs_get_signal_handler(), "channel_change", &Outputs::onChannelChange, this);
}

// 메인 캔버스 채널이 바뀜 (채널 잠금을 잡은 채로 부르므로 여기서는 장면을 건드리지 않고 다음 차례로 넘긴다)
void Outputs::onChannelChange(void *param, calldata_t *)
{
	auto *self = static_cast<Outputs *>(param);
	std::weak_ptr<bool> alive = self->alive_;
	self->post_([self, alive]() {
		if (!alive.lock())
			return;
		for (const auto &e : self->encoderSets_)
			e->rebuildProgram();
		if (self->clean_)
			self->clean_->follow();
	});
}

Outputs::~Outputs()
{
	shutdown();
	sigChannel_.Disconnect();
	alive_.reset();
	// 시그널을 끊고 출력을 해제한 뒤 인코더를 해제한다 (출력이 인코더 참조를 가짐)
	lives_.clear();
	encoderSets_.clear(); // 출력을 놓은 뒤 인코더·자르기 뷰
	recorder_.reset();
	cleanRec_.reset();
	recordVideo_ = nullptr; // 클린 뷰보다 먼저
	clean_.reset();
	isos_.clear(); // 출력 → 인코더 → 뷰 순서로 해제 (Iso::destroy)
	clip_.reset();
}

void Outputs::notify()
{
	if (onChanged)
		onChanged();
}

std::string Outputs::videoEncoderName() const
{
	const char *id = pickVideoEncoder(streamSettings_.codec);
	if (!id && recordVideo_)
		id = obs_encoder_get_id(recordVideo_);
	if (!id)
		return "None";
	const char *name = obs_encoder_get_display_name(id);
	return name ? name : id;
}

std::string Outputs::videoSummary()
{
	return VideoSettings::current().label();
}

// ---------------------------------------------------------------- 채널

const Outputs::Channel *Outputs::channel(const std::string &id) const
{
	auto it = std::find_if(channels_.begin(), channels_.end(), [&](const Channel &c) { return c.id == id; });
	return it == channels_.end() ? nullptr : &*it;
}

const Outputs::Channel *Outputs::channelAt(int slot) const
{
	auto it = std::find_if(channels_.begin(), channels_.end(), [&](const Channel &c) { return c.slot == slot; });
	return it == channels_.end() ? nullptr : &*it;
}

Outputs::StreamSettings Outputs::effectiveQuality(const Channel &channel) const
{
	StreamSettings q = streamSettings_;
	if (channel.slot != 0 && !channel.useMainQuality) {
		// vMix "Settings shared across all streams": 키프레임·지연·CBR은 1번 값
		q = channel.quality;
		q.keyframeSec = streamSettings_.keyframeSec;
		q.delaySec = streamSettings_.delaySec;
		q.cbr = streamSettings_.cbr;
		q.strictCbr = streamSettings_.strictCbr;
		q.autoBitrate = streamSettings_.autoBitrate;
	}
	if (channel.canvas == "vertical") {
		// 세로 화면 (D-113): 같은 품질을 세로로 (1920x1080 → 1080x1920)
		q.aspect = "vcanvas";
		q.sourceInput = 0;
		if (q.width <= 0 || q.height <= 0) {
			q.width = 1080;
			q.height = 1920;
		} else if (q.width > q.height) {
			std::swap(q.width, q.height);
		}
	}
	return q;
}

bool Outputs::mainQualityInUse() const
{
	for (const Channel &c : channels_)
		if ((c.slot == 0 || c.useMainQuality) && liveOf(c.id)) {
			const State st = liveOf(c.id)->status.state;
			if (st != State::Idle && st != State::Error)
				return true;
		}
	return false;
}

Outputs::Live *Outputs::liveOf(const std::string &id) const
{
	auto it = std::find_if(lives_.begin(), lives_.end(), [&](const std::unique_ptr<Live> &l) { return l->id == id; });
	return it == lives_.end() ? nullptr : it->get();
}

Outputs::ChannelStatus Outputs::status(const std::string &id) const
{
	Live *live = liveOf(id);
	if (!live)
		return {};
	ChannelStatus st = live->status;
	st.weak = st.state == State::Live && int64_t(os_gettime_ns()) < live->weakUntilNs;
	st.autoBitrate = live->dbr;
	st.targetKbps = live->targetKbps;
	st.videoKbps = live->targetKbps;
	if (st.state == State::Live && live->output)
		if (obs_encoder_t *video = obs_output_get_video_encoder(live->output)) {
			OBSDataAutoRelease s = obs_encoder_get_settings(video);
			if (const int now = int(obs_data_get_int(s, "bitrate")); now > 0)
				st.videoKbps = now;
		}
	// 자동 비트레이트가 화질을 낮춘 동안도 신호 약함 (주황)
	if (st.state == State::Live && live->dbr && st.videoKbps < st.targetKbps * 95 / 100)
		st.weak = true;
	return st;
}

std::string Outputs::addChannel(const Channel &channel)
{
	if (channel.slot < 0 || channel.slot >= kMaxChannels || channelAt(channel.slot))
		return {};
	Channel c = channel;
	if (c.id.empty() || this->channel(c.id))
		c.id = newId();
	channels_.insert(std::upper_bound(channels_.begin(), channels_.end(), c,
					  [](const Channel &a, const Channel &b) { return a.slot < b.slot; }),
			 c);
	auto live = std::make_unique<Live>();
	live->owner = this;
	live->id = c.id;
	lives_.push_back(std::move(live));
	blog(LOG_INFO, "[stream] 채널 추가: %s (%s)", c.name.c_str(), c.server.c_str());
	notify();
	return c.id;
}

bool Outputs::updateChannel(const Channel &channel)
{
	auto it = std::find_if(channels_.begin(), channels_.end(), [&](const Channel &c) { return c.id == channel.id; });
	if (it == channels_.end())
		return false;
	const State st = status(channel.id).state;
	if (st != State::Idle && st != State::Error)
		return false;
	const int slot = it->slot; // 자리는 바꾸지 않는다
	*it = channel;
	it->slot = slot;
	notify();
	return true;
}

void Outputs::removeChannel(const std::string &id)
{
	stopChannel(id);
	if (Live *live = liveOf(id); live && live->output)
		obs_output_force_stop(live->output);
	std::string error;
	if (!secret::remove(secretKey(id), error))
		blog(LOG_WARNING, "[stream] 스트림 키 삭제 실패: %s", error.c_str());
	if (secret::exists(secretAuth(id)) && !secret::remove(secretAuth(id), error))
		blog(LOG_WARNING, "[stream] 인증 비밀번호 삭제 실패: %s", error.c_str());
	channels_.erase(std::remove_if(channels_.begin(), channels_.end(), [&](const Channel &c) { return c.id == id; }),
			channels_.end());
	lives_.erase(std::remove_if(lives_.begin(), lives_.end(),
				    [&](const std::unique_ptr<Live> &l) { return l->id == id; }),
		     lives_.end());
	notify();
}

void Outputs::setChannels(const std::vector<Channel> &channels)
{
	if (isStreaming())
		return;
	channels_.clear();
	lives_.clear();
	for (const Channel &c : channels) {
		Channel copy = c;
		// 자리가 없거나 겹치면 비어 있는 첫 자리로 (예전 파일은 순서대로 1, 2, 3…)
		if (copy.slot < 0 || copy.slot >= kMaxChannels || channelAt(copy.slot)) {
			copy.slot = -1;
			for (int i = 0; i < kMaxChannels && copy.slot < 0; ++i)
				if (!channelAt(i))
					copy.slot = i;
			if (copy.slot < 0) {
				blog(LOG_WARNING, "[stream] 목적지가 %d개를 넘어 뺌: %s", kMaxChannels, copy.name.c_str());
				continue;
			}
		}
		if (copy.id.empty() || channel(copy.id))
			copy.id = newId();
		channels_.push_back(copy);
		auto live = std::make_unique<Live>();
		live->owner = this;
		live->id = copy.id;
		lives_.push_back(std::move(live));
	}
	std::stable_sort(channels_.begin(), channels_.end(), [](const Channel &a, const Channel &b) { return a.slot < b.slot; });
	notify();
}

bool Outputs::hasStreamKey(const std::string &id) const
{
	return secret::exists(secretKey(id));
}

bool Outputs::streamKey(const std::string &id, std::string &key) const
{
	std::string error;
	key.clear();
	return secret::exists(secretKey(id)) && secret::load(secretKey(id), key, error);
}

bool Outputs::setStreamKey(const std::string &id, const std::string &key, std::string &error)
{
	if (key.empty())
		return secret::remove(secretKey(id), error);
	return secret::store(secretKey(id), key, error);
}

bool Outputs::hasStreamPassword(const std::string &id) const
{
	return secret::exists(secretAuth(id));
}

bool Outputs::setStreamPassword(const std::string &id, const std::string &password, std::string &error)
{
	if (password.empty())
		return !secret::exists(secretAuth(id)) || secret::remove(secretAuth(id), error);
	return secret::store(secretAuth(id), password, error);
}

void Outputs::setChannelState(const std::string &id, State state, const std::string &error, int retry)
{
	Live *live = liveOf(id);
	if (!live)
		return;
	ChannelStatus &st = live->status;
	if (state == State::Live && st.state != State::Reconnecting)
		st.startedNs = int64_t(os_gettime_ns());
	if (state == State::Live) {
		live->everLive = true;
		live->outerAttempts = 0;
	}
	if (state != State::Reconnecting)
		live->reconnectingSinceNs = 0;
	else if (!live->reconnectingSinceNs)
		live->reconnectingSinceNs = int64_t(os_gettime_ns());
	if (state == State::Starting)
		st.reconnects = 0;
	if (state == State::Reconnecting && st.state != State::Reconnecting)
		++st.reconnects;
	st.state = state;
	st.error = error;
	st.retrySeconds = retry;
	const Channel *c = channel(id);
	blog(state == State::Error ? LOG_WARNING : LOG_INFO, "[stream] %s: %s %s", c ? c->name.c_str() : id.c_str(),
	     stateText(state), error.c_str());
	// 상태 창 기록
	std::string line = stateText(state);
	if (state == State::Reconnecting && retry > 0)
		line += " (in " + std::to_string(retry) + " seconds)";
	if (!error.empty())
		line += " — " + error;
	addStreamLog(c, id, line);
	notify();
}

void Outputs::onChannelStopped(const std::string &id, long long code, const std::string &error)
{
	Live *live = liveOf(id);
	if (!live)
		return;
	// 사용자가 멈췄거나(정상 종료) 처음 접속부터 실패(주소 · 키 문제)면 그대로 끝
	const bool watchdog = live->watchdogStop;
	live->watchdogStop = false;
	const bool retry = live->wanted && live->everLive &&
			   (watchdog || (code != OBS_OUTPUT_SUCCESS && code != OBS_OUTPUT_BAD_PATH && code != OBS_OUTPUT_UNSUPPORTED));
	if (!retry) {
		live->wanted = false;
		setChannelState(id, code == OBS_OUTPUT_SUCCESS || watchdog ? State::Idle : State::Error, code == OBS_OUTPUT_SUCCESS ? std::string() : error);
		return;
	}
	const int ms = outerRetryMs(++live->outerAttempts);
	const Channel *c = channel(id);
	blog(LOG_WARNING, "[stream] %s: 끊김 (%s) → %d번째 다시 붙이기 %dms 뒤", c ? c->name.c_str() : id.c_str(), error.c_str(),
	     live->outerAttempts, ms);
	setChannelState(id, State::Reconnecting, error, (ms + 999) / 1000);
	std::weak_ptr<bool> alive = alive_;
	QTimer::singleShot(ms, [this, alive, id]() {
		if (!alive.expired())
			retryChannel(id);
	});
}

void Outputs::retryChannel(const std::string &id)
{
	Live *live = liveOf(id);
	if (!live || !live->wanted || !live->output || live->status.state != State::Reconnecting)
		return; // 그사이 멈춤을 눌렀다
	if (obs_output_active(live->output))
		return;
	if (!obs_output_start(live->output)) {
		const char *last = obs_output_get_last_error(live->output);
		onChannelStopped(id, OBS_OUTPUT_CONNECT_FAILED,
				 stopCodeText(OBS_OUTPUT_CONNECT_FAILED) + (last && *last ? " — " + std::string(last) : std::string()));
	}
}

// ---------------------------------------------------------------- 송출

Outputs::EncoderSet *Outputs::ensureStreamEncoders(const StreamSettings &q, std::string &error)
{
	// 아무 출력도 쓰지 않는 인코더 묶음은 치운다 (출력이 참조를 갖고 있으면 libobs가 알아서 유지)
	encoderSets_.erase(std::remove_if(encoderSets_.begin(), encoderSets_.end(),
					  [&](const std::unique_ptr<EncoderSet> &e) {
						  if (obs_encoder_active(e->video) || obs_encoder_active(e->audio))
							  return false;
						  // 시작 중(아직 active 아님)인 출력도 이 인코더를 쓰면 남긴다
						  for (const auto &l : lives_)
							  if (l->output && obs_output_get_video_encoder(l->output) == e->video &&
							      (obs_output_active(l->output) ||
							       (l->status.state != State::Idle && l->status.state != State::Error)))
								  return false;
						  return e->key != qualityKey(q);
					  }),
			   encoderSets_.end());

	const std::string key = qualityKey(q);
	for (const auto &e : encoderSets_)
		if (e->key == key)
			return e.get(); // 같은 품질: 송출 중이면 그대로 함께 쓰고, 아니면 아래 설정이 이미 같다

	const char *vid = pickVideoEncoder(q.codec);
	if (!vid) {
		error = "No encoder available on this computer for " + codecLabel(q.codec);
		return nullptr;
	}
	const char *aid = pickAudioEncoder();
	if (!aid) {
		error = "No AAC encoder available";
		return nullptr;
	}
	auto set = std::make_unique<EncoderSet>();
	set->key = key;
	static int serial = 0; // 인코더 이름이 겹치지 않게
	const std::string n = std::to_string(++serial);
	set->video = obs_video_encoder_create(vid, ("goyo_stream_video_" + n).c_str(), nullptr, nullptr);
	if (!set->video) {
		error = "Unable to create the video encoder: " + std::string(vid);
		return nullptr;
	}
	// 영상: 프로그램 그대로면 메인 영상, 자르기·입력 소스면 자기 뷰
	video_t *videoOut = obs_get_video();
	const bool vcanvas = q.aspect == "vcanvas"; // 세로 화면 (D-113)
	const bool own = vcanvas || q.aspect == "square" || q.aspect == "vertical" || q.sourceInput > 0;
	if (own) {
		obs_video_info ovi = {};
		obs_get_video_info(&ovi);
		obs_source_t *vsrc = vcanvas && verticalSource ? verticalSource() : nullptr;
		if (vcanvas && !vsrc) {
			error = "Vertical canvas is not available";
			return nullptr;
		}
		const int bw = vsrc ? int(obs_source_get_width(vsrc)) : int(ovi.base_width);
		const int bh = vsrc ? int(obs_source_get_height(vsrc)) : int(ovi.base_height);
		int cw = bw;
		if (q.aspect == "vertical")
			cw = (bh * 9 / 16 + 1) & ~1;
		else if (q.aspect == "square")
			cw = bh;
		cw = std::min(cw, bw);
		obs_source_t *inputSrc = nullptr;
		if (q.sourceInput > 0) {
			inputSrc = inputSource ? inputSource(q.sourceInput) : nullptr;
			if (!inputSrc) {
				error = "Input " + std::to_string(q.sourceInput) + " not found (check the video source in Streaming Quality)";
				return nullptr;
			}
		}
		set->scene = obs_scene_create_private(("goyo_stream_view_" + n).c_str());
		set->offsetX = (bw - cw) / 2;
		set->program = q.sourceInput <= 0 && !vcanvas;
		if (set->program)
			set->rebuildProgram();
		else
			set->addItem(vcanvas ? vsrc : inputSrc);
		set->view = obs_view_create();
		obs_view_set_source(set->view, 0, obs_scene_get_source(set->scene));
		obs_video_info vo = ovi;
		vo.base_width = uint32_t(cw);
		vo.base_height = uint32_t(bh);
		vo.output_width = uint32_t(q.width > 0 ? q.width : cw) & ~1u;
		vo.output_height = uint32_t(q.height > 0 ? q.height : bh) & ~1u;
		videoOut = obs_view_add2(set->view, &vo);
		if (!videoOut) {
			error = "Unable to create the cropped output";
			return nullptr;
		}
	}
	obs_encoder_set_video(set->video, videoOut);
	// 오디오 채널: 믹서 0 = MASTER, 1 = BUS A … (vMix "Channels")
	set->audio = obs_audio_encoder_create(aid, ("goyo_stream_audio_" + n).c_str(), nullptr,
					      size_t(std::clamp(q.audioTrack, 0, AudioMixer::kBusCount - 1)), nullptr);
	if (!set->audio) {
		error = "Unable to create the audio encoder: " + std::string(aid);
		return nullptr;
	}
	obs_encoder_set_audio(set->audio, BusAudio::audio());
	applyStreamVideoSettings(set->video, q, own);
	applyAudioSettings(set->audio, q.audioBitrate);
	blog(LOG_INFO, "[stream] 인코더 묶음 %s: %s (%s)", n.c_str(), vid, qualitySummary(q).c_str());
	encoderSets_.push_back(std::move(set));
	return encoderSets_.back().get();
}

bool Outputs::startChannel(const std::string &id, std::string &error)
{
	const Channel *c = channel(id);
	Live *live = liveOf(id);
	if (!c || !live) {
		error = "Destination not found";
		return false;
	}
	const State st = live->status.state;
	if (st != State::Idle && st != State::Error)
		return true; // 이미 송출 중

	std::string key, keyError;
	// SRT·RIST는 주소에 모든 정보가 들어 있어 키가 없어도 된다
	// 1번 다중 비트레이트: 1번 목적지의 서버로 보낸다 (키 = 이 품질의 스트림 이름)
	std::string server = c->server;
	if (c->preset == "mb1") {
		const Channel *main = channelAt(0);
		server = main && main->preset != "mb1" ? main->server : std::string();
	}
	const bool keyless = server.rfind("srt://", 0) == 0 || server.rfind("rist://", 0) == 0;
	if (!(keyless && !secret::exists(secretKey(id))) && !secret::load(secretKey(id), key, keyError)) {
		error = c->name + ": " + (keyError.empty() ? "no stream key (enter it in Streaming Settings)" : keyError);
		setChannelState(id, State::Error, error);
		return false;
	}
	if (server.empty()) {
		error = c->name + ": no server address";
		setChannelState(id, State::Error, error);
		return false;
	}
	// 같은 스트림 키로 이미 나가는 목적지가 있으면 막는다 (한 키 = 화면 하나. 둘이 서로 끊는다) (D-115)
	if (!key.empty())
		for (const Channel &o : channels_) {
			if (o.id == id)
				continue;
			const Live *ol = liveOf(o.id);
			if (!ol || ol->status.state == State::Idle || ol->status.state == State::Error)
				continue;
			std::string okey, e;
			const QUrl ou(QString::fromStdString(o.server)), su(QString::fromStdString(server));
			if (ou.host() == su.host() && ou.port() == su.port() &&
			    secret::exists(secretKey(o.id)) && secret::load(secretKey(o.id), okey, e) && okey == key) {
				error = c->name + ": destination " + std::to_string(o.slot + 1) + " (" + o.name +
					") is already streaming with the same stream key. One key can carry only one picture: use a separate key for Shorts.";
				setChannelState(id, State::Error, error);
				return false;
			}
		}
	const StreamSettings quality = effectiveQuality(*c);
	EncoderSet *enc = ensureStreamEncoders(quality, error);
	if (!enc) {
		setChannelState(id, State::Error, error);
		return false;
	}

	// 서비스: 사용자 지정 서버(rtmp_custom). 키는 메모리에만 두고 파일에는 쓰지 않는다
	OBSDataAutoRelease serviceSettings = obs_data_create();
	obs_data_set_string(serviceSettings, "server", server.c_str());
	obs_data_set_string(serviceSettings, "key", key.c_str());
	// RTMP 인증 (vMix Advanced: Username/Password). rtmp_custom의 use_auth·username·password
	if (!c->username.empty()) {
		std::string pass, passError;
		if (secret::exists(secretAuth(id)))
			secret::load(secretAuth(id), pass, passError);
		obs_data_set_bool(serviceSettings, "use_auth", true);
		obs_data_set_string(serviceSettings, "username", c->username.c_str());
		obs_data_set_string(serviceSettings, "password", pass.c_str());
	} else {
		obs_data_set_bool(serviceSettings, "use_auth", false);
	}
	if (!live->service)
		live->service = obs_service_create_private("rtmp_custom", c->name.c_str(), serviceSettings);
	else
		obs_service_update(live->service, serviceSettings);
	if (!live->service) {
		error = c->name + ": unable to create the service";
		setChannelState(id, State::Error, error);
		return false;
	}

	const char *type = outputTypeFor(live->service);
	if (!type) {
		error = c->name + ": unsupported address (use rtmp://, rtmps:// or srt://)";
		setChannelState(id, State::Error, error);
		return false;
	}
	if (!live->output || live->outputType != type) {
		live->sigStart.Disconnect();
		live->sigStop.Disconnect();
		live->sigStopping.Disconnect();
		live->sigReconnect.Disconnect();
		live->sigReconnectOk.Disconnect();
		const std::string outName = "goyo_stream_" + id;
		live->output = obs_output_create(type, outName.c_str(), nullptr, nullptr);
		if (!live->output) {
			error = c->name + ": unable to create the output (" + type + ")";
			setChannelState(id, State::Error, error);
			return false;
		}
		live->outputType = type;
		live->connect();
	}

	obs_output_set_video_encoder(live->output, enc->video);
	obs_output_set_audio_encoder(live->output, enc->audio, 0);
	obs_output_set_service(live->output, live->service);
	// 자동 비트레이트 (D-112, OBS 프론트엔드 SimpleOutput/AdvancedOutput과 같이 출력 설정 "dyn_bitrate").
	// RTMP 출력만, CBR일 때만 (OBS도 고정 비트레이트에서 쓴다), 송출 지연과는 함께 못 쓴다 (플러그인이 끔).
	// 인코더를 여러 목적지가 같이 쓰면 비트레이트를 한 출력만 조절해야 하므로 먼저 켠 목적지만 켠다
	live->dbr = false;
	live->targetKbps = quality.videoBitrate;
	live->lastKbps = 0;
	if (live->outputType == "rtmp_output") {
		bool shared = false;
		for (const auto &other : lives_)
			if (other.get() != live && other->dbr && other->output && obs_output_get_video_encoder(other->output) == enc->video &&
			    other->status.state != State::Idle && other->status.state != State::Error)
				shared = true;
		live->dbr = quality.autoBitrate && quality.cbr && quality.delaySec == 0 && !shared;
		OBSDataAutoRelease os = obs_data_create();
		obs_data_set_bool(os, "dyn_bitrate", live->dbr);
		obs_output_update(live->output, os);
		if (quality.autoBitrate && !live->dbr)
			blog(LOG_INFO, "[stream] %s: 자동 비트레이트 끔 (%s)", c->name.c_str(),
			     !quality.cbr ? "CBR가 아님" : quality.delaySec ? "송출 지연을 씀" : "같은 인코더를 쓰는 목적지가 이미 조절 중");
	}
	// 송출 지연: OBS 프론트엔드처럼 재접속해도 지연을 유지 (PRESERVE)
	obs_output_set_delay(live->output, uint32_t(std::max(0, quality.delaySec)),
			     quality.delaySec > 0 ? OBS_OUTPUT_DELAY_PRESERVE : 0);
	obs_output_set_reconnect_settings(live->output, kMaxRetries, kRetryDelaySec);
	live->wanted = true;
	live->everLive = false;
	live->outerAttempts = 0;
	live->weakUntilNs = 0;

	setChannelState(id, State::Starting);
	if (!obs_output_start(live->output)) {
		const char *last = obs_output_get_last_error(live->output);
		error = c->name + ": unable to start streaming" + (last && *last ? " — " + std::string(last) : "");
		setChannelState(id, State::Error, error);
		return false;
	}
	blog(LOG_INFO, "[stream] 시작: %s (%s, %s)", c->name.c_str(), type, server.c_str());
	return true;
}

void Outputs::stopChannel(const std::string &id)
{
	Live *live = liveOf(id);
	if (!live || !live->output)
		return;
	live->wanted = false;
	const State st = live->status.state;
	if (st == State::Idle || st == State::Error)
		return;
	// 앱이 다시 붙이려고 기다리는 중(출력은 꺼져 있음): 기다림만 그만둔다
	if (st == State::Reconnecting && !obs_output_active(live->output)) {
		setChannelState(id, State::Idle);
		return;
	}
	// OBS 프론트엔드: 이미 멈추는 중이거나 재접속 중이면 바로(force) 멈춘다
	if (st == State::Stopping || st == State::Reconnecting || st == State::Starting)
		obs_output_force_stop(live->output);
	else
		obs_output_stop(live->output);
}

bool Outputs::startStreaming(std::string &error, Group group)
{
	bool any = false;
	bool attempted = false;
	std::string errors;
	for (const Channel &c : std::vector<Channel>(channels_)) {
		if (!c.enabled || !inGroup(c, group))
			continue;
		attempted = true;
		std::string e;
		if (startChannel(c.id, e))
			any = true;
		else if (!e.empty())
			errors += (errors.empty() ? "" : "\n") + e;
	}
	if (!attempted)
		errors = group == Group::Vertical    ? "No 9:16 (Shorts) destination is enabled"
			 : group == Group::Landscape ? "No 16:9 (landscape) destination is enabled"
						     : "No streaming destination is enabled";
	error = errors;
	return any;
}

void Outputs::stopStreaming(Group group)
{
	for (const Channel &c : std::vector<Channel>(channels_))
		if (inGroup(c, group))
			stopChannel(c.id);
}

bool Outputs::isStreaming(Group group) const
{
	for (const Channel &c : channels_) {
		if (!inGroup(c, group))
			continue;
		const auto it = std::find_if(lives_.begin(), lives_.end(), [&](const std::unique_ptr<Live> &l) { return l->id == c.id; });
		if (it != lives_.end() && (*it)->status.state != State::Idle && (*it)->status.state != State::Error)
			return true;
	}
	return false;
}

bool Outputs::setStreamSettings(const StreamSettings &settings)
{
	if (mainQualityInUse())
		return false;
	streamSettings_ = settings;
	notify();
	return true;
}

// ---------------------------------------------------------------- 프로필

std::vector<std::string> Outputs::profileNames() const
{
	std::vector<std::string> names;
	for (const Profile &p : profiles_)
		names.push_back(p.name);
	return names;
}

std::vector<Outputs::Profile> Outputs::profilesSnapshot() const
{
	std::vector<Profile> list = profiles_;
	list[size_t(activeProfile_)].channels = channels_;
	list[size_t(activeProfile_)].settings = streamSettings_;
	return list;
}

bool Outputs::selectProfile(int index)
{
	if (index < 0 || index >= int(profiles_.size()) || isStreaming())
		return false;
	if (index == activeProfile_)
		return true;
	profiles_[size_t(activeProfile_)].channels = channels_;
	profiles_[size_t(activeProfile_)].settings = streamSettings_;
	activeProfile_ = index;
	streamSettings_ = profiles_[size_t(index)].settings;
	setChannels(profiles_[size_t(index)].channels); // notify 포함
	blog(LOG_INFO, "[stream] 프로필: %s", profiles_[size_t(index)].name.c_str());
	return true;
}

int Outputs::addProfile(const std::string &name, std::string &error)
{
	if (isStreaming()) {
		error = "The profile cannot be changed while streaming";
		return -1;
	}
	// 지금 목적지를 새 ID로 복사하고 스트림 키도 복사 (vMix "Add"는 지금 프로필을 복사)
	Profile p;
	p.name = name;
	p.settings = streamSettings_;
	for (Channel c : channels_) {
		const std::string oldId = c.id;
		c.id = newId();
		std::string key, e;
		if (secret::exists(secretKey(oldId)) && secret::load(secretKey(oldId), key, e) && !key.empty())
			secret::store(secretKey(c.id), key, e);
		std::string pass;
		if (secret::exists(secretAuth(oldId)) && secret::load(secretAuth(oldId), pass, e) && !pass.empty())
			secret::store(secretAuth(c.id), pass, e);
		p.channels.push_back(c);
	}
	profiles_[size_t(activeProfile_)].channels = channels_;
	profiles_[size_t(activeProfile_)].settings = streamSettings_;
	profiles_.push_back(p);
	activeProfile_ = int(profiles_.size()) - 1;
	setChannels(p.channels);
	return activeProfile_;
}

bool Outputs::renameProfile(int index, const std::string &name)
{
	if (index < 0 || index >= int(profiles_.size()) || name.empty())
		return false;
	profiles_[size_t(index)].name = name;
	notify();
	return true;
}

bool Outputs::removeProfile(int index)
{
	if (index < 0 || index >= int(profiles_.size()) || profiles_.size() < 2 || isStreaming())
		return false;
	const std::vector<Channel> gone = index == activeProfile_ ? channels_ : profiles_[size_t(index)].channels;
	if (index != activeProfile_) {
		profiles_[size_t(activeProfile_)].channels = channels_;
		profiles_[size_t(activeProfile_)].settings = streamSettings_;
	}
	for (const Channel &c : gone) {
		std::string e;
		secret::remove(secretKey(c.id), e);
		if (secret::exists(secretAuth(c.id)))
			secret::remove(secretAuth(c.id), e);
	}
	profiles_.erase(profiles_.begin() + index);
	if (activeProfile_ >= index && activeProfile_ > 0)
		--activeProfile_;
	streamSettings_ = profiles_[size_t(activeProfile_)].settings;
	setChannels(profiles_[size_t(activeProfile_)].channels);
	return true;
}

void Outputs::setProfiles(const std::vector<Profile> &profiles, int active)
{
	if (isStreaming())
		return;
	profiles_ = profiles.empty() ? std::vector<Profile>{Profile{"Default", {}, {}}} : profiles;
	activeProfile_ = std::clamp(active, 0, int(profiles_.size()) - 1);
	streamSettings_ = profiles_[size_t(activeProfile_)].settings;
	setChannels(profiles_[size_t(activeProfile_)].channels);
}

void Outputs::addStreamLog(const Channel *channel, const std::string &id, const std::string &text)
{
	const std::time_t now = std::time(nullptr);
	char stamp[16];
	std::strftime(stamp, sizeof(stamp), "%H:%M:%S", std::localtime(&now));
	streamLog_.push_back(std::string("[") + stamp + "] " + (channel ? std::to_string(channel->slot + 1) + " " + channel->name : id) +
			     ": " + text);
	if (streamLog_.size() > 200)
		streamLog_.erase(streamLog_.begin(), streamLog_.begin() + long(streamLog_.size() - 200));
}

void Outputs::logStreamHealth()
{
	const int64_t now = int64_t(os_gettime_ns());
	for (const auto &live : lives_) {
		// 재접속 감시 (D-110): libobs 재접속이 오래 걸리면 출력을 끄고 앱이 바로 새로 시작한다
		if (live->status.state == State::Reconnecting && live->wanted && live->output && obs_output_active(live->output) &&
		    live->reconnectingSinceNs && now - live->reconnectingSinceNs > kReconnectWatchdogNs && !live->watchdogStop) {
			const Channel *ch = channel(live->id);
			blog(LOG_WARNING, "[stream] %s: 재접속이 %lld초째 끝나지 않음 → 출력을 새로 시작", ch ? ch->name.c_str() : live->id.c_str(),
			     (long long)((now - live->reconnectingSinceNs) / 1000000000LL));
			live->watchdogStop = true;
			live->reconnectingSinceNs = now; // 다음 감시는 다시 12초 뒤
			obs_output_force_stop(live->output);
		}
		if (live->status.state != State::Live || !live->output || !obs_output_active(live->output)) {
			live->drops = live->minute = live->recent = {};
			continue;
		}
		const Live::Mark cur = {now, obs_output_get_total_frames(live->output), obs_output_get_frames_dropped(live->output),
					obs_output_get_total_bytes(live->output)};
		// 자동 비트레이트가 바꾼 값을 기록 (D-112)
		if (live->dbr)
			if (obs_encoder_t *video = obs_output_get_video_encoder(live->output)) {
				OBSDataAutoRelease es = obs_encoder_get_settings(video);
				const int kbps = int(obs_data_get_int(es, "bitrate"));
				if (kbps > 0 && live->lastKbps > 0 && std::abs(kbps - live->lastKbps) >= std::max(100, live->targetKbps / 20)) {
					const Channel *ch = channel(live->id);
					blog(LOG_INFO, "[stream] %s: 자동 비트레이트 %d → %d kbps (정한 값 %d)", ch ? ch->name.c_str() : live->id.c_str(),
					     live->lastKbps, kbps, live->targetKbps);
					addStreamLog(ch, live->id,
						     "Auto bitrate " + std::to_string(live->lastKbps) + " → " + std::to_string(kbps) + " kbps (set " +
							     std::to_string(live->targetKbps) + ")");
					live->lastKbps = kbps;
				} else if (live->lastKbps == 0 && kbps > 0) {
					live->lastKbps = kbps;
				}
			}
		// 신호 약함 (D-110): 2초 사이 프레임이 빠졌거나 혼잡하면 몇 초 동안 주황으로
		{
			Live::Mark &r = live->recent;
			if (!r.ns || cur.dropped < r.dropped)
				r = cur;
			const float congestion = obs_output_get_congestion(live->output);
			live->status.congestion = congestion;
			if (cur.dropped > r.dropped || congestion > kWeakCongestion)
				live->weakUntilNs = now + kWeakHoldNs;
			if (now - r.ns >= 2000000000LL)
				r = cur;
		}
		// 처음이거나 다시 접속해 누적값이 줄었으면 여기부터 센다
		for (Live::Mark *m : {&live->drops, &live->minute})
			if (!m->ns || cur.total < m->total || cur.dropped < m->dropped || cur.bytes < m->bytes)
				*m = cur;
		const auto mbps = [&cur](const Live::Mark &m) { return double(cur.bytes - m.bytes) * 8000.0 / double(cur.ns - m.ns); };
		const Channel *c = channel(live->id);
		const char *name = c ? c->name.c_str() : live->id.c_str();
		if (const Live::Mark m = live->drops; now - m.ns >= 10000000000LL) {
			const long long lost = cur.dropped - m.dropped, total = cur.total - m.total;
			if (lost > 0) {
				const double sec = double(now - m.ns) / 1e9;
				blog(LOG_WARNING, "[stream] %s: 지난 %.0f초에 프레임 %lld / %lld개 빠짐 (인터넷 전송 %.2f Mbps)", name, sec, lost, total,
				     mbps(m));
				char text[96];
				std::snprintf(text, sizeof(text), "Dropped %lld of %lld frames in %.0f seconds (%.2f Mbps)", lost, total, sec, mbps(m));
				addStreamLog(c, live->id, text);
			}
			live->drops = cur;
		}
		if (const Live::Mark m = live->minute; now - m.ns >= 60000000000LL) {
			blog(LOG_INFO, "[stream] %s: 전송 %.2f Mbps, 지금까지 빠진 프레임 %lld / %lld개", name, mbps(m), (long long)cur.dropped,
			     (long long)cur.total);
			live->minute = cur;
		}
	}
}

std::vector<Outputs::ChannelStats> Outputs::channelStats() const
{
	std::vector<ChannelStats> out;
	for (const Channel &c : channels_) {
		ChannelStats st;
		st.id = c.id;
		st.name = c.name;
		if (Live *live = liveOf(c.id)) {
			st.state = live->status.state;
			if (live->output && obs_output_active(live->output)) {
				st.totalFrames = obs_output_get_total_frames(live->output);
				st.droppedFrames = obs_output_get_frames_dropped(live->output);
				st.totalBytes = obs_output_get_total_bytes(live->output);
			}
		}
		out.push_back(std::move(st));
	}
	return out;
}

// ---------------------------------------------------------------- 녹화

std::string Outputs::recordFolder() const
{
	return recordSettings_.folder.empty() ? defaultRecordFolder() : recordSettings_.folder;
}

bool Outputs::setIsoSettings(const IsoSettings &settings)
{
	if (isIsoRecording() || isoState() == State::Stopping)
		return false;
	isoSettings_ = settings;
	IsoSettings &n = isoSettings_;
	if (n.format != "mkv" && n.format != "mov")
		n.format = "mp4";
	n.audio = std::clamp(n.audio, IsoSettings::kInputAudio, AudioMixer::kBusCount - 1);
	n.splitMinutes = std::clamp(n.splitMinutes, 0, 24 * 60);
	notify();
	return true;
}

std::string Outputs::isoFolder(const std::string &own) const
{
	return !own.empty() ? own : !isoSettings_.folder.empty() ? isoSettings_.folder : recordFolder();
}

bool Outputs::setRecordSettings(const RecordSettings &settings)
{
	// 개별 녹화도 코덱·품질을 함께 쓰므로 같이 막는다
	if (isRecording() || recordState_ == State::Stopping || isIsoRecording() || isoState() == State::Stopping)
		return false;
	recordSettings_ = settings;
	RecordSettings &n = recordSettings_;
	if (n.format != "mkv" && n.format != "mov")
		n.format = "mp4";
	if (n.codec != "hevc" || !pickVideoEncoder("hevc"))
		n.codec = "h264";
	n.audioTrack = std::clamp(n.audioTrack, 0, AudioMixer::kBusCount - 1);
	n.audioBitrate = std::clamp(n.audioBitrate, 64, 320);
	n.bitrate = n.bitrate <= 0 ? 0 : std::clamp(n.bitrate, 500, 300000);
	n.splitMinutes = std::clamp(n.splitMinutes, 0, 24 * 60);
	if (n.feed != "clean" && n.feed != "both")
		n.feed = "master";
	// 인코더 종류 · 오디오 트랙이 바뀌었을 수 있으므로 다음 녹화에서 새로 만든다
	if (recorder_ && recorder_->output) {
		obs_output_set_video_encoder(recorder_->output, nullptr);
		obs_output_set_audio_encoder(recorder_->output, nullptr, 0);
	}
	recordVideo_ = nullptr;
	recordAudio_ = nullptr;
	notify();
	return true;
}

bool Outputs::ensureRecordEncoders(std::string &error)
{
	const char *id = recordEncoderId();
	if (!id) {
		error = "No video encoder available";
		return false;
	}
	if (recordVideo_ && recordVideoId_ != id) { // 출력 크기 · 프레임 속도가 바뀌어 다른 인코더를 쓴다
		if (recorder_ && recorder_->output)
			obs_output_set_video_encoder(recorder_->output, nullptr);
		recordVideo_ = nullptr;
	}
	if (!recordVideo_) {
		recordVideo_ = obs_video_encoder_create(id, "goyo_record_video", nullptr, nullptr);
		if (!recordVideo_) {
			error = "Unable to create the recording video encoder: " + std::string(id);
			return false;
		}
		recordVideoId_ = id;
		blog(LOG_INFO, "[record] 영상 인코더: %s", id);
	}
	// 출력 크기를 바꾸면 영상 줄기가 새로 생긴다 (D-086). 클린만 녹화하면 클린 뷰 (D-118)
	recordOnClean_ = recordSettings_.feed == "clean";
	video_t *recordFrames = recordOnClean_ ? cleanVideo(error) : obs_get_video();
	if (!recordFrames)
		return false;
	obs_encoder_set_video(recordVideo_, recordFrames);
	if (!recordAudio_) {
		const char *id = pickAudioEncoder();
		if (!id) {
			error = "No AAC encoder available";
			return false;
		}
		recordAudio_ = obs_audio_encoder_create(id, "goyo_record_audio", nullptr, size_t(recordSettings_.audioTrack), nullptr);
		if (!recordAudio_) {
			error = "Unable to create the recording audio encoder: " + std::string(id);
			return false;
		}
		obs_encoder_set_audio(recordAudio_, BusAudio::audio());
	}
	applyRecordVideoSettings(recordVideo_, recordSettings_, streamSettings_.videoBitrate);
	applyAudioSettings(recordAudio_, recordSettings_.audioBitrate);
	return true;
}

namespace {

// 파일 이름에 쓸 수 없는 글자를 바꾼다
std::string safeFileName(const std::string &name)
{
	std::string out;
	for (char c : name)
		out += std::strchr("/\\:*?\"<>|", c) ? '_' : c;
	return out.empty() ? std::string("Input") : out;
}

std::string timeStamp()
{
	char stamp[32];
	const std::time_t now = std::time(nullptr);
	std::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H-%M-%S", std::localtime(&now));
	return stamp;
}

#ifdef _WIN32
constexpr char kSep = '\\';
#else
constexpr char kSep = '/';
#endif

} // namespace

bool Outputs::recordsFastHevc()
{
	obs_video_info ovi = {};
	return obs_get_video_info(&ovi) && fasthevc::needed(ovi.output_width, ovi.output_height, ovi.fps_num, ovi.fps_den) &&
	       encoderAvailable(fasthevc::kId);
}

const char *Outputs::recordEncoderId() const
{
	if (recordsFastHevc())
		return fasthevc::kId;
	if (!recordSettings_.hardware && recordSettings_.codec == "h264" && encoderAvailable(kX264))
		return kX264;
	return pickVideoEncoder(recordSettings_.codec);
}

const char *Outputs::recordOutputType(const std::string &format)
{
	// SimpleOutput: 하이브리드 MP4 · MOV = mp4_output · mov_output, 나머지 = ffmpeg_muxer
	return format == "mkv" ? "ffmpeg_muxer" : format == "mov" ? "mov_output" : "mp4_output";
}

obs_data_t *Outputs::recordOutputSettings(const std::string &path, const std::string &folder, const std::string &name,
					  const std::string &fileFormat, bool split)
{
	obs_data_t *s = obs_data_create();
	obs_data_set_string(s, "path", path.c_str());
	// 새 파일 나누기: 다음 파일 이름은 출력이 스스로 만든다 (OBS 프론트엔드 SimpleOutput과 같은 값)
	std::string format = name;
	std::replace(format.begin(), format.end(), '%', '_');
	obs_data_set_string(s, "directory", folder.c_str());
	obs_data_set_string(s, "format", (format + " %CCYY-%MM-%DD %hh-%mm-%ss").c_str());
	obs_data_set_string(s, "extension", fileFormat.c_str());
	obs_data_set_bool(s, "allow_spaces", true);
	obs_data_set_bool(s, "allow_overwrite", false);
	obs_data_set_bool(s, "split_file", split);
	// mp4/mov 출력의 max_time_sec는 키프레임이 그 시각 1 ms 안에 있어야만 나뉜다 → 시간은 tick()에서 재고 split_file을 부른다
	obs_data_set_int(s, "max_time_sec", 0);
	obs_data_set_int(s, "max_size_mb", 0);
	return s;
}

void Outputs::tick()
{
	const int64_t now = int64_t(os_gettime_ns());
	const auto split = [](obs_output_t *output) {
		calldata_t cd = {};
		proc_handler_call(obs_output_get_proc_handler(output), "split_file", &cd); // 다음 키프레임에서 나뉜다
		calldata_free(&cd);
	};
	// 지금까지 나눈 횟수. 녹화가 새로 시작되면 경과 시간이 줄어 0으로 돌아간다
	const auto parts = [now](int64_t started, int minutes) {
		return started > 0 && minutes > 0 ? (now - started) / (int64_t(minutes) * 60 * 1000000000) : 0;
	};
	const int64_t rec = recordState_ == State::Live ? parts(recordStartedNs_, recordSettings_.splitMinutes) : 0;
	if (rec > recordParts_ && recorder_ && recorder_->output) {
		split(recorder_->output);
		if (recorder_->wav)
			recorder_->wav->split(recordFolder() + kSep + safeFileName(recordSettings_.name.empty() ? "GOYO" : recordSettings_.name) + " " +
					      timeStamp() + ".wav");
	}
	if (rec > recordParts_ && cleanRec_ && cleanRec_->output && obs_output_active(cleanRec_->output))
		split(cleanRec_->output);
	recordParts_ = rec;
	// 녹화가 끝났으면 클린 뷰를 놓는다 (멈춤 신호 때는 아직 활성일 수 있어 여기서 다시 본다)
	if (clean_ && (recordState_ == State::Idle || recordState_ == State::Error))
		releaseCleanIfIdle();
	const int64_t iso = parts(isoStartedNs_, isoSettings_.splitMinutes);
	for (auto &i : isos_) {
		i->countDropped();
		if (iso <= isoParts_ || !i->output || !obs_output_active(i->output))
			continue;
		split(i->output);
		if (i->wav)
			i->wav->split(i->wavBase + " " + timeStamp() + ".wav");
	}
	isoParts_ = iso;
}

bool Outputs::startRecording(std::string &error)
{
	if (recordState_ != State::Idle && recordState_ != State::Error)
		return true;
	if (!ensureRecordEncoders(error))
		return false;

	const std::string folder = recordFolder();
	if (os_mkdirs(folder.c_str()) == MKDIR_ERROR) {
		error = "Unable to create the recording folder: " + folder;
		return false;
	}
	const std::string stamp = timeStamp();
	const std::string base = safeFileName(recordSettings_.name.empty() ? "GOYO" : recordSettings_.name);
	const std::string name = recordOnClean_ ? base + " CLEAN" : base;
	recordPath_ = folder + kSep + name + " " + stamp + "." + recordSettings_.format;
	cleanPath_.clear();

	const char *type = recordOutputType(recordSettings_.format);
	if (!recorder_ || recorder_->type != type) {
		recorder_ = std::make_unique<Recorder>();
		recorder_->owner = this;
		recorder_->type = type;
		recorder_->output = obs_output_create(type, "goyo_record", nullptr, nullptr);
		if (!recorder_->output) {
			recorder_.reset();
			error = std::string("Unable to create the recording output: ") + type;
			return false;
		}
		recorder_->connect();
	}
	OBSDataAutoRelease s = recordOutputSettings(recordPath_, folder, name, recordSettings_.format, recordSettings_.splitMinutes > 0);
	obs_output_update(recorder_->output, s);
	obs_output_set_video_encoder(recorder_->output, recordVideo_);
	obs_output_set_audio_encoder(recorder_->output, recordAudio_, 0);

	recordState_ = State::Starting;
	recordError_.clear();
	notify();
	if (!obs_output_start(recorder_->output)) {
		const char *last = obs_output_get_last_error(recorder_->output);
		error = "Unable to start recording" + (last && *last ? " — " + std::string(last) : std::string());
		recordState_ = State::Error;
		recordError_ = error;
		releaseCleanIfIdle();
		notify();
		return false;
	}
	blog(LOG_INFO, "[record] 시작: %s", recordPath_.c_str());
	// 마스터 + 클린 (D-118): 클린 파일을 따로. 실패해도 마스터 녹화는 계속
	if (recordSettings_.feed == "both") {
		std::string cleanError;
		if (!startCleanRecorder(folder, base + " CLEAN", stamp, cleanError)) {
			blog(LOG_WARNING, "[record] 클린 녹화 시작 실패: %s", cleanError.c_str());
			recordError_ = "Clean recording: " + cleanError;
			releaseCleanIfIdle();
		}
	}
	if (recordSettings_.wav) {
		std::string wavError;
		recorder_->wav = WavWriter::start(BusAudio::audio(), size_t(recordSettings_.audioTrack), folder + kSep + name + " " + stamp + ".wav", wavError);
		if (!recorder_->wav)
			blog(LOG_WARNING, "[wav] %s", wavError.c_str()); // 녹화는 계속
	}
	return true;
}

video_t *Outputs::cleanVideo(std::string &error)
{
	if (!clean_) {
		auto c = std::make_unique<CleanFeed>();
		if (!c->create(error))
			return nullptr;
		clean_ = std::move(c);
	}
	return clean_->video;
}

bool Outputs::startCleanRecorder(const std::string &folder, const std::string &name, const std::string &stamp, std::string &error)
{
	cleanRec_.reset();
	video_t *frames = cleanVideo(error);
	if (!frames)
		return false;
	const char *vid = recordEncoderId();
	const char *aid = pickAudioEncoder();
	if (!vid || !aid) {
		error = "No encoder available";
		return false;
	}
	auto c = std::make_unique<CleanRecorder>();
	c->owner = this;
	c->video = obs_video_encoder_create(vid, "goyo_record_clean_video", nullptr, nullptr);
	c->audio = obs_audio_encoder_create(aid, "goyo_record_clean_audio", nullptr, size_t(recordSettings_.audioTrack), nullptr);
	c->output = obs_output_create(recordOutputType(recordSettings_.format), "goyo_record_clean", nullptr, nullptr);
	if (!c->video || !c->audio || !c->output) {
		error = "Unable to prepare the clean recording";
		return false;
	}
	applyRecordVideoSettings(c->video, recordSettings_, streamSettings_.videoBitrate);
	obs_encoder_set_video(c->video, frames);
	applyAudioSettings(c->audio, recordSettings_.audioBitrate);
	obs_encoder_set_audio(c->audio, BusAudio::audio());
	const std::string path = folder + kSep + name + " " + stamp + "." + recordSettings_.format;
	OBSDataAutoRelease s = recordOutputSettings(path, folder, name, recordSettings_.format, recordSettings_.splitMinutes > 0);
	obs_output_update(c->output, s);
	obs_output_set_video_encoder(c->output, c->video);
	obs_output_set_audio_encoder(c->output, c->audio, 0);
	c->sigStop.Connect(obs_output_get_signal_handler(c->output), "stop", &CleanRecorder::onStop, c.get());
	if (!obs_output_start(c->output)) {
		const char *last = obs_output_get_last_error(c->output);
		error = "Unable to start" + (last && *last ? " — " + std::string(last) : std::string());
		return false;
	}
	cleanPath_ = path;
	blog(LOG_INFO, "[record] 클린 녹화 시작: %s", path.c_str());
	cleanRec_ = std::move(c);
	return true;
}

// 녹화가 모두 멈췄으면 클린 뷰를 놓는다 (렌더 비용). 인코더가 뷰의 영상 줄기를 잡고 있으므로 먼저 놓는다
void Outputs::releaseCleanIfIdle()
{
	if (!clean_)
		return;
	if (recorder_ && recorder_->output && obs_output_active(recorder_->output))
		return;
	if (cleanRec_ && cleanRec_->output && obs_output_active(cleanRec_->output))
		return;
	cleanRec_.reset();
	if (recordOnClean_) {
		if (recorder_ && recorder_->output)
			obs_output_set_video_encoder(recorder_->output, nullptr);
		recordVideo_ = nullptr; // 다음 녹화에서 새로
		recordOnClean_ = false;
	}
	clean_.reset();
}

void Outputs::stopRecording()
{
	if (cleanRec_ && cleanRec_->output && obs_output_active(cleanRec_->output)) {
		if (recordState_ == State::Stopping)
			obs_output_force_stop(cleanRec_->output);
		else
			obs_output_stop(cleanRec_->output);
	}
	if (!recorder_ || !recorder_->output)
		return;
	if (recordState_ == State::Stopping)
		obs_output_force_stop(recorder_->output);
	else if (recordState_ == State::Live || recordState_ == State::Starting)
		obs_output_stop(recorder_->output);
}

// ---------------------------------------------------------------- 개별 녹화 (ISO, D-048)

bool Outputs::startIso(const std::vector<IsoTarget> &targets, std::string &error)
{
	if (isIsoRecording())
		return true;
	if (isoState() == State::Stopping) {
		error = "MultiCorder is stopping";
		return false;
	}
	isos_.clear();
	isoError_.clear();
	isoStartedNs_ = 0;
	if (targets.empty()) {
		error = "No inputs selected. Choose inputs in the MultiCorder settings";
		return false;
	}
	const char *videoId = recordEncoderId();
	const char *audioId = pickAudioEncoder();
	if (!videoId || !audioId) {
		error = "No encoder available";
		return false;
	}
	obs_video_info ovi = {};
	if (!obs_get_video_info(&ovi)) {
		error = "Unable to read the video settings";
		return false;
	}
	const std::string stamp = timeStamp();
	const char *type = recordOutputType(isoSettings_.format);
	const std::string prefix = safeFileName(recordSettings_.name.empty() ? "GOYO" : recordSettings_.name);
	static uint64_t nextId = 1;

	// 1) 모두 만든다 (뷰 → 인코더 → 출력)
	std::string errors;
	for (const IsoTarget &t : targets) {
		auto iso = std::make_unique<Iso>();
		iso->owner = this;
		iso->id = nextId++;
		iso->number = t.number;
		iso->name = t.name;
		const bool output = t.source == nullptr;
		const std::string folder = isoFolder(t.folder);
		const std::string isoName = output ? std::string(" ISO Output") : " ISO " + std::to_string(t.number) + " " + safeFileName(t.name);
		const std::string base = folder + kSep + prefix + " " + stamp + isoName;
		iso->path = base + "." + isoSettings_.format;
		iso->wavBase = folder + kSep + prefix + isoName;
		const std::string tag = std::to_string(iso->id);
		auto fail = [&](const std::string &why) {
			iso->state = State::Error;
			iso->error = why;
			errors += (errors.empty() ? "" : "\n") + iso->label() + ": " + why;
		};
		if (os_mkdirs(folder.c_str()) == MKDIR_ERROR) {
			fail("Unable to create the recording folder: " + folder);
			isos_.push_back(std::move(iso));
			continue;
		}
		video_t *video = obs_get_video();
		if (!output) {
			iso->source = obs_source_get_ref(t.source);
			if (!iso->source) {
				fail("Input not found");
				isos_.push_back(std::move(iso));
				continue;
			}
			iso->view = obs_view_create();
			obs_view_set_source(iso->view, 0, iso->source);
			video = obs_view_add2(iso->view, &ovi);
		}
		iso->frames = video;
		iso->skippedBefore = video ? video_output_get_skipped_frames(video) : 0;
		// 소리: 입력마다 자기 소리, 또는 고른 버스. Output은 MASTER
		audio_t *audio = BusAudio::audio();
		size_t track = output ? 0 : size_t(std::max(0, isoSettings_.audio));
		if (!output && isoSettings_.audio == IsoSettings::kInputAudio) {
			iso->inputAudio = std::make_unique<IsoAudio>(t.content);
			audio = iso->inputAudio->audio();
		}
		iso->video = obs_video_encoder_create(videoId, ("goyo_iso_video_" + tag).c_str(), nullptr, nullptr);
		iso->audio = obs_audio_encoder_create(audioId, ("goyo_iso_audio_" + tag).c_str(), nullptr,
						     track, nullptr);
		iso->output = obs_output_create(type, ("goyo_iso_" + tag).c_str(), nullptr, nullptr);
		if (!video || !audio || !iso->video || !iso->audio || !iso->output) {
			fail("Unable to prepare the recording");
			iso->destroy();
			isos_.push_back(std::move(iso));
			continue;
		}
		applyRecordVideoSettings(iso->video, recordSettings_, streamSettings_.videoBitrate);
		obs_encoder_set_video(iso->video, video);
		applyAudioSettings(iso->audio, recordSettings_.audioBitrate);
		obs_encoder_set_audio(iso->audio, audio);
		OBSDataAutoRelease s = recordOutputSettings(iso->path, folder, prefix + isoName, isoSettings_.format, isoSettings_.splitMinutes > 0);
		obs_output_update(iso->output, s);
		obs_output_set_video_encoder(iso->output, iso->video);
		obs_output_set_audio_encoder(iso->output, iso->audio, 0);
		iso->connect();
		iso->wavAudio = audio;
		iso->wavMix = track;
		iso->wavPath = base + ".wav";
		isos_.push_back(std::move(iso));
	}

	// 2) 한꺼번에 시작 (파일들의 시작 시각을 맞춘다)
	bool any = false;
	for (auto &iso : isos_) {
		if (!iso->output)
			continue;
		iso->state = State::Starting;
		if (obs_output_start(iso->output)) {
			any = true;
			blog(LOG_INFO, "[iso] 시작: %d '%s' → %s", iso->number, iso->name.c_str(), iso->path.c_str());
			if (std::string why; isoSettings_.wav && !(iso->wav = WavWriter::start(iso->wavAudio, iso->wavMix, iso->wavPath, why)))
				errors += (errors.empty() ? "" : "\n") + iso->label() + ": " + why;
			continue;
		}
		const char *last = obs_output_get_last_error(iso->output);
		const std::string why = "Unable to start" + (last && *last ? " — " + std::string(last) : std::string());
		iso->state = State::Error;
		iso->error = why;
		errors += (errors.empty() ? "" : "\n") + iso->label() + ": " + why;
		iso->destroy();
	}
	if (!errors.empty())
		blog(LOG_WARNING, "[iso] %s", errors.c_str());
	isoError_ = errors;
	error = errors;
	notify();
	return any;
}

void Outputs::stopIso()
{
	for (auto &iso : isos_) {
		if (!iso->output)
			continue;
		if (iso->state == State::Stopping)
			obs_output_force_stop(iso->output);
		else if (iso->state == State::Live || iso->state == State::Starting)
			obs_output_stop(iso->output);
	}
}

void Outputs::stopIsoFor(obs_source_t *source)
{
	for (auto &iso : isos_) {
		if (!source || iso->source.Get() != source || !iso->view)
			continue;
		// 입력이 곧 사라지므로 기다리지 않고 바로 멈추고 정리 (하이브리드 MP4/MKV는 강제 정지에도 파일 끝을 정리)
		blog(LOG_INFO, "[iso] 입력 삭제로 멈춤: %d '%s'", iso->number, iso->name.c_str());
		iso->destroy();
		if (iso->state != State::Error)
			iso->state = State::Idle;
	}
	notify();
}

void Outputs::onIsoState(Iso *iso, State state, const std::string &error)
{
	iso->state = state;
	if (state == State::Error) {
		iso->error = error;
		isoError_ += (isoError_.empty() ? "" : "\n") + iso->label() + ": " + error;
	}
	if (state == State::Live && isoStartedNs_ == 0)
		isoStartedNs_ = int64_t(os_gettime_ns());
	blog(state == State::Error ? LOG_WARNING : LOG_INFO, "[iso] %d '%s' %s %s", iso->number, iso->name.c_str(),
	     state == State::Live ? "녹화 중" : stateText(state), error.c_str());
	if (state == State::Idle || state == State::Error)
		reapIsos();
	notify();
}

void Outputs::reapIsos()
{
	// 끝난 것만 해제 (상태·경로는 남겨 둔다: 화면에 결과를 보여 줌)
	for (auto &iso : isos_)
		if ((iso->state == State::Idle || iso->state == State::Error) && iso->output)
			iso->destroy();
}

Outputs::State Outputs::isoState() const
{
	bool starting = false, stopping = false, live = false, failed = false;
	for (const auto &iso : isos_) {
		switch (iso->state) {
		case State::Live:
		case State::Reconnecting:
			live = true;
			break;
		case State::Starting:
			starting = true;
			break;
		case State::Stopping:
			stopping = true;
			break;
		case State::Error:
			failed = true;
			break;
		case State::Idle:
			break;
		}
	}
	if (stopping)
		return State::Stopping;
	if (live)
		return State::Live;
	if (starting)
		return State::Starting;
	return failed ? State::Error : State::Idle;
}

bool Outputs::isIsoRecording() const
{
	const State s = isoState();
	return s == State::Live || s == State::Starting;
}

std::vector<Outputs::IsoStatus> Outputs::isoStatus() const
{
	std::vector<IsoStatus> out;
	for (const auto &iso : isos_)
		out.push_back({iso->number, iso->name, iso->path, iso->state, iso->error, iso->dropped});
	return out;
}

void Outputs::shutdown()
{
	for (auto &live : lives_)
		live->wanted = false; // 종료 중에는 다시 붙이지 않는다
	for (auto &live : lives_)
		if (live->output && obs_output_active(live->output))
			obs_output_force_stop(live->output);
	// OBS 프론트엔드도 종료할 때 출력 해제(obs_output_destroy → 강제 정지)로 끝낸다.
	// 하이브리드 MP4/MKV는 강제 정지해도 파일 끝을 정리한다
	if (recorder_ && recorder_->output && obs_output_active(recorder_->output))
		obs_output_force_stop(recorder_->output);
	if (cleanRec_ && cleanRec_->output && obs_output_active(cleanRec_->output))
		obs_output_force_stop(cleanRec_->output);
	for (auto &iso : isos_)
		if (iso->output && obs_output_active(iso->output))
			obs_output_force_stop(iso->output);
	stopClipBuffer();
}

// ---------------------------------------------------------------- 쇼츠 클립 (D-117)

// 세로 화면 → 자기 뷰 → 인코더 → replay_buffer(메모리). 저장은 proc "save", 끝나면 "saved" 신호(먹싱 스레드)
struct Outputs::Clipper {
	obs_view_t *view = nullptr;
	OBSEncoderAutoRelease video;
	OBSEncoderAutoRelease audio;
	OBSOutputAutoRelease output;
	OBSSignal sigSaved;
	int seconds = 0;
	int64_t startedNs = 0;
	mutable std::mutex m; // 아래는 먹싱 스레드에서도 쓴다
	bool saving = false;
	int saved = 0;
	std::string lastPath;
	std::string error;

	static void onSaved(void *param, calldata_t *)
	{
		auto *self = static_cast<Clipper *>(param);
		calldata_t cd = {};
		std::string path;
		if (proc_handler_call(obs_output_get_proc_handler(self->output), "get_last_replay", &cd)) {
			const char *p = calldata_string(&cd, "path");
			path = p ? p : "";
		}
		calldata_free(&cd);
		std::lock_guard<std::mutex> lock(self->m);
		self->saving = false;
		self->lastPath = path;
		++self->saved;
		blog(LOG_INFO, "[clip] 저장: %s", path.c_str());
	}
	~Clipper()
	{
		sigSaved.Disconnect();
		if (output && obs_output_active(output))
			obs_output_force_stop(output);
		output = nullptr; // 출력 → 인코더 → 뷰 순서
		video = nullptr;
		audio = nullptr;
		if (view) {
			obs_view_remove(view);
			obs_view_set_source(view, 0, nullptr);
			obs_view_destroy(view);
		}
	}
};

std::string Outputs::clipFolder() const
{
	return recordFolder() + kSep + "Shorts Clips";
}

bool Outputs::startClipBuffer(int seconds, std::string &error)
{
	if (clip_ && clip_->output && obs_output_active(clip_->output))
		return true;
	clip_.reset();
	obs_source_t *vsrc = verticalSource ? verticalSource() : nullptr;
	if (!vsrc) {
		error = "The vertical canvas is not available";
		return false;
	}
	const char *vid = pickVideoEncoder("h264");
	const char *aid = pickAudioEncoder();
	if (!vid || !aid) {
		error = "No H.264 / AAC encoder available";
		return false;
	}
	const std::string folder = clipFolder();
	if (os_mkdirs(folder.c_str()) == MKDIR_ERROR) {
		error = "Unable to create the folder: " + folder;
		return false;
	}
	auto c = std::make_unique<Clipper>();
	c->seconds = std::clamp(seconds, 5, 180);
	clipSeconds_ = c->seconds;
	obs_video_info ovi = {};
	obs_get_video_info(&ovi);
	ovi.base_width = obs_source_get_width(vsrc) & ~1u;
	ovi.base_height = obs_source_get_height(vsrc) & ~1u;
	ovi.output_width = ovi.base_width;
	ovi.output_height = ovi.base_height;
	c->view = obs_view_create();
	obs_view_set_source(c->view, 0, vsrc);
	video_t *video = obs_view_add2(c->view, &ovi);
	c->video = obs_video_encoder_create(vid, "goyo_clip_video", nullptr, nullptr);
	c->audio = obs_audio_encoder_create(aid, "goyo_clip_audio", nullptr, 0, nullptr);
	c->output = obs_output_create("replay_buffer", "goyo_clip_buffer", nullptr, nullptr);
	if (!video || !c->video || !c->audio || !c->output) {
		error = "Unable to prepare the clip buffer";
		return false;
	}
	// 쇼츠 원본은 넉넉한 화질: 8 Mbps, 키프레임 1초 (잘린 첫 부분이 짧게)
	StreamSettings q;
	q.videoBitrate = 8000;
	q.keyframeSec = 1;
	q.profile = "high";
	q.cbr = true;
	applyStreamVideoSettings(c->video, q, true);
	obs_encoder_set_video(c->video, video);
	applyAudioSettings(c->audio, 160);
	obs_encoder_set_audio(c->audio, BusAudio::audio());
	OBSDataAutoRelease s = obs_data_create();
	obs_data_set_string(s, "directory", folder.c_str());
	obs_data_set_string(s, "format", "Shorts %CCYY-%MM-%DD %hh-%mm-%ss");
	obs_data_set_string(s, "extension", "mp4");
	obs_data_set_bool(s, "allow_spaces", true);
	obs_data_set_int(s, "max_time_sec", c->seconds);
	obs_data_set_int(s, "max_size_mb", std::max(100, c->seconds * 8200 / 8 / 1000 * 2));
	obs_output_update(c->output, s);
	obs_output_set_video_encoder(c->output, c->video);
	obs_output_set_audio_encoder(c->output, c->audio, 0);
	c->sigSaved.Connect(obs_output_get_signal_handler(c->output), "saved", &Clipper::onSaved, c.get());
	if (!obs_output_start(c->output)) {
		const char *last = obs_output_get_last_error(c->output);
		error = "Unable to start the clip buffer" + (last && *last ? " — " + std::string(last) : std::string());
		return false;
	}
	c->startedNs = int64_t(os_gettime_ns());
	blog(LOG_INFO, "[clip] 버퍼 시작: %d초, %s, %ux%u → %s", c->seconds, vid, ovi.base_width, ovi.base_height, folder.c_str());
	clip_ = std::move(c);
	notify();
	return true;
}

void Outputs::stopClipBuffer()
{
	if (!clip_)
		return;
	blog(LOG_INFO, "[clip] 버퍼 정지");
	clip_.reset();
	notify();
}

bool Outputs::saveClip(std::string &error)
{
	if (!clip_ || !clip_->output || !obs_output_active(clip_->output)) {
		error = "Turn on the clip buffer first";
		return false;
	}
	{
		std::lock_guard<std::mutex> lock(clip_->m);
		if (clip_->saving) {
			error = "Still saving the previous clip";
			return false;
		}
		clip_->saving = true;
	}
	calldata_t cd = {};
	proc_handler_call(obs_output_get_proc_handler(clip_->output), "save", &cd);
	calldata_free(&cd);
	blog(LOG_INFO, "[clip] 저장 요청");
	return true;
}

Outputs::ClipStatus Outputs::clipStatus() const
{
	ClipStatus st;
	if (!clip_)
		return st;
	st.active = clip_->output && obs_output_active(clip_->output);
	st.seconds = clip_->seconds;
	st.startedNs = clip_->startedNs;
	std::lock_guard<std::mutex> lock(clip_->m);
	st.saving = clip_->saving;
	st.saved = clip_->saved;
	st.lastPath = clip_->lastPath;
	st.error = clip_->error;
	return st;
}

} // namespace goyo::core
