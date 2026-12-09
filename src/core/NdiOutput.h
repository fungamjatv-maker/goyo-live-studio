// SPDX-License-Identifier: GPL-2.0-or-later
// NDI 출력 (7단계, D-029). OBS 공식 플러그인에 NDI가 없으므로 우리 코드에 obs_output "goyo_ndi_output"을 등록한다.
// - NDI 런타임(libndi)은 앱에 넣지 않고 실행 중에 찾아 연다 (NDI SDK 규칙: NDI_RUNTIME_DIR_V6 폴더,
//   macOS는 /usr/local/lib/libndi.dylib). 없으면 NDI 출력만 쓸 수 없고 앱은 그대로 동작
// - 헤더: external/ndi/include (NDI SDK 6.3, 헤더 파일만 MIT 라이선스)
// - 영상: libobs가 NV12(Rec.709, 제한 범위)로 바꿔 주는 원본 프레임을 비동기 전송 (버퍼 2개 번갈아)
// - 소리: 32비트 float 평면(FLTP) 그대로 전송. 믹스는 BusAudio::audio() 트랙 1 (MASTER)
#pragma once

#include <string>

namespace goyo::core::ndi {

constexpr const char *kOutputId = "goyo_ndi_output";

// obs_startup 뒤 한 번 (ObsCore)
void registerOutput();
// NDI 런타임을 연다 (처음 한 번만 시도). 실패하면 false와 이유
bool loadRuntime(std::string &error);
// 열린 런타임의 함수 표 (const NDIlib_v6 *, 없으면 nullptr). NDI 입력이 함께 쓴다
const void *runtime();
// 열린 런타임 버전 (없으면 빈 문자열)
std::string runtimeVersion();
// obs_shutdown 뒤 (ObsCore)
void unloadRuntime();

} // namespace goyo::core::ndi
