// SPDX-License-Identifier: GPL-2.0-or-later
// macOS Audio Unit 효과 실행 (D-073). macOS에 기본으로 들어 있는 효과(AUDynamicsProcessor, AUMatrixReverb 등)도 쓸 수 있다.
#include "core/AudioPlugins.h"

#import <AppKit/AppKit.h>
#import <AudioToolbox/AudioToolbox.h>
#import <AudioUnit/AUCocoaUIView.h>
#import <CoreAudioKit/CoreAudioKit.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace goyo::core::plugins {

namespace {

std::string fourCc(OSType v)
{
	char text[9];
	std::snprintf(text, sizeof(text), "%08x", unsigned(v));
	return text;
}

std::string toStd(CFStringRef s)
{
	const char *t = s ? [(__bridge NSString *)s UTF8String] : nullptr;
	return t ? t : "";
}

// "제조사: 이름"
void forEachEffect(const std::function<void(AudioComponent, const AudioComponentDescription &, const std::string &, const std::string &)> &fn)
{
	for (OSType type : {OSType(kAudioUnitType_Effect), OSType(kAudioUnitType_MusicEffect)}) {
		AudioComponentDescription want = {};
		want.componentType = type;
		AudioComponent c = nullptr;
		while ((c = AudioComponentFindNext(c, &want))) {
			AudioComponentDescription d = {};
			CFStringRef full = nullptr;
			AudioComponentGetDescription(c, &d);
			AudioComponentCopyName(c, &full);
			std::string name = toStd(full), maker = "Audio Unit";
			if (full)
				CFRelease(full);
			if (const size_t colon = name.find(": "); colon != std::string::npos) {
				maker = name.substr(0, colon);
				name = name.substr(colon + 2);
			}
			fn(c, d, maker, name);
		}
	}
}

class AudioUnitPlugin : public AudioPlugin {
public:
	~AudioUnitPlugin() override
	{
		closeEditor();
		if (!unit_)
			return;
		AudioUnitUninitialize(unit_);
		AudioComponentInstanceDispose(unit_);
	}

	bool open(const AudioComponentDescription &d, const std::vector<uint8_t> &state, std::string &error)
	{
		AudioComponent c = AudioComponentFindNext(nullptr, &d);
		if (!c) {
			error = "The plugin is not installed on this computer.";
			return false;
		}
		if (AudioComponentInstanceNew(c, &unit_) != noErr || !unit_) {
			unit_ = nullptr;
			error = "The plugin could not be started.";
			return false;
		}
		rate_ = audio_output_get_sample_rate(obs_get_audio());
		AudioStreamBasicDescription f = {};
		f.mSampleRate = rate_;
		f.mFormatID = kAudioFormatLinearPCM;
		f.mFormatFlags = AudioFormatFlags(kAudioFormatFlagsNativeFloatPacked) | AudioFormatFlags(kAudioFormatFlagIsNonInterleaved);
		f.mBytesPerPacket = f.mBytesPerFrame = sizeof(float);
		f.mFramesPerPacket = 1;
		f.mChannelsPerFrame = 2;
		f.mBitsPerChannel = 32;
		UInt32 frames = kMaxFrames;
		AURenderCallbackStruct cb = {&AudioUnitPlugin::input, this};
		const bool ok =
			AudioUnitSetProperty(unit_, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &f, sizeof(f)) == noErr &&
			AudioUnitSetProperty(unit_, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Output, 0, &f, sizeof(f)) == noErr &&
			AudioUnitSetProperty(unit_, kAudioUnitProperty_MaximumFramesPerSlice, kAudioUnitScope_Global, 0, &frames,
					     sizeof(frames)) == noErr &&
			AudioUnitSetProperty(unit_, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &cb, sizeof(cb)) == noErr &&
			AudioUnitInitialize(unit_) == noErr;
		if (!ok) {
			error = "The plugin does not support stereo audio at this sample rate.";
			return false;
		}
		if (!state.empty())
			setState(state);
		return true;
	}

