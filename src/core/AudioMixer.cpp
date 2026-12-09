// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/AudioMixer.h"

#include "core/Input.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <mutex>
#include <vector>

namespace goyo::core {

namespace {

constexpr const char *kAudioOnlyFilterId = "goyo_audio_only_filter";
constexpr const char *kAudioDelayFilterId = "goyo_audio_delay_filter";
constexpr const char *kBusSendId = "goyo_bus_send";

// 버스 보내기 소스: 스스로는 아무것도 만들지 않고, AudioMixer가 obs_source_output_audio로 넣어 주는 소리만 낸다
void registerBusSend()
{
	static bool registered = false;
	if (registered)
		return;
	registered = true;
	obs_source_info info = {};
	info.id = kBusSendId;
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_AUDIO | OBS_SOURCE_CAP_DISABLED;
	info.get_name = [](void *) -> const char * { return "GOYO 버스 보내기"; };
	info.create = [](obs_data_t *, obs_source_t *source) -> void * { return source; };
	info.destroy = [](void *) {};
	obs_register_source(&info);
}

// 영상을 그리지 않는 필터: 오디오 버스 장면의 영상 렌더링을 통째로 건너뛴다 (소리는 그대로)
void registerAudioOnlyFilter()
{
	static bool registered = false;
	if (registered)
		return;
	registered = true;

	obs_source_info info = {};
	info.id = kAudioOnlyFilterId;
	info.type = OBS_SOURCE_TYPE_FILTER;
	info.output_flags = OBS_SOURCE_VIDEO;
	info.get_name = [](void *) -> const char * { return "GOYO audio only"; };
	info.create = [](obs_data_t *, obs_source_t *source) -> void * { return source; };
	info.destroy = [](void *) {};
	info.video_render = [](void *, gs_effect_t *) {
		// 아무것도 그리지 않는다
	};
	obs_register_source(&info);
}

// ---- 오디오 지연 필터: 들어온 샘플을 delay_ms만큼 FIFO에 잡아 두었다가 같은 길이로 내보낸다 ----
// 오디오 스레드에서 filter_audio, 메인 스레드에서 update가 오므로 잠금으로 보호한다.
struct AudioDelay {
	std::mutex mutex;
	size_t delayFrames = 0;
	size_t channels = 2;
	std::vector<std::deque<float>> fifo;

	void configure(obs_data_t *settings)
	{
		audio_t *audio = obs_get_audio();
		const size_t rate = audio ? audio_output_get_sample_rate(audio) : 48000;
		channels = audio ? audio_output_get_channels(audio) : 2;
		const size_t frames = size_t(std::max<long long>(0, obs_data_get_int(settings, "delay_ms"))) * rate / 1000;
		std::lock_guard lock(mutex);
		fifo.resize(channels);
		for (auto &q : fifo) {
			// 늘리면 앞에 무음을 더하고, 줄이면 앞쪽을 버린다
			while (q.size() < frames)
				q.push_front(0.0f);
			while (q.size() > frames)
				q.pop_front();
		}
		delayFrames = frames;
	}

