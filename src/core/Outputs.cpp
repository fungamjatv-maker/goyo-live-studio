// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/Outputs.h"

#include "core/SecretStore.h"

#include <util/platform.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <iterator>
#include <random>

namespace goyo::core {

namespace {

// OBS 프론트엔드 기본값 (OBSBasic.cpp: Reconnect=true, RetryDelay=2, MaxRetries=25)
constexpr int kRetryDelaySec = 2;
constexpr int kMaxRetries = 25;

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

void applyStreamVideoSettings(obs_encoder_t *enc, const Outputs::StreamSettings &q)
{
	const char *id = obs_encoder_get_id(enc);
	const bool apple = std::strncmp(id, "com.apple.videotoolbox", 22) == 0;
	OBSDataAutoRelease s = obs_data_create();
	// 고정 비트레이트가 아니면 평균 비트레이트 (VideoToolbox는 ABR, 그 밖은 VBR)
	obs_data_set_string(s, "rate_control", q.cbr ? "CBR" : (apple ? "ABR" : "VBR"));
	obs_data_set_int(s, "bitrate", q.videoBitrate);
	obs_data_set_int(s, "keyint_sec", q.keyframeSec);
	obs_data_set_string(s, "profile", q.codec == "h264" ? q.profile.c_str() : "main");
	if (std::strcmp(id, kX264) == 0)
		obs_data_set_string(s, "preset", "veryfast");
	obs_encoder_update(enc, s);

	// 인코딩 크기: 출력과 다르면 GPU에서 줄인다 (OBS 고급 출력의 "출력 크기 조정"과 같음)
	obs_video_info ovi = {};
	obs_get_video_info(&ovi);
	const bool scale = q.width > 0 && q.height > 0 &&
			   (uint32_t(q.width) != ovi.output_width || uint32_t(q.height) != ovi.output_height);
	obs_encoder_set_scaled_size(enc, scale ? uint32_t(q.width) : 0, scale ? uint32_t(q.height) : 0);
	obs_encoder_set_gpu_scale_type(enc, scale ? OBS_SCALE_BICUBIC : OBS_SCALE_DISABLE);
}

void applyRecordVideoSettings(obs_encoder_t *enc, int quality, int streamBitrate)
{
	const char *id = obs_encoder_get_id(enc);
	OBSDataAutoRelease s = obs_data_create();
	if (std::strcmp(id, kAppleH264) == 0) {
		// SimpleOutput::UpdateRecordingSettings_apple과 같음
		obs_data_set_string(s, "rate_control", "CRF");
		obs_data_set_string(s, "profile", "high");
		obs_data_set_int(s, "quality", quality);
	} else if (std::strcmp(id, kX264) == 0) {
		obs_data_set_string(s, "rate_control", "CRF");
		obs_data_set_int(s, "crf", 20);
		obs_data_set_string(s, "preset", "veryfast");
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
		return "주소가 잘못되었습니다";
	case OBS_OUTPUT_CONNECT_FAILED:
		return "서버에 연결할 수 없습니다";
	case OBS_OUTPUT_INVALID_STREAM:
		return "스트림 키나 주소를 서버가 받지 않았습니다";
	case OBS_OUTPUT_DISCONNECTED:
		return "연결이 끊겼고 재접속에 실패했습니다";
	case OBS_OUTPUT_UNSUPPORTED:
		return "이 서버가 지원하지 않는 형식입니다";
	case OBS_OUTPUT_NO_SPACE:
		return "디스크 공간이 부족합니다";
	case OBS_OUTPUT_ENCODE_ERROR:
		return "인코딩 오류";
	default:
		return "출력 오류 (" + std::to_string(code) + ")";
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
		self->postState(State::Error, error);
	}
};

struct Outputs::Recorder {
	Outputs *owner = nullptr;
	OBSOutputAutoRelease output;
	std::string type;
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

// 개별 녹화 하나 (D-048). 해제 순서는 OBS 프론트엔드 DestroyVirtualCamView와 같다:
// 출력 → 인코더 → obs_view_remove → 소스 비우기 → obs_view_destroy (영상 믹스는 그래픽 스레드가 나중에 해제)
struct Outputs::Iso {
	Outputs *owner = nullptr;
	uint64_t id = 0;
	int number = 0;
	std::string name;
	std::string path;
	OBSSourceAutoRelease source; // 시작할 때 잡은 참조 1개
	obs_view_t *view = nullptr;
	OBSEncoderAutoRelease video;
	OBSEncoderAutoRelease audio;
	OBSOutputAutoRelease output;
	OBSSignal sigStart, sigStop, sigStopping;
	State state = State::Idle;
	std::string error;

