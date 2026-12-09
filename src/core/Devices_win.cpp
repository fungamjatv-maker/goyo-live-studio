// SPDX-License-Identifier: GPL-2.0-or-later
// Windows 장치 목록. 장치를 직접 열지 않고 OBS 공식 플러그인의 속성 목록을 읽는다:
//   카메라 = win-dshow "dshow_input" (video_device_id · resolution · video_format · frame_interval),
//   디스플레이 = win-capture "monitor_capture" (monitor_id), 창 = "window_capture" (window).
// 해상도 · 형식 · 프레임 수 목록은 플러그인의 변경 콜백이 채우므로, 값을 넣고 obs_properties_apply_settings로 콜백을 돌린다
// (deckLinkInputs()와 같은 방식)
#include "core/Devices.h"

#include <obs.hpp>
#include <util/base.h>

#include <cmath>
#include <cstdio>

namespace goyo::core::devices {

namespace {

constexpr const char *kCameraSource = "dshow_input";
constexpr long long kFormatAny = 0; // win-dshow VideoFormat::Any

std::vector<Device> listOf(const char *sourceId, const char *property)
{
	std::vector<Device> out;
	obs_properties_t *props = obs_get_source_properties(sourceId);
	if (!props)
		return out;
	if (obs_property_t *p = obs_properties_get(props, property))
		for (size_t i = 0; i < obs_property_list_item_count(p); ++i) {
			const char *id = obs_property_list_item_string(p, i);
			if (id && *id && !obs_property_list_item_disabled(p, i))
				out.push_back({id, obs_property_list_item_name(p, i)});
		}
	obs_properties_destroy(props);
	return out;
}

// dshow 프레임 간격(100ns 단위)을 분수로: 29.97 · 59.94 같은 NTSC 값은 1001 분모로 쓴다
FrameRate rateOf(long long interval)
{
	const double fps = 10000000.0 / double(interval);
	const double ntsc = fps * 1001.0 / 1000.0;
	if (std::fabs(ntsc - std::round(ntsc)) < 0.01 && std::fabs(fps - std::round(fps)) > 0.01)
		return {uint32_t(std::lround(ntsc) * 1000), 1001};
	if (std::fabs(fps - std::round(fps)) < 0.001)
		return {uint32_t(std::lround(fps)), 1};
	return {10000000, uint32_t(interval)};
}

} // namespace

bool requestAccess(Capture)
{
	return true; // Windows는 장치를 열 때 따로 묻지 않는다
}

bool accessDenied(Capture)
{
	return false;
}

std::vector<Device> camerasImpl()
{
	return listOf(kCameraSource, "video_device_id");
}

std::vector<Device> displays()
{
	return listOf("monitor_capture", "monitor_id");
}

std::vector<Device> windows()
{
	return listOf("window_capture", "window");
}

std::vector<Device> applications()
{
	return {}; // Windows에는 앱 단위 캡처 소스가 없다 (창 캡처를 쓴다)
}

std::vector<CameraFormat> cameraFormatsImpl(const std::string &cameraId)
{
	std::vector<CameraFormat> out;
	obs_properties_t *props = obs_get_source_properties(kCameraSource);
	if (!props)
		return out;
	obs_property_t *deviceList = obs_properties_get(props, "video_device_id");
	obs_property_t *sizeList = obs_properties_get(props, "resolution");
	obs_property_t *formatList = obs_properties_get(props, "video_format");
	obs_property_t *rateList = obs_properties_get(props, "frame_interval");
	if (!deviceList || !sizeList || !formatList || !rateList) {
		obs_properties_destroy(props);
		return out;
	}
	// 필요한 콜백만 차례로 부른다: 장치 → 해상도 목록, 형식 → 그 해상도의 형식 · 프레임 수 목록
	OBSDataAutoRelease s = obs_data_create();
	obs_data_set_string(s, "video_device_id", cameraId.c_str());
	obs_data_set_int(s, "res_type", 1); // 사용자 지정
	obs_property_modified(deviceList, s);
	std::vector<std::string> sizes;
	for (size_t i = 0; i < obs_property_list_item_count(sizeList); ++i)
		sizes.emplace_back(obs_property_list_item_string(sizeList, i));
	for (const std::string &size : sizes) {
		int w = 0, h = 0;
		if (std::sscanf(size.c_str(), "%dx%d", &w, &h) != 2 || w <= 0 || h <= 0)
			continue;
		obs_data_set_string(s, "resolution", size.c_str());
		obs_data_set_int(s, "frame_interval", -1); // FPS_MATCHING: 프레임 수와 상관없이 모든 형식
		obs_data_set_int(s, "video_format", kFormatAny);
		obs_property_modified(formatList, s);
		std::vector<std::pair<long long, std::string>> formats;
		for (size_t i = 0; i < obs_property_list_item_count(formatList); ++i)
			if (!obs_property_list_item_disabled(formatList, i) && obs_property_list_item_int(formatList, i) != kFormatAny)
				formats.emplace_back(obs_property_list_item_int(formatList, i), obs_property_list_item_name(formatList, i));
		for (const auto &[format, name] : formats) {
			obs_data_set_int(s, "video_format", format);
			obs_property_modified(formatList, s);
			CameraFormat f;
			f.width = w;
			f.height = h;
			f.pixel = name;
			f.key = size + "|" + std::to_string(format);
			f.rank = int(format); // 플러그인 순서: 압축 안 한 형식(NV12, YUY2 …)이 MJPEG · H264보다 먼저
			for (size_t i = 0; i < obs_property_list_item_count(rateList); ++i) {
				const long long interval = obs_property_list_item_int(rateList, i);
				if (interval > 0 && !obs_property_list_item_disabled(rateList, i))
					f.rates.push_back(rateOf(interval));
			}
			if (f.rates.empty()) {
				// 프레임 수 범위를 알려 주지 않는 장치 (모든 값이 꺼져 있음): 방송 화면의 프레임 수로 두면
				// 플러그인이 장치를 열 때 가장 가까운 값을 고른다
				obs_video_info ovi = {};
				if (obs_get_video_info(&ovi))
					f.rates.push_back({ovi.fps_num, ovi.fps_den});
				blog(LOG_INFO, "[camera] %s %s: 장치가 프레임 수를 알려 주지 않아 방송 화면 값을 씀", size.c_str(),
				     name.c_str());
			}
			if (!f.rates.empty())
				out.push_back(std::move(f));
		}
	}
	obs_properties_destroy(props);
	blog(LOG_INFO, "[camera] 형식 목록: 해상도 %zu, 형식 %zu", sizes.size(), out.size());
	return out;
}

std::string linkedAudioImpl(const std::string &)
{
	return {}; // 카메라 · 캡처 카드의 소리는 dshow_input이 직접 낸다 (Input::toEngine)
}

} // namespace goyo::core::devices
