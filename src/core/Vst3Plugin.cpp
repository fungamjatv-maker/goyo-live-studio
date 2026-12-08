// SPDX-License-Identifier: GPL-2.0-or-later
// VST3 효과 실행 (D-073). Steinberg VST3 SDK(MIT)의 hosting 코드를 쓴다.
#include "core/AudioPlugins.h"

#include "pluginterfaces/base/funknownimpl.h"
#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/gui/iplugviewcontentscalesupport.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"
#include "pluginterfaces/vst/vstspeaker.h"
#include "public.sdk/source/common/memorystream.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/hosting/module.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"
#include "public.sdk/source/vst/hosting/plugprovider.h"
#include "public.sdk/source/vst/hosting/processdata.h"

#include <algorithm>
#include <cstring>

using namespace Steinberg;

namespace goyo::core::plugins {

namespace {

constexpr int32 kMaxChanges = 4096;

class Host : public Vst::HostApplication {
public:
	tresult PLUGIN_API getName(Vst::String128 name) override
	{
		static const char16_t text[] = u"GOYO LIVE STUDIO";
		std::memcpy(name, text, sizeof(text));
		return kResultTrue;
	}
};

void prepareHost()
{
	static IPtr<Host> host = [] {
		auto h = owned(new Host);
		Vst::PluginContextFactory::instance().setPluginContext(h);
		return h;
	}();
}

VST3::Hosting::Module::Ptr openModule(const std::string &path, std::string &error)
{
	prepareHost();
	// 한 번 연 번들은 프로그램이 끝날 때까지 둔다 (내렸다 올리면 죽는 플러그인이 많다)
	static std::vector<VST3::Hosting::Module::Ptr> opened;
	for (const auto &m : opened)
		if (m->getPath() == path)
			return m;
	auto m = VST3::Hosting::Module::create(path, error);
	if (m)
		opened.push_back(m);
	else if (error.empty())
		error = "Unable to load " + path;
	return m;
}

std::string displayName(const std::string &path)
{
	const size_t slash = path.find_last_of("/\\");
	std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
	if (const size_t dot = name.rfind(".vst3"); dot != std::string::npos)
		name.resize(dot);
	return name;
}

class Vst3Plugin;

// 편집 화면 → 우리: 값 바뀜, 크기 바뀜
class Handler : public U::Implements<U::Directly<Vst::IComponentHandler, IPlugFrame>> {
public:
	explicit Handler(Vst3Plugin *owner) : owner_(owner) {}
	void detach() { owner_ = nullptr; }
	tresult PLUGIN_API beginEdit(Vst::ParamID) override { return kResultOk; }
	tresult PLUGIN_API performEdit(Vst::ParamID id, Vst::ParamValue value) override;
	tresult PLUGIN_API endEdit(Vst::ParamID) override { return kResultOk; }
	tresult PLUGIN_API restartComponent(int32 flags) override;
	tresult PLUGIN_API resizeView(IPlugView *view, ViewRect *size) override;

private:
	Vst3Plugin *owner_;
};

class Vst3Plugin : public AudioPlugin {
public:
	~Vst3Plugin() override
	{
		closeEditor();
		stop();
		if (controller_)
			controller_->setComponentHandler(nullptr);
		if (handler_)
			handler_->detach();
		processor_ = nullptr;
		controller_ = nullptr;
		component_ = nullptr;
		provider_ = nullptr;
	}

	bool open(const std::string &path, const std::string &cid, const std::vector<uint8_t> &state, std::string &error)
	{
		module_ = openModule(path, error);
		if (!module_)
			return false;
		for (const auto &info : module_->getFactory().classInfos())
			if (info.category() == kVstAudioEffectClass && info.ID().toString() == cid) {
				provider_ = owned(new Vst::PlugProvider(module_->getFactory(), info, true));
				break;
			}
		if (!provider_ || !provider_->initialize()) {
			error = "The plugin could not be started.";
			provider_ = nullptr;
			return false;
		}
		component_ = provider_->getComponentPtr();
		controller_ = provider_->getControllerPtr();
		processor_ = U::cast<Vst::IAudioProcessor>(component_);
		if (!component_ || !processor_ || processor_->canProcessSampleSize(Vst::kSample32) != kResultTrue) {
			error = "The plugin does not support 32 bit audio.";
			return false;
		}
		handler_ = owned(new Handler(this));
		if (controller_)
			controller_->setComponentHandler(handler_);
		fromEditor_.setMaxParameters(kMaxChanges);
		toEditor_.setMaxParameters(kMaxChanges);
		rate_ = audio_output_get_sample_rate(obs_get_audio());
		if (!state.empty())
			setState(state);
		if (!start()) {
			error = "The plugin does not support stereo audio at this sample rate.";
			return false;
		}
		return true;
	}

