// SPDX-License-Identifier: GPL-2.0-or-later
// macOS: CoreAudio 장치 UID → AudioDeviceID, 볼륨은 가상 메인 볼륨(채널별 볼륨만 있는 장치도 한 값으로 다룸)
#include "core/DeviceVolume.h"

#include <AudioToolbox/AudioServices.h>
#include <CoreAudio/CoreAudio.h>
#include <CoreFoundation/CoreFoundation.h>

#include <algorithm>

namespace goyo::core {

namespace {

AudioDeviceID deviceFromId(const std::string &id)
{
	AudioDeviceID dev = kAudioObjectUnknown;
	UInt32 size = sizeof(dev);
	if (id.empty())
		return dev;
	if (id == "default") {
		const AudioObjectPropertyAddress addr = {kAudioHardwarePropertyDefaultOutputDevice,
							 kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
		if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &addr, 0, nullptr, &size, &dev) != noErr)
			return kAudioObjectUnknown;
		return dev;
	}
	CFStringRef uid = CFStringCreateWithCString(kCFAllocatorDefault, id.c_str(), kCFStringEncodingUTF8);
	if (!uid)
		return dev;
	const AudioObjectPropertyAddress addr = {kAudioHardwarePropertyTranslateUIDToDevice,
						 kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
	if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &addr, sizeof(uid), &uid, &size, &dev) != noErr)
		dev = kAudioObjectUnknown;
	CFRelease(uid);
	return dev;
}

const AudioObjectPropertyAddress kVolumeAddr = {kAudioHardwareServiceDeviceProperty_VirtualMainVolume,
						kAudioDevicePropertyScopeOutput, kAudioObjectPropertyElementMain};

} // namespace

bool getDeviceVolume(const std::string &id, float &volume)
{
	const AudioDeviceID dev = deviceFromId(id);
	if (dev == kAudioObjectUnknown || !AudioObjectHasProperty(dev, &kVolumeAddr))
		return false;
	Float32 v = 0.0f;
	UInt32 size = sizeof(v);
	if (AudioObjectGetPropertyData(dev, &kVolumeAddr, 0, nullptr, &size, &v) != noErr)
		return false;
	volume = std::clamp(float(v), 0.0f, 1.0f);
	return true;
}

bool setDeviceVolume(const std::string &id, float volume)
{
	const AudioDeviceID dev = deviceFromId(id);
	if (dev == kAudioObjectUnknown || !AudioObjectHasProperty(dev, &kVolumeAddr))
		return false;
	Boolean settable = false;
	if (AudioObjectIsPropertySettable(dev, &kVolumeAddr, &settable) != noErr || !settable)
		return false;
	Float32 v = std::clamp(volume, 0.0f, 1.0f);
	return AudioObjectSetPropertyData(dev, &kVolumeAddr, 0, nullptr, sizeof(v), &v) == noErr;
}

} // namespace goyo::core
