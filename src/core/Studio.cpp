// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/Studio.h"
#include "core/Logging.h"
#include "core/NdiInput.h"
#include "core/TitlePresets.h"

#include <algorithm>
#include <cstring>

namespace goyo::core {

namespace {

constexpr const char *kFormat = "goyo-live-studio-project";
constexpr int kVersion = 1;
// 버스 저장 이름 (MASTER, BUS A ~ D)
std::string busKey(int bus, const char *what)
{
	return (bus == 0 ? std::string("master") : std::string("bus_") + char(std::tolower(AudioMixer::busLetter(bus)))) + what;
}

int numberOf(const Input *input)
{
	return input ? input->number() : 0;
}

// 동작이 향하는 Mix: 없음 = 본 출력, 입력 번호 = Mix 입력, -1 = 지워진 Mix
void saveMix(obs_data_t *d, const Macros::Step &s)
{
	if (s.onMix)
		obs_data_set_int(d, "mix", s.mix ? s.mix->number() : -1);
}

// 송출 프로필 (D-056): 프로필마다 목적지와 품질. 목적지마다 자리(slot)와 따로 정한 품질 (D-057)
void writeStreamProfiles(obs_data_t *outputs, const Outputs &o)
{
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
		obs_data_set_bool(d, "auto_bitrate", q.autoBitrate);
		obs_data_set_int(d, "delay_sec", q.delaySec);
		obs_data_set_int(d, "audio_track", q.audioTrack);
		obs_data_set_string(d, "aspect", q.aspect.c_str());
		obs_data_set_int(d, "source_input", q.sourceInput);
	};
	OBSDataArrayAutoRelease profiles = obs_data_array_create();
	for (const Outputs::Profile &p : o.profilesSnapshot()) {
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
			obs_data_set_string(item, "canvas", c.canvas.c_str());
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
	obs_data_set_int(outputs, "active_stream_profile", o.activeProfile());
}

void readStreamProfiles(obs_data_t *outputs, Outputs &o)
{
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
		obs_data_set_default_bool(d, "auto_bitrate", true); // 예전 파일: 켬 (D-112)
		q.autoBitrate = obs_data_get_bool(d, "auto_bitrate");
		q.delaySec = int(obs_data_get_int(d, "delay_sec"));
		q.audioTrack = int(obs_data_get_int(d, "audio_track"));
		obs_data_set_default_string(d, "aspect", "original");
		q.aspect = obs_data_get_string(d, "aspect");
		q.sourceInput = int(obs_data_get_int(d, "source_input"));
		// 예전 기본값은 이름이 720p인데 크기가 비어 출력 크기로 나갔다: 이름대로 고친다 (D-093)
		if (q.width == 0 && q.height == 0)
			for (const Outputs::QualityPreset &p : Outputs::qualityPresets())
				if (p.key == q.preset)
					q.width = p.width, q.height = p.height;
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
			c.canvas = obs_data_get_string(item, "canvas");
			if (c.canvas != "vertical")
				c.canvas = "main";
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
	o.setProfiles(profiles, int(obs_data_get_int(outputs, "active_stream_profile")));
}

} // namespace

Studio::Studio(MainThreadPoster post)
	: post_(post),
	  switcher_(std::make_unique<Switcher>(post)),
	  overlays_(std::make_unique<Overlays>()),
	  playlist_(std::make_unique<Playlist>(*switcher_, *overlays_)),
	  audio_(std::make_unique<AudioMixer>()),
	  outputs_(std::make_unique<Outputs>(post)),
	  external_(std::make_unique<ExternalOutputs>(std::move(post))),
	  triggers_(std::make_unique<Triggers>(*this)),
	  macros_(std::make_unique<Macros>(*this))
{
	overlays_->isOnOutput = [this](const Input *in) { return in == switcher_->program() || in == switcher_->incoming(); };
	switcher_->isOnOverlay = [this](const Input *in) { return overlays_->channelOf(in) >= 0; };
	inhibit_ = os_inhibit_sleep_create("GOYO LIVE STUDIO");
	countdown_.onCompleted = [this](Input *in) { triggers_->countdownCompleted(in); };
	// 송출 품질의 영상 소스 (vMix Source: 프로그램 또는 입력 하나)
	outputs_->inputSource = [this](int number) -> obs_source_t * {
		for (const auto &in : inputs_)
			if (in->number() == number && in->hasVideo())
				return in->source();
		return nullptr;
	};
	vertical_ = std::make_unique<VerticalCanvas>([this](int number) { return inputByNumber(number); });
	outputs_->verticalSource = [this]() -> obs_source_t * { return vertical_->source(); };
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
	os_inhibit_sleep_destroy(inhibit_); // 켜져 있으면 끄고 지운다
	macros_.reset();
	triggers_.reset();
	picture::setPreviewSource(nullptr);
	external_.reset();
	outputs_.reset();
	audio_.reset();
	playlist_.reset();
	overlays_.reset();
	switcher_.reset();
	unlinkInputs();
	inputs_.clear();
}

Input *Studio::createInput(Input::Kind kind, const std::string &name, obs_data_t *settings)
{
	if (kind == Input::Kind::Mix && mixCount() >= Input::kMaxMixes)
		return nullptr;
	std::unique_ptr<Input> in = Input::create(nextInputNumber(), name, kind, settings);
	if (in) {
		prepareMix(in.get());
		in->setBuses(defaults_.buses);
		if (!defaults_.autoMix)
			in->setAfv(false);
		AudioOptions a = in->audioOptions();
		a.soloPfl = defaults_.soloPfl;
		a.delayMs = defaults_.delayMs;
		in->setAudioOptions(a);
	}
	return addInput(std::move(in));
}

// Mix 입력에 스위처를 붙인다 (다른 종류면 아무 일도 없음)
void Studio::prepareMix(Input *input)
{
	input->createMixer(post_);
	Switcher *m = input->mixer();
	if (!m)
		return;
	for (int i = 0; i < transitions::kStingerCount; ++i)
		m->setStinger(i, switcher_->stinger(i));
	m->onChanged = [this, input]() {
		input->updateMonitor();
		if (onMixChanged)
			onMixChanged();
	};
}

int Studio::mixCount() const
{
	return int(std::count_if(inputs_.begin(), inputs_.end(), [](const auto &in) { return in->mixer() != nullptr; }));
}

int Studio::mixNumber(const Input *mix) const
{
	int n = 1;
	for (const auto &in : inputs_)
		if (in->mixer() && (++n, in.get() == mix))
			return n;
	return 0;
}

Switcher *Studio::mixByNumber(int number, Input **mix) const
{
	if (mix)
		*mix = nullptr;
	if (number <= 1)
		return switcher_.get();
	for (const auto &in : inputs_)
		if (in->mixer() && mixNumber(in.get()) == number) {
			if (mix)
				*mix = in.get();
			return in->mixer();
		}
	return nullptr;
}

void Studio::setMixTransition(Input *mix, const Switcher::Slot &slot)
{
	if (!mix || !mix->mixer())
		return;
	mix->mixer()->setDurationMs(slot.ms);
	mix->mixer()->setSlot(0, slot);
	notifyEdited();
}

void Studio::setMixOutputOnly(Input *mix, bool on)
{
	if (!mix || !mix->mixer() || mix->isOutputOnly() == on)
		return;
	mix->setOutputOnly(on);
	notifyInputs();
}

Overlays *Studio::mixOverlays(Input *mix)
{
	Overlays *o = mix ? mix->mixOverlays() : nullptr;
	for (int i = 0; o && i < Overlays::kCount; ++i)
		o->setSettings(i, overlays_->settings(i));
	return o;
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
	triggers_->forgetInput(input);
	countdown_.forgetInput(input);
	for (const auto &in : inputs_)
		in->forgetInput(input);
	for (int i = 0; i < transitions::kStingerCount; ++i)
		if (stingerInputs_[size_t(i)] == input)
			setStinger(i, nullptr, 0);
	external_->forgetInput(input);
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
			targets.push_back({in->number(), in->name(), in->isoSource(), in->hasAudio() ? in->content() : nullptr, in->isoFolder()});
	if (const Outputs::IsoSettings &s = outputs_->isoSettings(); s.output)
		targets.push_back({0, "Output", nullptr, nullptr, s.outputFolder});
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

void Studio::setCategories(const Categories &categories)
{
	if (categories == categories_)
		return;
	categories_ = categories;
	for (const auto &in : inputs_)
		if (!categoryUsed(in->colorTag()))
			in->setColorTag(Input::ColorTag::None);
	notifyInputs();
}

void Studio::clear()
{
	if (onInputRemoving)
		for (const auto &in : inputs_)
			onInputRemoving(in.get());
	for (int i = 0; i < Overlays::kCount; ++i) {
		overlays_->hide(i, false);
		overlays_->setSettings(i, {});
	}
	for (int i = 0; i < transitions::kStingerCount; ++i)
		setStinger(i, nullptr, 0);
	playlist_->setLists({}, 0);
	macros_->setMacros({});
	triggers_->clear();
	countdown_.clear();
	switcher_->restore(nullptr, nullptr);
	external_->forgetInput(nullptr);
	for (const auto &in : inputs_)
		audio_->forgetInput(in.get());
	audio_->setMasterVolume(1.0f);
	audio_->setMasterMuted(false);
	audio_->setSyncAuto();
	for (int bus = 0; bus < AudioMixer::kBusCount; ++bus) {
		if (bus > 0) {
			audio_->setBusVolume(bus, 1.0f);
			audio_->setBusToMaster(bus, false);
		}
		audio_->setBusOptions(bus, {});
		audio_->busPlugins(bus).clear();
	}
	unlinkInputs();
	inputs_.clear();
	categories_ = {};
	notifyInputs();
}

// 입력끼리 서로 보여 주는 관계(레이어·가상 입력)를 먼저 끊는다
void Studio::unlinkInputs()
{
	for (const auto &in : inputs_)
		for (const auto &other : inputs_)
			in->forgetInput(other.get());
}

bool Studio::videoInUse() const
{
	// 멈추는 중에도 파일을 다 쓸 때까지. 실패로 끝난 녹화는 하지 않는 것과 같다
	return outputs_->isStreaming() || outputs_->isRecording() || outputs_->recordingState() == Outputs::State::Stopping ||
			  outputs_->isIsoRecording() || outputs_->isoState() == Outputs::State::Stopping || external_->deckLinkActive() || external_->ndiActive();
}

void Studio::updateAwake()
{
	const bool want = videoInUse() || screensShown_;
	if (want == awake_)
		return;
	awake_ = want;
	os_inhibit_sleep_set_active(inhibit_, want);
	blog(LOG_INFO, "[studio] 잠자기 막기 %s", want ? "켬" : "끔");
}

void Studio::tick()
{
	updateAwake();
	countdown_.tick();
	macros_->tick();
	triggers_->tick();
	overlays_->tick();
	for (const auto &in : inputs_)
		in->tickScan();
	for (const auto &in : inputs_)
		if (Switcher *m = in->mixer()) {
			m->tick();
			if (Overlays *o = in->mixOverlays(false))
				o->tick();
		}
	for (const auto &in : inputs_) // NDI 카메라의 빨간 불 · 초록 불
		if (in->kind() == Input::Kind::Ndi) {
			bool air = switcher_->program() == in.get();
			for (int i = 0; i < Overlays::kCount && !air; ++i)
				air = overlays_->input(i) == in.get();
			ndi::setTally(in->content(), air, switcher_->preview() == in.get());
		}
	picture::setPreviewSource(switcher_->preview() ? switcher_->preview()->source() : nullptr);
}

void Studio::runInputAction(Input *input, const std::string &action)
{
	if (!input)
		return;
	if (action == "preview" && !direct_)
		switcher_->setPreview(input);
	else if (action == "cut")
		switcher_->sendToProgram(input, Switcher::Effect::Cut);
	else if (action == "transition" || action == "preview") // 첫 전환 단추
		switcher_->sendToProgram(input, switcher_->slot(0).effect, switcher_->slot(0).ms);
	else if (action == "quickplay")
		switcher_->quickPlay(input);
}

void Studio::setStinger(int i, Input *input, int cutPointMs)
{
	stingerInputs_[size_t(i)] = input;
	Switcher::Stinger s;
	s.cutPointMs = cutPointMs;
	if (input) {
		OBSDataAutoRelease settings = input->settings();
		s.file = obs_data_get_string(settings, "local_file");
	}
	switcher_->setStinger(i, s);
	for (const auto &in : inputs_)
		if (in->mixer())
			in->mixer()->setStinger(i, s);
	notifyEdited();
}

// 영상 입력의 파일이 바뀌었거나 입력이 지워졌을 때
void Studio::syncStingers()
{
	for (int i = 0; i < transitions::kStingerCount; ++i)
		setStinger(i, stingerInputs_[size_t(i)], switcher_->stinger(i).cutPointMs);
}

bool Studio::selectTitlePreset(Input *input, int index)
{
	if (!input || input->kind() != Input::Kind::Template)
		return false;
	OBSDataAutoRelease s = input->settings();
	const std::vector<titles::TextPreset> list = titles::textPresets(s);
	if (index < 0 || index >= int(list.size()))
		return false;
	OBSDataAutoRelease change = obs_data_create();
	// 시작한 카운트다운의 시간은 그대로 둔다
	titles::applyPreset(change, list[size_t(index)],
			    countdown_.currentMs(input) >= 0 ? Countdown::Settings::load(s).key : std::string());
	titles::setCurrentPreset(change, index);
	input->updateSettings(change);
	notifyEdited();
	return true;
}

bool Studio::stepTitlePreset(Input *input, int by)
{
	if (!input || input->kind() != Input::Kind::Template)
		return false;
	OBSDataAutoRelease s = input->settings();
	const int count = int(titles::textPresets(s).size()), now = titles::currentPreset(s);
	if (count == 0)
		return false;
	if (now < 0 || now >= count)
		return selectTitlePreset(input, by > 0 ? 0 : count - 1);
	return selectTitlePreset(input, ((now + by) % count + count) % count);
}

void Studio::notifyEdited()
{
	if (onInputEdited)
		onInputEdited();
}

void Studio::setInputLook(Input *input, const Look &look)
{
	if (!input || input->look() == look)
		return;
	input->setLook(look);
	notifyEdited();
}

void Studio::setInputKey(Input *input, Input *key)
{
	if (!input || input->keyInput() == key)
		return;
	input->setKeyInput(key);
	notifyEdited();
}

void Studio::setInputPosition(Input *input, const Placement &p)
{
	if (!input || input->position() == p)
		return;
	input->setPosition(p);
	notifyEdited();
}

bool Studio::setInputLayer(Input *input, int i, const Layer &layer)
{
	if (!input || input->layer(i) == layer)
		return true;
	const bool ok = input->setLayer(i, layer);
	notifyEdited();
	return ok;
}

void Studio::changeSettings(Input *input, obs_data_t *change)
{
	if (!input)
		return;
	input->updateSettings(change);
	notifyEdited();
}

void Studio::setInputOptions(Input *input, const InputOptions &options)
{
	if (!input || input->options() == options)
		return;
	input->setOptions(options);
	notifyEdited();
}

void Studio::setInputTriggers(Input *input, std::vector<Triggers::Trigger> triggers)
{
	if (!input)
		return;
	triggers_->set(input, std::move(triggers));
	notifyEdited();
}

void Studio::copyInputSettings(const Input *from, Input *to, bool triggers, bool layers, bool colour, bool effects)
{
	if (!from || !to || from == to)
		return;
	if (triggers)
		triggers_->set(to, triggers_->of(from));
	if (layers)
		for (int i = 0; i < picture::kLayerCount; ++i)
			to->setLayer(i, from->layer(i));
	Look look = to->look();
	if (colour) {
		const auto keep = look.effects;
		look = from->look();
		look.effects = keep;
		to->setKeyInput(from->keyInput());
	}
	if (effects)
		look.effects = from->look().effects;
	to->setLook(look);
	notifyEdited();
}

Input *Studio::createVirtual(Input *of)
{
	if (!of || !of->hasVideo())
		return nullptr;
	Input *in = createInput(Input::Kind::Virtual, of->name() + " - Virtual");
	if (!in)
		return nullptr;
	in->setVirtualOf(of);
	in->setPosition(of->position());
	in->setColorTag(of->colorTag());
	copyInputSettings(of, in, true, true, true, true);
	notifyInputs();
	return in;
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
	audio_->apply(input); // 버스 보내기 볼륨도 페이더를 따른다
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
	if (!audio_->isSyncAuto() && audio_->syncOffsetMs() == ms)
		return;
	audio_->setSyncOffsetMs(ms);
	notifyAudio();
}

void Studio::setAudioSyncAuto()
{
	if (audio_->isSyncAuto())
		return;
	audio_->setSyncAuto();
	notifyAudio();
}

void Studio::frameRateChanged()
{
	if (audio_->isSyncAuto())
		audio_->setSyncAuto();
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

void Studio::setBusToMaster(int bus, bool on)
{
	if (bus < 1 || bus >= AudioMixer::kBusCount || audio_->busToMaster(bus) == on)
		return;
	audio_->setBusToMaster(bus, on);
	notifyAudio();
}

void Studio::setBusOptions(int bus, const AudioOptions &options)
{
	audio_->setBusOptions(bus, options);
	notifyAudio();
}

void Studio::pluginsChanged()
{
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

// ---------------------------------------------------------------- 앱 전체 송출 설정 (D-110)

namespace {
std::string streamConfigPath()
{
	return logging::configDir() + "/streaming.json";
}
bool hasChannels(const std::vector<Outputs::Profile> &profiles)
{
	for (const Outputs::Profile &p : profiles)
		if (!p.channels.empty())
			return true;
	return false;
}
} // namespace

void Studio::loadStreamConfig()
{
	OBSDataAutoRelease d = obs_data_create_from_json_file(streamConfigPath().c_str());
	if (!d || outputs_->isStreaming())
		return;
	readStreamProfiles(d, *outputs_);
	streamConfigLoaded_ = hasChannels(outputs_->profilesSnapshot());
	OBSDataAutoRelease again = obs_data_create();
	writeStreamProfiles(again, *outputs_);
	streamConfigSaved_ = obs_data_get_json(again);
	blog(LOG_INFO, "[studio] 송출 설정 불러옴 (%s)", streamConfigLoaded_ ? "목적지 있음" : "목적지 없음");
}

void Studio::saveStreamConfig()
{
	OBSDataAutoRelease d = obs_data_create();
	writeStreamProfiles(d, *outputs_);
	const std::string json = obs_data_get_json(d);
	if (json == streamConfigSaved_)
		return;
	// 처음 쓰는데 목적지가 하나도 없으면 아직 쓰지 않는다 (예전 프로젝트에서 목적지를 옮겨 올 기회를 남김)
	if (streamConfigSaved_.empty() && !hasChannels(outputs_->profilesSnapshot()))
		return;
	if (obs_data_save_json_safe(d, streamConfigPath().c_str(), "tmp", "bak")) {
		streamConfigSaved_ = json;
		streamConfigLoaded_ = streamConfigLoaded_ || hasChannels(outputs_->profilesSnapshot());
	}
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
		obs_data_set_string(item, "iso_folder", in->isoFolder().c_str());
		obs_data_set_bool(item, "collapsed", in->isCollapsed());
		obs_data_set_string(item, "color", Input::colorTagKey(in->colorTag()).c_str());
		obs_data_set_double(item, "volume", in->volume());
		obs_data_set_bool(item, "muted", in->isMuted());
		obs_data_set_double(item, "balance", in->balance());
		{
			// 오디오 설정 창 (D-055)
			input_audio::save(item, in->audioOptions());
			if (const PluginChain *p = in->plugins())
				p->save(item);
		}
		{
			// 화면 처리 · 트리거 (D-064)
			OBSDataAutoRelease look = in->look().save();
			obs_data_set_obj(item, "look", look);
			obs_data_set_int(item, "key_input", numberOf(in->keyInput()));
			obs_data_set_int(item, "virtual_of", numberOf(in->virtualOf()));
			if (const Switcher *m = in->mixer()) {
				OBSDataAutoRelease d = obs_data_create();
				obs_data_set_int(d, "preview", numberOf(m->preview()));
				obs_data_set_int(d, "output", numberOf(m->incoming() ? m->incoming() : m->program()));
				obs_data_set_int(d, "effect", int(m->slot(0).effect));
				obs_data_set_int(d, "ms", m->slot(0).ms);
				obs_data_set_bool(d, "output_only", in->isOutputOnly());
				OBSDataArrayAutoRelease overlays = obs_data_array_create();
				const Overlays *o = in->mixOverlays(false);
				for (int i = 0; o && i < Overlays::kCount; ++i) {
					OBSDataAutoRelease v = obs_data_create();
					obs_data_set_int(v, "input", numberOf(o->input(i)));
					obs_data_array_push_back(overlays, v);
				}
				obs_data_set_array(d, "overlays", overlays);
				obs_data_set_obj(item, "mix", d);
			}
			OBSDataAutoRelease pos = obs_data_create();
			in->position().save(pos);
			obs_data_set_obj(item, "position", pos);
			OBSDataArrayAutoRelease layers = obs_data_array_create();
			for (int i = 0; i < picture::kLayerCount; ++i) {
				const Layer &l = in->layer(i);
				OBSDataAutoRelease d = obs_data_create();
				obs_data_set_int(d, "input", numberOf(l.input));
				obs_data_set_bool(d, "on", l.on);
				l.place.save(d);
				obs_data_set_int(d, "border_colour", l.border.colour);
				obs_data_set_double(d, "border_thickness", l.border.thickness);
				obs_data_set_double(d, "border_radius", l.border.radius);
				obs_data_array_push_back(layers, d);
			}
			obs_data_set_array(item, "layers", layers);
			const InputOptions &o = in->options();
			obs_data_set_string(item, "click_action", o.clickAction.c_str());
			obs_data_set_string(item, "go_action", o.goAction.c_str());
			obs_data_set_string(item, "aspect_ratio", o.aspect.c_str());
			obs_data_set_bool(item, "auto_play", o.autoPlay);
			obs_data_set_bool(item, "auto_restart", o.autoRestart);
			obs_data_set_bool(item, "auto_pause", o.autoPause);
			obs_data_set_int(item, "delay_frames", o.delayFrames);
			OBSDataArrayAutoRelease triggers = obs_data_array_create();
			for (const Triggers::Trigger &t : triggers_->of(in.get())) {
				OBSDataAutoRelease d = obs_data_create();
				obs_data_set_string(d, "event", Triggers::eventLabel(t.event));
				obs_data_set_int(d, "time_ms", t.timeMs);
				obs_data_set_int(d, "delay_ms", t.delayMs);
				obs_data_set_string(d, "action", Macros::info(t.step.action).id);
				obs_data_set_int(d, "input", numberOf(t.step.input));
				obs_data_set_int(d, "value", t.step.value);
				saveMix(d, t.step);
				obs_data_array_push_back(triggers, d);
			}
			obs_data_set_array(item, "triggers", triggers);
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
	for (int i = 0; i < Input::kColorTagCount; ++i) {
		const Category &c = categories_[size_t(i)];
		if (i >= Input::kBuiltInTags && c == Category())
			continue;
		OBSDataAutoRelease item = obs_data_create();
		obs_data_set_string(item, "color", Input::colorTagKey(Input::ColorTag(i)).c_str());
		obs_data_set_string(item, "label", c.label.c_str());
		if (i >= Input::kBuiltInTags) {
			obs_data_set_int(item, "rgb", c.colour);
			obs_data_set_bool(item, "on", c.on);
		}
		obs_data_array_push_back(categories, item);
	}
	obs_data_set_array(root, "categories", categories);

	obs_data_set_int(root, "program", numberOf(switcher_->program()));
	obs_data_set_int(root, "preview", numberOf(switcher_->preview()));

	OBSDataArrayAutoRelease overlays = obs_data_array_create();
	for (int i = 0; i < Overlays::kCount; ++i) {
		OBSDataAutoRelease item = obs_data_create();
		obs_data_set_int(item, "input", numberOf(overlays_->input(i)));
		OBSDataAutoRelease settings = overlays_->settings(i).save();
		obs_data_set_obj(item, "settings", settings);
		obs_data_array_push_back(overlays, item);
	}
	obs_data_set_array(root, "overlays", overlays);

	// 플레이리스트 (입력은 번호로)
	OBSDataAutoRelease playlist = obs_data_create();
	OBSDataArrayAutoRelease lists = obs_data_array_create();
	for (const Playlist::List &l : playlist_->lists()) {
		OBSDataAutoRelease list = obs_data_create();
		obs_data_set_string(list, "name", l.name.c_str());
		obs_data_set_bool(list, "loop", l.loop);
		obs_data_set_bool(list, "from_selected", l.fromSelected);
		obs_data_set_bool(list, "clear_overlays", l.clearOverlays);
		obs_data_set_bool(list, "manual", l.manual);
		OBSDataArrayAutoRelease entries = obs_data_array_create();
		for (const Playlist::Entry &e : l.entries) {
			OBSDataAutoRelease item = obs_data_create();
			obs_data_set_int(item, "input", numberOf(e.input));
			obs_data_set_bool(item, "until_end", e.untilEnd);
			obs_data_set_int(item, "duration_ms", e.durationMs);
			obs_data_set_int(item, "effect", int(e.effect));
			obs_data_set_int(item, "transition_ms", e.transitionMs);
			obs_data_set_int(item, "start_ms", e.startMs);
			obs_data_set_int(item, "overlay", e.overlay);
			obs_data_array_push_back(entries, item);
		}
		obs_data_set_array(list, "entries", entries);
		obs_data_array_push_back(lists, list);
	}
	obs_data_set_array(playlist, "lists", lists);
	obs_data_set_int(playlist, "active", playlist_->activeList());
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
			saveMix(step, s);
			obs_data_array_push_back(steps, step);
		}
		obs_data_set_array(item, "steps", steps);
		obs_data_array_push_back(macros, item);
	}
	obs_data_set_array(root, "macros", macros);

	OBSDataAutoRelease transition = obs_data_create();
	obs_data_set_int(transition, "duration_ms", switcher_->durationMs());
	OBSDataArrayAutoRelease slotList = obs_data_array_create();
	for (int i = 0; i < Switcher::kSlotCount; ++i) {
		OBSDataAutoRelease d = obs_data_create();
		obs_data_set_int(d, "effect", int(switcher_->slot(i).effect));
		obs_data_set_int(d, "ms", switcher_->slot(i).ms);
		obs_data_array_push_back(slotList, d);
	}
	obs_data_set_array(transition, "buttons", slotList);
	obs_data_set_int(transition, "quick_effect", int(switcher_->quickSlot().effect));
	obs_data_set_int(transition, "quick_ms", switcher_->quickSlot().ms);
	obs_data_set_int(transition, "ftb_ms", switcher_->fadeToBlackMs());
	OBSDataArrayAutoRelease stingers = obs_data_array_create();
	for (int i = 0; i < transitions::kStingerCount; ++i) {
		OBSDataAutoRelease d = obs_data_create();
		obs_data_set_int(d, "input", numberOf(stingerInputs_[size_t(i)]));
		obs_data_set_int(d, "cut_ms", switcher_->stinger(i).cutPointMs);
		obs_data_array_push_back(stingers, d);
	}
	obs_data_set_array(transition, "stingers", stingers);
	obs_data_set_obj(root, "transition", transition);

	OBSDataAutoRelease audio = obs_data_create();
	obs_data_set_double(audio, "master_volume", audio_->masterVolume());
	obs_data_set_bool(audio, "master_muted", audio_->isMasterMuted());
	obs_data_set_int(audio, "sync_offset_ms", audio_->syncOffsetMs());
	obs_data_set_bool(audio, "sync_auto", audio_->isSyncAuto());
	// 버스 오디오 설정 (D-072)
	for (int bus = 0; bus < AudioMixer::kBusCount; ++bus) {
		OBSDataAutoRelease d = obs_data_create();
		input_audio::save(d, audio_->busOptions(bus));
		audio_->busPlugins(bus).save(d);
		obs_data_set_obj(audio, busKey(bus, "_options").c_str(), d);
		if (bus > 0) {
			obs_data_set_double(audio, busKey(bus, "_volume").c_str(), audio_->busVolume(bus));
			obs_data_set_bool(audio, busKey(bus, "_to_master").c_str(), audio_->busToMaster(bus));
		}
	}
	obs_data_set_obj(root, "audio", audio);

	// 녹화·송출 설정 (스트림 키는 넣지 않는다: 키체인에 채널 ID로 보관)
	OBSDataAutoRelease outputs = obs_data_create();
	writeStreamProfiles(outputs, *outputs_);
	obs_data_set_string(outputs, "record_folder", outputs_->recordSettings().folder.c_str());
	obs_data_set_string(outputs, "record_format", outputs_->recordSettings().format.c_str());
	const Outputs::RecordSettings &rec = outputs_->recordSettings();
	obs_data_set_int(outputs, "record_quality", rec.quality);
	obs_data_set_string(outputs, "record_name", rec.name.c_str());
	obs_data_set_string(outputs, "record_codec", rec.codec.c_str());
	obs_data_set_int(outputs, "record_bitrate", rec.bitrate);
	obs_data_set_bool(outputs, "record_hardware", rec.hardware);
	obs_data_set_int(outputs, "record_audio_track", rec.audioTrack);
	obs_data_set_int(outputs, "record_audio_bitrate", rec.audioBitrate);
	obs_data_set_int(outputs, "record_split_minutes", rec.splitMinutes);
	obs_data_set_bool(outputs, "record_wav", rec.wav);
	obs_data_set_string(outputs, "record_feed", rec.feed.c_str()); // D-118
	const Outputs::IsoSettings &iso = outputs_->isoSettings();
	OBSDataAutoRelease multi = obs_data_create();
	obs_data_set_string(multi, "format", iso.format.c_str());
	obs_data_set_int(multi, "audio", iso.audio);
	obs_data_set_int(multi, "split_minutes", iso.splitMinutes);
	obs_data_set_string(multi, "folder", iso.folder.c_str());
	obs_data_set_bool(multi, "wav", iso.wav);
	obs_data_set_bool(multi, "output", iso.output);
	obs_data_set_string(multi, "output_folder", iso.outputFolder.c_str());
	obs_data_set_obj(outputs, "multicorder", multi);
	obs_data_set_obj(root, "outputs", outputs);

	// 세로 화면 (D-113)
	OBSDataAutoRelease vertical = obs_data_create();
	vertical_->save(vertical);
	obs_data_set_obj(root, "vertical", vertical);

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
	obs_data_set_string(external, "fullscreen_source", ExternalOutputs::sourceKey(es.fullscreenSource));
	obs_data_set_int(external, "fullscreen_input", numberOf(es.fullscreenInput));
	// 없음 = 본 출력, 입력 번호, -1 = 지워진 입력
	const auto saveFrom = [&](obs_data_t *d, const char *key, const ExternalOutputs::From &from) {
		if (from.onInput)
			obs_data_set_int(d, key, from.input ? from.input->number() : -1);
		if (from.clean) // 클린 (D-118)
			obs_data_set_bool(d, (std::string(key) + "_clean").c_str(), true);
	};
	saveFrom(external, "decklink_input", es.deckLinkFrom);
	saveFrom(external, "ndi_input", es.ndiFrom);
	// 두 번째 DeckLink (D-118)
	OBSDataAutoRelease dl2 = obs_data_create();
	obs_data_set_bool(dl2, "enabled", es.deckLink2.enabled);
	obs_data_set_string(dl2, "device_hash", es.deckLink2.deviceHash.c_str());
	obs_data_set_string(dl2, "device_name", es.deckLink2.deviceName.c_str());
	obs_data_set_int(dl2, "mode_id", es.deckLink2.modeId);
	obs_data_set_string(dl2, "mode_name", es.deckLink2.modeName.c_str());
	obs_data_set_int(dl2, "keyer", es.deckLink2.keyer);
	saveFrom(dl2, "input", es.deckLink2.from);
	obs_data_set_obj(external, "decklink2", dl2);
	obs_data_set_obj(root, "external", external);

	OBSDataArrayAutoRelease multiViews = obs_data_array_create();
	for (const multiview::Settings &s : multiViews_)
		obs_data_array_push_back(multiViews, s.save());
	obs_data_set_array(root, "multiviews", multiViews);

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

	const auto loadMix = [this](obs_data_t *d, const Macros::ActionInfo &info, Macros::Step &s) {
		const int number = int(obs_data_get_int(d, "mix"));
		s.onMix = info.mix && number != 0;
		s.mix = s.onMix ? inputByNumber(number) : nullptr;
		if (s.mix && !s.mix->mixer())
			s.mix = nullptr;
	};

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
		prepareMix(input.get());
		input->setFavorite(obs_data_get_bool(item, "favorite"));
		// 개별 녹화 대상 (D-048). 예전 프로젝트에는 없으므로 종류별 기본값
		obs_data_set_default_bool(item, "iso", Input::defaultIso(kind));
		input->setIso(obs_data_get_bool(item, "iso"));
		input->setIsoFolder(obs_data_get_string(item, "iso_folder"));
		input->setCollapsed(obs_data_get_bool(item, "collapsed"));
		input->setColorTag(Input::colorTagFromKey(obs_data_get_string(item, "color")));
		obs_data_set_default_double(item, "volume", 1.0);
		input->setVolume(float(obs_data_get_double(item, "volume")));
		input->setMuted(obs_data_get_bool(item, "muted"));
		obs_data_set_default_double(item, "balance", 0.5);
		input->setBalance(float(obs_data_get_double(item, "balance")));
		{
			input->setAudioOptions(input_audio::load(item));
			if (PluginChain *p = input->plugins())
				p->load(item);
		}
		{
			InputOptions o;
			obs_data_set_default_string(item, "click_action", o.clickAction.c_str());
			obs_data_set_default_string(item, "go_action", o.goAction.c_str());
			obs_data_set_default_bool(item, "auto_play", o.autoPlay);
			obs_data_set_default_bool(item, "auto_pause", o.autoPause);
			o.clickAction = obs_data_get_string(item, "click_action");
			o.goAction = obs_data_get_string(item, "go_action");
			o.aspect = obs_data_get_string(item, "aspect_ratio");
			o.autoPlay = obs_data_get_bool(item, "auto_play");
			o.autoRestart = obs_data_get_bool(item, "auto_restart");
			o.autoPause = obs_data_get_bool(item, "auto_pause");
			o.delayFrames = std::clamp(int(obs_data_get_int(item, "delay_frames")), 0, InputOptions::kMaxDelayFrames);
			input->setOptions(o);
			OBSDataAutoRelease look = obs_data_get_obj(item, "look");
			input->setLook(Look::load(look));
			OBSDataAutoRelease pos = obs_data_get_obj(item, "position");
			input->setPosition(Placement::load(pos));
		}
		obs_data_set_default_bool(item, "afv", Input::defaultAfv(kind));
		input->setAfv(obs_data_get_bool(item, "afv"));
		obs_data_set_default_int(item, "buses", Input::BusMaster);
		input->setBuses(uint32_t(obs_data_get_int(item, "buses")));
		audio_->addInput(input.get());
		inputs_.push_back(std::move(input));
	}
	// 다른 입력을 가리키는 설정은 입력을 모두 만든 뒤에 (파일의 번호로 찾는다)
	for (size_t i = 0; i < count; ++i) {
		OBSDataAutoRelease item = obs_data_array_item(inputs, i);
		Input *in = inputByNumber(int(obs_data_get_int(item, "number")));
		if (!in)
			continue;
		if (Input *of = inputByNumber(int(obs_data_get_int(item, "virtual_of"))))
			in->setVirtualOf(of);
		in->setKeyInput(inputByNumber(int(obs_data_get_int(item, "key_input"))));
		OBSDataArrayAutoRelease layers = obs_data_get_array(item, "layers");
		for (size_t k = 0; layers && k < obs_data_array_count(layers) && k < size_t(picture::kLayerCount); ++k) {
			OBSDataAutoRelease d = obs_data_array_item(layers, k);
			Layer l;
			l.input = inputByNumber(int(obs_data_get_int(d, "input")));
			l.on = obs_data_get_bool(d, "on");
			l.place = Placement::load(d);
			l.border.colour = uint32_t(obs_data_get_int(d, "border_colour"));
			l.border.thickness = float(obs_data_get_double(d, "border_thickness"));
			l.border.radius = float(obs_data_get_double(d, "border_radius"));
			in->setLayer(int(k), l);
		}
		std::vector<Triggers::Trigger> list;
		OBSDataArrayAutoRelease triggers = obs_data_get_array(item, "triggers");
		for (size_t k = 0; triggers && k < obs_data_array_count(triggers); ++k) {
			OBSDataAutoRelease d = obs_data_array_item(triggers, k);
			Triggers::Trigger t;
			const Macros::ActionInfo *info = Macros::find(obs_data_get_string(d, "action"));
			if (!info || !Triggers::eventFromLabel(obs_data_get_string(d, "event"), t.event))
				continue;
			t.timeMs = int(obs_data_get_int(d, "time_ms"));
			t.delayMs = std::clamp(int(obs_data_get_int(d, "delay_ms")), 0, Triggers::kMaxDelayMs);
			t.step.action = info->action;
			t.step.input = inputByNumber(int(obs_data_get_int(d, "input")));
			t.step.value = int(obs_data_get_int(d, "value"));
			loadMix(d, *info, t.step);
			list.push_back(t);
		}
		triggers_->set(in, std::move(list));
	}

	// Mix의 화면은 레이어 · 가상 입력을 모두 이은 뒤에 (서로 물리는지 볼 수 있게)
	for (size_t i = 0; i < count; ++i) {
		OBSDataAutoRelease item = obs_data_array_item(inputs, i);
		Input *in = inputByNumber(int(obs_data_get_int(item, "number")));
		OBSDataAutoRelease d = obs_data_get_obj(item, "mix");
		if (!in || !in->mixer() || !d)
			continue;
		const Switcher::Slot slot{transitions::fromInt(obs_data_get_int(d, "effect")),
					  std::clamp(int(obs_data_get_int(d, "ms")), 1, 60000)};
		in->mixer()->setDurationMs(slot.ms);
		in->mixer()->setSlot(0, slot);
		in->setOutputOnly(obs_data_get_bool(d, "output_only"));
		Input *output = inputByNumber(int(obs_data_get_int(d, "output")));
		in->mixer()->restore(output != in && !in->mixer()->wouldLoop(output) ? output : nullptr,
				     inputByNumber(int(obs_data_get_int(d, "preview"))));
	}

	OBSDataArrayAutoRelease categories = obs_data_get_array(root, "categories");
	for (size_t i = 0; categories && i < obs_data_array_count(categories); ++i) {
		OBSDataAutoRelease item = obs_data_array_item(categories, i);
		const std::string key = obs_data_get_string(item, "color");
		const Input::ColorTag tag = Input::colorTagFromKey(key.c_str());
		if (tag == Input::ColorTag::None && !key.empty())
			continue;
		categories_[size_t(tag)] = {obs_data_get_string(item, "label"), uint32_t(obs_data_get_int(item, "rgb")) & 0xffffff,
					    obs_data_get_bool(item, "on")};
	}
	for (const auto &in : inputs_)
		if (!categoryUsed(in->colorTag()))
			in->setColorTag(Input::ColorTag::None);

	std::sort(inputs_.begin(), inputs_.end(),
		  [](const std::unique_ptr<Input> &a, const std::unique_ptr<Input> &b) { return a->number() < b->number(); });
	// 파일의 번호 기준으로 프로그램·프리뷰·오버레이를 찾은 뒤 마지막에 번호를 1부터 다시 매긴다

	OBSDataAutoRelease audio = obs_data_get_obj(root, "audio");
	if (audio) {
		obs_data_set_default_double(audio, "master_volume", 1.0);
		audio_->setMasterVolume(float(obs_data_get_double(audio, "master_volume")));
		audio_->setMasterMuted(obs_data_get_bool(audio, "master_muted"));
		// 자동이 없던 파일: 예전 기본값 70이면 자동, 직접 바꾼 값이면 그대로 (D-093)
		const int sync = int(obs_data_get_int(audio, "sync_offset_ms"));
		obs_data_set_default_bool(audio, "sync_auto", !obs_data_has_user_value(audio, "sync_offset_ms") || sync == 70);
		if (obs_data_get_bool(audio, "sync_auto"))
			audio_->setSyncAuto();
		else
			audio_->setSyncOffsetMs(sync);
		for (int bus = 0; bus < AudioMixer::kBusCount; ++bus) {
			if (bus > 0) {
				const std::string volume = busKey(bus, "_volume");
				obs_data_set_default_double(audio, volume.c_str(), 1.0);
				audio_->setBusVolume(bus, float(obs_data_get_double(audio, volume.c_str())));
				audio_->setBusToMaster(bus, obs_data_get_bool(audio, busKey(bus, "_to_master").c_str()));
			}
			OBSDataAutoRelease d = obs_data_get_obj(audio, busKey(bus, "_options").c_str());
			audio_->setBusOptions(bus, d ? input_audio::load(d) : AudioOptions());
			if (d)
				audio_->busPlugins(bus).load(d);
		}
	}

	// 송출 설정이 없는 파일(4단계 이전)이면 지금 채널을 그대로 둔다
	{
		OBSDataAutoRelease vertical = obs_data_get_obj(root, "vertical");
		vertical_->load(vertical); // 없으면 기본 (끔)
	}
	OBSDataAutoRelease outputs = obs_data_get_obj(root, "outputs");
	if (outputs && !outputs_->isStreaming()) {
		if (!streamConfigLoaded_) // 앱 전체 송출 설정(streaming.json)이 있으면 프로젝트 것은 쓰지 않는다 (vMix처럼, D-110)
			readStreamProfiles(outputs, *outputs_);
		Outputs::RecordSettings rs;
		obs_data_set_default_string(outputs, "record_format", rs.format.c_str());
		obs_data_set_default_int(outputs, "record_quality", rs.quality);
		rs.folder = obs_data_get_string(outputs, "record_folder");
		rs.format = obs_data_get_string(outputs, "record_format");
		rs.quality = int(obs_data_get_int(outputs, "record_quality"));
		obs_data_set_default_string(outputs, "record_name", rs.name.c_str());
		obs_data_set_default_string(outputs, "record_codec", rs.codec.c_str());
		obs_data_set_default_bool(outputs, "record_hardware", rs.hardware);
		obs_data_set_default_int(outputs, "record_audio_bitrate", rs.audioBitrate);
		rs.name = obs_data_get_string(outputs, "record_name");
		rs.codec = obs_data_get_string(outputs, "record_codec");
		rs.bitrate = int(obs_data_get_int(outputs, "record_bitrate"));
		rs.hardware = obs_data_get_bool(outputs, "record_hardware");
		rs.audioTrack = int(obs_data_get_int(outputs, "record_audio_track"));
		rs.audioBitrate = int(obs_data_get_int(outputs, "record_audio_bitrate"));
		rs.splitMinutes = int(obs_data_get_int(outputs, "record_split_minutes"));
		rs.wav = obs_data_get_bool(outputs, "record_wav");
		obs_data_set_default_string(outputs, "record_feed", rs.feed.c_str());
		rs.feed = obs_data_get_string(outputs, "record_feed");
		outputs_->setRecordSettings(rs);
		Outputs::IsoSettings is;
		if (OBSDataAutoRelease multi = obs_data_get_obj(outputs, "multicorder"); multi) {
			is.format = obs_data_get_string(multi, "format");
			is.audio = int(obs_data_get_int(multi, "audio"));
			is.splitMinutes = int(obs_data_get_int(multi, "split_minutes"));
			is.folder = obs_data_get_string(multi, "folder");
			is.wav = obs_data_get_bool(multi, "wav");
			is.output = obs_data_get_bool(multi, "output");
			is.outputFolder = obs_data_get_string(multi, "output_folder");
		} else {
			// 0.7.0까지는 녹화 설정을 함께 썼다
			is.format = rs.format;
			is.audio = rs.audioTrack;
			is.splitMinutes = rs.splitMinutes;
		}
		outputs_->setIsoSettings(is);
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
		es.fullscreenSource = ExternalOutputs::sourceFromKey(obs_data_get_string(external, "fullscreen_source"));
		es.fullscreenInput = inputByNumber(int(obs_data_get_int(external, "fullscreen_input")));
		const auto loadFrom = [&](obs_data_t *d, const char *key) {
			const int number = int(obs_data_get_int(d, key));
			return ExternalOutputs::From{number != 0, inputByNumber(number),
						     number == 0 && obs_data_get_bool(d, (std::string(key) + "_clean").c_str())};
		};
		es.deckLinkFrom = loadFrom(external, "decklink_input");
		es.ndiFrom = loadFrom(external, "ndi_input");
		if (OBSDataAutoRelease dl2 = obs_data_get_obj(external, "decklink2"); dl2) {
			obs_data_set_default_int(dl2, "mode_id", -1);
			es.deckLink2.enabled = obs_data_get_bool(dl2, "enabled");
			es.deckLink2.deviceHash = obs_data_get_string(dl2, "device_hash");
			es.deckLink2.deviceName = obs_data_get_string(dl2, "device_name");
			es.deckLink2.modeId = obs_data_get_int(dl2, "mode_id");
			es.deckLink2.modeName = obs_data_get_string(dl2, "mode_name");
			es.deckLink2.keyer = int(obs_data_get_int(dl2, "keyer"));
			es.deckLink2.from = loadFrom(dl2, "input");
		}
		external_->setSettings(es);
	}
	// 없으면(예전 프로젝트) 기본 배치
	OBSDataArrayAutoRelease multiViews = obs_data_get_array(root, "multiviews");
	for (size_t i = 0; i < multiViews_.size(); ++i) {
		OBSDataAutoRelease d = i < obs_data_array_count(multiViews) ? obs_data_array_item(multiViews, i) : nullptr;
		multiViews_[i] = multiview::Settings::load(d);
	}

	OBSDataAutoRelease transition = obs_data_get_obj(root, "transition");
	if (transition) {
		obs_data_set_default_int(transition, "duration_ms", switcher_->durationMs());
		switcher_->setDurationMs(int(obs_data_get_int(transition, "duration_ms")));
		obs_data_set_default_int(transition, "quick_effect", int(Switcher::Effect::Fade));
		obs_data_set_default_int(transition, "quick_ms", 500);
		obs_data_set_default_int(transition, "ftb_ms", 500);
		switcher_->setQuickSlot({transitions::fromInt(obs_data_get_int(transition, "quick_effect")),
					 std::clamp(int(obs_data_get_int(transition, "quick_ms")), 1, 60000)});
		switcher_->setFadeToBlackMs(std::clamp(int(obs_data_get_int(transition, "ftb_ms")), 1, 60000));
		OBSDataArrayAutoRelease stingers = obs_data_get_array(transition, "stingers");
		for (size_t i = 0; stingers && i < obs_data_array_count(stingers) && i < size_t(transitions::kStingerCount); ++i) {
			OBSDataAutoRelease d = obs_data_array_item(stingers, i);
			setStinger(int(i), inputByNumber(int(obs_data_get_int(d, "input"))), int(obs_data_get_int(d, "cut_ms")));
		}
	}
	// 전환 단추 4개. 예전 파일에는 없으므로 기본값으로
	const Switcher::Slot defaults[] = {{Switcher::Effect::Fade, 500}, {Switcher::Effect::Merge, 1000},
					   {Switcher::Effect::Wipe, 1000}, {Switcher::Effect::CubeZoom, 1000}};
	OBSDataArrayAutoRelease slotList = transition ? obs_data_get_array(transition, "buttons") : nullptr;
	for (int i = 0; i < Switcher::kSlotCount; ++i) {
		Switcher::Slot slot = defaults[i];
		if (slotList && size_t(i) < obs_data_array_count(slotList)) {
			OBSDataAutoRelease d = obs_data_array_item(slotList, size_t(i));
			slot = {transitions::fromInt(obs_data_get_int(d, "effect")), std::clamp(int(obs_data_get_int(d, "ms")), 1, 60000)};
		}
		switcher_->setSlot(i, slot);
	}

	switcher_->restore(inputByNumber(int(obs_data_get_int(root, "program"))),
			   inputByNumber(int(obs_data_get_int(root, "preview"))));

	OBSDataArrayAutoRelease overlays = obs_data_get_array(root, "overlays");
	for (size_t i = 0; overlays && i < obs_data_array_count(overlays) && i < size_t(Overlays::kCount); ++i) {
		OBSDataAutoRelease item = obs_data_array_item(overlays, i);
		OBSDataAutoRelease settings = obs_data_get_obj(item, "settings");
		overlays_->setSettings(int(i), Overlays::Settings::load(settings));
		if (Input *in = inputByNumber(int(obs_data_get_int(item, "input"))))
			overlays_->show(int(i), in, false);
	}

	// 플레이리스트: 파일의 번호로 입력을 찾은 뒤(번호를 다시 매기기 전) 항목을 만든다
	OBSDataAutoRelease playlist = obs_data_get_obj(root, "playlist");
	std::vector<Playlist::List> playLists;
	const auto loadList = [this, &playLists](obs_data_t *list) {
		Playlist::List l;
		if (const char *name = obs_data_get_string(list, "name"); name && *name)
			l.name = name;
		l.loop = obs_data_get_bool(list, "loop");
		l.fromSelected = obs_data_get_bool(list, "from_selected");
		l.clearOverlays = obs_data_get_bool(list, "clear_overlays");
		l.manual = obs_data_get_bool(list, "manual");
		OBSDataArrayAutoRelease items = obs_data_get_array(list, "entries");
		for (size_t i = 0; items && i < obs_data_array_count(items); ++i) {
			OBSDataAutoRelease item = obs_data_array_item(items, i);
			obs_data_set_default_bool(item, "until_end", true);
			obs_data_set_default_int(item, "duration_ms", 10000);
			obs_data_set_default_int(item, "effect", int(Switcher::Effect::Fade));
			obs_data_set_default_int(item, "transition_ms", 500);
			obs_data_set_default_int(item, "overlay", -1);
			Playlist::Entry e;
			e.input = inputByNumber(int(obs_data_get_int(item, "input")));
			if (!e.input)
				continue;
			e.untilEnd = obs_data_get_bool(item, "until_end");
			e.durationMs = std::max(0, int(obs_data_get_int(item, "duration_ms")));
			e.effect = transitions::fromInt(obs_data_get_int(item, "effect"));
			e.transitionMs = std::clamp(int(obs_data_get_int(item, "transition_ms")), 0, 60000);
			e.startMs = std::max(-1, int(obs_data_get_int(item, "start_ms")));
			e.overlay = std::clamp(int(obs_data_get_int(item, "overlay")), -1, Overlays::kCount - 1);
			l.entries.push_back(e);
		}
		playLists.push_back(std::move(l));
	};
	OBSDataArrayAutoRelease lists = playlist ? obs_data_get_array(playlist, "lists") : nullptr;
	for (size_t i = 0; lists && i < obs_data_array_count(lists); ++i) {
		OBSDataAutoRelease list = obs_data_array_item(lists, i);
		loadList(list);
	}
	if (!lists && playlist)
		loadList(playlist); // 목록이 하나이던 예전 프로젝트
	playlist_->setLists(std::move(playLists), playlist ? int(obs_data_get_int(playlist, "active")) : 0);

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
			loadMix(step, *info, s);
			m.steps.push_back(s);
		}
		macroList.push_back(std::move(m));
	}
	macros_->setMacros(std::move(macroList));

	// Mix의 오버레이 (채널 설정과 Mix의 출력을 모두 읽은 뒤)
	for (size_t i = 0; i < count; ++i) {
		OBSDataAutoRelease item = obs_data_array_item(inputs, i);
		Input *in = inputByNumber(int(obs_data_get_int(item, "number")));
		OBSDataAutoRelease d = obs_data_get_obj(item, "mix");
		OBSDataArrayAutoRelease list = d ? obs_data_get_array(d, "overlays") : nullptr;
		for (size_t k = 0; in && in->mixer() && list && k < obs_data_array_count(list) && k < size_t(Overlays::kCount); ++k) {
			OBSDataAutoRelease v = obs_data_array_item(list, k);
			if (Input *shown = inputByNumber(int(obs_data_get_int(v, "input"))))
				mixOverlays(in)->show(int(k), shown, false);
		}
	}

	renumber();
	blog(LOG_INFO, "[studio] 프로젝트 열기: %s (입력 %zu개, 실패 %zu개)", path.c_str(), inputs_.size(), failed);
	notifyInputs();
	if (failed > 0)
		error = std::to_string(failed) + " input(s) could not be created.";
	return true;
}

} // namespace goyo::core