	void process(float *left, float *right, uint32_t n) override
	{
		// 설정을 다시 거는 중이면 이번 블록은 그대로 통과
		std::unique_lock lock(mutex_, std::try_to_lock);
		if (!lock || !running_)
			return;
		Vst::AudioBusBuffers &in = data_.inputs[0];
		Vst::AudioBusBuffers &out = data_.outputs[0];
		for (int32 c = 0; c < in.numChannels; ++c) {
			if (c > 1)
				std::memset(in.channelBuffers32[c], 0, n * sizeof(float));
			else if (in.numChannels == 1) // 모노 플러그인: 좌우를 섞어 넣는다
				for (uint32_t i = 0; i < n; ++i)
					in.channelBuffers32[0][i] = (left[i] + right[i]) * 0.5f;
			else
				std::memcpy(in.channelBuffers32[c], c == 0 ? left : right, n * sizeof(float));
		}
		in.silenceFlags = 0;
		if (!run(int32(n)))
			return;
		std::memcpy(left, out.channelBuffers32[0], n * sizeof(float));
		std::memcpy(right, out.channelBuffers32[out.numChannels > 1 ? 1 : 0], n * sizeof(float));
		processed_ = true;
	}

	// [부품 상태 길이 4바이트][부품 상태][편집기 상태]
	std::vector<uint8_t> state() override
	{
		flush();
		MemoryStream comp, ctrl;
		component_->getState(&comp);
		if (controller_)
			controller_->getState(&ctrl);
		const uint32_t size = uint32_t(comp.getSize());
		std::vector<uint8_t> all(4);
		for (int i = 0; i < 4; ++i)
			all[size_t(i)] = uint8_t(size >> (8 * i));
		all.insert(all.end(), comp.getData(), comp.getData() + comp.getSize());
		all.insert(all.end(), ctrl.getData(), ctrl.getData() + ctrl.getSize());
		return all;
	}

	double latencyMs() const override { return processor_ ? 1000.0 * processor_->getLatencySamples() / rate_ : 0.0; }

	bool openEditor(void *parent, int &width, int &height, bool &resizable, std::function<void(int, int)> onResize) override
	{
		closeEditor();
		if (!controller_)
			return false;
		view_ = owned(controller_->createView(Vst::ViewType::kEditor));
#if defined(__APPLE__)
		const FIDString type = kPlatformTypeNSView;
#elif defined(_WIN32)
		const FIDString type = kPlatformTypeHWND;
#else
		const FIDString type = kPlatformTypeX11EmbedWindowID;
#endif
		if (!view_ || view_->isPlatformTypeSupported(type) != kResultTrue) {
			view_ = nullptr;
			return false;
		}
		onResize_ = std::move(onResize);
		view_->setFrame(handler_);
		ViewRect size;
		view_->getSize(&size);
		width = size.getWidth();
		height = size.getHeight();
		if (view_->attached(parent, type) != kResultTrue) {
			view_->setFrame(nullptr);
			view_ = nullptr;
			return false;
		}
		// 붙은 뒤에야 크기가 정해지는 플러그인도 있다
		if (view_->getSize(&size) == kResultTrue && size.getWidth() > 0) {
			width = size.getWidth();
			height = size.getHeight();
		}
		resizable = view_->canResize() == kResultTrue;
		return true;
	}

	void resizeEditor(int width, int height) override
	{
		if (!view_ || view_->canResize() != kResultTrue)
			return;
		ViewRect size(0, 0, width, height);
		view_->checkSizeConstraint(&size);
		view_->onSize(&size);
	}

