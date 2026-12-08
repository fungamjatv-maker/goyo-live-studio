// SPDX-License-Identifier: GPL-2.0-or-later
// 입력 화면 처리 (vMix Input Settings: Colour Adjust · Colour Key · Colour Correction · Effects · Position · Layers, D-064)
// - Look: 색 · 키 · 효과. 입력의 그림 장면에 붙는 필터 "goyo_look" 하나가 모두 맡는다
// - Placement: 확대 · 이동 · 회전 · 자르기 (장면 항목 변환)
// - View: 다른 장면을 그대로 보여 주는 소스 "goyo_view" (레이어 · 가상 입력 · Output · Preview 입력)
// 모든 함수는 UI(메인) 스레드에서 호출한다
#pragma once

#include <obs.hpp>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace goyo::core {

struct Effect {
	enum class Type { Blur, Lut, Mask };
	Type type = Type::Blur;
	std::string name;
	std::string file;       // LUT(.cube) · 마스크 그림
	bool on = true;
	float strength = 0.5f;  // 0 ~ 1
	float crop[4] = {0, 0, 1, 1}; // 효과를 넣을 곳 (왼쪽 · 위 · 오른쪽 · 아래, 0 ~ 1)
	bool operator==(const Effect &) const = default;
};

struct Look {
	// General
	bool sharpen = false;
	bool mirror = false;
	bool deinterlaceBlend = false; // 내용 소스에 적용 (필터가 아님)
	// Colour Adjust
	float red = 0, green = 0, blue = 0; // -255 ~ 255
	float saturation = 1;               // 0 ~ 2
	float blackStretch = 0;             // 0 ~ 255
	float whiteStretch = 255;
	float alpha = 255;
	bool premultiplied = false;
	bool rec601 = false; // Rec. 601로 잘못 읽은 색을 709로
	// Colour Key
	bool keyOn = false;
	uint32_t keyColour = 0x00FF00; // 0xRRGGBB
	float keyTolerance[3] = {0, 0, 0}; // 0 ~ 255
	float chroma = 0;       // 0 ~ 1
	bool chromaFilterOn = false;
	float chromaFilter = 0; // 0 ~ 1
	int antiAliasing = 0;   // 0 끔 · 1 Low · 2 Medium · 3 High
	float lumaKey = 0;      // 0 ~ 255
	// Colour Correction
	bool correctionOn = true;
	float lift[4] = {0, 0, 0, 0};  // R G B 밝기, -1 ~ 1
	float gamma[4] = {0, 0, 0, 0}; // -1 ~ 1
	float gain[4] = {1, 1, 1, 1};  // 0 ~ 2 (넷째는 밝기)
	float hue = 0;      // -180 ~ 180
	float ccSaturation = 1; // 0 ~ 2
	std::vector<Effect> effects;

	bool operator==(const Look &) const = default;
	// 필터가 할 일이 없으면 true (그림을 그대로 통과)
	bool isNeutral() const;
	obs_data_t *save() const; // 호출자가 해제
	static Look load(obs_data_t *data);
};

struct Placement {
	float zoom = 1, zoomX = 1, zoomY = 1; // 0 ~ 5
	float panX = 0, panY = 0;             // -2 ~ 2, 1 = 화면 절반. panY는 위가 +
	float rotate = 0;                     // 도
	float crop[4] = {0, 0, 1, 1};         // 왼쪽 · 위 · 오른쪽 · 아래 (0 ~ 1)
	bool operator==(const Placement &) const = default;
	bool isDefault() const { return *this == Placement(); }
	void save(obs_data_t *data) const;
	static Placement load(obs_data_t *data);
	// 캔버스 크기의 그림을 담은 장면 항목에 적용. cropItem: 자르기도 항목에서 (아니면 그림이 이미 잘린 크기)
	void apply(obs_sceneitem_t *item, bool cropItem) const;
	// 화면 좌표(픽셀)를 옮기기 전 그림 좌표로 (웹 브라우저 입력 조작)
	void unmap(double &x, double &y) const;
};

struct Border {
	uint32_t colour = 0xFFFFFF; // 0xRRGGBB
	float thickness = 0;        // 픽셀 (캔버스 기준)
	float radius = 0;           // 0 ~ 1 (1 = 짧은 변의 절반)
	bool operator==(const Border &) const = default;
};

namespace picture {

constexpr int kLayerCount = 10;

// 화면 처리 필터 (호출자가 소유)
obs_source_t *createLook();
void setLook(obs_source_t *filter, const Look &look);
// vMix Key/Fill: 이 소스의 밝기를 알파로 (nullptr = 끔)
void setKeySource(obs_source_t *filter, obs_source_t *key);

// 다른 장면을 보여 주는 소스 (호출자가 소유)
// Silent: Source와 같지만 소리는 넘기지 않는다 (Mix 입력, D-083)
// Nested: 장면 안의 장면. libobs는 장면을 장면에 바로 넣으면 늘 화면 크기 텍스처를 한 장 거치므로 그 사이에 둔다 (D-089)
enum class ViewMode { Source, Output, Preview, Silent, Nested };
obs_source_t *createView(const char *name, ViewMode mode);
constexpr const char *kViewId = "goyo_view";
// 보여 줄 소스. 서로 물리면(자기 자신을 품으면) false이고 아무것도 보여 주지 않는다
bool setViewTarget(obs_source_t *view, obs_source_t *target);
// tree를 그릴 때 what도 그리게 되는지 (서로 물리는 입력 막기)
bool contains(obs_source_t *tree, obs_source_t *what);
// Nested만. true: 프레임마다 한 번 텍스처에 그려 두고 나눠 쓴다 (효과처럼 여러 번 그리면 비싼 화면), false: 바로 그린다
void setViewCached(obs_source_t *view, bool cached);
void setViewStyle(obs_source_t *view, const float crop[4], const Border &border);
// Preview 입력이 그릴 소스 (프리뷰가 바뀔 때마다)
void setPreviewSource(obs_source_t *source);

// 소스의 지금 화면을 작은 그림으로 (RGBA, sRGB, cx × cy). 실패하면 빈 목록
std::vector<uint8_t> grab(obs_source_t *source, uint32_t cx, uint32_t cy);
// 화면에서 색 하나 (x·y 0 ~ 1, 3x3 평균) 0xRRGGBB
uint32_t pickColour(obs_source_t *source, double x, double y);
// vMix Auto: 검정·흰색 늘리기를 화면에 맞춘다 / 흰색 균형을 맞춘다
void autoStretch(obs_source_t *source, Look &look);
// Basic Auto Correct: 색마다 가장 어두운 곳과 밝은 곳에 Lift · Gain을 맞춘다
void autoCorrect(obs_source_t *source, Look &look);
void autoWhiteBalance(obs_source_t *source, Look &look);

} // namespace picture
} // namespace goyo::core
