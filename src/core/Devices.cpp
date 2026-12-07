// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/Devices.h"

#include "core/Input.h"

#include <obs.h>

#include <QCameraDevice>
#include <QMediaDevices>

namespace goyo::core::devices {

std::vector<Device> cameras()
{
	// Qt의 macOS 카메라 ID는 AVCaptureDevice uniqueID와 같다 (macos-avcapture도 uniqueID로 장치를 찾는다)
	std::vector<Device> out;
	for (const QCameraDevice &cam : QMediaDevices::videoInputs())
		out.push_back({cam.id().toStdString(), cam.description().toStdString()});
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

} // namespace goyo::core::devices