	void closeEditor() override
	{
		if (!view_)
			return;
		view_->setFrame(nullptr);
		view_->removed();
		view_ = nullptr;
		onResize_ = nullptr;
	}

	void poll() override
	{
		// 소리가 흐르지 않는 동안(꺼 둠, 멈춘 영상)에도 바꾼 값이 전해지게
		if (!processed_.exchange(false))
			flush();
		if (!controller_)
			return;
		Vst::ParamID id;
		Vst::ParamValue value;
		int32 offset;
		while (toEditor_.getNextChange(id, value, offset))
			controller_->setParamNormalized(id, value);
	}

	// ---- Handler가 부른다 ----
	void edited(Vst::ParamID id, Vst::ParamValue value) { fromEditor_.addChange(id, value, 0); }

	void restart(int32 flags)
	{
		if (!(flags & (Vst::kReloadComponent | Vst::kIoChanged | Vst::kLatencyChanged)))
			return;
		stop();
		start();
	}

	tresult resizeRequested(IPlugView *view, ViewRect *size)
	{
		if (!size || view != view_.get() || !onResize_)
			return kInvalidArgument;
		onResize_(size->getWidth(), size->getHeight());
		view->onSize(size);
		return kResultOk;
	}

private:
	bool start()
	{
		std::lock_guard lock(mutex_);
		if (component_->getBusCount(Vst::kAudio, Vst::kInput) < 1 || component_->getBusCount(Vst::kAudio, Vst::kOutput) < 1)
			return false;
		// 첫 입출력만 스테레오로 쓰고 나머지(사이드체인 등)는 끈다
		std::vector<Vst::SpeakerArrangement> in, out;
		for (int dir = 0; dir < 2; ++dir) {
			auto &list = dir == 0 ? in : out;
			const Vst::BusDirection d = dir == 0 ? Vst::kInput : Vst::kOutput;
			for (int32 i = 0; i < component_->getBusCount(Vst::kAudio, d); ++i) {
				Vst::SpeakerArrangement a = Vst::SpeakerArr::kEmpty;
				processor_->getBusArrangement(d, i, a);
				list.push_back(i == 0 ? Vst::SpeakerArr::kStereo : a);
			}
		}
		processor_->setBusArrangements(in.data(), int32(in.size()), out.data(), int32(out.size())); // 거절하면 원래 모양을 쓴다
		Vst::ProcessSetup setup{Vst::kRealtime, Vst::kSample32, int32(kMaxFrames), double(rate_)};
		if (processor_->setupProcessing(setup) != kResultOk)
			return false;
		for (int dir = 0; dir < 2; ++dir) {
			const Vst::BusDirection d = dir == 0 ? Vst::kInput : Vst::kOutput;
			for (int32 i = 0; i < component_->getBusCount(Vst::kAudio, d); ++i)
				component_->activateBus(Vst::kAudio, d, i, i == 0);
		}
		if (!data_.prepare(*component_, int32(kMaxFrames), Vst::kSample32) || data_.inputs[0].numChannels < 1 ||
		    data_.outputs[0].numChannels < 1)
			return false;
		data_.inputParameterChanges = &inChanges_;
		data_.outputParameterChanges = &outChanges_;
		context_.sampleRate = rate_;
		context_.tempo = 120.0;
		context_.timeSigNumerator = context_.timeSigDenominator = 4;
		context_.state = Vst::ProcessContext::kPlaying | Vst::ProcessContext::kTempoValid | Vst::ProcessContext::kTimeSigValid;
		data_.processContext = &context_;
		const tresult active = component_->setActive(true);
		if (active != kResultOk && active != kNotImplemented)
			return false;
		processor_->setProcessing(true); // kNotImplemented도 정상
		running_ = true;
		return true;
	}

	void stop()
	{
		std::lock_guard lock(mutex_);
		if (!running_)
			return;
		running_ = false;
		processor_->setProcessing(false);
		component_->setActive(false);
		data_.unprepare();
	}

	// mutex_를 잡고 부른다. frames = 0이면 값만 전한다
	bool run(int32 frames)
	{
		inChanges_.clearQueue();
		outChanges_.clearQueue();
		fromEditor_.transferChangesTo(inChanges_);
		data_.numSamples = frames;
		const bool ok = processor_->process(data_) == kResultOk;
		context_.projectTimeSamples += frames;
		context_.continousTimeSamples += frames;
		toEditor_.transferChangesFrom(outChanges_);
		return ok;
	}

