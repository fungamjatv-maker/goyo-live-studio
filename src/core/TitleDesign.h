// SPDX-License-Identifier: GPL-2.0-or-later
// 사용자가 직접 만드는 자막 디자인 (D-075, vMix GT Designer에 해당)
// - 디자인 = 글자 · 사각형 · 그림을 1920x1080 좌표로 놓은 목록. 앞에 있을수록 아래에 그린다
// - 입력 설정: "template" = "custom", "design" = 디자인 JSON, "f_<키>" = 지금 글자 → 프로젝트 파일에 디자인째 저장된다
// - paint() 하나로 디자인 창, 목록 그림, 방송 화면을 모두 그린다 (보이는 것 = 나가는 것)
// - My Titles: <설정 폴더>/titles/<id>.json
#pragma once

#include "core/TitleTemplate.h"

#include <QImage>
#include <QSize>

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

class QPainter;

namespace goyo::core::titles {

constexpr const char *kCustomId = "custom";
constexpr int kDesignWidth = 1920, kDesignHeight = 1080;

struct Object {
	enum class Type { Text, Box, Image };
	enum class Align { Left, Center, Right };
	Type type = Type::Text;
	std::string key;  // 디자인 안에서 하나뿐인 이름 (글자 설정 키는 "f_" + key)
	std::string name; // 목록과 글자 칸에 보이는 이름
	double x = 0, y = 0, w = 400, h = 100;
	uint32_t color = 0xFFFFFFFF; // 0xAABBGGRR
	// 글자: 상자보다 크면 줄여서 넣고, 세로는 가운데
	std::string text;
	std::string font; // 비어 있으면 기본 글꼴
	int size = 48;
	bool bold = true, italic = false, shadow = false;
	Align align = Align::Left;
	int outline = 0;
	uint32_t outlineColor = 0xFF000000;
	// 사각형
	int radius = 0;
	int slant = 0; // 윗변을 오른쪽으로 민 거리
	// 그림: 비율을 지켜 상자 안에 넣는다
	std::string file;

	bool operator==(const Object &) const = default;
};

struct Design {
	std::string name;
	std::vector<Object> objects;
	bool operator==(const Design &) const = default;
	std::string newKey() const; // 아직 쓰지 않은 키
};

std::string toJson(const Design &design);
bool fromJson(const std::string &json, Design &design);

// 글자 하나짜리 디자인: 화면 아래 가운데, 흰 글자에 검은 테두리 ("Text only")
Design plainText(const std::string &text);

// 자막 입력의 설정 → 디자인 (기본 템플릿도 같은 모양의 디자인으로 바꿔 준다). 글자는 지금 글자
Design designOf(obs_data_t *settings);
// 디자인 → 자막 입력 설정 (호출자가 해제)
obs_data_t *designSettings(const Design &design);
bool isCustom(obs_data_t *settings);
// 이 설정에서 고칠 수 있는 글자 칸
std::vector<Field> fieldsOf(obs_data_t *settings);

// ---- 그리기 (어느 스레드에서나. 그림 파일 보관함은 부르는 쪽이 하나씩 가진다) ----
using ImageCache = std::map<std::string, QImage>;
void paint(QPainter &p, const Design &design, QSizeF size, ImageCache &images);
QImage render(const Design &design, QSize size);

// ---- My Titles ----
struct UserTitle {
	std::string id;
	Design design;
};
std::vector<UserTitle> userTitles(); // 이름 순
// id가 비어 있으면 새로 만든다. 저장한 id, 실패하면 빈 문자열
std::string saveUserTitle(const std::string &id, const Design &design);
bool removeUserTitle(const std::string &id);

// ---- 방송 화면용 (자막 소스가 하나씩 가진다) ----
// 그림은 작업 스레드에서 만들고, 렌더 스레드는 다 된 그림만 올려서 그린다
class DesignLayer {
public:
	DesignLayer();
	~DesignLayer();
	// wait: 첫 그림이 될 때까지 기다린다 (입력을 만들 때. 렌더 스레드에서는 쓰지 말 것)
	void set(const Design &design, QSize size, bool wait);
	// 렌더 스레드. 아직 그림이 없으면 false
	bool draw();

private:
	struct Impl;
	std::unique_ptr<Impl> d_;
};

} // namespace goyo::core::titles
