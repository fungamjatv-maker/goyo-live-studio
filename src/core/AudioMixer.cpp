// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/AudioMixer.h"

#include "core/Input.h"

#include <algorithm>
#include <cmath>

namespace goyo::core {

namespace {

constexpr const char *kAudioOnlyFilterId = "goyo_audio_only_filter";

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
	input->setOutputGain(master_);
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
		input->setOutputGain(master_);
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
