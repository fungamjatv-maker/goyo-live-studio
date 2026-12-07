// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/Studio.h"

#include <algorithm>
#include <cstring>

namespace goyo::core {

namespace {

constexpr const char *kFormat = "goyo-live-studio-project";
constexpr int kVersion = 1;

int numberOf(const Input *input)
{
	return input ? input->number() : 0;
}

} // namespace

Studio::Studio(MainThreadPoster post)
	: switcher_(std::make_unique<Switcher>(post)),
	  overlays_(std::make_unique<Overlays>()),
	  playlist_(std::make_unique<Playlist>(*switcher_)),
	  audio_(std::make_unique<AudioMixer>()),
	  outputs_(std::make_unique<Outputs>(post)),
	  external_(std::make_unique<ExternalOutputs>(std::move(post))),
	  macros_(std::make_unique<Macros>(*this))
{
	// 송출 품질의 영상 소스 (vMix Source: 프로그램 또는 입력 하나)
	outputs_->inputSource = [this](int number) -> obs_source_t * {
		for (const auto &in : inputs_)
			if (in->number() == number && in->hasVideo())
				return in->source();
		return nullptr;
	};
	outputs_->inputList = [this]() {
		std::vector<std::pair<int, std::string>> list;
		for (const auto &in : inputs_)
			if (in->hasVideo())
				list.emplace_back(in->number(), in->name());
		return list;
	};
}

Studio::~Studio()
{
	// 녹화·송출을 먼저 멈추고, 출력 채널에서 오버레이와 전환을 뗀 뒤 입력을 해제한다
	macros_.reset();
	external_.reset();
	outputs_.reset();
	audio_.reset();
	playlist_.reset();
	overlays_.reset();
	switcher_.reset();
	inputs_.clear();
}

Input *Studio::createInput(Input::Kind kind, const std::string &name, obs_data_t *settings)
{
	return addInput(Input::create(nextInputNumber(), name, kind, settings));
}

Input *Studio::addInput(std::unique_ptr<Input> input)
{
	if (!input)
		return nullptr;
	Input *added = input.get();
	inputs_.push_back(std::move(input));
	audio_->addInput(added);
	renumber();
	blog(LOG_INFO, "[studio] 입력 추가: %d '%s' (%s)", added->number(), added->name().c_str(),
	     Input::kindKey(added->kind()));
	notifyInputs();
	return added;
}

void Studio::removeInput(Input *input)
{
	auto it = std::find_if(inputs_.begin(), inputs_.end(),
			       [input](const std::unique_ptr<Input> &in) { return in.get() == input; });
	if (it == inputs_.end())
		return;
	if (onInputRemoving)
		onInputRemoving(input);
	outputs_->stopIsoFor(input->isoSource()); // 이 입력의 개별 녹화를 멈추고 뷰를 정리 (D-048)
	playlist_->forgetInput(input);
	macros_->forgetInput(input);
	overlays_->forgetInput(input);
	switcher_->forgetInput(input);
	audio_->forgetInput(input);
	blog(LOG_INFO, "[studio] 입력 삭제: %d '%s'", input->number(), input->name().c_str());
	inputs_.erase(it);
	renumber();
	notifyInputs();
}

bool Studio::startIsoRecording(std::string &error)
{
	std::vector<Outputs::IsoTarget> targets;
	for (const auto &in : inputs_)
		if (in->isIso())
			targets.push_back({in->number(), in->name(), in->isoSource()});
	return outputs_->startIso(targets, error);
}

void Studio::setIso(Input *input, bool iso)
{
	if (!input || input->isIso() == iso)
		return;
	input->setIso(iso);
	notifyInputs();
}

void Studio::moveInput(Input *input, int index)
{
	auto it = std::find_if(inputs_.begin(), inputs_.end(),
			       [input](const std::unique_ptr<Input> &in) { return in.get() == input; });
	if (it == inputs_.end())
		return;
	const int from = int(it - inputs_.begin());
	index = std::clamp(index, 0, int(inputs_.size()) - 1);
	if (from == index)
		return;
	if (from < index)
		std::rotate(inputs_.begin() + from, inputs_.begin() + from + 1, inputs_.begin() + index + 1);
	else
		std::rotate(inputs_.begin() + index, inputs_.begin() + from, inputs_.begin() + from + 1);
	renumber();
	blog(LOG_INFO, "[studio] 입력 이동: '%s' → %d번", input->name().c_str(), input->number());
	notifyInputs();
}

void Studio::renumber()
{
	for (size_t i = 0; i < inputs_.size(); ++i)
		inputs_[i]->setNumber(int(i) + 1);
}

void Studio::renameInput(Input *input, const std::string &name)
{
	if (!input || name.empty() || name == input->name())
		return;
	input->setName(name);
	notifyInputs();
}

void Studio::setFavorite(Input *input, bool favorite)
{
	if (!input || input->isFavorite() == favorite)
		return;
	input->setFavorite(favorite);
	notifyInputs();
}

void Studio::setColorTag(Input *input, Input::ColorTag tag)
{
	if (!input || input->colorTag() == tag)
		return;
	input->setColorTag(tag);
	notifyInputs();
}

const std::string &Studio::categoryLabel(Input::ColorTag tag) const
{
	static const std::string empty;
	const int i = int(tag);
	return i > 0 && i < Input::kColorTagCount ? categoryLabels_[i] : empty;
}

void Studio::setCategoryLabels(const std::array<std::string, Input::kColorTagCount> &labels)
{
	auto next = labels;
	next[0].clear();
	if (next == categoryLabels_)
		return;
	categoryLabels_ = next;
	notifyInputs();
}

void Studio::clear()
{
	if (onInputRemoving)
		for (const auto &in : inputs_)
			onInputRemoving(in.get());
	for (int i = 0; i < Overlays::kCount; ++i)
		overlays_->hide(i, false);
	playlist_->setEntries({});
	playlist_->setLoop(false);
	macros_->setMacros({});
	switcher_->restore(nullptr, nullptr);
	for (const auto &in : inputs_)
		audio_->forgetInput(in.get());
	audio_->setMasterVolume(1.0f);
	audio_->setMasterMuted(false);
	audio_->setBusVolume(1, 1.0f);
	audio_->setBusVolume(2, 1.0f);
	inputs_.clear();
	for (auto &label : categoryLabels_)
		label.clear();
	notifyInputs();
}

Input *Studio::inputByNumber(int number) const
{
	auto it = std::find_if(inputs_.begin(), inputs_.end(),
			       [number](const std::unique_ptr<Input> &in) { return in->number() == number; });
	return it == inputs_.end() ? nullptr : it->get();
}

int Studio::nextInputNumber() const
{
	return int(inputs_.size()) + 1;
}

void Studio::setInputVolume(Input *input, float mul)
{
	if (!input || input->volume() == mul)
		return;
	input->setVolume(mul);
	audio_->apply(input); // BUS A·B 보내기 볼륨도 페이더를 따른다
	notifyAudio();
}

void Studio::setInputBalance(Input *input, float balance)
{
	if (!input || input->balance() == balance)
		return;
	input->setBalance(balance);
	notifyAudio();
}

void Studio::setInputAudioOptions(Input *input, const AudioOptions &options)
{
	if (!input)
		return;
	const bool visibilityChanged = input->audioOptions().visibleInMixer != options.visibleInMixer;
	input->setAudioOptions(options);
	audio_->apply(input); // 지연·보내기·헤드폰
	notifyAudio();
	if (visibilityChanged)
		notifyInputs(); // 믹서 스트립 보이기/숨기기
}

void Studio::setInputChannelGain(Input *input, int ch, float mul)
{
	if (!input || input->channelGain(ch) == mul)
		return;
	AudioOptions o = input->audioOptions();
	o.channelGain[ch & 1] = mul;
	setInputAudioOptions(input, o);
}

void Studio::setInputMuted(Input *input, bool muted)
{
	if (!input || input->isMuted() == muted)
		return;
	input->setMuted(muted);
	audio_->updateMonitoring();
	notifyAudio();
}

void Studio::setInputAfv(Input *input, bool afv)
{
	if (!input || input->isAfv() == afv)
		return;
	input->setAfv(afv);
	audio_->apply(input);
	blog(LOG_INFO, "[audio] %d '%s' AFV %s", input->number(), input->name().c_str(), afv ? "켬" : "끔");
	notifyAudio();
}

void Studio::setInputBus(Input *input, uint32_t bus, bool on)
{
	if (!input)
		return;
	const uint32_t buses = on ? (input->buses() | bus) : (input->buses() & ~bus);
	if (buses == input->buses())
		return;
	input->setBuses(buses);
	audio_->apply(input);
	notifyAudio();
}

void Studio::setInputSolo(Input *input, bool solo)
{
	if (!input || input->isSolo() == solo)
		return;
	input->setSolo(solo);
	audio_->updateMonitoring();
	notifyAudio();
}

void Studio::setAudioSyncOffsetMs(int ms)
{
	if (audio_->syncOffsetMs() == ms)
		return;
	audio_->setSyncOffsetMs(ms);
	notifyAudio();
}

void Studio::setMasterVolume(float mul)
{
	if (audio_->masterVolume() == mul)
		return;
	audio_->setMasterVolume(mul);
	notifyAudio();
}

void Studio::setBusVolume(int bus, float mul)
{
	if (bus < 1 || bus >= AudioMixer::kBusCount || audio_->busVolume(bus) == mul)
		return;
	audio_->setBusVolume(bus, mul);
	notifyAudio();
}

void Studio::setMasterMuted(bool muted)
{
	if (audio_->isMasterMuted() == muted)
		return;
	audio_->setMasterMuted(muted);
	notifyAudio();
}

void Studio::notifyAudio()
{
	if (onAudioChanged)
		onAudioChanged();
}

void Studio::notifyInputs()
{
	if (onInputsChanged)
		onInputsChanged();
}

bool Studio::saveProject(const std::string &path, std::string &error) const
{
	OBSDataAutoRelease root = obs_data_create();
	obs_data_set_string(root, "format", kFormat);
	obs_data_set_int(root, "version", kVersion);

	OBSDataArrayAutoRelease inputs = obs_data_array_create();
	for (const auto &in : inputs_) {
		OBSDataAutoRelease item = obs_data_create();
		obs_data_set_int(item, "number", in->number());
		obs_data_set_string(item, "name", in->name().c_str());
		obs_data_set_string(item, "kind", Input::kindKey(in->kind()));
		obs_data_set_bool(item, "favorite", in->isFavorite());
		obs_data_set_bool(item, "iso", in->isIso());
		obs_data_set_string(item, "color", Input::colorTagKey(in->colorTag()));
		obs_data_set_double(item, "volume", in->volume());
		obs_data_set_bool(item, "muted", in->isMuted());
		obs_data_set_double(item, "balance", in->balance());
		{
			// 오디오 설정 창 (D-055)
			const AudioOptions &a = in->audioOptions();
			obs_data_set_string(item, "channel", input_audio::channelKey(a.channel));
			obs_data_set_double(item, "gain_l", a.channelGain[0]);
			obs_data_set_double(item, "gain_r", a.channelGain[1]);
			obs_data_set_double(item, "gain_db", a.gainDb);
			obs_data_set_bool(item, "auto_gain", a.autoGain);
			obs_data_set_int(item, "delay_ms", a.delayMs);
			obs_data_set_double(item, "bus_m_gain", a.busGain[0]);
			obs_data_set_double(item, "bus_a_gain", a.busGain[1]);
			obs_data_set_double(item, "bus_b_gain", a.busGain[2]);
			obs_data_set_double(item, "headphones", a.headphones);
			obs_data_set_bool(item, "mixer_visible", a.visibleInMixer);
			obs_data_set_bool(item, "solo_pfl", a.soloPfl);
		}
		obs_data_set_bool(item, "afv", in->isAfv());
		obs_data_set_int(item, "buses", in->buses());
		OBSDataAutoRelease settings = in->settings();
		obs_data_set_obj(item, "settings", settings);
		obs_data_array_push_back(inputs, item);
	}
	obs_data_set_array(root, "inputs", inputs);

	// 분류 이름: [{"color": "red", "label": "카메라"}, ...]
	OBSDataArrayAutoRelease categories = obs_data_array_create();
	for (int i = 1; i < Input::kColorTagCount; ++i) {
		OBSDataAutoRelease item = obs_data_create();
		obs_data_set_string(item, "color", Input::colorTagKey(Input::ColorTag(i)));
		obs_data_set_string(item, "label", categoryLabels_[i].c_str());
		obs_data_array_push_back(categories, item);
	}
	obs_data_set_array(root, "categories", categories);

	obs_data_set_int(root, "program", numberOf(switcher_->program()));
	obs_data_set_int(root, "preview", numberOf(switcher_->preview()));

	OBSDataArrayAutoRelease overlays = obs_data_array_create();
	for (int i = 0; i < Overlays::kCount; ++i) {
		OBSDataAutoRelease item = obs_data_create();
		obs_data_set_int(item, "input", numberOf(overlays_->input(i)));
		obs_data_array_push_back(overlays, item);
	}
	obs_data_set_array(root, "overlays", overlays);

	// 플레이리스트 (입력은 번호로)
	OBSDataAutoRelease playlist = obs_data_create();
	obs_data_set_bool(playlist, "loop", playlist_->loop());
	OBSDataArrayAutoRelease entries = obs_data_array_create();
	for (const Playlist::Entry &e : playlist_->entries()) {
		OBSDataAutoRelease item = obs_data_create();
		obs_data_set_int(item, "input", numberOf(e.input));
		obs_data_set_bool(item, "until_end", e.untilEnd);
		obs_data_set_int(item, "duration_ms", e.durationMs);
		obs_data_set_int(item, "effect", int(e.effect));
		obs_data_array_push_back(entries, item);
	}
	obs_data_set_array(playlist, "entries", entries);
	obs_data_set_obj(root, "playlist", playlist);

	// 매크로 (입력은 번호로, 동작은 문자열 id로)
	OBSDataArrayAutoRelease macros = obs_data_array_create();
	for (const Macros::Macro &m : macros_->macros()) {
		OBSDataAutoRelease item = obs_data_create();
		obs_data_set_string(item, "name", m.name.c_str());
		obs_data_set_string(item, "shortcut", m.shortcut.c_str());
		OBSDataArrayAutoRelease steps = obs_data_array_create();
		for (const Macros::Step &s : m.steps) {
			OBSDataAutoRelease step = obs_data_create();
			obs_data_set_string(step, "action", Macros::info(s.action).id);
			if (Macros::info(s.action).needsInput)
				obs_data_set_int(step, "input", numberOf(s.input));
			if (Macros::info(s.action).value != Macros::Value::None)
				obs_data_set_int(step, "value", s.value);
			obs_data_array_push_back(steps, step);
		}
		obs_data_set_array(item, "steps", steps);
		obs_data_array_push_back(macros, item);
	}
	obs_data_set_array(root, "macros", macros);

	OBSDataAutoRelease transition = obs_data_create();
	obs_data_set_int(transition, "duration_ms", switcher_->durationMs());
	obs_data_set_int(transition, "fade_style", int(switcher_->fadeStyle()));
	obs_data_set_int(transition, "wipe_style", int(switcher_->wipeStyle()));
	obs_data_set_obj(root, "transition", transition);

	OBSDataAutoRelease audio = obs_data_create();
	obs_data_set_double(audio, "master_volume", audio_->masterVolume());
	obs_data_set_bool(audio, "master_muted", audio_->isMasterMuted());
	obs_data_set_double(audio, "bus_a_volume", audio_->busVolume(1));
	obs_data_set_double(audio, "bus_b_volume", audio_->busVolume(2));
	obs_data_set_int(audio, "sync_offset_ms", audio_->syncOffsetMs());
	obs_data_set_obj(root, "audio", audio);

	// 녹화·송출 설정 (스트림 키는 넣지 않는다: 키체인에 채널 ID로 보관)
	OBSDataAutoRelease outputs = obs_data_create();
	// 송출 프로필 (D-056): 프로필마다 목적지와 품질. 목적지마다 자리(slot)와 따로 정한 품질 (D-057)
	auto writeQuality = [](obs_data_t *d, const Outputs::StreamSettings &q) {
		obs_data_set_string(d, "quality_preset", q.preset.c_str());
		obs_data_set_int(d, "video_bitrate", q.videoBitrate);
		obs_data_set_int(d, "audio_bitrate", q.audioBitrate);
		obs_data_set_int(d, "width", q.width);
		obs_data_set_int(d, "height", q.height);
		obs_data_set_int(d, "fps", q.fps);
		obs_data_set_string(d, "codec", q.codec.c_str());
		obs_data_set_int(d, "keyframe_sec", q.keyframeSec);
		obs_data_set_string(d, "profile", q.profile.c_str());
		obs_data_set_string(d, "speed", q.speed.c_str());
		obs_data_set_bool(d, "cbr", q.cbr);
		obs_data_set_bool(d, "strict_cbr", q.strictCbr);
		obs_data_set_int(d, "delay_sec", q.delaySec);
		obs_data_set_int(d, "audio_track", q.audioTrack);
		obs_data_set_string(d, "aspect", q.aspect.c_str());
		obs_data_set_int(d, "source_input", q.sourceInput);
	};
	OBSDataArrayAutoRelease profiles = obs_data_array_create();
	for (const Outputs::Profile &p : outputs_->profilesSnapshot()) {
		OBSDataAutoRelease prof = obs_data_create();
		obs_data_set_string(prof, "name", p.name.c_str());
		OBSDataArrayAutoRelease channels = obs_data_array_create();
		for (const Outputs::Channel &c : p.channels) {
			OBSDataAutoRelease item = obs_data_create();
			obs_data_set_string(item, "id", c.id.c_str());
			obs_data_set_string(item, "name", c.name.c_str());
			obs_data_set_string(item, "preset", c.preset.c_str());
			obs_data_set_string(item, "server", c.server.c_str());
			obs_data_set_bool(item, "enabled", c.enabled);
			obs_data_set_int(item, "slot", c.slot);
			obs_data_set_bool(item, "use_main_quality", c.useMainQuality);
			obs_data_set_string(item, "username", c.username.c_str());
			OBSDataAutoRelease own = obs_data_create();
			writeQuality(own, c.quality);
			obs_data_set_obj(item, "quality", own);
			obs_data_array_push_back(channels, item);
		}
		obs_data_set_array(prof, "channels", channels);
		writeQuality(prof, p.settings);
		obs_data_array_push_back(profiles, prof);
	}
	obs_data_set_array(outputs, "stream_profiles", profiles);
	obs_data_set_int(outputs, "active_stream_profile", outputs_->activeProfile());
	obs_data_set_string(outputs, "record_folder", outputs_->recordSettings().folder.c_str());
	obs_data_set_string(outputs, "record_format", outputs_->recordSettings().format.c_str());
	obs_data_set_int(outputs, "record_quality", outputs_->recordSettings().quality);
	obs_data_set_obj(root, "outputs", outputs);

	// 외부 출력 설정
	const ExternalOutputs::Settings &es = external_->settings();
	OBSDataAutoRelease external = obs_data_create();
	obs_data_set_bool(external, "fullscreen_enabled", es.fullscreenEnabled);
	obs_data_set_string(external, "screen", es.screenName.c_str());
	obs_data_set_bool(external, "decklink_enabled", es.deckLinkEnabled);
	obs_data_set_string(external, "decklink_device_hash", es.deviceHash.c_str());
	obs_data_set_string(external, "decklink_device_name", es.deviceName.c_str());
	obs_data_set_int(external, "decklink_mode_id", es.modeId);
	obs_data_set_string(external, "decklink_mode_name", es.modeName.c_str());
	obs_data_set_int(external, "decklink_keyer", es.keyer);
	obs_data_set_bool(external, "ndi_enabled", es.ndiEnabled);
	obs_data_set_string(external, "ndi_name", es.ndiName.c_str());
	obs_data_set_obj(root, "external", external);

	// OBS 프론트엔드와 같이 임시 파일에 쓴 뒤 교체하고, 이전 파일은 .bak으로 남긴다
	if (!obs_data_save_json_pretty_safe(root, path.c_str(), "tmp", "bak")) {
		error = "Unable to write the file: " + path;
		return false;
	}
	blog(LOG_INFO, "[studio] 프로젝트 저장: %s (입력 %zu개)", path.c_str(), inputs_.size());
	return true;
}

bool Studio::loadProject(const std::string &path, std::string &error)
{
	OBSDataAutoRelease root = obs_data_create_from_json_file_safe(path.c_str(), "bak");
	if (!root) {
		error = "Unable to read the file or it is not a valid preset: " + path;
		return false;
	}
	const char *format = obs_data_get_string(root, "format");
	if (std::strcmp(format, kFormat) != 0) {
		error = "This is not a GOYO LIVE STUDIO preset.";
		return false;
	}
	if (obs_data_get_int(root, "version") > kVersion) {
		error = "This preset was created by a newer version.";
		return false;
	}

	clear();

	OBSDataArrayAutoRelease inputs = obs_data_get_array(root, "inputs");
	const size_t count = inputs ? obs_data_array_count(inputs) : 0;
	size_t failed = 0;
	for (size_t i = 0; i < count; ++i) {
		OBSDataAutoRelease item = obs_data_array_item(inputs, i);
		Input::Kind kind;
		const int number = int(obs_data_get_int(item, "number"));
		if (!Input::kindFromKey(obs_data_get_string(item, "kind"), kind) || number <= 0 ||
		    inputByNumber(number)) {
			++failed;
			continue;
		}
		OBSDataAutoRelease settings = obs_data_get_obj(item, "settings");
		auto input = Input::create(number, obs_data_get_string(item, "name"), kind, settings);
		if (!input) {
			++failed;
			continue;
		}
		input->setFavorite(obs_data_get_bool(item, "favorite"));
		// 개별 녹화 대상 (D-048). 예전 프로젝트에는 없으므로 종류별 기본값
		obs_data_set_default_bool(item, "iso", Input::defaultIso(kind));
		input->setIso(obs_data_get_bool(item, "iso"));
		input->setColorTag(Input::colorTagFromKey(obs_data_get_string(item, "color")));
		obs_data_set_default_double(item, "volume", 1.0);
		input->setVolume(float(obs_data_get_double(item, "volume")));
		input->setMuted(obs_data_get_bool(item, "muted"));
		obs_data_set_default_double(item, "balance", 0.5);
		input->setBalance(float(obs_data_get_double(item, "balance")));
		{
			AudioOptions a;
			input_audio::channelFromKey(obs_data_get_string(item, "channel"), a.channel);
			auto dbl = [&item](const char *key, double def) {
				obs_data_set_default_double(item, key, def);
				return float(obs_data_get_double(item, key));
			};
			a.channelGain[0] = dbl("gain_l", 1.0);
			a.channelGain[1] = dbl("gain_r", 1.0);
			a.gainDb = dbl("gain_db", 0.0);
			a.autoGain = obs_data_get_bool(item, "auto_gain");
			a.delayMs = int(obs_data_get_int(item, "delay_ms"));
			a.busGain[0] = dbl("bus_m_gain", 1.0);
			a.busGain[1] = dbl("bus_a_gain", 1.0);
			a.busGain[2] = dbl("bus_b_gain", 1.0);
			a.headphones = dbl("headphones", 1.0);
			obs_data_set_default_bool(item, "mixer_visible", true);
			a.visibleInMixer = obs_data_get_bool(item, "mixer_visible");
			a.soloPfl = obs_data_get_bool(item, "solo_pfl");
			input->setAudioOptions(a);
		}
		obs_data_set_default_bool(item, "afv", Input::defaultAfv(kind));
		input->setAfv(obs_data_get_bool(item, "afv"));
		obs_data_set_default_int(item, "buses", Input::BusMaster);
		input->setBuses(uint32_t(obs_data_get_int(item, "buses")));
		audio_->addInput(input.get());
		inputs_.push_back(std::move(input));
	}
	OBSDataArrayAutoRelease categories = obs_data_get_array(root, "categories");
	for (size_t i = 0; categories && i < obs_data_array_count(categories); ++i) {
		OBSDataAutoRelease item = obs_data_array_item(categories, i);
		const Input::ColorTag tag = Input::colorTagFromKey(obs_data_get_string(item, "color"));
		if (tag != Input::ColorTag::None)
			categoryLabels_[int(tag)] = obs_data_get_string(item, "label");
	}

	std::sort(inputs_.begin(), inputs_.end(),
		  [](const std::unique_ptr<Input> &a, const std::unique_ptr<Input> &b) { return a->number() < b->number(); });
	// 파일의 번호 기준으로 프로그램·프리뷰·오버레이를 찾은 뒤 마지막에 번호를 1부터 다시 매긴다

	OBSDataAutoRelease audio = obs_data_get_obj(root, "audio");
	if (audio) {
		obs_data_set_default_double(audio, "master_volume", 1.0);
		audio_->setMasterVolume(float(obs_data_get_double(audio, "master_volume")));
		audio_->setMasterMuted(obs_data_get_bool(audio, "master_muted"));
		obs_data_set_default_double(audio, "bus_a_volume", 1.0);
		obs_data_set_default_double(audio, "bus_b_volume", 1.0);
		audio_->setBusVolume(1, float(obs_data_get_double(audio, "bus_a_volume")));
		audio_->setBusVolume(2, float(obs_data_get_double(audio, "bus_b_volume")));
		obs_data_set_default_int(audio, "sync_offset_ms", AudioMixer::kDefaultSyncOffsetMs);
		audio_->setSyncOffsetMs(int(obs_data_get_int(audio, "sync_offset_ms")));
	}

	// 송출 설정이 없는 파일(4단계 이전)이면 지금 채널을 그대로 둔다
	OBSDataAutoRelease outputs = obs_data_get_obj(root, "outputs");
	if (outputs && !outputs_->isStreaming()) {
		auto readQuality = [](obs_data_t *d) {
			Outputs::StreamSettings q;
			obs_data_set_default_string(d, "quality_preset", "custom");
			obs_data_set_default_int(d, "video_bitrate", q.videoBitrate);
			obs_data_set_default_int(d, "audio_bitrate", q.audioBitrate);
			obs_data_set_default_string(d, "codec", q.codec.c_str());
			obs_data_set_default_int(d, "keyframe_sec", q.keyframeSec);
			obs_data_set_default_string(d, "profile", q.profile.c_str());
			obs_data_set_default_bool(d, "cbr", q.cbr);
			q.preset = obs_data_get_string(d, "quality_preset");
			q.videoBitrate = int(obs_data_get_int(d, "video_bitrate"));
			q.audioBitrate = int(obs_data_get_int(d, "audio_bitrate"));
			q.width = int(obs_data_get_int(d, "width"));
			q.height = int(obs_data_get_int(d, "height"));
			q.codec = obs_data_get_string(d, "codec");
			q.keyframeSec = int(obs_data_get_int(d, "keyframe_sec"));
			q.profile = obs_data_get_string(d, "profile");
			q.cbr = obs_data_get_bool(d, "cbr");
			q.fps = int(obs_data_get_int(d, "fps"));
			q.speed = obs_data_get_string(d, "speed");
			q.strictCbr = obs_data_get_bool(d, "strict_cbr");
			q.delaySec = int(obs_data_get_int(d, "delay_sec"));
			q.audioTrack = int(obs_data_get_int(d, "audio_track"));
			obs_data_set_default_string(d, "aspect", "original");
			q.aspect = obs_data_get_string(d, "aspect");
			q.sourceInput = int(obs_data_get_int(d, "source_input"));
			return q;
		};
		auto readChannels = [&readQuality](obs_data_array_t *channels) {
			std::vector<Outputs::Channel> list;
			for (size_t i = 0; channels && i < obs_data_array_count(channels); ++i) {
				OBSDataAutoRelease item = obs_data_array_item(channels, i);
				obs_data_set_default_bool(item, "enabled", true);
				Outputs::Channel c;
				c.id = obs_data_get_string(item, "id");
				c.name = obs_data_get_string(item, "name");
				c.preset = obs_data_get_string(item, "preset");
				c.server = obs_data_get_string(item, "server");
				c.enabled = obs_data_get_bool(item, "enabled");
				// 예전 파일엔 자리가 없다: -1이면 Outputs가 순서대로 비어 있는 자리에 넣는다
				obs_data_set_default_int(item, "slot", -1);
				obs_data_set_default_bool(item, "use_main_quality", true);
				c.slot = int(obs_data_get_int(item, "slot"));
				c.useMainQuality = obs_data_get_bool(item, "use_main_quality");
				c.username = obs_data_get_string(item, "username");
				OBSDataAutoRelease own = obs_data_get_obj(item, "quality");
				if (own)
					c.quality = readQuality(own);
				list.push_back(c);
			}
			return list;
		};
		std::vector<Outputs::Profile> profiles;
		OBSDataArrayAutoRelease saved = obs_data_get_array(outputs, "stream_profiles");
		for (size_t i = 0; saved && i < obs_data_array_count(saved); ++i) {
			OBSDataAutoRelease prof = obs_data_array_item(saved, i);
			Outputs::Profile p;
			p.name = obs_data_get_string(prof, "name");
			if (p.name.empty())
				p.name = "Profile " + std::to_string(i + 1);
			OBSDataArrayAutoRelease channels = obs_data_get_array(prof, "channels");
			p.channels = readChannels(channels);
			p.settings = readQuality(prof);
			profiles.push_back(std::move(p));
		}
		if (profiles.empty()) {
			// 0.2.4 이전 파일: 채널 목록과 비트레이트만 있다 → 프로필 "기본" 하나로
			Outputs::Profile p;
			p.name = "Default";
			OBSDataArrayAutoRelease channels = obs_data_get_array(outputs, "channels");
			p.channels = readChannels(channels);
			p.settings = readQuality(outputs);
			profiles.push_back(std::move(p));
		}
		outputs_->setProfiles(profiles, int(obs_data_get_int(outputs, "active_stream_profile")));
		Outputs::RecordSettings rs;
		obs_data_set_default_string(outputs, "record_format", rs.format.c_str());
		obs_data_set_default_int(outputs, "record_quality", rs.quality);
		rs.folder = obs_data_get_string(outputs, "record_folder");
		rs.format = obs_data_get_string(outputs, "record_format");
		rs.quality = int(obs_data_get_int(outputs, "record_quality"));
		outputs_->setRecordSettings(rs);
	}

	OBSDataAutoRelease external = obs_data_get_obj(root, "external");
	if (external) {
		ExternalOutputs::Settings es;
		obs_data_set_default_bool(external, "fullscreen_enabled", es.fullscreenEnabled);
		obs_data_set_default_int(external, "decklink_mode_id", es.modeId);
		es.fullscreenEnabled = obs_data_get_bool(external, "fullscreen_enabled");
		es.screenName = obs_data_get_string(external, "screen");
		es.deckLinkEnabled = obs_data_get_bool(external, "decklink_enabled");
		es.deviceHash = obs_data_get_string(external, "decklink_device_hash");
		es.deviceName = obs_data_get_string(external, "decklink_device_name");
		es.modeId = obs_data_get_int(external, "decklink_mode_id");
		es.modeName = obs_data_get_string(external, "decklink_mode_name");
		es.keyer = int(obs_data_get_int(external, "decklink_keyer"));
		obs_data_set_default_string(external, "ndi_name", es.ndiName.c_str());
		es.ndiEnabled = obs_data_get_bool(external, "ndi_enabled");
		es.ndiName = obs_data_get_string(external, "ndi_name");
		external_->setSettings(es);
	}

	OBSDataAutoRelease transition = obs_data_get_obj(root, "transition");
	if (transition) {
		obs_data_set_default_int(transition, "duration_ms", switcher_->durationMs());
		switcher_->setDurationMs(int(obs_data_get_int(transition, "duration_ms")));
		switcher_->setFadeStyle(Switcher::FadeStyle(obs_data_get_int(transition, "fade_style") & 1));
		const long long wipe = obs_data_get_int(transition, "wipe_style");
		if (wipe >= 0 && wipe <= int(Switcher::WipeStyle::Iris))
			switcher_->setWipeStyle(Switcher::WipeStyle(wipe));
	}

	switcher_->restore(inputByNumber(int(obs_data_get_int(root, "program"))),
			   inputByNumber(int(obs_data_get_int(root, "preview"))));

	OBSDataArrayAutoRelease overlays = obs_data_get_array(root, "overlays");
	for (size_t i = 0; overlays && i < obs_data_array_count(overlays) && i < size_t(Overlays::kCount); ++i) {
		OBSDataAutoRelease item = obs_data_array_item(overlays, i);
		if (Input *in = inputByNumber(int(obs_data_get_int(item, "input"))))
			overlays_->show(int(i), in, false);
	}

	// 플레이리스트: 파일의 번호로 입력을 찾은 뒤(번호를 다시 매기기 전) 항목을 만든다
	OBSDataAutoRelease playlist = obs_data_get_obj(root, "playlist");
	std::vector<Playlist::Entry> entries;
	OBSDataArrayAutoRelease items = playlist ? obs_data_get_array(playlist, "entries") : nullptr;
	for (size_t i = 0; items && i < obs_data_array_count(items); ++i) {
		OBSDataAutoRelease item = obs_data_array_item(items, i);
		obs_data_set_default_bool(item, "until_end", true);
		obs_data_set_default_int(item, "duration_ms", 10000);
		obs_data_set_default_int(item, "effect", int(Switcher::Effect::Fade));
		Playlist::Entry e;
		e.input = inputByNumber(int(obs_data_get_int(item, "input")));
		if (!e.input)
			continue;
		e.untilEnd = obs_data_get_bool(item, "until_end");
		e.durationMs = std::max(500, int(obs_data_get_int(item, "duration_ms")));
		const long long effect = obs_data_get_int(item, "effect");
		e.effect = effect >= 0 && effect <= int(Switcher::Effect::Wipe) && Switcher::isEffectAvailable(Switcher::Effect(effect))
				   ? Switcher::Effect(effect)
				   : Switcher::Effect::Fade;
		entries.push_back(e);
	}
	playlist_->setEntries(std::move(entries));
	playlist_->setLoop(playlist && obs_data_get_bool(playlist, "loop"));

	// 매크로: 플레이리스트처럼 파일의 번호로 입력을 찾는다. 모르는 동작은 건너뜀, 없는 입력은 입력 없음
	std::vector<Macros::Macro> macroList;
	OBSDataArrayAutoRelease macroItems = obs_data_get_array(root, "macros");
	for (size_t i = 0; macroItems && i < obs_data_array_count(macroItems); ++i) {
		OBSDataAutoRelease item = obs_data_array_item(macroItems, i);
		Macros::Macro m;
		m.name = obs_data_get_string(item, "name");
		m.shortcut = obs_data_get_string(item, "shortcut");
		OBSDataArrayAutoRelease steps = obs_data_get_array(item, "steps");
		for (size_t j = 0; steps && j < obs_data_array_count(steps); ++j) {
			OBSDataAutoRelease step = obs_data_array_item(steps, j);
			const Macros::ActionInfo *info = Macros::find(obs_data_get_string(step, "action"));
			if (!info)
				continue;
			obs_data_set_default_int(step, "value", info->defaultValue);
			Macros::Step s;
			s.action = info->action;
			s.input = info->needsInput ? inputByNumber(int(obs_data_get_int(step, "input"))) : nullptr;
			s.value = int(obs_data_get_int(step, "value"));
			m.steps.push_back(s);
		}
		macroList.push_back(std::move(m));
	}
	macros_->setMacros(std::move(macroList));

	renumber();
	blog(LOG_INFO, "[studio] 프로젝트 열기: %s (입력 %zu개, 실패 %zu개)", path.c_str(), inputs_.size(), failed);
	notifyInputs();
	if (failed > 0)
		error = std::to_string(failed) + " input(s) could not be created.";
	return true;
}

} // namespace goyo::core
