// SPDX-License-Identifier: GPL-2.0-or-later
// vMix PowerPoint · Photos 입력용 슬라이드 준비 (D-061)
// - PowerPoint: 설치된 Microsoft PowerPoint로 발표 파일을 슬라이드 그림(PNG)으로 내보낸다.
//   macOS: AppleScript로 PDF 저장 → CoreGraphics로 쪽마다 PNG (PowerPoint는 샌드박스라 미리 만든 파일에만 쓸 수 있음)
//   Windows: PowerShell COM으로 Presentation.Export(PNG)
//   macOS는 원본이 아니라 복사본을 열고 그 복사본만 닫는다 (사용자가 열어 둔 발표 파일은 건드리지 않음)
//   결과는 <설정 폴더>/slides/<파일별 해시>/slide_001.png … 에 두고, 같은 파일(경로·크기·수정 시각·화면 크기)이면 다시 쓴다
// - Photos: 폴더의 그림을 이름 순(숫자는 숫자 크기 순)으로 나열
// 화면에 그리고 넘기는 일은 우리 소스 "goyo_slideshow" (SlideshowSource.h)가 맡는다
#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

class QImage;

namespace goyo::core::slides {

struct ExportResult {
	bool ok = false;
	std::string error;  // 실패 이유 (사용자에게 보여 줄 한국어 문장)
	std::string folder; // 슬라이드 그림이 있는 폴더
	int count = 0;      // 슬라이드 수
};

// 발표 파일 확장자인지 (ppt, pptx, pps, ppsx, pptm)
bool isPresentationFile(const std::string &path);

// 발표 파일을 슬라이드 비율 그대로(여백 없이), 화면(캔버스)을 덮는 크기의 PNG로 내보낸다. 수십 초 걸릴 수 있으므로 작업 스레드에서 호출할 것.
// cancel이 참이 되면 그만두고 ok = false, error = 빈 문자열
ExportResult exportPresentation(const std::string &presentation, const std::atomic<bool> &cancel);

// 폴더 안의 그림 파일 (전체 경로, 이름 순. "slide_2"가 "slide_10"보다 앞)
std::vector<std::string> imagesInFolder(const std::string &folder);

// 그림을 maxWidth×maxHeight 안에 들어가게 줄여 읽는다 (비율 유지, 사진의 회전 정보 반영, sRGB).
// 어느 스레드에서나 부를 수 있다. 읽지 못하면 빈 그림
QImage loadImage(const std::string &path, int maxWidth, int maxHeight);

// 그림 비율이 4:3과 16:9 중 어느 쪽에 가까운지: "4:3" 또는 "16:9" (설정 "aspect" 값). 읽지 못하면 "16:9"
std::string naturalAspect(const std::string &path);
bool isNear43(int width, int height);

} // namespace goyo::core::slides