	~Iso() { destroy(); }

	void destroy()
	{
		sigStart.Disconnect();
		sigStop.Disconnect();
		sigStopping.Disconnect();
		if (output && obs_output_active(output))
			obs_output_force_stop(output);
		output = nullptr;
		video = nullptr;
		audio = nullptr;
		if (view) {
			obs_view_remove(view);
			obs_view_set_source(view, 0, nullptr);
			obs_view_destroy(view);
			view = nullptr;
		}
		source = nullptr;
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
	if (preset == "youtube")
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

const std::vector<Outputs::QualityPreset> &Outputs::qualityPresets()
{
	static const std::vector<QualityPreset> list = {
		{"1080p9", "1080p · 9 Mbps (고화질 · 60fps 권장)", 1920, 1080, 9000},
		{"1080p6", "1080p · 6 Mbps", 1920, 1080, 6000},
		{"720p45", "720p · 4.5 Mbps", 1280, 720, 4500},
		{"720p3", "720p · 3 Mbps", 1280, 720, 3000},
		{"480p15", "480p · 1.5 Mbps (느린 인터넷)", 852, 480, 1500},
	};
	return list;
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
	std::string size;
	if (s.height > 0) {
		size = std::to_string(s.height) + "p";
	} else {
		obs_video_info ovi = {};
		size = obs_get_video_info(&ovi) ? std::to_string(ovi.output_height) + "p" : "출력 크기";
	}
	char mbps[16];
	std::snprintf(mbps, sizeof(mbps), "%g", s.videoBitrate / 1000.0);
	return size + " · " + mbps + " Mbps · " + (s.codec == "hevc" ? "HEVC" : s.codec == "av1" ? "AV1" : "H.264");
}

const char *Outputs::stateText(State state)
{
	switch (state) {
	case State::Idle:
		return "준비됨";
	case State::Starting:
		return "연결 중";
	case State::Live:
		return "송출 중";
	case State::Reconnecting:
		return "재접속 중";
	case State::Stopping:
		return "멈추는 중";
	case State::Error:
		return "오류";
	}
	return "";
}

Outputs::Outputs(MainThreadPoster post) : post_(std::move(post)), alive_(std::make_shared<bool>(true)) {}

Outputs::~Outputs()
{
	shutdown();
	alive_.reset();
	// 시그널을 끊고 출력을 해제한 뒤 인코더를 해제한다 (출력이 인코더 참조를 가짐)
	lives_.clear();
	recorder_.reset();
	isos_.clear(); // 출력 → 인코더 → 뷰 순서로 해제 (Iso::destroy)
}

void Outputs::notify()
{
	if (onChanged)
		onChanged();
}

std::string Outputs::videoEncoderName() const
{
	obs_encoder_t *enc = streamVideo_ ? streamVideo_.Get() : recordVideo_.Get();
	const char *id = enc ? obs_encoder_get_id(enc) : pickVideoEncoder();
	if (!id)
		return "없음";
	const char *name = obs_encoder_get_display_name(id);
	return name ? name : id;
}

std::string Outputs::videoSummary()
{
	obs_video_info ovi = {};
	if (!obs_get_video_info(&ovi) || !ovi.fps_den)
		return {};
	const double fps = double(ovi.fps_num) / ovi.fps_den;
	char text[32];
	if (fps == double(int(fps)))
		std::snprintf(text, sizeof(text), "%up%d", ovi.output_height, int(fps));
	else
		std::snprintf(text, sizeof(text), "%up%.2f", ovi.output_height, fps);
	return text;
}

// ---------------------------------------------------------------- 채널

const Outputs::Channel *Outputs::channel(const std::string &id) const
{
	auto it = std::find_if(channels_.begin(), channels_.end(), [&](const Channel &c) { return c.id == id; });
	return it == channels_.end() ? nullptr : &*it;
}

Outputs::Live *Outputs::liveOf(const std::string &id) const
{
	auto it = std::find_if(lives_.begin(), lives_.end(), [&](const std::unique_ptr<Live> &l) { return l->id == id; });
	return it == lives_.end() ? nullptr : it->get();
}

Outputs::ChannelStatus Outputs::status(const std::string &id) const
{
	Live *live = liveOf(id);
	return live ? live->status : ChannelStatus{};
}

std::string Outputs::addChannel(const Channel &channel)
{
	if (channels_.size() >= size_t(kMaxChannels))
		return {};
	Channel c = channel;
	if (c.id.empty() || this->channel(c.id))
		c.id = newId();
	channels_.push_back(c);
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
	*it = channel;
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
		if (copy.id.empty() || channel(copy.id))
			copy.id = newId();
		channels_.push_back(copy);
		auto live = std::make_unique<Live>();
		live->owner = this;
		live->id = copy.id;
		lives_.push_back(std::move(live));
	}
	notify();
}

bool Outputs::hasStreamKey(const std::string &id) const
{
	return secret::exists(secretKey(id));
}

bool Outputs::setStreamKey(const std::string &id, const std::string &key, std::string &error)
{
	if (key.empty())
		return secret::remove(secretKey(id), error);
	return secret::store(secretKey(id), key, error);
}

void Outputs::setChannelState(const std::string &id, State state, const std::string &error, int retry)
{
	Live *live = liveOf(id);
	if (!live)
		return;
	ChannelStatus &st = live->status;
	if (state == State::Live && st.state != State::Reconnecting)
		st.startedNs = int64_t(os_gettime_ns());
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
	notify();
}

// ---------------------------------------------------------------- 송출

bool Outputs::ensureStreamEncoders(std::string &error)
{
	// 코덱을 바꿨으면 (송출 중이 아닐 때) 인코더를 새로 만든다
	if (streamVideo_ && !obs_encoder_active(streamVideo_)) {
		const char *codec = obs_encoder_get_codec(streamVideo_);
		if (!codec || streamSettings_.codec != codec)
			streamVideo_ = nullptr;
	}
	if (!streamVideo_) {
		const char *id = pickVideoEncoder(streamSettings_.codec);
		if (!id) {
			error = "이 컴퓨터에서 쓸 수 있는 " + codecLabel(streamSettings_.codec) + " 인코더가 없습니다";
			return false;
		}
		streamVideo_ = obs_video_encoder_create(id, "goyo_stream_video", nullptr, nullptr);
		if (!streamVideo_) {
			error = "영상 인코더를 만들 수 없습니다: " + std::string(id);
			return false;
		}
		obs_encoder_set_video(streamVideo_, obs_get_video());
		blog(LOG_INFO, "[stream] 영상 인코더: %s", id);
	}
	if (!streamAudio_) {
		const char *id = pickAudioEncoder();
		if (!id) {
			error = "사용할 수 있는 AAC 인코더가 없습니다";
			return false;
		}
		// 믹서 0 = MASTER 버스 (트랙 1)
		streamAudio_ = obs_audio_encoder_create(id, "goyo_stream_audio", nullptr, 0, nullptr);
		if (!streamAudio_) {
			error = "오디오 인코더를 만들 수 없습니다: " + std::string(id);
			return false;
		}
		obs_encoder_set_audio(streamAudio_, obs_get_audio());
	}
	// 송출 중인 다른 채널이 있으면 인코더가 이미 동작 중이므로 설정을 바꾸지 않는다
	if (!obs_encoder_active(streamVideo_))
		applyStreamVideoSettings(streamVideo_, streamSettings_);
	if (!obs_encoder_active(streamAudio_))
		applyAudioSettings(streamAudio_, streamSettings_.audioBitrate);
	return true;
}

bool Outputs::startChannel(const std::string &id, std::string &error)
{
	const Channel *c = channel(id);
	Live *live = liveOf(id);
	if (!c || !live) {
		error = "채널이 없습니다";
		return false;
	}
	const State st = live->status.state;
	if (st != State::Idle && st != State::Error)
		return true; // 이미 송출 중

	std::string key, keyError;
	// SRT·RIST는 주소에 모든 정보가 들어 있어 키가 없어도 된다
	const bool keyless = c->server.rfind("srt://", 0) == 0 || c->server.rfind("rist://", 0) == 0;
	if (!(keyless && !secret::exists(secretKey(id))) && !secret::load(secretKey(id), key, keyError)) {
		error = c->name + ": " + (keyError.empty() ? "스트림 키가 없습니다 (채널 설정에서 입력)" : keyError);
		setChannelState(id, State::Error, error);
		return false;
	}
	if (c->server.empty()) {
		error = c->name + ": 서버 주소가 없습니다";
		setChannelState(id, State::Error, error);
		return false;
	}
	if (!ensureStreamEncoders(error)) {
		setChannelState(id, State::Error, error);
		return false;
	}

	// 서비스: 사용자 지정 서버(rtmp_custom). 키는 메모리에만 두고 파일에는 쓰지 않는다
	OBSDataAutoRelease serviceSettings = obs_data_create();
	obs_data_set_string(serviceSettings, "server", c->server.c_str());
	obs_data_set_string(serviceSettings, "key", key.c_str());
	if (!live->service)
		live->service = obs_service_create_private("rtmp_custom", c->name.c_str(), serviceSettings);
	else
		obs_service_update(live->service, serviceSettings);
	if (!live->service) {
		error = c->name + ": 서비스를 만들 수 없습니다";
		setChannelState(id, State::Error, error);
		return false;
	}

	const char *type = outputTypeFor(live->service);
	if (!type) {
		error = c->name + ": 지원하지 않는 주소 형식입니다 (rtmp://, rtmps://, srt://)";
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
			error = c->name + ": 출력을 만들 수 없습니다 (" + type + ")";
			setChannelState(id, State::Error, error);
			return false;
		}
		live->outputType = type;
		live->connect();
	}

