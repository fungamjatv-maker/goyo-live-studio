// SPDX-License-Identifier: GPL-2.0-or-later
// 입력 추가 창(vMix Input Select, D-061)과 카메라 설정 창(D-062)이 보여 줄 장치 목록
#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace goyo::core::devices {

struct Device {
	std::string id;   // 입력 설정에 넣는 값 (카메라 "device", 오디오 "device_id", DeckLink "device_hash")
	std::string name; // 목록에 보이는 이름
};

// 카메라 · 마이크를 쓸 권한. macOS에서는 장치를 열기 전에 받는다: 허용하기 전에 연 장치는 검은 화면 · 무음을 준다 (D-094).
// 아직 묻지 않았으면 묻고 답할 때까지 기다린다 (OBS Studio와 같은 방식). 다른 운영체제는 늘 true
enum class Capture { Video, Audio };
bool requestAccess(Capture type);
bool accessDenied(Capture type); // 사용자가 꺼 둠 (묻지 않는다)

// 카메라 (macOS: AVCaptureDevice uniqueID = macos-avcapture의 "device")
std::vector<Device> cameras();
// 오디오 입력 장치 (오디오 입력 소스 속성의 "device_id" 목록, 첫 항목은 기본 장치)
std::vector<Device> audioInputs();

// 화면 캡처 대상 (macOS screen_capture의 값). 만들지 않은 운영체제에서는 빈 목록
std::vector<Device> displays(); // "display_uuid"
std::vector<Device> windows();  // "window" (숫자)
std::vector<Device> applications(); // "application" (묶음 식별자)

struct FrameRate {
	uint32_t num = 0, den = 1;
	double fps() const { return double(num) / double(den); }
};
// 카메라가 실제로 지원하는 영상 형식 하나
struct CameraFormat {
	int width = 0, height = 0;
	std::string pixel; // "NV12", "UYVY" … (vMix Video Format)
	std::string key;   // macos-avcapture "supported_format" 값
	int rank = 0;      // 형식을 "기본값"으로 두었을 때 고르는 순서 (작을수록 먼저)
	std::vector<FrameRate> rates;
};
std::vector<CameraFormat> cameraFormats(const std::string &cameraId);
// 프레임 레이트 범위 안에서 고를 수 있는 값들. 범위 양 끝은 장치가 알려 준 분수 그대로 쓴다
std::vector<FrameRate> ratesInRange(FrameRate min, FrameRate max);
// 카메라와 한 몸인 오디오 장치의 "device_id" (없으면 빈 문자열)
std::string builtInAudio(const std::string &cameraId);

// ---- Blackmagic DeckLink 입력 (드라이버가 설치되어 있을 때만) ----
inline constexpr const char *kDeckLinkInputId = "decklink-input";
using Choice = std::pair<long long, std::string>;
struct DeckLinkInput {
	Device device;
	std::vector<Choice> videoInputs, audioInputs, modes, channels;
	std::vector<Choice> pixelFormats;
};
std::vector<DeckLinkInput> deckLinkInputs();

// 시험용 가짜 카메라를 목록에 넣는다 (--camera-test)
void enableTestCamera();

} // namespace goyo::core::devices