	void process(float *left, float *right, uint32_t n) override
	{
		in_[0] = left;
		in_[1] = right;
		struct {
			AudioBufferList list;
			AudioBuffer second;
		} out;
		out.list.mNumberBuffers = 2;
		for (UInt32 c = 0; c < 2; ++c)
			out.list.mBuffers[c] = {1, UInt32(n * sizeof(float)), out_[c]};
		AudioTimeStamp ts = {};
		ts.mSampleTime = time_;
		ts.mFlags = kAudioTimeStampSampleTimeValid;
		AudioUnitRenderActionFlags flags = 0;
		time_ += n;
		if (AudioUnitRender(unit_, &flags, &ts, 0, n, &out.list) != noErr)
			return;
		// 플러그인이 자기 버퍼를 가리키게 바꿀 수 있으므로 목록에서 읽는다
		std::memcpy(left, out.list.mBuffers[0].mData, n * sizeof(float));
		std::memcpy(right, out.list.mBuffers[1].mData, n * sizeof(float));
	}

	std::vector<uint8_t> state() override
	{
		CFPropertyListRef list = nullptr;
		UInt32 size = sizeof(list);
		std::vector<uint8_t> all;
		if (AudioUnitGetProperty(unit_, kAudioUnitProperty_ClassInfo, kAudioUnitScope_Global, 0, &list, &size) != noErr || !list)
			return all;
		if (CFDataRef data = CFPropertyListCreateData(nullptr, list, kCFPropertyListBinaryFormat_v1_0, 0, nullptr)) {
			all.assign(CFDataGetBytePtr(data), CFDataGetBytePtr(data) + CFDataGetLength(data));
			CFRelease(data);
		}
		CFRelease(list);
		return all;
	}

	double latencyMs() const override
	{
		Float64 seconds = 0.0;
		UInt32 size = sizeof(seconds);
		AudioUnitGetProperty(unit_, kAudioUnitProperty_Latency, kAudioUnitScope_Global, 0, &seconds, &size);
		return seconds * 1000.0;
	}

	bool openEditor(void *parent, int &width, int &height, bool &resizable, std::function<void(int, int)> onResize) override
	{
		closeEditor();
		view_ = cocoaView();
		if (!view_) {
			// 자기 화면이 없는 플러그인: macOS가 값마다 막대를 만들어 준다
			AUGenericView *g = [[AUGenericView alloc] initWithAudioUnit:unit_
								       displayFlags:AUViewTitleDisplayFlag | AUViewPropertiesDisplayFlag |
										    AUViewParametersDisplayFlag];
			g.showsExpertParameters = YES;
			view_ = g;
		}
		if (!view_)
			return false;
		NSView *host = (__bridge NSView *)parent;
		width = std::max(200, int(NSWidth(view_.frame)));
		height = std::max(80, int(NSHeight(view_.frame)));
		resizable = false;
		view_.postsFrameChangedNotifications = YES;
		// 창 크기를 플러그인 화면에 맞추므로, 반대로 창이 플러그인 화면을 늘리면 안 된다 (서로 끝없이 크기를 바꾼다)
		host.autoresizesSubviews = NO;
		view_.autoresizingMask = NSViewNotSizable;
		[host addSubview:view_];
		[view_ setFrameOrigin:NSZeroPoint];
		NSView *shown = view_;
		__block NSSize last = view_.frame.size;
		observer_ = [[NSNotificationCenter defaultCenter]
			addObserverForName:NSViewFrameDidChangeNotification
				    object:view_
				     queue:nil
				usingBlock:^(NSNotification *) {
					const NSSize s = shown.frame.size;
					if (s.width == last.width && s.height == last.height)
						return;
					last = s;
					onResize(int(s.width), int(s.height));
				}];
		return true;
	}

	void resizeEditor(int, int) override {}

	void closeEditor() override
	{
		if (observer_)
			[[NSNotificationCenter defaultCenter] removeObserver:observer_];
		observer_ = nil;
		[view_ removeFromSuperview];
		view_ = nil;
	}

private:
	static OSStatus input(void *self, AudioUnitRenderActionFlags *, const AudioTimeStamp *, UInt32, UInt32 n, AudioBufferList *data)
	{
		auto *p = static_cast<AudioUnitPlugin *>(self);
		for (UInt32 c = 0; c < data->mNumberBuffers; ++c) {
			float *from = p->in_[std::min<UInt32>(c, 1)];
			if (data->mBuffers[c].mData)
				std::memcpy(data->mBuffers[c].mData, from, n * sizeof(float));
			else
				data->mBuffers[c].mData = from;
			data->mBuffers[c].mDataByteSize = UInt32(n * sizeof(float));
		}
		return noErr;
	}

