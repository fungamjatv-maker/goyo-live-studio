// SPDX-License-Identifier: GPL-2.0-or-later
// 사용자가 직접 만드는 자막 디자인 (D-075, vMix GT Designer에 해당)
// - 디자인 = 글자 · 사각형 · 그림을 1920x1080 좌표로 놓은 목록. 앞에 있을수록 아래에 그린다
// - 입력 설정: "template" = "custom", "design" = 디자인 JSON, "f_<키>" = 지금 글자 → 프로젝트 파일에 디자인째 저장된다
// - paint() 하나로 디자인 창, 목록 그림, 방송 화면을 모두 그린다 (보이는 것 = 나가는 것)
// - My Titles: <설정 폴더>/titles/<id>.json
#pragma once

#include "core/TitleTemplate.h"

#include <QImage>
#include <QRectF>
#include <QSize>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

class QPainter;

namespace goyo::core::titles {

constexpr const char *kCustomId = "custom";
constexpr int kDesignWidth = 1920, kDesignHeight = 1080;

// ---- 움직임 (D-077, vMix GT의 TransitionIn · TransitionOut · Ticker) ----
enum class Move { None, Fade, Left, Right, Top, Bottom, Wipe, Zoom }; // Left = 왼쪽에서 들어오고 왼쪽으로 나간다
constexpr int kMoveCount = 8;
struct Motion {
	Move move = Move::None;
	int ms = 500;
	int delayMs = 0;
	int totalMs() const { return move == Move::None ? 0 : delayMs + ms; }
	bool operator==(const Motion &) const = default;
};

enum class Phase { Rest, In, Out }; // Rest = 다 보이는 상태
struct Playback {
	Phase phase = Phase::Rest;
	double ms = 0;       // In · Out을 시작한 뒤
	double tickerMs = 0; // 흐르는 글자를 시작한 뒤
};

struct Object {
	enum class Type { Text, Box, Image };
	enum class Scroll { None, Left, Right, Up, Down };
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
	// 흐르는 글자 (vMix Ticker): 상자 안에서 글자가 speed x 30 픽셀/초로 흐르고, 다 지나가면 처음부터
	Scroll scroll = Scroll::None;
	int speed = 4;
	// 사각형
	int radius = 0;
	int slant = 0; // 윗변을 오른쪽으로 민 거리
	// 그림: 비율을 지켜 상자 안에 넣는다
	std::string file;
	Motion in, out; // 자막 전체의 움직임과 함께 적용된다

	bool operator==(const Object &) const = default;
};

struct Design {
	std::string name;
	std::vector<Object> objects;
	Motion in, out; // 자막 전체
	int totalMs(Phase phase) const; // 움직임이 다 끝날 때까지. 움직임이 없으면 0
	bool operator==(const Design &) const = default;
	std::string newKey() const; // 아직 쓰지 않은 키
};

std::string toJson(const Design &design);
bool fromJson(const std::string &json, Design &design);

// 자막 전체의 움직임: 설정 "in_move" · "in_ms" · "out_move" · "out_ms" (기본 템플릿도 같은 키)
Motion motionOf(obs_data_t *settings, Phase phase);
void setMotion(obs_data_t *settings, Phase phase, const Motion &motion);

// 글자 하나짜리 디자인: 화면 아래 가운데, 흰 글자에 검은 테두리 ("Text only")
Design plainText(const std::string &text);
struct Preset {
	Design design; // 이름 = design.name
	std::string description;
};
// 디자인으로 만든 기본 자막: Text only, Ticker, Credits, Countdown (앞이 Text only)
std::vector<Preset> presets();

// 자막 입력의 설정 → 디자인 (기본 템플릿도 같은 모양의 디자인으로 바꿔 준다). 글자는 지금 글자
Design designOf(obs_data_t *settings);
// 디자인 → 자막 입력 설정 (호출자가 해제)
obs_data_t *designSettings(const Design &design);
bool isCustom(obs_data_t *settings);
// 이 설정에서 고칠 수 있는 글자 칸
std::vector<Field> fieldsOf(obs_data_t *settings);

// ---- 그리기 (어느 스레드에서나. 그림 파일 보관함은 부르는 쪽이 하나씩 가진다) ----
using ImageCache = std::map<std::string, QImage>;
// playback이 없으면 멈춘 그림 (흐르는 글자는 상자 처음부터)
void paint(QPainter &p, const Design &design, QSizeF size, ImageCache &images, const Playback *playback = nullptr);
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
	// 렌더 스레드. 아직 그림이 없으면 false. 자막 전체의 움직임은 WholeMotion이 맡는다
	bool draw(const Playback &playback);

private:
	struct Impl;
	std::unique_ptr<Impl> d_;
};

// 자막 전체의 움직임 (렌더 스레드). 움직이는 동안만 한 번 따로 그려서 옮기거나 흐리게 한다
class WholeMotion {
public:
	~WholeMotion();
	// box: 자막이 차지하는 곳 (1920x1080 좌표). content가 자막을 그린다
	void draw(const Motion &in, const Motion &out, const Playback &playback, QRectF box, QSize size, const std::function<void()> &content);

private:
	gs_effect_t *shader_ = nullptr;
	gs_texrender_t *target_ = nullptr;
};
QRectF boundsOf(const Design &design);

// ---- 자막 소스 조종 (메인 스레드) ----
int totalMs(obs_source_t *title, Phase phase);
void play(obs_source_t *title, Phase phase); // Out이 끝나면 In · Rest까지 보이지 않는다. 움직임이 없는 Out은 무시
// 화면에 올라갈 때: 나타나는 움직임을 시작하고 true. 움직임이 없거나 animate가 꺼졌으면 다 보이는 상태로.
// 자막이 아닌 소스는 아무 일도 하지 않는다
bool enter(obs_source_t *source, bool animate = true);

} // namespace goyo::core::titles