	void flush()
	{
		std::lock_guard lock(mutex_);
		if (running_)
			run(0);
	}

	void setState(const std::vector<uint8_t> &all)
	{
		if (all.size() < 4)
			return;
		const uint32_t size = uint32_t(all[0]) | uint32_t(all[1]) << 8 | uint32_t(all[2]) << 16 | uint32_t(all[3]) << 24;
		if (size > all.size() - 4)
			return;
		auto *bytes = const_cast<uint8_t *>(all.data()) + 4;
		MemoryStream comp(bytes, TSize(size));
		component_->setState(&comp);
		if (!controller_)
			return;
		comp.seek(0, IBStream::kIBSeekSet, nullptr);
		controller_->setComponentState(&comp);
		if (const size_t rest = all.size() - 4 - size) {
			MemoryStream ctrl(bytes + size, TSize(rest));
			controller_->setState(&ctrl);
		}
	}

	VST3::Hosting::Module::Ptr module_;
	IPtr<Vst::PlugProvider> provider_;
	IPtr<Vst::IComponent> component_;
	IPtr<Vst::IEditController> controller_;
	IPtr<Vst::IAudioProcessor> processor_;
	IPtr<Handler> handler_;
	IPtr<IPlugView> view_;
	std::function<void(int, int)> onResize_;
	uint32_t rate_ = 48000;

	std::mutex mutex_; // 처리와 다시 걸기
	bool running_ = false;
	std::atomic<bool> processed_{false};
	Vst::HostProcessData data_;
	Vst::ProcessContext context_{};
	Vst::ParameterChanges inChanges_{64}, outChanges_{64};
	Vst::ParameterChangeTransfer fromEditor_, toEditor_;
};

tresult PLUGIN_API Handler::performEdit(Vst::ParamID id, Vst::ParamValue value)
{
	if (owner_)
		owner_->edited(id, value);
	return kResultOk;
}

tresult PLUGIN_API Handler::restartComponent(int32 flags)
{
	if (owner_)
		owner_->restart(flags);
	return kResultOk;
}

tresult PLUGIN_API Handler::resizeView(IPlugView *view, ViewRect *size)
{
	return owner_ ? owner_->resizeRequested(view, size) : kResultFalse;
}

} // namespace

std::vector<PluginDriver> vst3Drivers()
{
	std::vector<PluginDriver> list;
	for (const std::string &path : VST3::Hosting::Module::getModulePaths())
		list.push_back({"vst3:" + path, displayName(path)});
	std::sort(list.begin(), list.end(), [](const PluginDriver &a, const PluginDriver &b) { return a.name < b.name; });
	return list;
}

std::vector<PluginInfo> vst3Effects(const std::string &driverId, std::string &error)
{
	const std::string path = driverId.substr(5);
	std::vector<PluginInfo> list;
	const auto module = openModule(path, error);
	if (!module)
		return list;
	for (const auto &info : module->getFactory().classInfos()) {
		if (info.category() != kVstAudioEffectClass)
			continue;
		// 악기는 뺀다 (소리를 받아 바꾸는 것이 아님)
		const auto &sub = info.subCategories();
		if (std::find(sub.begin(), sub.end(), "Instrument") != sub.end() && std::find(sub.begin(), sub.end(), "Fx") == sub.end())
			continue;
		list.push_back({"vst3:" + info.ID().toString() + "|" + path, info.name()});
	}
	if (list.empty())
		error = "No audio effects found in this plugin.";
	return list;
}

std::shared_ptr<AudioPlugin> createVst3(const PluginInfo &info, const std::vector<uint8_t> &state, std::string &error)
{
	const size_t bar = info.id.find('|');
	if (bar == std::string::npos) {
		error = "Invalid plugin.";
		return {};
	}
	auto p = std::make_shared<Vst3Plugin>();
	if (!p->open(info.id.substr(bar + 1), info.id.substr(5, bar - 5), state, error))
		return {};
	return p;
}

} // namespace goyo::core::plugins