	void setState(const std::vector<uint8_t> &all)
	{
		CFDataRef data = CFDataCreate(nullptr, all.data(), CFIndex(all.size()));
		CFPropertyListRef list = CFPropertyListCreateWithData(nullptr, data, kCFPropertyListImmutable, nullptr, nullptr);
		CFRelease(data);
		if (!list)
			return;
		AudioUnitSetProperty(unit_, kAudioUnitProperty_ClassInfo, kAudioUnitScope_Global, 0, &list, sizeof(list));
		CFRelease(list);
	}

	// 플러그인이 스스로 만든 화면
	NSView *cocoaView()
	{
		UInt32 size = 0;
		Boolean writable = false;
		if (AudioUnitGetPropertyInfo(unit_, kAudioUnitProperty_CocoaUI, kAudioUnitScope_Global, 0, &size, &writable) != noErr ||
		    size < sizeof(AudioUnitCocoaViewInfo))
			return nil;
		std::vector<uint8_t> buffer(size);
		auto *info = reinterpret_cast<AudioUnitCocoaViewInfo *>(buffer.data());
		if (AudioUnitGetProperty(unit_, kAudioUnitProperty_CocoaUI, kAudioUnitScope_Global, 0, info, &size) != noErr)
			return nil;
		NSURL *url = (__bridge_transfer NSURL *)info->mCocoaAUViewBundleLocation;
		NSString *name = (__bridge_transfer NSString *)info->mCocoaAUViewClass[0];
		const size_t classes = (size - sizeof(CFURLRef)) / sizeof(CFStringRef);
		for (size_t i = 1; i < classes; ++i)
			if (info->mCocoaAUViewClass[i])
				CFRelease(info->mCocoaAUViewClass[i]);
		Class cls = [[NSBundle bundleWithURL:url] classNamed:name];
		if (![cls conformsToProtocol:@protocol(AUCocoaUIBase)])
			return nil;
		id<AUCocoaUIBase> factory = [[cls alloc] init];
		return [factory uiViewForAudioUnit:unit_ withSize:NSMakeSize(480, 320)];
	}

	AudioUnit unit_ = nullptr;
	uint32_t rate_ = 48000;
	NSView *view_ = nil;
	id observer_ = nil;
	// 오디오 스레드 전용
	float *in_[2] = {};
	float out_[2][kMaxFrames];
	double time_ = 0.0;
};

} // namespace

std::vector<PluginDriver> audioUnitDrivers()
{
	std::vector<PluginDriver> list;
	forEachEffect([&list](AudioComponent, const AudioComponentDescription &, const std::string &maker, const std::string &) {
		const PluginDriver d{"au:" + maker, maker + " (Audio Unit)"};
		if (std::none_of(list.begin(), list.end(), [&d](const PluginDriver &o) { return o.id == d.id; }))
			list.push_back(d);
	});
	std::sort(list.begin(), list.end(), [](const PluginDriver &a, const PluginDriver &b) { return a.name < b.name; });
	return list;
}

std::vector<PluginInfo> audioUnitEffects(const std::string &driverId)
{
	std::vector<PluginInfo> list;
	forEachEffect([&](AudioComponent, const AudioComponentDescription &d, const std::string &maker, const std::string &name) {
		if ("au:" + maker == driverId)
			list.push_back({"au:" + fourCc(d.componentType) + ":" + fourCc(d.componentSubType) + ":" + fourCc(d.componentManufacturer),
					name});
	});
	std::sort(list.begin(), list.end(), [](const PluginInfo &a, const PluginInfo &b) { return a.name < b.name; });
	return list;
}

std::shared_ptr<AudioPlugin> createAudioUnit(const PluginInfo &info, const std::vector<uint8_t> &state, std::string &error)
{
	unsigned type = 0, sub = 0, maker = 0;
	if (std::sscanf(info.id.c_str(), "au:%8x:%8x:%8x", &type, &sub, &maker) != 3) {
		error = "Invalid plugin.";
		return {};
	}
	AudioComponentDescription d = {};
	d.componentType = type;
	d.componentSubType = sub;
	d.componentManufacturer = maker;
	auto p = std::make_shared<AudioUnitPlugin>();
	if (!p->open(d, state, error))
		return {};
	return p;
}

} // namespace goyo::core::plugins
