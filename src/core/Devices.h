// SPDX-License-Identifier: GPL-2.0-or-later
// 입력 추가 창(vMix Input Select, D-061)이 보여 줄 장치 목록
#pragma once

#include <string>
#include <vector>

namespace goyo::core::devices {

struct Device {
	std::string id;   // 입력 설정에 넣는 값 (카메라 "device", 오디오 "device_id")
	std::string name; // 목록에 보이는 이름
};

// 카메라 (macOS: AVCaptureDevice uniqueID = macos-avcapture의 "device")
std::vector<Device> cameras();
// 오디오 입력 장치 (오디오 입력 소스 속성의 "device_id" 목록, 첫 항목은 기본 장치)
std::vector<Device> audioInputs();

} // namespace goyo::core::devices
