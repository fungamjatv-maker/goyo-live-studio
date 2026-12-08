// SPDX-License-Identifier: GPL-2.0-or-later
// 자막 글자 묶음 (vMix Title Presets, D-078): 자막 하나의 글자들을 여러 벌 저장해 두고 골라 쓴다.
// 자막 입력 설정의 "presets"(배열, 항목마다 글자 키 → 글자)와 "preset"(지금 고른 번호, 1부터, 0 = 없음)에 저장한다.
// 기본 자막 디자인 목록(titles::presets)과는 다르다
#pragma once

#include "core/TitleTemplate.h"

#include <obs.h>

#include <map>
#include <string>
#include <vector>

namespace goyo::core::titles {

using TextPreset = std::map<std::string, std::string>; // 글자 키 → 글자

std::vector<TextPreset> textPresets(obs_data_t *settings);
void setTextPresets(obs_data_t *settings, const std::vector<TextPreset> &list);
int currentPreset(obs_data_t *settings); // 0부터, 없으면 -1
void setCurrentPreset(obs_data_t *settings, int index);

TextPreset presetFrom(obs_data_t *settings); // 지금 글자들
// 글자를 바꾼다. skip은 건드리지 않을 글자 (카운트다운이 쓰고 있는 것)
void applyPreset(obs_data_t *settings, const TextPreset &preset, const std::string &skip = {});
// 목록에 보이는 이름: 글자들을 " - "로 이은 한 줄
std::string presetLabel(const TextPreset &preset, const std::vector<Field> &fields);

// CSV: 첫 줄은 글자 이름. 쉼표 · 세미콜론 · 탭, UTF-8 · UTF-16 · 한국어 엑셀(CP949)을 읽는다
std::string presetsToCsv(const std::vector<TextPreset> &list, const std::vector<Field> &fields); // 엑셀이 한글을 읽도록 BOM을 붙인 UTF-8
// 첫 줄에 글자 이름이 하나도 없으면 첫 줄부터 내용으로 보고 왼쪽부터 차례로 넣는다
std::vector<TextPreset> presetsFromCsv(const std::string &bytes, const std::vector<Field> &fields);

} // namespace goyo::core::titles