	obs_output_set_video_encoder(live->output, streamVideo_);
	obs_output_set_audio_encoder(live->output, streamAudio_, 0);
	obs_output_set_service(live->output, live->service);
	obs_output_set_delay(live->output, 0, 0);
	obs_output_set_reconnect_settings(live->output, kMaxRetries, kRetryDelaySec);

	setChannelState(id, State::Starting);
	if (!obs_output_start(live->output)) {
		const char *last = obs_output_get_last_error(live->output);
		error = c->name + ": 송출을 시작할 수 없습니다" + (last && *last ? " — " + std::string(last) : "");
		setChannelState(id, State::Error, error);
		return false;
	}
	blog(LOG_INFO, "[stream] 시작: %s (%s, %s)", c->name.c_str(), type, c->server.c_str());
	return true;
}

void Outputs::stopChannel(const std::string &id)
{
	Live *live = liveOf(id);
	if (!live || !live->output)
		return;
	const State st = live->status.state;
	if (st == State::Idle || st == State::Error)
		return;
	// OBS 프론트엔드: 이미 멈추는 중이거나 재접속 중이면 바로(force) 멈춘다
	if (st == State::Stopping || st == State::Reconnecting || st == State::Starting)
		obs_output_force_stop(live->output);
	else
		obs_output_stop(live->output);
}

bool Outputs::startStreaming(std::string &error)
{
	bool any = false;
	bool attempted = false;
	std::string errors;
	for (const Channel &c : std::vector<Channel>(channels_)) {
		if (!c.enabled)
			continue;
		attempted = true;
		std::string e;
		if (startChannel(c.id, e))
			any = true;
		else if (!e.empty())
			errors += (errors.empty() ? "" : "\n") + e;
	}
	if (!attempted)
		errors = "사용으로 켜진 송출 채널이 없습니다";
	error = errors;
	return any;
}

void Outputs::stopStreaming()
{
	for (const Channel &c : channels_)
		stopChannel(c.id);
}

bool Outputs::isStreaming() const
{
	return std::any_of(lives_.begin(), lives_.end(), [](const std::unique_ptr<Live> &l) {
		return l->status.state != State::Idle && l->status.state != State::Error;
	});
}

bool Outputs::setStreamSettings(const StreamSettings &settings)
{
	if (isStreaming())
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
		error = "송출 중에는 프로필을 바꿀 수 없습니다";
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
	profiles_ = profiles.empty() ? std::vector<Profile>{Profile{"기본", {}, {}}} : profiles;
	activeProfile_ = std::clamp(active, 0, int(profiles_.size()) - 1);
	streamSettings_ = profiles_[size_t(activeProfile_)].settings;
	setChannels(profiles_[size_t(activeProfile_)].channels);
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

bool Outputs::setRecordSettings(const RecordSettings &settings)
{
	// 개별 녹화도 같은 설정을 쓰므로 함께 막는다
	if (isRecording() || recordState_ == State::Stopping || isIsoRecording() || isoState() == State::Stopping)
		return false;
	recordSettings_ = settings;
	if (recordSettings_.format != "mkv")
		recordSettings_.format = "mp4";
	notify();
	return true;
}

bool Outputs::ensureRecordEncoders(std::string &error)
{
	if (!recordVideo_) {
		const char *id = pickVideoEncoder();
		if (!id) {
			error = "사용할 수 있는 영상 인코더가 없습니다";
			return false;
		}
		recordVideo_ = obs_video_encoder_create(id, "goyo_record_video", nullptr, nullptr);
		if (!recordVideo_) {
			error = "녹화 영상 인코더를 만들 수 없습니다: " + std::string(id);
			return false;
		}
		obs_encoder_set_video(recordVideo_, obs_get_video());
		blog(LOG_INFO, "[record] 영상 인코더: %s", id);
	}
	if (!recordAudio_) {
		const char *id = pickAudioEncoder();
		if (!id) {
			error = "사용할 수 있는 AAC 인코더가 없습니다";
			return false;
		}
		recordAudio_ = obs_audio_encoder_create(id, "goyo_record_audio", nullptr, 0, nullptr);
		if (!recordAudio_) {
			error = "녹화 오디오 인코더를 만들 수 없습니다: " + std::string(id);
			return false;
		}
		obs_encoder_set_audio(recordAudio_, obs_get_audio());
	}
	applyRecordVideoSettings(recordVideo_, recordSettings_.quality, streamSettings_.videoBitrate);
	applyAudioSettings(recordAudio_, 192);
	return true;
}

bool Outputs::startRecording(std::string &error)
{
	if (recordState_ != State::Idle && recordState_ != State::Error)
		return true;
	if (!ensureRecordEncoders(error))
		return false;

	const std::string folder = recordFolder();
	if (os_mkdirs(folder.c_str()) == MKDIR_ERROR) {
		error = "녹화 폴더를 만들 수 없습니다: " + folder;
		return false;
	}
	char stamp[32];
	const std::time_t now = std::time(nullptr);
	std::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H-%M-%S", std::localtime(&now));
#ifdef _WIN32
	const char sep = '\\';
#else
	const char sep = '/';
#endif
	const bool mkv = recordSettings_.format == "mkv";
	recordPath_ = folder + sep + "GOYO " + stamp + (mkv ? ".mkv" : ".mp4");

	// SimpleOutput: 하이브리드 MP4 = mp4_output, 나머지 = ffmpeg_muxer
	const char *type = mkv ? "ffmpeg_muxer" : "mp4_output";
	if (!recorder_ || recorder_->type != type) {
		recorder_ = std::make_unique<Recorder>();
		recorder_->owner = this;
		recorder_->type = type;
		recorder_->output = obs_output_create(type, "goyo_record", nullptr, nullptr);
		if (!recorder_->output) {
			recorder_.reset();
			error = std::string("녹화 출력을 만들 수 없습니다: ") + type;
			return false;
		}
		recorder_->connect();
	}
	OBSDataAutoRelease s = obs_data_create();
	obs_data_set_string(s, "path", recordPath_.c_str());
	obs_output_update(recorder_->output, s);
	obs_output_set_video_encoder(recorder_->output, recordVideo_);
	obs_output_set_audio_encoder(recorder_->output, recordAudio_, 0);

	recordState_ = State::Starting;
	recordError_.clear();
	notify();
	if (!obs_output_start(recorder_->output)) {
		const char *last = obs_output_get_last_error(recorder_->output);
		error = "녹화를 시작할 수 없습니다" + (last && *last ? " — " + std::string(last) : std::string());
		recordState_ = State::Error;
		recordError_ = error;
		notify();
		return false;
	}
	blog(LOG_INFO, "[record] 시작: %s", recordPath_.c_str());
	return true;
}

void Outputs::stopRecording()
{
	if (!recorder_ || !recorder_->output)
		return;
	if (recordState_ == State::Stopping)
		obs_output_force_stop(recorder_->output);
	else if (recordState_ == State::Live || recordState_ == State::Starting)
		obs_output_stop(recorder_->output);
}

// ---------------------------------------------------------------- 개별 녹화 (ISO, D-048)

namespace {

// 파일 이름에 쓸 수 없는 글자를 바꾼다
std::string safeFileName(const std::string &name)
{
	std::string out;
	for (char c : name)
		out += std::strchr("/\\:*?\"<>|", c) ? '_' : c;
	return out.empty() ? std::string("입력") : out;
}

} // namespace

bool Outputs::startIso(const std::vector<IsoTarget> &targets, std::string &error)
{
	if (isIsoRecording())
		return true;
	if (isoState() == State::Stopping) {
		error = "개별 녹화를 멈추는 중입니다";
		return false;
	}
	isos_.clear();
	isoError_.clear();
	isoStartedNs_ = 0;
	if (targets.empty()) {
		error = "개별 녹화할 입력이 없습니다. 개별 녹화 ⚙에서 입력을 고르세요";
		return false;
	}
	const char *videoId = pickVideoEncoder();
	const char *audioId = pickAudioEncoder();
	if (!videoId || !audioId) {
		error = "사용할 수 있는 인코더가 없습니다";
		return false;
	}
	const std::string folder = recordFolder();
	if (os_mkdirs(folder.c_str()) == MKDIR_ERROR) {
		error = "녹화 폴더를 만들 수 없습니다: " + folder;
		return false;
	}
	obs_video_info ovi = {};
	if (!obs_get_video_info(&ovi)) {
		error = "영상 설정을 읽을 수 없습니다";
		return false;
	}
	char stamp[32];
	const std::time_t now = std::time(nullptr);
	std::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H-%M-%S", std::localtime(&now));
#ifdef _WIN32
	const char sep = '\\';
#else
	const char sep = '/';
#endif
	const bool mkv = recordSettings_.format == "mkv";
	const char *type = mkv ? "ffmpeg_muxer" : "mp4_output";
	static uint64_t nextId = 1;

	// 1) 모두 만든다 (뷰 → 인코더 → 출력)
	std::string errors;
	for (const IsoTarget &t : targets) {
		auto iso = std::make_unique<Iso>();
		iso->owner = this;
		iso->id = nextId++;
		iso->number = t.number;
		iso->name = t.name;
		iso->path = folder + sep + "GOYO " + stamp + " ISO " + std::to_string(t.number) + " " +
			    safeFileName(t.name) + (mkv ? ".mkv" : ".mp4");
		const std::string tag = std::to_string(iso->id);
		auto fail = [&](const std::string &why) {
			iso->state = State::Error;
			iso->error = why;
			errors += (errors.empty() ? "" : "\n") + std::to_string(t.number) + " " + t.name + ": " + why;
		};
		iso->source = obs_source_get_ref(t.source);
		if (!iso->source) {
			fail("입력이 없습니다");
			isos_.push_back(std::move(iso));
			continue;
		}
		iso->view = obs_view_create();
		obs_view_set_source(iso->view, 0, iso->source);
		video_t *video = obs_view_add2(iso->view, &ovi);
		iso->video = obs_video_encoder_create(videoId, ("goyo_iso_video_" + tag).c_str(), nullptr, nullptr);
		iso->audio = obs_audio_encoder_create(audioId, ("goyo_iso_audio_" + tag).c_str(), nullptr, 0, nullptr);
		iso->output = obs_output_create(type, ("goyo_iso_" + tag).c_str(), nullptr, nullptr);
		if (!video || !iso->video || !iso->audio || !iso->output) {
			fail("녹화를 준비할 수 없습니다");
			iso->destroy();
			isos_.push_back(std::move(iso));
			continue;
		}
		applyRecordVideoSettings(iso->video, recordSettings_.quality, streamSettings_.videoBitrate);
		obs_encoder_set_video(iso->video, video);
		applyAudioSettings(iso->audio, 192);
		obs_encoder_set_audio(iso->audio, obs_get_audio()); // 트랙 1 = MASTER
		OBSDataAutoRelease s = obs_data_create();
		obs_data_set_string(s, "path", iso->path.c_str());
		obs_output_update(iso->output, s);
		obs_output_set_video_encoder(iso->output, iso->video);
		obs_output_set_audio_encoder(iso->output, iso->audio, 0);
		iso->connect();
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
			continue;
		}
		const char *last = obs_output_get_last_error(iso->output);
		const std::string why = "시작할 수 없습니다" + (last && *last ? " — " + std::string(last) : std::string());
		iso->state = State::Error;
		iso->error = why;
		errors += (errors.empty() ? "" : "\n") + std::to_string(iso->number) + " " + iso->name + ": " + why;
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
		isoError_ += (isoError_.empty() ? "" : "\n") + std::to_string(iso->number) + " " + iso->name + ": " + error;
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
		if ((iso->state == State::Idle || iso->state == State::Error) && iso->view)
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
		out.push_back({iso->number, iso->name, iso->path, iso->state, iso->error});
	return out;
}

void Outputs::shutdown()
{
	for (auto &live : lives_)
		if (live->output && obs_output_active(live->output))
			obs_output_force_stop(live->output);
	// OBS 프론트엔드도 종료할 때 출력 해제(obs_output_destroy → 강제 정지)로 끝낸다.
	// 하이브리드 MP4/MKV는 강제 정지해도 파일 끝을 정리한다
	if (recorder_ && recorder_->output && obs_output_active(recorder_->output))
		obs_output_force_stop(recorder_->output);
	for (auto &iso : isos_)
		if (iso->output && obs_output_active(iso->output))
			obs_output_force_stop(iso->output);
}

} // namespace goyo::core
