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

AudioMixer::AudioMixer()
{
	for (auto &bus : peaks_)
		for (auto &ch : bus)
			ch.store(0.0f);

	registerAudioOnlyFilter();
	registerAudioDelayFilter();
	scene_ = obs_scene_create_private("GOYO 오디오 버스");
	filter_ = obs_source_create_private(kAudioOnlyFilterId, "GOYO 오디오 전용", nullptr);
	obs_source_t *sceneSource = obs_scene_get_source(scene_);
	if (filter_)
		obs_source_filter_add(sceneSource, filter_);
	else
		blog(LOG_WARNING, "[audio] 영상 숨김 필터를 만들지 못함: 오디오 버스 장면이 화면에 보일 수 있음");
	obs_set_output_source(kChannel, sceneSource);

	for (size_t mix = 0; mix < size_t(kBusCount); ++mix)
		obs_add_raw_audio_callback(mix, nullptr, &AudioMixer::rawAudio, this);
}

AudioMixer::~AudioMixer()
{
	for (size_t mix = 0; mix < size_t(kBusCount); ++mix)
		obs_remove_raw_audio_callback(mix, &AudioMixer::rawAudio, this);

	// 헤드폰 모니터링을 끄고 장면 항목을 뗀 뒤 출력 채널에서 내린다
	for (auto &[input, item] : items_) {
		obs_source_set_monitoring_enabled(input->content(), false);
		obs_sceneitem_remove(item);
	}
	items_.clear();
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
	input->setOutputGain(masterMuted_ ? 0.0f : master_);
	OBSDataAutoRelease delaySettings = obs_data_create();
	obs_data_set_int(delaySettings, "delay_ms", syncOffsetMs_);
	OBSSourceAutoRelease delay = obs_source_create_private(kAudioDelayFilterId, "GOYO 싱크 보정", delaySettings);
	if (delay) {
		obs_source_filter_add(input->content(), delay);
		delays_[input] = std::move(delay);
	}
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
	updateMonitoring();
}

bool AudioMixer::anySolo() const
{
	return std::any_of(items_.begin(), items_.end(), [](const auto &kv) { return kv.first->isSolo(); });
}

void AudioMixer::updateMonitoring()
{
	// libobs 모니터링은 활성(출력에 매달린) 소스만 재생하고, 음소거를 무시한다 (coreaudio-output.c)
	const bool solo = anySolo();
	for (auto &[input, item] : items_) {
		bool monitor = false;
		if (!monitorId_.empty()) {
			if (solo)
				monitor = input->isSolo();
			else
				monitor = !input->isMuted() && (input->buses() & Input::BusMaster);
		}
		obs_source_set_monitoring_enabled(input->content(), monitor);
	}
}

void AudioMixer::setMasterVolume(float mul)
{
	master_ = std::max(0.0f, mul);
	for (auto &[input, item] : items_)
		input->setOutputGain(masterMuted_ ? 0.0f : master_);
}

void AudioMixer::setMasterMuted(bool muted)
{
	masterMuted_ = muted;
	setMasterVolume(master_);
}

void AudioMixer::setSyncOffsetMs(int ms)
{
	syncOffsetMs_ = std::clamp(ms, 0, 1000);
	OBSDataAutoRelease settings = obs_data_create();
	obs_data_set_int(settings, "delay_ms", syncOffsetMs_);
	for (auto &[input, delay] : delays_)
		obs_source_update(delay, settings);
	blog(LOG_INFO, "[audio] 싱크 보정: 소리 %+d ms", syncOffsetMs_);
}

std::vector<AudioMixer::Device> AudioMixer::monitoringDevices()
{
	std::vector<Device> devices;
	obs_enum_audio_monitoring_devices(
		[](void *data, const char *name, const char *id) -> bool {
			static_cast<std::vector<Device> *>(data)->push_back({name ? name : "", id ? id : ""});
			return true;
		},
		&devices);
	return devices;
}

bool AudioMixer::setMonitoringDevice(const std::string &name, const std::string &id)
{
	if (!id.empty()) {
		if (!obs_audio_monitoring_available()) {
			blog(LOG_WARNING, "[audio] 이 시스템에서는 오디오 모니터링을 쓸 수 없음");
			return false;
		}
		if (!obs_set_audio_monitoring_device(name.c_str(), id.c_str())) {
			blog(LOG_WARNING, "[audio] 헤드폰 장치 설정 실패: %s", name.c_str());
			return false;
		}
	}
	monitorId_ = id;
	blog(LOG_INFO, "[audio] 헤드폰: %s", id.empty() ? "끔" : name.c_str());
	updateMonitoring();
	return true;
}

void AudioMixer::rawAudio(void *param, size_t mix, struct audio_data *data)
{
	// 오디오 스레드: 원자 변수에만 쓴다. 출력 형식은 float planar
	auto *self = static_cast<AudioMixer *>(param);
	if (mix >= size_t(kBusCount) || !data)
		return;
	for (size_t ch = 0; ch < 2; ++ch) {
		const auto *samples = reinterpret_cast<const float *>(data->data[ch]);
		if (!samples)
			continue;
		float peak = 0.0f;
		for (uint32_t i = 0; i < data->frames; ++i)
			peak = std::max(peak, std::fabs(samples[i]));
		std::atomic<float> &slot = self->peaks_[mix][ch];
		float prev = slot.load(std::memory_order_relaxed);
		while (peak > prev && !slot.compare_exchange_weak(prev, peak, std::memory_order_relaxed)) {
		}
	}
}

void AudioMixer::takeBusPeaks(int bus, float &leftDb, float &rightDb)
{
	if (bus < 0 || bus >= kBusCount) {
		leftDb = rightDb = kSilenceDb;
		return;
	}
	leftDb = toDb(peaks_[bus][0].exchange(0.0f));
	rightDb = toDb(peaks_[bus][1].exchange(0.0f));
}

} // namespace goyo::core
