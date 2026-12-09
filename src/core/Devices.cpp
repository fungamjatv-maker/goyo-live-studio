// SPDX-License-Identifier: GPL-2.0-or-later
// 장치 목록 공통 부분. 카메라 형식·한 몸인 오디오 장치는 Devices_mac.mm
#include "core/Devices.h"

#include "core/Input.h"
#include "core/LiveInput.h"

#include <obs.hpp>

#include <QCameraDevice>
#include <QMediaDevices>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace goyo::core::devices {

#if defined(__APPLE__) || defined(_WIN32)
std::vector<CameraFormat> cameraFormatsImpl(const std::string &cameraId);
std::string linkedAudioImpl(const std::string &cameraId);
#ifdef _WIN32
std::vector<Device> camerasImpl(); // Devices_win.cpp: dshow_input의 장치 목록
#endif
#else
bool requestAccess(Capture) { return true; }
bool accessDenied(Capture) { return false; }
std::vector<Device> displays() { return {}; }
std::vector<Device> windows() { return {}; }
std::vector<Device> applications() { return {}; }
static std::vector<CameraFormat> cameraFormatsImpl(const std::string &)
{
	return {};
}
static std::string linkedAudioImpl(const std::string &)
{
	return {};
}
#endif

namespace {
bool testCamera = false;
constexpr const char *kTestCameraId = "goyo-test-camera";

std::vector<Choice> choices(obs_properties_t *props, const char *name)
{
	std::vector<Choice> out;
	obs_property_t *p = obs_properties_get(props, name);
	for (size_t i = 0; p && i < obs_property_list_item_count(p); ++i)
		if (!obs_property_list_item_disabled(p, i))
			out.push_back({obs_property_list_item_int(p, i), obs_property_list_item_name(p, i)});
	return out;
}
} // namespace

void enableTestCamera()
{
	testCamera = true;
}

std::vector<Device> cameras()
{
	// Qt의 macOS 카메라 ID는 AVCaptureDevice uniqueID와 같다 (macos-avcapture도 uniqueID로 장치를 찾는다)
#ifdef _WIN32
	// Windows: dshow_input의 "video_device_id" 값 (Qt의 카메라 ID와는 형식이 다르다)
	std::vector<Device> out = camerasImpl();
#else
	std::vector<Device> out;
	for (const QCameraDevice &cam : QMediaDevices::videoInputs())
		out.push_back({cam.id().toStdString(), cam.description().toStdString()});
#endif
	if (testCamera)
		out.push_back({kTestCameraId, "Test Camera"});
	return out;
}

std::vector<Device> audioInputs()
{
	// 소스 없이 속성을 만들어도 장치 목록은 채워진다 (coreaudio_properties / wasapi 모두 장치를 바로 나열)
	std::vector<Device> out;
	obs_properties_t *props = obs_get_source_properties(Input::sourceIdFor(Input::Kind::Audio));
	if (!props)
		return out;
	if (obs_property_t *p = obs_properties_get(props, "device_id")) {
		const size_t n = obs_property_list_item_count(p);
		for (size_t i = 0; i < n; ++i)
			out.push_back({obs_property_list_item_string(p, i), obs_property_list_item_name(p, i)});
	}
	obs_properties_destroy(props);
	return out;
}

std::vector<FrameRate> ratesInRange(FrameRate min, FrameRate max)
{
	// vMix Frame Rate 목록의 p 값들 (i·psf는 인터레이스 확인란과 장치가 정한다)
	static const FrameRate kStandard[] = {{24000, 1001}, {24, 1}, {25, 1}, {30000, 1001}, {30, 1},
					      {50, 1}, {60000, 1001}, {60, 1}, {90, 1}, {100, 1},
					      {120, 1}, {144, 1}, {200, 1}, {240, 1}};
	std::vector<FrameRate> out = {max};
	auto add = [&out](FrameRate r) {
		for (const FrameRate &o : out)
			if (std::fabs(o.fps() - r.fps()) < 0.005)
				return;
		out.push_back(r);
	};
	for (const FrameRate &r : kStandard)
		if (r.fps() >= min.fps() && r.fps() <= max.fps())
			add(r);
	if (min.fps() >= 5.0)
		add(min);
	std::sort(out.begin(), out.end(), [](const FrameRate &a, const FrameRate &b) { return a.fps() < b.fps(); });
	return out;
}