	obs_audio_data *filter(obs_audio_data *audio)
	{
		std::lock_guard lock(mutex);
		if (delayFrames == 0)
			return audio;
		for (size_t c = 0; c < channels && audio->data[c]; ++c) {
			// 제자리 처리: audio->data는 소스가 bmalloc으로 가진 버퍼라 포인터를 바꾸면 안 된다
			// (obs-source.c가 나중에 bfree/재할당함)
			auto *samples = reinterpret_cast<float *>(audio->data[c]);
			auto &q = fifo[c];
			for (uint32_t i = 0; i < audio->frames; ++i) {
				q.push_back(samples[i]);
				samples[i] = q.front();
				q.pop_front();
			}
		}
		return audio;
	}
};

void registerAudioDelayFilter()
{
	static bool registered = false;
	if (registered)
		return;
	registered = true;
	obs_source_info info = {};
	info.id = kAudioDelayFilterId;
	info.type = OBS_SOURCE_TYPE_FILTER;
	info.output_flags = OBS_SOURCE_AUDIO;
	info.get_name = [](void *) -> const char * { return "GOYO 싱크 보정 (오디오 지연)"; };
	info.create = [](obs_data_t *settings, obs_source_t *) -> void * {
		auto *self = new AudioDelay;
		self->configure(settings);
		return self;
	};
	info.destroy = [](void *data) { delete static_cast<AudioDelay *>(data); };
	info.update = [](void *data, obs_data_t *settings) { static_cast<AudioDelay *>(data)->configure(settings); };
	info.filter_audio = [](void *data, obs_audio_data *audio) { return static_cast<AudioDelay *>(data)->filter(audio); };
	obs_register_source(&info);
}

float toDb(float peak)
{
	return peak > 0.0f ? 20.0f * std::log10(peak) : AudioMixer::kSilenceDb;
}

} // namespace

const char *AudioMixer::busLabel(int bus)
{
	static constexpr const char *labels[kBusCount] = {"Master", "Bus A", "Bus B", "Bus C", "Bus D"};
	return bus >= 0 && bus < kBusCount ? labels[bus] : "";
}

AudioMixer::AudioMixer()
{
	busVolume_.fill(1.0f);
	registerAudioOnlyFilter();
	registerAudioDelayFilter();
	registerBusSend();
	scene_ = obs_scene_create_private("GOYO 오디오 버스");
	filter_ = obs_source_create_private(kAudioOnlyFilterId, "GOYO 오디오 전용", nullptr);
	obs_source_t *sceneSource = obs_scene_get_source(scene_);
	if (filter_)
		obs_source_filter_add(sceneSource, filter_);
	else
		blog(LOG_WARNING, "[audio] 영상 숨김 필터를 만들지 못함: 오디오 버스 장면이 화면에 보일 수 있음");
	obs_set_output_source(kChannel, sceneSource);

	for (size_t bus = 0; bus < busOutputs_.size(); ++bus)
		busOutputs_[bus] = std::make_unique<BusOutput>(bus);
	headphones_ = std::make_unique<BusOutput>(kHeadphoneMix);
}

AudioMixer::~AudioMixer()
{
	// 장치 출력을 먼저 멈춘다 (트랙 콜백 해제)
	for (auto &out : busOutputs_)
		out.reset();
	headphones_.reset();

	// 헤드폰 모니터링을 끄고 장면 항목을 뗀 뒤 출력 채널에서 내린다
	for (auto &[input, item] : items_) {
		obs_source_set_monitoring_enabled(input->content(), false);
		obs_sceneitem_remove(item);
	}
	items_.clear();
	while (!sends_.empty())
		removeSends(sends_.begin()->first);
	for (auto &[input, delay] : delays_)
		obs_source_filter_remove(input->content(), delay);
	delays_.clear();
	obs_set_output_source(kChannel, nullptr);
	if (filter_)
		obs_source_filter_remove(obs_scene_get_source(scene_), filter_);
}

void AudioMixer::addInput(Input *input)
{
	if (!input || items_.count(input) || !input->hasAudio())
		return;
	obs_sceneitem_t *item = obs_scene_add(scene_, input->content());
	if (!item)
		return;
	items_[input] = item;
	OBSDataAutoRelease delaySettings = obs_data_create();
	obs_data_set_int(delaySettings, "delay_ms", syncOffsetMs(input) + input->audioOptions().delayMs);
	OBSSourceAutoRelease delay = obs_source_create_private(kAudioDelayFilterId, "GOYO 싱크 보정", delaySettings);
	if (delay) {
		obs_source_filter_add(input->content(), delay);
		delays_[input] = std::move(delay);
		blog(LOG_INFO, "[audio] '%s' 소리 맞춤 %+d ms", obs_source_get_name(input->content()), syncOffsetMs(input));
	}
	addSends(input);
	apply(input);
}

void AudioMixer::forgetInput(Input *input)
{
	auto it = items_.find(input);
	if (it == items_.end())
		return;
	obs_source_set_monitoring_enabled(input->content(), false);
	obs_sceneitem_remove(it->second);
	items_.erase(it);
	removeSends(input);
	if (auto d = delays_.find(input); d != delays_.end()) {
		obs_source_filter_remove(input->content(), d->second);
		delays_.erase(d);
	}
	updateMonitoring();
}

void AudioMixer::apply(Input *input)
{
	auto it = items_.find(input);
	if (it == items_.end())
		return;
	// AFV 꺼짐 = 버스 장면에서 보이게(활성) 해서 항상 믹스. 켜짐 = 프로그램·오버레이 경로로만
	obs_sceneitem_set_visible(it->second, !input->isAfv());
	applyDelay(input);
	syncSends(input);
	updateMonitoring();
}

void AudioMixer::applyDelay(Input *input)
{
	auto d = delays_.find(input);
	if (d == delays_.end())
		return;
	// 싱크 보정(전체) + 이 입력의 지연 (오디오 설정 창 "지연", D-055)
	const int ms = syncOffsetMs(input) + input->audioOptions().delayMs;
	OBSDataAutoRelease cur = obs_source_get_settings(d->second);
	if (obs_data_get_int(cur, "delay_ms") == ms)
		return;
	OBSDataAutoRelease settings = obs_data_create();
	obs_data_set_int(settings, "delay_ms", ms);
	obs_source_update(d->second, settings);
}

// ---- 버스·헤드폰 보내기 (D-037) ----

struct AudioMixer::BusSend {
	Input *input = nullptr;
	obs_source_t *content = nullptr; // 입력 내용 소스 (입력이 소유)
	OBSSourceAutoRelease source;     // 보내기 소스 (소유)
	obs_sceneitem_t *item = nullptr;      // 오디오 버스 장면 항목 (AFV 꺼짐일 때 보임, 장면이 소유)
	obs_sceneitem_t *inputItem = nullptr; // 입력 장면 항목 (항상 보임: 프로그램·오버레이 전환과 함께 페이드, 장면이 소유)
	// 소리는 끊지 않고 늘 넘긴다. 들릴지는 보내기 소스의 음소거로 정한다 (syncSends):
	// 넘기기를 멈췄다 다시 시작하면 libobs가 늦게 온 소리로 보고 전체 오디오 버퍼(지연)를 늘리기 때문 (D-040)
	speaker_layout speakers = SPEAKERS_STEREO;
	uint32_t sampleRate = 48000;
};

void AudioMixer::addSends(Input *input)
{
	if (sends_.count(input))
		return;
	obs_audio_info oai = {};
	obs_get_audio_info(&oai);
	auto &pair = sends_[input];
	for (int i = 0; i < kSendCount; ++i) {
		auto send = std::make_unique<BusSend>();
		send->input = input;
		send->content = input->content();
		send->speakers = oai.speakers;
		send->sampleRate = oai.samples_per_sec;
		const size_t mix = size_t(i) + 1;
		const std::string name = input->name() + " → " + (mix == kHeadphoneMix ? "Headphones" : busLabel(int(mix)));
		send->source = obs_source_create_private(kBusSendId, name.c_str(), nullptr);
		if (!send->source) {
			blog(LOG_WARNING, "[audio] 버스 보내기 소스를 만들지 못함: %s", name.c_str());
			continue;
		}
		obs_source_set_audio_mixers(send->source, 1u << mix);
		obs_source_set_monitoring_enabled(send->source, false);
		// 입력 내용 소스와 똑같이 두 곳에 넣는다 (D-039):
		// - 입력 장면: 프로그램·오버레이 전환이 이 장면을 페이드하므로 버스도 MASTER와 같은 곡선으로 페이드된다
		// - 오디오 버스 장면: AFV 꺼짐일 때만 보여 항상 믹스. 둘 다에 있으면 libobs가 한 번만 섞는다 (중복 제거)
		send->inputItem = obs_scene_add(obs_scene_from_source(input->source()), send->source);
		send->item = obs_scene_add(scene_, send->source);
		obs_sceneitem_set_visible(send->item, !input->isAfv());
		obs_source_add_audio_capture_callback(send->content, &AudioMixer::sendAudio, send.get());
		pair[i] = std::move(send);
	}
	syncSends(input);
}

void AudioMixer::removeSends(Input *input)
{
	auto it = sends_.find(input);
	if (it == sends_.end())
		return;
	for (auto &send : it->second) {
		if (!send)
			continue;
		// 콜백을 먼저 뗀다 (libobs가 콜백 목록 잠금을 잡으므로, 돌아오면 더는 불리지 않음)
		obs_source_remove_audio_capture_callback(send->content, &AudioMixer::sendAudio, send.get());
		if (send->item)
			obs_sceneitem_remove(send->item);
		if (send->inputItem)
			obs_sceneitem_remove(send->inputItem);
	}
	sends_.erase(it);
}

void AudioMixer::syncSends(Input *input)
{
	auto it = sends_.find(input);
	if (it == sends_.end())
		return;
	for (int bus = 1; bus < kBusCount; ++bus) {
		BusSend *send = it->second[size_t(bus - 1)].get();
		if (!send)
			continue;
		obs_source_set_muted(send->source, (input->buses() & (1u << bus)) == 0 || input->isMuted());
		if (send->item)
			obs_sceneitem_set_visible(send->item, !input->isAfv());
		// 버스 믹서(입력별로 보내는 양, D-055). 버스 페이더는 BusAudio에서 (D-072)
		obs_source_set_volume(send->source, input->volume() * input->audioOptions().busGain[size_t(bus)]);
	}
	// 헤드폰 (D-040)
	if (BusSend *hp = it->second[kHeadphoneMix - 1].get()) {
		if (anySolo()) {
			// 솔로(AFL): 솔로 입력만, 페이더 뒤, 음소거여도 들림. 프로그램에 없어도 들리게 항상 믹스
			obs_source_set_muted(hp->source, !input->isSolo()); // 입력 음소거는 무시 (AFL)
			if (hp->item)
				obs_sceneitem_set_visible(hp->item, !input->isAfv() || input->isSolo());
			// PFL(오디오 설정 창에서 켬): 페이더 앞 소리. AFL: 페이더 뒤
			const float fader = input->audioOptions().soloPfl ? 1.0f : input->volume();
			obs_source_set_volume(hp->source, fader * input->audioOptions().headphones);
		} else {
			// MASTER와 같은 소리: MASTER 버튼, AFV를 따른다 (마스터 페이더·음소거·설정은 syncBuses)
			obs_source_set_muted(hp->source, (input->buses() & Input::BusMaster) == 0 || input->isMuted());
			if (hp->item)
				obs_sceneitem_set_visible(hp->item, !input->isAfv());
			// 입력별 헤드폰 볼륨 (오디오 설정 창 아래 다이얼)
			obs_source_set_volume(hp->source, input->volume() * input->audioOptions().busGain[0] *
								  input->audioOptions().headphones);
		}
	}
}

// 오디오(소스) 스레드: 입력의 소리(필터·싱크 보정 뒤, 볼륨 전)를 보내기 소스로 그대로 넘긴다
void AudioMixer::sendAudio(void *param, obs_source_t *, const struct audio_data *data, bool)
{
	auto *send = static_cast<BusSend *>(param);
	// 음소거·버튼은 보내기 소스의 음소거로, 믹스 여부(AFV·전환 페이드)는 장면 항목으로 libobs가 정한다
	if (!data)
		return;
	obs_source_audio out = {};
	for (size_t c = 0; c < MAX_AV_PLANES; ++c)
		out.data[c] = data->data[c];
	out.frames = data->frames;
	out.speakers = send->speakers;
	out.format = AUDIO_FORMAT_FLOAT_PLANAR;
	out.samples_per_sec = send->sampleRate;
	out.timestamp = data->timestamp;
	obs_source_output_audio(send->source, &out);
}

float AudioMixer::busVolume(int bus) const
{
	if (bus == 0)
		return master_;
	return bus > 0 && bus < kBusCount ? busVolume_[size_t(bus)] : 1.0f;
}

void AudioMixer::setBusVolume(int bus, float mul)
{
	if (bus == 0) {
		setMasterVolume(mul);
		return;
	}
	if (bus < 0 || bus >= kBusCount)
		return;
	busVolume_[size_t(bus)] = std::max(0.0f, mul);
	syncBuses();
}

void AudioMixer::setBusToMaster(int bus, bool on)
{
	if (bus < 1 || bus >= kBusCount)
		return;
	toMaster_[size_t(bus)] = on;
	syncBuses();
}

bool AudioMixer::anySolo() const
{
	return std::any_of(items_.begin(), items_.end(), [](const auto &kv) { return kv.first->isSolo(); });
}

void AudioMixer::updateMonitoring()
{
	// 솔로가 하나라도 바뀌면 모든 입력의 헤드폰 보내기가 달라진다
	for (auto &[input, pair] : sends_)
		syncSends(input);
	syncBuses();
}

void AudioMixer::syncBuses()
{
	const float master = masterMuted_ ? 0.0f : master_;
	buses_.setVolume(0, master);
	for (int bus = 1; bus < kBusCount; ++bus) {
		buses_.setVolume(bus, busVolume_[size_t(bus)]);
		buses_.setToMaster(bus, toMaster_[size_t(bus)]);
	}
	// 헤드폰: 솔로가 없으면 MASTER와 같은 소리 (설정·페이더·음소거), 솔로 중에는 솔로 입력의 소리 그대로
	const bool solo = anySolo();
	buses_.setHeadphonesSolo(solo);
	buses_.setVolume(int(kHeadphoneMix), solo ? 1.0f : master);
	buses_.setOptions(int(kHeadphoneMix), solo ? AudioOptions() : busOptions_[0]);
	// 입력별 헤드폰 볼륨을 줄이지 않았으면 MASTER 결과를 그대로 쓴다 (플러그인까지 똑같이 들린다, D-073)
	buses_.setHeadphonesFollowMaster(!solo && std::all_of(items_.begin(), items_.end(), [](const auto &kv) {
		return kv.first->audioOptions().headphones == 1.0f;
	}));
}

void AudioMixer::setBusOptions(int bus, const AudioOptions &options)
{
	if (bus < 0 || bus >= kBusCount)
		return;
	busOptions_[size_t(bus)] = input_audio::limited(options);
	buses_.setOptions(bus, busOptions_[size_t(bus)]);
	syncBuses();
}

void AudioMixer::setMasterVolume(float mul)
{
	master_ = std::max(0.0f, mul);
	syncBuses();
}

void AudioMixer::setMasterMuted(bool muted)
{
	masterMuted_ = muted;
	setMasterVolume(master_);
}

// 싱크 테스트 입력으로 25 ~ 60 fps에서 잰 값: 영상은 약 2프레임(바로 보여 주는 입력은 1프레임), 소리는 오디오 한 묶음만큼 늦게 나온다.
// 입력의 프레임 속도가 달라도 마스터 프레임 속도를 따른다 (D-093)
int AudioMixer::autoSyncOffsetMs(bool live)
{
	obs_video_info ovi = {};
	obs_audio_info oai = {};
	const bool video = obs_get_video_info(&ovi) && ovi.fps_num;
	const bool audio = obs_get_audio_info(&oai) && oai.samples_per_sec;
	const double frame = video ? 1000.0 * ovi.fps_den / ovi.fps_num : 1000.0 / 30.0;
	const double block = 1000.0 * AUDIO_OUTPUT_FRAMES / (audio ? oai.samples_per_sec : 48000);
	return std::clamp(int(std::lround((live ? 1.0 : 2.0) * frame - block)), 0, 1000);
}

int AudioMixer::syncOffsetMs(const Input *input) const
{
	if (syncAuto_ && input && obs_source_async_unbuffered(input->content()))
		return autoSyncOffsetMs(true);
	return syncOffsetMs_;
}

void AudioMixer::applySyncOffset(int ms)
{
	syncOffsetMs_ = std::clamp(ms, 0, 1000);
	for (auto &[input, delay] : delays_)
		applyDelay(input);
	if (syncAuto_)
		blog(LOG_INFO, "[audio] 싱크 보정: 소리 %+d ms, 카메라 %+d ms (자동)", syncOffsetMs_, autoSyncOffsetMs(true));
	else
		blog(LOG_INFO, "[audio] 싱크 보정: 소리 %+d ms", syncOffsetMs_);
}

void AudioMixer::setSyncOffsetMs(int ms)
{
	syncAuto_ = false;
	applySyncOffset(ms);
}

void AudioMixer::setSyncAuto()
{
	syncAuto_ = true;
	applySyncOffset(autoSyncOffsetMs());
}


bool AudioMixer::setMonitoringDevice(const std::string &name, const std::string &id, std::string &error)
{
	if (!headphones_->setDevice(name, id, error))
		return false;
	blog(LOG_INFO, "[audio] 헤드폰: %s", id.empty() ? "끔" : name.c_str());
	syncMasterOutput();
	return true;
}

void AudioMixer::syncMasterOutput()
{
	const bool same = !headphones_->deviceId().empty() && headphones_->deviceId() == busOutputs_[0]->deviceId();
	busOutputs_[0]->setGain(same ? 0.0f : 1.0f);
}

void AudioMixer::setBlack(bool black, int ms)
{
	if (black_ == black)
		return;
	black_ = black;
	for (int mix : {0, int(kHeadphoneMix)})
		buses_.fadeTo(mix, black ? 0.0f : 1.0f, ms);
}

float AudioMixer::takeAlertPeak()
{
	return toDb(buses_.takeAlert());
}

void AudioMixer::takeBusPeaks(int bus, float &leftDb, float &rightDb, int reader)
{
	float l, r;
	buses_.takePost(bus, reader, l, r);
	leftDb = toDb(l);
	rightDb = toDb(r);
}

void AudioMixer::takeBusPrePeaks(int bus, float &leftDb, float &rightDb)
{
	float l, r;
	buses_.takePre(bus, l, r);
	leftDb = toDb(l);
	rightDb = toDb(r);
}

void AudioMixer::takeBusChannelPeaks(int bus, float &leftDb, float &rightDb)
{
	float l, r;
	buses_.takeChannels(bus, l, r);
	leftDb = toDb(l);
	rightDb = toDb(r);
}

} // namespace goyo::core
