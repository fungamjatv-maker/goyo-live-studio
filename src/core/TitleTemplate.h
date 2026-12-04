// SPDX-License-Identifier: GPL-2.0-or-later
// 자막 템플릿 (8단계, D-030). vMix 타이틀처럼 미리 만든 디자인(로워서드, 이름·직함, 공지 띠, 스코어 등)을 골라
// 글자만 바꿔 쓴다.
// - 입력 하나 = 우리 소스 "goyo_title_template" 하나. 이 소스가 안에 비공개 장면을 만들어
//   도형(우리 소스 "goyo_shape": 사각형·평행사변형)과 글자(OBS text_ft2_source_v2)를 배치하고 그 장면을 그린다.
// - 설정(obs_data): "template"(템플릿 ID), "f_<필드 키>"(글자), "accent"·"bar"·"accent_text"·"bar_text"(색, 0xAABBGGRR)
//   → 프로젝트 파일에는 입력 설정으로 그대로 저장된다
// - 좌표는 1920x1080 기준으로 정의하고 캔버스 크기에 맞춰 비례 배치
// - 글자만 바뀌면 글자 소스만 고치고(깜빡임 없음), 템플릿이 바뀌면 장면을 다시 만든다
#pragma once

#include <obs.h>

#include <cstdint>
#include <string>
#include <vector>

namespace goyo::core::titles {

constexpr const char *kSourceId = "goyo_title_template";
constexpr const char *kShapeId = "goyo_shape";

struct Field {
	std::string key;   // 설정 키는 "f_" + key
	std::string label; // 편집 창에 보이는 이름
	std::string defaultText;
};

struct Colors {
	uint32_t accent, bar, accentText, barText; // 0xAABBGGRR (OBS 색 형식)
};

struct TemplateInfo {
	std::string id;
	std::string name;        // 목록에 보이는 이름
	std::string description; // 한 줄 설명
	std::vector<Field> fields;
	Colors colors; // 기본 색
};

// 기본 제공 템플릿 목록 (순서 = 목록 순서)
const std::vector<TemplateInfo> &templates();
const TemplateInfo *find(const std::string &id);

// 템플릿의 기본 설정 (호출자가 해제). id가 없으면 첫 템플릿
obs_data_t *defaultSettings(const std::string &id);
// 설정에서 필드 글자 읽기/쓰기
std::string fieldText(obs_data_t *settings, const std::string &key);
void setFieldText(obs_data_t *settings, const std::string &key, const std::string &text);

// obs_startup 뒤 한 번 (ObsCore)
void registerSources();

} // namespace goyo::core::titles