std::vector<CameraFormat> cameraFormats(const std::string &cameraId)
{
	if (testCamera && cameraId == kTestCameraId) {
		std::vector<CameraFormat> out;
		const FrameRate usb30{10000000, 333333}; // USB 카메라가 흔히 알려 주는 값 (30.00003)
		for (auto [w, h] : {std::pair{1280, 720}, {1920, 1080}, {640, 480}, {3840, 2160}})
			for (const char *px : {"NV12", "YUY2"}) {
				if (w == 3840 && *px == 'Y')
					continue;
				CameraFormat f{w, h, px, std::string("test-") + px + std::to_string(w), *px == 'Y', {}};
				f.rates = w > 1920 ? ratesInRange(usb30, usb30) : ratesInRange({15, 1}, {60, 1});
				out.push_back(f);
			}
		return out;
	}
	return cameraFormatsImpl(cameraId);
}

std::string builtInAudio(const std::string &cameraId)
{
	if (testCamera && cameraId == kTestCameraId)
		return live::kTestAudioId;
	const std::string linked = linkedAudioImpl(cameraId);
	if (!linked.empty())
		return linked;
#ifdef _WIN32
	return {}; // dshow_input이 카메라 · 캡처 카드의 소리를 직접 낸다. 같은 이름의 오디오 장치를 또 열면 소리가 두 번 들어간다
#endif
	// 캡처 카드는 영상 장치와 오디오 장치가 따로지만 이름이 같은 경우가 많다
	std::string name;
	for (const Device &d : cameras())
		if (d.id == cameraId)
			name = d.name;
	if (!name.empty())
		for (const Device &d : audioInputs())
			if (d.name == name)
				return d.id;
	return {};
}

std::vector<DeckLinkInput> deckLinkInputs()
{
	std::vector<DeckLinkInput> out;
	bool available = false;
	const char *id = nullptr;
	for (size_t i = 0; obs_enum_input_types(i, &id); ++i)
		available = available || std::strcmp(id, kDeckLinkInputId) == 0;
	obs_properties_t *props = available ? obs_get_source_properties(kDeckLinkInputId) : nullptr;
	if (!props)
		return out;
	obs_property_t *list = obs_properties_get(props, "device_hash");
	for (size_t i = 0; list && i < obs_property_list_item_count(list); ++i) {
		DeckLinkInput d;
		d.device = {obs_property_list_item_string(list, i), obs_property_list_item_name(list, i)};
		out.push_back(d);
	}
	// 장치마다 단자·모드 목록: 플러그인의 장치 변경 콜백이 채운다 (ExternalOutputs와 같은 방식)
	for (DeckLinkInput &d : out) {
		OBSDataAutoRelease s = obs_data_create();
		obs_data_set_string(s, "device_hash", d.device.id.c_str());
		obs_data_set_string(s, "device_name", d.device.name.c_str());
		obs_property_modified(list, s);
		d.videoInputs = choices(props, "video_connection");
		d.audioInputs = choices(props, "audio_connection");
		d.modes = choices(props, "mode_id");
		d.pixelFormats = choices(props, "pixel_format");
		d.channels = choices(props, "channel_format");
		// "없음"은 오디오 장치 칸에서 고른다
		std::erase_if(d.channels, [](const Choice &c) { return c.first == SPEAKERS_UNKNOWN; });
	}
	obs_properties_destroy(props);
	return out;
}

} // namespace goyo::core::devices
